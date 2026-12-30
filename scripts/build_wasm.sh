#!/usr/bin/env bash
set -euo pipefail
# Compiles the C++20 TactileCAD core + C99 FFI ABI to WebAssembly via Emscripten
# so apps/web-pwa/tactile-cad-mvp.html can run the native C++20 binary inside any browser/PWA.
mkdir -p build/wasm
em++ -std=c++20 -O3 -Icore/include core/src/c_api.cpp \
  -s WASM=1 \
  -s MODULARIZE=1 \
  -s EXPORT_NAME=createTactileCadWasm \
  -s ALLOW_MEMORY_GROWTH=1 \
  -s EXPORTED_FUNCTIONS='["_malloc","_free","_tcad_doc_create","_tcad_doc_destroy","_tcad_doc_create_extruded_plate","_tcad_doc_fillet_all_corners","_tcad_doc_add_through_hole","_tcad_doc_push_top_cap","_tcad_doc_undo","_tcad_doc_redo","_tcad_doc_get_primary_metrology","_tcad_doc_export_step_ap242","_tcad_validate_step_ap242","_tcad_resolve_pick_patch","_tcad_solve_hud_layout"]' \
  -s EXPORTED_RUNTIME_METHODS='["ccall","cwrap","UTF8ToString","stringToUTF8","HEAPU32","HEAPF64"]' \
  -o build/wasm/tactile_cad_wasm.js
echo "Built build/wasm/tactile_cad_wasm.js + build/wasm/tactile_cad_wasm.wasm"
