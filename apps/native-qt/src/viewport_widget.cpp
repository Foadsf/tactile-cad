#include "viewport_widget.hpp"

#include "tactile_cad.h"

#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace tcad_studio {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Mat4 { float m[16]{}; };

Mat4 mat4_mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            r.m[c * 4 + row] = a.m[row] * b.m[c * 4] + a.m[4 + row] * b.m[c * 4 + 1] +
                               a.m[8 + row] * b.m[c * 4 + 2] + a.m[12 + row] * b.m[c * 4 + 3];
    return r;
}

bool invert_mat4(const float* m, float* out) {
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
    for (int i = 0; i < 16; ++i) out[i] = inv[i] * inv_det;
    return true;
}

Mat4 perspective_gl(float fov_y_rad, float aspect, float near_p, float far_p, float ndc_shift_x = 0.0f, float ndc_shift_y = 0.0f) {
    const float f = 1.0f / std::tan(0.5f * fov_y_rad);
    Mat4 r{};
    r.m[0] = f / std::max(0.01f, aspect);
    r.m[5] = f;
    r.m[8] = -ndc_shift_x;
    r.m[9] = -ndc_shift_y;
    r.m[10] = (far_p + near_p) / (near_p - far_p);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * far_p * near_p) / (near_p - far_p);
    return r;
}

Mat4 look_at_gl(tcad::Vec3 eye, tcad::Vec3 target, tcad::Vec3 up) {
    const tcad::Vec3 f = (target - eye).norm();
    const tcad::Vec3 s = f.cross(up).norm();
    const tcad::Vec3 u = s.cross(f);
    Mat4 r{};
    r.m[0] = static_cast<float>(s.x); r.m[4] = static_cast<float>(s.y); r.m[8]  = static_cast<float>(s.z);
    r.m[1] = static_cast<float>(u.x); r.m[5] = static_cast<float>(u.y); r.m[9]  = static_cast<float>(u.z);
    r.m[2] = static_cast<float>(-f.x); r.m[6] = static_cast<float>(-f.y); r.m[10] = static_cast<float>(-f.z);
    r.m[12] = static_cast<float>(-s.dot(eye));
    r.m[13] = static_cast<float>(-u.dot(eye));
    r.m[14] = static_cast<float>(f.dot(eye));
    r.m[15] = 1.0f;
    return r;
}

std::optional<QPointF> project_3d(const tcad::Vec3& p, const float* vp, double w, double h) {
    const float x = static_cast<float>(p.x), y = static_cast<float>(p.y), z = static_cast<float>(p.z);
    const float cx = vp[0]*x + vp[4]*y + vp[8]*z + vp[12];
    const float cy = vp[1]*x + vp[5]*y + vp[9]*z + vp[13];
    const float cw = vp[3]*x + vp[7]*y + vp[11]*z + vp[15];
    if (cw <= 1e-5f) return std::nullopt;
    return QPointF((0.5 * (cx / cw) + 0.5) * w, (0.5 - 0.5 * (cy / cw)) * h);
}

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
uniform uint uSelectedIds[32];
uniform int uSelectedCount;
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
    bool sel = false;
    bool sec = false;
    for (int i = 0; i < uSelectedCount && i < 32; ++i) {
        if (uSelectedIds[i] != 0u && vPickId == uSelectedIds[i]) {
            if (i == 0) sel = true; else sec = true;
        }
    }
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
uniform uint uSelectedIds[32];
uniform int uSelectedCount;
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
    bool sel = false;
    for (int i = 0; i < uSelectedCount && i < 32; ++i) {
        if (uSelectedIds[i] != 0u && aPickId == uSelectedIds[i]) sel = true;
    }
    bool hov = (uHoveredPickId != 0u) && (aPickId == uHoveredPickId) && !sel && !fail;
    float lineW = uLineWidthPx * (fail ? 1.85 : (sel ? 1.95 : (hov ? 1.45 : 1.0)));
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
uniform uint uSelectedIds[32];
uniform int uSelectedCount;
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
    bool sel = false;
    for (int i = 0; i < uSelectedCount && i < 32; ++i) {
        if (uSelectedIds[i] != 0u && vPickId == uSelectedIds[i]) sel = true;
    }
    bool hov = (uHoveredPickId != 0u) && (vPickId == uHoveredPickId) && !sel && !fail;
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
        float dz = z0 - zs;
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

struct EdgeGpuVertex {
    float position[3];
    std::uint32_t pick_id;
};

struct EdgeRibbonVertex {
    float posA[3];
    float posB[3];
    float corner[2];
    std::uint32_t pick_id;
};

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

} // namespace

// ---------------------------------------------------------------------------
// ViewCubeWidget
// ---------------------------------------------------------------------------
ViewCubeWidget::ViewCubeWidget(QWidget* parent) : QWidget(parent) {
    setFixedSize(64, 64);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setCursor(Qt::OpenHandCursor);
    setObjectName("viewCube");
    setAccessibleName("3D ViewCube");
}

void ViewCubeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const tcad::Vec3 eye{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
    const Mat4 vp = mat4_mul(perspective_gl(0.62f, 1.0f, 0.5f, 20.0f),
                             look_at_gl(eye * 5.1, tcad::Vec3{0, 0, 0}, tcad::Vec3{0, 0, 1}));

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
            auto sp = project_3d(v, vp.m, width(), height());
            if (sp) { f.poly << *sp; c += *sp; }
        }
        if (f.poly.size() == 4) { f.center = c / 4.0; visible_.push_back(f); }
    }
    std::sort(visible_.begin(), visible_.end(), [](const auto& a, const auto& b) { return a.dot < b.dot; });

    QFont font = p.font(); font.setBold(true); font.setPixelSize(9); p.setFont(font);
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

void ViewCubeWidget::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    dragging_ = true; moved_ = false; last_ = e->pos();
    setCursor(Qt::ClosedHandCursor);
}

void ViewCubeWidget::mouseMoveEvent(QMouseEvent* e) {
    if (!dragging_) return;
    const QPoint d = e->pos() - last_;
    if (d.manhattanLength() > 3) moved_ = true;
    if (moved_) {
        last_ = e->pos();
        if (on_drag) on_drag(-d.x() * 0.015, d.y() * 0.015);
    }
}

