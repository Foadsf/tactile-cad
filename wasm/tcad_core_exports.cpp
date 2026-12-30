// Full C++20 TactileCAD Core Emscripten WASM Exports
// Compiles the ENTIRE C++20 DCEL B-Rep, 18-constraint DogLeg solver,
// 5,712-verified LayoutSolver, STEP AP242, 3MF, STL, 3-View DXF/SVG,
// and cached ZIP .tcad engine to client-side WebAssembly (zero server required).
//
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "tactile_cad.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define TCAD_WASM_EXPORT extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define TCAD_WASM_EXPORT extern "C"
#endif

static std::string g_last_result;
static std::vector<uint8_t> g_last_bytes;

TCAD_WASM_EXPORT const char* tcad_core_eval_project(const char* tcad_json, double tol) {
    g_last_result.clear();
    if (!tcad_json) return "";
    const size_t need = tcad_eval_project_json(tcad_json, tol, nullptr, 0);
    if (need == 0) return "";
    g_last_result.resize(need + 1, '\0');
    tcad_eval_project_json(tcad_json, tol, g_last_result.data(), g_last_result.size());
    return g_last_result.c_str();
}

TCAD_WASM_EXPORT const char* tcad_core_solve_sketch_graph(const char* sketch_json) {
    g_last_result.clear();
    if (!sketch_json) return "";
    const size_t need = tcad_solve_sketch_graph_json(sketch_json, nullptr, 0);
    if (need == 0) return "";
    g_last_result.resize(need + 1, '\0');
    tcad_solve_sketch_graph_json(sketch_json, g_last_result.data(), g_last_result.size());
    return g_last_result.c_str();
}

TCAD_WASM_EXPORT size_t tcad_core_export_artifact(const char* tcad_json, const char* fmt, double tol) {
    g_last_bytes.clear();
    if (!tcad_json || !fmt) return 0;
    const size_t need = tcad_export_project_artifact(tcad_json, fmt, tol, nullptr, 0);
    if (need == 0) return 0;
    g_last_bytes.resize(need);
    return tcad_export_project_artifact(tcad_json, fmt, tol, g_last_bytes.data(), g_last_bytes.size());
}

TCAD_WASM_EXPORT const uint8_t* tcad_core_export_ptr(void) {
    return g_last_bytes.empty() ? nullptr : g_last_bytes.data();
}

TCAD_WASM_EXPORT size_t tcad_core_export_len(void) {
    return g_last_bytes.size();
}

TCAD_WASM_EXPORT const char* tcad_core_analyze_pmi(const char* tcad_json, double tol) {
    g_last_result.clear();
    if (!tcad_json) return "";
    const size_t need = tcad_analyze_pmi_json(tcad_json, tol, nullptr, 0);
    if (need == 0) return "";
    g_last_result.resize(need + 1, '\0');
    tcad_analyze_pmi_json(tcad_json, tol, g_last_result.data(), g_last_result.size());
    return g_last_result.c_str();
}

TCAD_WASM_EXPORT const char* tcad_core_iso286(double nominal_mm, const char* fit_spec) {
    g_last_result.clear();
    if (!fit_spec) return "";
    const size_t need = tcad_compute_iso286_json(nominal_mm, fit_spec, nullptr, 0);
    if (need == 0) return "";
    g_last_result.resize(need + 1, '\0');
    tcad_compute_iso286_json(nominal_mm, fit_spec, g_last_result.data(), g_last_result.size());
    return g_last_result.c_str();
}

TCAD_WASM_EXPORT const char* tcad_core_solve_hud_layout(
    double w, double h, double dpi,
    int modality, int handedness,
    int fsm_state, int detent,
    int has_hinge, double hx, double hy, double hw, double hh,
    int has_touch, double tx, double ty)
{
    tcad_viewport_env_t env{};
    env.width_px = w; env.height_px = h;
    env.dpi_x = dpi; env.dpi_y = dpi;
    env.has_fold_hinge = has_hinge ? 1 : 0;
    env.fold_hinge_px = {hx, hy, hw, hh};
    env.modality = static_cast<uint8_t>(modality);
    env.handedness = static_cast<uint8_t>(handedness);
    env.font_scale = 1.0;

    tcad_hud_query_t q{};
    q.state = static_cast<uint8_t>(fsm_state);
    q.selection_count = (fsm_state == 2 || fsm_state == 3 || fsm_state == 5) ? 1 : 0;
    q.primary_topo_kind = q.selection_count ? 4 : 0;
    q.inspector_detent = static_cast<uint8_t>(detent);
    q.has_touch = has_touch ? 1 : 0;
    q.touch_point_px = {tx, ty};

    tcad_hud_layout_t out{};
    if (tcad_solve_hud_layout(&env, &q, &out) != 0) return "";

    char buf[1024];
    std::snprintf(
        buf, sizeof(buf),
        "{\"invariants_valid\":%s,\"unobstructed_canvas_ratio\":%.4f,\"loupe_clearance_mm\":%.2f,"
        "\"worst_target_mm\":%.2f,\"short_landscape_rails\":%s,\"numpad_grid_mode\":%u,"
        "\"loupe\":{\"x\":%.2f,\"y\":%.2f,\"w\":%.2f,\"h\":%.2f,\"visible\":%s},"
        "\"numpad\":{\"x\":%.2f,\"y\":%.2f,\"w\":%.2f,\"h\":%.2f,\"visible\":%s}}",
        out.invariants_valid ? "true" : "false",
        out.unobstructed_canvas_ratio,
        out.loupe_clearance_mm,
        out.worst_target_mm,
        out.short_landscape_rails ? "true" : "false",
        static_cast<unsigned>(out.numpad_grid_mode),
        out.loupe.x, out.loupe.y, out.loupe.w, out.loupe.h, out.loupe_visible ? "true" : "false",
        out.numpad.x, out.numpad.y, out.numpad.w, out.numpad.h, out.numpad_visible ? "true" : "false"
    );
    g_last_result = buf;
    return g_last_result.c_str();
}
