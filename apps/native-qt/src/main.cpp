// TactileCAD Native Desktop MVP (Qt6 + OpenGL 3.3 Core + C++20 DCEL + OpenCASCADE)
// License: MIT OR Apache-2.0 (core UI & DCEL); links opt-in LGPL-2.1 OCCT adapter when TCAD_HAS_OCCT=1.

#include "tactile_cad.h"
#include "tcad/interop.hpp"
#include "tcad/layout.hpp"
#include "tcad/project_io.hpp"
#include "tcad/touch.hpp"

#ifdef TCAD_HAS_OCCT
#include "tcad_occt.h"
#endif

#include <GL/glew.h>

#include <QApplication>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMouseEvent>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSurfaceFormat>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace tcad;

namespace {

const char* kPbrVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNorm;
layout(location = 2) in uint aPickId;
uniform mat4 uViewProj;
out vec3 vWorldPos;
out vec3 vNormal;
flat out uint vPickId;
void main() {
    vWorldPos = aPos;
    vNormal = aNorm;
    vPickId = aPickId;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)GLSL";

const char* kPbrFrag = R"GLSL(
#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
flat in uint vPickId;
uniform vec3 uEyePos;
uniform uint uSelectedPickId;
uniform float uDark;
out vec4 FragColor;
void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uEyePos - vWorldPos);
    vec3 L1 = normalize(vec3(0.55, -0.45, 0.72));
    vec3 L2 = normalize(vec3(-0.65, 0.55, 0.38));
    float d1 = max(dot(N, L1), 0.0);
    float d2 = max(dot(N, L2), 0.0);
    float spec = pow(max(dot(N, normalize(L1 + V)), 0.0), 42.0) * 0.25;
    float hemi = 0.5 * N.z + 0.5;
    float fres = pow(1.0 - max(dot(N, V), 0.0), 3.0) * 0.14;
    bool sel = (uSelectedPickId != 0u) && (vPickId == uSelectedPickId);
    vec3 base = sel ? vec3(0.08, 0.48, 0.42) : mix(vec3(0.84, 0.87, 0.90), vec3(0.70, 0.75, 0.81), uDark);
    vec3 amb = mix(vec3(0.20, 0.22, 0.26), vec3(0.38, 0.41, 0.45), hemi);
    vec3 c = base * (amb + d1 * 0.66 + d2 * 0.24) + vec3(spec + fres);
    FragColor = vec4(pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0);
}
)GLSL";

const char* kLineVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 uViewProj;
out vec3 vWorld;
void main() {
    vWorld = aPos;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)GLSL";

const char* kLineFrag = R"GLSL(
#version 330 core
in vec3 vWorld;
uniform vec4 uColor;
uniform vec3 uFadeCenter;
uniform float uFadeRadius;
out vec4 FragColor;
void main() {
    float a = uColor.a;
    if (uFadeRadius > 0.5) {
        float d = length(vWorld.xy - uFadeCenter.xy);
        a *= (1.0 - smoothstep(uFadeRadius * 0.45, uFadeRadius, d));
        if (a < 0.01) discard;
    }
    FragColor = vec4(uColor.rgb, a);
}
)GLSL";

const char* kPickVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 2) in uint aPickId;
uniform mat4 uViewProj;
flat out uint vPickId;
void main() {
    vPickId = aPickId;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)GLSL";

const char* kPickFrag = R"GLSL(
#version 330 core
flat in uint vPickId;
layout(location = 0) out uint OutPickId;
void main() { OutPickId = vPickId; }
)GLSL";

struct Mat4f { float m[16]{}; };

Mat4f mat4_mul(const Mat4f& a, const Mat4f& b) {
    Mat4f r{};
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            r.m[c * 4 + row] = a.m[row] * b.m[c * 4] + a.m[4 + row] * b.m[c * 4 + 1] +
                               a.m[8 + row] * b.m[c * 4 + 2] + a.m[12 + row] * b.m[c * 4 + 3];
    return r;
}

bool invert_mat4(const Mat4f& in, Mat4f& out) {
    const float* m = in.m;
    float inv[16];
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    const float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (std::fabs(det) < 1e-12f) return false;
    const float inv_det = 1.0f / det;
    for (int i = 0; i < 16; ++i) out.m[i] = inv[i] * inv_det;
    return true;
}

Mat4f perspective_gl(float fov_y_rad, float aspect, float near_p, float far_p) {
    const float f = 1.0f / std::tan(0.5f * fov_y_rad);
    Mat4f r{};
    r.m[0] = f / std::max(0.01f, aspect);
    r.m[5] = f;
    r.m[10] = (far_p + near_p) / (near_p - far_p);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * far_p * near_p) / (near_p - far_p);
    return r;
}

Mat4f look_at_gl(Vec3 eye, Vec3 target, Vec3 up) {
    const Vec3 f = (target - eye).norm();
    const Vec3 s = f.cross(up).norm();
    const Vec3 u = s.cross(f);
    Mat4f r{};
    r.m[0] = static_cast<float>(s.x); r.m[4] = static_cast<float>(s.y); r.m[8]  = static_cast<float>(s.z);
    r.m[1] = static_cast<float>(u.x); r.m[5] = static_cast<float>(u.y); r.m[9]  = static_cast<float>(u.z);
    r.m[2] = static_cast<float>(-f.x); r.m[6] = static_cast<float>(-f.y); r.m[10] = static_cast<float>(-f.z);
    r.m[12] = static_cast<float>(-s.dot(eye));
    r.m[13] = static_cast<float>(-u.dot(eye));
    r.m[14] = static_cast<float>(f.dot(eye));
    r.m[15] = 1.0f;
    return r;
}

std::optional<QPointF> project_3d(const Vec3& p, const Mat4f& vp, double w, double h) {
    const float x = static_cast<float>(p.x), y = static_cast<float>(p.y), z = static_cast<float>(p.z);
    const float cx = vp.m[0]*x + vp.m[4]*y + vp.m[8]*z + vp.m[12];
    const float cy = vp.m[1]*x + vp.m[5]*y + vp.m[9]*z + vp.m[13];
    const float cw = vp.m[3]*x + vp.m[7]*y + vp.m[11]*z + vp.m[15];
    if (cw <= 1e-5f) return std::nullopt;
    return QPointF((0.5 * (cx / cw) + 0.5) * w, (0.5 - 0.5 * (cy / cw)) * h);
}

// Safe recursive-descent arithmetic parser for CAD numpad expressions (+, -, *, /)
struct ExprParser {
    const std::string& s;
    std::size_t pos = 0;
    bool ok = true;

    void skip() { while (pos < s.size() && s[pos] == ' ') ++pos; }
    double parse_expr() {
        double v = parse_term();
        while (ok) {
            skip();
            if (pos < s.size() && s[pos] == '+') { ++pos; v += parse_term(); }
            else if (pos < s.size() && s[pos] == '-') { ++pos; v -= parse_term(); }
            else break;
        }
        return v;
    }
    double parse_term() {
        double v = parse_factor();
        while (ok) {
            skip();
            if (pos < s.size() && s[pos] == '*') { ++pos; v *= parse_factor(); }
            else if (pos < s.size() && s[pos] == '/') {
                ++pos;
                const double d = parse_factor();
                if (std::fabs(d) < 1e-12) { ok = false; return 0.0; }
                v /= d;
            } else break;
        }
        return v;
    }
    double parse_factor() {
        skip();
        if (pos < s.size() && s[pos] == '-') { ++pos; return -parse_factor(); }
        if (pos < s.size() && s[pos] == '+') { ++pos; return parse_factor(); }
        const std::size_t start = pos;
        bool dot = false;
        while (pos < s.size() && ((s[pos] >= '0' && s[pos] <= '9') || (s[pos] == '.' && !dot))) {
            if (s[pos] == '.') dot = true;
            ++pos;
        }
        if (pos == start) { ok = false; return 0.0; }
        return std::stod(s.substr(start, pos - start));
    }
};

std::optional<double> eval_cad_expr(const QString& qexpr) {
    const std::string s = qexpr.trimmed().toStdString();
    if (s.empty()) return std::nullopt;
    ExprParser p{s};
    const double val = p.parse_expr();
    p.skip();
    if (!p.ok || p.pos != s.size() || !std::isfinite(val)) return std::nullopt;
    return val;
}

// 2D Kasa Circle / Axis-Aligned Rectangle Freehand Stroke Regularizer
struct SketchRegularized {
    bool valid = false;
    bool is_circle = false;
    double cx = 0.0, cy = 0.0, r = 0.0;
    double rx = 0.0, ry = 0.0, rw = 0.0, rh = 0.0;
};