void ViewCubeWidget::mouseReleaseEvent(QMouseEvent* e) {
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

// ---------------------------------------------------------------------------
// ViewportOverlay
// ---------------------------------------------------------------------------
ViewportOverlay::ViewportOverlay(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
}

void ViewportOverlay::paintEvent(QPaintEvent*) {
    if (!draw_fn) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    draw_fn(p);
}

// ---------------------------------------------------------------------------
// CadViewportWidget
// ---------------------------------------------------------------------------
CadViewportWidget::CadViewportWidget(QWidget* parent) : QOpenGLWidget(parent) {
    setObjectName("cadViewport");
    setAccessibleName("3D Viewport");
    setMouseTracking(true);
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    setFocusPolicy(Qt::StrongFocus);
    setProperty("loupeActive", false);
    clock_.start();
    overlay_ = new ViewportOverlay(this);
    overlay_->draw_fn = [this](QPainter& p) { paint_2d_overlay(p); };
    loupe_timer_.setSingleShot(true);
    connect(&loupe_timer_, &QTimer::timeout, this, [this]() {
        if (touch_single_active_ && !touch_moved_ && !sketch_mode) {
            activate_loupe_at(touch_single_start_);
        }
    });
}

CadViewportWidget::~CadViewportWidget() = default;

void CadViewportWidget::set_mesh(const ViewportMesh& mesh, bool fit_camera) {
    mesh_ = mesh;
    if (fit_camera) fit_to_bounds();
    mesh_dirty_ = true;
    update();
    if (overlay_) overlay_->update();
}

void CadViewportWidget::set_free_canvas_rect(const QRect& free_rect) {
    const bool size_changed = (free_rect_.size() != free_rect.size());
    if (free_rect_ == free_rect) return;
    free_rect_ = free_rect;
    if (size_changed) {
        if (sketch_mode && use_sketch_camera) {
            fit_sketch_to_free_rect();
        } else if (mesh_.has_shape) {
            fit_to_bounds();
        }
    }
    update();
    if (overlay_) overlay_->update();
}

void CadViewportWidget::fit_to_bounds() {
    const int lw = std::max(1, width()), lh = std::max(1, height());
    const double aspect = static_cast<double>(lw) / static_cast<double>(lh);
    const double fw_frac = (free_rect_.isValid() && free_rect_.width() > 60)
        ? std::clamp(static_cast<double>(free_rect_.width()) / lw, 0.30, 1.0) : 0.92;
    const double fh_frac = (free_rect_.isValid() && free_rect_.height() > 60)
        ? std::clamp(static_cast<double>(free_rect_.height()) / lh, 0.30, 1.0) : 0.85;
    const double scale_ratio = std::min(fw_frac, fh_frac);
    const double eff_fov = (scale_ratio < 0.92 && scale_ratio > 0.30)
        ? std::clamp(0.75 / std::sqrt(scale_ratio), 0.75, 1.12) : 0.75;
    const double tan_half_y = std::tan(0.5 * eff_fov) * fh_frac;
    const double tan_half_x = std::tan(0.5 * eff_fov) * aspect * fw_frac;
    const double limiting_tan = std::max(0.08, std::min(tan_half_x, tan_half_y));

    if (mesh_.has_shape) {
        target = mesh_.bbox_center;
        // Account for both horizontal (portrait 390x844!) and vertical free-rect FOV (R7)
        const double r = std::max(12.0, mesh_.bbox_radius);
        dist = std::clamp((r * 1.08) / limiting_tan + r * 0.15, 42.0, 680.0);
    } else {
        target = {30.0, 20.0, 0.0};
        dist = std::clamp(58.0 / limiting_tan, 80.0, 420.0);
    }
    update();
    if (overlay_) overlay_->update();
    if (on_camera_changed) on_camera_changed();
}

void CadViewportWidget::fit_sketch_to_free_rect() {
    double min_u = 0.0, max_u = std::max(40.0, sketch_plane.u_span);
    double min_v = 0.0, max_v = std::max(30.0, sketch_plane.v_span);
    if (sketch_data && !sketch_data->points.empty()) {
        bool has_face_span = (sketch_plane.u_span > 1.0 && sketch_plane.v_span > 1.0 &&
                              sketch_data->plane_mode == "Face");
        if (!has_face_span) {
            min_u = 1e9; max_u = -1e9; min_v = 1e9; max_v = -1e9;
        }
        std::unordered_map<std::uint32_t, tcad::Vec2> pmap;
        for (const auto& pt : sketch_data->points) {
            pmap[pt.id] = {pt.x, pt.y};
            min_u = std::min(min_u, pt.x); max_u = std::max(max_u, pt.x);
            min_v = std::min(min_v, pt.y); max_v = std::max(max_v, pt.y);
        }
        for (const auto& e : sketch_data->entities) {
            if ((e.kind == "Circle" || e.kind == "Arc") && pmap.count(e.p0)) {
                const auto c = pmap[e.p0];
                min_u = std::min(min_u, c.x - e.radius); max_u = std::max(max_u, c.x + e.radius);
                min_v = std::min(min_v, c.y - e.radius); max_v = std::max(max_v, c.y + e.radius);
            } else if (e.kind == "Slot" && pmap.count(e.p0) && pmap.count(e.p1)) {
                for (auto pid : {e.p0, e.p1}) {
                    const auto c = pmap[pid];
                    min_u = std::min(min_u, c.x - e.radius); max_u = std::max(max_u, c.x + e.radius);
                    min_v = std::min(min_v, c.y - e.radius); max_v = std::max(max_v, c.y + e.radius);
                }
            }
        }
    }
    const double span_u = std::max(24.0, max_u - min_u);
    const double span_v = std::max(18.0, max_v - min_v);
    const double cu = 0.5 * (min_u + max_u);
    const double cv = 0.5 * (min_v + max_v);
    target = sketch_to_world({cu, cv}, 0.0);

    const int lw = std::max(1, width()), lh = std::max(1, height());
    const double aspect = static_cast<double>(lw) / static_cast<double>(lh);
    const double fw_frac = (free_rect_.isValid() && free_rect_.width() > 60)
        ? std::clamp(static_cast<double>(free_rect_.width()) / lw, 0.30, 1.0) : 0.90;
    const double fh_frac = (free_rect_.isValid() && free_rect_.height() > 60)
        ? std::clamp(static_cast<double>(free_rect_.height()) / lh, 0.25, 1.0) : 0.72;
    const double scale_ratio = std::min(fw_frac, fh_frac);
    const double eff_fov = (scale_ratio < 0.92 && scale_ratio > 0.30)
        ? std::clamp(0.75 / std::sqrt(scale_ratio), 0.75, 1.12) : 0.75;
    const double tan_half_y = std::tan(0.5 * eff_fov) * fh_frac;
    const double tan_half_x = std::tan(0.5 * eff_fov) * aspect * fw_frac;

    double dist_u = (0.5 * span_u * 1.32) / std::max(0.08, tan_half_x);
    double dist_v = (0.5 * span_v * 1.32) / std::max(0.08, tan_half_y);
    double best_dist = std::max(dist_u, dist_v);

    // Also ensure any existing 3D solid fits strictly inside free_rect_ (fixes R8 at 740x360!)
    if (mesh_.has_shape) {
        const tcad::Vec3 center3d = target;
        for (int ix = 0; ix < 2; ++ix) for (int iy = 0; iy < 2; ++iy) for (int iz = 0; iz < 2; ++iz) {
            const tcad::Vec3 corner{
                ix ? mesh_.bbox_max.x : mesh_.bbox_min.x,
                iy ? mesh_.bbox_max.y : mesh_.bbox_min.y,
                iz ? mesh_.bbox_max.z : mesh_.bbox_min.z
            };
            const tcad::Vec3 rel = corner - center3d;
            const double du = std::fabs(rel.dot(sketch_plane.u));
            const double dv = std::fabs(rel.dot(sketch_plane.v));
            const double dn = rel.dot(sketch_plane.normal);
            best_dist = std::max(best_dist, (du * 1.18) / std::max(0.08, tan_half_x) + std::max(0.0, dn));
            best_dist = std::max(best_dist, (dv * 1.18) / std::max(0.08, tan_half_y) + std::max(0.0, dn));
        }
    }
    dist = std::clamp(best_dist, 35.0, 680.0);
    update();
    if (overlay_) overlay_->update();
}

void CadViewportWidget::reset_sketch_interaction() {
    sketch_drawing_anchor = false;
    sketch_has_mid_anchor = false;
    sketch_hover_valid = false;
    sketch_hover_snapped = false;
    sketch_drag_candidate_ = false;
    sketch_dragging_ = false;
    sketch_tap_consumed_ = false;
    sketch_select_dragging_ = false;
    pen_ink_stroke_.clear();
    if (overlay_) overlay_->update();
}

void CadViewportWidget::activate_loupe_at(QPointF pt) {
    loupe_active_ = true;
    loupe_touch_px_ = pt;
    if (gl_ready_) loupe_snapshot_ = grabFramebuffer();
    setProperty("loupeActive", true);
    if (overlay_) overlay_->update();
}

void CadViewportWidget::deactivate_loupe() {
    loupe_timer_.stop();
    if (!loupe_active_) return;
    loupe_active_ = false;
    loupe_snapshot_ = QImage();
    setProperty("loupeActive", false);
    if (overlay_) overlay_->update();
}

void CadViewportWidget::add_ripple(QPointF pt, QColor col) {
    ripples_.push_back({pt, clock_.elapsed(), col});
    if (overlay_) overlay_->update();
}

void CadViewportWidget::pan_pixels(double dx, double dy) {
    const double scale = dist * 0.0018;
    const double rx = -std::sin(yaw), ry = std::cos(yaw);
    const double ux = -std::sin(pitch) * std::cos(yaw), uy = -std::sin(pitch) * std::sin(yaw), uz = std::cos(pitch);
    target.x += (-dx * rx + dy * ux) * scale;
    target.y += (-dx * ry + dy * uy) * scale;
    target.z += (dy * uz) * scale;
}

tcad::Vec3 CadViewportWidget::compute_eye() const {
    if (sketch_mode && use_sketch_camera) {
        return target + sketch_plane.normal * dist;
    }
    return {
        target.x + dist * std::cos(pitch) * std::cos(yaw),
        target.y + dist * std::cos(pitch) * std::sin(yaw),
        target.z + dist * std::sin(pitch)
    };
}

CadViewportWidget::Mat4f CadViewportWidget::compute_vp(int dw, int dh) const {
    const tcad::Vec3 eye = compute_eye();
    tcad::Vec3 up{0.0, 0.0, 1.0};
    if (sketch_mode && use_sketch_camera) {
        // Guaranteed right-handed screen basis (+X right, +Y up) on ALL planar faces including +/-Z & chamfers (R2 & K2)!
        up = sketch_plane.v;
    } else if (std::fabs(roll) > 1e-4) {
        const tcad::Vec3 fwd = (target - eye).norm();
        const double c = std::cos(roll), s = std::sin(roll);
        const tcad::Vec3 kxu = fwd.cross(up);
        const double kdu = fwd.dot(up);
        up = (up * c + kxu * s + fwd * (kdu * (1.0 - c))).norm();
    }

    // Off-axis NDC framing shift so the 3D part refits cleanly inside the unobstructed free area (E4 / J11)
    float shift_x = 0.0f, shift_y = 0.0f;
    float eff_fov = 0.75f;
    const int lw = std::max(1, width()), lh = std::max(1, height());
    if (free_rect_.isValid() && free_rect_.width() > 60 && free_rect_.height() > 60) {
        const float free_cx = static_cast<float>(free_rect_.center().x());
        const float free_cy = static_cast<float>(free_rect_.center().y());
        shift_x = 2.0f * (free_cx - 0.5f * lw) / static_cast<float>(lw);
        shift_y = -2.0f * (free_cy - 0.5f * lh) / static_cast<float>(lh);
        const float scale_ratio = std::min(static_cast<float>(free_rect_.width()) / lw,
                                           static_cast<float>(free_rect_.height()) / lh);
        if (scale_ratio < 0.92f && scale_ratio > 0.35f) {
            eff_fov = std::clamp(0.75f / std::sqrt(scale_ratio), 0.75f, 1.12f);
        }
    }

    const Mat4 vp = mat4_mul(
        perspective_gl(eff_fov, static_cast<float>(dw) / std::max(1, dh), 0.5f, 1600.0f, shift_x, shift_y),
        look_at_gl(eye, target, up)
    );
    Mat4f out{};
    std::copy(std::begin(vp.m), std::end(vp.m), std::begin(out.m));
    return out;
}

std::optional<QPoint> CadViewportWidget::project_world_point(const tcad::Vec3& p) const {
    const int w = std::max(1, width()), h = std::max(1, height());
    const Mat4f vp = compute_vp(w, h);
    auto pt = project_3d(p, vp.m, w, h);
    if (!pt) return std::nullopt;
    return QPoint(static_cast<int>(std::round(pt->x())), static_cast<int>(std::round(pt->y())));
}

tcad::Vec3 CadViewportWidget::sketch_to_world(const tcad::Vec2& uv, double lift) const {
    return sketch_plane.origin + sketch_plane.u * uv.x + sketch_plane.v * uv.y + sketch_plane.normal * lift;
}

std::optional<QPoint> CadViewportWidget::project_sketch_point(const tcad::Vec2& uv) const {
    return project_world_point(sketch_to_world(uv, 0.1));
}

std::optional<tcad::Vec2> CadViewportWidget::unproject_to_sketch_plane(const QPoint& pos) const {
    const int w = std::max(1, width()), h = std::max(1, height());
    const Mat4f vp = compute_vp(w, h);
    float inv[16];
    if (!invert_mat4(vp.m, inv)) return std::nullopt;
    const float nx = 2.0f * static_cast<float>(pos.x()) / static_cast<float>(w) - 1.0f;
    const float ny = 1.0f - 2.0f * static_cast<float>(pos.y()) / static_cast<float>(h);
    auto unproj = [&](float nz) -> tcad::Vec3 {
        const float x = inv[0]*nx + inv[4]*ny + inv[8]*nz + inv[12];
        const float y = inv[1]*nx + inv[5]*ny + inv[9]*nz + inv[13];
        const float z = inv[2]*nx + inv[6]*ny + inv[10]*nz + inv[14];
        const float ww = inv[3]*nx + inv[7]*ny + inv[11]*nz + inv[15];
        return {x / ww, y / ww, z / ww};
    };
    const tcad::Vec3 p0 = unproj(-1.0f), p1 = unproj(1.0f);
    const tcad::Vec3 ray = p1 - p0;
    const double denom = ray.dot(sketch_plane.normal);
    if (std::fabs(denom) < 1e-6) return std::nullopt;
    const double t = (sketch_plane.origin - p0).dot(sketch_plane.normal) / denom;
    const tcad::Vec3 hit = p0 + ray * t;
    const tcad::Vec3 rel = hit - sketch_plane.origin;
    return tcad::Vec2{rel.dot(sketch_plane.u), rel.dot(sketch_plane.v)};
}

bool CadViewportWidget::find_snap_point(const tcad::Vec2& raw_uv, tcad::Vec2& out_uv) const {
    if (!sketch_data) return false;
    const auto raw_px = project_sketch_point(raw_uv);
    double best_score = 1e9;
    bool found = false;
    for (const auto& pt : sketch_data->points) {
        const double d_mm = std::hypot(pt.x - raw_uv.x, pt.y - raw_uv.y);
        double d_px = 1e9;
        if (raw_px) {
            if (auto p_px = project_sketch_point({pt.x, pt.y})) {
                d_px = QLineF(*raw_px, *p_px).length();
            }
        }
        if (d_mm <= 2.5 || d_px <= 16.0) {
            const double score = std::min(d_mm, d_px * 0.15);
            if (score < best_score) {
                best_score = score;
                out_uv = {pt.x, pt.y};
                found = true;
            }
        }
    }
    return found;
}

tcad::Vec2 CadViewportWidget::snap_or_grid(const tcad::Vec2& raw_uv) const {
    tcad::Vec2 snapped = raw_uv;
    if (!find_snap_point(raw_uv, snapped)) {
        snapped.x = std::round(raw_uv.x * 2.0) / 2.0;
        snapped.y = std::round(raw_uv.y * 2.0) / 2.0;
    }
    return snapped;
}

void CadViewportWidget::handle_sketch_pointer_press(const QPoint& pos) {
    auto uv_opt = unproject_to_sketch_plane(pos);
    if (!uv_opt) return;
    const tcad::Vec2 snapped = snap_or_grid(*uv_opt);
    sketch_hover_valid = true;
    sketch_hover_snapped = find_snap_point(*uv_opt, sketch_snap_uv);
    sketch_hover_uv = snapped;

    if (sketch_tool == SketchToolKind::Select) {
        for (const auto& dp : sketch_dim_pills) {
            if (dp.rect_px.contains(QPointF(pos))) {
                if (on_sketch_dim_tap) on_sketch_dim_tap(dp.constraint_id);
                if (overlay_) overlay_->update();
                return;
            }
        }
        for (const auto& mk : sketch_con_marks) {
            if (mk.rect_px.contains(QPointF(pos))) {
                if (on_sketch_con_mark_tap) on_sketch_con_mark_tap(mk);
                if (overlay_) overlay_->update();
                return;
            }
        }
        sketch_press_px_ = pos;
        sketch_select_dragging_ = true;
        if (on_sketch_click) on_sketch_click(*uv_opt);
        if (overlay_) overlay_->update();
        return;
    }
    if (sketch_tool == SketchToolKind::Trim || sketch_tool == SketchToolKind::DeleteEnt ||
        sketch_tool == SketchToolKind::Dim || sketch_tool == SketchToolKind::Arc) {
        if (on_sketch_click) on_sketch_click(sketch_tool == SketchToolKind::Arc ? snapped : *uv_opt);
        if (overlay_) overlay_->update();
        return;
    }

    // For Line, Rect, Circle, Slot: support BOTH press-drag-release (R4/R5) AND tap-tap!
    if (sketch_drawing_anchor) {
        // Second tap in tap-tap mode -> commit immediately and suppress release
        sketch_tap_consumed_ = true;
        sketch_drag_candidate_ = false;
        sketch_dragging_ = false;
        if (on_sketch_click) on_sketch_click(snapped);
    } else {
        sketch_press_px_ = pos;
        sketch_drag_candidate_ = true;
        sketch_dragging_ = false;
        sketch_tap_consumed_ = false;
        sketch_drawing_anchor = true;
        sketch_anchor_uv = snapped;
    }
    if (overlay_) overlay_->update();
}

void CadViewportWidget::handle_sketch_pointer_move(const QPoint& pos) {
    auto uv_opt = unproject_to_sketch_plane(pos);
    if (!uv_opt) return;
    sketch_hover_valid = true;
    sketch_hover_snapped = find_snap_point(*uv_opt, sketch_snap_uv);
    sketch_hover_uv = sketch_hover_snapped ? sketch_snap_uv : *uv_opt;

    if (sketch_select_dragging_ && (pos - sketch_press_px_).manhattanLength() > 4) {
        if (on_sketch_live_drag) on_sketch_live_drag(*uv_opt, false);
    } else if (sketch_drag_candidate_ && (pos - sketch_press_px_).manhattanLength() > 6) {
        sketch_dragging_ = true;
    }
    if (overlay_) overlay_->update();
}

void CadViewportWidget::handle_sketch_pointer_release(const QPoint& pos) {
    if (sketch_select_dragging_) {
        sketch_select_dragging_ = false;
        if (auto uv_opt = unproject_to_sketch_plane(pos)) {
            if ((pos - sketch_press_px_).manhattanLength() > 4 && on_sketch_live_drag) {
                on_sketch_live_drag(*uv_opt, true);
            }
        }
        if (overlay_) overlay_->update();
        return;
    }
    if (sketch_tap_consumed_) {
        sketch_tap_consumed_ = false;
        return;
    }
    auto uv_opt = unproject_to_sketch_plane(pos);
    if (sketch_dragging_ && uv_opt) {
        const tcad::Vec2 final_uv = snap_or_grid(*uv_opt);
        const tcad::Vec2 start_uv = sketch_anchor_uv;
        sketch_dragging_ = false;
        sketch_drag_candidate_ = false;
        sketch_drawing_anchor = false; // No stray preview after drag-release (R4)!
        if (on_sketch_drag_commit) on_sketch_drag_commit(start_uv, final_uv);
    } else if (sketch_drag_candidate_) {
        // Short tap -> enter tap-tap mode (first anchor stays active for second tap)
        sketch_drag_candidate_ = false;
        if (on_sketch_click) on_sketch_click(sketch_anchor_uv);
    }
    if (overlay_) overlay_->update();
}

std::uint32_t CadViewportWidget::run_gpu_pick_at(int px_logical, int py_logical) {
    if (!gl_ready_ || index_count_ == 0) return 0;
    makeCurrent();
    upload_if_dirty();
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

    // Pass 1: Faces (TopologyKind::Face = 4) with polygon offset so visible edges win
    // without occluded back edges ever bleeding through the solid at far distances!
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 1.0f);
    glBindVertexArray(mesh_vao_);
    glDrawElements(GL_TRIANGLES, index_count_, GL_UNSIGNED_INT, nullptr);
    glDisable(GL_POLYGON_OFFSET_FILL);

    // Pass 2: Topological B-Rep Edges (TopologyKind::Edge = 2); NO fake midpoint vertices (fixes E6!)
    if (edge_vert_count_ > 0) {
        glLineWidth(2.0f);
        glBindVertexArray(edge_vao_);
        glDrawArrays(GL_LINES, 0, edge_vert_count_);
        glLineWidth(1.0f);
    }
    glFinish();

    constexpr int kPatch = 19;
    const int sx = static_cast<int>(std::round(px_logical * dpr));
    const int sy = dh - 1 - static_cast<int>(std::round(py_logical * dpr));
    const int rx = std::clamp(sx - kPatch / 2, 0, std::max(0, dw - kPatch));
    const int ry = std::clamp(sy - kPatch / 2, 0, std::max(0, dh - kPatch));
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    std::vector<std::uint32_t> patch(kPatch * kPatch, 0);
    glReadPixels(rx, ry, kPatch, kPatch, GL_RED_INTEGER, GL_UNSIGNED_INT, patch.data());
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    doneCurrent();

    // Resolve center-weighted: if an edge is within 2 px of tap center, pick edge; otherwise pick face at center!
    const float half = 0.5f * static_cast<float>(kPatch - 1);
    std::uint32_t best_edge = 0; float best_edge_d2 = 4.0f * static_cast<float>(dpr * dpr);
    std::uint32_t best_face = 0; float best_face_d2 = 1e9f;
    for (int y = 0; y < kPatch; ++y) {
        for (int x = 0; x < kPatch; ++x) {
            const std::uint32_t raw = patch[static_cast<std::size_t>(y * kPatch + x)];
            if (raw == 0) continue;
            const float dx = static_cast<float>(x) - half;
            const float dy = static_cast<float>(y) - half;
            const float d2 = dx * dx + dy * dy;
            const std::uint32_t kind = raw >> 28;
            if (kind == 2u && d2 <= best_edge_d2) {
                best_edge = raw; best_edge_d2 = d2;
            } else if (kind == 4u && d2 < best_face_d2) {
                best_face = raw; best_face_d2 = d2;
            }
        }
    }
    return best_edge ? best_edge : best_face;
}

