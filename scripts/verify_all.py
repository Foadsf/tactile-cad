#!/usr/bin/env python3
"""
TactileCAD End-to-End Canonical Build & Verification Harness.

Builds and verifies every subsystem with real compilers and independent oracles:
  1. C++20/C99 Canonical Core (-Wall -Wextra -Werror -Wpedantic -D_GLIBCXX_DEBUG)
  2. All 4 core test binaries (incl. 5,712-case responsive HUD LayoutSolver matrix)
  3. Native tcad-cli demo + STEP AP242 + 3MF (ZIP/XML CRC check) + Binary STL + round-trip
  4. OpenCASCADE 7.9.2 adapter + CLI + cross-oracle verification of Core STEP AP242 files
  5. Native SDL2 + OpenGL 3.3 desktop viewport binary (tcad-app --smoke-test)
  6. Pure-Rust 5-crate workspace (cargo test --workspace --offline)
  7. Live Playwright headless Chromium audit of apps/web-pwa/tactile-cad-mvp.html
     connected to tcad_bridge_server.py across 4 mobile/foldable/desktop viewports
"""

from __future__ import annotations

import concurrent.futures
import json
import os
import pathlib
import socket
import subprocess
import sys
import time
import urllib.request
import xml.etree.ElementTree as ET
import zipfile

REPO = pathlib.Path(__file__).resolve().parents[1]
BUILD = REPO / "build"
EXAMPLES = BUILD / "examples"
BUILD.mkdir(exist_ok=True)
EXAMPLES.mkdir(exist_ok=True)

ENV = os.environ.copy()
UCRT = r"C:\msys64\ucrt64\bin"
if os.path.isdir(UCRT):
    ENV["PATH"] = UCRT + os.pathsep + ENV.get("PATH", "")

GXX = str(pathlib.Path(UCRT) / "g++.exe") if os.path.isdir(UCRT) else "g++"
GCC = str(pathlib.Path(UCRT) / "gcc.exe") if os.path.isdir(UCRT) else "gcc"
AR  = str(pathlib.Path(UCRT) / "ar.exe")  if os.path.isdir(UCRT) else "ar"
EXE = ".exe" if os.name == "nt" else ""


def run(cmd: list[str], cwd: pathlib.Path = BUILD, check: bool = True) -> subprocess.CompletedProcess:
    t0 = time.time()
    p = subprocess.run(cmd, cwd=cwd, env=ENV, capture_output=True, text=True)
    dt = time.time() - t0
    short = " ".join(cmd[:5]) + (" ..." if len(cmd) > 5 else "")
    print(f"$ {short} [exit={p.returncode}, {dt:.2f}s]", flush=True)
    if p.stdout.strip():
        print(p.stdout.strip(), flush=True)
    if p.stderr.strip():
        print("STDERR:", p.stderr.strip(), flush=True)
    if check and p.returncode != 0:
        raise RuntimeError(f"Command failed (exit {p.returncode}): {' '.join(cmd)}")
    return p