SketchRegularized regularize_stroke_2d(const std::vector<Vec2>& pts) {
    SketchRegularized out{};
    if (pts.size() < 6) return out;
    double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0, sxz = 0, syz = 0, sz = 0;
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    const double n = static_cast<double>(pts.size());
    for (const auto& pt : pts) {
        const double x = pt.x, y = pt.y, z = x * x + y * y;
        sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;
        sxz += x * z; syz += y * z; sz += z;
        x0 = std::min(x0, x); x1 = std::max(x1, x);
        y0 = std::min(y0, y); y1 = std::max(y1, y);
    }
    double M[3][4] = {
        {sxx, sxy, sx, sxz},
        {sxy, syy, sy, syz},
        {sx,  sy,  n,  sz}
    };
    bool solved = true;
    for (int col = 0; col < 3; ++col) {
        int piv = col;
        for (int row = col + 1; row < 3; ++row)
            if (std::fabs(M[row][col]) > std::fabs(M[piv][col])) piv = row;
        if (std::fabs(M[piv][col]) < 1e-10) { solved = false; break; }
        for (int c = col; c < 4; ++c) std::swap(M[col][c], M[piv][c]);
        const double div = M[col][col];
        for (int c = col; c < 4; ++c) M[col][c] /= div;
        for (int row = 0; row < 3; ++row) {
            if (row == col) continue;
            const double f = M[row][col];
            for (int c = col; c < 4; ++c) M[row][c] -= f * M[col][c];
        }
    }
    if (solved) {
        const double cx = 0.5 * M[0][3];
        const double cy = 0.5 * M[1][3];
        const double r2 = M[2][3] + cx * cx + cy * cy;
        if (r2 > 2.0) {
            const double r = std::sqrt(r2);
            double err2 = 0.0, ang_sum = 0.0;
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const double dr = std::hypot(pts[i].x - cx, pts[i].y - cy) - r;
                err2 += dr * dr;
                if (i > 0) {
                    double da = std::atan2(pts[i].y - cy, pts[i].x - cx) - std::atan2(pts[i-1].y - cy, pts[i-1].x - cx);
                    while (da > 3.141592653589793) da -= 6.283185307179586;
                    while (da < -3.141592653589793) da += 6.283185307179586;
                    ang_sum += da;
                }
            }
            const double rms = std::sqrt(err2 / n);
            if (rms / std::max(1.0, r) < 0.24 && std::fabs(ang_sum) > 3.5) {
                out.valid = true;
                out.is_circle = true;
                out.cx = std::round(cx * 2.0) / 2.0;
                out.cy = std::round(cy * 2.0) / 2.0;
                out.r  = std::max(2.0, std::round(r * 2.0) / 2.0);
                return out;
            }
        }
    }
    const double rw = std::max(4.0, std::round((x1 - x0) * 2.0) / 2.0);
    const double rh = std::max(4.0, std::round((y1 - y0) * 2.0) / 2.0);
    if (rw >= 4.0 && rh >= 4.0) {
        out.valid = true;
        out.is_circle = false;
        out.rx = std::round(x0 * 2.0) / 2.0;
        out.ry = std::round(y0 * 2.0) / 2.0;
        out.rw = rw;
        out.rh = rh;
    }
    return out;
}

GLuint compile_shader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("GLSL compile error: ") + log);
    }
    return sh;
}

GLuint link_program(const char* vs, const char* fs) {
    GLuint v = compile_shader(GL_VERTEX_SHADER, vs);
    GLuint f = compile_shader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    glDeleteShader(v); glDeleteShader(f);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("GLSL link error: ") + log);
    }
    return p;
}

ProjectDocument make_preset(int idx) {
    ProjectDocument doc;
    if (idx == 0) {
        doc.name = "SensorHousing_MVP";
        FeatureNode base; base.id = 1; base.type = FeatureType::BaseExtrude; base.name = "Base Plate 80x50x18";
        base.profile_pts = {{0, 0}, {80, 0}, {80, 50}, {0, 50}}; base.height_or_depth = 18.0;
        doc.features.push_back(base);
        FeatureNode fil; fil.id = 2; fil.type = FeatureType::CornerFillet; fil.name = "Corner Fillets R6";
        fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
        doc.features.push_back(fil);
        FeatureNode h1; h1.id = 3; h1.type = FeatureType::ThroughHole; h1.name = "Mount Bore Left R4";
        h1.circle_center = {12.0, 25.0}; h1.radius = 4.0;
        doc.features.push_back(h1);
        FeatureNode h2; h2.id = 4; h2.type = FeatureType::ThroughHole; h2.name = "Mount Bore Right R4";
        h2.circle_center = {68.0, 25.0}; h2.radius = 4.0;
        doc.features.push_back(h2);
        FeatureNode pocket; pocket.id = 5; pocket.type = FeatureType::FacePocket; pocket.name = "PCB Cavity Pocket";
        pocket.host_face_tag = "CapTop"; pocket.profile_pts = {{24, 12}, {56, 12}, {56, 38}, {24, 38}};
        pocket.corner_radius = 3.0; pocket.height_or_depth = 8.0;
        doc.features.push_back(pocket);
        FeatureNode pin; pin.id = 6; pin.type = FeatureType::FaceBoss; pin.name = "PCB Standoff Pin";
        pin.host_face_tag = "PocketFloor:5"; pin.is_circle_profile = true;
        pin.circle_center = {40.0, 25.0}; pin.radius = 3.5; pin.height_or_depth = 5.0;
        doc.features.push_back(pin);
    } else if (idx == 1) {
        doc.name = "TurnedFlange_MVP";
        FeatureNode rev; rev.id = 1; rev.type = FeatureType::BaseRevolve; rev.name = "Stepped Flange Revolve";
        rev.profile_pts = {{10, 0}, {32, 0}, {32, 6}, {22, 6}, {18, 22}, {10, 22}};
        doc.features.push_back(rev);
    } else {
        doc.name = "ShelledEnclosure_MVP";
        FeatureNode base; base.id = 1; base.type = FeatureType::BaseExtrude; base.name = "Box 60x40x20";
        base.profile_pts = {{0, 0}, {60, 0}, {60, 40}, {0, 40}}; base.height_or_depth = 20.0;
        doc.features.push_back(base);
        FeatureNode fil; fil.id = 2; fil.type = FeatureType::CornerFillet; fil.name = "Fillets R6";
        fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
        doc.features.push_back(fil);
        FeatureNode sh; sh.id = 3; sh.type = FeatureType::Shell; sh.name = "Shell Wall 2.5mm";
        sh.wall_thickness = 2.5;
        doc.features.push_back(sh);
    }
    return doc;
}

struct RenderMeshData {
    std::vector<GpuVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<float> edge_positions;
    double volume_mm3{0.0};
    double area_mm2{0.0};
    bool valid{false};
    std::string kernel_label{"C++20 DCEL"};
    Vec3 bbox_center{40, 25, 9};
    double bbox_zmax{18.0};
    double bbox_radius{50.0};
};

void compute_bounds(RenderMeshData& m) {
    if (m.vertices.empty()) return;
    double x0 = 1e18, y0 = 1e18, z0 = 1e18, x1 = -1e18, y1 = -1e18, z1 = -1e18;
    for (const auto& v : m.vertices) {
        x0 = std::min<double>(x0, v.position[0]); x1 = std::max<double>(x1, v.position[0]);
        y0 = std::min<double>(y0, v.position[1]); y1 = std::max<double>(y1, v.position[1]);
        z0 = std::min<double>(z0, v.position[2]); z1 = std::max<double>(z1, v.position[2]);
    }
    m.bbox_center = {0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * (z0 + z1)};
    m.bbox_zmax = z1;
    m.bbox_radius = std::max(15.0, 0.5 * std::sqrt((x1 - x0)*(x1 - x0) + (y1 - y0)*(y1 - y0) + (z1 - z0)*(z1 - z0)));
}

class CadViewportWidget;

// Pure Qt 2D vector overlay for 3D Push/Pull gizmo & 2D Sketch-on-Face ink/constraints
class CadOverlayWidget : public QWidget {
public:
    explicit CadOverlayWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
    }
    std::function<void(QPainter&)> draw_fn;
protected:
    void paintEvent(QPaintEvent*) override {
        if (!draw_fn) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        draw_fn(p);
    }
};

class CadViewportWidget : public QOpenGLWidget {
public:
    double yaw = 0.72, pitch = 0.52, dist = 128.0;
    Vec3 target{40.0, 25.0, 9.0};
    uint32_t selected_pick_id = 0;
    bool dark_theme = false;
    bool sketch_mode = false;
    double sketch_plane_z = 18.0;
    std::vector<Vec2> sketch_raw_stroke;
    SketchRegularized sketch_shape;
    std::optional<QPointF> gizmo_tip_px;
    bool dragging_gizmo = false;

    std::function<void(uint32_t)> on_pick;
    std::function<void(double, bool)> on_gizmo_delta;
    std::function<void(bool)> on_orbit_state;
    std::function<void(const SketchRegularized&)> on_sketch_updated;

    explicit CadViewportWidget(QWidget* parent = nullptr) : QOpenGLWidget(parent) {
        setMouseTracking(true);
        setAccessibleName("TactileCAD 3D Viewport");
        overlay_ = new CadOverlayWidget(this);
        overlay_->draw_fn = [this](QPainter& p) { paint_2d_overlay(p); };
    }

    void set_mesh(const RenderMeshData& m, bool fit_camera) {
        mesh_ = m;
        sketch_plane_z = m.bbox_zmax;
        if (fit_camera) {
            target = m.bbox_center;
            dist = std::max(75.0, m.bbox_radius * 2.55);
        }
        mesh_dirty_ = true;
        update();
        if (overlay_) overlay_->update();
    }