bool CadViewportWidget::event(QEvent* ev) {
    if (ev->type() == QEvent::NativeGesture) {
        auto* ng = static_cast<QNativeGestureEvent*>(ev);
        if (ng->gestureType() == Qt::ZoomNativeGesture) {
            dist = std::clamp(dist * (1.0 - ng->value()), 20.0, 520.0);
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
        // R10 palm rejection: ignore all touch/palm events while pen is down or within 250ms of pen lift
        if (pen_down_ || (clock_.elapsed() - last_pen_ms_ < 250)) {
            ev->accept();
            return true;
        }
        auto* te = static_cast<QTouchEvent*>(ev);
        std::vector<QPointF> valid;
        std::vector<QPointF> all_pts;
        for (const auto& pt : te->points()) {
            const QSizeF ell = pt.ellipseDiameters();
            if (ell.width() > 38.0 || ell.height() > 38.0) continue; // palm rejection
            QPointF p = pt.position();
            if (p.isNull() && !pt.scenePosition().isNull()) p = pt.scenePosition();
            all_pts.push_back(p);
            if (pt.state() != QEventPoint::State::Released) valid.push_back(p);
        }
        if (ev->type() == QEvent::TouchBegin) {
            if (on_outside_tap) on_outside_tap();
            touch_peak_ = static_cast<int>(valid.size());
            touch_start_ms_ = clock_.elapsed();
            touch_moved_ = false;
            touch_last_pts_ = valid;
            if (valid.size() == 1) {
                touch_single_active_ = true;
                touch_single_start_ = valid[0];
                touch_single_last_ = valid[0];
                if (sketch_mode) {
                    handle_sketch_pointer_press(valid[0].toPoint());
                } else {
                    loupe_timer_.start(280);
                }
                ev->accept();
                return true;
            }
            touch_single_active_ = false;
            deactivate_loupe();
            if (valid.size() == 2) {
                touch_dist0_ = QLineF(valid[0], valid[1]).length();
                touch_mid0_ = 0.5 * (valid[0] + valid[1]);
                touch_angle0_ = std::atan2(valid[1].y() - valid[0].y(), valid[1].x() - valid[0].x());
                ev->accept();
                return true;
            }
            ev->accept();
            return true;
        } else if (ev->type() == QEvent::TouchUpdate) {
            touch_peak_ = std::max(touch_peak_, static_cast<int>(valid.size()));
            if (!valid.empty()) touch_last_pts_ = valid;
            if (valid.size() >= 2) {
                touch_single_active_ = false;
                deactivate_loupe();
            }
            if (valid.size() == 1 && touch_single_active_) {
                const QPointF cur = valid[0];
                if (QLineF(cur, touch_single_start_).length() > 8.0) {
                    touch_moved_ = true;
                    loupe_timer_.stop();
                }
                if (loupe_active_) {
                    loupe_touch_px_ = cur;
                    if (overlay_) overlay_->update();
                } else if (sketch_mode) {
                    handle_sketch_pointer_move(cur.toPoint());
                } else if (touch_moved_) {
                    const QPointF d = cur - touch_single_last_;
                    yaw -= d.x() * 0.008;
                    pitch = std::clamp(pitch + d.y() * 0.008, -1.48, 1.48);
                    update();
                    if (on_camera_changed) on_camera_changed();
                }
                touch_single_last_ = cur;
                ev->accept();
                return true;
            }
            if (valid.size() == 2) {
                const double d = QLineF(valid[0], valid[1]).length();
                const QPointF mid = 0.5 * (valid[0] + valid[1]);
                const double ang = std::atan2(valid[1].y() - valid[0].y(), valid[1].x() - valid[0].x());
                double dang = ang - touch_angle0_;
                if (dang > kPi) dang -= 2.0 * kPi;
                if (dang < -kPi) dang += 2.0 * kPi;
                if (QLineF(mid, touch_mid0_).length() > 8.0 || std::fabs(d - touch_dist0_) > 8.0 || std::fabs(dang) > 0.06) touch_moved_ = true;
                if (touch_dist0_ > 10.0 && d > 10.0) dist = std::clamp(dist * (touch_dist0_ / d), 20.0, 520.0);
                if (std::fabs(dang) < 0.35) roll += dang;
                pan_pixels(mid.x() - touch_mid0_.x(), mid.y() - touch_mid0_.y());
                touch_dist0_ = d; touch_mid0_ = mid; touch_angle0_ = ang;
                update();
                if (on_camera_changed) on_camera_changed();
                ev->accept();
                return true;
            }
        } else if (ev->type() == QEvent::TouchEnd || ev->type() == QEvent::TouchCancel) {
            dragging_ = false;
            dragging_handle_ = false;
            loupe_timer_.stop();
            const bool was_loupe = loupe_active_;
            const QPointF end_pt = !all_pts.empty() ? all_pts[0] : touch_single_last_;
            deactivate_loupe();
            if (touch_peak_ >= 2) {
                touch_single_active_ = false;
                if (!touch_moved_ && (clock_.elapsed() - touch_start_ms_) < 380) {
                    if (on_multi_finger_tap) on_multi_finger_tap(touch_peak_);
                }
                touch_peak_ = 0;
                ev->accept();
                return true;
            }
            if (touch_single_active_) {
                touch_single_active_ = false;
                if (sketch_mode) {
                    handle_sketch_pointer_release(end_pt.toPoint());
                } else if (was_loupe || !touch_moved_) {
                    const std::uint32_t pid = run_gpu_pick_at(static_cast<int>(std::round(end_pt.x())),
                                                              static_cast<int>(std::round(end_pt.y())));
                    add_ripple(end_pt, pid ? QColor("#0c7a6b") : QColor("#5b6e82"));
                    if (on_pick) on_pick(pid, end_pt, false);
                    update();
                }
            }
            touch_peak_ = 0;
            ev->accept();
            return true;
        }
    }
    return QOpenGLWidget::event(ev);
}

void CadViewportWidget::resizeEvent(QResizeEvent* e) {
    QOpenGLWidget::resizeEvent(e);
    if (overlay_) overlay_->setGeometry(rect());
    if (on_resized) on_resized();
}

void CadViewportWidget::focusOutEvent(QFocusEvent* e) {
    dragging_ = false;
    dragging_handle_ = false;
    panning_mouse_ = false;
    QOpenGLWidget::focusOutEvent(e);
}

void CadViewportWidget::initializeGL() {
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) throw std::runtime_error("GLEW init failed");
    while (glGetError() != GL_NO_ERROR) {}
    prog_pbr_         = link_program(kPbrVert, kPbrFrag);
    prog_grid_        = link_program(kGridVert, kGridFrag);
    prog_edge_ribbon_ = link_program(kEdgeRibbonVert, kEdgeRibbonFrag);
    prog_pick_        = link_program(kPickVert, kPickFrag);
    prog_ssao_        = link_program(kSsaoVert, kSsaoFrag);
    glGenVertexArrays(1, &ssao_vao_);

    const float quad_pts[12] = {-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, -1.f, 1.f, 1.f, -1.f, 1.f};
    glGenVertexArrays(1, &grid_vao_); glGenBuffers(1, &grid_vbo_);
    glBindVertexArray(grid_vao_); glBindBuffer(GL_ARRAY_BUFFER, grid_vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad_pts), quad_pts, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);

    glGenVertexArrays(1, &mesh_vao_); glGenBuffers(1, &mesh_vbo_); glGenBuffers(1, &mesh_ebo_);
    glGenVertexArrays(1, &edge_vao_); glGenBuffers(1, &edge_vbo_);
    glGenVertexArrays(1, &edge_ribbon_vao_); glGenBuffers(1, &edge_ribbon_vbo_);
    gl_ready_ = true;
    upload_if_dirty();
}