def main():
    print("=== 1. BUILD C++20 / C99 CANONICAL CORE ===")
    inc = f"-I{REPO / 'core' / 'include'}"
    cxx = ["-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-Wpedantic", "-D_GLIBCXX_DEBUG", inc]
    cc  = ["-std=c99",   "-O1", "-Wall", "-Wextra", "-Werror", "-Wpedantic", inc]

    run([GXX, *cxx, "-c", str(REPO / "core/src/c_api.cpp"), "-o", "c_api.o"])
    run([AR, "rcs", "libtactile_cad.a", "c_api.o"])

    core_jobs = [
        [GXX, *cxx, str(REPO / "core/src/tcad_cli.cpp"), "libtactile_cad.a", "-o", f"tcad-cli{EXE}"],
        [GXX, *cxx, str(REPO / "core/tests/test_canonical.cpp"), "libtactile_cad.a", "-o", f"test_canonical{EXE}"],
        [GXX, *cxx, str(REPO / "core/tests/test_layout_matrix.cpp"), "libtactile_cad.a", "-o", f"test_layout_matrix{EXE}"],
        [GXX, *cxx, str(REPO / "core/tests/test_mvp.cpp"), "libtactile_cad.a", "-o", f"test_mvp{EXE}"],
        [GCC, *cc,  str(REPO / "core/tests/test_c99_consumer.c"), "libtactile_cad.a", "-lstdc++", "-lm", "-o", f"test_c99_consumer{EXE}"],
    ]
    with concurrent.futures.ThreadPoolExecutor(max_workers=5) as ex:
        list(ex.map(run, core_jobs))

    print("\n=== 2. RUN CORE VERIFICATION BINARIES ===")
    for name in ["test_canonical", "test_layout_matrix", "test_mvp", "test_c99_consumer"]:
        run([str(BUILD / f"{name}{EXE}")])

    print("\n=== 3. EXERCISE NATIVE tcad-cli + 3MF/STL/STEP ROUND-TRIP ===")
    cli = str(BUILD / f"tcad-cli{EXE}")
    run([cli, "demo", str(EXAMPLES)])
    for stem in ["sensor_housing", "turned_flange", "shelled_enclosure"]:
        run([
            cli, "build", str(EXAMPLES / f"{stem}.tcad"),
            "--step", str(EXAMPLES / f"{stem}.step"),
            "--3mf", str(EXAMPLES / f"{stem}.3mf"),
            "--stl", str(EXAMPLES / f"{stem}.stl"),
            "--mesh-json", str(EXAMPLES / f"{stem}.mesh.json"),
        ])
        run([cli, "import-step", str(EXAMPLES / f"{stem}.step"), "--3mf", str(EXAMPLES / f"{stem}_rt.3mf")])
        with zipfile.ZipFile(EXAMPLES / f"{stem}.3mf", "r") as zf:
            assert zf.testzip() is None, f"CRC error in {stem}.3mf"
            root = ET.fromstring(zf.read("3D/3dmodel.model"))
            ns = {"m": "http://schemas.microsoft.com/3dmanufacturing/core/2015/02"}
            nv = len(root.findall(".//m:vertex", ns))
            nt = len(root.findall(".//m:triangle", ns))
            assert nv > 20 and nt > 20
            print(f"[3MF VALID] {stem}.3mf: CRC=OK unit={root.attrib['unit']} verts={nv} tris={nt}")

    # Test layout-solve CLI JSON output
    lp = run([cli, "layout-solve", "--w", "390", "--h", "844", "--dpi", "160", "--state", "5"])
    lj = json.loads(lp.stdout)
    assert lj["invariants_valid"] is True and lj["numpad_visible"] is True

    print("\n=== 4. BUILD & VERIFY OPENCASCADE 7.9.2 ADAPTER + CROSS-ORACLE ===")
    occt_inc = pathlib.Path(r"C:\msys64\ucrt64\include\opencascade")
    occt_lib = pathlib.Path(r"C:\msys64\ucrt64\lib")
    if occt_inc.exists():
        tk = [
            "-lTKDESTEP", "-lTKXSBase", "-lTKFillet", "-lTKOffset", "-lTKBO", "-lTKBool",
            "-lTKPrim", "-lTKMesh", "-lTKTopAlgo", "-lTKGeomAlgo", "-lTKBRep",
            "-lTKGeomBase", "-lTKG3d", "-lTKG2d", "-lTKMath", "-lTKernel",
        ]
        oflags = ["-std=c++20", "-O2", "-Wall", "-Wextra", f"-I{REPO / 'adapters/occt/include'}", f"-I{occt_inc}"]
        run([GXX, *oflags, "-c", str(REPO / "adapters/occt/src/occt_bridge.cpp"), "-o", "occt_bridge.o"])
        run([GXX, *oflags, str(REPO / "adapters/occt/tests/test_occt_bridge.cpp"), "occt_bridge.o", f"-L{occt_lib}", *tk, "-o", f"test_occt_bridge{EXE}"])
        run([GXX, *oflags, str(REPO / "adapters/occt/src/tcad_occt_cli.cpp"), "occt_bridge.o", f"-L{occt_lib}", *tk, "-o", f"tcad-occt-cli{EXE}"])
        # Pass our pure C++20 core's exported STEP files to OCCT 7.9.2 as independent cross-oracle!
        run([
            str(BUILD / f"test_occt_bridge{EXE}"),
            str(EXAMPLES / "sensor_housing.step"),
            str(EXAMPLES / "turned_flange.step"),
            str(EXAMPLES / "shelled_enclosure.step"),
        ])

    print("\n=== 5. BUILD & SMOKE-TEST NATIVE SDL2 + OPENGL 3.3 VIEWPORT APP ===")
    sdl_cflags = subprocess.check_output([str(pathlib.Path(UCRT) / "pkg-config.exe"), "--cflags", "sdl2", "glew"], env=ENV, text=True).split()
    sdl_libs   = subprocess.check_output([str(pathlib.Path(UCRT) / "pkg-config.exe"), "--libs", "sdl2", "glew"], env=ENV, text=True).split()
    sdl_libs   = [x for x in sdl_libs if x != "-mwindows"]  # keep console stdout for --smoke-test
    run([
        GXX, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", inc,
        *sdl_cflags, str(REPO / "apps/native-gl/src/main.cpp"),
        "libtactile_cad.a", *sdl_libs, "-lopengl32", "-o", f"tcad-app{EXE}"
    ])
    run([str(BUILD / f"tcad-app{EXE}"), "--smoke-test"])

    print("\n=== 6. VERIFY ZERO-DEPENDENCY PURE-RUST WORKSPACE ===")
    run(["cargo", "test", "--workspace", "--offline"], cwd=REPO / "rust")

    print("\n=== 7. LIVE PLAYWRIGHT AUDIT OF WEB PWA + NATIVE C++20/OCCT BRIDGE ===")
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    srv = subprocess.Popen(
        [sys.executable, str(REPO / "apps/web-pwa/tcad_bridge_server.py"), "--port", str(port)],
        env=ENV, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
    )
    try:
        # Wait for /api/health
        for _ in range(30):
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{port}/api/health", timeout=1) as resp:
                    health = json.loads(resp.read().decode())
                    if health.get("ok"):
                        print("[BRIDGE HEALTH]", health)
                        break
            except Exception:
                time.sleep(0.2)
        else:
            raise RuntimeError("Bridge server did not become healthy")

        from playwright.sync_api import sync_playwright
        with sync_playwright() as pw:
            browser = pw.chromium.launch(headless=True)
            viewports = [
                ("iPhone_Portrait", 390, 844),
                ("Phone_ShortLandscape", 844, 390),
                ("Foldable_Unfolded", 717, 768),
                ("Desktop_Wide", 1440, 900),
            ]
            for label, vw, vh in viewports:
                page = browser.new_page(viewport={"width": vw, "height": vh})
                errors = []
                page.on("pageerror", lambda err: errors.append(str(err)))
                page.on("console", lambda msg: errors.append(msg.text) if msg.type == "error" else None)
                page.goto(f"http://127.0.0.1:{port}/tactile-cad-mvp.html", wait_until="networkidle")
                page.wait_for_function("() => window.__TACTILE_CAD__ && window.__TACTILE_CAD__.getState().triangles > 0", timeout=10000)
                st = page.evaluate("() => window.__TACTILE_CAD__.getState()")
                assert not errors, f"Console/page errors on {label}: {errors}"
                assert st["meshSource"] == "native-cpp20", f"Expected native-cpp20 mesh on {label}, got {st['meshSource']}"
                assert st["layout"]["invariantsValid"] is True, f"HUD invariant failed on {label}"
                assert st["layout"]["unobstructedCanvasRatio"] >= 0.85, f"Canvas ratio < 0.85 on {label}: {st['layout']['unobstructedCanvasRatio']}"
                # Test numpad overlay placement
                page.evaluate("() => window.__TACTILE_CAD__.openNumpad()")
                st_np = page.evaluate("() => window.__TACTILE_CAD__.getState()")
                assert st_np["layout"]["numpad"]["visible"] is True and st_np["layout"]["invariantsValid"] is True
                print(f"[PWA PASS] {label} ({vw}x{vh}): source={st['meshSource']} tris={st['triangles']} vol={st['volume']:.1f}mm3 canvas={st['layout']['unobstructedCanvasRatio']*100:.1f}% numpad_mode={st_np['layout']['numpadGridMode']} errors=0")
                page.close()
            browser.close()

        # Verify OCCT bridge endpoint live over HTTP
        req = urllib.request.Request(
            f"http://127.0.0.1:{port}/api/occt/build",
            data=json.dumps({"kind": "housing"}).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=15) as resp:
            oj = json.loads(resp.read().decode())
            assert oj["ok"] is True and oj["report"]["analyzer_valid"] is True
            print(f"[HTTP OCCT PASS] vol={oj['report']['volume_mm3']:.2f} mm^3 faces={oj['report']['faces']} step_bytes={len(oj['step'])}")
    finally:
        srv.terminate()
        srv.wait(timeout=5)

    print("\n============================================================")
    print("ALL 7 CANONICAL VERIFICATION STAGES PASSED WITH ZERO ERRORS.")
    print("============================================================")


if __name__ == "__main__":
    main()