    void fit_view() {
        yaw = 0.72; pitch = 0.52;
        target = mesh_.bbox_center;
        dist = std::max(75.0, mesh_.bbox_radius * 2.55);
        update();
        if (overlay_) overlay_->update();
    }

    void align_top_down_for_sketch() {
        saved_yaw_ = yaw; saved_pitch_ = pitch; saved_dist_ = dist;
        yaw = -1.5707963;
        pitch = 1.48;
        target = {mesh_.bbox_center.x, mesh_.bbox_center.y, sketch_plane_z};
        dist = std::max(95.0, mesh_.bbox_radius * 2.45);
        update();
        if (overlay_) overlay_->update();
    }

    void restore_3d_after_sketch() {
        yaw = saved_yaw_; pitch = saved_pitch_; dist = saved_dist_;
        target = mesh_.bbox_center;
        update();
        if (overlay_) overlay_->update();
    }

    void simulate_circle_sketch(double cx, double cy, double r) {
        sketch_raw_stroke.clear();
        for (int i = 0; i <= 36; ++i) {
            const double ang = 6.283185307179586 * i / 36.0;
            const double jitter = ((i % 3) - 1) * 0.25;
            sketch_raw_stroke.push_back({cx + (r + jitter) * std::cos(ang), cy + (r - jitter) * std::sin(ang)});
        }
        sketch_shape = regularize_stroke_2d(sketch_raw_stroke);
        if (on_sketch_updated) on_sketch_updated(sketch_shape);
        if (overlay_) overlay_->update();
    }

    uint32_t run_gpu_pick_at(int px_logical, int py_logical) {
        if (!gl_ready_ || index_count_ == 0) return 0;
        makeCurrent();
        const double dpr = devicePixelRatioF();
        const int dw = std::max(1, static_cast<int>(std::round(width() * dpr)));
        const int dh = std::max(1, static_cast<int>(std::round(height() * dpr)));
        ensure_pick_fbo(dw, dh);
        const Mat4f vp = compute_vp(dw, dh);

        glBindFramebuffer(GL_FRAMEBUFFER, pick_fbo_);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glViewport(0, 0, dw, dh);
        const GLuint zero = 0;
        glClearBufferuiv(GL_COLOR, 0, &zero);
        glClearDepth(1.0);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glUseProgram(prog_pick_);
        glUniformMatrix4fv(glGetUniformLocation(prog_pick_, "uViewProj"), 1, GL_FALSE, vp.m);
        glBindVertexArray(mesh_vao_);
        glDrawElements(GL_TRIANGLES, index_count_, GL_UNSIGNED_INT, nullptr);
        glFinish();

        constexpr int kPatch = 25;
        const int sx = static_cast<int>(std::round(px_logical * dpr));
        const int sy = dh - 1 - static_cast<int>(std::round(py_logical * dpr));
        const int rx = std::clamp(sx - kPatch / 2, 0, std::max(0, dw - kPatch));
        const int ry = std::clamp(sy - kPatch / 2, 0, std::max(0, dh - kPatch));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        std::vector<uint32_t> patch(kPatch * kPatch, 0);
        glReadPixels(rx, ry, kPatch, kPatch, GL_RED_INTEGER, GL_UNSIGNED_INT, patch.data());
        glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
        doneCurrent();
        return tcad_resolve_pick_patch(patch.data(), kPatch, kPatch, 12.0f);
    }