void CadViewportWidget::paintGL() {
    if (!gl_ready_) return;
    upload_if_dirty();
    const double dpr = devicePixelRatioF();
    const int dw = std::max(1, static_cast<int>(std::round(width() * dpr)));
    const int dh = std::max(1, static_cast<int>(std::round(height() * dpr)));
    ensure_ssao_fbo(dw, dh);

    glBindFramebuffer(GL_FRAMEBUFFER, (msaa_samples_ > 1 && ssao_msaa_fbo_) ? ssao_msaa_fbo_ : ssao_fbo_);
    if (msaa_samples_ > 1) glEnable(GL_MULTISAMPLE);
    glViewport(0, 0, dw, dh);
    glDepthMask(GL_TRUE);
    glClearColor(dark_theme ? 0.07f : 0.94f, dark_theme ? 0.09f : 0.95f, dark_theme ? 0.12f : 0.97f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);

    const tcad::Vec3 eye = compute_eye();
    const Mat4f vp = compute_vp(dw, dh);

    GLuint sel_arr[32]{};
    const int sel_cnt = std::min<int>(32, static_cast<int>(selected_pick_ids.size()));
    for (int i = 0; i < sel_cnt; ++i) sel_arr[i] = selected_pick_ids[static_cast<std::size_t>(i)];

    if (index_count_ > 0) {
        glDisable(GL_BLEND);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.0f, 1.0f);
        glUseProgram(prog_pbr_);
        glUniformMatrix4fv(glGetUniformLocation(prog_pbr_, "uViewProj"), 1, GL_FALSE, vp.m);
        glUniform3f(glGetUniformLocation(prog_pbr_, "uEyePos"), static_cast<float>(eye.x), static_cast<float>(eye.y), static_cast<float>(eye.z));
        glUniform1uiv(glGetUniformLocation(prog_pbr_, "uSelectedIds"), 32, sel_arr);
        glUniform1i(glGetUniformLocation(prog_pbr_, "uSelectedCount"), sel_cnt);
        glUniform1ui(glGetUniformLocation(prog_pbr_, "uHoveredPickId"), hovered_pick_id);
        glUniform1ui(glGetUniformLocation(prog_pbr_, "uFailingPickId"), failing_pick_id);
        glUniform1f(glGetUniformLocation(prog_pbr_, "uDark"), dark_theme ? 1.0f : 0.0f);
        if (section_enabled) glUniform4f(glGetUniformLocation(prog_pbr_, "uClipPlane"), 0.0f, 0.0f, 1.0f, static_cast<float>(-section_z));
        else glUniform4f(glGetUniformLocation(prog_pbr_, "uClipPlane"), 0.0f, 0.0f, 0.0f, 1.0f);
        glBindVertexArray(mesh_vao_);
        glDrawElements(GL_TRIANGLES, index_count_, GL_UNSIGNED_INT, nullptr);
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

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

    if (edge_ribbon_vert_count_ > 0) {
        glUseProgram(prog_edge_ribbon_);
        glUniformMatrix4fv(glGetUniformLocation(prog_edge_ribbon_, "uViewProj"), 1, GL_FALSE, vp.m);
        glUniform3f(glGetUniformLocation(prog_edge_ribbon_, "uEyePos"), static_cast<float>(eye.x), static_cast<float>(eye.y), static_cast<float>(eye.z));
        glUniform2f(glGetUniformLocation(prog_edge_ribbon_, "uViewport"), static_cast<float>(dw), static_cast<float>(dh));
        glUniform1f(glGetUniformLocation(prog_edge_ribbon_, "uLineWidthPx"), static_cast<float>(1.45 * dpr));
        if (section_enabled) glUniform4f(glGetUniformLocation(prog_edge_ribbon_, "uClipPlane"), 0.0f, 0.0f, 1.0f, static_cast<float>(-section_z));
        else glUniform4f(glGetUniformLocation(prog_edge_ribbon_, "uClipPlane"), 0.0f, 0.0f, 0.0f, 1.0f);
        glUniform1uiv(glGetUniformLocation(prog_edge_ribbon_, "uSelectedIds"), 32, sel_arr);
        glUniform1i(glGetUniformLocation(prog_edge_ribbon_, "uSelectedCount"), sel_cnt);
        glUniform1ui(glGetUniformLocation(prog_edge_ribbon_, "uHoveredPickId"), hovered_pick_id);
        glUniform1ui(glGetUniformLocation(prog_edge_ribbon_, "uFailingPickId"), failing_pick_id);
        glUniform4f(glGetUniformLocation(prog_edge_ribbon_, "uColor"),
                    dark_theme ? 0.88f : 0.09f, dark_theme ? 0.92f : 0.14f, dark_theme ? 0.96f : 0.22f, dark_theme ? 0.92f : 0.88f);
        glBindVertexArray(edge_ribbon_vao_);
        glDrawArrays(GL_TRIANGLES, 0, edge_ribbon_vert_count_);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);

    if (msaa_samples_ > 1 && ssao_msaa_fbo_) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, ssao_msaa_fbo_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, ssao_fbo_);
        glBlitFramebuffer(0, 0, dw, dh, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBlitFramebuffer(0, 0, dw, dh, 0, 0, dw, dh, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    }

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

void CadViewportWidget::mousePressEvent(QMouseEvent* e) {
    if (on_outside_tap) on_outside_tap();
    press_pos_ = e->pos();
    last_pos_ = e->pos();
    moved_ = false;
    if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && (e->modifiers() & Qt::AltModifier))) {
        panning_mouse_ = true;
        return;
    }
    if (e->button() == Qt::RightButton && sketch_mode) {
        reset_sketch_interaction();
        return;
    }
    if (e->button() != Qt::LeftButton) return;

    if (sketch_mode) {
        handle_sketch_pointer_press(e->pos());
        return;
    }

    // Check if user grabbed the face-anchored 3D Push/Pull handle tip (J5)
    if (handle.visible && QLineF(e->pos(), handle.tip_px).length() <= 24.0) {
        dragging_handle_ = true;
        handle_drag_accum_ = 0.0;
        return;
    }

    dragging_ = true;
}

