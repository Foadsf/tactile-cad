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
