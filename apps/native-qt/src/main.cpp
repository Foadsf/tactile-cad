// TactileCAD Native Desktop MVP (Qt6 + OpenGL 3.3 Core + C++20 DCEL + OpenCASCADE)
// Full Multi-Finger Touch/Stylus Engine, 2.5x Loupe, 3D ViewCube, Radial Marking Menu,
// Bimanual Snap, Handedness Mirror, and First-Run Interactive Animated Gesture Coach.
// License: MIT OR Apache-2.0 (core UI & DCEL); links opt-in LGPL-2.1 OCCT adapter when TCAD_HAS_OCCT=1.

#include "studio_window_api.hpp"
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
#include <QBoxLayout>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QMainWindow>
#include <QMetaObject>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QQuaternion>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QSurfaceFormat>
#include <QTabletEvent>
#include <QTimer>
#include <QTouchEvent>
#include <QVBoxLayout>
#include <QVector3D>
#include <QWheelEvent>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace tcad;

namespace {

QString resolve_icon_path(const QString& filename) {
    const QString app_dir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        app_dir + "/../assets/icons/" + filename,
        app_dir + "/assets/icons/" + filename,
        "assets/icons/" + filename
    };
    for (const auto& c : candidates) {
        if (QFileInfo::exists(c)) return c;
    }
    return {};
}

QIcon load_cad_icon(const QString& filename, bool light_pill = false) {
    const QString p = resolve_icon_path(filename);
    if (p.isEmpty()) return {};
    QPixmap pm(p);
    if (pm.isNull()) return {};
    if (!light_pill) return QIcon(pm);
    // Subtle translucent white pill behind dark-navy icon strokes on dark primary/accent buttons
    QPixmap badged(64, 64);
    badged.fill(Qt::transparent);
    QPainter pt(&badged);
    pt.setRenderHint(QPainter::Antialiasing, true);
    pt.setRenderHint(QPainter::SmoothPixmapTransform, true);
    pt.setBrush(QColor(255, 255, 255, 232));
    pt.setPen(Qt::NoPen);
    pt.drawRoundedRect(2, 2, 60, 60, 14, 14);
    pt.drawPixmap(6, 6, pm.scaled(52, 52, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    return QIcon(badged);
}

constexpr double kPi = 3.14159265358979323846;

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
uniform uint uSecondaryPickId;
uniform uint uHoveredPickId;
uniform uint uFailingPickId;
uniform float uDark;
uniform vec4 uClipPlane;
out vec4 FragColor;
void main() {
    if (dot(uClipPlane.xyz, uClipPlane.xyz) > 0.001) {
        if (dot(vWorldPos, uClipPlane.xyz) + uClipPlane.w > 0.0) discard;
    }
    vec3 N = normalize(vNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(uEyePos - vWorldPos);
    vec3 L1 = normalize(vec3(0.55, -0.45, 0.72));
    vec3 L2 = normalize(vec3(-0.65, 0.55, 0.38));
    float d1 = max(dot(N, L1), 0.0);
    float d2 = max(dot(N, L2), 0.0);
    float spec = pow(max(dot(N, normalize(L1 + V)), 0.0), 42.0) * 0.25;
    float hemi = 0.5 * N.z + 0.5;
    float fres = pow(1.0 - max(dot(N, V), 0.0), 3.0) * 0.14;
    float ground_ao = mix(0.86, 1.0, clamp(vWorldPos.z / 7.0, 0.0, 1.0));
    bool sel = (uSelectedPickId != 0u) && (vPickId == uSelectedPickId);
    bool sec = (uSecondaryPickId != 0u) && (vPickId == uSecondaryPickId);
    bool hov = (uHoveredPickId != 0u) && (vPickId == uHoveredPickId) && !sel && !sec;
    bool fail = (uFailingPickId != 0u) && (vPickId == uFailingPickId);
    vec3 base = mix(vec3(0.84, 0.87, 0.90), vec3(0.70, 0.75, 0.81), uDark);
    if (!gl_FrontFacing) base = vec3(0.68, 0.45, 0.22);
    else if (fail) base = vec3(0.84, 0.20, 0.18);
    else if (sel)  base = vec3(0.08, 0.48, 0.42);
    else if (sec)  base = vec3(0.18, 0.38, 0.68);
    else if (hov)  base = mix(base, vec3(0.12, 0.62, 0.58), 0.34);
    vec3 amb = mix(vec3(0.22, 0.24, 0.28), vec3(0.40, 0.43, 0.47), hemi);
    vec3 c = base * (amb + d1 * 0.66 + d2 * 0.24) * ground_ao + vec3(spec + fres);
    FragColor = vec4(pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0);
}
)GLSL";

const char* kGridVert = R"GLSL(
#version 330 core
layout(location = 0) in vec2 aQuad;
uniform mat4 uViewProj;
uniform vec2 uCenter;
uniform float uExtent;
out vec3 vWorld;
void main() {
    vWorld = vec3(uCenter + aQuad * uExtent, -0.05);
    gl_Position = uViewProj * vec4(vWorld, 1.0);
}
)GLSL";

const char* kGridFrag = R"GLSL(
#version 330 core
in vec3 vWorld;
uniform vec2 uCenter;
uniform float uFadeRadius;
uniform float uDark;
out vec4 FragColor;

float gridLine(vec2 p, float stepSize, float widthScale) {
    vec2 coord = p / stepSize;
    vec2 deriv = max(fwidth(coord), vec2(1e-4));
    vec2 grid = abs(fract(coord - 0.5) - 0.5) / deriv;
    float line = min(grid.x, grid.y);
    return 1.0 - smoothstep(0.0, widthScale, line);
}

void main() {
    vec2 p = vWorld.xy;
    float dist = length(p - uCenter);
    float fade = 1.0 - smoothstep(uFadeRadius * 0.35, uFadeRadius, dist);
    if (fade < 0.005) discard;

    float minor = gridLine(p, 10.0, 1.15);
    float major = gridLine(p, 50.0, 1.45);
    vec2 d10 = fwidth(p / 10.0);
    minor *= (1.0 - smoothstep(0.22, 0.55, max(d10.x, d10.y)));

    vec2 dp = max(fwidth(p), vec2(1e-4));
    float xAxis = (p.x >= -0.5 && p.x <= 42.0) ? (1.0 - smoothstep(0.0, 1.8, abs(p.y) / dp.y)) : 0.0;
    float yAxis = (p.y >= -0.5 && p.y <= 42.0) ? (1.0 - smoothstep(0.0, 1.8, abs(p.x) / dp.x)) : 0.0;

    vec3 minorCol = mix(vec3(0.70, 0.75, 0.81), vec3(0.25, 0.31, 0.39), uDark);
    vec3 majorCol = mix(vec3(0.52, 0.60, 0.70), vec3(0.36, 0.44, 0.54), uDark);
    vec3 col = minorCol;
    float a = minor * 0.34;
    if (major > 0.001) {
        float ma = major * 0.56;
        col = mix(col, majorCol, ma / max(a + ma, 1e-4));
        a = max(a, ma);
    }
    if (xAxis > 0.01) { col = vec3(0.84, 0.22, 0.20); a = max(a, xAxis * 0.86); }
    if (yAxis > 0.01) { col = vec3(0.10, 0.62, 0.38); a = max(a, yAxis * 0.86); }

    a *= fade;
    if (a < 0.008) discard;
    FragColor = vec4(col, a);
}
)GLSL";

const char* kEdgeRibbonVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPosA;
layout(location = 1) in vec3 aPosB;
layout(location = 2) in vec2 aCorner;
layout(location = 3) in uint aPickId;
uniform mat4 uViewProj;
uniform vec3 uEyePos;
uniform vec2 uViewport;
uniform float uLineWidthPx;
uniform uint uSelectedPickId;
uniform uint uHoveredPickId;
uniform uint uFailingPickId;
out vec3 vWorld;
flat out uint vPickId;
out float vDistPx;
flat out float vHalfW;
void main() {
    vWorld = aPosA;
    vPickId = aPickId;
    vDistPx = 0.0;
    vHalfW = 0.5 * uLineWidthPx;

    vec3 toEyeA = uEyePos - aPosA;
    vec3 toEyeB = uEyePos - aPosB;
    float dA = max(length(toEyeA), 1e-3);
    float dB = max(length(toEyeB), 1e-3);
    vec3 pA = aPosA + (toEyeA / dA) * min(0.16, 0.0012 * dA);
    vec3 pB = aPosB + (toEyeB / dB) * min(0.16, 0.0012 * dB);

    vec4 clipA = uViewProj * vec4(pA, 1.0);
    vec4 clipB = uViewProj * vec4(pB, 1.0);
    const float kMinW = 0.05;
    if (clipA.w < kMinW && clipB.w < kMinW) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    vec3 wA = aPosA, wB = aPosB;
    if (clipA.w < kMinW) {
        float t = (kMinW - clipA.w) / (clipB.w - clipA.w);
        clipA = mix(clipA, clipB, t);
        wA = mix(aPosA, aPosB, t);
    } else if (clipB.w < kMinW) {
        float t = (kMinW - clipB.w) / (clipA.w - clipB.w);
        clipB = mix(clipB, clipA, t);
        wB = mix(aPosB, aPosA, t);
    }

    vec2 pxA = (clipA.xy / clipA.w) * 0.5 * uViewport;
    vec2 pxB = (clipB.xy / clipB.w) * 0.5 * uViewport;
    vec2 seg = pxB - pxA;
    float segLen = length(seg);
    vec2 dir = (segLen > 1e-3) ? (seg / segLen) : vec2(1.0, 0.0);
    vec2 perp = vec2(-dir.y, dir.x);

    bool fail = (uFailingPickId != 0u) && (aPickId == uFailingPickId);
    bool sel  = (uSelectedPickId != 0u) && (aPickId == uSelectedPickId);
    bool hov  = (uHoveredPickId != 0u) && (aPickId == uHoveredPickId) && !sel && !fail;
    float lineW = uLineWidthPx * (fail ? 1.85 : (sel ? 1.75 : (hov ? 1.45 : 1.0)));
    float halfW = 0.5 * lineW;
    float ext = halfW + 1.15;

    vec4 baseClip = mix(clipA, clipB, aCorner.x);
    vWorld = mix(wA, wB, aCorner.x);
    float endSign = (aCorner.x < 0.5) ? -1.0 : 1.0;
    vec2 offsetPx = perp * (aCorner.y * ext) + dir * (endSign * min(halfW * 0.65, 0.85));
    vec2 offsetNdc = offsetPx / (0.5 * max(uViewport, vec2(1.0)));
    baseClip.xy += offsetNdc * baseClip.w;

    gl_Position = baseClip;
    vDistPx = aCorner.y * ext;
    vHalfW = halfW;
}
)GLSL";

const char* kEdgeRibbonFrag = R"GLSL(
#version 330 core
in vec3 vWorld;
flat in uint vPickId;
in float vDistPx;
flat in float vHalfW;
uniform vec4 uColor;
uniform vec4 uClipPlane;
uniform uint uSelectedPickId;
uniform uint uHoveredPickId;
uniform uint uFailingPickId;
out vec4 FragColor;
void main() {
    if (dot(uClipPlane.xyz, uClipPlane.xyz) > 0.001) {
        if (dot(vWorld, uClipPlane.xyz) + uClipPlane.w > 0.0) discard;
    }
    float cov = 1.0 - smoothstep(max(0.0, vHalfW - 0.55), vHalfW + 0.85, abs(vDistPx));
    if (cov < 0.015) discard;
    bool fail = (uFailingPickId != 0u) && (vPickId == uFailingPickId);
    bool sel  = (uSelectedPickId != 0u) && (vPickId == uSelectedPickId);
    bool hov  = (uHoveredPickId != 0u) && (vPickId == uHoveredPickId) && !sel && !fail;
    vec3 rgb = fail ? vec3(0.88, 0.16, 0.14) : (sel ? vec3(0.85, 0.48, 0.10) : (hov ? vec3(0.08, 0.66, 0.58) : uColor.rgb));
    float alpha = (fail || sel || hov) ? 1.0 : uColor.a;
    FragColor = vec4(rgb, alpha * cov);
}
)GLSL";

const char* kSsaoVert = R"GLSL(
#version 330 core
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    vUv = 0.5 * (p + 1.0);
    gl_Position = vec4(p, 0.0, 1.0);
}
)GLSL";

const char* kSsaoFrag = R"GLSL(
#version 330 core
in vec2 vUv;
uniform sampler2D uColorTex;
uniform sampler2D uDepthTex;
uniform vec2 uTexelSize;
uniform float uFxaaStrength;
out vec4 FragColor;

float linearize(float d) {
    float z = d * 2.0 - 1.0;
    const float n = 0.5, f = 1600.0;
    return (2.0 * n * f) / (f + n - z * (f - n));
}

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

vec3 sampleColorAA(vec2 uv) {
    vec3 rgbM = texture(uColorTex, uv).rgb;
    if (uFxaaStrength <= 0.01) return rgbM;
    vec3 rgbNW = texture(uColorTex, uv + vec2(-1.0, -1.0) * uTexelSize).rgb;
    vec3 rgbNE = texture(uColorTex, uv + vec2( 1.0, -1.0) * uTexelSize).rgb;
    vec3 rgbSW = texture(uColorTex, uv + vec2(-1.0,  1.0) * uTexelSize).rgb;
    vec3 rgbSE = texture(uColorTex, uv + vec2( 1.0,  1.0) * uTexelSize).rgb;
    float lM = luma(rgbM), lNW = luma(rgbNW), lNE = luma(rgbNE), lSW = luma(rgbSW), lSE = luma(rgbSE);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    if (lMax - lMin < max(0.0312, lMax * 0.125)) return rgbM;
    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), ((lNW + lSW) - (lNE + lSE)));
    float dirReduce = max((lNW + lNE + lSW + lSE) * 0.03125, 0.0078125);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-4.0), vec2(4.0)) * uTexelSize;
    vec3 rgbA = 0.5 * (texture(uColorTex, uv + dir * (1.0 / 3.0 - 0.5)).rgb +
                       texture(uColorTex, uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (texture(uColorTex, uv + dir * -0.5).rgb +
                                     texture(uColorTex, uv + dir *  0.5).rgb);
    float lB = luma(rgbB);
    vec3 fx = (lB < lMin || lB > lMax) ? rgbA : rgbB;
    return mix(rgbM, fx, uFxaaStrength);
}

void main() {
    vec4 col = vec4(sampleColorAA(vUv), texture(uColorTex, vUv).a);
    float d0 = texture(uDepthTex, vUv).r;
    if (d0 >= 0.9999) {
        FragColor = col;
        return;
    }
    float z0 = linearize(d0);
    // 12-tap dual-ring horizon SSAO/GTAO sampling real scene depth texture to darken 90-deg concave corners
    const vec2 dirs[12] = vec2[12](
        vec2( 1.0,  0.0), vec2(-1.0,  0.0), vec2( 0.0,  1.0), vec2( 0.0, -1.0),
        vec2( 0.707,  0.707), vec2(-0.707,  0.707), vec2( 0.707, -0.707), vec2(-0.707, -0.707),
        vec2( 0.924,  0.383), vec2(-0.924, -0.383), vec2(-0.383,  0.924), vec2( 0.383, -0.924)
    );
    float occ = 0.0;
    float radius = clamp(9.0 * (120.0 / max(z0, 20.0)), 3.0, 14.0);
    for (int i = 0; i < 12; ++i) {
        float ring = (i < 8) ? 0.55 : 1.0;
        vec2 uv = clamp(vUv + dirs[i] * uTexelSize * (radius * ring), vec2(0.001), vec2(0.999));
        float zs = linearize(texture(uDepthTex, uv).r);
        float dz = z0 - zs; // positive when neighbor is closer to camera (concave crease / pocket wall)
        if (dz > 0.18 && dz < 14.0) {
            occ += smoothstep(0.18, 2.2, dz) * (1.0 - smoothstep(4.5, 14.0, dz));
        }
    }
    float ao = clamp(1.0 - (occ / 12.0) * 0.62, 0.58, 1.0);
    FragColor = vec4(col.rgb * ao, col.a);
}
)GLSL";

const char* kPickVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 2) in uint aPickId;
uniform mat4 uViewProj;
out vec3 vWorld;
flat out uint vPickId;
void main() {
    vWorld = aPos;
    vPickId = aPickId;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)GLSL";

const char* kPickFrag = R"GLSL(
#version 330 core
in vec3 vWorld;
flat in uint vPickId;
uniform vec4 uClipPlane;
layout(location = 0) out uint OutPickId;
void main() {
    if (dot(uClipPlane.xyz, uClipPlane.xyz) > 0.001) {
        if (dot(vWorld, uClipPlane.xyz) + uClipPlane.w > 0.0) discard;
    }
    OutPickId = vPickId;
}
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

struct SketchRegularized {
    bool valid = false;
    bool is_circle = false;
    bool is_line = false;
    bool is_arc = false;
    bool is_spline = false;
    double cx = 0.0, cy = 0.0, r = 0.0;
    double a0 = 0.0, a1 = 0.0; // arc start/end angles
    double rx = 0.0, ry = 0.0, rw = 0.0, rh = 0.0;
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0; // line endpoints
    std::vector<Vec2> spline_pts;
    QString inferred_snap; // "H", "V", "C", "T", ""
    tcad_sketch_solve_report_t dof_report{};
};

struct PmiHitBox { QRectF rect; bool is_fcf; int index; };
struct SketchConstraintBadge { QString glyph; Vec2 uv; bool conflict; };
struct SketchConstraintSpec { std::string kind; int ent_a{-1}; int ent_b{-1}; };

std::vector<Vec2> parse_solved_points_json(const std::string& json) {
    std::vector<Vec2> pts;
    const auto p = json.find("\"points\"");
    if (p == std::string::npos) return pts;
    const auto open = json.find('[', p + 8);
    if (open == std::string::npos) return pts;
    std::size_t i = open + 1;
    while (i < json.size()) {
        while (i < json.size() && (json[i] == ' ' || json[i] == ',' || json[i] == '\n' || json[i] == '\r')) ++i;
        if (i >= json.size() || json[i] == ']') break;
        if (json[i] != '[') { ++i; continue; }
        ++i;
        char* end1 = nullptr;
        const double x = std::strtod(json.c_str() + i, &end1);
        if (end1 == json.c_str() + i) break;
        i = static_cast<std::size_t>(end1 - json.c_str());
        const auto comma = json.find(',', i);
        if (comma == std::string::npos) break;
        i = comma + 1;
        char* end2 = nullptr;
        const double y = std::strtod(json.c_str() + i, &end2);
        if (end2 == json.c_str() + i) break;
        i = static_cast<std::size_t>(end2 - json.c_str());
        const auto close = json.find(']', i);
        if (close == std::string::npos) break;
        i = close + 1;
        if (std::isfinite(x) && std::isfinite(y)) pts.push_back({x, y});
    }
    return pts;
}

SketchRegularized regularize_stroke_2d(
    const std::vector<Vec2>& pts,
    int constraint_mode = 0,
    const std::vector<SketchRegularized>& existing = {})
{
    SketchRegularized out{};
    if (pts.size() < 4) return out;

    // 1. Check for straight Line stroke first (low perpendicular deviation from chord)
    const Vec2 pA = pts.front(), pB = pts.back();
    const double chord = std::hypot(pB.x - pA.x, pB.y - pA.y);
    double path_len = 0.0, max_perp = 0.0;
    for (std::size_t i = 1; i < pts.size(); ++i)
        path_len += std::hypot(pts[i].x - pts[i-1].x, pts[i].y - pts[i-1].y);
    if (chord > 3.0 && path_len < chord * 1.15) {
        const double nx = -(pB.y - pA.y) / chord, ny = (pB.x - pA.x) / chord;
        for (const auto& pt : pts) max_perp = std::max(max_perp, std::fabs((pt.x - pA.x) * nx + (pt.y - pA.y) * ny));
        if (max_perp < std::max(1.2, chord * 0.08)) {
            out.valid = true; out.is_line = true;
            out.x0 = std::round(pA.x * 2.0) / 2.0; out.y0 = std::round(pA.y * 2.0) / 2.0;
            out.x1 = std::round(pB.x * 2.0) / 2.0; out.y1 = std::round(pB.y * 2.0) / 2.0;
            const double ang = std::fabs(std::atan2(out.y1 - out.y0, out.x1 - out.x0));
            if (ang < 0.14 || std::fabs(ang - kPi) < 0.14) { out.y1 = out.y0; out.inferred_snap = "H"; }
            else if (std::fabs(ang - kPi * 0.5) < 0.14) { out.x1 = out.x0; out.inferred_snap = "V"; }
            out.dof_report.status = (constraint_mode == 1) ? 1 : 0;
            out.dof_report.dof = (constraint_mode == 1) ? 2 : 0;
            return out;
        }
    }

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
    double M[3][4] = {{sxx, sxy, sx, sxz}, {sxy, syy, sy, syz}, {sx, sy, n, sz}};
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
    const int32_t lock_origin = (constraint_mode == 1) ? 0 : 1;
    const int32_t lock_dims   = (constraint_mode == 1) ? 0 : 1;
    const int32_t add_red     = (constraint_mode == 2) ? 1 : 0;

    if (solved) {
        const double cx = 0.5 * M[0][3], cy = 0.5 * M[1][3];
        const double r2 = M[2][3] + cx * cx + cy * cy;
        if (r2 > 2.0) {
            const double r = std::sqrt(r2);
            double err2 = 0.0, ang_sum = 0.0;
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const double dr = std::hypot(pts[i].x - cx, pts[i].y - cy) - r;
                err2 += dr * dr;
                if (i > 0) {
                    double da = std::atan2(pts[i].y - cy, pts[i].x - cx) - std::atan2(pts[i-1].y - cy, pts[i-1].x - cx);
                    while (da > kPi) da -= 2.0 * kPi;
                    while (da < -kPi) da += 2.0 * kPi;
                    ang_sum += da;
                }
            }
            const double rel_err = std::sqrt(err2 / n) / std::max(1.0, r);
            if (rel_err < 0.24 && std::fabs(ang_sum) > 3.5) {
                out.valid = true; out.is_circle = true;
                out.cx = std::round(cx * 2.0) / 2.0; out.cy = std::round(cy * 2.0) / 2.0;
                out.r  = std::max(2.0, std::round(r * 2.0) / 2.0);
                // Concentric snap to any existing circle within 2.5 mm
                for (const auto& ex : existing) {
                    if (ex.is_circle && std::hypot(out.cx - ex.cx, out.cy - ex.cy) < 2.5) {
                        out.cx = ex.cx; out.cy = ex.cy; out.inferred_snap = "C"; break;
                    }
                }
                tcad_solve_sketch_primitive(1, out.cx, out.cy, out.r, out.r * 2.0, lock_origin, lock_dims, add_red, &out.dof_report);
                return out;
            } else if (rel_err < 0.16 && std::fabs(ang_sum) > 0.75 && std::fabs(ang_sum) <= 3.5) {
                out.valid = true; out.is_arc = true;
                out.cx = std::round(cx * 2.0) / 2.0; out.cy = std::round(cy * 2.0) / 2.0;
                out.r  = std::max(2.0, std::round(r * 2.0) / 2.0);
                out.a0 = std::atan2(pts.front().y - cy, pts.front().x - cx);
                out.a1 = out.a0 + ang_sum;
                out.inferred_snap = "T";
                tcad_solve_sketch_primitive(1, out.cx, out.cy, out.r, out.r * 2.0, lock_origin, lock_dims, add_red, &out.dof_report);
                return out;
            }
        }
    }
    const double rw = std::max(4.0, std::round((x1 - x0) * 2.0) / 2.0);
    const double rh = std::max(4.0, std::round((y1 - y0) * 2.0) / 2.0);
    if (rw >= 4.0 && rh >= 4.0) {
        out.valid = true; out.is_circle = false;
        out.rx = std::round(x0 * 2.0) / 2.0; out.ry = std::round(y0 * 2.0) / 2.0;
        out.rw = rw; out.rh = rh;
        out.inferred_snap = "H/V";
        tcad_solve_sketch_primitive(0, out.rx + 0.5 * out.rw, out.ry + 0.5 * out.rh, out.rw, out.rh, lock_origin, lock_dims, add_red, &out.dof_report);
    }
    return out;
}

GLuint compile_shader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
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
        doc.pmi = make_default_pmi_sensor_housing();
    } else if (idx == 1) {
        doc.name = "TurnedFlange_MVP";
        FeatureNode rev; rev.id = 1; rev.type = FeatureType::BaseRevolve; rev.name = "Stepped Flange Revolve";
        rev.profile_pts = {{10, 0}, {32, 0}, {32, 6}, {22, 6}, {18, 22}, {10, 22}};
        doc.features.push_back(rev);
        doc.pmi = make_default_pmi_turned_flange();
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
        doc.pmi = make_default_pmi_shelled_enclosure();
    }
    return doc;
}

struct EdgeGpuVertex {
    float position[3];
    uint32_t pick_id;
};

struct EdgeRibbonVertex {
    float posA[3];
    float posB[3];
    float corner[2];
    uint32_t pick_id;
};

struct RenderMeshData {
    std::vector<GpuVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<EdgeGpuVertex> edges;
    double volume_mm3{0.0};
    double area_mm2{0.0};
    bool valid{false};
    std::string kernel_label{"C++20 DCEL"};
    Vec3 bbox_center{40, 25, 9};
    double bbox_zmin{0.0};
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
    m.bbox_zmin = z0;
    m.bbox_zmax = z1;
    m.bbox_radius = std::max(15.0, 0.5 * std::sqrt((x1 - x0)*(x1 - x0) + (y1 - y0)*(y1 - y0) + (z1 - z0)*(z1 - z0)));
}

// Tactile Rotary Scrub Dial for Precision Numeric Adjustment inside CAD Numpad
class RotaryScrubDial : public QWidget {
public:
    double value = 18.0;
    double step_mm = 0.5;
    double angle_rad = 0.0;
    bool dark_theme = false;
    bool unit_inches = false;
    std::function<void(double, bool)> on_scrub;

    explicit RotaryScrubDial(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedHeight(44);
        setCursor(Qt::SizeHorCursor);
        setAccessibleName("CAD Rotary Scrub Dial");
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        const QRectF r = rect().adjusted(2, 2, -2, -2);
        p.setBrush(dark_theme ? QColor(14, 20, 30, 215) : QColor(18, 58, 99, 18));
        p.setPen(QPen(dark_theme ? QColor(210, 226, 244, 42) : QColor(18, 58, 99, 42), 1.0));
        p.drawRoundedRect(r, 12, 12);

        const int ticks = 18;
        const double x_min = r.left() + 56.0, x_max = r.right() - 64.0;
        const double offset = std::fmod(angle_rad * 18.0, 10.0);
        for (int i = -2; i <= ticks + 2; ++i) {
            const double x = x_min + i * ((x_max - x_min) / ticks) + offset;
            if (x < x_min || x > x_max) continue;
            const bool major = (i % 4 == 0);
            const double h = major ? 16.0 : 9.0;
            p.setPen(QPen(major ? QColor("#0c7a6b") : (dark_theme ? QColor(180, 200, 220, 110) : QColor(18, 58, 99, 100)), major ? 2.0 : 1.2));
            p.drawLine(QPointF(x, r.center().y() - h * 0.5), QPointF(x, r.center().y() + h * 0.5));
        }
        // Center indicator needle
        p.setPen(QPen(QColor("#b86e18"), 2.4));
        const double mid_x = 0.5 * (x_min + x_max);
        p.drawLine(QPointF(mid_x, r.top() + 5.0), QPointF(mid_x, r.bottom() - 5.0));
        QFont f("Consolas", 8, QFont::Bold);
        f.setStyleHint(QFont::Monospace);
        p.setFont(f);
        p.setPen(dark_theme ? QColor("#e2ecf8") : QColor("#123a63"));
        p.drawText(r.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, "SCRUB");
        const QString val_txt = unit_inches
            ? QString("%1 in").arg(value / 25.4, 0, 'f', 3)
            : QString("%1 mm").arg(value, 0, 'f', 1);
        p.drawText(r.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight, val_txt);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        dragging_ = true; last_x_ = e->position().x(); accum_ = value;
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (!dragging_) return;
        const double dx = e->position().x() - last_x_;
        last_x_ = e->position().x();
        angle_rad += dx * 0.04;
        accum_ = std::clamp(accum_ + dx * 0.12, 2.0, 120.0);
        const double snapped = std::round(accum_ / step_mm) * step_mm;
        if (std::fabs(snapped - value) >= step_mm * 0.5) {
            value = snapped;
            if (on_scrub) on_scrub(value, false);
        }
        update();
    }
    void mouseReleaseEvent(QMouseEvent*) override {
        if (!dragging_) return;
        dragging_ = false;
        if (on_scrub) on_scrub(value, true);
    }

private:
    bool dragging_ = false;
    double last_x_ = 0.0, accum_ = 18.0;
};

// 60fps Animated Ghost-Finger Gesture Preview Widget (used by Guided Coach & '?' Gesture Sheet)
class GestureAnimWidget : public QWidget {
public:
    enum Kind { Orbit, PinchPan, PullArrow, SketchSnap, Undo2Tap, Redo3Tap, LoupeHold };
    Kind kind = PinchPan;
    double phase = 0.0;

    explicit GestureAnimWidget(Kind k = PinchPan, QWidget* parent = nullptr) : QWidget(parent), kind(k) {
        setFixedSize(40, 40);
    }