void CadViewportWidget::mouseMoveEvent(QMouseEvent* e) {
    if (panning_mouse_) {
        const QPoint d = e->pos() - last_pos_;
        last_pos_ = e->pos();
        pan_pixels(d.x(), d.y());
        update();
        if (on_camera_changed) on_camera_changed();
        return;
    }
    if (sketch_mode) {
        handle_sketch_pointer_move(e->pos());
        return;
    }
    if (dragging_handle_) {
        const QPointF axis_px = handle.tip_px - handle.base_px;
        const double axis_len = std::max(8.0, QLineF(handle.base_px, handle.tip_px).length());
        const QPointF axis_dir = axis_px / axis_len;
        const QPointF delta_px = QPointF(e->pos() - last_pos_);
        last_pos_ = e->pos();
        // Project pointer drag strictly onto the chosen face's projected normal direction!
        const double proj_px = delta_px.x() * axis_dir.x() + delta_px.y() * axis_dir.y();
        const double mm_per_px = 16.0 / axis_len;
        const double d_mm = proj_px * mm_per_px;
        if (std::fabs(d_mm) > 1e-4) {
            handle_drag_accum_ += d_mm;
            if (on_handle_drag) on_handle_drag(handle_drag_accum_, false);
        }
        return;
    }
    if (!dragging_) {
        if (!sketch_mode && gl_ready_ && index_count_ > 0 && (clock_.elapsed() - last_hover_ms_ > 65)) {
            last_hover_ms_ = clock_.elapsed();
            const std::uint32_t hp = run_gpu_pick_at(e->pos().x(), e->pos().y());
            if (hp != hovered_pick_id) { hovered_pick_id = hp; update(); }
        }
        return;
    }
    const QPoint d = e->pos() - last_pos_;
    if ((e->pos() - press_pos_).manhattanLength() > 5) moved_ = true;
    if (moved_) {
        yaw -= d.x() * 0.008;
        pitch = std::clamp(pitch + d.y() * 0.008, -1.48, 1.48);
        last_pos_ = e->pos();
        update();
        if (on_camera_changed) on_camera_changed();
    }
}

void CadViewportWidget::mouseReleaseEvent(QMouseEvent* e) {
    if (panning_mouse_) { panning_mouse_ = false; return; }
    if (dragging_handle_) {
        dragging_handle_ = false;
        if (on_handle_drag) on_handle_drag(handle_drag_accum_, true);
        handle_drag_accum_ = 0.0;
        return;
    }
    if (sketch_mode && e->button() == Qt::LeftButton) {
        handle_sketch_pointer_release(e->pos());
        return;
    }
    const bool was_click = dragging_ && !moved_;
    dragging_ = false;
    moved_ = false;

    if (was_click && !sketch_mode && e->button() == Qt::LeftButton) {
        const qint64 now = clock_.elapsed();
        const bool is_dbl = (now - last_tap_ms_ < 300) && QLineF(e->pos(), last_tap_pos_).length() < 24.0;
        const std::uint32_t pid = run_gpu_pick_at(e->pos().x(), e->pos().y());
        add_ripple(e->pos(), pid ? QColor("#0c7a6b") : QColor("#5b6e82"));
        if (is_dbl && pid == 0) {
            last_tap_ms_ = 0;
            if (on_double_tap) on_double_tap(false);
            return;
        }
        last_tap_ms_ = now;
        last_tap_pos_ = e->pos();
        const bool shift = (e->modifiers() & Qt::ShiftModifier) != 0;
        if (on_pick) on_pick(pid, e->pos(), shift);
        update();
    }
}

void CadViewportWidget::tabletEvent(QTabletEvent* e) {
    const QPoint pos = e->position().toPoint();
    last_pen_ms_ = clock_.elapsed();
    if (e->type() == QEvent::TabletPress) {
        if (on_outside_tap) on_outside_tap();
        pen_down_ = true;
        pen_ink_stroke_.clear();
        if (sketch_mode) {
            pen_ink_stroke_.push_back({e->position(), std::clamp(static_cast<double>(e->pressure()), 0.1, 1.0)});
            handle_sketch_pointer_press(pos);
        } else {
            const std::uint32_t pid = run_gpu_pick_at(pos.x(), pos.y());
            add_ripple(e->position(), pid ? QColor("#0c7a6b") : QColor("#5b6e82"));
            if (on_pick) on_pick(pid, e->position(), false);
            update();
        }
        e->accept();
        return;
    }
    if (e->type() == QEvent::TabletMove) {
        if (sketch_mode) {
            if (pen_down_) {
                pen_ink_stroke_.push_back({e->position(), std::clamp(static_cast<double>(e->pressure()), 0.1, 1.0)});
            }
            handle_sketch_pointer_move(pos);
        }
        e->accept();
        return;
    }
    if (e->type() == QEvent::TabletRelease) {
        pen_down_ = false;
        if (sketch_mode) {
            handle_sketch_pointer_release(pos);
            pen_ink_stroke_.clear();
        }
        e->accept();
        return;
    }
    e->ignore();
}

void CadViewportWidget::wheelEvent(QWheelEvent* e) {
    dist = std::clamp(dist * (e->angleDelta().y() > 0 ? 0.9 : 1.1), 20.0, 520.0);
    update();
    if (on_camera_changed) on_camera_changed();
}

