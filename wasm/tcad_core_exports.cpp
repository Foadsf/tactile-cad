// Full C++20 TactileCAD Core Emscripten WASM Exports
// Compiles the ENTIRE C++20 DCEL B-Rep, 18-constraint DogLeg solver,
// 5,712-verified LayoutSolver, STEP AP242, 3MF, STL, 3-View DXF/SVG,
// and cached ZIP .tcad engine to client-side WebAssembly (zero server required).
//
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "tactile_cad.h"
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