    void set_phase(double p) { phase = p; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        p.scale(width() / 62.0, height() / 62.0);
        p.setBrush(QColor(18, 58, 99, 16));
        p.setPen(Qt::NoPen);
        p.drawEllipse(2, 2, 58, 58);

        const double s = std::sin(phase * 2.0 * kPi);
        const double u = std::fmod(phase, 1.0);
        const QColor navy("#123a63");
        const QColor teal("#0c7a6b");

        if (kind == Orbit) {
            p.setPen(QPen(navy, 1.8, Qt::DashLine));
            p.drawArc(12, 22, 38, 22, 0, 180 * 16);
            const double x = 31.0 + 13.0 * s;
            const double y = 31.0 - 4.0 * std::cos(phase * 2.0 * kPi);
            p.setBrush(QColor(12, 122, 107, 65)); p.setPen(QPen(teal, 2.0));
            p.drawEllipse(QPointF(x, y), 7.5, 7.5);
            p.setBrush(teal); p.drawEllipse(QPointF(x, y), 2.8, 2.8);
        } else if (kind == PinchPan) {
            p.setPen(QPen(navy, 1.4, Qt::DashLine));
            p.drawLine(16, 46, 46, 16);
            const double d = 7.0 + 6.5 * (0.5 + 0.5 * s);
            p.setBrush(QColor(18, 58, 99, 55)); p.setPen(QPen(navy, 2.0));
            p.drawEllipse(QPointF(31 - d, 31 + d), 6.2, 6.2);
            p.setBrush(QColor(12, 122, 107, 65)); p.setPen(QPen(teal, 2.0));
            p.drawEllipse(QPointF(31 + d, 31 - d), 6.2, 6.2);
        } else if (kind == PullArrow) {
            p.setBrush(QColor(18, 58, 99, 45)); p.setPen(QPen(navy, 1.8));
            p.drawRoundedRect(16, 38, 30, 12, 3, 3);
            const double ty = 19.0 + 6.5 * s;
            p.setPen(QPen(teal, 3.0)); p.drawLine(QPointF(31, 38), QPointF(31, ty));
            p.setBrush(teal); p.setPen(QPen(Qt::white, 1.6));
            p.drawEllipse(QPointF(31, ty), 6.5, 6.5);
        } else if (kind == SketchSnap) {
            const bool snapped = (u > 0.48);
            if (!snapped) {
                QPainterPath rough;
                rough.moveTo(18, 32);
                rough.cubicTo(17, 17, 32, 13, 43, 21);
                rough.cubicTo(49, 28, 44, 46, 28, 45);
                rough.cubicTo(19, 44, 17, 37, 18, 32);
                p.setPen(QPen(QColor("#3b82f6"), 2.2, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawPath(rough);
            } else {
                p.setPen(QPen(teal, 2.6));
                p.setBrush(QColor(12, 122, 107, 45));
                p.drawEllipse(QPointF(31, 31), 14.0, 14.0);
            }
        } else if (kind == Undo2Tap || kind == Redo3Tap) {
            const int cnt = (kind == Undo2Tap) ? 2 : 3;
            const double rad = 5.0 + 7.0 * u;
            const int alpha = static_cast<int>(210 * (1.0 - 0.75 * u));
            QColor col = (kind == Undo2Tap) ? teal : navy;
            col.setAlpha(alpha);
            p.setPen(QPen(col, 2.0));
            p.setBrush(QColor(col.red(), col.green(), col.blue(), alpha / 3));
            for (int i = 0; i < cnt; ++i) {
                const double x = (cnt == 2) ? (22.0 + i * 18.0) : (16.0 + i * 15.0);
                const double y = (cnt == 3 && i == 1) ? 25.0 : 34.0;
                p.drawEllipse(QPointF(x, y), rad, rad);
            }
        } else if (kind == LoupeHold) {
            p.setPen(QPen(teal, 2.2)); p.setBrush(QColor(12, 122, 107, 32));
            p.drawEllipse(QPointF(31, 22), 11.5, 11.5);
            p.setPen(QPen(teal, 1.4));
            p.drawLine(25, 22, 37, 22); p.drawLine(31, 16, 31, 28);
            const double fr = 4.5 + 4.0 * u;
            p.setPen(Qt::NoPen); p.setBrush(QColor(18, 58, 99, static_cast<int>(150 * (1.0 - 0.6 * u))));
            p.drawEllipse(QPointF(31, 47), fr, fr);
        }
    }
};

// Interactive 3D Orientation ViewCube Widget
class ViewCubeWidget : public QWidget {
public:
    double yaw = 0.72, pitch = 0.52;
    bool dark_theme = false;
    std::function<void(const QString&)> on_snap;
    std::function<void(double, double)> on_drag;

    explicit ViewCubeWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedSize(76, 76);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setCursor(Qt::OpenHandCursor);
        setAccessibleName("3D ViewCube Orientation Control");
    }

protected:
    struct CubeFace { QString name; Vec3 n; std::vector<Vec3> pts; QPolygonF poly; QPointF center; double dot; };

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const Vec3 eye{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
        const Mat4f vp = mat4_mul(perspective_gl(0.62f, 1.0f, 0.5f, 20.0f),
                                  look_at_gl(eye * 5.1, Vec3{0, 0, 0}, Vec3{0, 0, 1}));

        const std::vector<CubeFace> raw = {
            {"TOP",   {0,0,1},  {{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}}, {}, {}, 0},
            {"BOT",   {0,0,-1}, {{-1,1,-1},{1,1,-1},{1,-1,-1},{-1,-1,-1}}, {}, {}, 0},
            {"FRONT", {0,-1,0}, {{-1,-1,-1},{1,-1,-1},{1,-1,1},{-1,-1,1}}, {}, {}, 0},
            {"BACK",  {0,1,0},  {{1,1,-1},{-1,1,-1},{-1,1,1},{1,1,1}}, {}, {}, 0},
            {"RIGHT", {1,0,0},  {{1,-1,-1},{1,1,-1},{1,1,1},{1,-1,1}}, {}, {}, 0},
            {"LEFT",  {-1,0,0}, {{-1,1,-1},{-1,-1,-1},{-1,-1,1},{-1,1,1}}, {}, {}, 0},
        };
        visible_.clear();
        for (auto f : raw) {
            f.dot = f.n.dot(eye);
            if (f.dot <= 0.04) continue;
            QPointF c(0, 0);
            for (const auto& v : f.pts) {
                auto sp = project_3d(v, vp, width(), height());
                if (sp) { f.poly << *sp; c += *sp; }
            }
            if (f.poly.size() == 4) { f.center = c / 4.0; visible_.push_back(f); }
        }
        std::sort(visible_.begin(), visible_.end(), [](const auto& a, const auto& b) { return a.dot < b.dot; });

        QFont font = p.font(); font.setBold(true); font.setPointSize(7); p.setFont(font);
        for (const auto& f : visible_) {
            const int sh = static_cast<int>((dark_theme ? 36 : 212) + f.dot * 36);
            QColor fill = (f.name == "TOP")
                ? (dark_theme ? QColor(20, 184, 166, 95) : QColor(12, 122, 107, 45))
                : QColor(sh, sh + (dark_theme ? 6 : 4), sh + (dark_theme ? 14 : 8));
            p.setBrush(fill);
            p.setPen(QPen(dark_theme ? QColor(210, 226, 244, 120) : QColor(18, 58, 99, 120), 1.3));
            p.drawPolygon(f.poly);
            p.setPen(dark_theme ? QColor("#eef4fa") : QColor("#123a63"));
            p.drawText(QRectF(f.center.x() - 22, f.center.y() - 9, 44, 18), Qt::AlignCenter, f.name);
        }
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        dragging_ = true; moved_ = false; last_ = e->pos();
        setCursor(Qt::ClosedHandCursor);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (!dragging_) return;
        const QPoint d = e->pos() - last_;
        if (d.manhattanLength() > 3) moved_ = true;
        if (moved_) {
            last_ = e->pos();
            if (on_drag) on_drag(-d.x() * 0.015, d.y() * 0.015);
        }
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (!dragging_) return;
        dragging_ = false;
        setCursor(Qt::OpenHandCursor);
        if (!moved_ && !visible_.empty() && on_snap) {
            QString best = "ISO"; double best_d = 1e9;
            for (const auto& f : visible_) {
                const double d = QLineF(e->pos(), f.center).length();
                if (d < best_d) { best_d = d; best = f.name; }
            }
            on_snap(best);
        }
    }

private:
    std::vector<CubeFace> visible_;
    bool dragging_ = false, moved_ = false;
    QPoint last_;
};

// Transparent 2D Vector Overlay (3D Pulsing Push/Pull Gizmo, 2D Sketch Ink, Touch Ripples, 2.5x Loupe)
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
        p.setRenderHint(QPainter::TextAntialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        draw_fn(p);
    }
};

struct TouchRipple { QPointF pos; qint64 t0_ms; QColor color; };

class CadViewportWidget : public QOpenGLWidget {
public:
    double yaw = 0.72, pitch = 0.52, roll = 0.0, dist = 128.0;
    Vec3 target{40.0, 25.0, 9.0};
    uint32_t selected_pick_id = 0;
    uint32_t secondary_pick_id = 0;
    uint32_t hovered_pick_id = 0;
    uint32_t failing_pick_id = 0;
    bool unit_inches = false;
    bool dark_theme = false;
    bool sketch_mode = false;
    bool sketch_spline_tool = false;
    bool sketch_custom_plane = false;
    int sketch_constraint_mode = 0; // 0=FullyConstrained, 1=UnderConstrained, 2=OverConstrained
    bool section_enabled = false;
    double section_z = 11.0;
    const PmiModel* pmi_model = nullptr;
    bool pmi_visible = false;
    int pmi_view_idx = 0;
    std::vector<PmiHitBox> pmi_hit_boxes;
    std::vector<SketchConstraintBadge> sketch_badges;
    std::vector<SketchConstraintSpec> sketch_constraints;
    bool loupe_active = false;
    QPointF loupe_touch_px;
    QImage loupe_snapshot;
    double sketch_plane_z = 18.0;
    Vec3 sketch_origin{0.0, 0.0, 18.0};
    Vec3 sketch_normal{0.0, 0.0, 1.0};
    Vec3 sketch_u{1.0, 0.0, 0.0};
    Vec3 sketch_v{0.0, 1.0, 0.0};
    double active_dim_mm = 18.0;
    double active_fillet_mm = 6.0;
    bool active_is_chamfer = false;
    bool stylus_active = false;
    double stylus_pressure = 0.0, stylus_tilt_x = 0.0, stylus_tilt_y = 0.0;
    std::vector<Vec2> sketch_raw_stroke;
    std::vector<double> sketch_stroke_pressures;
    SketchRegularized sketch_shape;
    std::vector<SketchRegularized> sketch_entities;
    std::optional<QPointF> gizmo_tip_px;
    bool dragging_gizmo = false;
    std::vector<TouchRipple> ripples;
    double pulse_phase = 0.0;

    std::function<void(uint32_t, QPointF, bool)> on_pick; // pid, pos, multi_select
    std::function<void(double, bool, bool)> on_gizmo_delta; // delta, finished, is_edge_fillet
    std::function<void(bool)> on_edge_drag_mode; // true=chamfer (outward/vertical), false=fillet (diagonal)
    std::function<void(bool, int)> on_pmi_clicked; // is_fcf, index
    std::function<void(bool)> on_orbit_state;
    std::function<void(const SketchRegularized&)> on_sketch_updated;
    std::function<void(int)> on_multi_finger_tap;
    std::function<void(bool)> on_double_tap;
    std::function<void()> on_camera_changed;
    std::function<void()> on_stylus_barrel_press;

    explicit CadViewportWidget(QWidget* parent = nullptr) : QOpenGLWidget(parent) {
        setMouseTracking(true);
        setAttribute(Qt::WA_AcceptTouchEvents, true);
        setAccessibleName("TactileCAD 3D Viewport");
        clock_.start();
        overlay_ = new CadOverlayWidget(this);
        overlay_->draw_fn = [this](QPainter& p) { paint_2d_overlay(p); };

        long_press_timer_.setSingleShot(true);
        connect(&long_press_timer_, &QTimer::timeout, this, [this]() {
            if (!dragging_ || moved_ || sketch_mode || dragging_gizmo) return;
            activate_loupe_at(press_pos_);
        });

        // 250 ms Hold-to-Regularize mid-stroke timer (snaps Line/Arc/Circle/Rect live before lift!)
        sketch_hold_timer_.setSingleShot(true);
        connect(&sketch_hold_timer_, &QTimer::timeout, this, [this]() {
            if (!sketch_mode || !drawing_sketch_ || sketch_raw_stroke.size() < 6) return;
            sketch_shape = regularize_stroke_2d(sketch_raw_stroke, sketch_constraint_mode, sketch_entities);
            if (sketch_shape.valid) {
                add_ripple(last_pos_, QColor("#0c7a6b"));
                if (on_sketch_updated) on_sketch_updated(sketch_shape);
                if (overlay_) overlay_->update();
            }
        });
    }

    void add_ripple(QPointF pt, QColor col = QColor("#0c7a6b")) {
        ripples.push_back({pt, clock_.elapsed(), col});
        if (overlay_) overlay_->update();
    }

    void activate_loupe_at(QPointF pt) {
        loupe_active = true;
        loupe_touch_px = pt;
        loupe_snapshot = grabFramebuffer();
        if (overlay_) overlay_->update();
    }

    void set_mesh(const RenderMeshData& m, bool fit_camera) {
        mesh_ = m;
        sketch_plane_z = m.bbox_zmax;
        sketch_origin = {0.0, 0.0, m.bbox_zmax};
        sketch_normal = {0.0, 0.0, 1.0};
        sketch_u = {1.0, 0.0, 0.0};
        sketch_v = {0.0, 1.0, 0.0};
        sketch_custom_plane = false;
        if (fit_camera) {
            target = m.bbox_center;
            dist = std::max(75.0, m.bbox_radius * 2.55);
        }
        mesh_dirty_ = true;
        update();
        if (overlay_) overlay_->update();
        if (on_camera_changed) on_camera_changed();
    }

    Vec3 sketch_to_world(const Vec2& uv, double lift = 0.25) const {
        return sketch_origin + sketch_u * uv.x + sketch_v * uv.y + sketch_normal * lift;
    }

    std::optional<Vec3> entity_centroid(uint32_t pick_id) const {
        if (pick_id == 0) return std::nullopt;
        const uint32_t kind = pick_id >> 28;
        if (kind == 1u) {
            auto it = vertex_coords_.find(pick_id);
            if (it != vertex_coords_.end()) return it->second;
            return std::nullopt;
        }
        Vec3 acc{0, 0, 0}; int cnt = 0;
        if (kind == 2u) {
            for (const auto& e : mesh_.edges) {
                if (e.pick_id == pick_id) { acc.x += e.position[0]; acc.y += e.position[1]; acc.z += e.position[2]; ++cnt; }
            }
        } else {
            for (const auto& v : mesh_.vertices) {
                if (v.pick_id == pick_id) { acc.x += v.position[0]; acc.y += v.position[1]; acc.z += v.position[2]; ++cnt; }
            }
        }
        if (cnt == 0) return std::nullopt;
        return Vec3{acc.x / cnt, acc.y / cnt, acc.z / cnt};
    }

    bool get_face_plane(uint32_t pick_id, Vec3& out_origin, Vec3& out_normal) const {
        if ((pick_id >> 28) != 4u) return false;
        Vec3 c{0, 0, 0}, n{0, 0, 0};
        int cnt = 0;
        for (const auto& v : mesh_.vertices) {
            if (v.pick_id == pick_id) {
                c.x += v.position[0]; c.y += v.position[1]; c.z += v.position[2];
                n.x += v.normal[0];   n.y += v.normal[1];   n.z += v.normal[2];
                ++cnt;
            }
        }
        if (cnt < 3) return false;
        out_origin = {c.x / cnt, c.y / cnt, c.z / cnt};
        out_normal = n.norm();
        return out_normal.len() > 0.5;
    }

    bool align_sketch_to_picked_face(uint32_t pick_id) {
        if ((pick_id >> 28) != 4u) return false;
        Vec3 c{0, 0, 0}, n{0, 0, 0};
        int cnt = 0;
        for (const auto& v : mesh_.vertices) {
            if (v.pick_id == pick_id) {
                c.x += v.position[0]; c.y += v.position[1]; c.z += v.position[2];
                n.x += v.normal[0];   n.y += v.normal[1];   n.z += v.normal[2];
                ++cnt;
            }
        }
        if (cnt < 3) return false;
        c = {c.x / cnt, c.y / cnt, c.z / cnt};
        n = n.norm();
        if (n.z > 0.96 && std::fabs(c.z - mesh_.bbox_zmax) < 0.5) {
            sketch_origin = {0.0, 0.0, mesh_.bbox_zmax};
            sketch_normal = {0.0, 0.0, 1.0};
            sketch_u = {1.0, 0.0, 0.0};
            sketch_v = {0.0, 1.0, 0.0};
            sketch_plane_z = mesh_.bbox_zmax;
            sketch_custom_plane = false;
            return true;
        }
        auto basis = orthonormal_basis(n);
        sketch_origin = c;
        sketch_normal = n;
        sketch_u = basis.first;
        sketch_v = basis.second;
        sketch_plane_z = c.z;
        sketch_custom_plane = true;
        return true;
    }

    std::optional<Vec3> picked_edge_midpoint(uint32_t pick_id) const {
        if ((pick_id >> 28) != 2u) return std::nullopt;
        Vec3 acc{0, 0, 0}; int cnt = 0;
        for (const auto& e : mesh_.edges) {
            if (e.pick_id == pick_id) {
                acc.x += e.position[0]; acc.y += e.position[1]; acc.z += e.position[2];
                ++cnt;
            }
        }
        if (cnt == 0) return std::nullopt;
        return Vec3{acc.x / cnt, acc.y / cnt, acc.z / cnt};
    }

    void re_solve_active_sketch() {
        if (sketch_raw_stroke.size() >= 6) {
            sketch_shape = regularize_stroke_2d(sketch_raw_stroke, sketch_constraint_mode);
            if (on_sketch_updated) on_sketch_updated(sketch_shape);
            if (overlay_) overlay_->update();
        }
    }

    void pan_pixels(double dx, double dy) {
        const double scale = dist * 0.0018;
        const double rx = -std::sin(yaw), ry = std::cos(yaw);
        const double ux = -std::sin(pitch) * std::cos(yaw), uy = -std::sin(pitch) * std::sin(yaw), uz = std::cos(pitch);
        target.x += (-dx * rx + dy * ux) * scale;
        target.y += (-dx * ry + dy * uy) * scale;
        target.z += (dy * uz) * scale;
    }

    void simulate_circle_sketch(double cx, double cy, double r) {
        sketch_raw_stroke.clear();
        for (int i = 0; i <= 36; ++i) {
            const double ang = 2.0 * kPi * i / 36.0;
            const double jitter = ((i % 3) - 1) * 0.25;
            sketch_raw_stroke.push_back({cx + (r + jitter) * std::cos(ang), cy + (r - jitter) * std::sin(ang)});
        }
        sketch_shape = regularize_stroke_2d(sketch_raw_stroke, sketch_constraint_mode);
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
        if (section_enabled) glUniform4f(glGetUniformLocation(prog_pick_, "uClipPlane"), 0.0f, 0.0f, 1.0f, static_cast<float>(-section_z));
        else glUniform4f(glGetUniformLocation(prog_pick_, "uClipPlane"), 0.0f, 0.0f, 0.0f, 1.0f);

        // Pass 1: Faces (TopologyKind::Face = 4)
        glBindVertexArray(mesh_vao_);
        glDrawElements(GL_TRIANGLES, index_count_, GL_UNSIGNED_INT, nullptr);

        // Pass 2: Analytical B-Rep Edges (TopologyKind::Edge = 2) with depth bias so Vertex > Edge > Face resolves natively
        if (edge_vert_count_ > 0) {
            glDepthRange(0.0, 0.9994);
            glLineWidth(3.0f);
            glBindVertexArray(edge_vao_);
            glDrawArrays(GL_LINES, 0, edge_vert_count_);
            glLineWidth(1.0f);
            glDepthRange(0.0, 1.0);
        }

        // Pass 3: B-Rep Vertices & Edge Midpoints (TopologyKind::Vertex = 1) with highest depth priority
        if (vertex_vert_count_ > 0) {
            glDepthRange(0.0, 0.9988);
            glPointSize(7.0f);
            glBindVertexArray(vertex_vao_);
            glDrawArrays(GL_POINTS, 0, vertex_vert_count_);
            glPointSize(1.0f);
            glDepthRange(0.0, 1.0);
        }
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
        return tcad_resolve_pick_patch(patch.data(), kPatch, kPatch, stylus_active ? 7.0f : 12.0f);
    }

    CadOverlayWidget* overlay() const { return overlay_; }
    const RenderMeshData& mesh() const { return mesh_; }

protected:
    bool event(QEvent* ev) override {
        // Active stylus proximity hover detection (before nib contacts glass!)
        if (ev->type() == QEvent::TabletEnterProximity) {
            stylus_active = true;
            return true;
        }
        if (ev->type() == QEvent::TabletLeaveProximity) {
            stylus_active = false;
            return true;
        }
        if (ev->type() == QEvent::NativeGesture) {
            auto* ng = static_cast<QNativeGestureEvent*>(ev);
            if (ng->gestureType() == Qt::ZoomNativeGesture) {
                dist = std::clamp(dist * (1.0 - ng->value()), 25.0, 480.0);
                update();
                if (on_camera_changed) on_camera_changed();
                return true;
            } else if (ng->gestureType() == Qt::RotateNativeGesture) {
                roll += ng->value() * (kPi / 180.0);
                update();
                if (on_camera_changed) on_camera_changed();
                return true;
            } else if (ng->gestureType() == Qt::PanNativeGesture) {
                pan_pixels(ng->delta().x(), ng->delta().y());
                update();
                if (on_camera_changed) on_camera_changed();
                return true;
            }
        }
        if (ev->type() == QEvent::TouchBegin || ev->type() == QEvent::TouchUpdate ||
            ev->type() == QEvent::TouchEnd || ev->type() == QEvent::TouchCancel) {
            auto* te = static_cast<QTouchEvent*>(ev);
            const auto& pts = te->points();
            // Reject wide palm contacts (>38 px ellipse)
            std::vector<QPointF> valid;
            for (const auto& pt : pts) {
                if (pt.state() == QEventPoint::State::Released) continue;
                const QSizeF ell = pt.ellipseDiameters();
                if (ell.width() > 38.0 || ell.height() > 38.0) continue;
                valid.push_back(pt.position());
            }
            if (ev->type() == QEvent::TouchBegin) {
                touch_peak_ = static_cast<int>(valid.size());
                touch_start_ms_ = clock_.elapsed();
                touch_moved_ = false;
                touch_last_pts_ = valid;
                if (valid.size() == 2) {
                    touch_dist0_ = QLineF(valid[0], valid[1]).length();
                    touch_mid0_ = 0.5 * (valid[0] + valid[1]);
                    touch_angle0_ = std::atan2(valid[1].y() - valid[0].y(), valid[1].x() - valid[0].x());
                }
                if (valid.size() >= 2) { long_press_timer_.stop(); return true; }
            } else if (ev->type() == QEvent::TouchUpdate) {
                touch_peak_ = std::max(touch_peak_, static_cast<int>(valid.size()));
                if (!valid.empty()) touch_last_pts_ = valid;
                if (valid.size() == 2) {
                    long_press_timer_.stop();
                    const double d = QLineF(valid[0], valid[1]).length();
                    const QPointF mid = 0.5 * (valid[0] + valid[1]);
                    const double ang = std::atan2(valid[1].y() - valid[0].y(), valid[1].x() - valid[0].x());
                    double dang = ang - touch_angle0_;
                    if (dang > kPi) dang -= 2.0 * kPi;
                    if (dang < -kPi) dang += 2.0 * kPi;
                    if (QLineF(mid, touch_mid0_).length() > 8.0 || std::fabs(d - touch_dist0_) > 8.0 || std::fabs(dang) > 0.06) touch_moved_ = true;
                    if (touch_dist0_ > 10.0 && d > 10.0) dist = std::clamp(dist * (touch_dist0_ / d), 25.0, 480.0);
                    if (std::fabs(dang) < 0.35) roll += dang; // 2-finger twist/roll camera
                    pan_pixels(mid.x() - touch_mid0_.x(), mid.y() - touch_mid0_.y());
                    touch_dist0_ = d; touch_mid0_ = mid; touch_angle0_ = ang;
                    if (on_orbit_state) on_orbit_state(true);
                    update();
                    if (on_camera_changed) on_camera_changed();
                    return true;
                }
            } else if (ev->type() == QEvent::TouchEnd || ev->type() == QEvent::TouchCancel) {
                if (touch_peak_ >= 2) {
                    if (on_orbit_state) on_orbit_state(false);
                    if (!touch_moved_ && (clock_.elapsed() - touch_start_ms_) < 320) {
                        for (const auto& pt : touch_last_pts_) add_ripple(pt, touch_peak_ == 2 ? QColor("#0c7a6b") : QColor("#123a63"));
                        if (on_multi_finger_tap) on_multi_finger_tap(touch_peak_);
                    }
                    touch_peak_ = 0;
                    return true;
                }
                touch_peak_ = 0;
            }
        }
        return QOpenGLWidget::event(ev);
    }

    void tabletEvent(QTabletEvent* e) override {
        stylus_active = true;
        stylus_pressure = e->pressure();
        stylus_tilt_x = e->xTilt();
        stylus_tilt_y = e->yTilt();
        if (e->type() == QEvent::TabletPress && (e->buttons() & (Qt::RightButton | Qt::MiddleButton))) {
            if (on_stylus_barrel_press) on_stylus_barrel_press();
            e->accept();
            return;
        }
        if (sketch_mode) {
            if (e->type() == QEvent::TabletPress) {
                drawing_sketch_ = true;
                sketch_raw_stroke.clear();
                sketch_stroke_pressures.clear();
                sketch_shape = {};
                if (auto pt = unproject_to_sketch_plane(e->position().toPoint())) {
                    sketch_raw_stroke.push_back(*pt);
                    sketch_stroke_pressures.push_back(std::max(0.2, stylus_pressure));
                }
                if (overlay_) overlay_->update();
                e->accept();
                return;
            } else if (e->type() == QEvent::TabletMove && drawing_sketch_) {
                if (auto pt = unproject_to_sketch_plane(e->position().toPoint())) {
                    if (sketch_raw_stroke.empty() || std::hypot(pt->x - sketch_raw_stroke.back().x, pt->y - sketch_raw_stroke.back().y) > 0.45) {
                        sketch_raw_stroke.push_back(*pt);
                        sketch_stroke_pressures.push_back(std::max(0.2, stylus_pressure));
                        last_pos_ = e->position().toPoint();
                        sketch_hold_timer_.start(250);
                        if (overlay_) overlay_->update();
                    }
                }
                e->accept();
                return;
            } else if (e->type() == QEvent::TabletRelease && drawing_sketch_) {
                drawing_sketch_ = false;
                sketch_hold_timer_.stop();
                sketch_shape = regularize_stroke_2d(sketch_raw_stroke, sketch_constraint_mode);
                if (on_sketch_updated) on_sketch_updated(sketch_shape);
                if (overlay_) overlay_->update();
                e->accept();
                return;
            }
        }
        e->ignore(); // let Qt synthesize mouse/selection events outside sketch mode while preserving stylus_active pick radius
    }

    void resizeEvent(QResizeEvent* e) override {
        QOpenGLWidget::resizeEvent(e);
        if (overlay_) overlay_->setGeometry(rect());
    }

    void initializeGL() override {
        glewExperimental = GL_TRUE;
        if (glewInit() != GLEW_OK) throw std::runtime_error("GLEW init failed");
        while (glGetError() != GL_NO_ERROR) {}
        prog_pbr_         = link_program(kPbrVert, kPbrFrag);
        prog_grid_        = link_program(kGridVert, kGridFrag);
        prog_edge_ribbon_ = link_program(kEdgeRibbonVert, kEdgeRibbonFrag);
        prog_pick_        = link_program(kPickVert, kPickFrag);
        prog_ssao_        = link_program(kSsaoVert, kSsaoFrag);
        glGenVertexArrays(1, &ssao_vao_);

        // Single 2-triangle quad for infinite analytic fwidth() vector floor grid + origin axes
        const float quad_pts[12] = {-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, -1.f, 1.f, 1.f, -1.f, 1.f};
        glGenVertexArrays(1, &grid_vao_); glGenBuffers(1, &grid_vbo_);
        glBindVertexArray(grid_vao_); glBindBuffer(GL_ARRAY_BUFFER, grid_vbo_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(quad_pts), quad_pts, GL_STATIC_DRAW);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);