void CadViewportWidget::paint_2d_overlay(QPainter& p) {
    const int w = std::max(1, width()), h = std::max(1, height());
    const Mat4f vp = compute_vp(w, h);

    // 0. 3D Datum Planes (Part B: translucent teal planes with corner badge)
    if (!sketch_mode && !datum_planes.empty()) {
        for (const auto& dp : datum_planes) {
            const double hs = dp.half_size;
            const tcad::Vec3 corners[4] = {
                dp.origin - dp.u * hs - dp.v * hs,
                dp.origin + dp.u * hs - dp.v * hs,
                dp.origin + dp.u * hs + dp.v * hs,
                dp.origin - dp.u * hs + dp.v * hs,
            };
            QPolygonF poly;
            for (const auto& c : corners) {
                if (auto sp = project_3d(c, vp.m, w, h)) poly << *sp;
            }
            if (poly.size() == 4) {
                p.setBrush(QColor(12, 122, 107, 26));
                p.setPen(QPen(QColor("#0c7a6b"), 1.6, Qt::DashLine));
                p.drawPolygon(poly);
                p.setBrush(Qt::NoBrush);
                QFont df = p.font(); df.setPixelSize(12); df.setBold(true); p.setFont(df);
                p.setPen(QColor("#0c7a6b"));
                p.drawText(poly[2] + QPointF(-70, 16), dp.name);
            }
        }
    }

    // 0b. Live 3D Pattern / Mirror Preview Wireframes (teal = hits part, red = misses part!)
    if (!sketch_mode && !pattern_previews.empty()) {
        for (const auto& cp : pattern_previews) {
            const QColor col = cp.hits_part ? QColor("#0c7a6b") : QColor("#dc2626");
            p.setPen(QPen(col, 2.2, cp.hits_part ? Qt::DashLine : Qt::SolidLine));
            for (const auto& seg : cp.wire_segs) {
                auto a = project_3d({seg[0], seg[1], seg[2]}, vp.m, w, h);
                auto b = project_3d({seg[3], seg[4], seg[5]}, vp.m, w, h);
                if (a && b) p.drawLine(*a, *b);
            }
            if (auto c = project_3d({cp.center[0], cp.center[1], cp.center[2]}, vp.m, w, h)) {
                p.setBrush(col);
                p.setPen(QPen(Qt::white, 1.8));
                p.drawEllipse(*c, 5.5, 5.5);
                if (!cp.hits_part) {
                    QFont mf = p.font(); mf.setPixelSize(11); mf.setBold(true); p.setFont(mf);
                    const QRectF badge(c->x() - 26, c->y() - 24, 52, 18);
                    p.setBrush(QColor("#dc2626")); p.setPen(Qt::NoPen);
                    p.drawRoundedRect(badge, 6, 6);
                    p.setPen(Qt::white);
                    p.drawText(badge, Qt::AlignCenter, "Miss");
                }
            }
        }
    }

    // 1. Face-anchored 3D Push/Pull handle (sits on chosen face centroid, points along its outward normal: E7 & J5)
    if (handle.visible && !sketch_mode) {
        const auto a = project_3d(handle.base_world, vp.m, w, h);
        const auto b = project_3d(handle.base_world + handle.normal_world * 16.0, vp.m, w, h);
        if (a && b) {
            handle.base_px = *a;
            handle.tip_px = *b;
            const QColor accent("#0c7a6b");
            p.setPen(QPen(accent, 3.5));
            p.drawLine(*a, *b);
            p.setBrush(accent);
            p.setPen(QPen(Qt::white, 2.0));
            p.drawEllipse(*a, 5.0, 5.0);
            p.setBrush(dragging_handle_ ? QColor("#123a63") : accent);
            p.drawEllipse(*b, 15.0, 15.0);
            p.setPen(Qt::white);
            QFont f = p.font(); f.setBold(true); f.setPixelSize(13); p.setFont(f);
            p.drawText(QRectF(b->x() - 15, b->y() - 15, 30, 30), Qt::AlignCenter, "+");
        }
    }

    // 2. 3D Measure Witness Line Overlay (J8)
    if (measure_overlay.active && measure_overlay.has_points && !sketch_mode) {
        const auto pa = project_3d(measure_overlay.pt_a, vp.m, w, h);
        const auto pb = project_3d(measure_overlay.pt_b, vp.m, w, h);
        if (pa && pb) {
            p.setPen(QPen(QColor("#123a63"), 2.4, Qt::DashLine));
            p.drawLine(*pa, *pb);
            p.setBrush(QColor("#0c7a6b"));
            p.setPen(QPen(Qt::white, 2.0));
            p.drawEllipse(*pa, 5.5, 5.5);
            p.drawEllipse(*pb, 5.5, 5.5);
            const QPointF mid = 0.5 * (*pa + *pb);
            QFont mf("Consolas"); mf.setBold(true); mf.setPixelSize(13); p.setFont(mf);
            const QFontMetrics fm(mf);
            const int tw = std::max(100, fm.horizontalAdvance(measure_overlay.label) + 20);
            const QRectF mbox(mid.x() - tw * 0.5, mid.y() - 16.0, tw, 32.0);
            p.setBrush(QColor(18, 58, 99, 238));
            p.setPen(QPen(QColor("#0c7a6b"), 1.6));
            p.drawRoundedRect(mbox, 12.0, 12.0);
            p.setPen(Qt::white);
            p.drawText(mbox, Qt::AlignCenter, measure_overlay.label);
        }
    }

    // 3. Active 2D Sketch Entities + Open Gap Highlight + Endpoint Snap Ring + Dimension Pills + Constraint Marks
    sketch_dim_pills.clear();
    sketch_con_marks.clear();
    if (sketch_mode && sketch_data) {
        std::unordered_map<std::uint32_t, tcad::Vec2> pmap;
        for (const auto& pt : sketch_data->points) pmap[pt.id] = {pt.x, pt.y};

        const QColor line_col = (sketch_summary.status == tcad::ConstraintStatus::FullyConstrained)
            ? QColor("#0c7a6b")
            : ((sketch_summary.status == tcad::ConstraintStatus::UnderConstrained) ? QColor("#2563eb") : QColor("#dc2626"));

        auto sample_3pt_arc = [&](const tcad::Vec2& p0, const tcad::Vec2& pm, const tcad::Vec2& p1, QPainterPath& out_path) {
            const double ax = p0.x, ay = p0.y, bx = pm.x, by = pm.y, cx = p1.x, cy = p1.y;
            const double d = 2.0 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
            if (std::fabs(d) < 1e-6) {
                if (auto s0 = project_3d(sketch_to_world(p0, 0.2), vp.m, w, h)) {
                    out_path.moveTo(*s0);
                    if (auto sm = project_3d(sketch_to_world(pm, 0.2), vp.m, w, h)) out_path.lineTo(*sm);
                    if (auto s1 = project_3d(sketch_to_world(p1, 0.2), vp.m, w, h)) out_path.lineTo(*s1);
                }
                return;
            }
            const double a2 = ax * ax + ay * ay, b2 = bx * bx + by * by, c2 = cx * cx + cy * cy;
            const double ux = (a2 * (by - cy) + b2 * (cy - ay) + c2 * (ay - by)) / d;
            const double uy = (a2 * (cx - bx) + b2 * (ax - cx) + c2 * (bx - ax)) / d;
            const double r = std::hypot(ax - ux, ay - uy);
            double ang0 = std::atan2(ay - uy, ax - ux);
            double angm = std::atan2(by - uy, bx - ux);
            double ang1 = std::atan2(cy - uy, cx - ux);
            auto norm2pi = [](double a) { while (a < 0) a += 2.0 * kPi; while (a >= 2.0 * kPi) a -= 2.0 * kPi; return a; };
            const double ccw_m = norm2pi(angm - ang0);
            const double ccw_1 = norm2pi(ang1 - ang0);
            const double sweep = (ccw_m <= ccw_1) ? ccw_1 : -(2.0 * kPi - ccw_1);
            bool started = false;
            for (int k = 0; k <= 36; ++k) {
                const double ang = ang0 + sweep * (static_cast<double>(k) / 36.0);
                const tcad::Vec2 q{ux + r * std::cos(ang), uy + r * std::sin(ang)};
                if (auto sp = project_3d(sketch_to_world(q, 0.2), vp.m, w, h)) {
                    if (!started) { out_path.moveTo(*sp); started = true; } else out_path.lineTo(*sp);
                }
            }
        };

        for (const auto& e : sketch_data->entities) {
            const bool is_sel = (e.id == selected_sketch_ent_id) ||
                                (std::find(selected_sketch_ent_ids.begin(), selected_sketch_ent_ids.end(), e.id) != selected_sketch_ent_ids.end());
            const QColor col = is_sel ? QColor("#b86e18") : (e.construction ? QColor("#64748b") : line_col);
            p.setPen(QPen(col, is_sel ? 3.5 : (e.construction ? 2.0 : 2.6), e.construction ? Qt::DashDotLine : Qt::SolidLine));
            if (e.kind == "Line" && pmap.count(e.p0) && pmap.count(e.p1)) {
                auto a = project_3d(sketch_to_world(pmap[e.p0], 0.2), vp.m, w, h);
                auto b = project_3d(sketch_to_world(pmap[e.p1], 0.2), vp.m, w, h);
                if (a && b) p.drawLine(*a, *b);
            } else if (e.kind == "Arc" && pmap.count(e.p0) && pmap.count(e.p1) && pmap.count(e.p3)) {
                QPainterPath path;
                sample_3pt_arc(pmap[e.p0], pmap[e.p3], pmap[e.p1], path);
                p.setBrush(Qt::NoBrush);
                p.drawPath(path);
            } else if (e.kind == "Slot" && pmap.count(e.p0) && pmap.count(e.p1)) {
                const tcad::Vec2 c0 = pmap[e.p0], c1 = pmap[e.p1];
                const double dx = c1.x - c0.x, dy = c1.y - c0.y;
                const double L = std::hypot(dx, dy);
                const double base_ang = (L > 1e-6) ? std::atan2(dy, dx) : 0.0;
                const double r = std::max(0.5, e.radius);
                QPainterPath path;
                bool started = false;
                auto push_pt = [&](const tcad::Vec2& q) {
                    if (auto sp = project_3d(sketch_to_world(q, 0.2), vp.m, w, h)) {
                        if (!started) { path.moveTo(*sp); started = true; } else path.lineTo(*sp);
                    }
                };
                for (int k = 0; k <= 20; ++k) {
                    const double ang = base_ang - 0.5 * kPi + kPi * (static_cast<double>(k) / 20.0);
                    push_pt({c1.x + r * std::cos(ang), c1.y + r * std::sin(ang)});
                }
                for (int k = 0; k <= 20; ++k) {
                    const double ang = base_ang + 0.5 * kPi + kPi * (static_cast<double>(k) / 20.0);
                    push_pt({c0.x + r * std::cos(ang), c0.y + r * std::sin(ang)});
                }
                path.closeSubpath();
                QColor fill = col; fill.setAlpha(e.construction ? 12 : 30);
                p.setBrush(fill);
                p.drawPath(path);
                p.setBrush(Qt::NoBrush);
                if (auto sc0 = project_3d(sketch_to_world(c0, 0.25), vp.m, w, h)) {
                    if (auto sc1 = project_3d(sketch_to_world(c1, 0.25), vp.m, w, h)) {
                        p.setPen(QPen(QColor("#64748b"), 1.4, Qt::DashLine));
                        p.drawLine(*sc0, *sc1);
                    }
                }
            } else if (e.kind == "Rect" && pmap.count(e.p0) && pmap.count(e.p1) && pmap.count(e.p2) && pmap.count(e.p3)) {
                QPolygonF poly;
                const std::uint32_t ids[4] = {e.p0, e.p1, e.p2, e.p3};
                for (auto id : ids) {
                    if (auto sp = project_3d(sketch_to_world(pmap[id], 0.2), vp.m, w, h)) poly << *sp;
                }
                if (poly.size() == 4) {
                    QColor fill = col; fill.setAlpha(e.construction ? 10 : 30);
                    p.setBrush(fill);
                    p.drawPolygon(poly);
                    p.setBrush(Qt::NoBrush);
                }
            } else if (e.kind == "Circle" && pmap.count(e.p0)) {
                const tcad::Vec2 c = pmap[e.p0];
                QPainterPath path;
                bool started = false;
                for (int k = 0; k <= 48; ++k) {
                    const double ang = 2.0 * kPi * k / 48.0;
                    const tcad::Vec2 pt{c.x + e.radius * std::cos(ang), c.y + e.radius * std::sin(ang)};
                    if (auto sp = project_3d(sketch_to_world(pt, 0.2), vp.m, w, h)) {
                        if (!started) { path.moveTo(*sp); started = true; } else path.lineTo(*sp);
                    }
                }
                QColor fill = col; fill.setAlpha(e.construction ? 10 : 30);
                p.setBrush(fill);
                p.drawPath(path);
                p.setBrush(Qt::NoBrush);
                if (auto cp = project_3d(sketch_to_world(c, 0.25), vp.m, w, h)) {
                    p.drawLine(QPointF(cp->x() - 5, cp->y()), QPointF(cp->x() + 5, cp->y()));
                    p.drawLine(QPointF(cp->x(), cp->y() - 5), QPointF(cp->x(), cp->y() + 5));
                }
            }
        }

        // Draw tappable dimension pills for Distance / Radius / Diameter / Angle constraints
        {
            const double u_scale = unit_inches ? (1.0 / 25.4) : 1.0;
            const QString u_lbl = unit_inches ? "in" : "mm";
            const int u_prec = unit_inches ? 3 : 1;
            QFont df("Consolas"); df.setBold(true); df.setPixelSize(12); p.setFont(df);
            const QFontMetrics fm(df);
            for (const auto& cn : sketch_data->constraints) {
                QString txt;
                std::optional<QPointF> anchor;
                if (cn.kind == "Distance" && pmap.count(cn.a) && pmap.count(cn.b)) {
                    txt = QString("%1 %2").arg(cn.value * u_scale, 0, 'f', u_prec).arg(u_lbl);
                    const tcad::Vec2 pa = pmap[cn.a], pb = pmap[cn.b];
                    const tcad::Vec2 mid{0.5 * (pa.x + pb.x), 0.5 * (pa.y + pb.y)};
                    double nx = -(pb.y - pa.y), ny = (pb.x - pa.x);
                    const double nl = std::hypot(nx, ny);
                    if (nl > 1e-6) { nx /= nl; ny /= nl; }
                    if (auto sp = project_3d(sketch_to_world({mid.x + nx * 3.5, mid.y + ny * 3.5}, 0.3), vp.m, w, h)) {
                        anchor = *sp;
                    }
                } else if ((cn.kind == "Radius" || cn.kind == "Diameter") && pmap.count(cn.a)) {
                    txt = (cn.kind == "Radius")
                        ? QString("R %1 %2").arg(cn.value * u_scale, 0, 'f', u_prec).arg(u_lbl)
                        : QString("D %1 %2").arg(cn.value * u_scale, 0, 'f', u_prec).arg(u_lbl);
                    const tcad::Vec2 c = pmap[cn.a];
                    const double off = (cn.kind == "Radius") ? cn.value * 0.7 : cn.value * 0.35;
                    if (auto sp = project_3d(sketch_to_world({c.x + off, c.y + off}, 0.3), vp.m, w, h)) {
                        anchor = *sp;
                    }
                } else if (cn.kind == "Angle" && pmap.count(cn.a) && pmap.count(cn.b)) {
                    txt = QString("%1 deg").arg(cn.value, 0, 'f', 1);
                    const tcad::Vec2 mid{0.5 * (pmap[cn.a].x + pmap[cn.b].x), 0.5 * (pmap[cn.a].y + pmap[cn.b].y)};
                    if (auto sp = project_3d(sketch_to_world({mid.x, mid.y + 4.0}, 0.3), vp.m, w, h)) {
                        anchor = *sp;
                    }
                }
                if (anchor && !txt.isEmpty()) {
                    const int pw = std::max(54, fm.horizontalAdvance(txt) + 14);
                    const QRectF pr(anchor->x() - pw * 0.5, anchor->y() - 13.0, pw, 26.0);
                    p.setBrush(QColor(255, 255, 255, 240));
                    p.setPen(QPen(QColor("#123a63"), 1.5));
                    p.drawRoundedRect(pr, 8.0, 8.0);
                    p.setPen(QColor("#123a63"));
                    p.drawText(pr, Qt::AlignCenter, txt);
                    sketch_dim_pills.push_back({cn.id, pr, txt});
                }
            }
        }

        // Draw tappable constraint & lock marks on sketch entities (S6)
        {
            QFont cf("Segoe UI"); cf.setBold(true); cf.setPixelSize(11); p.setFont(cf);
            const QFontMetrics cfm(cf);
            std::unordered_map<std::uint32_t, const tcad::SketchEntityData*> emap;
            for (const auto& e : sketch_data->entities) emap[e.id] = &e;
            auto ent_anchor_uv = [&](std::uint32_t eid) -> std::optional<tcad::Vec2> {
                auto it = emap.find(eid);
                if (it == emap.end()) return std::nullopt;
                const auto& e = *it->second;
                if (e.kind == "Line" || e.kind == "Slot") {
                    if (pmap.count(e.p0) && pmap.count(e.p1))
                        return tcad::Vec2{0.5 * (pmap[e.p0].x + pmap[e.p1].x), 0.5 * (pmap[e.p0].y + pmap[e.p1].y)};
                } else if (e.kind == "Circle" && pmap.count(e.p0)) {
                    return tcad::Vec2{pmap[e.p0].x, pmap[e.p0].y - e.radius * 0.7};
                } else if (e.kind == "Arc" && pmap.count(e.p3)) {
                    return pmap[e.p3];
                } else if (e.kind == "Rect" && pmap.count(e.p0) && pmap.count(e.p2)) {
                    return tcad::Vec2{0.5 * (pmap[e.p0].x + pmap[e.p2].x), pmap[e.p0].y};
                }
                return std::nullopt;
            };
            auto place_mark = [&](QPointF base_px, const SketchConstraintMark& mk_in) {
                SketchConstraintMark mk = mk_in;
                const int bw = std::max(24, cfm.horizontalAdvance(mk.symbol) + 10);
                const int bh = 20;
                QRectF rc(base_px.x() - bw * 0.5, base_px.y() - bh * 0.5, bw, bh);
                // Avoid stacking on top of existing marks or dim pills
                for (int tries = 0; tries < 8; ++tries) {
                    bool hit = false;
                    for (const auto& ex : sketch_con_marks) if (ex.rect_px.intersects(rc)) { hit = true; break; }
                    for (const auto& dp : sketch_dim_pills) if (dp.rect_px.intersects(rc)) { hit = true; break; }
                    if (!hit) break;
                    rc.translate(bw + 4.0, 0.0);
                }
                mk.rect_px = rc;
                const bool is_lock = (mk.con_id == 0);
                p.setBrush(is_lock ? QColor(18, 58, 99, 225) : QColor(12, 122, 107, 232));
                p.setPen(QPen(Qt::white, 1.3));
                p.drawRoundedRect(rc, 6.0, 6.0);
                p.setPen(Qt::white);
                p.drawText(rc, Qt::AlignCenter, mk.symbol);
                sketch_con_marks.push_back(mk);
            };
            for (const auto& cn : sketch_data->constraints) {
                if (cn.kind == "Distance" || cn.kind == "Radius" || cn.kind == "Diameter" || cn.kind == "Angle") continue;
                QString sym;
                if (cn.kind == "Horizontal") sym = "H";
                else if (cn.kind == "Vertical") sym = "V";
                else if (cn.kind == "Parallel") sym = "||";
                else if (cn.kind == "Perpendicular") sym = "Perp";
                else if (cn.kind == "Tangent") sym = "T";
                else if (cn.kind == "Equal") sym = "=";
                else if (cn.kind == "Concentric") sym = "Con";
                else if (cn.kind == "Midpoint") sym = "Mid";
                else if (cn.kind == "Symmetric") sym = "Sym";
                else if (cn.kind == "Fixed") sym = "Fix";
                else continue;
                std::optional<tcad::Vec2> uv;
                if (cn.ent0 != 0) uv = ent_anchor_uv(cn.ent0);
                if (!uv && pmap.count(cn.a) && pmap.count(cn.b))
                    uv = tcad::Vec2{0.5 * (pmap[cn.a].x + pmap[cn.b].x), 0.5 * (pmap[cn.a].y + pmap[cn.b].y)};
                else if (!uv && pmap.count(cn.a))
                    uv = pmap[cn.a];
                if (uv) {
                    if (auto sp = project_3d(sketch_to_world(*uv, 0.35), vp.m, w, h)) {
                        SketchConstraintMark mk;
                        mk.con_id = cn.id;
                        mk.symbol = sym;
                        mk.description = QString("%1 constraint (#%2)").arg(QString::fromStdString(cn.kind)).arg(cn.id);
                        place_mark(*sp + QPointF(0, -14), mk);
                    }
                }
            }
            for (const auto& e : sketch_data->entities) {
                if (e.has_dim_pos && pmap.count(e.p0)) {
                    if (auto sp = project_3d(sketch_to_world(pmap[e.p0], 0.35), vp.m, w, h)) {
                        SketchConstraintMark mk;
                        mk.lock_ent_id = e.id;
                        mk.lock_kind = "Pos";
                        mk.symbol = "Pos";
                        mk.description = QString("Fixed position lock on %1 #%2").arg(QString::fromStdString(e.kind)).arg(e.id);
                        place_mark(*sp + QPointF(16, 14), mk);
                    }
                }
                if (e.has_dim_size) {
                    if (auto uv = ent_anchor_uv(e.id)) {
                        if (auto sp = project_3d(sketch_to_world(*uv, 0.35), vp.m, w, h)) {
                            SketchConstraintMark mk;
                            mk.lock_ent_id = e.id;
                            mk.lock_kind = "Size";
                            mk.symbol = "Sz";
                            mk.description = QString("Size lock on %1 #%2").arg(QString::fromStdString(e.kind)).arg(e.id);
                            place_mark(*sp + QPointF(-16, 14), mk);
                        }
                    }
                }
            }
        }

        // Highlight chosen Revolve sketch axis edge clearly in amber (S7)
        if (highlighted_sketch_axis.active) {
            const tcad::Vec2 a = highlighted_sketch_axis.a;
            const tcad::Vec2 b = highlighted_sketch_axis.b;
            const double dx = b.x - a.x, dy = b.y - a.y;
            const double L = std::hypot(dx, dy);
            const tcad::Vec2 ext = (L > 1e-6) ? tcad::Vec2{dx / L * 8.0, dy / L * 8.0} : tcad::Vec2{0, 0};
            auto pa = project_3d(sketch_to_world({a.x - ext.x, a.y - ext.y}, 0.35), vp.m, w, h);
            auto pb = project_3d(sketch_to_world({b.x + ext.x, b.y + ext.y}, 0.35), vp.m, w, h);
            if (pa && pb) {
                p.setPen(QPen(QColor("#d97706"), 4.2, Qt::DashDotLine, Qt::RoundCap));
                p.drawLine(*pa, *pb);
                const QPointF mid = 0.5 * (*pa + *pb);
                QFont af("Segoe UI"); af.setBold(true); af.setPixelSize(11); p.setFont(af);
                const QRectF ab(mid.x() - 22, mid.y() - 12, 44, 22);
                p.setBrush(QColor("#d97706"));
                p.setPen(QPen(Qt::white, 1.4));
                p.drawRoundedRect(ab, 6.0, 6.0);
                p.setPen(Qt::white);
                p.drawText(ab, Qt::AlignCenter, "Axis");
            }
        }

        // Draw sketch vertices (highlight selected vertex in amber)
        for (const auto& pt : sketch_data->points) {
            if (auto sp = project_3d(sketch_to_world({pt.x, pt.y}, 0.25), vp.m, w, h)) {
                const bool psel = (pt.id == selected_sketch_pt_id);
                p.setBrush(psel ? QColor("#b86e18") : Qt::white);
                p.setPen(QPen(psel ? Qt::white : QColor("#123a63"), psel ? 2.4 : 2.0));
                p.drawEllipse(*sp, psel ? 6.5 : 4.0, psel ? 6.5 : 4.0);
            }
        }

        // Tool-specific live rubberband preview + live size readout (R4 & S3 units!)
        if (sketch_drawing_anchor && sketch_hover_valid) {
            const double u_scale = unit_inches ? (1.0 / 25.4) : 1.0;
            const QString u_lbl = unit_inches ? "in" : "mm";
            const int u_prec = unit_inches ? 3 : 1;
            auto draw_size_pill = [&](QPointF mid, const QString& txt) {
                QFont pf("Consolas"); pf.setBold(true); pf.setPixelSize(13); p.setFont(pf);
                const QFontMetrics fm(pf);
                const int pw = std::max(76, fm.horizontalAdvance(txt) + 18);
                const QRectF pr(mid.x() - pw * 0.5, mid.y() - 15.0, pw, 30.0);
                p.setBrush(QColor(18, 58, 99, 240));
                p.setPen(QPen(QColor("#0c7a6b"), 1.5));
                p.drawRoundedRect(pr, 10.0, 10.0);
                p.setPen(Qt::white);
                p.drawText(pr, Qt::AlignCenter, txt);
            };
            p.setPen(QPen(QColor("#0c7a6b"), 2.2, Qt::DashLine));
            p.setBrush(QColor(12, 122, 107, 28));
            if (sketch_tool == SketchToolKind::Rect) {
                const double x0 = std::min(sketch_anchor_uv.x, sketch_hover_uv.x);
                const double y0 = std::min(sketch_anchor_uv.y, sketch_hover_uv.y);
                const double x1 = std::max(sketch_anchor_uv.x, sketch_hover_uv.x);
                const double y1 = std::max(sketch_anchor_uv.y, sketch_hover_uv.y);
                QPolygonF poly;
                const tcad::Vec2 cs[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
                for (const auto& c : cs) {
                    if (auto sp = project_3d(sketch_to_world(c, 0.25), vp.m, w, h)) poly << *sp;
                }
                if (poly.size() == 4) {
                    p.drawPolygon(poly);
                    const QPointF mid = 0.5 * (poly[0] + poly[2]);
                    draw_size_pill(mid, QString("%1 x %2 %3").arg((x1 - x0) * u_scale, 0, 'f', u_prec).arg((y1 - y0) * u_scale, 0, 'f', u_prec).arg(u_lbl));
                }
            } else if (sketch_tool == SketchToolKind::Circle) {
                const double r = std::hypot(sketch_hover_uv.x - sketch_anchor_uv.x, sketch_hover_uv.y - sketch_anchor_uv.y);
                QPainterPath path;
                bool started = false;
                for (int k = 0; k <= 48; ++k) {
                    const double ang = 2.0 * kPi * k / 48.0;
                    const tcad::Vec2 pt{sketch_anchor_uv.x + r * std::cos(ang), sketch_anchor_uv.y + r * std::sin(ang)};
                    if (auto sp = project_3d(sketch_to_world(pt, 0.25), vp.m, w, h)) {
                        if (!started) { path.moveTo(*sp); started = true; } else path.lineTo(*sp);
                    }
                }
                p.drawPath(path);
                auto a = project_3d(sketch_to_world(sketch_anchor_uv, 0.25), vp.m, w, h);
                auto b = project_3d(sketch_to_world(sketch_hover_uv, 0.25), vp.m, w, h);
                if (a && b) {
                    p.drawLine(*a, *b);
                    draw_size_pill(0.5 * (*a + *b), QString("Dia %1 %2").arg(2.0 * r * u_scale, 0, 'f', u_prec).arg(u_lbl));
                }
            } else if (sketch_tool == SketchToolKind::Arc && sketch_has_mid_anchor) {
                QPainterPath path;
                sample_3pt_arc(sketch_anchor_uv, sketch_hover_uv, sketch_mid_uv, path);
                p.setBrush(Qt::NoBrush);
                p.drawPath(path);
            } else if (sketch_tool == SketchToolKind::Slot) {
                const double L = std::hypot(sketch_hover_uv.x - sketch_anchor_uv.x, sketch_hover_uv.y - sketch_anchor_uv.y);
                auto a = project_3d(sketch_to_world(sketch_anchor_uv, 0.25), vp.m, w, h);
                auto b = project_3d(sketch_to_world(sketch_hover_uv, 0.25), vp.m, w, h);
                if (a && b) {
                    p.setBrush(Qt::NoBrush);
                    p.drawLine(*a, *b);
                    if (L > 0.5) draw_size_pill(0.5 * (*a + *b), QString("Slot L %1 %2").arg(L * u_scale, 0, 'f', u_prec).arg(u_lbl));
                }
            } else {
                auto a = project_3d(sketch_to_world(sketch_anchor_uv, 0.25), vp.m, w, h);
                auto b = project_3d(sketch_to_world(sketch_hover_uv, 0.25), vp.m, w, h);
                if (a && b) {
                    p.setBrush(Qt::NoBrush);
                    p.drawLine(*a, *b);
                    const double len = std::hypot(sketch_hover_uv.x - sketch_anchor_uv.x, sketch_hover_uv.y - sketch_anchor_uv.y);
                    if (len > 0.5) draw_size_pill(0.5 * (*a + *b), QString("%1 %2").arg(len * u_scale, 0, 'f', u_prec).arg(u_lbl));
                }
            }
            p.setBrush(Qt::NoBrush);
        }

        // Pressure-modulated pen ink feedback while stylus is down (R10: ink only)
        if (pen_down_ && pen_ink_stroke_.size() >= 2) {
            for (std::size_t i = 1; i < pen_ink_stroke_.size(); ++i) {
                const double w_px = 1.5 + 3.5 * pen_ink_stroke_[i].pressure;
                p.setPen(QPen(QColor(18, 58, 99, 140), w_px, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(pen_ink_stroke_[i - 1].px, pen_ink_stroke_[i].px);
            }
        }
        if (sketch_hover_snapped) {
            if (auto sp = project_3d(sketch_to_world(sketch_snap_uv, 0.3), vp.m, w, h)) {
                p.setPen(QPen(QColor("#0c7a6b"), 2.6));
                p.setBrush(QColor(12, 122, 107, 60));
                p.drawEllipse(*sp, 9.0, 9.0);
            }
        }

        // Highlight Open Profile Gap explicitly in coral red (J2!)
        if (sketch_summary.has_open_profile && !sketch_summary.open_endpoints.empty()) {
            std::vector<QPointF> open_px;
            for (const auto& op : sketch_summary.open_endpoints) {
                if (auto sp = project_3d(sketch_to_world(op, 0.35), vp.m, w, h)) {
                    open_px.push_back(*sp);
                    p.setPen(QPen(QColor("#dc2626"), 3.0));
                    p.setBrush(QColor(220, 38, 38, 70));
                    p.drawEllipse(*sp, 10.0, 10.0);
                }
            }
            if (open_px.size() >= 2) {
                p.setPen(QPen(QColor("#dc2626"), 2.4, Qt::DashLine));
                p.drawLine(open_px[0], open_px[1]);
                const QPointF mid = 0.5 * (open_px[0] + open_px[1]);
                const double u_scale = unit_inches ? (1.0 / 25.4) : 1.0;
                const QString gtxt = unit_inches
                    ? QString("Gap %1 in").arg(sketch_summary.gap_mm * u_scale, 0, 'f', 3)
                    : QString("Gap %1 mm").arg(sketch_summary.gap_mm, 0, 'f', 2);
                QFont gf("Consolas"); gf.setBold(true); gf.setPixelSize(13); p.setFont(gf);
                const QRectF gr(mid.x() - 62, mid.y() - 15, 124, 30);
                p.setBrush(QColor("#dc2626")); p.setPen(Qt::NoPen);
                p.drawRoundedRect(gr, 10, 10);
                p.setPen(Qt::white);
                p.drawText(gr, Qt::AlignCenter, gtxt);
            }
        }
    }

    // 3b. Live 3D Extrude / Cut Direction Arrow Preview (S1)
    if (extrude_dir_preview.active) {
        const tcad::Vec3 o = extrude_dir_preview.origin;
        const tcad::Vec3 d = extrude_dir_preview.dir;
        const double len = std::max(8.0, extrude_dir_preview.length);
        const tcad::Vec3 tip{o.x + d.x * len, o.y + d.y * len, o.z + d.z * len};
        auto p0 = project_3d(o, vp.m, w, h);
        auto p1 = project_3d(tip, vp.m, w, h);
        if (p0 && p1) {
            const QColor col = extrude_dir_preview.is_cut ? QColor("#dc2626") : QColor("#0c7a6b");
            p.setPen(QPen(col, 3.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(*p0, *p1);
            const QPointF v = *p1 - *p0;
            const double L = std::hypot(v.x(), v.y());
            if (L > 6.0) {
                const QPointF u(v.x() / L, v.y() / L);
                const QPointF perp(-u.y(), u.x());
                QPolygonF head;
                head << *p1 << (*p1 - u * 14.0 + perp * 7.0) << (*p1 - u * 14.0 - perp * 7.0);
                p.setBrush(col);
                p.setPen(Qt::NoPen);
                p.drawPolygon(head);
            }
            p.setBrush(col);
            p.setPen(QPen(Qt::white, 2.0));
            p.drawEllipse(*p0, 5.0, 5.0);
            // Crisp direction badge so direction is unmistakable even when looking straight down in sketch view (S1)
            auto axis_label = [](const tcad::Vec3& v) -> QString {
                const double ax = std::fabs(v.x), ay = std::fabs(v.y), az = std::fabs(v.z);
                if (az >= ax && az >= ay) return v.z >= 0 ? "+Z" : "-Z";
                if (ay >= ax && ay >= az) return v.y >= 0 ? "+Y" : "-Y";
                return v.x >= 0 ? "+X" : "-X";
            };
            const QString dtxt = QString("%1 %2").arg(extrude_dir_preview.is_cut ? "Cut" : "Boss", axis_label(d));
            QFont df("Segoe UI"); df.setBold(true); df.setPixelSize(12); p.setFont(df);
            const QFontMetrics dfm(df);
            const int bw = std::max(60, dfm.horizontalAdvance(dtxt) + 16);
            const QRectF br(p1->x() + 10.0, p1->y() - 12.0, bw, 24.0);
            p.setBrush(col);
            p.setPen(QPen(Qt::white, 1.5));
            p.drawRoundedRect(br, 8.0, 8.0);
            p.setPen(Qt::white);
            p.drawText(br, Qt::AlignCenter, dtxt);
        }
    }

    // 4. 2.5x Offset Magnifying Loupe (K10: hold fingertip to inspect & pick with 1px crosshair)
    if (loupe_active_ && !loupe_snapshot_.isNull()) {
        const double R = 56.0;
        const double dpr = devicePixelRatioF();
        const double lx = std::clamp(loupe_touch_px_.x(), R + 12.0, w - R - 12.0);
        double ly = loupe_touch_px_.y() - (92.0 + R);
        if (ly < R + 64.0) ly = loupe_touch_px_.y() + (92.0 + R);
        const QRectF dest(lx - R, ly - R, 2.0 * R, 2.0 * R);
        const double src_half = (R / 2.5) * dpr;
        const QRectF src(loupe_touch_px_.x() * dpr - src_half, loupe_touch_px_.y() * dpr - src_half,
                         2.0 * src_half, 2.0 * src_half);
        p.save();
        QPainterPath clip;
        clip.addEllipse(dest);
        p.setClipPath(clip);
        p.drawImage(dest, loupe_snapshot_, src);
        p.restore();
        p.setPen(QPen(QColor("#123a63"), 3.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(dest);
        p.setPen(QPen(QColor("#0c7a6b"), 1.5));
        p.drawLine(QPointF(lx - 10, ly), QPointF(lx + 10, ly));
        p.drawLine(QPointF(lx, ly - 10), QPointF(lx, ly + 10));
        p.setPen(QPen(QColor("#123a63"), 1.8, Qt::DashLine));
        p.drawLine(QPointF(lx, ly + (ly < loupe_touch_px_.y() ? R : -R)), loupe_touch_px_);
    }

    // 5. Touch ripples
    const qint64 now = clock_.elapsed();
    ripples_.erase(std::remove_if(ripples_.begin(), ripples_.end(),
        [now](const TouchRipple& r) { return now - r.t0_ms > 420; }), ripples_.end());
    for (const auto& r : ripples_) {
        const double u = static_cast<double>(now - r.t0_ms) / 420.0;
        QColor c = r.color; c.setAlpha(static_cast<int>(200 * (1.0 - u)));
        p.setPen(QPen(c, 2.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(r.pos, 8.0 + u * 26.0, 8.0 + u * 26.0);
    }
}

void CadViewportWidget::ensure_ssao_fbo(int w, int h) {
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
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) msaa_samples_ = 1;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
}

void CadViewportWidget::ensure_pick_fbo(int w, int h) {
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

void CadViewportWidget::upload_if_dirty() {
    if (!mesh_dirty_ || !gl_ready_) return;
    mesh_dirty_ = false;
    glBindVertexArray(mesh_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, mesh_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh_.vertices.size() * sizeof(tcad::GpuVertex)), mesh_.vertices.data(), GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh_ebo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh_.indices.size() * sizeof(std::uint32_t)), mesh_.indices.data(), GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(tcad::GpuVertex), reinterpret_cast<void*>(offsetof(tcad::GpuVertex, position)));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(tcad::GpuVertex), reinterpret_cast<void*>(offsetof(tcad::GpuVertex, normal)));
    glEnableVertexAttribArray(1);
    glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(tcad::GpuVertex), reinterpret_cast<void*>(offsetof(tcad::GpuVertex, pick_id)));
    glEnableVertexAttribArray(2);
    index_count_ = static_cast<GLsizei>(mesh_.indices.size());

    std::vector<EdgeGpuVertex> ev;
    ev.reserve(mesh_.edge_segments.size() * 2);
    for (const auto& s : mesh_.edge_segments) {
        ev.push_back({{s.p0[0], s.p0[1], s.p0[2]}, s.pick_id});
        ev.push_back({{s.p1[0], s.p1[1], s.p1[2]}, s.pick_id});
    }
    glBindVertexArray(edge_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, edge_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(ev.size() * sizeof(EdgeGpuVertex)), ev.data(), GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(EdgeGpuVertex), reinterpret_cast<void*>(offsetof(EdgeGpuVertex, position)));
    glEnableVertexAttribArray(0);
    glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(EdgeGpuVertex), reinterpret_cast<void*>(offsetof(EdgeGpuVertex, pick_id)));
    glEnableVertexAttribArray(2);
    edge_vert_count_ = static_cast<GLsizei>(ev.size());

    std::vector<EdgeRibbonVertex> rib;
    rib.reserve(mesh_.edge_segments.size() * 6);
    constexpr float kCorners[6][2] = {{0.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {0.f, -1.f}, {1.f, 1.f}, {0.f, 1.f}};
    for (const auto& s : mesh_.edge_segments) {
        for (int k = 0; k < 6; ++k) {
            rib.push_back({{s.p0[0], s.p0[1], s.p0[2]},
                           {s.p1[0], s.p1[1], s.p1[2]},
                           {kCorners[k][0], kCorners[k][1]}, s.pick_id});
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
}

} // namespace tcad_studio
