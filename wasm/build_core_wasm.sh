#!/usr/bin/env bash
# Compiles the FULL C++20 TactileCAD Core (DCEL B-Rep, 18-constraint DogLeg solver,
# LayoutSolver, STEP AP242, 3MF, STL, 3-View DXF/SVG, cached ZIP .tcad) into
# standalone client-side WebAssembly (tcad_core.js + tcad_core.wasm) via Emscripten.
set -euo pipefail
OUT_DIR="${1:-build}"
mkdir -p "$OUT_DIR"
em++ -std=c++20 -O2 -fexceptions \
  -Icore/include \
  core/src/c_api.cpp \
  wasm/tcad_core_exports.cpp \
  -s MODULARIZE=1 \
  -s EXPORT_NAME="createTactileCadCore" \
  -s ALLOW_MEMORY_GROWTH=1 \
  -s EXPORTED_FUNCTIONS='["_tcad_core_eval_project","_tcad_core_solve_sketch_graph","_tcad_core_solve_hud_layout","_tcad_core_export_artifact","_tcad_core_export_ptr","_tcad_core_export_len","_tcad_core_analyze_pmi","_tcad_core_iso286"]' \
  -s EXPORTED_RUNTIME_METHODS='["ccall","UTF8ToString","HEAPU8"]' \
  -o "$OUT_DIR/tcad_core.js"
ls -lh "$OUT_DIR/tcad_core.js" "$OUT_DIR/tcad_core.wasm"