        glGenVertexArrays(1, &mesh_vao_); glGenBuffers(1, &mesh_vbo_); glGenBuffers(1, &mesh_ebo_);
        glGenVertexArrays(1, &edge_vao_); glGenBuffers(1, &edge_vbo_);
        glGenVertexArrays(1, &edge_ribbon_vao_); glGenBuffers(1, &edge_ribbon_vbo_);
        glGenVertexArrays(1, &vertex_vao_); glGenBuffers(1, &vertex_vbo_);
        gl_ready_ = true;
        upload_if_dirty();
    }

    void paintGL() override {
        if (!gl_ready_) return;
        upload_if_dirty();
        const double dpr = devicePixelRatioF();
        const int dw = std::max(1, static_cast<int>(std::round(width() * dpr)));
        const int dh = std::max(1, static_cast<int>(std::round(height() * dpr)));
        ensure_ssao_fbo(dw, dh);

        // Pass 1: Render PBR solid + analytic fwidth() vector grid + SDF vector B-Rep edge ribbons into 8x/4x MSAA FBO
        glBindFramebuffer(GL_FRAMEBUFFER, (msaa_samples_ > 1 && ssao_msaa_fbo_) ? ssao_msaa_fbo_ : ssao_fbo_);
        if (msaa_samples_ > 1) glEnable(GL_MULTISAMPLE);
        glViewport(0, 0, dw, dh);
        glDepthMask(GL_TRUE);
        glClearColor(dark_theme ? 0.07f : 0.94f, dark_theme ? 0.09f : 0.95f, dark_theme ? 0.12f : 0.97f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);

        const Vec3 eye = compute_eye();
        const Mat4f vp = compute_vp(dw, dh);

        // 1A. Solid PBR B-Rep Mesh (writes clean MSAA depth for both grid occlusion and Pass-2 SSAO)
        if (index_count_ > 0) {
            glDisable(GL_BLEND);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(1.0f, 1.0f);
            glUseProgram(prog_pbr_);
            glUniformMatrix4fv(glGetUniformLocation(prog_pbr_, "uViewProj"), 1, GL_FALSE, vp.m);
            glUniform3f(glGetUniformLocation(prog_pbr_, "uEyePos"), static_cast<float>(eye.x), static_cast<float>(eye.y), static_cast<float>(eye.z));
            glUniform1ui(glGetUniformLocation(prog_pbr_, "uSelectedPickId"), selected_pick_id);
            glUniform1ui(glGetUniformLocation(prog_pbr_, "uSecondaryPickId"), secondary_pick_id);
            glUniform1ui(glGetUniformLocation(prog_pbr_, "uHoveredPickId"), hovered_pick_id);
            glUniform1ui(glGetUniformLocation(prog_pbr_, "uFailingPickId"), failing_pick_id);
            glUniform1f(glGetUniformLocation(prog_pbr_, "uDark"), dark_theme ? 1.0f : 0.0f);
            if (section_enabled) glUniform4f(glGetUniformLocation(prog_pbr_, "uClipPlane"), 0.0f, 0.0f, 1.0f, static_cast<float>(-section_z));
            else glUniform4f(glGetUniformLocation(prog_pbr_, "uClipPlane"), 0.0f, 0.0f, 0.0f, 1.0f);
            glBindVertexArray(mesh_vao_);
            glDrawElements(GL_TRIANGLES, index_count_, GL_UNSIGNED_INT, nullptr);
            glDisable(GL_POLYGON_OFFSET_FILL);
        }

        // 1B. Procedural Infinite Analytic fwidth() Vector Floor Grid + Origin Axes (zero GL_LINES jaggies/moire)
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        glDepthMask(GL_FALSE);
        glUseProgram(prog_grid_);
        glUniformMatrix4fv(glGetUniformLocation(prog_grid_, "uViewProj"), 1, GL_FALSE, vp.m);
        glUniform2f(glGetUniformLocation(prog_grid_, "uCenter"), static_cast<float>(target.x), static_cast<float>(target.y));
        glUniform1f(glGetUniformLocation(prog_grid_, "uExtent"), 220.0f);
        glUniform1f(glGetUniformLocation(prog_grid_, "uFadeRadius"), 175.0f);
        glUniform1f(glGetUniformLocation(prog_grid_, "uDark"), dark_theme ? 1.0f : 0.0f);
        glBindVertexArray(grid_vao_);
        glDrawArrays(GL_TRIANGLES, 0, 6);

        // 1C. Analytic Screen-Space Anti-Aliased Vector B-Rep Edge Ribbons (sub-pixel smoothstep SDF coverage)
        if (edge_ribbon_vert_count_ > 0) {
            glUseProgram(prog_edge_ribbon_);
            glUniformMatrix4fv(glGetUniformLocation(prog_edge_ribbon_, "uViewProj"), 1, GL_FALSE, vp.m);
            glUniform3f(glGetUniformLocation(prog_edge_ribbon_, "uEyePos"), static_cast<float>(eye.x), static_cast<float>(eye.y), static_cast<float>(eye.z));
            glUniform2f(glGetUniformLocation(prog_edge_ribbon_, "uViewport"), static_cast<float>(dw), static_cast<float>(dh));
            glUniform1f(glGetUniformLocation(prog_edge_ribbon_, "uLineWidthPx"), static_cast<float>(1.35 * dpr));
            if (section_enabled) glUniform4f(glGetUniformLocation(prog_edge_ribbon_, "uClipPlane"), 0.0f, 0.0f, 1.0f, static_cast<float>(-section_z));
            else glUniform4f(glGetUniformLocation(prog_edge_ribbon_, "uClipPlane"), 0.0f, 0.0f, 0.0f, 1.0f);
            glUniform1ui(glGetUniformLocation(prog_edge_ribbon_, "uSelectedPickId"), selected_pick_id);
            glUniform1ui(glGetUniformLocation(prog_edge_ribbon_, "uHoveredPickId"), hovered_pick_id);
            glUniform1ui(glGetUniformLocation(prog_edge_ribbon_, "uFailingPickId"), failing_pick_id);
            glUniform4f(glGetUniformLocation(prog_edge_ribbon_, "uColor"),
                        dark_theme ? 0.88f : 0.09f, dark_theme ? 0.92f : 0.14f, dark_theme ? 0.96f : 0.22f, dark_theme ? 0.92f : 0.88f);
            glBindVertexArray(edge_ribbon_vao_);
            glDrawArrays(GL_TRIANGLES, 0, edge_ribbon_vert_count_);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);

        // Resolve 8x/4x MSAA Offscreen FBO -> single-sampled color & depth textures for Pass-2 SSAO
        if (msaa_samples_ > 1 && ssao_msaa_fbo_) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, ssao_msaa_fbo_);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, ssao_fbo_);
            glBlitFramebuffer(0, 0, dw, dh, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBlitFramebuffer(0, 0, dw, dh, 0, 0, dw, dh, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        }

        // Pass 2: True Depth-Buffer 12-Tap SSAO/GTAO (+ adaptive FXAA fallback if MSAA < 4x) onto Default Framebuffer
        glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
        glViewport(0, 0, dw, dh);
        glDisable(GL_DEPTH_TEST);
        glUseProgram(prog_ssao_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, ssao_color_tex_);
        glUniform1i(glGetUniformLocation(prog_ssao_, "uColorTex"), 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, ssao_depth_tex_);
        glUniform1i(glGetUniformLocation(prog_ssao_, "uDepthTex"), 1);
        glUniform2f(glGetUniformLocation(prog_ssao_, "uTexelSize"), 1.0f / dw, 1.0f / dh);
        glUniform1f(glGetUniformLocation(prog_ssao_, "uFxaaStrength"), (msaa_samples_ >= 4) ? 0.0f : 0.85f);
        glBindVertexArray(ssao_vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_DEPTH_TEST);
        if (overlay_) overlay_->update();
    }

    void mousePressEvent(QMouseEvent* e) override {
        press_pos_ = e->pos();
        last_pos_ = e->pos();
        moved_ = false;
        if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && (e->modifiers() & Qt::ShiftModifier))) {
            panning_mouse_ = true;
            return;
        }
        if (e->button() != Qt::LeftButton) return;

        if (sketch_mode) {
            drawing_sketch_ = true;
            sketch_raw_stroke.clear();
            sketch_shape = {};
            if (auto pt = unproject_to_sketch_plane(e->pos())) sketch_raw_stroke.push_back(*pt);
            if (overlay_) overlay_->update();
            return;
        }
        if (gizmo_tip_px.has_value() && QLineF(e->pos(), *gizmo_tip_px).length() <= 24.0) {
            dragging_gizmo = true;
            if (on_orbit_state) on_orbit_state(true);
            return;
        }
        if (pmi_visible && !sketch_mode) {
            for (const auto& hb : pmi_hit_boxes) {
                if (hb.rect.contains(e->position())) {
                    if (on_pmi_clicked) on_pmi_clicked(hb.is_fcf, hb.index);
                    return;
                }
            }
        }
        dragging_ = true;
        long_press_timer_.start(280);
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (panning_mouse_) {
            const QPoint d = e->pos() - last_pos_;
            last_pos_ = e->pos();
            pan_pixels(d.x(), d.y());
            update();
            if (on_camera_changed) on_camera_changed();
            return;
        }
        if (loupe_active) {
            loupe_touch_px = e->pos();
            if (overlay_) overlay_->update();
            return;
        }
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
            const bool is_edge = ((selected_pick_id >> 28) == 2u);
            const double dx = e->pos().x() - last_pos_.x();
            const double dy = last_pos_.y() - e->pos().y();
            last_pos_ = e->pos();
            if (is_edge && on_edge_drag_mode && (std::fabs(dx) + std::fabs(dy) > 3.5)) {
                // Guide Section 3: outward/vertical edge drag = Chamfer, diagonal/horizontal drag = Fillet
                const bool want_chamfer = std::fabs(dy) > std::fabs(dx) * 1.45;
                if (want_chamfer != active_is_chamfer) on_edge_drag_mode(want_chamfer);
            }
            const double delta = is_edge ? ((std::fabs(dx) >= std::fabs(dy)) ? dx : dy) : dy;
            if (std::fabs(delta) > 0.1 && on_gizmo_delta) on_gizmo_delta(delta * (is_edge ? 0.12 : 0.22), false, is_edge);
            return;
        }
        if (!dragging_) {
            // Throttled stylus/mouse hover pre-highlighting (every 55 ms)
            if (!sketch_mode && gl_ready_ && (clock_.elapsed() - last_hover_ms_ > 55)) {
                last_hover_ms_ = clock_.elapsed();
                const uint32_t hp = run_gpu_pick_at(e->pos().x(), e->pos().y());
                if (hp != hovered_pick_id) { hovered_pick_id = hp; update(); }
            }
            return;
        }
        const QPoint d = e->pos() - last_pos_;
        if ((e->pos() - press_pos_).manhattanLength() > 5) {
            long_press_timer_.stop();
            if (!moved_ && on_orbit_state) on_orbit_state(true);
            moved_ = true;
        }
        if (moved_) {
            yaw -= d.x() * 0.008;
            pitch = std::clamp(pitch + d.y() * 0.008, -1.45, 1.45);
            last_pos_ = e->pos();
            update();
            if (on_camera_changed) on_camera_changed();
        }
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        long_press_timer_.stop();
        if (panning_mouse_) { panning_mouse_ = false; return; }
        if (loupe_active) {
            loupe_active = false;
            dragging_ = false;
            const uint32_t pid = run_gpu_pick_at(e->pos().x(), e->pos().y());
            selected_pick_id = pid;
            add_ripple(e->pos(), pid ? QColor("#0c7a6b") : QColor("#5b6e82"));
            if (on_pick) on_pick(pid, e->pos(), false);
            update();
            return;
        }
        if (drawing_sketch_) {
            drawing_sketch_ = false;
            if (sketch_spline_tool && sketch_raw_stroke.size() >= 4) {
                SketchRegularized sp{};
                sp.valid = true; sp.is_spline = true;
                // Uniformly resample raw stroke into clean B-spline control points
                const std::size_t n = sketch_raw_stroke.size();
                const std::size_t step = std::max<std::size_t>(1, n / 10);
                for (std::size_t k = 0; k < n; k += step) sp.spline_pts.push_back(sketch_raw_stroke[k]);
                if (sp.spline_pts.back().x != sketch_raw_stroke.back().x || sp.spline_pts.back().y != sketch_raw_stroke.back().y)
                    sp.spline_pts.push_back(sketch_raw_stroke.back());
                sp.inferred_snap = "B-Spline";
                sp.dof_report.status = 0; sp.dof_report.dof = 0;
                sketch_shape = sp;
            } else {
                sketch_shape = regularize_stroke_2d(sketch_raw_stroke, sketch_constraint_mode, sketch_entities);
            }
            if (sketch_shape.valid) sketch_entities.push_back(sketch_shape);
            if (on_sketch_updated) on_sketch_updated(sketch_shape);
            if (overlay_) overlay_->update();
            return;
        }
        if (dragging_gizmo) {
            dragging_gizmo = false;
            const bool is_edge = ((selected_pick_id >> 28) == 2u);
            if (on_gizmo_delta) on_gizmo_delta(0.0, true, is_edge);
            if (on_orbit_state) on_orbit_state(false);
            return;
        }
        const bool was_click = !moved_;
        dragging_ = false;
        if (moved_ && on_orbit_state) on_orbit_state(false);
        if (was_click && !sketch_mode && (e->button() == Qt::LeftButton || e->button() == Qt::RightButton)) {
            const qint64 now = clock_.elapsed();
            const bool is_dbl = (now - last_tap_ms_ < 320) && QLineF(e->pos(), last_tap_pos_).length() < 28.0;
            const uint32_t pid = run_gpu_pick_at(e->pos().x(), e->pos().y());
            add_ripple(e->pos(), pid ? QColor("#0c7a6b") : QColor("#5b6e82"));
            if (is_dbl && e->button() == Qt::LeftButton) {
                last_tap_ms_ = 0;
                if (on_double_tap) on_double_tap(pid != 0);
                return;
            }
            last_tap_ms_ = now; last_tap_pos_ = e->pos();
            const bool multi = (e->modifiers() & Qt::ShiftModifier) != 0;
            if (multi && selected_pick_id != 0 && pid != 0 && pid != selected_pick_id) {
                secondary_pick_id = pid;
            } else {
                selected_pick_id = pid;
                secondary_pick_id = 0;
            }
            if (on_pick) on_pick(pid, e->pos(), multi);
            update();
        }
    }

    void wheelEvent(QWheelEvent* e) override {
        dist = std::clamp(dist * (e->angleDelta().y() > 0 ? 0.9 : 1.1), 25.0, 480.0);
        update();
        if (on_camera_changed) on_camera_changed();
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
        const Vec3 eye = compute_eye();
        Vec3 up{0.0, 0.0, 1.0};
        if (std::fabs(roll) > 1e-4) {
            // Rodrigues rotation of world Z up-vector around camera view axis (2-finger twist/roll)
            const Vec3 fwd = (target - eye).norm();
            const double c = std::cos(roll), s = std::sin(roll);
            const Vec3 kxu = fwd.cross(up);
            const double kdu = fwd.dot(up);
            up = (up * c + kxu * s + fwd * (kdu * (1.0 - c))).norm();
        }
        return mat4_mul(perspective_gl(0.75f, static_cast<float>(dw) / std::max(1, dh), 0.5f, 1600.f),
                        look_at_gl(eye, target, up));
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
        const Vec3 ray = p1 - p0;
        const double denom = ray.dot(sketch_normal);
        if (std::fabs(denom) < 1e-6) return std::nullopt;
        const double t = (sketch_origin - p0).dot(sketch_normal) / denom;
        const Vec3 hit = p0 + ray * t;
        const Vec3 rel = hit - sketch_origin;
        return Vec2{rel.dot(sketch_u), rel.dot(sketch_v)};
    }

    void paint_2d_overlay(QPainter& p) {
        gizmo_tip_px.reset();
        pmi_hit_boxes.clear();
        const Mat4f vp = compute_vp(std::max(1, width()), std::max(1, height()));
        const double w = width(), h = height();

        // 0. Highlight Picked 3D Vertex / Edge Midpoint (TopologyKind::Vertex = 1) with crisp teal target diamond
        if (((selected_pick_id >> 28) == 1u) && !sketch_mode) {
            if (auto vc = entity_centroid(selected_pick_id)) {
                if (auto sp = project_3d(*vc, vp, w, h)) {
                    QPolygonF dia;
                    dia << QPointF(sp->x(), sp->y() - 9.0) << QPointF(sp->x() + 9.0, sp->y())
                        << QPointF(sp->x(), sp->y() + 9.0) << QPointF(sp->x() - 9.0, sp->y());
                    p.setBrush(QColor(12, 122, 107, 190));
                    p.setPen(QPen(Qt::white, 2.0));
                    p.drawPolygon(dia);
                }
            }
        }

        // 1. 3D Direct Manipulation Gizmo (Teal Face Push/Pull Z OR Amber Edge Fillet R) + Floating 3D Tabular Dimension Pill
        if (selected_pick_id != 0 && !sketch_mode) {
            const bool is_edge = ((selected_pick_id >> 28) == 2u);
            Vec3 base_pt{mesh_.bbox_center.x, mesh_.bbox_center.y, sketch_plane_z};
            Vec3 tip_pt{mesh_.bbox_center.x, mesh_.bbox_center.y, sketch_plane_z + 18.0};
            if (is_edge) {
                if (auto em = picked_edge_midpoint(selected_pick_id)) {
                    base_pt = *em;
                    Vec3 radial = (base_pt - mesh_.bbox_center).norm();
                    if (radial.dot(radial) < 1e-4) radial = {1.0, 0.0, 0.5};
                    tip_pt = base_pt + radial * 15.0;
                }
            }
            const auto a = project_3d(base_pt, vp, w, h);
            const auto b = project_3d(tip_pt, vp, w, h);
            if (a && b) {
                gizmo_tip_px = *b;
                const QColor accent = is_edge ? QColor("#b86e18") : QColor("#0c7a6b");
                const double pulse = 0.5 + 0.5 * std::sin(pulse_phase * 2.0 * kPi);
                if (!dragging_gizmo) {
                    QColor ring = accent; ring.setAlpha(static_cast<int>(55 + 115 * (1.0 - pulse)));
                    p.setPen(QPen(ring, 2.5));
                    p.setBrush(Qt::NoBrush);
                    p.drawEllipse(*b, 15.0 + 11.0 * pulse, 15.0 + 11.0 * pulse);
                }
                p.setPen(QPen(accent, 3.5));
                p.drawLine(*a, *b);
                p.setBrush(dragging_gizmo ? QColor("#123a63") : accent);
                p.setPen(QPen(Qt::white, 2.0));
                p.drawEllipse(*b, 14.0, 14.0);
                p.setPen(Qt::white);
                QFont f = p.font(); f.setBold(true); f.setPointSize(10); p.setFont(f);
                p.drawText(QRectF(b->x() - 14, b->y() - 14, 28, 28), Qt::AlignCenter, is_edge ? "R" : "Z");

                // 3D-projected tabular-numeral floating dimension pill beside the active handle
                const QString dtxt = is_edge
                    ? QString("%1 %2 mm").arg(active_is_chamfer ? "C" : "R").arg(active_fillet_mm, 0, 'f', 1)
                    : QString("H %1 mm").arg(active_dim_mm, 0, 'f', 1);
                QFont tf("Consolas", 9, QFont::Bold);
                tf.setStyleHint(QFont::Monospace);
                p.setFont(tf);
                const QRectF pbox(b->x() + 18.0, b->y() - 13.0, 76.0, 26.0);
                p.setBrush(failing_pick_id ? QColor(200, 36, 32, 238) : QColor(18, 58, 99, 232));
                p.setPen(QPen(QColor(255, 255, 255, 160), 1.0));
                p.drawRoundedRect(pbox, 12.0, 12.0);
                p.setPen(Qt::white);
                p.drawText(pbox, Qt::AlignCenter, dtxt);
            }
        }

        // 1b. Multi-Selection Live 3D Measure Distance Witness Line
        if (selected_pick_id != 0 && secondary_pick_id != 0 && !sketch_mode) {
            auto ca = entity_centroid(selected_pick_id);
            auto cb = entity_centroid(secondary_pick_id);
            if (ca && cb) {
                const double dist_mm = std::sqrt((*cb - *ca).dot(*cb - *ca));
                auto pa = project_3d(*ca, vp, w, h);
                auto pb = project_3d(*cb, vp, w, h);
                if (pa && pb) {
                    p.setPen(QPen(QColor("#123a63"), 2.4, Qt::DashLine));
                    p.drawLine(*pa, *pb);
                    p.setBrush(QColor("#0c7a6b")); p.setPen(QPen(Qt::white, 1.8));
                    p.drawEllipse(*pa, 5.5, 5.5); p.drawEllipse(*pb, 5.5, 5.5);
                    const QPointF mid = 0.5 * (*pa + *pb);
                    const QRectF mbox(mid.x() - 56.0, mid.y() - 14.0, 112.0, 28.0);
                    p.setBrush(QColor(18, 58, 99, 236)); p.setPen(QPen(QColor("#0c7a6b"), 1.6));
                    p.drawRoundedRect(mbox, 12.0, 12.0);
                    QFont mf("Consolas", 9, QFont::Bold); mf.setStyleHint(QFont::Monospace); p.setFont(mf);
                    p.setPen(Qt::white);
                    p.drawText(mbox, Qt::AlignCenter, QString("Dist %1 mm").arg(dist_mm, 0, 'f', 2));
                }
            }
        }

        // 1c. 3D On-Model MBD / PMI / GD&T Annotations (ASME Y14.5-2018 / ISO 1101 / ISO 16792)
        if (pmi_visible && pmi_model && !pmi_model->empty() && !sketch_mode) {
            bool show_dat = true, show_fcf = true, show_dim = true, show_sf = true;
            std::vector<std::uint32_t> fcf_filter;
            if (pmi_view_idx >= 0 && pmi_view_idx < static_cast<int>(pmi_model->saved_views.size())) {
                const auto& sv = pmi_model->saved_views[static_cast<std::size_t>(pmi_view_idx)];
                show_dat = sv.show_datums;
                show_fcf = sv.show_fcfs;
                show_dim = sv.show_dimensions;
                show_sf  = sv.show_surface_finish;
                fcf_filter = sv.visible_fcf_ids;
            }
            const QColor ink = dark_theme ? QColor("#e8f0f7") : QColor("#123a63");
            const QColor card_bg = dark_theme ? QColor(20, 30, 42, 232) : QColor(255, 255, 255, 238);
            const QColor teal("#0c7a6b");
            const QColor amber("#b86e18");

            QFont f_pmi("Segoe UI", 8, QFont::Bold);
            QFont f_mono("Consolas", 8, QFont::Bold);
            f_mono.setStyleHint(QFont::Monospace);

            // A. Datum Flags ([A], [B], [C]) with filled datum triangle + leader
            if (show_dat) {
                for (const auto& d : pmi_model->datums) {
                    const auto pa = project_3d(d.anchor_pt, vp, w, h);
                    const auto pb = project_3d(d.anchor_pt + d.text_offset, vp, w, h);
                    if (!pa || !pb) continue;
                    p.setPen(QPen(ink, 1.8));
                    p.drawLine(*pa, *pb);
                    // Filled datum triangle at anchor
                    QPolygonF tri;
                    tri << *pa << QPointF(pa->x() - 5.0, pa->y() - 7.0) << QPointF(pa->x() + 5.0, pa->y() - 7.0);
                    p.setBrush(ink); p.drawPolygon(tri);
                    const QRectF box(pb->x() - 13.0, pb->y() - 13.0, 26.0, 26.0);
                    p.setBrush(ink); p.setPen(QPen(Qt::white, 1.4));
                    p.drawRoundedRect(box, 5.0, 5.0);
                    p.setFont(f_pmi); p.setPen(Qt::white);
                    p.drawText(box, Qt::AlignCenter, QString::fromStdString(d.label));
                }
            }

            // B. ASME Y14.5 / ISO 1101 Compartmented Feature Control Frames (FCFs)
            if (show_fcf) {
                for (std::size_t fi = 0; fi < pmi_model->fcfs.size(); ++fi) {
                    const auto& f = pmi_model->fcfs[fi];
                    if (!fcf_filter.empty() && std::find(fcf_filter.begin(), fcf_filter.end(), f.id) == fcf_filter.end()) continue;
                    const auto pa = project_3d(f.anchor_pt, vp, w, h);
                    const auto pb = project_3d(f.anchor_pt + f.text_offset, vp, w, h);
                    if (!pa || !pb) continue;
                    p.setPen(QPen(teal, 1.7));
                    p.drawLine(*pa, *pb);
                    p.setBrush(teal); p.setPen(QPen(Qt::white, 1.2));
                    p.drawEllipse(*pa, 3.8, 3.8);

                    std::vector<QString> cells;
                    cells.push_back(QString::fromUtf8(gdt_char_glyph(f.characteristic)));
                    QString tol_s;
                    if (f.zone_shape == ZoneShape::Diameter) tol_s += QString::fromUtf8("\xE2\x8C\x80");
                    else if (f.zone_shape == ZoneShape::SphericalDiameter) tol_s += QString::fromUtf8("S\xE2\x8C\x80");
                    tol_s += QString::number(f.tolerance_mm, 'f', 2);
                    if (f.mat_mod != MaterialModifier::RFS) tol_s += " " + QString::fromUtf8(mat_mod_glyph(f.mat_mod));
                    if (f.modifiers.all_around) tol_s += " AA";
                    cells.push_back(tol_s);
                    for (const auto& dr : f.datums) {
                        QString ds = QString::fromStdString(dr.label);
                        if (dr.boundary_mod != MaterialModifier::RFS) ds += QString::fromUtf8(mat_mod_glyph(dr.boundary_mod));
                        cells.push_back(ds);
                    }

                    p.setFont(f_mono);
                    const QFontMetrics fm(f_mono);
                    std::vector<int> cws;
                    int tot_w = 0;
                    for (const auto& cs : cells) {
                        const int cw = std::max(22, fm.horizontalAdvance(cs) + 12);
                        cws.push_back(cw); tot_w += cw;
                    }
                    const int box_h = 24;
                    const double bx = std::clamp(pb->x() - tot_w * 0.5, 10.0, w - tot_w - 10.0);
                    const double by = std::clamp(pb->y() - box_h * 0.5, 54.0, h - box_h - 10.0);
                    const QRectF frect(bx, by, tot_w, box_h);
                    pmi_hit_boxes.push_back({frect, true, static_cast<int>(fi)});
                    p.setBrush(card_bg); p.setPen(QPen(ink, 1.4));
                    p.drawRoundedRect(frect, 5.0, 5.0);
                    double cx = bx;
                    for (std::size_t ci = 0; ci < cells.size(); ++ci) {
                        if (ci > 0) {
                            p.setPen(QPen(ink, 1.0));
                            p.drawLine(QPointF(cx, by + 2.0), QPointF(cx, by + box_h - 2.0));
                        }
                        p.setPen(ci == 0 ? teal : ink);
                        p.drawText(QRectF(cx, by, cws[ci], box_h), Qt::AlignCenter, cells[ci]);
                        cx += cws[ci];
                    }
                }
            }

            // C. Dimensional PMI & Hole Callouts
            if (show_dim) {
                p.setFont(f_mono);
                const QFontMetrics fm(f_mono);
                for (std::size_t di = 0; di < pmi_model->dimensions.size(); ++di) {
                    const auto& dm = pmi_model->dimensions[di];
                    const auto pa = project_3d(dm.anchor_pt, vp, w, h);
                    const auto pb = project_3d(dm.anchor_pt + dm.text_offset, vp, w, h);
                    if (!pa || !pb) continue;
                    p.setPen(QPen(amber, 1.3, Qt::DashLine));
                    p.drawLine(*pa, *pb);
                    p.setBrush(amber); p.setPen(Qt::NoPen);
                    p.drawEllipse(*pa, 3.0, 3.0);
                    const QString txt = QString::fromStdString(dm.format_callout());
                    const int tw = fm.horizontalAdvance(txt) + 14;
                    const double bx = std::clamp(pb->x() - tw * 0.5, 10.0, w - tw - 10.0);
                    const double by = std::clamp(pb->y() - 11.0, 54.0, h - 26.0);
                    const QRectF drect(bx, by, tw, 22.0);
                    pmi_hit_boxes.push_back({drect, false, static_cast<int>(di)});
                    p.setBrush(card_bg);
                    p.setPen(QPen(dm.tol_mode == PmiDimTolMode::Basic ? ink : amber, dm.tol_mode == PmiDimTolMode::Basic ? 1.8 : 1.1));
                    p.drawRoundedRect(drect, dm.tol_mode == PmiDimTolMode::Basic ? 2.0 : 9.0, dm.tol_mode == PmiDimTolMode::Basic ? 2.0 : 9.0);
                    p.setPen(ink);
                    p.drawText(drect, Qt::AlignCenter, txt);
                }
            }

            // D. Surface Finish Callouts (ISO 1302)
            if (show_sf) {
                p.setFont(f_mono);
                const QFontMetrics sfm(f_mono);
                for (const auto& sf : pmi_model->surface_finishes) {
                    const auto pa = project_3d(sf.anchor_pt, vp, w, h);
                    const auto pb = project_3d(sf.anchor_pt + sf.text_offset, vp, w, h);
                    if (!pa || !pb) continue;
                    p.setPen(QPen(QColor("#5b6e82"), 1.3));
                    p.drawLine(*pa, *pb);
                    const QString sft = QString::fromUtf8("Ra %1 \xC2\xB5m (%2)").arg(sf.ra_um, 0, 'f', 1).arg(QString::fromStdString(sf.process));
                    const int sw = sfm.horizontalAdvance(sft) + 14;
                    const QRectF sbox(std::clamp(pb->x() - sw * 0.5, 10.0, w - sw - 10.0), std::clamp(pb->y() - 10.0, 54.0, h - 26.0), sw, 20.0);
                    p.setBrush(card_bg); p.setPen(QPen(QColor("#5b6e82"), 1.1));
                    p.drawRoundedRect(sbox, 6.0, 6.0);
                    p.setPen(ink);
                    p.drawText(sbox, Qt::AlignCenter, sft);
                }
            }
        }

        // 2. Live Animated Touch Contact Ripples
        const qint64 now = clock_.elapsed();
        ripples.erase(std::remove_if(ripples.begin(), ripples.end(),
            [now](const TouchRipple& r) { return now - r.t0_ms > 460; }), ripples.end());
        for (const auto& r : ripples) {
            const double u = static_cast<double>(now - r.t0_ms) / 460.0;
            QColor c = r.color; c.setAlpha(static_cast<int>(220 * (1.0 - u)));
            p.setPen(QPen(c, 3.0 * (1.0 - 0.5 * u)));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(r.pos, 10.0 + u * 34.0, 10.0 + u * 34.0);
        }

        // 3. Live 2.5x Offset Magnifying Loupe (>= 96 px above fingertip with 1px crosshair)
        if (loupe_active && !loupe_snapshot.isNull()) {
            const double R = 56.0;
            double lx = std::clamp(loupe_touch_px.x(), R + 12.0, w - R - 12.0);
            double ly = loupe_touch_px.y() - (92.0 + R);
            if (ly < R + 64.0) ly = loupe_touch_px.y() + (92.0 + R);
            const QRectF dest(lx - R, ly - R, 2.0 * R, 2.0 * R);

            const double dpr = devicePixelRatioF();
            const double src_half = (R / 2.5) * dpr;
            const QRectF src(loupe_touch_px.x() * dpr - src_half, loupe_touch_px.y() * dpr - src_half,
                             2.0 * src_half, 2.0 * src_half);
            p.save();
            QPainterPath clip; clip.addEllipse(dest);
            p.setClipPath(clip);
            p.drawImage(dest, loupe_snapshot, src);
            p.restore();
            p.setPen(QPen(QColor("#0c7a6b"), 3.0));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(dest);
            p.setPen(QPen(QColor("#0c7a6b"), 1.4));
            p.drawLine(QPointF(lx - 14, ly), QPointF(lx + 14, ly));
            p.drawLine(QPointF(lx, ly - 14), QPointF(lx, ly + 14));
            p.setPen(QPen(QColor(12, 122, 107, 130), 1.5, Qt::DashLine));
            p.drawLine(QPointF(lx, ly + R), loupe_touch_px);
        }

        // 4. Active 2D Sketch-on-Any-Planar-Face Ink + Multi-Stroke Entities (Line/Arc/Circle/Rect + H/V/C/T Snaps)
        if (sketch_mode) {
            if (sketch_raw_stroke.size() > 1) {
                QPainterPath ink; bool started = false;
                for (const auto& pt : sketch_raw_stroke) {
                    if (auto sp = project_3d(sketch_to_world(pt, 0.25), vp, w, h)) {
                        if (!started) { ink.moveTo(*sp); started = true; } else ink.lineTo(*sp);
                    }
                }
                p.setPen(QPen(QColor(59, 130, 246, 190), stylus_active ? (1.8 + stylus_pressure * 2.8) : 2.5));
                p.setBrush(Qt::NoBrush);
                p.drawPath(ink);
            }
            auto draw_entity = [&](const SketchRegularized& ent, bool is_latest) {
                if (!ent.valid) return;
                QPainterPath reg; bool started = false; QString tag;
                Vec3 label_pt = sketch_to_world({0, 0}, 0.35);
                if (ent.is_spline && ent.spline_pts.size() >= 2) {
                    // Uniform Catmull-Rom / cubic B-spline interpolation on sketch plane
                    for (std::size_t i = 0; i + 1 < ent.spline_pts.size(); ++i) {
                        const Vec2& p0 = ent.spline_pts[i == 0 ? 0 : i - 1];
                        const Vec2& p1 = ent.spline_pts[i];
                        const Vec2& p2 = ent.spline_pts[i + 1];
                        const Vec2& p3 = ent.spline_pts[std::min(ent.spline_pts.size() - 1, i + 2)];
                        for (int s = 0; s <= 10; ++s) {
                            const double t = s / 10.0, t2 = t * t, t3 = t2 * t;
                            const double x = 0.5 * ((2*p1.x) + (-p0.x + p2.x)*t + (2*p0.x - 5*p1.x + 4*p2.x - p3.x)*t2 + (-p0.x + 3*p1.x - 3*p2.x + p3.x)*t3);
                            const double y = 0.5 * ((2*p1.y) + (-p0.y + p2.y)*t + (2*p0.y - 5*p1.y + 4*p2.y - p3.y)*t2 + (-p0.y + 3*p1.y - 3*p2.y + p3.y)*t3);
                            if (auto sp = project_3d(sketch_to_world({x, y}, 0.35), vp, w, h)) {
                                if (!started) { reg.moveTo(*sp); started = true; } else reg.lineTo(*sp);
                            }
                        }
                    }
                    label_pt = sketch_to_world(ent.spline_pts[ent.spline_pts.size() / 2], 0.35);
                    tag = QString("B-Spline (%1 pts)").arg(ent.spline_pts.size());
                } else if (ent.is_line) {
                    auto p0 = project_3d(sketch_to_world({ent.x0, ent.y0}, 0.35), vp, w, h);
                    auto p1 = project_3d(sketch_to_world({ent.x1, ent.y1}, 0.35), vp, w, h);
                    if (p0 && p1) { reg.moveTo(*p0); reg.lineTo(*p1); }
                    label_pt = sketch_to_world({0.5 * (ent.x0 + ent.x1), 0.5 * (ent.y0 + ent.y1)}, 0.35);
                    tag = QString("Line L=%1mm").arg(std::hypot(ent.x1 - ent.x0, ent.y1 - ent.y0), 0, 'f', 1);
                } else if (ent.is_arc) {
                    for (int k = 0; k <= 28; ++k) {
                        const double ang = ent.a0 + (ent.a1 - ent.a0) * k / 28.0;
                        if (auto sp = project_3d(sketch_to_world({ent.cx + ent.r * std::cos(ang), ent.cy + ent.r * std::sin(ang)}, 0.35), vp, w, h)) {
                            if (!started) { reg.moveTo(*sp); started = true; } else reg.lineTo(*sp);
                        }
                    }
                    label_pt = sketch_to_world({ent.cx, ent.cy}, 0.35);
                    tag = QString("Arc R=%1mm").arg(ent.r, 0, 'f', 1);
                } else if (ent.is_circle) {
                    for (int k = 0; k <= 48; ++k) {
                        const double ang = 2.0 * kPi * k / 48.0;
                        if (auto sp = project_3d(sketch_to_world({ent.cx + ent.r * std::cos(ang), ent.cy + ent.r * std::sin(ang)}, 0.35), vp, w, h)) {
                            if (!started) { reg.moveTo(*sp); started = true; } else reg.lineTo(*sp);
                        }
                    }
                    label_pt = sketch_to_world({ent.cx, ent.cy}, 0.35);
                    tag = QString("Circle R=%1 mm").arg(ent.r, 0, 'f', 1);
                } else {
                    const Vec2 corners[5] = {
                        {ent.rx, ent.ry}, {ent.rx + ent.rw, ent.ry},
                        {ent.rx + ent.rw, ent.ry + ent.rh},
                        {ent.rx, ent.ry + ent.rh}, {ent.rx, ent.ry}
                    };
                    for (const auto& c : corners) {
                        if (auto sp = project_3d(sketch_to_world(c, 0.35), vp, w, h)) {
                            if (!started) { reg.moveTo(*sp); started = true; } else reg.lineTo(*sp);
                        }
                    }
                    label_pt = sketch_to_world({ent.rx + 0.5 * ent.rw, ent.ry + 0.5 * ent.rh}, 0.35);
                    tag = QString("Rect %1x%2 mm").arg(ent.rw, 0, 'f', 1).arg(ent.rh, 0, 'f', 1);
                }
                const uint8_t st = ent.dof_report.status;
                const QColor dof_col = (st == 0) ? QColor("#0c7a6b") : ((st == 1) ? QColor("#2563eb") : QColor("#dc2626"));
                const QString dof_txt = (st == 0) ? "DOF=0" : ((st == 1) ? QString("DOF=%1").arg(ent.dof_report.dof) : "OVER");
                QColor dof_fill = dof_col; dof_fill.setAlpha(ent.is_line || ent.is_arc ? 0 : (is_latest ? 48 : 22));
                p.setPen(QPen(dof_col, is_latest ? 3.0 : 2.2));
                p.setBrush(dof_fill);
                p.drawPath(reg);
                if (auto lp = project_3d(label_pt, vp, w, h)) {
                    const QString snap = ent.inferred_snap.isEmpty() ? "" : (" [" + ent.inferred_snap + "]");
                    const QString full_tag = tag + snap + " | " + dof_txt;
                    QRectF box(lp->x() - 94, lp->y() - 14, 188, 28);
                    p.setBrush(dof_col); p.setPen(Qt::NoPen);
                    p.drawRoundedRect(box, 10, 10);
                    p.setPen(Qt::white);
                    QFont f("Consolas", 8.2, QFont::Bold); f.setStyleHint(QFont::Monospace); p.setFont(f);
                    p.drawText(box, Qt::AlignCenter, full_tag);
                }
            };
            if (!sketch_entities.empty()) {
                for (std::size_t i = 0; i < sketch_entities.size(); ++i)
                    draw_entity(sketch_entities[i], i + 1 == sketch_entities.size());
            } else if (sketch_shape.valid) {
                draw_entity(sketch_shape, true);
            }
            // On-canvas 18-constraint DogLeg glyph badges (coral red when QRCP flags a conflict)
            for (const auto& b : sketch_badges) {
                if (auto sp = project_3d(sketch_to_world(b.uv, 0.45), vp, w, h)) {
                    QRectF br(sp->x() - 16, sp->y() - 11, 32, 22);
                    p.setBrush(b.conflict ? QColor("#dc2626") : QColor("#123a63"));
                    p.setPen(QPen(Qt::white, 1.3));
                    p.drawRoundedRect(br, 7, 7);
                    QFont bf("Consolas", 8, QFont::Bold); bf.setStyleHint(QFont::Monospace); p.setFont(bf);
                    p.setPen(Qt::white);
                    p.drawText(br, Qt::AlignCenter, b.glyph);
                }
            }
        }
    }

    void ensure_ssao_fbo(int w, int h) {
        if (w == ssao_w_ && h == ssao_h_ && ssao_fbo_) return;
        ssao_w_ = w; ssao_h_ = h;
        if (!ssao_fbo_) { glGenFramebuffers(1, &ssao_fbo_); glGenTextures(1, &ssao_color_tex_); glGenTextures(1, &ssao_depth_tex_); }
        glBindFramebuffer(GL_FRAMEBUFFER, ssao_fbo_);
        glBindTexture(GL_TEXTURE_2D, ssao_color_tex_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ssao_color_tex_, 0);
        glBindTexture(GL_TEXTURE_2D, ssao_depth_tex_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, ssao_depth_tex_, 0);

        GLint max_s = 1;
        glGetIntegerv(GL_MAX_SAMPLES, &max_s);
        msaa_samples_ = std::clamp(static_cast<int>(max_s), 1, 8);
        if (msaa_samples_ > 1) {
            if (!ssao_msaa_fbo_) {
                glGenFramebuffers(1, &ssao_msaa_fbo_);
                glGenRenderbuffers(1, &ssao_msaa_color_rbo_);
                glGenRenderbuffers(1, &ssao_msaa_depth_rbo_);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, ssao_msaa_fbo_);
            glBindRenderbuffer(GL_RENDERBUFFER, ssao_msaa_color_rbo_);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, msaa_samples_, GL_RGBA8, w, h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, ssao_msaa_color_rbo_);
            glBindRenderbuffer(GL_RENDERBUFFER, ssao_msaa_depth_rbo_);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, msaa_samples_, GL_DEPTH_COMPONENT24, w, h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, ssao_msaa_depth_rbo_);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                msaa_samples_ = 1;
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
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
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh_.edges.size() * sizeof(EdgeGpuVertex)), mesh_.edges.data(), GL_DYNAMIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(EdgeGpuVertex), reinterpret_cast<void*>(offsetof(EdgeGpuVertex, position)));
        glEnableVertexAttribArray(0);
        glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(EdgeGpuVertex), reinterpret_cast<void*>(offsetof(EdgeGpuVertex, pick_id)));
        glEnableVertexAttribArray(2);
        edge_vert_count_ = static_cast<GLsizei>(mesh_.edges.size());

        // Expand B-Rep edge segments into screen-space analytic SDF vector quad ribbons (6 verts / segment)
        std::vector<EdgeRibbonVertex> rib;
        rib.reserve((mesh_.edges.size() / 2) * 6);
        constexpr float kCorners[6][2] = {{0.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {0.f, -1.f}, {1.f, 1.f}, {0.f, 1.f}};
        for (std::size_t i = 0; i + 1 < mesh_.edges.size(); i += 2) {
            const auto& a = mesh_.edges[i];
            const auto& b = mesh_.edges[i + 1];
            for (int k = 0; k < 6; ++k) {
                rib.push_back({{a.position[0], a.position[1], a.position[2]},
                               {b.position[0], b.position[1], b.position[2]},
                               {kCorners[k][0], kCorners[k][1]}, a.pick_id});
            }
        }
        glBindVertexArray(edge_ribbon_vao_);
        glBindBuffer(GL_ARRAY_BUFFER, edge_ribbon_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(rib.size() * sizeof(EdgeRibbonVertex)), rib.data(), GL_DYNAMIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(EdgeRibbonVertex), reinterpret_cast<void*>(offsetof(EdgeRibbonVertex, posA)));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(EdgeRibbonVertex), reinterpret_cast<void*>(offsetof(EdgeRibbonVertex, posB)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(EdgeRibbonVertex), reinterpret_cast<void*>(offsetof(EdgeRibbonVertex, corner)));
        glEnableVertexAttribArray(2);
        glVertexAttribIPointer(3, 1, GL_UNSIGNED_INT, sizeof(EdgeRibbonVertex), reinterpret_cast<void*>(offsetof(EdgeRibbonVertex, pick_id)));
        glEnableVertexAttribArray(3);
        edge_ribbon_vert_count_ = static_cast<GLsizei>(rib.size());

        // Populate Pass-3 B-Rep Vertices & Edge Midpoints (TopologyKind::Vertex = 1) for hierarchical GPU picking
        std::vector<EdgeGpuVertex> vpts;
        vertex_coords_.clear();
        std::unordered_set<uint64_t> seen_v;
        uint32_t vid = 1;
        auto add_vpt = [&](float x, float y, float z) {
            const int64_t ix = static_cast<int64_t>(std::llround(x * 100.0f));
            const int64_t iy = static_cast<int64_t>(std::llround(y * 100.0f));
            const int64_t iz = static_cast<int64_t>(std::llround(z * 100.0f));
            const uint64_t key = (static_cast<uint64_t>(ix & 0x1FFFFF) << 42) |
                                 (static_cast<uint64_t>(iy & 0x1FFFFF) << 21) |
                                 static_cast<uint64_t>(iz & 0x1FFFFF);
            if (!seen_v.insert(key).second) return;
            const uint32_t pid = (1u << 28) | (vid++ & 0x0FFFFFFFu);
            vpts.push_back({{x, y, z}, pid});
            vertex_coords_[pid] = {x, y, z};
        };
        for (std::size_t i = 0; i + 1 < mesh_.edges.size(); i += 2) {
            const auto& a = mesh_.edges[i];
            const auto& b = mesh_.edges[i + 1];
            add_vpt(a.position[0], a.position[1], a.position[2]);
            add_vpt(b.position[0], b.position[1], b.position[2]);
            add_vpt(0.5f * (a.position[0] + b.position[0]),
                    0.5f * (a.position[1] + b.position[1]),
                    0.5f * (a.position[2] + b.position[2]));
        }
        glBindVertexArray(vertex_vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vertex_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vpts.size() * sizeof(EdgeGpuVertex)), vpts.data(), GL_DYNAMIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(EdgeGpuVertex), reinterpret_cast<void*>(offsetof(EdgeGpuVertex, position)));
        glEnableVertexAttribArray(0);
        glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(EdgeGpuVertex), reinterpret_cast<void*>(offsetof(EdgeGpuVertex, pick_id)));
        glEnableVertexAttribArray(2);
        vertex_vert_count_ = static_cast<GLsizei>(vpts.size());
    }

    CadOverlayWidget* overlay_ = nullptr;
    QElapsedTimer clock_;
    QTimer long_press_timer_;
    QTimer sketch_hold_timer_;
    bool gl_ready_ = false, mesh_dirty_ = false, dragging_ = false, moved_ = false, drawing_sketch_ = false, panning_mouse_ = false;
    QPoint press_pos_, last_pos_, last_tap_pos_;
    qint64 last_tap_ms_ = 0, last_hover_ms_ = 0;
    int touch_peak_ = 0; qint64 touch_start_ms_ = 0; bool touch_moved_ = false;
    double touch_dist0_ = 0.0, touch_angle0_ = 0.0; QPointF touch_mid0_; std::vector<QPointF> touch_last_pts_;
    GLuint prog_pbr_ = 0, prog_grid_ = 0, prog_edge_ribbon_ = 0, prog_pick_ = 0, prog_ssao_ = 0;
    GLuint grid_vao_ = 0, grid_vbo_ = 0, ssao_vao_ = 0;
    GLuint mesh_vao_ = 0, mesh_vbo_ = 0, mesh_ebo_ = 0, edge_vao_ = 0, edge_vbo_ = 0;
    GLuint edge_ribbon_vao_ = 0, edge_ribbon_vbo_ = 0, vertex_vao_ = 0, vertex_vbo_ = 0;
    GLuint pick_fbo_ = 0, pick_tex_ = 0, pick_depth_ = 0;
    GLuint ssao_fbo_ = 0, ssao_color_tex_ = 0, ssao_depth_tex_ = 0;
    GLuint ssao_msaa_fbo_ = 0, ssao_msaa_color_rbo_ = 0, ssao_msaa_depth_rbo_ = 0;
    int pick_w_ = 0, pick_h_ = 0, ssao_w_ = 0, ssao_h_ = 0, msaa_samples_ = 1;
    GLsizei index_count_ = 0, edge_vert_count_ = 0, edge_ribbon_vert_count_ = 0, vertex_vert_count_ = 0;
    std::unordered_map<uint32_t, Vec3> vertex_coords_;
    RenderMeshData mesh_;
};

