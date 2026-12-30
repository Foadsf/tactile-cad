# TactileCAD

Vendor-agnostic, cross-platform FLOSS touch- and stylus-first hybrid B-Rep CAD system.

## Architecture

TactileCAD implements the formal SysML v2 specification in [`specs/ideal_touch_cad.sysml`](specs/ideal_touch_cad.sysml), keeping the geometry core, geometric constraint solver, touch/stylus disambiguation engine, and responsive HUD layout solver headless and decoupled from OS toolkits and GPU drivers.

| Directory | Language | License | Scope |
| :--- | :--- | :--- | :--- |
| `specs/` | SysML v2 | MIT OR Apache-2.0 | Requirements, port contracts, logical architecture, `CadInteractionFSM` |
| `core/` | C++20 / C99 ABI | MIT OR Apache-2.0 | Householder QRCP math, 18-constraint Powell DogLeg solver, DCEL half-edge B-Rep, analytic Revolve / FaceBoss / FacePocket / Shell, 5,712-case responsive `LayoutSolver`, `.tcad` persistence, ISO-10303-21 STEP AP242 import/export, ISO/IEC 25422 `.3mf` & Binary `.stl`, `tcad-cli` |
| `adapters/occt/` | C++20 / C99 ABI | LGPL-2.1-only WITH OCCT-exception-1.0 | Opt-in OpenCASCADE 7.9+/8.x adapter (`BRepAlgoAPI_Cut`/`Fuse`, `BRepFilletAPI_MakeFillet`, `BRepOffsetAPI_MakeThickSolid`, `BRepPrimAPI_MakeRevol`, `BRepGProp_Face::Normal`, analytical edge sampling, `STEPControl_Reader`/`Writer`, `tcad-occt-cli`) |
| `apps/native-qt/` | C++20 + Qt6 + OpenGL 3.3 | MIT OR Apache-2.0 | Primary native desktop MVP (`tcad-studio`) linked in-process to `libtactile_cad` and opt-in OpenCASCADE 7.9.2, with Studio PBR, analytical B-Rep edges, offscreen `GL_R32UI` GPU Pick-ID, 2D Sketch-on-Face + Kasa regularizer, 3D Push/Pull gizmo, Feature Tree + history rollback, CAD arithmetic numpad, STEP/3MF/STL/`.tcad` I/O, and full OS UI Automation accessibility |
| `apps/native-gl/` | C++20 + SDL2 + OpenGL 3.3 | MIT OR Apache-2.0 | Minimal headless/SDL2 OpenGL 3.3 GPU viewport harness (`tcad-app`) with `--smoke-test` and `--gpu-test` |
| `apps/web-pwa/` | HTML5 + WebGL2 + Python stdlib | MIT OR Apache-2.0 | Local-first Touch/Stylus PWA (`tactile-cad-mvp.html`) with live C++20 DCEL and OpenCASCADE 7.9.2 mesh streaming, 2D Sketch-on-Face + Kasa regularizer, 3D Push/Pull gizmo, live 2.5x Magnifying Loupe, client-side CRC-32 ZIP `.3mf` / Binary `.stl` / STEP AP242 export, 14-device interactive layout harness (`tactile-cad-layout-matrix.html`), and local HTTP bridge (`tcad_bridge_server.py`) |
| `rust/` | Rust 2021 | MIT OR Apache-2.0 | Zero-dependency pure-Rust workspace (`cad-math` with Householder QRCP, `cad-solver`, `cad-brep`, `cad-input`, `cad-doc`) plus `cad-render` (`wgpu 22.1`) and `shells/desktop-winit` (`winit 0.30`) native DX12/Vulkan/Metal desktop GPU binary |
| `wasm/` | Freestanding C99 -> `wasm32` | MIT OR Apache-2.0 | Zero-dependency freestanding WebAssembly module (`tcad_wasm.c`) compiled with `clang --target=wasm32 -nostdlib` |
| `shaders/` | WGSL | MIT OR Apache-2.0 | Portable WebGPU shaders (`studio_pbr.wgsl`, `analytical_edges.wgsl`, `infinite_grid.wgsl`, `pick_id.wgsl`) |

## Build & Verify

### One-Command 9-Stage Verification
```bash
python scripts/verify_all.py
```

### C++20 Core + Optional OCCT + Native Qt6 Studio MVP (CMake)
```bash
cmake -B build -DTCAD_WITH_OCCT=ON -DTCAD_WITH_QT_STUDIO=ON -DTCAD_WITH_NATIVE_APP=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

### Native GPU Apps
```bash
# Primary Native Desktop MVP (C++20 + Qt6 + OpenGL 3.3 + OpenCASCADE 7.9.2)
./build/tcad-studio
./build/tcad-studio --gpu-test --sketch-test

# Minimal SDL2 + OpenGL 3.3 GPU Harness
./build/tcad-app --gpu-test

# Rust + wgpu 22.1 + winit 0.30
cargo run --manifest-path rust/shells/desktop-winit/Cargo.toml
```

### Local-First Touch/Stylus Web PWA (with C++20 + OpenCASCADE 7.9.2 Bridge)
```bash
python apps/web-pwa/tcad_bridge_server.py --port 8765
# Open http://127.0.0.1:8765/
# Open http://127.0.0.1:8765/tactile-cad-layout-matrix.html
```
`apps/web-pwa/tactile-cad-mvp.html` also works offline standalone without the bridge.

### Freestanding WebAssembly (`clang --target=wasm32`)
```bash
clang --target=wasm32 -O3 -nostdlib -Wl,--no-entry -Wl,--export-all wasm/tcad_wasm.c -o build/tcad_wasm.wasm
```

## License Hygiene

- All core geometry, constraint solver, layout solver, touch/stylus engine, native OpenGL app, Web PWA, freestanding WASM module, WGSL shaders, and Rust crates are dual-licensed under **MIT OR Apache-2.0** (`LICENSE-MIT`, `LICENSE-APACHE`).
- The opt-in OpenCASCADE adapter in `adapters/occt/` is isolated behind a pure C99 ABI (`adapters/occt/include/tcad_occt.h`) and licensed under **LGPL-2.1-only WITH OCCT-exception-1.0** (`adapters/occt/LICENSE-LGPL-2.1`).