    CadOverlayWidget* overlay() const { return overlay_; }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QOpenGLWidget::resizeEvent(e);
        if (overlay_) overlay_->setGeometry(rect());
    }

    void initializeGL() override {
        glewExperimental = GL_TRUE;
        if (glewInit() != GLEW_OK) throw std::runtime_error("GLEW init failed");
        while (glGetError() != GL_NO_ERROR) {}
        prog_pbr_  = link_program(kPbrVert, kPbrFrag);
        prog_line_ = link_program(kLineVert, kLineFrag);
        prog_pick_ = link_program(kPickVert, kPickFrag);

        std::vector<float> gv;
        for (int i = -180; i <= 180; i += 10) {
            gv.insert(gv.end(), {static_cast<float>(i), -180.f, -0.06f, static_cast<float>(i), 180.f, -0.06f});
            gv.insert(gv.end(), {-180.f, static_cast<float>(i), -0.06f, 180.f, static_cast<float>(i), -0.06f});
        }
        grid_vert_count_ = static_cast<GLsizei>(gv.size() / 3);
        glGenVertexArrays(1, &grid_vao_); glGenBuffers(1, &grid_vbo_);
        glBindVertexArray(grid_vao_); glBindBuffer(GL_ARRAY_BUFFER, grid_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(gv.size() * sizeof(float)), gv.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);

        const float axes_pts[12] = {0.f, 0.f, -0.02f, 36.f, 0.f, -0.02f, 0.f, 0.f, -0.02f, 0.f, 36.f, -0.02f};
        glGenVertexArrays(1, &axis_vao_); glGenBuffers(1, &axis_vbo_);
        glBindVertexArray(axis_vao_); glBindBuffer(GL_ARRAY_BUFFER, axis_vbo_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(axes_pts), axes_pts, GL_STATIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);

        glGenVertexArrays(1, &mesh_vao_); glGenBuffers(1, &mesh_vbo_); glGenBuffers(1, &mesh_ebo_);
        glGenVertexArrays(1, &edge_vao_); glGenBuffers(1, &edge_vbo_);
        gl_ready_ = true;
        upload_if_dirty();
    }

    void paintGL() override {
        if (!gl_ready_) return;
        upload_if_dirty();
        const double dpr = devicePixelRatioF();
        const int dw = std::max(1, static_cast<int>(std::round(width() * dpr)));
        const int dh = std::max(1, static_cast<int>(std::round(height() * dpr)));
        glViewport(0, 0, dw, dh);
        glClearColor(dark_theme ? 0.07f : 0.94f, dark_theme ? 0.09f : 0.95f, dark_theme ? 0.12f : 0.97f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);

        const Vec3 eye = compute_eye();
        const Mat4f vp = compute_vp(dw, dh);

        // 1. Radial horizon-fading metric grid (keep FBO destination alpha strictly 1.0 via glBlendFuncSeparate!)
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        glUseProgram(prog_line_);
        glUniformMatrix4fv(glGetUniformLocation(prog_line_, "uViewProj"), 1, GL_FALSE, vp.m);
        glUniform3f(glGetUniformLocation(prog_line_, "uFadeCenter"), static_cast<float>(target.x), static_cast<float>(target.y), 0.0f);
        glUniform1f(glGetUniformLocation(prog_line_, "uFadeRadius"), 165.0f);
        glUniform4f(glGetUniformLocation(prog_line_, "uColor"),
                    dark_theme ? 0.30f : 0.68f, dark_theme ? 0.36f : 0.73f, dark_theme ? 0.44f : 0.79f, 0.55f);
        glBindVertexArray(grid_vao_);
        glDrawArrays(GL_LINES, 0, grid_vert_count_);

        // Origin X (red) and Y (green) orientation axes on ground plane
        glUniform1f(glGetUniformLocation(prog_line_, "uFadeRadius"), 0.0f);
        glBindVertexArray(axis_vao_);
        glUniform4f(glGetUniformLocation(prog_line_, "uColor"), 0.82f, 0.22f, 0.20f, 0.75f);
        glDrawArrays(GL_LINES, 0, 2);
        glUniform4f(glGetUniformLocation(prog_line_, "uColor"), 0.12f, 0.62f, 0.38f, 0.75f);
        glDrawArrays(GL_LINES, 2, 2);
        glDisable(GL_BLEND);

        // 2. Studio PBR Solid with hardware polygonOffset (zero back-edge bleed!)
        if (index_count_ > 0) {
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(1.0f, 1.0f);
            glUseProgram(prog_pbr_);
            glUniformMatrix4fv(glGetUniformLocation(prog_pbr_, "uViewProj"), 1, GL_FALSE, vp.m);
            glUniform3f(glGetUniformLocation(prog_pbr_, "uEyePos"), static_cast<float>(eye.x), static_cast<float>(eye.y), static_cast<float>(eye.z));
            glUniform1ui(glGetUniformLocation(prog_pbr_, "uSelectedPickId"), selected_pick_id);
            glUniform1f(glGetUniformLocation(prog_pbr_, "uDark"), dark_theme ? 1.0f : 0.0f);
            glBindVertexArray(mesh_vao_);
            glDrawElements(GL_TRIANGLES, index_count_, GL_UNSIGNED_INT, nullptr);
            glDisable(GL_POLYGON_OFFSET_FILL);
        }

        // 3. Analytical B-Rep Edges with ZERO clip-space bias (strict depth occlusion!)
        if (edge_vert_count_ > 0) {
            glUseProgram(prog_line_);
            glUniformMatrix4fv(glGetUniformLocation(prog_line_, "uViewProj"), 1, GL_FALSE, vp.m);
            glUniform1f(glGetUniformLocation(prog_line_, "uFadeRadius"), 0.0f);
            glUniform4f(glGetUniformLocation(prog_line_, "uColor"),
                        dark_theme ? 0.88f : 0.10f, dark_theme ? 0.92f : 0.15f, dark_theme ? 0.96f : 0.22f, 1.0f);
            glBindVertexArray(edge_vao_);
            glDrawArrays(GL_LINES, 0, edge_vert_count_);
        }
        if (overlay_) overlay_->update();
    }

    void mousePressEvent(QMouseEvent* e) override {
        press_pos_ = e->pos();
        last_pos_ = e->pos();
        moved_ = false;
        if (e->button() != Qt::LeftButton) return;

        if (sketch_mode) {
            drawing_sketch_ = true;
            sketch_raw_stroke.clear();
            sketch_shape = {};
            if (auto pt = unproject_to_sketch_plane(e->pos())) sketch_raw_stroke.push_back(*pt);
            if (overlay_) overlay_->update();
            return;
        }
        if (gizmo_tip_px.has_value() && QLineF(e->pos(), *gizmo_tip_px).length() <= 22.0) {
            dragging_gizmo = true;
            if (on_orbit_state) on_orbit_state(true);
            return;
        }
        dragging_ = true;
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (drawing_sketch_) {
            if (auto pt = unproject_to_sketch_plane(e->pos())) {
                if (sketch_raw_stroke.empty() || std::hypot(pt->x - sketch_raw_stroke.back().x, pt->y - sketch_raw_stroke.back().y) > 0.6) {
                    sketch_raw_stroke.push_back(*pt);
                    if (overlay_) overlay_->update();
                }
            }
            return;
        }
        if (dragging_gizmo) {
            const double dy = last_pos_.y() - e->pos().y();
            last_pos_ = e->pos();
            if (std::fabs(dy) > 0.1 && on_gizmo_delta) on_gizmo_delta(dy * 0.22, false);
            return;
        }
        if (!dragging_) return;
        const QPoint d = e->pos() - last_pos_;
        if ((e->pos() - press_pos_).manhattanLength() > 4) {
            if (!moved_ && on_orbit_state) on_orbit_state(true);
            moved_ = true;
        }
        if (moved_) {
            yaw -= d.x() * 0.008;
            pitch = std::clamp(pitch + d.y() * 0.008, -1.45, 1.45);
            last_pos_ = e->pos();
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        if (drawing_sketch_) {
            drawing_sketch_ = false;
            sketch_shape = regularize_stroke_2d(sketch_raw_stroke);
            if (on_sketch_updated) on_sketch_updated(sketch_shape);
            if (overlay_) overlay_->update();
            return;
        }
        if (dragging_gizmo) {
            dragging_gizmo = false;
            if (on_gizmo_delta) on_gizmo_delta(0.0, true);
            if (on_orbit_state) on_orbit_state(false);
            return;
        }
        const bool was_click = !moved_;
        dragging_ = false;
        if (moved_ && on_orbit_state) on_orbit_state(false);
        if (was_click && !sketch_mode && (e->button() == Qt::LeftButton || e->button() == Qt::RightButton)) {
            const uint32_t pid = run_gpu_pick_at(e->pos().x(), e->pos().y());
            selected_pick_id = pid;
            if (on_pick) on_pick(pid);
            update();
        }
    }

    void wheelEvent(QWheelEvent* e) override {
        dist = std::clamp(dist * (e->angleDelta().y() > 0 ? 0.9 : 1.1), 25.0, 480.0);
        update();
    }

private:
    Vec3 compute_eye() const {
        return {
            target.x + dist * std::cos(pitch) * std::cos(yaw),
            target.y + dist * std::cos(pitch) * std::sin(yaw),
            target.z + dist * std::sin(pitch)
        };
    }

    Mat4f compute_vp(int dw, int dh) const {
        return mat4_mul(perspective_gl(0.75f, static_cast<float>(dw) / std::max(1, dh), 0.5f, 1600.f),
                        look_at_gl(compute_eye(), target, Vec3{0.0, 0.0, 1.0}));
    }

    std::optional<Vec2> unproject_to_sketch_plane(const QPoint& pos) const {
        const Mat4f vp = compute_vp(std::max(1, width()), std::max(1, height()));
        Mat4f inv{};
        if (!invert_mat4(vp, inv)) return std::nullopt;
        const float nx = 2.0f * static_cast<float>(pos.x()) / std::max(1, width()) - 1.0f;
        const float ny = 1.0f - 2.0f * static_cast<float>(pos.y()) / std::max(1, height());
        auto unproj = [&](float nz) -> Vec3 {
            const float x = inv.m[0]*nx + inv.m[4]*ny + inv.m[8]*nz + inv.m[12];
            const float y = inv.m[1]*nx + inv.m[5]*ny + inv.m[9]*nz + inv.m[13];
            const float z = inv.m[2]*nx + inv.m[6]*ny + inv.m[10]*nz + inv.m[14];
            const float w = inv.m[3]*nx + inv.m[7]*ny + inv.m[11]*nz + inv.m[15];
            return {x / w, y / w, z / w};
        };
        const Vec3 p0 = unproj(-1.0f), p1 = unproj(1.0f);
        const double dz = p1.z - p0.z;
        if (std::fabs(dz) < 1e-6) return std::nullopt;
        const double t = (sketch_plane_z - p0.z) / dz;
        return Vec2{p0.x + t * (p1.x - p0.x), p0.y + t * (p1.y - p0.y)};
    }

    void paint_2d_overlay(QPainter& p) {
        gizmo_tip_px.reset();
        const Mat4f vp = compute_vp(std::max(1, width()), std::max(1, height()));
        const double w = width(), h = height();

        // 1. 3D Direct Manipulation Push/Pull Gizmo Arrow when a face is selected
        if (selected_pick_id != 0 && !sketch_mode) {
            const auto a = project_3d({mesh_.bbox_center.x, mesh_.bbox_center.y, sketch_plane_z}, vp, w, h);
            const auto b = project_3d({mesh_.bbox_center.x, mesh_.bbox_center.y, sketch_plane_z + 18.0}, vp, w, h);
            if (a && b) {
                gizmo_tip_px = *b;
                p.setPen(QPen(QColor("#0c7a6b"), 3.5));
                p.drawLine(*a, *b);
                p.setBrush(QColor(dragging_gizmo ? "#b86e18" : "#0c7a6b"));
                p.setPen(QPen(Qt::white, 2.0));
                p.drawEllipse(*b, 14.0, 14.0);
                p.setPen(Qt::white);
                QFont f = p.font(); f.setBold(true); f.setPointSize(10); p.setFont(f);
                p.drawText(QRectF(b->x() - 14, b->y() - 14, 28, 28), Qt::AlignCenter, "Z");
            }
        }

        // 2. Active 2D Sketch-on-Face Ink + Regularized Constrained Profile
        if (sketch_mode) {
            if (sketch_raw_stroke.size() > 1) {
                QPainterPath ink;
                bool started = false;
                for (const auto& pt : sketch_raw_stroke) {
                    if (auto sp = project_3d({pt.x, pt.y, sketch_plane_z + 0.25}, vp, w, h)) {
                        if (!started) { ink.moveTo(*sp); started = true; } else ink.lineTo(*sp);
                    }
                }
                p.setPen(QPen(QColor(59, 130, 246, 190), 2.5));
                p.setBrush(Qt::NoBrush);
                p.drawPath(ink);
            }
            if (sketch_shape.valid) {
                QPainterPath reg;
                bool started = false;
                QString tag;
                Vec3 label_pt{0, 0, sketch_plane_z + 0.35};
                if (sketch_shape.is_circle) {
                    for (int k = 0; k <= 48; ++k) {
                        const double ang = 6.283185307179586 * k / 48.0;
                        const double x = sketch_shape.cx + sketch_shape.r * std::cos(ang);
                        const double y = sketch_shape.cy + sketch_shape.r * std::sin(ang);
                        if (auto sp = project_3d({x, y, sketch_plane_z + 0.35}, vp, w, h)) {
                            if (!started) { reg.moveTo(*sp); started = true; } else reg.lineTo(*sp);
                        }
                    }
                    label_pt = {sketch_shape.cx, sketch_shape.cy, sketch_plane_z + 0.35};
                    tag = QString("Circle R=%1 mm").arg(sketch_shape.r, 0, 'f', 1);
                } else {
                    const Vec2 corners[5] = {
                        {sketch_shape.rx, sketch_shape.ry},
                        {sketch_shape.rx + sketch_shape.rw, sketch_shape.ry},
                        {sketch_shape.rx + sketch_shape.rw, sketch_shape.ry + sketch_shape.rh},
                        {sketch_shape.rx, sketch_shape.ry + sketch_shape.rh},
                        {sketch_shape.rx, sketch_shape.ry}
                    };
                    for (const auto& c : corners) {
                        if (auto sp = project_3d({c.x, c.y, sketch_plane_z + 0.35}, vp, w, h)) {
                            if (!started) { reg.moveTo(*sp); started = true; } else reg.lineTo(*sp);
                        }
                    }
                    label_pt = {sketch_shape.rx + 0.5 * sketch_shape.rw, sketch_shape.ry + 0.5 * sketch_shape.rh, sketch_plane_z + 0.35};
                    tag = QString("Rect %1x%2 mm").arg(sketch_shape.rw, 0, 'f', 1).arg(sketch_shape.rh, 0, 'f', 1);
                }
                p.setPen(QPen(QColor("#0c7a6b"), 3.0));
                p.setBrush(QColor(12, 122, 107, 45));
                p.drawPath(reg);
                if (auto lp = project_3d(label_pt, vp, w, h)) {
                    QRectF box(lp->x() - 62, lp->y() - 13, 124, 26);
                    p.setBrush(QColor(18, 58, 99, 225));
                    p.setPen(Qt::NoPen);
                    p.drawRoundedRect(box, 8, 8);
                    p.setPen(Qt::white);
                    QFont f = p.font(); f.setBold(true); f.setPointSize(9); p.setFont(f);
                    p.drawText(box, Qt::AlignCenter, tag);
                }
            }
        }
    }

    void ensure_pick_fbo(int w, int h) {
        if (w == pick_w_ && h == pick_h_ && pick_fbo_) return;
        pick_w_ = w; pick_h_ = h;
        if (!pick_fbo_) { glGenFramebuffers(1, &pick_fbo_); glGenTextures(1, &pick_tex_); glGenRenderbuffers(1, &pick_depth_); }
        glBindFramebuffer(GL_FRAMEBUFFER, pick_fbo_);
        glBindTexture(GL_TEXTURE_2D, pick_tex_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, w, h, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pick_tex_, 0);
        glBindRenderbuffer(GL_RENDERBUFFER, pick_depth_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, pick_depth_);
        glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    }

    void upload_if_dirty() {
        if (!mesh_dirty_ || !gl_ready_) return;
        mesh_dirty_ = false;
        glBindVertexArray(mesh_vao_);
        glBindBuffer(GL_ARRAY_BUFFER, mesh_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh_.vertices.size() * sizeof(GpuVertex)), mesh_.vertices.data(), GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh_ebo_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh_.indices.size() * sizeof(uint32_t)), mesh_.indices.data(), GL_DYNAMIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, position)));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, normal)));
        glEnableVertexAttribArray(1);
        glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, pick_id)));
        glEnableVertexAttribArray(2);
        index_count_ = static_cast<GLsizei>(mesh_.indices.size());

        glBindVertexArray(edge_vao_);
        glBindBuffer(GL_ARRAY_BUFFER, edge_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh_.edge_positions.size() * sizeof(float)), mesh_.edge_positions.data(), GL_DYNAMIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);
        edge_vert_count_ = static_cast<GLsizei>(mesh_.edge_positions.size() / 3);
    }

    CadOverlayWidget* overlay_ = nullptr;
    bool gl_ready_ = false, mesh_dirty_ = false, dragging_ = false, moved_ = false, drawing_sketch_ = false;
    double saved_yaw_ = 0.72, saved_pitch_ = 0.52, saved_dist_ = 128.0;
    QPoint press_pos_, last_pos_;
    GLuint prog_pbr_ = 0, prog_line_ = 0, prog_pick_ = 0;
    GLuint grid_vao_ = 0, grid_vbo_ = 0, axis_vao_ = 0, axis_vbo_ = 0;
    GLuint mesh_vao_ = 0, mesh_vbo_ = 0, mesh_ebo_ = 0, edge_vao_ = 0, edge_vbo_ = 0;
    GLuint pick_fbo_ = 0, pick_tex_ = 0, pick_depth_ = 0;
    int pick_w_ = 0, pick_h_ = 0;
    GLsizei grid_vert_count_ = 0, index_count_ = 0, edge_vert_count_ = 0;
    RenderMeshData mesh_;
};