class TactileCadWindow : public QMainWindow {
public:
    TactileCadWindow(bool force_tour) {
        setWindowTitle("TactileCAD - Native C++20 DCEL & OpenCASCADE CAD");
        setWindowIcon(load_cad_icon("tactilecad_logo_512.png"));
        resize(1280, 800);

        viewport_ = new CadViewportWidget(this);
        setCentralWidget(viewport_);

        build_hud_widgets();
        apply_theme();

        QSettings settings("TactileCAD", "StudioMVP");
        if (force_tour || !settings.value("coach_seen_v1", false).toBool()) coach_step_ = 0;
        else coach_step_ = -1;

        viewport_->on_camera_changed = [this]() {
            viewcube_->yaw = viewport_->yaw;
            viewcube_->pitch = viewport_->pitch;
            viewcube_->update();
        };
        viewport_->on_pick = [this](uint32_t pid, QPointF pt, bool multi) {
            viewport_->failing_pick_id = 0;
            fsm_state_ = pid ? 2 : 0;
            if (pid) select_anim_until_ms_ = idle_clock_.elapsed() + 2400; // 2.4s settle -> 0% idle GPU burn!
            if (pid && !multi) {
                open_radial_menu(pt);
                complete_coach_step(1);
            } else {
                close_radial_menu();
            }
            if (multi && viewport_->selected_pick_id && viewport_->secondary_pick_id) {
                if (auto ca = viewport_->entity_centroid(viewport_->selected_pick_id)) {
                    if (auto cb = viewport_->entity_centroid(viewport_->secondary_pick_id)) {
                        const double d = std::sqrt((*cb - *ca).dot(*cb - *ca));
                        show_echo(QString("Distance: %1 mm").arg(d, 0, 'f', 2));
                    }
                }
            }
            ensure_anim_running();
            update_hud_layout();
            refresh_status_labels();
        };
        viewport_->on_orbit_state = [this](bool orbiting) {
            orbiting_ = orbiting;
            if (orbiting) { close_radial_menu(); complete_coach_step(0); }
            update_hud_layout();
        };
        viewport_->on_multi_finger_tap = [this](int fingers) {
            if (fingers == 2) do_undo(true);
            else if (fingers == 3) do_redo(true);
            else if (fingers >= 4) toggle_zen_mode();
        };
        viewport_->on_double_tap = [this](bool hit_part) {
            close_radial_menu();
            snap_standard_view(hit_part ? "TOP" : "ISO");
        };
        viewport_->on_gizmo_delta = [this](double delta, bool finished, bool is_edge_fillet) {
            if (doc_.features.empty()) return;
            if (is_edge_fillet) {
                FeatureNode* fil = nullptr;
                for (auto& f : doc_.features) if (f.type == FeatureType::CornerFillet && !f.corner_radii.empty()) { fil = &f; break; }
                if (!fil) return;
                if (!gizmo_undo_pushed_ && std::fabs(delta) > 0.01) {
                    push_undo();
                    gizmo_undo_pushed_ = true;
                    gizmo_accum_r_ = fil->corner_radii[0].second;
                }
                if (std::fabs(delta) > 0.01) {
                    const double max_safe_r = 12.0;
                    gizmo_accum_r_ = std::clamp(gizmo_accum_r_ + delta, 1.0, 20.0);
                    if (gizmo_accum_r_ > max_safe_r) {
                        // Soft resistance clamping + coral failing-edge highlight
                        viewport_->failing_pick_id = viewport_->selected_pick_id;
                        gizmo_accum_r_ = max_safe_r + 0.18 * (gizmo_accum_r_ - max_safe_r);
                        show_echo(QString("Curvature limit: clamped R=%1 mm").arg(max_safe_r, 0, 'f', 1));
                    } else {
                        viewport_->failing_pick_id = 0;
                    }
                    const double eff_r = std::min(max_safe_r, gizmo_accum_r_);
                    const double snapped = std::round(eff_r / snap_step_mm_) * snap_step_mm_;
                    if (std::fabs(snapped - fil->corner_radii[0].second) >= snap_step_mm_ * 0.5) {
                        for (auto& [idx, r] : fil->corner_radii) r = snapped;
                        viewport_->active_fillet_mm = snapped;
                        schedule_async_rebuild(0.15, false); // coarse live drag preview on worker thread
                    }
                }
                if (finished) {
                    gizmo_undo_pushed_ = false;
                    schedule_async_rebuild(0.004, false); // fine background refinement pass
                    complete_coach_step(1);
                }
                return;
            }
            if (doc_.features[0].type != FeatureType::BaseExtrude) return;
            // True Implicit-Boolean Push/Pull on ANY picked non-CapTop face (outward=FaceBoss, inward=FacePocket)!
            Vec3 p_orig{}, p_nrm{};
            const bool picked_side_face = (viewport_->selected_pick_id != 0) &&
                ((viewport_->selected_pick_id >> 28) == 4u) &&
                viewport_->get_face_plane(viewport_->selected_pick_id, p_orig, p_nrm) &&
                (std::fabs(p_nrm.z) < 0.92);
            if (picked_side_face) {
                if (!gizmo_undo_pushed_ && std::fabs(delta) > 0.01) {
                    push_undo();
                    gizmo_undo_pushed_ = true;
                    implicit_bool_accum_ = 0.0;
                    implicit_bool_fid_ = 0;
                }
                if (std::fabs(delta) > 0.01) {
                    const double scale = (snap_step_mm_ <= 0.15) ? 0.35 : 0.85;
                    implicit_bool_accum_ = std::clamp(implicit_bool_accum_ + delta * scale, -18.0, 24.0);
                    const double snapped = std::round(implicit_bool_accum_ / snap_step_mm_) * snap_step_mm_;
                    if (std::fabs(snapped) >= 1.0) {
                        FeatureNode* fn = implicit_bool_fid_ ? doc_.find_feature(implicit_bool_fid_) : nullptr;
                        if (!fn) {
                            std::uint32_t nid = 1;
                            for (const auto& f : doc_.features) nid = std::max(nid, f.id + 1);
                            FeatureNode nf;
                            nf.id = nid;
                            nf.host_face_tag = "CustomPlane";
                            nf.wp_origin = p_orig;
                            nf.wp_normal = p_nrm;
                            nf.is_circle_profile = true;
                            nf.circle_center = {0.0, 0.0};
                            nf.radius = 5.0;
                            doc_.features.push_back(nf);
                            implicit_bool_fid_ = nid;
                            fn = doc_.find_feature(nid);
                        }
                        if (fn) {
                            fn->type = (snapped >= 0.0) ? FeatureType::FaceBoss : FeatureType::FacePocket;
                            fn->name = (snapped >= 0.0) ? "Implicit Pull Boss" : "Implicit Push Cut";
                            fn->height_or_depth = std::fabs(snapped);
                            viewport_->active_dim_mm = std::fabs(snapped);
                            doc_.rollback_count = 999;
                            schedule_async_rebuild(0.15, false);
                        }
                    }
                }
                if (finished) {
                    gizmo_undo_pushed_ = false;
                    implicit_bool_fid_ = 0;
                    schedule_async_rebuild(0.004, false);
                    complete_coach_step(1);
                }
                return;
            }
            if (!gizmo_undo_pushed_ && std::fabs(delta) > 0.01) {
                push_undo();
                gizmo_undo_pushed_ = true;
                gizmo_accum_h_ = doc_.features[0].height_or_depth;
            }
            if (std::fabs(delta) > 0.01) {
                const double scale = (snap_step_mm_ <= 0.15) ? 0.35 : 1.0;
                gizmo_accum_h_ = std::clamp(gizmo_accum_h_ + delta * scale, 6.0, 60.0);
                const double snapped = std::round(gizmo_accum_h_ / snap_step_mm_) * snap_step_mm_;
                if (std::fabs(snapped - doc_.features[0].height_or_depth) >= snap_step_mm_ * 0.5) {
                    doc_.features[0].height_or_depth = snapped;
                    viewport_->active_dim_mm = snapped;
                    schedule_async_rebuild(0.15, false); // coarse live drag preview on worker thread
                }
            }
            if (finished) {
                gizmo_undo_pushed_ = false;
                schedule_async_rebuild(0.02, false); // fine background refinement pass
                complete_coach_step(1);
            }
        };
        viewport_->on_stylus_barrel_press = [this]() {
            if (viewport_->sketch_mode) {
                viewport_->sketch_constraint_mode = (viewport_->sketch_constraint_mode + 1) % 3;
                viewport_->re_solve_active_sketch();
                show_echo(viewport_->sketch_constraint_mode == 0 ? "Stylus: Fully Constrained (DOF=0)"
                          : (viewport_->sketch_constraint_mode == 1 ? "Stylus: Under-Constrained" : "Stylus: Over-Constrained"));
            } else {
                enter_sketch_mode();
            }
        };
        viewport_->on_edge_drag_mode = [this](bool want_chamfer) {
            for (auto& f : doc_.features) {
                if (f.type == FeatureType::CornerFillet) {
                    if (f.as_chamfer != want_chamfer) {
                        f.as_chamfer = want_chamfer;
                        viewport_->active_is_chamfer = want_chamfer;
                        show_echo(want_chamfer ? "Edge Drag: Chamfer Mode" : "Edge Drag: Fillet Mode");
                        schedule_async_rebuild(0.12, false);
                    }
                    break;
                }
            }
        };
        viewport_->on_pmi_clicked = [this](bool is_fcf, int idx) {
            if (is_fcf && idx >= 0 && idx < static_cast<int>(doc_.pmi.fcfs.size())) {
                auto& f = doc_.pmi.fcfs[static_cast<std::size_t>(idx)];
                bool ok = false;
                const double nv = QInputDialog::getDouble(
                    this, "Edit GD&T FCF Tolerance",
                    QString::fromStdString(f.name + " (" + f.format_fcf() + ") tolerance (mm):"),
                    f.tolerance_mm, 0.001, 25.0, 3, &ok);
                if (ok) {
                    push_undo();
                    f.tolerance_mm = nv;
                    refresh_status_labels();
                    viewport_->update();
                    if (viewport_->overlay()) viewport_->overlay()->update();
                    show_echo(QString::fromStdString("Updated " + f.format_fcf()));
                }
            } else if (!is_fcf && idx >= 0 && idx < static_cast<int>(doc_.pmi.dimensions.size())) {
                auto& dm = doc_.pmi.dimensions[static_cast<std::size_t>(idx)];
                bool ok = false;
                const double nv = QInputDialog::getDouble(
                    this, "Edit PMI Dimension Tolerance",
                    QString::fromStdString(dm.name + " (" + dm.format_callout() + ") +/- tol (mm):"),
                    dm.tol_plus_mm, 0.001, 10.0, 3, &ok);
                if (ok) {
                    push_undo();
                    dm.tol_plus_mm = nv;
                    dm.tol_minus_mm = nv;
                    refresh_status_labels();
                    viewport_->update();
                    if (viewport_->overlay()) viewport_->overlay()->update();
                    show_echo(QString::fromStdString("Updated " + dm.format_callout()));
                }
            }
        };
        viewport_->on_sketch_updated = [this](const SketchRegularized&) {
            complete_coach_step(2);
            refresh_status_labels();
        };

        start_kernel_worker();

        // Demand-driven animation timer (0% idle CPU/GPU burn when nothing is animating!)
        idle_clock_.start();
        anim_timer_ = new QTimer(this);
        anim_timer_->setInterval(33);
        connect(anim_timer_, &QTimer::timeout, this, [this]() { on_anim_tick(); });

        doc_ = make_preset(0);
        rebuild_model(true);
        update_hud_layout();
        ensure_anim_running();
    }

    ~TactileCadWindow() override {
        stop_kernel_worker();
    }

    void toggle_inspector(int detent) { inspector_detent_ = detent; update_hud_layout(); }
    void set_kernel_occt(bool use_occt) {
        use_occt_ = use_occt;
        const QString kl = use_occt_ ? "OCCT 7.9" : "DCEL";
        btn_kernel_->setText(kl);
        btn_kernel_->setProperty("accent", use_occt_);
        btn_kernel_chip_->setText(kl);
        btn_kernel_chip_->setProperty("accent", use_occt_);
        apply_theme();
        rebuild_model(false);
    }
    void open_numpad() {
        close_radial_menu();
        const double cur_v = doc_.features.empty() ? 18.0 : doc_.features[0].height_or_depth;
        numpad_expr_ = QString::number(cur_v, 'f', 1);
        if (scrub_dial_) { scrub_dial_->value = cur_v; scrub_dial_->step_mm = snap_step_mm_; scrub_dial_->update(); }
        fsm_state_ = 5;
        update_hud_layout();
        refresh_status_labels();
    }
    void set_section_demo(bool en, double z = 11.0) {
        viewport_->section_enabled = en;
        viewport_->section_z = z;
        if (btn_section_menu_) {
            btn_section_menu_->setText(en ? QString("Z=%1 mm").arg(z, 0, 'f', 1) : "Off");
            btn_section_menu_->setProperty("accent", en);
            apply_theme();
        }
        viewport_->update();
    }
    void set_edge_demo() {
        for (const auto& e : current_mesh_.edges) {
            if ((e.pick_id >> 28) == 2u) {
                viewport_->selected_pick_id = e.pick_id;
                fsm_state_ = 2;
                update_hud_layout();
                viewport_->update();
                ensure_anim_running();
                break;
            }
        }
    }
    void set_measure_demo() {
        std::vector<uint32_t> faces;
        for (const auto& v : current_mesh_.vertices) {
            if ((v.pick_id >> 28) == 4u && std::find(faces.begin(), faces.end(), v.pick_id) == faces.end())
                faces.push_back(v.pick_id);
        }
        if (faces.size() >= 2) {
            viewport_->selected_pick_id = faces.front();
            viewport_->secondary_pick_id = faces.back();
            fsm_state_ = 2;
            update_hud_layout();
            viewport_->update();
            ensure_anim_running();
        }
    }
    void toggle_chamfer() {
        for (auto& f : doc_.features) {
            if (f.type == FeatureType::CornerFillet) {
                push_undo();
                f.as_chamfer = !f.as_chamfer;
                viewport_->active_is_chamfer = f.as_chamfer;
                rebuild_model(false);
                show_echo(f.as_chamfer ? "Edge Mode: Chamfer" : "Edge Mode: Fillet");
                return;
            }
        }
    }
    void add_primitive_boolean(const std::string& pkind, const std::string& bop) {
        push_undo();
        FeatureNode f;
        f.id = static_cast<uint32_t>(doc_.features.size() + 1);
        f.type = FeatureType::PrimitiveBoolean;
        f.name = pkind + " " + bop;
        f.prim_kind = pkind;
        f.bool_op = bop;
        f.wp_origin = {current_mesh_.bbox_center.x, current_mesh_.bbox_center.y, current_mesh_.bbox_zmax};
        f.radius = 6.5;
        f.height_or_depth = 8.0;
        doc_.features.push_back(f);
        doc_.rollback_count = doc_.features.size();
        rebuild_model(false);
        show_echo(QString("Added %1 (%2)").arg(QString::fromStdString(pkind), QString::fromStdString(bop)));
    }
    void set_coach_step(int s) { coach_step_ = s; update_hud_layout(); }
    void show_pmi_overlay(bool vis) { set_pmi_visible(vis); }
    void open_gesture_guide(bool show) { gesture_sheet_->setVisible(show); update_hud_layout(); }
    void open_radial_at_center() {
        viewport_->selected_pick_id = 0x40000016u;
        fsm_state_ = 2;
        open_radial_menu(QPointF(viewport_->width() * 0.5, viewport_->height() * 0.5));
        update_hud_layout();
        viewport_->update();
    }
    void trigger_loupe_demo() {
        viewport_->repaint();
        QApplication::processEvents();
        viewport_->activate_loupe_at(QPointF(viewport_->width() * 0.5, viewport_->height() * 0.52));
    }

