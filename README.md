# TactileCAD

Vendor-agnostic, cross-platform FLOSS touch- and stylus-first hybrid B-Rep CAD system.

## Architecture

TactileCAD follows the formal SysML v2 specification in [`specs/ideal_touch_cad.sysml`](specs/ideal_touch_cad.sysml), keeping the geometry core, geometric constraint solver, touch/stylus disambiguation engine, and responsive HUD layout solver strictly headless and decoupled from OS toolkits and GPU drivers.

| Directory | Language | License | Scope |
| :--- | :--- | :--- | :--- |
| `specs/` | SysML v2 | MIT OR Apache-2.0 | Requirements, port contracts, logical architecture, `CadInteractionFSM` |
| `core/` | C++20 / C99 ABI | MIT OR Apache-2.0 | Householder QRCP math, 18-constraint Powell DogLeg solver, DCEL half-edge B-Rep, analytic Revolve / FaceBoss / FacePocket / Shell, 5,712-case responsive `LayoutSolver`, `.tcad` persistence, ISO-10303-21 STEP AP242 import/export, ISO/IEC 25422 `.3mf` & Binary `.stl`, `tcad-cli` |
| `adapters/occt/` | C++20 / C99 ABI | LGPL-2.1-only WITH OCCT-exception-1.0 | Opt-in OpenCASCADE 7.9+/8.x adapter (`BRepAlgoAPI_Cut`/`Fuse`, `BRepFilletAPI_MakeFillet`, `BRepOffsetAPI_MakeThickSolid`, `BRepPrimAPI_MakeRevol`, `BRepGProp_Face::Normal`, `STEPControl_Reader`/`Writer`, `tcad-occt-cli`) |
| `apps/native-gl/` | C++20 + SDL2 + OpenGL 3.3 | MIT OR Apache-2.0 | Native desktop GPU viewport linked directly to `libtactile_cad`, with Studio PBR, analytical B-Rep edges, offscreen `GL_R32UI` GPU Pick-ID, and live `tcad_solve_hud_layout` HUD overlays |
| `apps/web-pwa/` | HTML5 + WebGL2 + Python stdlib | MIT OR Apache-2.0 | Local-first Touch/Stylus PWA (`tactile-cad-mvp.html`), 14-device interactive layout harness (`tactile-cad-layout-matrix.html`), and optional local HTTP bridge (`tcad_bridge_server.py`) backed by compiled `tcad-cli` and `tcad-occt-cli` |
| `rust/` | Rust 2021 | MIT OR Apache-2.0 | Zero-dependency pure-Rust workspace (`cad-math` with Householder QRCP, `cad-solver`, `cad-brep`, `cad-input`, `cad-doc`) plus opt-in `wgpu`/`winit` renderer and OCCT FFI crate |
| `shaders/` | WGSL | MIT OR Apache-2.0 | Portable WebGPU shaders (`studio_pbr.wgsl`, `analytical_edges.wgsl`, `infinite_grid.wgsl`, `pick_id.wgsl`) |

## Build & Verify

### One-Command Full Verification (C++20 Core + OCCT 7.9.2 + Native OpenGL + Rust + Playwright PWA)
```bash
python scripts/verify_all.py
```

### C++20 Core (CMake or Make)
```bash
cmake -B build -DTCAD_WITH_OCCT=ON -DTCAD_WITH_NATIVE_APP=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Or with GNU Make (including UBSan + `_GLIBCXX_DEBUG` on Linux/GCC):
```bash
make test
make test-ubsan
```

### Native CLI Examples
```bash
./build/tcad-cli demo build/examples
./build/tcad-cli build build/examples/sensor_housing.tcad \
  --step build/examples/sensor_housing.step \
  --3mf  build/examples/sensor_housing.3mf \
  --stl  build/examples/sensor_housing.stl
./build/tcad-cli import-step build/examples/sensor_housing.step
./build/tcad-cli layout-solve --w 390 --h 844 --dpi 160 --state 5
```

### Launch Native OpenGL 3.3 Desktop App
```bash
./build/tcad-app
# or headless smoke verification:
./build/tcad-app --smoke-test
```

### Launch Local-First Touch/Stylus Web PWA (with Native C++20 + OCCT Bridge)
```bash
python apps/web-pwa/tcad_bridge_server.py --port 8765
# Open http://127.0.0.1:8765/ (works on phones, tablets, foldables, and desktops)
# Open http://127.0.0.1:8765/tactile-cad-layout-matrix.html for the 14-device HUD audit
```
`apps/web-pwa/tactile-cad-mvp.html` also works standalone offline without the Python bridge.

### Pure-Rust Workspace (Zero External Dependencies)
```bash
cd rust && cargo test --workspace --offline
```

### WebAssembly Build (Optional, Requires Emscripten `em++`)
```bash
bash scripts/build_wasm.sh
```

## License Hygiene

- All core geometry, constraint solver, layout solver, touch/stylus engine, native OpenGL app, Web PWA, WGSL shaders, and Rust core crates are dual-licensed under **MIT OR Apache-2.0** (`LICENSE-MIT`, `LICENSE-APACHE`).
- The opt-in OpenCASCADE adapter in `adapters/occt/` is isolated behind a pure C99 ABI (`adapters/occt/include/tcad_occt.h`) and licensed under **LGPL-2.1-only WITH OCCT-exception-1.0** (`adapters/occt/LICENSE-LGPL-2.1`).
