# TactileCAD

Vendor-agnostic, cross-platform FLOSS touch- and stylus-first hybrid B-Rep CAD system.

## Architecture

TactileCAD implements the formal SysML v2 specification in [`specs/ideal_touch_cad.sysml`](specs/ideal_touch_cad.sysml), keeping the geometry core, geometric constraint solver, touch/stylus disambiguation engine, and responsive HUD layout solver headless and decoupled from OS toolkits and GPU drivers.

| Directory | Language | License | Scope |
| :--- | :--- | :--- | :--- |
| `specs/` | SysML v2 | MIT OR Apache-2.0 | Requirements, port contracts, logical architecture, `CadInteractionFSM` |
| `core/` | C++20 / C99 ABI | MIT OR Apache-2.0 | Householder QRCP math, 18-constraint Powell DogLeg solver (`tcad_solve_sketch_primitive`, `tcad_solve_sketch_graph`), DCEL half-edge B-Rep, analytic Revolve / FaceBoss / FacePocket / Shell, multi-body assembly & mates (`BodyInstance`, `AssemblyMate`), 5,712-case responsive `LayoutSolver`, cached ZIP `.tcad` persistence, ISO-10303-21 STEP AP242 import/export, ISO/IEC 25422 `.3mf` & Binary `.stl`, 2D AutoCAD R12 `.dxf` & 3-view orthographic `.svg` blueprints |
| `adapters/occt/` | C++20 / C99 ABI | LGPL-2.1-only WITH OCCT-exception-1.0 | Opt-in OpenCASCADE 7.9+/8.x adapter (`BRepAlgoAPI_Cut`/`Fuse`, `BRepFilletAPI_MakeFillet`, `BRepOffsetAPI_MakeThickSolid`, `BRepPrimAPI_MakeRevol`, `BRepOffsetAPI_ThruSections` Loft, `BRepOffsetAPI_MakePipe` Sweep, `BRepGProp_Face::Normal`, `Modified()`/`Generated()` persistent edge lineage, multi-body `TopoDS_Compound` assemblies, `HLRBRep_Algo` true hidden-line-removal 3-view SVG blueprints, `STEPControl_Reader`/`Writer`) |
| `apps/native-qt/` | C++20 + Qt6 + OpenGL 3.3 | MIT OR Apache-2.0 | Primary native desktop MVP (`tcad-studio`) linked in-process to `libtactile_cad` and opt-in OpenCASCADE 7.9.2, with Studio PBR + Screen-Space Cavity/Crease AO, interactive Section View clipping plane, analytical B-Rep edges, hierarchical `GL_R32UI` GPU Pick-ID (`Vertex > Edge > Face`), per-edge direct drag-to-fillet (`R`) & face push/pull (`Z`) gizmos with 3D-projected tabular-numeral dimension pills, quaternion-SLERP spring-damped camera, `QTabletEvent` stylus pressure/tilt/barrel + `QTouchEvent`/`QNativeGestureEvent` multi-finger gestures, async cancellable latest-wins B-Rep worker thread + 2-stage coarse/fine tessellation, 2.5x Magnifying Loupe, Interactive 3D ViewCube, Contextual Radial Pie Menu, 5-mode morphological HUD, live DogLeg Sketcher with DOF semantic colors (`DOF=0` teal / under blue / over coral), CAD expression numpad + tactile Rotary Scrub Dial, and STEP import/export + 3MF/STL/DXF/SVG/`.tcad` I/O |
| `apps/native-gl/` | C++20 + SDL2 + OpenGL 3.3 | MIT OR Apache-2.0 | Minimal headless/SDL2 OpenGL 3.3 GPU viewport harness (`tcad-app`) with `--smoke-test` and `--gpu-test` |
| `apps/web-pwa/` | HTML5 + WebGL2 + WASM + Python stdlib | MIT OR Apache-2.0 | Offline-first Touch/Stylus PWA (`tactile-cad-mvp.html`, `sw.js`, `manifest.json`) loading compiled freestanding `tcad_wasm.wasm` for GPU pick-patch resolution & spring dynamics, with Pointer Events Level 3 (`getCoalescedEvents` 240 Hz ink, pressure, tilt, barrel button, multi-finger pan/pinch/Undo/Redo/Zen, palm rejection), Studio PBR + Screen-Space Cavity AO + interactive Section Cut, hierarchical `Vertex > Edge > Face` picking + Edge Fillet (`R`) & Face Push/Pull (`Z`) gizmos, quaternion-SLERP spring camera, live DogLeg DOF Sketch-on-Any-Planar-Face, tactile Rotary Scrub Dial, 5-mode morphological HUD, client-side ZIP `.3mf`/`.stl`/`.dxf`/`.svg`/STEP import-export, and latest-wins `AbortController` bridge (`tcad_bridge_server.py`) |
| `apps/android/` | Kotlin + Android NDK C++20 JNI | MIT OR Apache-2.0 | Native Android app supporting Android 7.0 (API 24) through Android 15+ across all 4 ABIs (`arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86`) + Universal APK, bundling native C++20 `libtactile_cad_jni.so`, offline WebGL2 + WASM studio, S-Pen/USI/Wacom stylus input, `VibrationEffect` LRA haptics, Jetpack `WindowInfoTracker` foldable-hinge detection, and Storage Access Framework export |
| `apps/macos/` | C++20 + AppKit/WebKit `objc_rt` | MIT OR Apache-2.0 | Monolithic Universal 2 (`arm64` + `x86_64`) native macOS app cross-compiled on Linux/Windows runners using Zig + `macpack` + `rcodesign` + `libdmg-hfsplus` (zero Xcode, zero Apple SDK, zero paid macOS runner) |
| `packaging/macos/` | Python 3 stdlib + `macpack` | MIT | Universal 2 `lipo`, `.icns`, ad-hoc/Developer ID signing, `.pkg` flat installer, and `.dmg` HFS+ disk image packager adapted from `floss-macos-gui-mwe` |
| `rust/` | Rust 2021 | MIT OR Apache-2.0 | Zero-dependency pure-Rust workspace (`cad-math` with Householder QRCP, `cad-solver`, `cad-brep`, `cad-input`, `cad-doc`) plus `cad-render` (`wgpu 22.1` 2-pass depth-texture GTAO/SSAO + SDF floating HUD overlay) and `shells/desktop-winit` (`winit 0.30`) native DX12/Vulkan/Metal desktop GPU binaries (`x86_64` + `aarch64`) |
| `wasm/` | Freestanding C99 -> `wasm32` | MIT OR Apache-2.0 | Zero-dependency freestanding WebAssembly module (`tcad_wasm.c`) compiled with `clang --target=wasm32 -nostdlib` (GPU pick hierarchy, Pappus-Guldinus revolve volume, Kasa circle fit, critically-damped spring step, HUD invariant checks) |
| `shaders/` | WGSL | MIT OR Apache-2.0 | Portable WebGPU shaders (`studio_pbr.wgsl` with screen-space cavity AO & section clipping, `analytical_edges.wgsl`, `infinite_grid.wgsl`, `pick_id.wgsl`) |