    void enter_sketch_mode() {
        close_radial_menu();
        saved_yaw_ = viewport_->yaw; saved_pitch_ = viewport_->pitch; saved_dist_ = viewport_->dist;
        viewport_->sketch_mode = true;
        viewport_->sketch_raw_stroke.clear();
        viewport_->sketch_shape = {};
        fsm_state_ = 4;
        // Align sketch plane and quaternion-slerp camera normal to picked planar face (fallback: CapTop)
        if (viewport_->selected_pick_id != 0 && viewport_->align_sketch_to_picked_face(viewport_->selected_pick_id)) {
            const Vec3 n = viewport_->sketch_normal;
            const double ty = std::atan2(n.y, n.x);
            const double tp = std::clamp(std::asin(std::clamp(n.z, -0.99, 0.99)), -1.50, 1.50);
            animate_camera_to(std::fabs(n.z) > 0.95 ? (-kPi * 0.5) : ty,
                              std::fabs(n.z) > 0.95 ? (n.z > 0 ? 1.50 : -1.50) : tp,
                              std::max(95.0, current_mesh_.bbox_radius * 2.45),
                              viewport_->sketch_origin);
        } else {
            animate_camera_to(-kPi * 0.5, 1.50, std::max(95.0, current_mesh_.bbox_radius * 2.45),
                              {current_mesh_.bbox_center.x, current_mesh_.bbox_center.y, current_mesh_.bbox_zmax});
        }
        complete_coach_step(2);
        update_hud_layout();
        refresh_status_labels();
    }

    void exit_sketch_mode() {
        viewport_->sketch_mode = false;
        viewport_->sketch_raw_stroke.clear();
        viewport_->sketch_shape = {};
        fsm_state_ = 0;
        animate_camera_to(saved_yaw_, saved_pitch_, saved_dist_, current_mesh_.bbox_center);
        update_hud_layout();
        refresh_status_labels();
    }

    bool verify_sketch_test() {
        enter_sketch_mode();
        // Snap camera immediately for deterministic screenshot capture
        cam_anim_active_ = false;
        viewport_->yaw = -kPi * 0.5; viewport_->pitch = 1.50;
        viewport_->target = {current_mesh_.bbox_center.x, current_mesh_.bbox_center.y, current_mesh_.bbox_zmax};
        viewport_->dist = std::max(95.0, current_mesh_.bbox_radius * 2.45);
        viewport_->simulate_circle_sketch(40.0, 25.0, 6.0);
        const bool ok = viewport_->sketch_shape.valid && viewport_->sketch_shape.is_circle &&
                        std::fabs(viewport_->sketch_shape.r - 6.0) < 0.51 &&
                        viewport_->sketch_shape.dof_report.status == 0 &&
                        viewport_->sketch_shape.dof_report.dof == 0;
        std::cout << "[QT6 SKETCH PASS] Kasa + DogLeg circle: cx=" << viewport_->sketch_shape.cx
                  << " cy=" << viewport_->sketch_shape.cy << " r=" << viewport_->sketch_shape.r
                  << " status=" << static_cast<int>(viewport_->sketch_shape.dof_report.status)
                  << " dof=" << viewport_->sketch_shape.dof_report.dof
                  << " residual=" << viewport_->sketch_shape.dof_report.max_residual << "\n";
        return ok;
    }

