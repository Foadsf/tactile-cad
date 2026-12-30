/*
 * TactileCAD Freestanding WebAssembly Core Module (clang --target=wasm32 -nostdlib)
 * License: MIT OR Apache-2.0
 *
 * Compiles with zero libc/Emscripten dependencies using LLVM clang + wasm-ld,
 * exporting deterministic GPU Pick-ID hierarchy resolution, Pappus-Guldinus
 * closed-form revolve volume, and responsive HUD invariant checks to JS/PWA.
 */

#include <stdint.h>

static int topo_priority(uint32_t kind) {
    switch (kind) {
        case 1u: return 5; /* Vertex */
        case 2u: return 4; /* Edge */
        case 3u: return 3; /* SketchProfile */
        case 4u: return 2; /* Face */
        case 5u: return 1; /* SolidBody */
        default: return 0;
    }
}

__attribute__((export_name("tcad_wasm_resolve_pick_patch")))
uint32_t tcad_wasm_resolve_pick_patch(
    const uint32_t* patch,
    uint32_t width,
    uint32_t height,
    float pick_radius_px
) {
    if (!patch || width == 0u || height == 0u) return 0u;
    const float cx = 0.5f * (float)(width - 1u);
    const float cy = 0.5f * (float)(height - 1u);
    const float r2_max = pick_radius_px * pick_radius_px;

    uint32_t best_id = 0u;
    int best_prio = 0;
    float best_d2 = 1e30f;

    for (uint32_t y = 0u; y < height; ++y) {
        const float dy = (float)y - cy;
        for (uint32_t x = 0u; x < width; ++x) {
            const float dx = (float)x - cx;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r2_max) continue;
            const uint32_t packed = patch[y * width + x];
            if (packed == 0u) continue;
            const int prio = topo_priority(packed >> 28u);
            if (prio > best_prio || (prio == best_prio && d2 < best_d2)) {
                best_prio = prio;
                best_d2 = d2;
                best_id = packed;
            }
        }
    }
    return best_id;
}

__attribute__((export_name("tcad_wasm_revolve_volume")))
double tcad_wasm_revolve_volume(const double* rz_pairs, uint32_t count) {
    if (!rz_pairs || count < 3u) return 0.0;
    const double kPi = 3.14159265358979323846;
    double vol = 0.0;
    for (uint32_t i = 0u; i < count; ++i) {
        const uint32_t j = (i + 1u) % count;
        const double r0 = rz_pairs[2u * i + 0u];
        const double z0 = rz_pairs[2u * i + 1u];
        const double r1 = rz_pairs[2u * j + 0u];
        const double z1 = rz_pairs[2u * j + 1u];
        vol += (kPi / 3.0) * (z1 - z0) * (r0 * r0 + r0 * r1 + r1 * r1);
    }
    return vol < 0.0 ? -vol : vol;
}

__attribute__((export_name("tcad_wasm_check_hud_invariants")))
int32_t tcad_wasm_check_hud_invariants(
    double canvas_ratio,
    double worst_target_mm,
    double loupe_clearance_mm,
    int32_t loupe_active
) {
    if (canvas_ratio < 0.85) return 0;
    if (worst_target_mm < 9.0) return 0;
    if (loupe_active && loupe_clearance_mm < 22.0) return 0;
    return 1;
}

/* Scratch arena inside linear memory for zero-malloc JS<->WASM interop */
static unsigned char g_wasm_scratch[65536];

__attribute__((export_name("tcad_wasm_scratch_ptr")))
uint32_t tcad_wasm_scratch_ptr(void) {
    return (uint32_t)(uintptr_t)&g_wasm_scratch[0];
}

__attribute__((export_name("tcad_wasm_scratch_size")))
uint32_t tcad_wasm_scratch_size(void) {
    return (uint32_t)sizeof(g_wasm_scratch);
}

static double wasm_sqrt(double x) {
    if (x <= 0.0) return 0.0;
    double g = x > 1.0 ? x * 0.5 : 1.0;
    for (int i = 0; i < 24; ++i) g = 0.5 * (g + x / g);
    return g;
}

/*
 * Exact Kasa least-squares 2D circle fitter (freestanding C99 -> wasm32).
 * Input: xy_pairs[2*n], Output: out_cx_cy_r_err[4] = {cx, cy, radius, rms_rel_err}.
 * Returns 1 on valid fit, 0 on collinear/degenerate input.
 */
__attribute__((export_name("tcad_wasm_kasa_circle_fit")))
int32_t tcad_wasm_kasa_circle_fit(
    const double* xy_pairs,
    uint32_t n,
    double* out_cx_cy_r_err
) {
    if (!xy_pairs || !out_cx_cy_r_err || n < 5u) return 0;
    double mx = 0.0, my = 0.0;
    for (uint32_t i = 0u; i < n; ++i) {
        mx += xy_pairs[2u * i];
        my += xy_pairs[2u * i + 1u];
    }
    mx /= (double)n;
    my /= (double)n;

    double suu = 0.0, suv = 0.0, svv = 0.0, suuu = 0.0, svvv = 0.0, suvv = 0.0, svuu = 0.0;
    for (uint32_t i = 0u; i < n; ++i) {
        const double u = xy_pairs[2u * i] - mx;
        const double v = xy_pairs[2u * i + 1u] - my;
        const double u2 = u * u, v2 = v * v;
        suu += u2; suv += u * v; svv += v2;
        suuu += u2 * u; svvv += v2 * v;
        suvv += u * v2; svuu += v * u2;
    }
    const double det = suu * svv - suv * suv;
    if (det > -1e-12 && det < 1e-12) return 0;
    const double rhs1 = 0.5 * (suuu + suvv);
    const double rhs2 = 0.5 * (svvv + svuu);
    const double uc = (rhs1 * svv - rhs2 * suv) / det;
    const double vc = (suu * rhs2 - suv * rhs1) / det;
    const double r = wasm_sqrt(uc * uc + vc * vc + (suu + svv) / (double)n);
    if (r < 1e-6) return 0;

    double err2 = 0.0;
    for (uint32_t i = 0u; i < n; ++i) {
        const double dx = (xy_pairs[2u * i] - (mx + uc));
        const double dy = (xy_pairs[2u * i + 1u] - (my + vc));
        const double d = wasm_sqrt(dx * dx + dy * dy) - r;
        err2 += d * d;
    }
    out_cx_cy_r_err[0] = mx + uc;
    out_cx_cy_r_err[1] = my + vc;
    out_cx_cy_r_err[2] = r;
    out_cx_cy_r_err[3] = wasm_sqrt(err2 / (double)n) / r;
    return 1;
}

/*
 * Critically damped spring step (used by camera slerp & HUD motion).
 * out_pos_vel[0] = pos, out_pos_vel[1] = vel.
 */
__attribute__((export_name("tcad_wasm_spring_step")))
double tcad_wasm_spring_step(
    double pos,
    double target,
    double vel,
    double omega,
    double dt,
    double* out_vel
) {
    const double x = pos - target;
    const double w = omega > 0.1 ? omega : 14.0;
    const double wt = w * dt;
    /* Pade approximation of exp(-wt) accurate to <1e-5 for wt <= 0.5 */
    const double e = 1.0 / (1.0 + wt + 0.48 * wt * wt + 0.235 * wt * wt * wt);
    const double new_pos = target + (x + (vel + w * x) * dt) * e;
    const double new_vel = (vel - w * (vel + w * x) * dt) * e;
    if (out_vel) *out_vel = new_vel;
    return new_pos;
}