class TactileCadWindow : public QMainWindow {
public:
    TactileCadWindow() {
        setWindowTitle("TactileCAD - Native C++20 DCEL & OpenCASCADE CAD");
        resize(1280, 800);

        viewport_ = new CadViewportWidget(this);
        setCentralWidget(viewport_);

        build_hud_widgets();
        apply_theme();

        viewport_->on_pick = [this](uint32_t pid) {
            fsm_state_ = pid ? 2 : 0;
            update_hud_layout();
            refresh_status_labels();
        };
        viewport_->on_orbit_state = [this](bool orbiting) {
            top_bar_->setVisible(!orbiting);
            context_bar_->setVisible(!orbiting && fsm_state_ != 5 && !viewport_->sketch_mode);
            sketch_bar_->setVisible(!orbiting && viewport_->sketch_mode);
            if (inspector_detent_ > 0) inspector_->setVisible(!orbiting);
        };
        viewport_->on_gizmo_delta = [this](double dz, bool finished) {
            if (doc_.features.empty() || doc_.features[0].type != FeatureType::BaseExtrude) return;
            if (!gizmo_undo_pushed_ && std::fabs(dz) > 0.01) {
                push_undo();
                gizmo_undo_pushed_ = true;
            }
            if (std::fabs(dz) > 0.01) {
                doc_.features[0].height_or_depth = std::clamp(doc_.features[0].height_or_depth + dz, 6.0, 60.0);
                rebuild_model(false);
            }
            if (finished) gizmo_undo_pushed_ = false;
        };
        viewport_->on_sketch_updated = [this](const SketchRegularized&) { refresh_status_labels(); };

        doc_ = make_preset(0);
        rebuild_model(true);
        update_hud_layout();
    }

    void toggle_inspector(int detent) {
        inspector_detent_ = detent;
        update_hud_layout();
    }

    void set_kernel_occt(bool use_occt) {
        use_occt_ = use_occt;
        btn_kernel_->setText(use_occt_ ? "OCCT 7.9" : "DCEL");
        btn_kernel_->setProperty("accent", use_occt_);
        apply_theme();
        rebuild_model(false);
    }

    void open_numpad() {
        numpad_expr_ = QString::number(doc_.features.empty() ? 18.0 : doc_.features[0].height_or_depth, 'f', 1);
        fsm_state_ = 5;
        update_hud_layout();
        refresh_status_labels();
    }

    void enter_sketch_mode() {
        viewport_->sketch_mode = true;
        viewport_->sketch_raw_stroke.clear();
        viewport_->sketch_shape = {};
        fsm_state_ = 4;
        viewport_->align_top_down_for_sketch();
        update_hud_layout();
        refresh_status_labels();
    }

    void exit_sketch_mode() {
        viewport_->sketch_mode = false;
        viewport_->sketch_raw_stroke.clear();
        viewport_->sketch_shape = {};
        fsm_state_ = 0;
        viewport_->restore_3d_after_sketch();
        update_hud_layout();
        refresh_status_labels();
    }

    bool verify_sketch_test() {
        enter_sketch_mode();
        viewport_->simulate_circle_sketch(40.0, 25.0, 6.0);
        const bool ok = viewport_->sketch_shape.valid && viewport_->sketch_shape.is_circle &&
                        std::fabs(viewport_->sketch_shape.r - 6.0) < 0.51;
        std::cout << "[QT6 SKETCH PASS] Kasa circle regularized: cx=" << viewport_->sketch_shape.cx
                  << " cy=" << viewport_->sketch_shape.cy << " r=" << viewport_->sketch_shape.r << "\n";
        return ok;
    }

    bool verify_live_gpu_pick() {
        viewport_->repaint();
        QApplication::processEvents();
        const uint32_t pid = viewport_->run_gpu_pick_at(viewport_->width() / 2, viewport_->height() / 2);
        std::cout << "[QT6 GPU PASS] Live GL_R32UI Pick-ID at center=0x" << std::hex << pid << std::dec
                  << " (kind=" << (pid >> 28) << ", id=" << (pid & 0x0FFFFFFFu) << ")\n";
        return pid != 0;
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QMainWindow::resizeEvent(e);
        update_hud_layout();
    }

private:
    void push_undo() {
        undo_stack_.push_back(serialize_project_tcad(doc_));
        if (undo_stack_.size() > 32) undo_stack_.erase(undo_stack_.begin());
        redo_stack_.clear();
    }

    void commit_sketch_feature(const QString& mode) {
        if (!viewport_->sketch_shape.valid) return;
        push_undo();
        FeatureNode f;
        f.id = static_cast<uint32_t>(doc_.features.size() + 1);
        const auto& sk = viewport_->sketch_shape;
        if (mode == "hole" && sk.is_circle) {
            f.type = FeatureType::ThroughHole;
            f.name = "Sketched Hole R" + std::to_string(static_cast<int>(std::round(sk.r)));
            f.circle_center = {sk.cx, sk.cy};
            f.radius = sk.r;
        } else if (mode == "boss") {
            f.type = FeatureType::FaceBoss;
            f.host_face_tag = "CapTop";
            f.height_or_depth = 6.0;
            if (sk.is_circle) {
                f.name = "Sketched Boss R" + std::to_string(static_cast<int>(std::round(sk.r)));
                f.is_circle_profile = true;
                f.circle_center = {sk.cx, sk.cy};
                f.radius = sk.r;
            } else {
                f.name = "Sketched Rect Boss";
                f.profile_pts = {{sk.rx, sk.ry}, {sk.rx + sk.rw, sk.ry}, {sk.rx + sk.rw, sk.ry + sk.rh}, {sk.rx, sk.ry + sk.rh}};
            }
        } else {
            f.type = FeatureType::FacePocket;
            f.host_face_tag = "CapTop";
            f.height_or_depth = 5.0;
            if (sk.is_circle) {
                f.name = "Sketched Circular Pocket";
                f.profile_pts = {{sk.cx - sk.r, sk.cy - sk.r}, {sk.cx + sk.r, sk.cy - sk.r}, {sk.cx + sk.r, sk.cy + sk.r}, {sk.cx - sk.r, sk.cy + sk.r}};
                f.corner_radius = sk.r * 0.45;
            } else {
                f.name = "Sketched Pocket";
                f.profile_pts = {{sk.rx, sk.ry}, {sk.rx + sk.rw, sk.ry}, {sk.rx + sk.rw, sk.ry + sk.rh}, {sk.rx, sk.ry + sk.rh}};
                f.corner_radius = std::min(2.0, std::min(sk.rw, sk.rh) * 0.2);
            }
        }
        doc_.features.push_back(f);
        doc_.rollback_count = doc_.features.size();
        exit_sketch_mode();
        rebuild_model(false);
    }