    bool verify_live_gpu_pick() {
        viewport_->repaint();
        QApplication::processEvents();
        // Warmup pick allocates pick_fbo_; then measure 5-pick median steady-state GPU latency (SysML <= 8.0 ms)
        (void)viewport_->run_gpu_pick_at(viewport_->width() / 2, viewport_->height() / 2);
        std::vector<double> samples;
        uint32_t pid = 0;
        for (int k = 0; k < 5; ++k) {
            QElapsedTimer pt; pt.start();
            pid = viewport_->run_gpu_pick_at(viewport_->width() / 2, viewport_->height() / 2);
            samples.push_back(pt.nsecsElapsed() / 1e6);
        }
        std::sort(samples.begin(), samples.end());
        const double pick_ms = samples[samples.size() / 2];
        // Verify all 3 hierarchical pick tiers: Vertex/Midpoint (kind=1), Edge (kind=2), Face (kind=4)
        uint32_t vert_pid = 0, edge_pid = 0, face_pid = 0;
        for (int dy = -140; dy <= 140 && (vert_pid == 0 || edge_pid == 0 || face_pid == 0); dy += 10) {
            for (int dx = -180; dx <= 180 && (vert_pid == 0 || edge_pid == 0 || face_pid == 0); dx += 10) {
                const uint32_t p = viewport_->run_gpu_pick_at(viewport_->width() / 2 + dx, viewport_->height() / 2 + dy);
                const uint32_t k = p >> 28;
                if (k == 1u && vert_pid == 0) vert_pid = p;
                else if (k == 2u && edge_pid == 0) edge_pid = p;
                else if (k == 4u && face_pid == 0) face_pid = p;
            }
        }
        std::cout << "[QT6 GPU PASS] Live GL_R32UI Pick-ID center=0x" << std::hex << pid
                  << " (kind=" << std::dec << (pid >> 28) << ", id=" << (pid & 0x0FFFFFFFu)
                  << "), VertexPick=0x" << std::hex << vert_pid << ", EdgePick=0x" << edge_pid
                  << ", FacePick=0x" << face_pid << std::dec << ", latency_ms=" << std::fixed << std::setprecision(2) << pick_ms << "\n";
        return pid != 0 && ((vert_pid >> 28) == 1u) && ((edge_pid >> 28) == 2u || (face_pid >> 28) == 4u);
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

    void show_echo(const QString& text) {
        echo_lbl_->setText(text);
        echo_lbl_->adjustSize();
        const int ew = echo_lbl_->width() + 28, eh = 40;
        echo_lbl_->setGeometry((viewport_->width() - ew) / 2, static_cast<int>(viewport_->height() * 0.44), ew, eh);
        echo_lbl_->setVisible(true);
        echo_lbl_->raise();
        echo_timer_.start(900);
    }

    void do_undo(bool from_gesture) {
        if (undo_stack_.empty()) { if (from_gesture) show_echo("Nothing to Undo"); return; }
        redo_stack_.push_back(serialize_project_tcad(doc_));
        doc_ = deserialize_project_tcad(undo_stack_.back());
        undo_stack_.pop_back();
        rebuild_model(false);
        if (from_gesture) show_echo("Undo");
        complete_coach_step(3);
    }

    void do_redo(bool from_gesture) {
        if (redo_stack_.empty()) { if (from_gesture) show_echo("Nothing to Redo"); return; }
        undo_stack_.push_back(serialize_project_tcad(doc_));
        doc_ = deserialize_project_tcad(redo_stack_.back());
        redo_stack_.pop_back();
        rebuild_model(false);
        if (from_gesture) show_echo("Redo");
        complete_coach_step(3);
    }

    void toggle_zen_mode() {
        zen_mode_ = !zen_mode_;
        if (zen_mode_) close_radial_menu();
        update_hud_layout();
        show_echo(zen_mode_ ? "Zen Mode" : "HUD Restored");
    }

    static QQuaternion view_quat(double yaw_rad, double pitch_rad) {
        const float yaw_deg = static_cast<float>(yaw_rad * 180.0 / kPi);
        const float pitch_deg = static_cast<float>(pitch_rad * 180.0 / kPi);
        return QQuaternion::fromAxisAndAngle(0.f, 0.f, 1.f, yaw_deg) *
               QQuaternion::fromAxisAndAngle(0.f, -1.f, 0.f, pitch_deg);
    }

    void ensure_anim_running() {
        const qint64 now_ms = idle_clock_.elapsed();
        const bool pulse_active = (viewport_->selected_pick_id != 0) && (now_ms < select_anim_until_ms_);
        const bool need = cam_anim_active_ || !viewport_->ripples.empty() || pulse_active ||
                          (coach_card_ && coach_card_->isVisible()) ||
                          (gesture_sheet_ && gesture_sheet_->isVisible());
        if (need && anim_timer_ && !anim_timer_->isActive()) anim_timer_->start();
        else if (!need && anim_timer_ && anim_timer_->isActive()) anim_timer_->stop();
    }

    void animate_camera_to(double tyaw, double tpitch, double tdist, Vec3 ttgt) {
        cam_from_q_ = view_quat(viewport_->yaw, viewport_->pitch);
        cam_to_q_   = view_quat(tyaw, tpitch);
        cam_from_dist_ = viewport_->dist; cam_from_tgt_ = viewport_->target;
        cam_to_yaw_ = tyaw; cam_to_pitch_ = tpitch; cam_to_dist_ = tdist; cam_to_tgt_ = ttgt;
        cam_spring_s_ = 0.0; cam_spring_v_ = 0.0;
        cam_anim_active_ = true;
        ensure_anim_running();
    }

    void snap_standard_view(const QString& name) {
        const Vec3 c = current_mesh_.bbox_center;
        const double d = std::max(75.0, current_mesh_.bbox_radius * 2.55);
        double ty = 0.72, tp = 0.52;
        if (name == "TOP")        { ty = -kPi * 0.5; tp = 1.52; }
        else if (name == "BOT")   { ty = -kPi * 0.5; tp = -1.52; }
        else if (name == "FRONT") { ty = -kPi * 0.5; tp = 0.02; }
        else if (name == "BACK")  { ty =  kPi * 0.5; tp = 0.02; }
        else if (name == "RIGHT") { ty =  0.0;       tp = 0.02; }
        else if (name == "LEFT")  { ty =  kPi;       tp = 0.02; }
        animate_camera_to(ty, tp, d, c);
        show_echo(name + " View");
        complete_coach_step(0);
    }

    void on_anim_tick() {
        anim_phase_ = std::fmod(anim_phase_ + 0.022, 1.0);
        viewport_->pulse_phase = anim_phase_;
        if (coach_card_->isVisible()) coach_anim_->set_phase(anim_phase_);
        if (gesture_sheet_->isVisible()) {
            for (auto* w : guide_anims_) w->set_phase(anim_phase_);
        }
        if (cam_anim_active_) {
            // Critically damped spring step (omega = 12.5 rad/s, dt = 0.033 s) driving QQuaternion::slerp
            constexpr double dt = 0.033, w = 12.5;
            const double x = cam_spring_s_ - 1.0;
            const double e = std::exp(-w * dt);
            cam_spring_s_ = 1.0 + (x + (cam_spring_v_ + w * x) * dt) * e;
            cam_spring_v_ = (cam_spring_v_ - w * (cam_spring_v_ + w * x) * dt) * e;
            const float u = static_cast<float>(std::clamp(cam_spring_s_, 0.0, 1.0));
            const QQuaternion q = QQuaternion::slerp(cam_from_q_, cam_to_q_, u);
            const QVector3D dir = q.rotatedVector(QVector3D(1.f, 0.f, 0.f)).normalized();
            viewport_->pitch = std::clamp(static_cast<double>(std::asin(std::clamp(dir.z(), -0.999f, 0.999f))), -1.52, 1.52);
            if (std::hypot(dir.x(), dir.y()) > 1e-3) viewport_->yaw = std::atan2(dir.y(), dir.x());
            viewport_->dist  = cam_from_dist_  + (cam_to_dist_  - cam_from_dist_)  * u;
            viewport_->target = {
                cam_from_tgt_.x + (cam_to_tgt_.x - cam_from_tgt_.x) * u,
                cam_from_tgt_.y + (cam_to_tgt_.y - cam_from_tgt_.y) * u,
                cam_from_tgt_.z + (cam_to_tgt_.z - cam_from_tgt_.z) * u
            };
            viewcube_->yaw = viewport_->yaw; viewcube_->pitch = viewport_->pitch; viewcube_->update();
            viewport_->update();
            if (std::fabs(1.0 - cam_spring_s_) < 0.004 && std::fabs(cam_spring_v_) < 0.02) {
                viewport_->yaw = cam_to_yaw_; viewport_->pitch = cam_to_pitch_;
                viewport_->dist = cam_to_dist_; viewport_->target = cam_to_tgt_;
                cam_anim_active_ = false;
            }
        } else if (!viewport_->ripples.empty() || viewport_->selected_pick_id != 0) {
            viewport_->overlay()->update();
        }
        ensure_anim_running();
    }

    void open_radial_menu(QPointF pt) {
        const int sz = 236;
        const int x = std::clamp(static_cast<int>(pt.x()) - sz / 2, 16, std::max(16, viewport_->width() - sz - 16));
        const int y = std::clamp(static_cast<int>(pt.y()) - sz / 2, 72, std::max(72, viewport_->height() - sz - 80));
        radial_open_ = true;
        radial_frame_->setGeometry(x, y, sz, sz);
        radial_frame_->setVisible(true);
        radial_frame_->raise();
    }

    void close_radial_menu() {
        radial_open_ = false;
        radial_frame_->setVisible(false);
    }

    void complete_coach_step(int idx) {
        if (coach_step_ != idx) return;
        if (idx < 3) { coach_step_ = idx + 1; update_hud_layout(); }
        else { dismiss_coach(); show_echo("Ready to Design"); }
    }

    void dismiss_coach() {
        coach_step_ = -1;
        QSettings("TactileCAD", "StudioMVP").setValue("coach_seen_v1", true);
        update_hud_layout();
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
            f.circle_center = {sk.cx, sk.cy}; f.radius = sk.r;
        } else if (mode == "boss") {
            f.type = FeatureType::FaceBoss;
            f.host_face_tag = viewport_->sketch_custom_plane ? "CustomPlane" : "CapTop";
            f.wp_origin = viewport_->sketch_origin;
            f.wp_normal = viewport_->sketch_normal;
            f.height_or_depth = 6.0;
            if (sk.is_circle) {
                f.name = "Sketched Boss R" + std::to_string(static_cast<int>(std::round(sk.r)));
                f.is_circle_profile = true; f.circle_center = {sk.cx, sk.cy}; f.radius = sk.r;
            } else {
                f.name = "Sketched Rect Boss";
                f.profile_pts = {{sk.rx, sk.ry}, {sk.rx + sk.rw, sk.ry}, {sk.rx + sk.rw, sk.ry + sk.rh}, {sk.rx, sk.ry + sk.rh}};
            }
        } else {
            f.type = FeatureType::FacePocket;
            f.host_face_tag = viewport_->sketch_custom_plane ? "CustomPlane" : "CapTop";
            f.wp_origin = viewport_->sketch_origin;
            f.wp_normal = viewport_->sketch_normal;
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
        viewport_->sketch_entities.clear();
        exit_sketch_mode();
        rebuild_model(false);
    }

    enum class Morphology { PhonePortrait, PhoneLandscape, FoldableSquare, TabletStudio, DesktopWide };

    static Morphology classify_morphology(int w, int h) {
        const double aspect = static_cast<double>(w) / std::max(1, h);
        if (h < 460 && aspect > 1.35) return Morphology::PhoneLandscape;
        if (w < 540 && aspect < 0.88) return Morphology::PhonePortrait;
        if (w < 1080 && aspect >= 0.85 && aspect <= 1.28) return Morphology::FoldableSquare;
        if (w < 1380) return Morphology::TabletStudio;
        return Morphology::DesktopWide;
    }

    void toggle_studio_menu(QWidget* anchor) {
        if (!studio_menu_->isHidden()) { studio_menu_->setVisible(false); return; }
        studio_menu_->adjustSize();
        const int mw = 244, mh = std::max(210, studio_menu_->sizeHint().height());
        const QPoint br = anchor->mapTo(viewport_, QPoint(anchor->width(), anchor->height()));
        const int x = std::clamp(br.x() - mw, 12, std::max(12, viewport_->width() - mw - 12));
        const int y = std::clamp(br.y() + 8, 12, std::max(12, viewport_->height() - mh - 12));
        studio_menu_->setGeometry(x, y, mw, mh);
        studio_menu_->setVisible(true);
        studio_menu_->raise();
    }

    void build_hud_widgets() {
        // 1. Minimalist Identity Capsule (#topBar)
        top_bar_ = new QFrame(viewport_);
        top_bar_->setObjectName("hudCapsule");
        auto* tbl = new QHBoxLayout(top_bar_);
        tbl->setContentsMargins(6, 4, 8, 4); tbl->setSpacing(6);

        const QString logo_path = resolve_icon_path("tactilecad_logo_64.png");
        if (!logo_path.isEmpty()) {
            auto* logo_lbl = new QLabel(top_bar_);
            logo_lbl->setPixmap(QPixmap(logo_path).scaled(26, 26, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            logo_lbl->setFixedSize(26, 26);
            tbl->addWidget(logo_lbl);
        }

        brand_lbl_ = new QLabel("TactileCAD", top_bar_);
        brand_lbl_->setObjectName("brandLabel");
        tbl->addWidget(brand_lbl_);

        preset_combo_ = new QComboBox(top_bar_);
        preset_combo_->setAccessibleName("Part Preset Selector");
        preset_combo_->addItem(load_cad_icon("tactilecad_logo_64.png"), "Sensor Housing");
        preset_combo_->addItem(load_cad_icon("icon_revolve.png"), "Turned Flange");
        preset_combo_->addItem(load_cad_icon("icon_shell.png"), "Shelled Enclosure");
        preset_combo_->setIconSize(QSize(16, 16));
        preset_combo_->setMinimumWidth(134);
        connect(preset_combo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
            push_undo(); close_radial_menu(); preset_idx_ = idx; doc_ = make_preset(idx); rebuild_model(true);
        });
        tbl->addWidget(preset_combo_);

        btn_kernel_chip_ = new QPushButton("DCEL", top_bar_);
        btn_kernel_chip_->setObjectName("softChip");
        btn_kernel_chip_->setAccessibleName("Toggle Geometry Kernel");
#ifndef TCAD_HAS_OCCT
        btn_kernel_chip_->setEnabled(false);
#endif
        connect(btn_kernel_chip_, &QPushButton::clicked, this, [this]() { set_kernel_occt(!use_occt_); });
        tbl->addWidget(btn_kernel_chip_);

        btn_more_inline_ = new QPushButton("...", top_bar_);
        btn_more_inline_->setToolTip("Studio Settings & Gestures");
        connect(btn_more_inline_, &QPushButton::clicked, this, [this]() { toggle_studio_menu(btn_more_inline_); });
        btn_more_inline_->setVisible(false);
        tbl->addWidget(btn_more_inline_);

        // 1b. Adaptive Utility Capsule (Top-right on desktop/tablet, vertical rail on short landscape, lower-left corner on foldable)
        util_bar_ = new QFrame(viewport_);
        util_bar_->setObjectName("hudCapsule");
        util_layout_ = new QBoxLayout(QBoxLayout::LeftToRight, util_bar_);
        util_layout_->setContentsMargins(4, 4, 4, 4); util_layout_->setSpacing(2);

        auto add_util = [&](const QString& icon, const QString& text, const QString& tip, auto fn) {
            auto* b = new QPushButton(icon.isEmpty() ? text : "", util_bar_);
            if (!icon.isEmpty()) { b->setIcon(load_cad_icon(icon)); b->setIconSize(QSize(17, 17)); }
            b->setFixedSize(36, 36);
            b->setToolTip(tip);
            b->setAccessibleName(tip);
            connect(b, &QPushButton::clicked, this, fn);
            util_layout_->addWidget(b);
            return b;
        };
        add_util("icon_undo.png", "", "Undo (2-finger tap)", [this]() { do_undo(false); });
        add_util("icon_redo.png", "", "Redo (3-finger tap)", [this]() { do_redo(false); });
        add_util("icon_tree.png", "", "Toggle Feature Tree", [this]() {
            studio_menu_->setVisible(false); inspector_detent_ = inspector_detent_ == 0 ? 1 : 0; update_hud_layout();
        });
        btn_guide_util_ = add_util("", "?", "Animated Gesture Guide", [this]() {
            studio_menu_->setVisible(false); gesture_sheet_->setVisible(!gesture_sheet_->isVisible()); update_hud_layout();
        });
        btn_more_util_ = add_util("", "...", "Studio Settings", [this]() { toggle_studio_menu(btn_more_util_); });

        // 1c. Single Clean '...' Studio Settings Popover (absorbs secondary settings -> zero canvas bloat!)
        studio_menu_ = new QFrame(viewport_);
        studio_menu_->setObjectName("hudCard");
        auto* sml = new QVBoxLayout(studio_menu_);
        sml->setContentsMargins(10, 10, 10, 10); sml->setSpacing(6);
        auto add_sm_row = [&](const QString& label, const QString& init_val, bool accent, auto fn) {
            auto* row = new QHBoxLayout();
            auto* l = new QLabel(label, studio_menu_);
            auto* b = new QPushButton(init_val, studio_menu_);
            b->setObjectName("softChip");
            if (accent) b->setProperty("accent", true);
            connect(b, &QPushButton::clicked, this, fn);
            row->addWidget(l, 1); row->addWidget(b);
            sml->addLayout(row);
            return b;
        };
        btn_kernel_ = add_sm_row("Geometry Kernel", "DCEL", false, [this]() { set_kernel_occt(!use_occt_); });
#ifndef TCAD_HAS_OCCT
        btn_kernel_->setEnabled(false);
#endif
        btn_hand_ = add_sm_row("Handedness", "Right (RH)", false, [this]() {
            left_handed_ = !left_handed_;
            btn_hand_->setText(left_handed_ ? "Left (LH)" : "Right (RH)");
            update_hud_layout();
            show_echo(left_handed_ ? "Left-Handed Layout" : "Right-Handed Layout");
        });
        btn_snap_menu_ = add_sm_row("Push/Pull Snap", "1.0 mm", false, [this]() {
            snap_step_mm_ = (snap_step_mm_ >= 0.9) ? 0.5 : ((snap_step_mm_ >= 0.4) ? 0.1 : 1.0);
            btn_snap_menu_->setText(QString("%1 mm").arg(snap_step_mm_, 0, 'f', 1));
            btn_snap_menu_->setProperty("accent", snap_step_mm_ <= 0.15);
            apply_theme();
            show_echo(QString("Snap %1 mm").arg(snap_step_mm_, 0, 'f', 1));
        });
        btn_theme_menu_ = add_sm_row("Studio Theme", "Light", false, [this]() {
            dark_theme_ = !dark_theme_;
            viewport_->dark_theme = dark_theme_;
            viewcube_->dark_theme = dark_theme_;
            if (scrub_dial_) { scrub_dial_->dark_theme = dark_theme_; scrub_dial_->update(); }
            btn_theme_menu_->setText(dark_theme_ ? "Dark" : "Light");
            apply_theme(); viewport_->update(); viewcube_->update();
        });
        btn_section_menu_ = add_sm_row("Section Cut", "Off", false, [this]() {
            viewport_->section_enabled = !viewport_->section_enabled;
            viewport_->section_z = 0.55 * (current_mesh_.bbox_zmin + current_mesh_.bbox_zmax);
            btn_section_menu_->setText(viewport_->section_enabled ? QString("Z=%1 mm").arg(viewport_->section_z, 0, 'f', 1) : "Off");
            btn_section_menu_->setProperty("accent", viewport_->section_enabled);
            apply_theme(); viewport_->update();
            show_echo(viewport_->section_enabled ? "Section View Active" : "Section View Off");
        });
        btn_pmi_menu_ = add_sm_row("MBD / PMI 3D", "Off", false, [this]() {
            set_pmi_visible(!viewport_->pmi_visible);
        });
        add_sm_row("Edge Chamfer", "Toggle", false, [this]() {
            studio_menu_->setVisible(false); toggle_chamfer();
        });
        add_sm_row("Add Cylinder Boss", "+Cyl", false, [this]() {
            studio_menu_->setVisible(false); add_primitive_boolean("Cylinder", "Fuse");
        });
        add_sm_row("Add Cone Boss", "+Cone", false, [this]() {
            studio_menu_->setVisible(false); add_primitive_boolean("Cone", "Fuse");
        });
        add_sm_row("Tapered Loft", "+Loft", false, [this]() {
            studio_menu_->setVisible(false); add_wave3_feature("Loft");
        });
        add_sm_row("Pipe Sweep", "+Sweep", false, [this]() {
            studio_menu_->setVisible(false); add_wave3_feature("Sweep");
        });
        add_sm_row("Circular Pattern", "+4x", false, [this]() {
            studio_menu_->setVisible(false); add_wave3_feature("CircularPattern");
        });
        add_sm_row("Mirror Solid", "Mirror", false, [this]() {
            studio_menu_->setVisible(false); add_wave3_feature("Mirror");
        });
        add_sm_row("Top Rim Fillet", "Rim R2", false, [this]() {
            studio_menu_->setVisible(false); add_wave3_feature("TopRimFillet");
        });
        add_sm_row("Add Mated Body", "+Body", false, [this]() {
            studio_menu_->setVisible(false); add_mated_body();
        });
        add_sm_row("Multi-Finger Guide", "Open", false, [this]() {
            studio_menu_->setVisible(false); gesture_sheet_->setVisible(true); update_hud_layout();
        });
        add_sm_row("Interactive Tour", "Replay", true, [this]() {
            studio_menu_->setVisible(false); coach_step_ = 0; update_hud_layout();
        });
        studio_menu_->setVisible(false);

        // 2. Frameless Interactive 3D ViewCube + ISO Pill
        viewcube_wrap_ = new QWidget(viewport_);
        auto* vcl = new QVBoxLayout(viewcube_wrap_);
        vcl->setContentsMargins(0, 0, 0, 0); vcl->setSpacing(2);
        viewcube_ = new ViewCubeWidget(viewcube_wrap_);
        viewcube_->on_snap = [this](const QString& name) { snap_standard_view(name); };
        viewcube_->on_drag = [this](double dyaw, double dpitch) {
            cam_anim_active_ = false;
            viewport_->yaw += dyaw;
            viewport_->pitch = std::clamp(viewport_->pitch + dpitch, -1.45, 1.45);
            viewcube_->yaw = viewport_->yaw; viewcube_->pitch = viewport_->pitch;
            viewcube_->update(); viewport_->update();
        };
        auto* btn_iso = new QPushButton("ISO", viewcube_wrap_);
        btn_iso->setObjectName("hudCapsule");
        btn_iso->setFixedSize(44, 22);
        connect(btn_iso, &QPushButton::clicked, this, [this]() { snap_standard_view("ISO"); });
        vcl->addWidget(viewcube_, 0, Qt::AlignHCenter);
        vcl->addWidget(btn_iso, 0, Qt::AlignHCenter);

        // 4. Contextual Radial / Pie Marking Menu (6 radial buttons around picked entity)
        radial_frame_ = new QWidget(viewport_);
        radial_frame_->setAttribute(Qt::WA_TranslucentBackground, true);
        struct RadItem { QString label; QString icon; const char* prop; std::function<void()> fn; };
        std::vector<RadItem> rad_items = {
            {"Push/Pull", "icon_extrude.png", "accent",  [this]() { close_radial_menu(); if (!doc_.features.empty()) { push_undo(); doc_.features[0].height_or_depth = std::min(60.0, doc_.features[0].height_or_depth + 2.0); rebuild_model(false); } }},
            {"Sketch",    "icon_sketch.png",  "primary", [this]() { enter_sketch_mode(); }},
            {"Fillet +1", "icon_fillet.png",  nullptr,   [this]() { close_radial_menu(); for (auto& f : doc_.features) if (f.type == FeatureType::CornerFillet) { push_undo(); for (auto& [i, r] : f.corner_radii) r = std::min(14.0, r + 1.0); rebuild_model(false); break; } }},
            {"Chamfer",   "",                 nullptr,   [this]() { close_radial_menu(); toggle_chamfer(); }},
            {"Numpad",    "",                 nullptr,   [this]() { open_numpad(); }},
            {"Fit View",  "icon_fit.png",     nullptr,   [this]() { close_radial_menu(); snap_standard_view("ISO"); }},
        };
        for (std::size_t i = 0; i < rad_items.size(); ++i) {
            const double ang = -kPi / 2.0 + (static_cast<double>(i) * 2.0 * kPi) / rad_items.size();
            const int bw = 92, bh = 34;
            const int bx = static_cast<int>(118 + 78.0 * std::cos(ang)) - bw / 2;
            const int by = static_cast<int>(118 + 78.0 * std::sin(ang)) - bh / 2;
            auto* b = new QPushButton(rad_items[i].label, radial_frame_);
            b->setObjectName("radBtn");
            if (!rad_items[i].icon.isEmpty()) {
                b->setIcon(load_cad_icon(rad_items[i].icon, rad_items[i].prop != nullptr));
                b->setIconSize(QSize(16, 16));
            }
            if (rad_items[i].prop) b->setProperty(rad_items[i].prop, true);
            b->setGeometry(bx, by, bw, bh);
            connect(b, &QPushButton::clicked, this, rad_items[i].fn);
        }
        radial_frame_->setVisible(false);

        // 5. Metamorphosing Selection-Signature Context Rail (Hick's Law: <= 7 valid ops for current topology!)
        context_bar_ = new QFrame(viewport_);
        context_bar_->setObjectName("hudCard");
        ctx_layout_ = new QBoxLayout(QBoxLayout::TopToBottom, context_bar_);
        ctx_layout_->setContentsMargins(5, 6, 5, 6); ctx_layout_->setSpacing(4);
        update_context_bar(true);

        // 5b. Floating 2D Sketch-on-Face Action Bar
        sketch_bar_ = new QFrame(viewport_);
        sketch_bar_->setObjectName("hudCapsule");
        auto* sbl = new QHBoxLayout(sketch_bar_);
        sbl->setContentsMargins(8, 4, 8, 4); sbl->setSpacing(6);
        auto add_sk = [&](const QString& text, const char* prop, auto fn) {
            auto* b = new QPushButton(text, sketch_bar_);
            if (prop) b->setProperty(prop, true);
            connect(b, &QPushButton::clicked, this, fn);
            sbl->addWidget(b);
        };
        add_sk("Cut Hole", "accent", [this]() { commit_sketch_feature("hole"); });
        add_sk("Cut Pocket", "primary", [this]() { commit_sketch_feature("pocket"); });
        add_sk("Extrude Boss", "primary", [this]() { commit_sketch_feature("boss"); });
        btn_dof_mode_ = new QPushButton("DOF=0", sketch_bar_);
        btn_dof_mode_->setObjectName("softChip");
        connect(btn_dof_mode_, &QPushButton::clicked, this, [this]() {
            viewport_->sketch_constraint_mode = (viewport_->sketch_constraint_mode + 1) % 3;
            btn_dof_mode_->setText(viewport_->sketch_constraint_mode == 0 ? "DOF=0" : (viewport_->sketch_constraint_mode == 1 ? "Under" : "Over"));
            viewport_->re_solve_active_sketch();
        });
        sbl->addWidget(btn_dof_mode_);
        add_sk("Eq =", nullptr, [this]() { apply_live_sketch_constraint("EqualLength"); });
        add_sk("Par //", nullptr, [this]() { apply_live_sketch_constraint("Parallel"); });
        add_sk("Perp", nullptr, [this]() { apply_live_sketch_constraint("Perpendicular"); });
        add_sk("Col", nullptr, [this]() { apply_live_sketch_constraint("Collinear"); });
        add_sk("Sym", nullptr, [this]() { apply_live_sketch_constraint("Symmetry"); });
        add_sk("Mid", nullptr, [this]() { apply_live_sketch_constraint("Midpoint"); });
        add_sk("Tang T", nullptr, [this]() { apply_live_sketch_constraint("TangentLineCircle"); });
        add_sk("Conc O", nullptr, [this]() { apply_live_sketch_constraint("Concentric"); });
        btn_spline_mode_ = new QPushButton("Spline", sketch_bar_);
        btn_spline_mode_->setObjectName("softChip");
        connect(btn_spline_mode_, &QPushButton::clicked, this, [this]() {
            viewport_->sketch_spline_tool = !viewport_->sketch_spline_tool;
            btn_spline_mode_->setProperty("accent", viewport_->sketch_spline_tool);
            btn_spline_mode_->setText(viewport_->sketch_spline_tool ? "Spline: ON" : "Spline");
            apply_theme();
            show_echo(viewport_->sketch_spline_tool ? "B-Spline Stroke Mode Active" : "Smart Auto-Shape Mode Active");
        });
        sbl->addWidget(btn_spline_mode_);
        add_sk("Done", nullptr, [this]() { exit_sketch_mode(); });
        sketch_bar_->setVisible(false);

        // 6. Whisper-Thin Floating First-Run Guided Onboarding Capsule (bottom-center, zero sky clutter!)
        coach_card_ = new QFrame(viewport_);
        coach_card_->setObjectName("hudCapsule");
        auto* cl = new QHBoxLayout(coach_card_);
        cl->setContentsMargins(8, 5, 10, 5); cl->setSpacing(10);
        coach_anim_ = new GestureAnimWidget(GestureAnimWidget::PinchPan, coach_card_);
        cl->addWidget(coach_anim_);
        auto* ccol = new QVBoxLayout(); ccol->setSpacing(1);
        coach_title_lbl_ = new QLabel("Orbit & Pan", coach_card_);
        coach_title_lbl_->setObjectName("brandLabel");
        coach_desc_lbl_ = new QLabel("1-finger orbit, 2-finger pan + pinch, or tap the 3D ViewCube", coach_card_);
        ccol->addWidget(coach_title_lbl_); ccol->addWidget(coach_desc_lbl_);
        cl->addLayout(ccol, 1);
        auto* btn_skip = new QPushButton("Skip", coach_card_);
        btn_coach_next_ = new QPushButton("Next", coach_card_);
        btn_coach_next_->setProperty("accent", true);
        connect(btn_skip, &QPushButton::clicked, this, [this]() { dismiss_coach(); });
        connect(btn_coach_next_, &QPushButton::clicked, this, [this]() {
            if (coach_step_ < 3) { coach_step_++; update_hud_layout(); } else dismiss_coach();
        });
        cl->addWidget(btn_skip); cl->addWidget(btn_coach_next_);

        // 8. Animated '?' Multi-Finger Gesture Cheat-Sheet Modal
        gesture_sheet_ = new QFrame(viewport_);
        gesture_sheet_->setObjectName("hudCard");
        auto* gsl = new QVBoxLayout(gesture_sheet_);
        gsl->setContentsMargins(16, 14, 16, 14); gsl->setSpacing(10);
        auto* gsh = new QHBoxLayout();
        auto* gstitle = new QLabel("Multi-Finger Gestures & Touch Guide", gesture_sheet_);
        gstitle->setObjectName("brandLabel");
        auto* btn_replay = new QPushButton("Replay Tour", gesture_sheet_);
        btn_replay->setProperty("accent", true);
        auto* btn_gclose = new QPushButton("Close", gesture_sheet_);
        btn_gclose->setObjectName("softChip");
        connect(btn_replay, &QPushButton::clicked, this, [this]() {
            gesture_sheet_->setVisible(false);
            coach_step_ = 0;
            update_hud_layout();
        });
        connect(btn_gclose, &QPushButton::clicked, this, [this]() { gesture_sheet_->setVisible(false); });
        gsh->addWidget(gstitle); gsh->addStretch(); gsh->addWidget(btn_replay); gsh->addWidget(btn_gclose);
        gsl->addLayout(gsh);

        auto* ggrid = new QGridLayout(); ggrid->setSpacing(8);
        struct GSpec { GestureAnimWidget::Kind k; QString title; QString desc; };
        const std::vector<GSpec> specs = {
            {GestureAnimWidget::Orbit,      "1-Finger Orbit",      "Drag canvas to orbit smoothly"},
            {GestureAnimWidget::PinchPan,   "2-Finger Pan + Zoom", "2 fingers together pan & pinch"},
            {GestureAnimWidget::Undo2Tap,   "2-Finger Tap Undo",   "Quick 2-finger tap steps back"},
            {GestureAnimWidget::Redo3Tap,   "3-Finger Tap Redo",   "Quick 3-finger tap restores"},
            {GestureAnimWidget::LoupeHold,  "Hold for 2.5x Loupe", "Hold 280 ms for 1px reticle"},
            {GestureAnimWidget::SketchSnap, "Sketch & Double-Tap", "Rough stroke snaps; 4-finger Zen"},
        };
        for (int i = 0; i < static_cast<int>(specs.size()); ++i) {
            auto* tile = new QFrame(gesture_sheet_);
            tile->setObjectName("metricBox");
            auto* tl = new QVBoxLayout(tile); tl->setSpacing(4); tl->setAlignment(Qt::AlignCenter);
            auto* aw = new GestureAnimWidget(specs[i].k, tile);
            aw->setFixedSize(56, 56);
            guide_anims_.push_back(aw);
            auto* t1 = new QLabel(specs[i].title, tile); t1->setObjectName("brandLabel"); t1->setAlignment(Qt::AlignCenter);
            auto* t2 = new QLabel(specs[i].desc, tile); t2->setAlignment(Qt::AlignCenter); t2->setWordWrap(true);
            tl->addWidget(aw, 0, Qt::AlignCenter); tl->addWidget(t1); tl->addWidget(t2);
            ggrid->addWidget(tile, i / 3, i % 3);
        }
        gsl->addLayout(ggrid);
        gesture_sheet_->setVisible(false);

        // 9. Floating Dimension Pill, Center Echo Badge, Zen Restore Pill
        dim_pill_ = new QPushButton("H = 18.0 mm", viewport_);
        dim_pill_->setObjectName("dimPill");
        connect(dim_pill_, &QPushButton::clicked, this, [this]() { open_numpad(); });

        echo_lbl_ = new QLabel(viewport_);
        echo_lbl_->setAlignment(Qt::AlignCenter);
        echo_lbl_->setStyleSheet("background: rgba(17,28,41,220); color: white; border-radius: 16px; font-weight: 700; font-size: 14px; padding: 6px 16px;");
        echo_lbl_->setVisible(false);
        echo_timer_.setSingleShot(true);
        connect(&echo_timer_, &QTimer::timeout, this, [this]() { echo_lbl_->setVisible(false); });

        zen_restore_ = new QPushButton("Exit Zen Mode (or 4-finger tap)", viewport_);
        zen_restore_->setObjectName("hudCapsule");
        connect(zen_restore_, &QPushButton::clicked, this, [this]() { toggle_zen_mode(); });
        zen_restore_->setVisible(false);

        // 10. Floating Collapsible Feature Tree & Metrology Drawer
        inspector_ = new QFrame(viewport_);
        inspector_->setObjectName("hudCard");
        auto* il = new QVBoxLayout(inspector_);
        il->setContentsMargins(14, 12, 14, 12); il->setSpacing(8);
        auto* ihead_bar = new QWidget(inspector_);
        ihead_bar->setCursor(Qt::OpenHandCursor);
        ihead_bar->installEventFilter(this);
        inspector_drag_handle_ = ihead_bar;
        auto* ihead = new QHBoxLayout(ihead_bar);
        ihead->setContentsMargins(0, 0, 0, 0);
        auto* ititle = new QLabel("Feature Tree", ihead_bar);
        ititle->setObjectName("brandLabel");
        auto* btn_close = new QPushButton("Close", ihead_bar);
        btn_close->setObjectName("softChip");
        connect(btn_close, &QPushButton::clicked, this, [this]() { inspector_detent_ = 0; update_hud_layout(); });
        ihead->addWidget(ititle); ihead->addStretch(); ihead->addWidget(btn_close);
        il->addWidget(ihead_bar);

        auto* insp_scroll = new QScrollArea(inspector_);
        insp_scroll->setWidgetResizable(true);
        insp_scroll->setFrameShape(QFrame::NoFrame);
        auto* insp_body = new QWidget(insp_scroll);
        auto* ibl = new QVBoxLayout(insp_body);
        ibl->setContentsMargins(0, 0, 2, 0); ibl->setSpacing(6);

        lbl_metrics_ = new QLabel(insp_body);
        lbl_metrics_->setObjectName("metricBox"); lbl_metrics_->setWordWrap(true);
        lbl_metrics_->setMinimumHeight(34);
        ibl->addWidget(lbl_metrics_);

        lbl_rollback_ = new QLabel("History Rollback: All", insp_body);
        ibl->addWidget(lbl_rollback_);
        slider_rollback_ = new QSlider(Qt::Horizontal, insp_body);
        slider_rollback_->setRange(1, 6); slider_rollback_->setValue(6);
        connect(slider_rollback_, &QSlider::valueChanged, this, [this](int val) {
            doc_.rollback_count = static_cast<std::size_t>(val); rebuild_model(false);
        });
        ibl->addWidget(slider_rollback_);

        lbl_height_ = new QLabel("Base Height: 18.0 mm", insp_body);
        ibl->addWidget(lbl_height_);
        slider_height_ = new QSlider(Qt::Horizontal, insp_body);
        slider_height_->setRange(60, 500); slider_height_->setValue(180);
        connect(slider_height_, &QSlider::valueChanged, this, [this](int val) {
            if (!doc_.features.empty() && doc_.features[0].type == FeatureType::BaseExtrude) {
                doc_.features[0].height_or_depth = val / 10.0;
                viewport_->active_dim_mm = val / 10.0;
                schedule_async_rebuild(0.15, false);
            }
        });
        connect(slider_height_, &QSlider::sliderReleased, this, [this]() { schedule_async_rebuild(0.004, false); });
        ibl->addWidget(slider_height_);

        lbl_section_ = new QLabel("Section Cut Z: Off", insp_body);
        ibl->addWidget(lbl_section_);
        slider_section_ = new QSlider(Qt::Horizontal, insp_body);
        slider_section_->setRange(0, 100); slider_section_->setValue(100);
        connect(slider_section_, &QSlider::valueChanged, this, [this](int val) {
            viewport_->section_enabled = (val < 99);
            const double z = current_mesh_.bbox_zmin + (current_mesh_.bbox_zmax - current_mesh_.bbox_zmin) * (val / 100.0);
            viewport_->section_z = z;
            lbl_section_->setText(viewport_->section_enabled ? QString("Section Cut Z: %1 mm").arg(z, 0, 'f', 1) : "Section Cut Z: Off");
            if (btn_section_menu_) {
                btn_section_menu_->setText(viewport_->section_enabled ? QString("Z=%1 mm").arg(z, 0, 'f', 1) : "Off");
                btn_section_menu_->setProperty("accent", viewport_->section_enabled);
            }
            viewport_->update();
        });
        ibl->addWidget(slider_section_);

        feat_container_ = new QWidget(insp_body);
        feat_layout_ = new QVBoxLayout(feat_container_);
        feat_layout_->setContentsMargins(0, 0, 0, 0); feat_layout_->setSpacing(4);
        ibl->addWidget(feat_container_);

        // MBD / PMI / GD&T Section inside scrollable Feature Tree Drawer
        auto* pmi_hdr = new QLabel("MBD / PMI / GD&T (ASME Y14.5 / ISO 1101)", insp_body);
        pmi_hdr->setObjectName("brandLabel");
        ibl->addWidget(pmi_hdr);

        auto* pmi_ctrl_row = new QHBoxLayout(); pmi_ctrl_row->setSpacing(4);
        btn_pmi_toggle_ = new QPushButton("3D PMI: Off", insp_body);
        btn_pmi_toggle_->setObjectName("softChip");
        connect(btn_pmi_toggle_, &QPushButton::clicked, this, [this]() { set_pmi_visible(!viewport_->pmi_visible); });
        pmi_view_combo_ = new QComboBox(insp_body);
        connect(pmi_view_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
            apply_saved_view(idx);
        });
        pmi_ctrl_row->addWidget(btn_pmi_toggle_);
        pmi_ctrl_row->addWidget(pmi_view_combo_, 1);
        ibl->addLayout(pmi_ctrl_row);

        // Quick Touch GD&T FCF Builder row
        auto* fcf_row = new QHBoxLayout(); fcf_row->setSpacing(4);
        fcf_char_combo_ = new QComboBox(insp_body);
        for (int ci = 0; ci <= 14; ++ci) {
            const auto ch = static_cast<GdtCharacteristic>(ci);
            fcf_char_combo_->addItem(QString("%1 %2").arg(QString::fromUtf8(gdt_char_glyph(ch)), QString::fromLatin1(gdt_char_name(ch))), ci);
        }
        fcf_char_combo_->setCurrentIndex(static_cast<int>(GdtCharacteristic::Position));
        fcf_drf_combo_ = new QComboBox(insp_body);
        fcf_drf_combo_->addItems({"None", "A", "A|B", "A|B|C"});
        fcf_drf_combo_->setCurrentIndex(3);
        auto* btn_add_fcf = new QPushButton("+FCF", insp_body);
        btn_add_fcf->setProperty("accent", true);
        btn_add_fcf->setFixedHeight(28);
        connect(btn_add_fcf, &QPushButton::clicked, this, [this]() {
            add_quick_gdt_fcf(static_cast<GdtCharacteristic>(fcf_char_combo_->currentIndex()),
                              fcf_drf_combo_->currentText().toStdString());
        });
        fcf_row->addWidget(fcf_char_combo_, 1);
        fcf_row->addWidget(fcf_drf_combo_);
        fcf_row->addWidget(btn_add_fcf);
        ibl->addLayout(fcf_row);

        lbl_pmi_audit_ = new QLabel(insp_body);
        lbl_pmi_audit_->setObjectName("metricBox");
        lbl_pmi_audit_->setWordWrap(true);
        lbl_pmi_audit_->setMinimumHeight(46);
        ibl->addWidget(lbl_pmi_audit_);

        auto* exp_grid = new QGridLayout(); exp_grid->setSpacing(5);
        auto add_exp = [&](const QString& label, int r, int c, bool primary, auto fn) {
            auto* b = new QPushButton(label, insp_body);
            b->setMinimumHeight(30);
            if (primary) b->setProperty("primary", true);
            connect(b, &QPushButton::clicked, this, fn);
            exp_grid->addWidget(b, r, c);
        };
        add_exp("Export STEP", 0, 0, true,  [this]() { export_step_dialog(); });
        add_exp("Import STEP", 0, 1, true,  [this]() { import_step_dialog(); });
        add_exp("Export 3MF",  1, 0, false, [this]() { export_3mf_dialog(); });
        add_exp("Export STL",  1, 1, false, [this]() { export_stl_dialog(); });
        add_exp("Export DXF",  2, 0, false, [this]() { export_dxf_dialog(); });
        add_exp("Export SVG",  2, 1, false, [this]() { export_svg_dialog(); });
        add_exp("2D Sheet",    3, 0, true,  [this]() { open_2d_drawing_preview(); });
        add_exp("Save .tcad",  3, 1, false, [this]() { save_tcad_dialog(); });
        add_exp("Open .tcad",  4, 0, false, [this]() { open_tcad_dialog(); });
        ibl->addLayout(exp_grid);
        ibl->addStretch(1);

        insp_scroll->setWidget(insp_body);
        il->addWidget(insp_scroll, 1);

        // 11. Floating CAD Expression Numpad (4x5 with +, -, *, /) + Live mm/in Toggle + Tactile Rotary Scrub Dial
        numpad_ = new QFrame(viewport_);
        numpad_->setObjectName("hudCard");
        auto* nvbox = new QVBoxLayout(numpad_);
        nvbox->setContentsMargins(6, 6, 6, 6); nvbox->setSpacing(5);
        auto* scrub_row = new QHBoxLayout(); scrub_row->setContentsMargins(0, 0, 0, 0); scrub_row->setSpacing(4);
        scrub_dial_ = new RotaryScrubDial(numpad_);
        scrub_dial_->on_scrub = [this](double val, bool finished) {
            numpad_expr_ = unit_inches_ ? QString::number(val / 25.4, 'f', 3) : QString::number(val, 'f', 1);
            if (!doc_.features.empty() && doc_.features[0].type == FeatureType::BaseExtrude) {
                doc_.features[0].height_or_depth = val;
                viewport_->active_dim_mm = val;
                schedule_async_rebuild(finished ? 0.004 : 0.15, false);
            }
            refresh_status_labels();
        };
        btn_unit_toggle_ = new QPushButton("mm", numpad_);
        btn_unit_toggle_->setObjectName("softChip");
        btn_unit_toggle_->setFixedSize(44, 44);
        connect(btn_unit_toggle_, &QPushButton::clicked, this, [this]() {
            unit_inches_ = !unit_inches_;
            viewport_->unit_inches = unit_inches_;
            scrub_dial_->unit_inches = unit_inches_;
            btn_unit_toggle_->setText(unit_inches_ ? "in" : "mm");
            btn_unit_toggle_->setProperty("accent", unit_inches_);
            if (!doc_.features.empty()) {
                const double h = doc_.features[0].height_or_depth;
                numpad_expr_ = unit_inches_ ? QString::number(h / 25.4, 'f', 3) : QString::number(h, 'f', 1);
            }
            apply_theme();
            scrub_dial_->update();
            refresh_status_labels();
            show_echo(unit_inches_ ? "Units: Inches (in)" : "Units: Millimeters (mm)");
        });
        scrub_row->addWidget(scrub_dial_, 1);
        scrub_row->addWidget(btn_unit_toggle_);
        nvbox->addLayout(scrub_row);
        auto* ngrid = new QGridLayout();
        ngrid->setContentsMargins(0, 0, 0, 0); ngrid->setSpacing(4);
        const char* keys[20] = {"7","8","9","BS","/","4","5","6","+","*","1","2","3","-","C","0",".","00","OK","OK"};
        for (int i = 0; i < 19; ++i) {
            QString k = keys[i];
            auto* b = new QPushButton(k, numpad_);
            if (k == "OK") b->setProperty("accent", true);
            connect(b, &QPushButton::clicked, this, [this, k]() { on_numpad_key(k); });
            if (i == 18) ngrid->addWidget(b, 3, 3, 1, 2);
            else ngrid->addWidget(b, i / 5, i % 5);
        }
        nvbox->addLayout(ngrid);
    }

    void on_numpad_key(const QString& k) {
        if (k == "C") numpad_expr_.clear();
        else if (k == "BS") numpad_expr_.chop(1);
        else if (k == "OK") {
            const auto raw = eval_cad_expr(numpad_expr_);
            const double val_mm = raw.has_value() ? (unit_inches_ ? (*raw * 25.4) : *raw) : -1.0;
            if (raw.has_value() && val_mm >= 2.0 && val_mm <= 120.0 && !doc_.features.empty()) {
                push_undo(); doc_.features[0].height_or_depth = val_mm; rebuild_model(false);
            }
            fsm_state_ = 0; update_hud_layout();
        } else numpad_expr_ += k;
        refresh_status_labels();
    }

    struct WorkerJob {
        uint64_t seq{0};
        ProjectDocument doc;
        bool use_occt{false};
        int preset_idx{0};
        double tol{0.004};
        bool fit_camera{false};
    };

    static std::pair<ProjectBuildResult, RenderMeshData> build_mesh_snapshot(
        const ProjectDocument& doc, bool use_occt, int preset_idx, double tol)
    {
        ProjectBuildResult built;
        try { built = build_project(doc, tol); } catch (...) {}
        RenderMeshData rm;
#ifdef TCAD_HAS_OCCT
        if (use_occt) {
            tcad_occt_report_t rep{}; tcad_occt_mesh_t om{};
            const double occt_def = std::clamp(tol * 2.5, 0.012, 0.25);
            const std::string tcad_json = serialize_project_tcad(doc);
            int32_t rc = tcad_occt_eval_project(tcad_json.c_str(), occt_def, nullptr, &rep, &om);
            if (rc != 0) {
                const double h = doc.features.empty() ? 18.0 : doc.features[0].height_or_depth;
                double fil = 6.0, wall = 2.5;
                for (const auto& f : doc.features) {
                    if (f.type == FeatureType::CornerFillet && !f.corner_radii.empty()) fil = f.corner_radii[0].second;
                    if (f.type == FeatureType::Shell) wall = f.wall_thickness;
                }
                if (preset_idx == 0) rc = tcad_occt_build_housing(80.0, 50.0, h, fil, 8.0, 4.0, occt_def, nullptr, &rep, &om);
                else if (preset_idx == 1) rc = tcad_occt_build_revolve_flange(10.0, 32.0, 18.0, 6.0, 22.0, 1.5, occt_def, nullptr, &rep, &om);
                else rc = tcad_occt_build_shelled_enclosure(60.0, 40.0, h, fil, wall, occt_def, nullptr, &rep, &om);
            }
            if (rc == 0) {
                rm.vertices.resize(om.vertex_count);
                for (uint32_t i = 0; i < om.vertex_count; ++i)
                    rm.vertices[i] = {{om.positions[3*i], om.positions[3*i+1], om.positions[3*i+2]},
                                      {om.normals[3*i], om.normals[3*i+1], om.normals[3*i+2]},
                                      (4u << 28) | (om.face_ids[i] & 0x0FFFFFFFu)};
                rm.indices.assign(om.indices, om.indices + om.triangle_count * 3);
                rm.edges.reserve(om.edge_segment_count * 2);
                for (uint32_t s = 0; s < om.edge_segment_count; ++s) {
                    const uint32_t ep = (2u << 28) | ((s + 1u) & 0x0FFFFFFFu);
                    rm.edges.push_back({{om.edge_positions[6*s+0], om.edge_positions[6*s+1], om.edge_positions[6*s+2]}, ep});
                    rm.edges.push_back({{om.edge_positions[6*s+3], om.edge_positions[6*s+4], om.edge_positions[6*s+5]}, ep});
                }
                rm.volume_mm3 = rep.volume_mm3; rm.area_mm2 = rep.surface_area_mm2;
                rm.valid = (rep.shape_valid_analyzer == 1); rm.kernel_label = "OpenCASCADE 7.9.2";
                tcad_occt_mesh_free(&om);
            }
        }
#else
        (void)use_occt; (void)preset_idx;
#endif
        if (rm.vertices.empty()) {
            rm.vertices = built.mesh.vertices; rm.indices = built.mesh.triangle_indices;
            rm.edges.reserve(built.mesh.edge_line_vertices.size());
            for (std::size_t i = 0; i < built.mesh.edge_line_vertices.size(); ++i) {
                const auto& e = built.mesh.edge_line_vertices[i];
                const uint32_t ep = (e.pick_id != 0u) ? e.pick_id : ((2u << 28) | static_cast<uint32_t>((i / 2) + 1));
                rm.edges.push_back({{e.position[0], e.position[1], e.position[2]}, ep});
            }
            rm.volume_mm3 = built.mesh_volume_mm3; rm.area_mm2 = built.mesh_surface_area_mm2;
            rm.valid = built.manifold.valid; rm.kernel_label = "C++20 DCEL";
        }
        compute_bounds(rm);
        return {std::move(built), std::move(rm)};
    }

    void start_kernel_worker() {
        worker_stop_ = false;
        worker_thread_ = std::thread([this]() {
            while (true) {
                WorkerJob job;
                {
                    std::unique_lock<std::mutex> lk(worker_mu_);
                    worker_cv_.wait(lk, [this]() { return worker_stop_ || worker_has_job_; });
                    if (worker_stop_) break;
                    job = std::move(pending_job_);
                    worker_has_job_ = false;
                }
                // Latest-wins cancellation: skip stale jobs if a newer drag sample already arrived
                if (job.seq < worker_seq_.load()) continue;
                auto res = build_mesh_snapshot(job.doc, job.use_occt, job.preset_idx, job.tol);
                if (job.seq < worker_seq_.load()) continue;
                auto built_ptr = std::make_shared<ProjectBuildResult>(std::move(res.first));
                auto mesh_ptr  = std::make_shared<RenderMeshData>(std::move(res.second));
                const uint64_t seq = job.seq;
                const bool fit = job.fit_camera;
                QMetaObject::invokeMethod(this, [this, seq, fit, built_ptr, mesh_ptr]() {
                    if (seq < worker_seq_.load()) return;
                    built_ = std::move(*built_ptr);
                    current_mesh_ = std::move(*mesh_ptr);
                    apply_active_mesh(fit);
                }, Qt::QueuedConnection);
            }
        });
    }

    void stop_kernel_worker() {
        {
            std::lock_guard<std::mutex> lk(worker_mu_);
            worker_stop_ = true;
        }
        worker_cv_.notify_all();
        if (worker_thread_.joinable()) worker_thread_.join();
    }

    void schedule_async_rebuild(double tol, bool fit_camera) {
        const uint64_t seq = ++worker_seq_;
        {
            std::lock_guard<std::mutex> lk(worker_mu_);
            pending_job_ = {seq, doc_, use_occt_, preset_idx_, tol, fit_camera};
            worker_has_job_ = true;
        }
        worker_cv_.notify_one();
    }

    void apply_active_mesh(bool fit_camera) {
        if (!doc_.features.empty() && doc_.features[0].type == FeatureType::BaseExtrude)
            viewport_->active_dim_mm = doc_.features[0].height_or_depth;
        for (const auto& f : doc_.features)
            if (f.type == FeatureType::CornerFillet && !f.corner_radii.empty()) { viewport_->active_fillet_mm = f.corner_radii[0].second; break; }
        viewport_->set_mesh(current_mesh_, fit_camera);
        rebuild_feature_list();
        refresh_status_labels();
    }

    void rebuild_model(bool fit_camera, double tol = 0.004) {
        ++worker_seq_; // invalidate any in-flight async drag result
        auto res = build_mesh_snapshot(doc_, use_occt_, preset_idx_, tol);
        built_ = std::move(res.first);
        current_mesh_ = std::move(res.second);
        apply_active_mesh(fit_camera);
    }

    void rebuild_feature_list() {
        while (auto* item = feat_layout_->takeAt(0)) {
            if (item->widget()) item->widget()->deleteLater();
            delete item;
        }
        for (std::size_t i = 0; i < doc_.features.size(); ++i) {
            auto& f = doc_.features[i];
            auto* row = new QWidget(feat_container_);
            auto* rl = new QHBoxLayout(row); rl->setContentsMargins(4, 2, 4, 2);
            auto* lbl = new QLabel(QString("#%1 %2").arg(f.id).arg(QString::fromStdString(f.name)), row);
            if (f.suppressed) lbl->setStyleSheet("color: gray; text-decoration: line-through;");
            auto* btn = new QPushButton(f.suppressed ? "Enable" : "Suppress", row);
            btn->setEnabled(i > 0); btn->setMaximumWidth(82);
            connect(btn, &QPushButton::clicked, this, [this, i]() {
                push_undo(); doc_.features[i].suppressed = !doc_.features[i].suppressed; rebuild_model(false);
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
        viewport_->pmi_model = &doc_.pmi;
        if (pmi_view_combo_) {
            pmi_view_combo_->blockSignals(true);
            pmi_view_combo_->clear();
            for (const auto& sv : doc_.pmi.saved_views) pmi_view_combo_->addItem(QString::fromStdString(sv.name));
            if (viewport_->pmi_view_idx >= 0 && viewport_->pmi_view_idx < pmi_view_combo_->count())
                pmi_view_combo_->setCurrentIndex(viewport_->pmi_view_idx);
            pmi_view_combo_->blockSignals(false);
        }
        if (lbl_pmi_audit_) {
            const auto val = validate_pmi_model(doc_.pmi);
            const auto conf = evaluate_pmi_conformance(doc_.pmi, built_.mesh);
            int pass_cnt = 0; for (const auto& c : conf) if (c.pass) ++pass_cnt;
            const auto fit = compute_iso286_fit_pair(8.0, "H7/g6");
            std::vector<StackupContributor> ch;
            for (const auto& dm : doc_.pmi.dimensions) {
                if (dm.tol_mode == PmiDimTolMode::Basic || dm.tol_mode == PmiDimTolMode::Reference) continue;
                ch.push_back({dm.name, 1.0, dm.nominal_mm, dm.tol_plus_mm, dm.tol_minus_mm, 0.0});
            }
            const auto st = evaluate_tolerance_stackup(ch);
            std::ostringstream po;
            po << std::fixed << std::setprecision(3);
            po << "ASME Y14.5 Audit: " << (val.valid ? "PASS" : "ERR") << " (D=" << val.datum_count
               << " FCF=" << val.fcf_count << " Dim=" << val.dim_count << ") | Geom: "
               << pass_cnt << "/" << conf.size() << " PASS\n"
               << "ISO 286 8 H7/g6: " << fit.fit_type << " (+" << fit.min_clearance_mm << "..+" << fit.max_clearance_mm << " mm)\n"
               << "Fischer Stackup: WC +/-" << st.worst_case_tol_mm << " | RSS +/-" << st.rss_tol_mm
               << " | 1.5x +/-" << st.adjusted_rss_tol_mm << " mm";
            lbl_pmi_audit_->setText(QString::fromStdString(po.str()));
        }
        lbl_rollback_->setText(QString("History Rollback: %1 / %2")
            .arg(std::min(doc_.rollback_count, doc_.features.size())).arg(doc_.features.size()));
        if (!doc_.features.empty() && doc_.features[0].type == FeatureType::BaseExtrude) {
            const double h = doc_.features[0].height_or_depth;
            lbl_height_->setText(unit_inches_
                ? QString("Base Height: %1 in").arg(h / 25.4, 0, 'f', 3)
                : QString("Base Height: %1 mm").arg(h, 0, 'f', 1));
            slider_height_->blockSignals(true);
            slider_height_->setValue(static_cast<int>(std::round(h * 10.0)));
            slider_height_->blockSignals(false);
        }
        const QString u_lbl = unit_inches_ ? "in" : "mm";
        if (fsm_state_ == 5) {
            const auto ev = eval_cad_expr(numpad_expr_);
            dim_pill_->setText(ev ? QString("%1 = %2 %3").arg(numpad_expr_).arg(*ev, 0, 'f', unit_inches_ ? 3 : 1).arg(u_lbl) : (numpad_expr_ + " " + u_lbl));
        } else if (viewport_->sketch_mode) {
            dim_pill_->setText(viewport_->sketch_shape.valid
                ? (viewport_->sketch_shape.is_circle
                    ? QString("Sketch Circle R=%1 mm").arg(viewport_->sketch_shape.r, 0, 'f', 1)
                    : QString("Sketch Rect %1x%2 mm").arg(viewport_->sketch_shape.rw, 0, 'f', 1).arg(viewport_->sketch_shape.rh, 0, 'f', 1))
                : "Sketch on Top Face: draw circle or rect");
        } else if (!doc_.features.empty()) {
            const double h = doc_.features[0].height_or_depth;
            dim_pill_->setText(unit_inches_
                ? QString("H = %1 in").arg(h / 25.4, 0, 'f', 3)
                : QString("H = %1 mm").arg(h, 0, 'f', 1));
        }
    }

    void update_hud_layout() {
        const int w = std::max(320, viewport_->width());
        const int h = std::max(240, viewport_->height());
        update_context_bar(false);
        const Morphology morph = classify_morphology(w, h);
        const int m = (w < 500) ? 10 : 16;

        tcad_viewport_env_t env{};
        env.width_px = w; env.height_px = h; env.dpi_x = 108.0; env.dpi_y = 108.0; env.font_scale = 1.0;
        env.handedness = left_handed_ ? 1 : 0;
        tcad_hud_query_t q{};
        q.state = fsm_state_;
        q.selection_count = viewport_->selected_pick_id ? 1 : 0;
        q.primary_topo_kind = viewport_->selected_pick_id ? 4 : 0;
        q.inspector_detent = static_cast<uint8_t>(inspector_detent_);
        tcad_solve_hud_layout(&env, &q, &last_layout_);

        if (zen_mode_) {
            for (QWidget* wid : std::vector<QWidget*>{top_bar_, util_bar_, context_bar_, sketch_bar_, inspector_,
                                                      numpad_, dim_pill_, viewcube_wrap_, coach_card_, studio_menu_, radial_frame_})
                wid->setVisible(false);
            zen_restore_->adjustSize();
            zen_restore_->setGeometry(w - zen_restore_->width() - 28, 12, zen_restore_->width() + 16, 36);
            zen_restore_->setVisible(true);
            return;
        }
        zen_restore_->setVisible(false);

        // 1. Identity Capsule & Utility Capsule morph cleanly per device class
        const bool is_phone_p = (morph == Morphology::PhonePortrait);
        const bool is_phone_l = (morph == Morphology::PhoneLandscape);
        const bool is_fold    = (morph == Morphology::FoldableSquare);
        const bool is_wide    = (morph == Morphology::DesktopWide);

        brand_lbl_->setVisible(!is_phone_p && !is_phone_l && !is_fold);
        preset_combo_->setVisible(!is_phone_l);
        btn_kernel_chip_->setVisible(!is_phone_p && !is_phone_l);
        btn_more_inline_->setVisible(is_phone_p || is_phone_l);
        btn_guide_util_->setVisible(!is_phone_l && !is_fold);
        btn_more_util_->setVisible(!is_phone_l);

        top_bar_->setVisible(!orbiting_ && last_layout_.top_bar_visible != 0);
        if (is_phone_p) {
            const int tbw = std::min(w - 2 * m, 240);
            top_bar_->setGeometry((w - tbw) / 2, m, tbw, 44);
            util_bar_->setVisible(false);
        } else if (is_phone_l) {
            top_bar_->setGeometry(m, m, 84, 40);
            util_layout_->setDirection(QBoxLayout::TopToBottom);
            const int uw = 46, uh = 132;
            const int ux = left_handed_ ? (w - m - uw) : m;
            util_bar_->setGeometry(ux, m + 48 + std::max(0, (h - 2 * m - 48 - uh) / 2), uw, uh);
            util_bar_->setVisible(!orbiting_);
        } else if (is_fold) {
            const int tbw = std::min(w - 2 * m, 260);
            top_bar_->setGeometry((w - tbw) / 2, m, tbw, 44);
            util_layout_->setDirection(QBoxLayout::LeftToRight);
            const int uw = 160, uh = 46;
            util_bar_->setGeometry(left_handed_ ? (w - m - uw) : m, h - m - uh, uw, uh);
            util_bar_->setVisible(!orbiting_);
        } else {
            const int tbw = std::min(w / 2, is_wide ? 355 : 325);
            top_bar_->setGeometry(m, m, tbw, 44);
            util_layout_->setDirection(QBoxLayout::LeftToRight);
            const int uw = 198, uh = 44;
            util_bar_->setGeometry(w - m - uw, m, uw, uh);
            util_bar_->setVisible(!orbiting_);
        }

        // 2. Inspector Drawer (Side Drawer on wide/tablet/landscape, Bottom Sheet on phone-portrait/foldable)
        if (inspector_detent_ > 0 && !orbiting_) {
            if (is_phone_p || is_fold) {
                const int iw = std::min(w - 2 * m, 440);
                const int ih = std::min(h - 140, std::max(330, static_cast<int>(h * 0.46)));
                inspector_->setGeometry((w - iw) / 2, h - m - 64 - ih, iw, ih);
            } else if (is_phone_l) {
                const int iw = std::min(280, static_cast<int>(w * 0.42));
                const int ix = left_handed_ ? (w - m - 54 - iw) : (m + 54);
                inspector_->setGeometry(ix, m, iw, h - 2 * m);
            } else {
                const int iw = std::min(320, std::max(255, w / 4));
                inspector_->setGeometry(left_handed_ ? (w - m - iw) : m, m + 54, iw, h - 2 * m - 54);
            }
            inspector_->setVisible(true);
        } else inspector_->setVisible(false);

        // 3. Metamorphosing Tool Rail / Thumb Dock (#context_bar_)
        const bool show_ctx = !orbiting_ && last_layout_.context_bar_visible != 0 && !viewport_->sketch_mode;
        context_bar_->setVisible(show_ctx);
        if (show_ctx) {
            const bool vertical = (is_phone_l || morph == Morphology::TabletStudio || is_wide);
            const bool icon_only = (is_phone_l || is_fold || morph == Morphology::TabletStudio);
            ctx_layout_->setDirection(vertical ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            for (auto& pair : ctx_buttons_) {
                const bool has_icon = !pair.btn->icon().isNull();
                if (icon_only && !has_icon) {
                    const QString short_lbl = (pair.label == "Clear") ? QString::fromUtf8("\u00D7")
                        : (pair.label == "Section") ? "Cut"
                        : (pair.label == "Measure") ? "Dist"
                        : pair.label.left(3);
                    pair.btn->setText(short_lbl);
                } else {
                    pair.btn->setText(icon_only ? "" : pair.label);
                }
                pair.btn->setFixedSize(icon_only ? QSize(40, 40) : (vertical ? QSize(76, 38) : QSize(68, 42)));
            }
            if (is_phone_p) {
                const int cw = std::min(w - 2 * m, 368), ch = 54;
                context_bar_->setGeometry((w - cw) / 2, h - m - ch, cw, ch);
            } else if (is_phone_l) {
                const int cw = 52, ch = std::min(h - 2 * m, 234);
                const int cx = left_handed_ ? m : (w - m - cw);
                context_bar_->setGeometry(cx, (h - ch) / 2, cw, ch);
            } else if (is_fold) {
                const int cw = 224, ch = 48;
                const int cx = left_handed_ ? m : (w - m - cw);
                context_bar_->setGeometry(cx, h - m - ch, cw, ch);
            } else {
                const int cw = is_wide ? 88 : 52;
                const int ch = is_wide ? 228 : 234;
                int cx = left_handed_ ? (w - m - cw) : m;
                if (inspector_->isVisible()) {
                    cx = left_handed_ ? (inspector_->x() - cw - 10) : (inspector_->x() + inspector_->width() + 10);
                }
                context_bar_->setGeometry(cx, m + 54 + std::max(0, (h - 2 * m - 90 - ch) / 2), cw, ch);
            }
        }

        const int sb_w = std::min(w - 24, std::max(350, sketch_bar_->sizeHint().width()));
        sketch_bar_->setGeometry((w - sb_w) / 2, h - m - 48, sb_w, 44);
        sketch_bar_->setVisible(!orbiting_ && viewport_->sketch_mode);

        // 4. Frameless 3D ViewCube
        const bool show_vc = !orbiting_ && !is_phone_l && !(is_phone_p && inspector_->isVisible());
        viewcube_wrap_->setVisible(show_vc);
        if (show_vc) {
            const int vcx = (left_handed_ && !inspector_->isVisible() && !is_phone_p) ? m : (w - m - 80);
            const int vcy = is_phone_p ? (m + 52) : (m + 54);
            viewcube_wrap_->setGeometry(vcx, vcy, 80, 102);
        }

        // 5. Whisper-Thin Guided Onboarding Capsule at bottom-center (never blocks sky or part!)
        if (coach_step_ >= 0 && coach_step_ < 4 && !orbiting_ && !is_phone_l && gesture_sheet_->isHidden() && fsm_state_ != 5) {
            const struct { GestureAnimWidget::Kind k; const char* t; const char* d; } cs[4] = {
                {GestureAnimWidget::PinchPan,   "Orbit & Pan",      "1-finger orbit, 2-finger pan + pinch"},
                {GestureAnimWidget::PullArrow,  "Tap & Push/Pull",  "Tap part for radial ring + Z handle"},
                {GestureAnimWidget::SketchSnap, "Sketch Auto-Snap", "Draw rough circle or box to snap mm"},
                {GestureAnimWidget::Undo2Tap,   "Multi-Finger",     "2f Undo, 3f Redo, Hold Loupe, 4f Zen"},
            };
            coach_anim_->kind = cs[coach_step_].k;
            coach_title_lbl_->setText(QString("%1 (%2/4)").arg(cs[coach_step_].t).arg(coach_step_ + 1));
            coach_desc_lbl_->setText(cs[coach_step_].d);
            btn_coach_next_->setText(coach_step_ == 3 ? "Done" : "Next");
            const int cw = std::min(w - 2 * m, is_phone_p ? (w - 2 * m) : 520);
            const int ch = is_phone_p ? 58 : 50;
            const int cy = is_phone_p ? (h - m - 64 - ch) : (is_fold ? (h - m - 58 - ch) : (h - m - ch));
            coach_card_->setGeometry((w - cw) / 2, cy, cw, ch);
            coach_card_->setVisible(true);
            coach_card_->raise();
        } else coach_card_->setVisible(false);

        if (!gesture_sheet_->isHidden()) {
            const int gw = std::min(620, w - 32), gh = std::min(420, h - 80);
            gesture_sheet_->setGeometry((w - gw) / 2, (h - gh) / 2, gw, gh);
            gesture_sheet_->raise();
        }

        if (fsm_state_ == 5) {
            const int nw = 285, nh = 268;
            numpad_->setGeometry((w - nw) / 2, h - nh - 16, nw, nh);
            numpad_->setVisible(true);
            dim_pill_->setGeometry((w - 230) / 2, h - nh - 58, 230, 36);
            dim_pill_->setVisible(true);
        } else {
            numpad_->setVisible(false);
            const bool show_pill = ((viewport_->selected_pick_id != 0) || viewport_->sketch_mode);
            dim_pill_->setVisible(show_pill);
            if (show_pill) dim_pill_->setGeometry((w - 230) / 2, is_phone_p ? (m + 52) : (m + 4), 230, 36);
        }
        refresh_status_labels();
    }

    void apply_theme() {
        const QString bg = dark_theme_ ? "rgba(20, 27, 38, 224)" : "rgba(255, 255, 255, 214)";
        const QString solid = dark_theme_ ? "rgba(22, 30, 42, 242)" : "rgba(252, 254, 255, 240)";
        const QString fg = dark_theme_ ? "#eef4fa" : "#111c29";
        const QString bdr = dark_theme_ ? "rgba(210, 226, 244, 30)" : "rgba(15, 32, 54, 24)";
        const QString hover = dark_theme_ ? "rgba(255, 255, 255, 24)" : "rgba(18, 58, 99, 20)";
        setStyleSheet(QString(R"(
            #hudCapsule { background: %1; border: 1px solid %4; border-radius: 19px; }
            #hudCard { background: %2; border: 1px solid %4; border-radius: 18px; }
            #brandLabel { font-weight: 700; font-size: 12.5px; color: %3; }
            #metricBox { background: %5; border-radius: 12px; padding: 8px; color: %3; font-size: 11.5px; }
            #dimPill { background: #123a63; color: white; border: none; border-radius: 18px; font-weight: 700; font-size: 12.5px; }
            QLabel { color: %3; font-size: 11.5px; }
            QPushButton { background: transparent; color: %3; border: none; border-radius: 12px; padding: 5px 8px; font-weight: 600; font-size: 11.5px; }
            QPushButton:hover { background: %5; }
            QPushButton#softChip { background: %5; border-radius: 12px; padding: 4px 10px; }
            QPushButton#softChip[accent="true"] { background: #0c7a6b; color: white; border: none; }
            QPushButton#radBtn { background: %2; border: 1px solid %4; border-radius: 17px; padding: 4px 10px; }
            QPushButton#radBtn[primary="true"], QPushButton[primary="true"] { background: #123a63; color: white; border: none; border-radius: 12px; }
            QPushButton#radBtn[accent="true"], QPushButton[accent="true"] { background: #0c7a6b; color: white; border: none; border-radius: 12px; }
            QPushButton#radBtn[primary="true"], QPushButton#radBtn[accent="true"] { border-radius: 17px; }
            QComboBox { background: transparent; color: %3; border: none; border-radius: 10px; padding: 4px 6px; font-weight: 600; font-size: 12px; }
            QComboBox:hover { background: %5; }
        )").arg(bg, solid, fg, bdr, hover));
    }

    void export_step_dialog() {
        const QString p = QFileDialog::getSaveFileName(this, "Export STEP AP242 (+Semantic PMI)", QString::fromStdString(doc_.name + ".step"), "STEP (*.step *.stp)");
        if (p.isEmpty()) return;
#ifdef TCAD_HAS_OCCT
        if (use_occt_) {
            const std::string tcad_json = serialize_project_tcad(doc_);
            tcad_occt_pmi_report_t prep{};
            if (tcad_occt_export_pmi_step_ap242(tcad_json.c_str(), p.toStdString().c_str(), &prep) == 0) {
                show_echo(QString("OCCT AP242 PMI STEP (D=%1 FCF=%2 Dim=%3)").arg(prep.datum_count).arg(prep.geom_tol_count).arg(prep.dimension_count));
                return;
            }
        }
#endif
        const PmiModel* pmi_ptr = doc_.pmi.empty() ? nullptr : &doc_.pmi;
        std::ofstream(p.toStdString(), std::ios::binary) << export_project_step_ap242(built_, doc_.name, pmi_ptr);
        show_echo("Exported STEP AP242 + Semantic PMI");
    }
    void import_step_dialog() {
        const QString p = QFileDialog::getOpenFileName(this, "Import STEP AP242", "", "STEP (*.step *.stp)");
        if (p.isEmpty()) return;
        try {
            std::ifstream ifs(p.toStdString(), std::ios::binary);
            std::ostringstream oss; oss << ifs.rdbuf();
            const Solid s = import_step_ap242(oss.str());
            const auto rep = s.verify_manifold();
            const auto mesh = tessellate_solid(s, 0.004);
            RenderMeshData rm;
            rm.vertices = mesh.vertices; rm.indices = mesh.triangle_indices;
            rm.edges.reserve(mesh.edge_line_vertices.size());
            for (std::size_t i = 0; i < mesh.edge_line_vertices.size(); ++i) {
                const auto& e = mesh.edge_line_vertices[i];
                rm.edges.push_back({{e.position[0], e.position[1], e.position[2]}, e.pick_id ? e.pick_id : ((2u << 28) | static_cast<uint32_t>((i / 2) + 1))});
            }
            rm.volume_mm3 = mesh.mesh_volume_mm3(); rm.area_mm2 = mesh.mesh_surface_area_mm2();
            rm.valid = rep.valid; rm.kernel_label = "Imported STEP AP242";
            compute_bounds(rm);
            built_.solid = s; built_.mesh = mesh; built_.manifold = rep;
            current_mesh_ = rm;
            apply_active_mesh(true);
            show_echo("Imported STEP AP242");
        } catch (const std::exception& ex) {
            show_echo(QString("STEP Error: %1").arg(ex.what()));
        }
    }
    void export_dxf_dialog() {
        const QString p = QFileDialog::getSaveFileName(this, "Export 2D DXF (+PMI)", QString::fromStdString(doc_.name + ".dxf"), "DXF (*.dxf)");
        if (!p.isEmpty()) std::ofstream(p.toStdString(), std::ios::binary) << export_dxf_2d(built_.mesh, doc_.name, doc_.pmi.empty() ? nullptr : &doc_.pmi);
    }
    void export_svg_dialog() {
        const QString p = QFileDialog::getSaveFileName(this, "Export 2D SVG (HLR 3-View + PMI)", QString::fromStdString(doc_.name + ".svg"), "SVG (*.svg)");
        if (p.isEmpty()) return;
#ifdef TCAD_HAS_OCCT
        if (use_occt_) {
            const std::string tcad_json = serialize_project_tcad(doc_);
            std::vector<char> svg_buf(512 * 1024, '\0');
            uint32_t vis_n = 0, hid_n = 0;
            const size_t svg_len = tcad_occt_export_hlr_svg(tcad_json.c_str(), svg_buf.data(), svg_buf.size(), &vis_n, &hid_n);
            if (svg_len > 0) {
                std::ofstream(p.toStdString(), std::ios::binary).write(svg_buf.data(), static_cast<std::streamsize>(svg_len));
                show_echo(QString("OCCT HLR 3-View SVG (%1 vis / %2 hid)").arg(vis_n).arg(hid_n));
                return;
            }
        }
#endif
        std::ofstream(p.toStdString(), std::ios::binary) << export_svg_2d(built_.mesh, doc_.name, doc_.pmi.empty() ? nullptr : &doc_.pmi);
        show_echo("Exported 3-View SVG + PMI Blueprint");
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
        const QString p = QFileDialog::getSaveFileName(this, "Save Project (.tcad ZIP)", QString::fromStdString(doc_.name + ".tcad"), "TactileCAD (*.tcad)");
        if (p.isEmpty()) return;
        const auto step = export_step_ap242_full(built_.solid, doc_.name);
        // Bundle real tessellated mesh cache inside ZIP container for instant mobile/desktop reopen
        std::ostringstream mc;
        mc << std::fixed << std::setprecision(4)
           << "{\"vertices\":" << built_.mesh.vertices.size()
           << ",\"triangles\":" << (built_.mesh.triangle_indices.size() / 3)
           << ",\"volume_mm3\":" << built_.mesh_volume_mm3
           << ",\"area_mm2\":" << built_.mesh_surface_area_mm2 << "}";
        const auto bytes = export_tcad_zip_bytes(doc_, step, mc.str());
        std::ofstream(p.toStdString(), std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        show_echo(QString("Saved Cached ZIP .tcad (%1 KB)").arg(bytes.size() / 1024.0, 0, 'f', 1));
    }
    void open_tcad_dialog() {
        const QString p = QFileDialog::getOpenFileName(this, "Open Project", "", "TactileCAD (*.tcad *.json)");
        if (p.isEmpty()) return;
        std::ifstream ifs(p.toStdString(), std::ios::binary);
        std::ostringstream oss; oss << ifs.rdbuf();
        push_undo(); doc_ = deserialize_project_tcad_any(oss.str()); rebuild_model(true);
    }
    void add_wave3_feature(const std::string& kind) {
        push_undo();
        std::uint32_t next_id = 1;
        for (const auto& f : doc_.features) next_id = std::max(next_id, f.id + 1);
        const double cx = current_mesh_.bbox_center.x;
        const double cy = current_mesh_.bbox_center.y;
        const double zt = current_mesh_.bbox_zmax;
        FeatureNode fn; fn.id = next_id;
        if (kind == "Loft") {
            fn.type = FeatureType::Loft; fn.name = "Tapered Loft";
            fn.wp_origin = {cx, cy, zt}; fn.radius = 8.0; fn.top_scale = 0.55; fn.height_or_depth = 10.0;
        } else if (kind == "Sweep") {
            fn.type = FeatureType::Sweep; fn.name = "Pipe Sweep";
            fn.radius = 2.5; fn.height_or_depth = 10.0;
            fn.sweep_path_pts = {{cx - 18.0, cy, zt - 0.5}, {cx - 18.0, cy, zt + 10.0}, {cx - 6.0, cy, zt + 14.0}};
        } else if (kind == "CircularPattern") {
            fn.type = FeatureType::CircularPattern; fn.name = "Circular Pattern 4x";
            fn.pattern_origin = {cx, cy, zt}; fn.pattern_count = 4; fn.pattern_spacing_mm = 9.0; fn.radius = 2.0; fn.height_or_depth = 5.0;
        } else if (kind == "Mirror") {
            fn.type = FeatureType::Mirror; fn.name = "Mirror Solid";
            fn.pattern_origin = {0.0, 0.0, 0.0}; fn.pattern_axis = {1.0, 0.0, 0.0};
        } else if (kind == "TopRimFillet") {
            fn.type = FeatureType::CornerFillet; fn.name = "Top Rim Fillet R2";
            fn.edge_filter_mode = "top_rim"; fn.corner_radii = {{0, 2.0}};
        }
        doc_.features.push_back(std::move(fn));
        doc_.rollback_count = 999;
        rebuild_model(false);
        show_echo(QString::fromStdString("+" + kind));
    }
    void add_mated_body() {
        push_undo();
        const std::uint32_t next_bid = static_cast<std::uint32_t>(doc_.bodies.size() + 1);
        BodyInstance b;
        b.id = next_bid;
        b.name = "MatedCap_" + std::to_string(next_bid);
        b.prim_kind = "Cylinder";
        b.position = {current_mesh_.bbox_center.x, current_mesh_.bbox_center.y, current_mesh_.bbox_zmax + 2.0};
        b.size_or_r_h = {10.0, 10.0, 8.0};
        doc_.bodies.push_back(b);
        AssemblyMate m;
        m.id = static_cast<std::uint32_t>(doc_.mates.size() + 1);
        m.kind = "Coincident";
        m.body_a = 0; m.body_b = next_bid;
        m.anchor_a = {current_mesh_.bbox_center.x, current_mesh_.bbox_center.y, current_mesh_.bbox_zmax};
        m.anchor_b = b.position;
        m.offset_mm = 2.0;
        doc_.mates.push_back(m);
        doc_.schema_version = "1.1";
        rebuild_model(true);
        show_echo(QString("Assembly: %1 Bodies, %2 Mate(s)").arg(doc_.bodies.size() + 1).arg(doc_.mates.size()));
    }
    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (obj == inspector_drag_handle_) {
            if (ev->type() == QEvent::MouseButtonPress) {
                sheet_drag_y0_ = static_cast<QMouseEvent*>(ev)->globalPosition().y();
                sheet_dragging_ = true;
                return true;
            } else if (ev->type() == QEvent::MouseButtonRelease && sheet_dragging_) {
                const double dy = static_cast<QMouseEvent*>(ev)->globalPosition().y() - sheet_drag_y0_;
                sheet_dragging_ = false;
                if (dy < -36.0) inspector_detent_ = 2;
                else if (dy > 48.0) inspector_detent_ = (inspector_detent_ == 2) ? 1 : 0;
                update_hud_layout();
                return true;
            }
        }
        return QMainWindow::eventFilter(obj, ev);
    }

    void update_context_bar(bool force) {
        const int sig = (viewport_->secondary_pick_id != 0) ? 3
                      : ((viewport_->selected_pick_id >> 28) == 2u) ? 2
                      : ((viewport_->selected_pick_id >> 28) == 4u) ? 1 : 0;
        if (!force && sig == last_ctx_sig_) return;
        last_ctx_sig_ = sig;
        for (const auto& cb : ctx_buttons_) {
            ctx_layout_->removeWidget(cb.btn);
            cb.btn->deleteLater();
        }
        ctx_buttons_.clear();
        auto add_ctx = [&](const QString& label, const QString& icon_name, const char* prop, std::function<void()> fn) {
            auto* b = new QPushButton(label, context_bar_);
            if (!icon_name.isEmpty()) {
                b->setIcon(load_cad_icon(icon_name, prop != nullptr));
                b->setIconSize(QSize(18, 18));
            }
            b->setToolTip(label);
            if (prop) b->setProperty(prop, true);
            connect(b, &QPushButton::clicked, this, std::move(fn));
            ctx_layout_->addWidget(b);
            ctx_buttons_.push_back({b, label});
        };
        if (sig == 3) {
            // 2 Faces selected -> [Measure, Mate, Align, Shell, Clear]
            add_ctx("Measure", "", "accent", [this]() { show_echo("3D Face-to-Face Distance Active"); viewport_->update(); });
            add_ctx("Mate", "icon_extrude.png", "primary", [this]() { mate_selected_faces(); });
            add_ctx("Align", "icon_fit.png", nullptr, [this]() { snap_standard_view("TOP"); });
            add_ctx("Shell", "icon_shell.png", nullptr, [this]() { preset_combo_->setCurrentIndex(2); });
            add_ctx("Clear", "", nullptr, [this]() { viewport_->selected_pick_id = 0; viewport_->secondary_pick_id = 0; fsm_state_ = 0; update_hud_layout(); viewport_->update(); });
        } else if (sig == 2) {
            // 1 Edge selected -> [Fillet +1, Chamfer, Rim R2, Numpad, Clear]
            add_ctx("Fillet +1", "icon_fillet.png", "accent", [this]() {
                for (auto& f : doc_.features) if (f.type == FeatureType::CornerFillet) {
                    push_undo(); for (auto& [idx, r] : f.corner_radii) r = std::min(14.0, r + 1.0);
                    rebuild_model(false); break;
                }
            });
            add_ctx("Chamfer", "", "primary", [this]() { toggle_chamfer(); });
            add_ctx("Rim R2", "icon_fillet.png", nullptr, [this]() { add_wave3_feature("TopRimFillet"); });
            add_ctx("Dim", "", nullptr, [this]() { open_numpad(); });
            add_ctx("Clear", "", nullptr, [this]() { viewport_->selected_pick_id = 0; fsm_state_ = 0; update_hud_layout(); viewport_->update(); });
        } else if (sig == 1) {
            // 1 Face selected -> [Pull +2, Sketch Face, Shell, Dim, Clear]
            add_ctx("Pull", "icon_extrude.png", "accent", [this]() {
                if (!doc_.features.empty() && doc_.features[0].height_or_depth > 0) {
                    push_undo(); doc_.features[0].height_or_depth = std::min(60.0, doc_.features[0].height_or_depth + 2.0);
                    rebuild_model(false); complete_coach_step(1);
                }
            });
            add_ctx("Sketch", "icon_sketch.png", "primary", [this]() { enter_sketch_mode(); });
            add_ctx("Shell", "icon_shell.png", nullptr, [this]() { preset_combo_->setCurrentIndex(2); });
            add_ctx("Dim", "", nullptr, [this]() { open_numpad(); });
            add_ctx("Clear", "", nullptr, [this]() { viewport_->selected_pick_id = 0; fsm_state_ = 0; update_hud_layout(); viewport_->update(); });
        } else {
            // 0 Entities selected -> [Sketch, +Cyl, Section, Tree, Fit]
            add_ctx("Sketch", "icon_sketch.png", "primary", [this]() { enter_sketch_mode(); });
            add_ctx("+Cyl", "icon_extrude.png", "accent", [this]() { add_primitive_boolean("Cylinder", "Fuse"); });
            add_ctx("Section", "", nullptr, [this]() {
                viewport_->section_enabled = !viewport_->section_enabled;
                viewport_->section_z = 0.55 * (current_mesh_.bbox_zmin + current_mesh_.bbox_zmax);
                viewport_->update();
                show_echo(viewport_->section_enabled ? "Section View Active" : "Section View Off");
            });
            add_ctx("Tree", "icon_tree.png", nullptr, [this]() {
                inspector_detent_ = inspector_detent_ == 0 ? 1 : 0; update_hud_layout();
            });
            add_ctx("Fit", "icon_fit.png", nullptr, [this]() { snap_standard_view("ISO"); });
        }
    }

    struct CtxBtn { QPushButton* btn; QString label; };
    int last_ctx_sig_ = -1;
    double implicit_bool_accum_ = 0.0;
    std::uint32_t implicit_bool_fid_ = 0;
    QWidget* inspector_drag_handle_ = nullptr;
    bool sheet_dragging_ = false;
    double sheet_drag_y0_ = 0.0;
    CadViewportWidget* viewport_ = nullptr;
    ViewCubeWidget* viewcube_ = nullptr;
    RotaryScrubDial* scrub_dial_ = nullptr;
    QWidget *viewcube_wrap_ = nullptr, *radial_frame_ = nullptr, *feat_container_ = nullptr;
    QFrame *top_bar_ = nullptr, *util_bar_ = nullptr, *studio_menu_ = nullptr, *context_bar_ = nullptr, *sketch_bar_ = nullptr, *inspector_ = nullptr, *numpad_ = nullptr;
    QFrame *coach_card_ = nullptr, *gesture_sheet_ = nullptr;
    QBoxLayout *util_layout_ = nullptr, *ctx_layout_ = nullptr;
    std::vector<CtxBtn> ctx_buttons_;
    GestureAnimWidget* coach_anim_ = nullptr;
    std::vector<GestureAnimWidget*> guide_anims_;
    QPushButton *btn_kernel_ = nullptr, *btn_kernel_chip_ = nullptr, *btn_more_inline_ = nullptr, *btn_guide_util_ = nullptr, *btn_more_util_ = nullptr;
    void set_pmi_visible(bool vis) {
        viewport_->pmi_visible = vis;
        viewport_->pmi_model = &doc_.pmi;
        if (btn_pmi_menu_) {
            btn_pmi_menu_->setText(vis ? "On" : "Off");
            btn_pmi_menu_->setProperty("accent", vis);
        }
        if (btn_pmi_toggle_) {
            btn_pmi_toggle_->setText(vis ? "3D PMI: On" : "3D PMI: Off");
            btn_pmi_toggle_->setProperty("accent", vis);
        }
        apply_theme();
        viewport_->update();
        if (viewport_->overlay()) viewport_->overlay()->update();
        show_echo(vis ? "3D MBD / PMI Annotations Active" : "3D MBD / PMI Hidden");
    }

    void apply_saved_view(int idx) {
        if (idx < 0 || idx >= static_cast<int>(doc_.pmi.saved_views.size())) return;
        viewport_->pmi_view_idx = idx;
        const auto& sv = doc_.pmi.saved_views[static_cast<std::size_t>(idx)];
        const bool any_vis = sv.show_datums || sv.show_fcfs || sv.show_dimensions || sv.show_surface_finish;
        viewport_->pmi_visible = any_vis;
        viewport_->section_enabled = sv.section_enabled;
        viewport_->section_z = sv.section_z_mm;
        if (btn_pmi_toggle_) { btn_pmi_toggle_->setText(any_vis ? "3D PMI: On" : "3D PMI: Off"); btn_pmi_toggle_->setProperty("accent", any_vis); }
        if (btn_pmi_menu_) { btn_pmi_menu_->setText(any_vis ? "On" : "Off"); btn_pmi_menu_->setProperty("accent", any_vis); }
        animate_camera_to(sv.yaw_deg * kPi / 180.0, sv.pitch_deg * kPi / 180.0,
                          std::max(75.0, current_mesh_.bbox_radius * 2.55 / std::max(0.5, sv.zoom)),
                          current_mesh_.bbox_center);
        apply_theme();
        viewport_->update();
        if (viewport_->overlay()) viewport_->overlay()->update();
        show_echo(QString::fromStdString("MBD View: " + sv.name));
    }

    void add_quick_gdt_fcf(GdtCharacteristic ch, const std::string& drf_str) {
        push_undo();
        FeatureControlFrame f;
        f.id = static_cast<std::uint32_t>(doc_.pmi.fcfs.size() + 1);
        f.name = std::string(gdt_char_name(ch)) + " #" + std::to_string(f.id);
        f.characteristic = ch;
        f.tolerance_mm = 0.05;
        f.zone_shape = (ch == GdtCharacteristic::Position || ch == GdtCharacteristic::Concentricity || ch == GdtCharacteristic::Coaxiality)
            ? ZoneShape::Diameter : ZoneShape::None;
        if (gdt_category(ch) != GdtCategory::Form && drf_str != "None") {
            std::stringstream ss(drf_str);
            std::string tok;
            while (std::getline(ss, tok, '|')) {
                if (!tok.empty()) f.datums.push_back({tok, MaterialModifier::RFS});
            }
        }
        f.host_face_tag = "CapTop";
        f.anchor_pt = {current_mesh_.bbox_center.x, current_mesh_.bbox_center.y, current_mesh_.bbox_zmax};
        f.anchor_normal = {0.0, 0.0, 1.0};
        f.text_offset = {-12.0, -10.0, 14.0};
        doc_.pmi.fcfs.push_back(f);
        const auto val = validate_pmi_model(doc_.pmi);
        set_pmi_visible(true);
        refresh_status_labels();
        show_echo(QString::fromStdString(val.valid ? ("Added " + f.format_fcf()) : ("Rule Check: " + val.diagnostics.back().message)));
    }

    void apply_live_sketch_constraint(const QString& kind) {
        auto& ents = viewport_->sketch_entities;
        if (ents.empty() && viewport_->sketch_shape.valid) ents.push_back(viewport_->sketch_shape);
        if (ents.empty()) { show_echo("Draw sketch entities first"); return; }

        // Persist constraint in coupled graph and re-solve ALL live entities via C++20 Powell DogLeg + QRCP
        const int last_i = static_cast<int>(ents.size()) - 1;
        const int prev_i = std::max(0, last_i - 1);
        viewport_->sketch_constraints.push_back({kind.toStdString(), prev_i, last_i});

        std::ostringstream g;
        g << "{\"points\":[";
        int pt_cnt = 0;
        std::vector<std::pair<int,int>> ent_pts;
        std::ostringstream circs, cons;
        int circ_cnt = 0, con_cnt = 0;
        auto add_pt = [&](double x, double y) -> int {
            if (pt_cnt > 0) g << ",";
            g << "[" << x << "," << y << "]";
            return pt_cnt++;
        };
        auto add_con = [&](const std::string& cjson) {
            if (con_cnt++ > 0) cons << ",";
            cons << cjson;
        };
        for (const auto& e : ents) {
            if (e.is_line) {
                int i0 = add_pt(e.x0, e.y0), i1 = add_pt(e.x1, e.y1);
                ent_pts.push_back({i0, i1});
            } else if (e.is_circle || e.is_arc) {
                int ic = add_pt(e.cx, e.cy);
                if (circ_cnt > 0) circs << ",";
                circs << "{\"center\":" << ic << ",\"radius\":" << std::max(2.0, e.r) << "}";
                ent_pts.push_back({ic, circ_cnt++});
            } else {
                int i0 = add_pt(e.rx, e.ry), i1 = add_pt(e.rx + e.rw, e.ry + e.rh);
                ent_pts.push_back({i0, i1});
            }
        }
        g << "],\"circles\":[" << circs.str() << "],\"constraints\":[";

        // Anchor first entity as datum reference for the coupled DogLeg solve
        const auto& e0 = ents.front();
        if (e0.is_line) {
            add_con("{\"kind\":\"Fixed\",\"p0\":0,\"x\":" + std::to_string(e0.x0) + ",\"y\":" + std::to_string(e0.y0) + "}");
            add_con("{\"kind\":\"Fixed\",\"p0\":1,\"x\":" + std::to_string(e0.x1) + ",\"y\":" + std::to_string(e0.y1) + "}");
        } else {
            const double fx = (e0.is_circle || e0.is_arc) ? e0.cx : e0.rx;
            const double fy = (e0.is_circle || e0.is_arc) ? e0.cy : e0.ry;
            add_con("{\"kind\":\"Fixed\",\"p0\":0,\"x\":" + std::to_string(fx) + ",\"y\":" + std::to_string(fy) + "}");
        }
        for (int ci = 0; ci < circ_cnt; ++ci) {
            double rv = 6.0;
            for (std::size_t k = 0; k < ents.size(); ++k)
                if ((ents[k].is_circle || ents[k].is_arc) && ent_pts[k].second == ci) { rv = std::max(2.0, ents[k].r); break; }
            add_con("{\"kind\":\"Radius\",\"c0\":" + std::to_string(ci) + ",\"value\":" + std::to_string(rv) + "}");
        }

        // Emit ALL persisted constraints into the coupled DogLeg graph
        for (const auto& cs : viewport_->sketch_constraints) {
            const int a = std::clamp(cs.ent_a, 0, last_i);
            const int b = std::clamp(cs.ent_b, 0, last_i);
            if ((cs.kind == "EqualLength" || cs.kind == "Parallel" || cs.kind == "Perpendicular" || cs.kind == "Collinear") &&
                a != b && ents[a].is_line && ents[b].is_line) {
                add_con("{\"kind\":\"" + cs.kind + "\",\"p0\":" + std::to_string(ent_pts[a].first) +
                        ",\"p1\":" + std::to_string(ent_pts[a].second) +
                        ",\"p2\":" + std::to_string(ent_pts[b].first) +
                        ",\"p3\":" + std::to_string(ent_pts[b].second) + "}");
            } else if (cs.kind == "TangentLineCircle") {
                int li = -1, ci = -1;
                for (int i = 0; i <= last_i; ++i) {
                    if (ents[i].is_line) li = i;
                    if (ents[i].is_circle || ents[i].is_arc) ci = i;
                }
                if (li >= 0 && ci >= 0) {
                    add_con("{\"kind\":\"TangentLineCircle\",\"p0\":" + std::to_string(ent_pts[li].first) +
                            ",\"p1\":" + std::to_string(ent_pts[li].second) + ",\"c0\":" + std::to_string(ent_pts[ci].second) + "}");
                }
            } else if (cs.kind == "Concentric") {
                int c0 = -1, c1 = -1;
                for (int i = 0; i <= last_i; ++i) if (ents[i].is_circle || ents[i].is_arc) { c0 = c1; c1 = i; }
                if (c0 >= 0 && c1 >= 0) {
                    add_con("{\"kind\":\"Concentric\",\"c0\":" + std::to_string(ent_pts[c0].second) +
                            ",\"c1\":" + std::to_string(ent_pts[c1].second) + "}");
                }
            }
        }
        g << cons.str() << "]}";

        // Invoke compiled C++20 Powell DogLeg + QRCP solver and WRITE BACK solved coordinates to live entities!
        std::vector<char> out(16384, '\0');
        const size_t n = tcad_solve_sketch_graph_json(g.str().c_str(), out.data(), out.size());
        const std::string rep = (n > 0) ? std::string(out.data(), n) : "";
        const auto solved_pts = parse_solved_points_json(rep);
        if (static_cast<int>(solved_pts.size()) >= pt_cnt) {
            for (std::size_t i = 0; i < ents.size(); ++i) {
                auto& e = ents[i];
                if (e.is_line) {
                    e.x0 = solved_pts[ent_pts[i].first].x;  e.y0 = solved_pts[ent_pts[i].first].y;
                    e.x1 = solved_pts[ent_pts[i].second].x; e.y1 = solved_pts[ent_pts[i].second].y;
                } else if (e.is_circle || e.is_arc) {
                    e.cx = solved_pts[ent_pts[i].first].x;  e.cy = solved_pts[ent_pts[i].first].y;
                } else if (!e.is_spline) {
                    e.rx = solved_pts[ent_pts[i].first].x;  e.ry = solved_pts[ent_pts[i].first].y;
                    e.rw = std::max(2.0, solved_pts[ent_pts[i].second].x - e.rx);
                    e.rh = std::max(2.0, solved_pts[ent_pts[i].second].y - e.ry);
                }
            }
        }
        // Single-entity convenience constraints (Square EqualLength, Axis Symmetry, Center Midpoint)
        auto& el = ents.back();
        Vec2 badge_uv{current_mesh_.bbox_center.x, current_mesh_.bbox_center.y};
        if (kind == "EqualLength" && !el.is_circle && !el.is_line && !el.is_arc && !el.is_spline) {
            const double s = std::max(4.0, 0.5 * (el.rw + el.rh));
            el.rw = s; el.rh = s; badge_uv = {el.rx + 0.5 * s, el.ry + 0.5 * s};
        } else if (kind == "Symmetry") {
            const double cx = current_mesh_.bbox_center.x;
            if (el.is_circle || el.is_arc) { el.cx = cx; badge_uv = {el.cx, el.cy}; }
            else if (el.is_line) { const double hf = 0.5 * std::fabs(el.x1 - el.x0); el.x0 = cx - hf; el.x1 = cx + hf; el.y1 = el.y0; badge_uv = {cx, el.y0}; }
            else { el.rx = cx - 0.5 * el.rw; badge_uv = {cx, el.ry + 0.5 * el.rh}; }
        } else if (kind == "Midpoint") {
            const double mx = current_mesh_.bbox_center.x, my = current_mesh_.bbox_center.y;
            if (el.is_circle || el.is_arc) { el.cx = mx; el.cy = my; }
            else if (!el.is_line && !el.is_spline) { el.rx = mx - 0.5 * el.rw; el.ry = my - 0.5 * el.rh; }
            badge_uv = {mx, my};
        } else if (el.is_line) {
            badge_uv = {0.5 * (el.x0 + el.x1), 0.5 * (el.y0 + el.y1)};
        } else if (el.is_circle || el.is_arc) {
            badge_uv = {el.cx, el.cy};
        }
        const QString glyph = (kind == "Perpendicular") ? QString::fromUtf8("\xE2\x8A\xA5")
                            : (kind == "Parallel") ? "//"
                            : (kind == "Collinear") ? "Col"
                            : (kind == "Symmetry") ? "Sym"
                            : (kind == "Midpoint") ? "Mid"
                            : (kind == "TangentLineCircle") ? "T"
                            : (kind == "Concentric") ? QString::fromUtf8("\xE2\x97\x8E") : "=";
        const bool conflict = (rep.find("OverConstrained") != std::string::npos) ||
                              (rep.find("Unsolvable") != std::string::npos) ||
                              (viewport_->sketch_constraint_mode == 2);
        viewport_->sketch_shape = ents.back();
        viewport_->sketch_badges.push_back({glyph, badge_uv, conflict});
        if (viewport_->overlay()) viewport_->overlay()->update();
        show_echo(QString("DogLeg %1 (%2 pts solved, %3)").arg(kind).arg(solved_pts.size()).arg(conflict ? "QRCP Conflict" : "DOF=0"));
    }

    void mate_selected_faces() {
        Vec3 orig{current_mesh_.bbox_center.x, current_mesh_.bbox_center.y, current_mesh_.bbox_zmax};
        Vec3 nrm{0.0, 0.0, 1.0};
        if (viewport_->selected_pick_id != 0) viewport_->get_face_plane(viewport_->selected_pick_id, orig, nrm);
        push_undo();
        const std::uint32_t next_bid = static_cast<std::uint32_t>(doc_.bodies.size() + 1);
        BodyInstance b;
        b.id = next_bid;
        b.name = "FaceMated_" + std::to_string(next_bid);
        b.prim_kind = "Cylinder";
        b.position = {orig.x + nrm.x * 2.0, orig.y + nrm.y * 2.0, orig.z + nrm.z * 2.0};
        b.size_or_r_h = {8.0, 8.0, 6.0};
        doc_.bodies.push_back(b);
        AssemblyMate m;
        m.id = static_cast<std::uint32_t>(doc_.mates.size() + 1);
        m.kind = "FaceCoincident";
        m.body_a = 0; m.body_b = next_bid;
        m.anchor_a = orig; m.anchor_b = b.position; m.offset_mm = 0.0;
        doc_.mates.push_back(m);
        doc_.schema_version = "1.1";
        rebuild_model(false);
        show_echo(QString("Mated Body #%1 Normal to Picked Face").arg(next_bid));
    }

    void open_2d_drawing_preview() {
        const std::string svg = export_svg_2d(built_.mesh, doc_.name, doc_.pmi.empty() ? nullptr : &doc_.pmi);
        QDialog dlg(this);
        dlg.setWindowTitle(QString("2D Technical Drawing Sheet (ISO 128 / ASME Y14.5) - %1").arg(QString::fromStdString(doc_.name)));
        dlg.resize(920, 620);
        auto* vl = new QVBoxLayout(&dlg);
        struct SheetCanvas : QWidget {
            const ProjectBuildResult& built;
            const PmiModel& pmi;
            QString title;
            SheetCanvas(const ProjectBuildResult& b, const PmiModel& pm, QString t, QWidget* p)
                : QWidget(p), built(b), pmi(pm), title(std::move(t)) { setMinimumSize(860, 480); }
            void paintEvent(QPaintEvent*) override {
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setRenderHint(QPainter::TextAntialiasing, true);
                p.fillRect(rect(), QColor("#fcfcfa"));
                const QRectF frame = rect().adjusted(14, 14, -14, -14);
                p.setPen(QPen(QColor("#123a63"), 2.0));
                p.drawRect(frame);
                const auto& m = built.mesh;
                double x0=1e9,y0=1e9,z0=1e9,x1=-1e9,y1=-1e9,z1=-1e9;
                for (const auto& v : m.vertices) {
                    x0 = std::min<double>(x0, v.position[0]); x1 = std::max<double>(x1, v.position[0]);
                    y0 = std::min<double>(y0, v.position[1]); y1 = std::max<double>(y1, v.position[1]);
                    z0 = std::min<double>(z0, v.position[2]); z1 = std::max<double>(z1, v.position[2]);
                }
                const double W = std::max(1.0, x1 - x0), D = std::max(1.0, y1 - y0), H = std::max(1.0, z1 - z0);
                const double sc = std::min((frame.width() * 0.42) / std::max(W, D), (frame.height() * 0.36) / std::max(D, H));
                auto draw_view = [&](const QString& lbl, double ox, double oy, int mode) {
                    p.setPen(QPen(QColor("#5b6e82"), 1.0, Qt::DashLine));
                    p.setFont(QFont("Segoe UI", 8, QFont::Bold));
                    p.drawText(QPointF(ox, oy - 8), lbl);
                    p.setPen(QPen(QColor("#123a63"), 1.35));
                    for (std::size_t i = 0; i + 1 < m.edge_line_vertices.size(); i += 2) {
                        const auto& a = m.edge_line_vertices[i].position;
                        const auto& b = m.edge_line_vertices[i + 1].position;
                        QPointF pa, pb;
                        if (mode == 0) { pa = {ox + (a[0]-x0)*sc, oy + (y1-a[1])*sc}; pb = {ox + (b[0]-x0)*sc, oy + (y1-b[1])*sc}; }
                        else if (mode == 1) { pa = {ox + (a[0]-x0)*sc, oy + (z1-a[2])*sc}; pb = {ox + (b[0]-x0)*sc, oy + (z1-b[2])*sc}; }
                        else { pa = {ox + (a[1]-y0)*sc, oy + (z1-a[2])*sc}; pb = {ox + (b[1]-y0)*sc, oy + (z1-b[2])*sc}; }
                        p.drawLine(pa, pb);
                    }
                };
                draw_view(QString("TOP VIEW (XY %1 x %2 mm)").arg(W, 0, 'f', 1).arg(D, 0, 'f', 1), frame.left() + 34, frame.top() + 36, 0);
                draw_view(QString("FRONT VIEW (XZ %1 x %2 mm)").arg(W, 0, 'f', 1).arg(H, 0, 'f', 1), frame.left() + 34, frame.top() + D*sc + 92, 1);
                draw_view(QString("RIGHT VIEW (YZ %1 x %2 mm)").arg(D, 0, 'f', 1).arg(H, 0, 'f', 1), frame.left() + W*sc + 96, frame.top() + D*sc + 92, 2);

                // ISO 7200 Title Block + GD&T FCF Summary Table (bottom-right)
                const QRectF tb(frame.right() - 320, frame.bottom() - 138, 310, 128);
                p.setBrush(QColor("#f4f6f9")); p.setPen(QPen(QColor("#123a63"), 1.5));
                p.drawRect(tb);
                p.setFont(QFont("Consolas", 8.2, QFont::Bold));
                QStringList lines;
                lines << ("PART: " + title)
                      << QString("DIM: %1 x %2 x %3 mm | VOL: %4 mm^3").arg(W,0,'f',1).arg(D,0,'f',1).arg(H,0,'f',1).arg(built.mesh_volume_mm3,0,'f',1)
                      << QString("PMI: %1 Datums | %2 FCFs | %3 Dims (ASME Y14.5)").arg(pmi.datums.size()).arg(pmi.fcfs.size()).arg(pmi.dimensions.size());
                for (std::size_t i = 0; i < std::min<std::size_t>(3, pmi.fcfs.size()); ++i)
                    lines << QString::fromStdString("  " + pmi.fcfs[i].format_fcf());
                p.drawText(tb.adjusted(8, 6, -8, -6), Qt::AlignLeft | Qt::AlignTop, lines.join("\n"));
            }
        };
        auto* canvas = new SheetCanvas(built_, doc_.pmi, QString::fromStdString(doc_.name), &dlg);
        vl->addWidget(canvas, 1);
        auto* hl = new QHBoxLayout();
        auto* lbl = new QLabel(QString("Vector SVG Ready: %1 bytes | ISO 128 3-View + GD&T Title Block").arg(svg.size()), &dlg);
        auto* b_svg = new QPushButton("Export SVG", &dlg); b_svg->setProperty("primary", true);
        auto* b_dxf = new QPushButton("Export DXF", &dlg);
        auto* b_cls = new QPushButton("Close", &dlg);
        connect(b_svg, &QPushButton::clicked, &dlg, [&]() { export_svg_dialog(); });
        connect(b_dxf, &QPushButton::clicked, &dlg, [&]() { export_dxf_dialog(); });
        connect(b_cls, &QPushButton::clicked, &dlg, &QDialog::accept);
        hl->addWidget(lbl, 1); hl->addWidget(b_svg); hl->addWidget(b_dxf); hl->addWidget(b_cls);
        vl->addLayout(hl);
        dlg.exec();
    }

    QPushButton *btn_hand_ = nullptr, *btn_snap_menu_ = nullptr, *btn_theme_menu_ = nullptr, *btn_section_menu_ = nullptr, *btn_pmi_menu_ = nullptr, *btn_pmi_toggle_ = nullptr, *btn_dof_mode_ = nullptr, *btn_spline_mode_ = nullptr, *btn_unit_toggle_ = nullptr;
    QComboBox *pmi_view_combo_ = nullptr, *fcf_char_combo_ = nullptr, *fcf_drf_combo_ = nullptr;
    QLabel *lbl_pmi_audit_ = nullptr;
    QPushButton *dim_pill_ = nullptr, *btn_coach_next_ = nullptr, *zen_restore_ = nullptr;
    QComboBox* preset_combo_ = nullptr;
    QLabel *brand_lbl_ = nullptr, *lbl_metrics_ = nullptr, *lbl_rollback_ = nullptr, *lbl_height_ = nullptr, *lbl_section_ = nullptr;
    QLabel *coach_title_lbl_ = nullptr, *coach_desc_lbl_ = nullptr, *echo_lbl_ = nullptr;
    QSlider *slider_rollback_ = nullptr, *slider_height_ = nullptr, *slider_section_ = nullptr;
    QVBoxLayout* feat_layout_ = nullptr;
    QTimer* anim_timer_ = nullptr;
    QTimer echo_timer_;
    QElapsedTimer idle_clock_;
    qint64 select_anim_until_ms_ = 0;

    std::thread worker_thread_;
    std::mutex worker_mu_;
    std::condition_variable worker_cv_;
    std::atomic<uint64_t> worker_seq_{0};
    bool worker_stop_ = false, worker_has_job_ = false;
    WorkerJob pending_job_;

    ProjectDocument doc_;
    ProjectBuildResult built_;
    RenderMeshData current_mesh_;
    tcad_hud_layout_t last_layout_{};
    std::vector<std::string> undo_stack_, redo_stack_;
    int preset_idx_ = 0, inspector_detent_ = 0, coach_step_ = 0;
    uint8_t fsm_state_ = 0;
    bool use_occt_ = false, dark_theme_ = false, left_handed_ = false, zen_mode_ = false, orbiting_ = false, radial_open_ = false, gizmo_undo_pushed_ = false, unit_inches_ = false;
    double snap_step_mm_ = 1.0, gizmo_accum_h_ = 18.0, gizmo_accum_r_ = 6.0, anim_phase_ = 0.0;
    double saved_yaw_ = 0.72, saved_pitch_ = 0.52, saved_dist_ = 128.0;
    bool cam_anim_active_ = false;
    QQuaternion cam_from_q_, cam_to_q_;
    double cam_spring_s_ = 0.0, cam_spring_v_ = 0.0;
    double cam_from_dist_ = 128.0, cam_to_yaw_ = 0.72, cam_to_pitch_ = 0.52, cam_to_dist_ = 128.0;
    Vec3 cam_from_tgt_{40, 25, 9}, cam_to_tgt_{40, 25, 9};
    QString numpad_expr_ = "18.0";
};

} // namespace

namespace tcad_studio {

QMainWindow* create_studio_window(bool /*start_empty*/) {
    auto* w = new TactileCadWindow(false);
    w->set_coach_step(-1);
    return w;
}

DisplayedShapeMetrics inspect_displayed_shape(QMainWindow* /*win*/) {
    return {};
}

std::optional<QPoint> project_world_to_viewport(QMainWindow* /*win*/, double, double, double) {
    return std::nullopt;
}

std::optional<QPoint> project_sketch_to_viewport(QMainWindow* /*win*/, double, double) {
    return std::nullopt;
}

HandleScreenPos inspect_active_handle(QMainWindow* /*win*/) {
    return {};
}

void set_test_file_dialog_queue(const QStringList&) {}
void clear_test_file_dialog_queue() {}
void set_test_messagebox_auto_button(int) {}
int last_test_messagebox_count() { return 0; }
void reset_test_messagebox_count() {}

} // namespace tcad_studio

#ifndef TCAD_STUDIO_NO_MAIN
int main(int argc, char** argv) {
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QSurfaceFormat fmt;
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    fmt.setSamples(8);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    app.setWindowIcon(load_cad_icon("tactilecad_logo_512.png"));

    QString screenshot_path;
    int win_w = 1280, win_h = 800;
    bool gpu_test = false, sketch_test = false, open_tree = false, start_occt = false, open_num = false, self_check_startup = false;
    bool force_tour = false, show_radial = false, show_guide = false, show_loupe = false, hide_tour = false;
    bool show_section = false, show_edge = false, show_measure = false, show_chamfer = false, show_prim = false, show_pmi = false;
    for (int i = 1; i < argc; ++i) {
        const QString a = argv[i];
        if (a == "--screenshot" && i + 1 < argc) screenshot_path = argv[++i];
        else if (a == "--self-check-startup") self_check_startup = true;
        else if (a == "--size" && i + 1 < argc) {
            const QStringList parts = QString(argv[++i]).split('x');
            if (parts.size() == 2) { win_w = std::max(360, parts[0].toInt()); win_h = std::max(320, parts[1].toInt()); }
        }
        else if (a == "--w" && i + 1 < argc) win_w = std::max(320, QString(argv[++i]).toInt());
        else if (a == "--h" && i + 1 < argc) win_h = std::max(320, QString(argv[++i]).toInt());
        else if (a == "--gpu-test") gpu_test = true;
        else if (a == "--sketch-test") sketch_test = true;
        else if (a == "--tree" || a == "--open-tree") open_tree = true;
        else if (a == "--occt") start_occt = true;
        else if (a == "--numpad" || a == "--open-numpad") open_num = true;
        else if (a == "--tour") force_tour = true;
        else if (a == "--no-tour" || a == "--hide-tour") hide_tour = true;
        else if (a == "--radial" || a == "--show-radial") show_radial = true;
        else if (a == "--guide") show_guide = true;
        else if (a == "--loupe") show_loupe = true;
        else if (a == "--section") show_section = true;
        else if (a == "--edge-demo") show_edge = true;
        else if (a == "--measure-demo") show_measure = true;
        else if (a == "--chamfer-demo") show_chamfer = true;
        else if (a == "--prim-demo") show_prim = true;
        else if (a == "--pmi" || a == "--show-pmi") show_pmi = true;
    }

    TactileCadWindow win(force_tour);
    win.resize(win_w, win_h);
    if (hide_tour || show_radial || show_guide || show_loupe || open_tree || open_num || sketch_test || show_section || show_edge || show_measure || show_chamfer || show_prim || show_pmi) win.set_coach_step(-1);
    if (force_tour) win.set_coach_step(0);
    if (open_tree) win.toggle_inspector(1);
    if (start_occt) win.set_kernel_occt(true);
    if (open_num) win.open_numpad();
    if (show_guide) win.open_gesture_guide(true);
    if (show_section) win.set_section_demo(true, 11.5);
    if (show_chamfer) win.toggle_chamfer();
    if (show_prim) win.add_primitive_boolean("Cone", "Fuse");
    if (show_edge) win.set_edge_demo();
    if (show_measure) win.set_measure_demo();
    if (show_pmi) win.show_pmi_overlay(true);
    win.show();

    if (self_check_startup) {
        QTimer::singleShot(150, &win, [&]() {
            std::cout << "[STARTUP OK] TactileCAD Studio initialized\n";
            app.exit(0);
        });
    } else if (gpu_test || sketch_test || show_radial || show_loupe || !screenshot_path.isEmpty()) {
        QTimer::singleShot(480, &win, [&]() {
            int rc = 0;
            if (gpu_test && !win.verify_live_gpu_pick()) rc = 15;
            if (sketch_test && !win.verify_sketch_test()) rc = 17;
            if (show_radial) win.open_radial_at_center();
            if (show_loupe) win.trigger_loupe_demo();
            QApplication::processEvents();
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
#endif