## Portable Monolithic GUI Releases

Download prebuilt, hardware- and vendor-agnostic GUI applications from [GitHub Releases](https://github.com/Foadsf/tactile-cad/releases):

- **Android (API 24+ / Android 7.0 through Android 15+)**: Universal APK + per-ABI APKs (`arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86`) with native C++20 NDK JNI engine, offline WebGL2+WASM viewport, stylus input, LRA haptics, foldable hinge detection, and SAF export.
- **macOS (11.0+, Apple Silicon `arm64` + Intel `x86_64` Universal 2)**: `.dmg`, `.pkg`, and monolithic Universal 2 / `arm64` / `x86_64` GUI executables (built on Linux runners via Zig + AppKit/WebKit runtime + `rcodesign` + `macpack` + `libdmg-hfsplus`).
- **Linux (`x86_64` + `aarch64`)**: Single-file `x86_64` `.AppImage`, portable `.tar.gz`, and monolithic Rust `wgpu` GUI executables (`x86_64` + `aarch64`).
- **Windows (`x86_64` + `aarch64`)**: Single-file self-launching `x86_64` Studio `.exe` (Qt6 + OpenCASCADE + DLL closure), portable `.zip`, and monolithic Rust `wgpu` GUI executables (`x86_64` + `aarch64`).
- **Web / iPadOS / iOS / ChromeOS**: Standalone offline WebGL2 + full C++20 Emscripten `tcad_core.wasm` PWA `.zip`.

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