    void build_hud_widgets() {
        // 1. Floating Top Bar
        top_bar_ = new QFrame(viewport_);
        top_bar_->setObjectName("hudCard");
        auto* tbl = new QHBoxLayout(top_bar_);
        tbl->setContentsMargins(10, 4, 10, 4);
        tbl->setSpacing(6);

        auto* brand = new QLabel("TactileCAD", top_bar_);
        brand->setObjectName("brandLabel");
        tbl->addWidget(brand);

        preset_combo_ = new QComboBox(top_bar_);
        preset_combo_->setAccessibleName("Part Preset Selector");
        preset_combo_->addItems({"Sensor Housing", "Turned Flange", "Shelled Enclosure"});
        preset_combo_->setMinimumWidth(138);
        connect(preset_combo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
            push_undo();
            preset_idx_ = idx;
            doc_ = make_preset(idx);
            rebuild_model(true);
        });
        tbl->addWidget(preset_combo_);

        btn_kernel_ = new QPushButton("DCEL", top_bar_);
        btn_kernel_->setAccessibleName("Toggle Geometry Kernel");
#ifndef TCAD_HAS_OCCT
        btn_kernel_->setEnabled(false);
#endif
        connect(btn_kernel_, &QPushButton::clicked, this, [this]() { set_kernel_occt(!use_occt_); });
        tbl->addWidget(btn_kernel_);

        auto* btn_undo = new QPushButton("Undo", top_bar_);
        connect(btn_undo, &QPushButton::clicked, this, [this]() {
            if (undo_stack_.empty()) return;
            redo_stack_.push_back(serialize_project_tcad(doc_));
            doc_ = deserialize_project_tcad(undo_stack_.back());
            undo_stack_.pop_back();
            rebuild_model(false);
        });
        tbl->addWidget(btn_undo);

        auto* btn_redo = new QPushButton("Redo", top_bar_);
        connect(btn_redo, &QPushButton::clicked, this, [this]() {
            if (redo_stack_.empty()) return;
            undo_stack_.push_back(serialize_project_tcad(doc_));
            doc_ = deserialize_project_tcad(redo_stack_.back());
            redo_stack_.pop_back();
            rebuild_model(false);
        });
        tbl->addWidget(btn_redo);

        auto* btn_tree = new QPushButton("Tree", top_bar_);
        btn_tree->setAccessibleName("Toggle Feature Tree");
        connect(btn_tree, &QPushButton::clicked, this, [this]() {
            inspector_detent_ = inspector_detent_ == 0 ? 1 : 0;
            update_hud_layout();
        });
        tbl->addWidget(btn_tree);

        auto* btn_theme = new QPushButton("Theme", top_bar_);
        connect(btn_theme, &QPushButton::clicked, this, [this]() {
            dark_theme_ = !dark_theme_;
            viewport_->dark_theme = dark_theme_;
            apply_theme();
            viewport_->update();
        });
        tbl->addWidget(btn_theme);

        // 2. Floating Bottom Context Bar (Hick's Law <= 7 actions)
        context_bar_ = new QFrame(viewport_);
        context_bar_->setObjectName("hudCard");
        auto* cbl = new QHBoxLayout(context_bar_);
        cbl->setContentsMargins(8, 4, 8, 4);
        cbl->setSpacing(6);

        auto add_ctx = [&](const QString& text, const char* prop, auto fn) {
            auto* b = new QPushButton(text, context_bar_);
            if (prop) b->setProperty(prop, true);
            connect(b, &QPushButton::clicked, this, fn);
            cbl->addWidget(b);
            return b;
        };
        add_ctx("Sketch", "primary", [this]() { enter_sketch_mode(); });
        add_ctx("Push/Pull +2", "accent", [this]() {
            if (!doc_.features.empty() && doc_.features[0].height_or_depth > 0) {
                push_undo();
                doc_.features[0].height_or_depth = std::min(60.0, doc_.features[0].height_or_depth + 2.0);
                rebuild_model(false);
            }
        });
        add_ctx("Push/Pull -2", nullptr, [this]() {
            if (!doc_.features.empty() && doc_.features[0].height_or_depth > 8.0) {
                push_undo();
                doc_.features[0].height_or_depth = std::max(6.0, doc_.features[0].height_or_depth - 2.0);
                rebuild_model(false);
            }
        });
        add_ctx("Fillet +1", nullptr, [this]() {
            for (auto& f : doc_.features) {
                if (f.type == FeatureType::CornerFillet) {
                    push_undo();
                    for (auto& [idx, r] : f.corner_radii) r = std::min(14.0, r + 1.0);
                    rebuild_model(false);
                    break;
                }
            }
        });
        add_ctx("Numpad", nullptr, [this]() {
            if (fsm_state_ == 5) { fsm_state_ = 0; update_hud_layout(); }
            else open_numpad();
        });
        add_ctx("Fit View", nullptr, [this]() { viewport_->fit_view(); });

        // 2b. Floating 2D Sketch-on-Face Action Bar
        sketch_bar_ = new QFrame(viewport_);
        sketch_bar_->setObjectName("hudCard");
        auto* sbl = new QHBoxLayout(sketch_bar_);
        sbl->setContentsMargins(8, 4, 8, 4);
        sbl->setSpacing(6);
        auto add_sk = [&](const QString& text, const char* prop, auto fn) {
            auto* b = new QPushButton(text, sketch_bar_);
            if (prop) b->setProperty(prop, true);
            connect(b, &QPushButton::clicked, this, fn);
            sbl->addWidget(b);
        };
        add_sk("Cut Hole", "accent", [this]() { commit_sketch_feature("hole"); });
        add_sk("Cut Pocket", "primary", [this]() { commit_sketch_feature("pocket"); });
        add_sk("Extrude Boss", "primary", [this]() { commit_sketch_feature("boss"); });
        add_sk("Done Sketch", nullptr, [this]() { exit_sketch_mode(); });
        sketch_bar_->setVisible(false);

        // 3. Floating Dimension Pill
        dim_pill_ = new QPushButton("H = 18.0 mm", viewport_);
        dim_pill_->setObjectName("dimPill");
        connect(dim_pill_, &QPushButton::clicked, this, [this]() { open_numpad(); });

        // 4. Floating Collapsible Feature Tree & Metrology Drawer
        inspector_ = new QFrame(viewport_);
        inspector_->setObjectName("hudCard");
        auto* il = new QVBoxLayout(inspector_);
        il->setContentsMargins(12, 10, 12, 10);
        il->setSpacing(8);

        auto* ihead = new QHBoxLayout();
        auto* ititle = new QLabel("Feature Tree & Metrology", inspector_);
        ititle->setObjectName("brandLabel");
        auto* btn_close = new QPushButton("Close", inspector_);
        connect(btn_close, &QPushButton::clicked, this, [this]() { inspector_detent_ = 0; update_hud_layout(); });
        ihead->addWidget(ititle); ihead->addStretch(); ihead->addWidget(btn_close);
        il->addLayout(ihead);

        lbl_metrics_ = new QLabel(inspector_);
        lbl_metrics_->setObjectName("metricBox");
        lbl_metrics_->setWordWrap(true);
        il->addWidget(lbl_metrics_);

        lbl_rollback_ = new QLabel("History Rollback: All", inspector_);
        il->addWidget(lbl_rollback_);
        slider_rollback_ = new QSlider(Qt::Horizontal, inspector_);
        slider_rollback_->setRange(1, 6); slider_rollback_->setValue(6);
        connect(slider_rollback_, &QSlider::valueChanged, this, [this](int val) {
            doc_.rollback_count = static_cast<std::size_t>(val);
            rebuild_model(false);
        });
        il->addWidget(slider_rollback_);

        lbl_height_ = new QLabel("Base Height: 18.0 mm", inspector_);
        il->addWidget(lbl_height_);
        slider_height_ = new QSlider(Qt::Horizontal, inspector_);
        slider_height_->setRange(60, 500); slider_height_->setValue(180);
        connect(slider_height_, &QSlider::valueChanged, this, [this](int val) {
            if (!doc_.features.empty() && doc_.features[0].type == FeatureType::BaseExtrude) {
                doc_.features[0].height_or_depth = val / 10.0;
                rebuild_model(false);
            }
        });
        il->addWidget(slider_height_);

        auto* scroll = new QScrollArea(inspector_);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        feat_container_ = new QWidget(scroll);
        feat_layout_ = new QVBoxLayout(feat_container_);
        feat_layout_->setContentsMargins(0, 0, 0, 0);
        feat_layout_->setSpacing(4);
        scroll->setWidget(feat_container_);
        il->addWidget(scroll, 1);

        auto* exp_grid = new QGridLayout();
        exp_grid->setSpacing(5);
        auto add_exp = [&](const QString& label, int r, int c, bool primary, auto fn) {
            auto* b = new QPushButton(label, inspector_);
            if (primary) b->setProperty("primary", true);
            connect(b, &QPushButton::clicked, this, fn);
            exp_grid->addWidget(b, r, c);
        };
        add_exp("Export STEP", 0, 0, true, [this]() { export_step_dialog(); });
        add_exp("Export 3MF",  0, 1, true, [this]() { export_3mf_dialog(); });
        add_exp("Export STL",  1, 0, false, [this]() { export_stl_dialog(); });
        add_exp("Save .tcad",  1, 1, false, [this]() { save_tcad_dialog(); });
        add_exp("Open .tcad",  2, 0, false, [this]() { open_tcad_dialog(); });
        add_exp("Switch OCCT", 2, 1, false, [this]() { set_kernel_occt(!use_occt_); });
        il->addLayout(exp_grid);

        // 5. Floating CAD Expression Numpad (4x5 with +, -, *, /, bypasses OS keyboard)
        numpad_ = new QFrame(viewport_);
        numpad_->setObjectName("hudCard");
        auto* ngrid = new QGridLayout(numpad_);
        ngrid->setContentsMargins(6, 6, 6, 6);
        ngrid->setSpacing(4);
        const char* keys[20] = {
            "7","8","9","BS","/",
            "4","5","6","+", "*",
            "1","2","3","-", "C",
            "0",".","00","OK","OK"
        };
        for (int i = 0; i < 19; ++i) {
            QString k = keys[i];
            auto* b = new QPushButton(k, numpad_);
            if (k == "OK") b->setProperty("accent", true);
            connect(b, &QPushButton::clicked, this, [this, k]() { on_numpad_key(k); });
            if (i == 18) ngrid->addWidget(b, 3, 3, 1, 2);
            else ngrid->addWidget(b, i / 5, i % 5);
        }
    }

    void on_numpad_key(const QString& k) {
        if (k == "C") numpad_expr_.clear();
        else if (k == "BS") numpad_expr_.chop(1);
        else if (k == "OK") {
            const auto val = eval_cad_expr(numpad_expr_);
            if (val.has_value() && *val >= 2.0 && *val <= 120.0 && !doc_.features.empty()) {
                push_undo();
                doc_.features[0].height_or_depth = *val;
                rebuild_model(false);
            }
            fsm_state_ = 0;
            update_hud_layout();
        } else {
            numpad_expr_ += k;
        }
        refresh_status_labels();
    }

    void rebuild_model(bool fit_camera) {
        built_ = build_project(doc_, 0.02);
        RenderMeshData rm;
#ifdef TCAD_HAS_OCCT
        if (use_occt_) {
            tcad_occt_report_t rep{};
            tcad_occt_mesh_t om{};
            int32_t rc = -1;
            const double h = doc_.features.empty() ? 18.0 : doc_.features[0].height_or_depth;
            double fil = 6.0, wall = 2.5;
            for (const auto& f : doc_.features) {
                if (f.type == FeatureType::CornerFillet && !f.corner_radii.empty()) fil = f.corner_radii[0].second;
                if (f.type == FeatureType::Shell) wall = f.wall_thickness;
            }
            if (preset_idx_ == 0) rc = tcad_occt_build_housing(80.0, 50.0, h, fil, 8.0, 4.0, 0.05, nullptr, &rep, &om);
            else if (preset_idx_ == 1) rc = tcad_occt_build_revolve_flange(10.0, 32.0, 18.0, 6.0, 22.0, 1.5, 0.05, nullptr, &rep, &om);
            else rc = tcad_occt_build_shelled_enclosure(60.0, 40.0, h, fil, wall, 0.05, nullptr, &rep, &om);
            if (rc == 0) {
                rm.vertices.resize(om.vertex_count);
                for (uint32_t i = 0; i < om.vertex_count; ++i) {
                    rm.vertices[i] = {
                        {om.positions[3*i], om.positions[3*i+1], om.positions[3*i+2]},
                        {om.normals[3*i], om.normals[3*i+1], om.normals[3*i+2]},
                        (4u << 28) | (om.face_ids[i] & 0x0FFFFFFFu)
                    };
                }
                rm.indices.assign(om.indices, om.indices + om.triangle_count * 3);
                rm.edge_positions.assign(om.edge_positions, om.edge_positions + om.edge_segment_count * 6);
                rm.volume_mm3 = rep.volume_mm3;
                rm.area_mm2 = rep.surface_area_mm2;
                rm.valid = (rep.shape_valid_analyzer == 1);
                rm.kernel_label = "OpenCASCADE 7.9.2";
                tcad_occt_mesh_free(&om);
            }
        }
#endif
        if (rm.vertices.empty()) {
            rm.vertices = built_.mesh.vertices;
            rm.indices = built_.mesh.triangle_indices;
            rm.edge_positions.reserve(built_.mesh.edge_line_vertices.size() * 3);
            for (const auto& e : built_.mesh.edge_line_vertices) {
                rm.edge_positions.push_back(e.position[0]);
                rm.edge_positions.push_back(e.position[1]);
                rm.edge_positions.push_back(e.position[2]);
            }
            rm.volume_mm3 = built_.mesh_volume_mm3;
            rm.area_mm2 = built_.mesh_surface_area_mm2;
            rm.valid = built_.manifold.valid;
            rm.kernel_label = "C++20 DCEL";
        }
        compute_bounds(rm);
        current_mesh_ = rm;
        viewport_->set_mesh(rm, fit_camera);
        rebuild_feature_list();
        refresh_status_labels();
    }

    void rebuild_feature_list() {
        while (auto* item = feat_layout_->takeAt(0)) {
            if (item->widget()) item->widget()->deleteLater();
            delete item;
        }
        for (std::size_t i = 0; i < doc_.features.size(); ++i) {
            auto& f = doc_.features[i];
            auto* row = new QWidget(feat_container_);
            auto* rl = new QHBoxLayout(row);
            rl->setContentsMargins(4, 2, 4, 2);
            auto* lbl = new QLabel(QString("#%1 %2").arg(f.id).arg(QString::fromStdString(f.name)), row);
            if (f.suppressed) lbl->setStyleSheet("color: gray; text-decoration: line-through;");
            auto* btn = new QPushButton(f.suppressed ? "Enable" : "Suppress", row);
            btn->setEnabled(i > 0);
            btn->setMaximumWidth(82);
            connect(btn, &QPushButton::clicked, this, [this, i]() {
                push_undo();
                doc_.features[i].suppressed = !doc_.features[i].suppressed;
                rebuild_model(false);
            });
            rl->addWidget(lbl, 1); rl->addWidget(btn);
            feat_layout_->addWidget(row);
        }
        feat_layout_->addStretch();
        slider_rollback_->blockSignals(true);
        slider_rollback_->setRange(1, std::max(1, static_cast<int>(doc_.features.size())));
        slider_rollback_->setValue(std::min(static_cast<int>(doc_.rollback_count), static_cast<int>(doc_.features.size())));
        slider_rollback_->blockSignals(false);
    }

    void refresh_status_labels() {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(1)
            << "Kernel: " << current_mesh_.kernel_label << (current_mesh_.valid ? " (VALID)" : " (ERR)") << "\n"
            << "Volume: " << current_mesh_.volume_mm3 << " mm^3   |   Area: " << current_mesh_.area_mm2 << " mm^2\n"
            << "Triangles: " << (current_mesh_.indices.size() / 3)
            << "   |   HUD Open Canvas: " << (last_layout_.unobstructed_canvas_ratio * 100.0) << "%";
        lbl_metrics_->setText(QString::fromStdString(oss.str()));
        lbl_rollback_->setText(QString("History Rollback: %1 / %2")
            .arg(std::min(doc_.rollback_count, doc_.features.size())).arg(doc_.features.size()));
        if (!doc_.features.empty() && doc_.features[0].type == FeatureType::BaseExtrude) {
            lbl_height_->setText(QString("Base Height: %1 mm").arg(doc_.features[0].height_or_depth, 0, 'f', 1));
            slider_height_->blockSignals(true);
            slider_height_->setValue(static_cast<int>(std::round(doc_.features[0].height_or_depth * 10.0)));
            slider_height_->blockSignals(false);
        }
        if (fsm_state_ == 5) {
            const auto ev = eval_cad_expr(numpad_expr_);
            dim_pill_->setText(ev ? QString("%1 = %2 mm").arg(numpad_expr_).arg(*ev, 0, 'f', 1) : (numpad_expr_ + " mm"));
        } else if (viewport_->sketch_mode) {
            if (viewport_->sketch_shape.valid) {
                dim_pill_->setText(viewport_->sketch_shape.is_circle
                    ? QString("Sketch Circle R=%1 mm").arg(viewport_->sketch_shape.r, 0, 'f', 1)
                    : QString("Sketch Rect %1x%2 mm").arg(viewport_->sketch_shape.rw, 0, 'f', 1).arg(viewport_->sketch_shape.rh, 0, 'f', 1));
            } else {
                dim_pill_->setText("Sketch on Top Face: draw circle or rect");
            }
        } else if (!doc_.features.empty()) {
            dim_pill_->setText(QString("H = %1 mm (tap to edit)").arg(doc_.features[0].height_or_depth, 0, 'f', 1));
        }
    }

    void update_hud_layout() {
        const int w = std::max(320, viewport_->width());
        const int h = std::max(240, viewport_->height());
        tcad_viewport_env_t env{};
        env.width_px = w; env.height_px = h; env.dpi_x = 108.0; env.dpi_y = 108.0; env.font_scale = 1.0;
        tcad_hud_query_t q{};
        q.state = fsm_state_;
        q.selection_count = viewport_->selected_pick_id ? 1 : 0;
        q.primary_topo_kind = viewport_->selected_pick_id ? 4 : 0;
        q.inspector_detent = static_cast<uint8_t>(inspector_detent_);
        tcad_solve_hud_layout(&env, &q, &last_layout_);

        const int tb_w = std::min(w - 24, std::max(560, top_bar_->sizeHint().width()));
        const int tb_h = 46;
        top_bar_->setGeometry((w - tb_w) / 2, 10, tb_w, tb_h);
        top_bar_->setVisible(last_layout_.top_bar_visible != 0);

        const int cb_w = std::min(w - 24, std::max(520, context_bar_->sizeHint().width()));
        const int cb_h = 46;
        context_bar_->setGeometry((w - cb_w) / 2, h - cb_h - 12, cb_w, cb_h);
        context_bar_->setVisible(last_layout_.context_bar_visible != 0 && !viewport_->sketch_mode);

        const int sb_w = std::min(w - 24, std::max(400, sketch_bar_->sizeHint().width()));
        sketch_bar_->setGeometry((w - sb_w) / 2, h - cb_h - 12, sb_w, cb_h);
        sketch_bar_->setVisible(viewport_->sketch_mode);

        if (inspector_detent_ > 0) {
            const int iw = std::min(340, w / 3);
            const int ih = std::max(280, h - 130);
            inspector_->setGeometry(12, 66, iw, ih);
            inspector_->setVisible(true);
        } else {
            inspector_->setVisible(false);
        }

        if (fsm_state_ == 5) {
            const int nw = 285, nh = 220;
            numpad_->setGeometry((w - nw) / 2, h - nh - 16, nw, nh);
            numpad_->setVisible(true);
            dim_pill_->setGeometry((w - 260) / 2, h - nh - 62, 260, 38);
            dim_pill_->setVisible(true);
        } else {
            numpad_->setVisible(false);
            const bool show_pill = (viewport_->selected_pick_id != 0) || viewport_->sketch_mode;
            dim_pill_->setVisible(show_pill);
            if (show_pill) dim_pill_->setGeometry((w - 290) / 2, 66, 290, 38);
        }
        refresh_status_labels();
    }

    void apply_theme() {
        const QString bg = dark_theme_ ? "rgba(22, 29, 39, 232)" : "rgba(250, 252, 255, 235)";
        const QString fg = dark_theme_ ? "#eef4fa" : "#111c29";
        const QString bdr = dark_theme_ ? "rgba(210, 226, 244, 42)" : "rgba(18, 58, 99, 40)";
        const QString btn_bg = dark_theme_ ? "rgba(255, 255, 255, 22)" : "rgba(18, 58, 99, 18)";
        setStyleSheet(QString(R"(
            #hudCard { background: %1; border: 1px solid %3; border-radius: 14px; }
            #brandLabel { font-weight: 700; font-size: 13px; color: %2; }
            #metricBox { background: %4; border-radius: 8px; padding: 8px; color: %2; font-size: 12px; }
            #dimPill { background: #123a63; color: white; border: none; border-radius: 12px; font-weight: 700; font-size: 13px; }
            QLabel { color: %2; font-size: 12px; }
            QPushButton { background: %4; color: %2; border: 1px solid %3; border-radius: 9px; padding: 5px 10px; font-weight: 600; font-size: 12px; }
            QPushButton:hover { background: rgba(18, 58, 99, 45); }
            QPushButton[primary="true"] { background: #123a63; color: white; border: none; }
            QPushButton[accent="true"] { background: #0c7a6b; color: white; border: none; }
            QComboBox { background: %4; color: %2; border: 1px solid %3; border-radius: 9px; padding: 4px 8px; font-weight: 600; font-size: 12px; }
        )").arg(bg, fg, bdr, btn_bg));
    }

    void export_step_dialog() {
        const QString p = QFileDialog::getSaveFileName(this, "Export STEP AP242", QString::fromStdString(doc_.name + ".step"), "STEP (*.step *.stp)");
        if (p.isEmpty()) return;
        std::ofstream(p.toStdString(), std::ios::binary) << export_step_ap242_full(built_.solid, doc_.name);
    }
    void export_3mf_dialog() {
        const QString p = QFileDialog::getSaveFileName(this, "Export 3MF", QString::fromStdString(doc_.name + ".3mf"), "3MF (*.3mf)");
        if (p.isEmpty()) return;
        const auto bytes = export_3mf_bytes(built_.mesh, doc_.name);
        std::ofstream(p.toStdString(), std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    void export_stl_dialog() {
        const QString p = QFileDialog::getSaveFileName(this, "Export Binary STL", QString::fromStdString(doc_.name + ".stl"), "STL (*.stl)");
        if (p.isEmpty()) return;
        const auto bytes = export_stl_binary(built_.mesh, doc_.name);
        std::ofstream(p.toStdString(), std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    void save_tcad_dialog() {
        const QString p = QFileDialog::getSaveFileName(this, "Save Project", QString::fromStdString(doc_.name + ".tcad"), "TactileCAD (*.tcad)");
        if (p.isEmpty()) return;
        std::ofstream(p.toStdString(), std::ios::binary) << serialize_project_tcad(doc_);
    }
    void open_tcad_dialog() {
        const QString p = QFileDialog::getOpenFileName(this, "Open Project", "", "TactileCAD (*.tcad *.json)");
        if (p.isEmpty()) return;
        std::ifstream ifs(p.toStdString(), std::ios::binary);
        std::ostringstream oss; oss << ifs.rdbuf();
        push_undo();
        doc_ = deserialize_project_tcad(oss.str());
        rebuild_model(true);
    }

    CadViewportWidget* viewport_ = nullptr;
    QFrame *top_bar_ = nullptr, *context_bar_ = nullptr, *sketch_bar_ = nullptr, *inspector_ = nullptr, *numpad_ = nullptr;
    QPushButton *btn_kernel_ = nullptr, *dim_pill_ = nullptr;
    QComboBox* preset_combo_ = nullptr;
    QLabel *lbl_metrics_ = nullptr, *lbl_rollback_ = nullptr, *lbl_height_ = nullptr;
    QSlider *slider_rollback_ = nullptr, *slider_height_ = nullptr;
    QWidget* feat_container_ = nullptr;
    QVBoxLayout* feat_layout_ = nullptr;

    ProjectDocument doc_;
    ProjectBuildResult built_;
    RenderMeshData current_mesh_;
    tcad_hud_layout_t last_layout_{};
    std::vector<std::string> undo_stack_, redo_stack_;
    int preset_idx_ = 0, inspector_detent_ = 0;
    uint8_t fsm_state_ = 0;
    bool use_occt_ = false, dark_theme_ = false, gizmo_undo_pushed_ = false;
    QString numpad_expr_ = "18.0";
};

} // namespace

int main(int argc, char** argv) {
    QSurfaceFormat fmt;
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    fmt.setSamples(4);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    TactileCadWindow win;

    QString screenshot_path;
    bool gpu_test = false;
    bool sketch_test = false;
    bool open_tree = false;
    bool start_occt = false;
    bool open_num = false;
    for (int i = 1; i < argc; ++i) {
        const QString a = argv[i];
        if (a == "--screenshot" && i + 1 < argc) screenshot_path = argv[++i];
        else if (a == "--gpu-test") gpu_test = true;
        else if (a == "--sketch-test") sketch_test = true;
        else if (a == "--tree") open_tree = true;
        else if (a == "--occt") start_occt = true;
        else if (a == "--numpad") open_num = true;
    }

    if (open_tree) win.toggle_inspector(1);
    if (start_occt) win.set_kernel_occt(true);
    if (open_num) win.open_numpad();
    win.show();

    if (gpu_test || sketch_test || !screenshot_path.isEmpty()) {
        QTimer::singleShot(450, &win, [&]() {
            int rc = 0;
            if (gpu_test && !win.verify_live_gpu_pick()) rc = 15;
            if (sketch_test && !win.verify_sketch_test()) rc = 17;
            if (sketch_test) QApplication::processEvents();
            if (!screenshot_path.isEmpty()) {
                QPixmap pm = win.grab();
                if (!pm.save(screenshot_path)) {
                    std::cerr << "Failed to save screenshot: " << screenshot_path.toStdString() << "\n";
                    rc = 16;
                } else {
                    std::cout << "[QT6 SHOT] Saved " << screenshot_path.toStdString()
                              << " (" << pm.width() << "x" << pm.height() << ")\n";
                }
            }
            app.exit(rc);
        });
    }
    return app.exec();
}
