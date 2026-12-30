#!/usr/bin/env python3
"""
TactileCAD Local Native Bridge Server (Zero-Dependency Python stdlib).

Serves apps/web-pwa/ locally AND exposes REST JSON endpoints backed by the
real compiled C++20 DCEL core (tcad-cli) and opt-in OpenCASCADE 7.9.2 binary
(tcad-occt-cli), enabling real B-Rep rebuilds, OCCT 3D booleans/fillets,
STEP AP242 validation, 3MF/STL export, and C++20 LayoutSolver queries
directly from any phone, tablet, or desktop browser.
"""

from __future__ import annotations

import argparse
import http.server
import json
import os
import pathlib
import subprocess
import tempfile
import urllib.parse

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
WEB_DIR = pathlib.Path(__file__).resolve().parent
BUILD_DIR = REPO_ROOT / "build"


def find_exe(name: str) -> pathlib.Path | None:
    for cand in [BUILD_DIR / f"{name}.exe", BUILD_DIR / name, REPO_ROOT / "core" / f"{name}.exe", REPO_ROOT / "core" / name]:
        if cand.exists():
            return cand
    return None


def make_env() -> dict[str, str]:
    env = os.environ.copy()
    ucrt = r"C:\msys64\ucrt64\bin"
    if os.path.isdir(ucrt) and ucrt not in env.get("PATH", ""):
        env["PATH"] = ucrt + os.pathsep + env.get("PATH", "")
    return env


class TactileHandler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=str(WEB_DIR), **kwargs)

    def _send_json(self, code: int, payload: dict):
        body = json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(body)

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.end_headers()

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path == "/api/health":
            cli = find_exe("tcad-cli")
            occt = find_exe("tcad-occt-cli")
            wasm_f = BUILD_DIR / "tcad_wasm.wasm"
            return self._send_json(200, {
                "ok": True,
                "tcad_cli": str(cli) if cli else None,
                "tcad_occt_cli": str(occt) if occt else None,
                "tcad_wasm": str(wasm_f) if wasm_f.exists() else None,
            })
        if parsed.path in ("/tcad_wasm.wasm", "/tcad_core.wasm", "/tcad_core.js"):
            fname = parsed.path.lstrip("/")
            cand = BUILD_DIR / fname
            if not cand.exists():
                cand = WEB_DIR / fname
            if cand.exists():
                data = cand.read_bytes()
                ctype = "application/javascript; charset=utf-8" if fname.endswith(".js") else "application/wasm"
                self.send_response(200)
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Access-Control-Allow-Origin", "*")
                self.end_headers()
                self.wfile.write(data)
                return
            if fname == "tcad_core.js":
                stub = b"/* optional client-side Emscripten core not built on this host */\n"
                self.send_response(200)
                self.send_header("Content-Type", "application/javascript; charset=utf-8")
                self.send_header("Content-Length", str(len(stub)))
                self.end_headers()
                self.wfile.write(stub)
                return
            return self._send_json(404, {"ok": False, "error": f"{fname} not built"})
        if parsed.path == "/":
            self.path = "/tactile-cad-mvp.html"
        return super().do_GET()

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length > 0 else b"{}"
        try:
            body = json.loads(raw.decode("utf-8"))
        except Exception as ex:
            return self._send_json(400, {"ok": False, "error": f"Invalid JSON: {ex}"})

        if parsed.path == "/api/build":
            cli = find_exe("tcad-cli")
            if not cli:
                return self._send_json(503, {"ok": False, "error": "tcad-cli binary not built"})
            tcad_json = body.get("tcad_json")
            if not isinstance(tcad_json, str):
                tcad_json = json.dumps(body.get("project", body), indent=2)
            tol = float(body.get("tol", 0.02))
            with tempfile.TemporaryDirectory() as td:
                tdp = pathlib.Path(td)
                in_f = tdp / "part.tcad"
                mesh_f = tdp / "mesh.json"
                step_f = tdp / "part.step"
                in_f.write_text(tcad_json, encoding="utf-8")
                p = subprocess.run(
                    [str(cli), "build", str(in_f), "--mesh-json", str(mesh_f), "--step", str(step_f), "--tol", str(tol)],
                    env=make_env(), capture_output=True, text=True, timeout=30
                )
                if p.returncode != 0:
                    return self._send_json(422, {"ok": False, "stdout": p.stdout, "stderr": p.stderr})
                mesh = json.loads(mesh_f.read_text(encoding="utf-8"))
                step_txt = step_f.read_text(encoding="utf-8")
                return self._send_json(200, {"ok": True, "mesh": mesh, "step": step_txt, "log": p.stdout})

        if parsed.path == "/api/import-step":
            cli = find_exe("tcad-cli")
            if not cli:
                return self._send_json(503, {"ok": False, "error": "tcad-cli binary not built"})
            step_text = body.get("step_text", "")
            if not step_text:
                return self._send_json(400, {"ok": False, "error": "Missing step_text"})
            with tempfile.TemporaryDirectory() as td:
                tdp = pathlib.Path(td)
                in_f = tdp / "imported.step"
                mesh_f = tdp / "imported.mesh.json"
                in_f.write_text(step_text, encoding="utf-8")
                p = subprocess.run(
                    [str(cli), "import-step", str(in_f), "--mesh-json", str(mesh_f)],
                    env=make_env(), capture_output=True, text=True, timeout=30
                )
                if p.returncode != 0:
                    return self._send_json(422, {"ok": False, "stdout": p.stdout, "stderr": p.stderr})
                return self._send_json(200, {"ok": True, "mesh": json.loads(mesh_f.read_text(encoding="utf-8")), "log": p.stdout})

        if parsed.path == "/api/solve-sketch":
            cli = find_exe("tcad-cli")
            if not cli:
                return self._send_json(503, {"ok": False, "error": "tcad-cli binary not built"})
            cmd = [
                str(cli), "solve-sketch",
                "--kind", str(body.get("kind", "rect")),
                "--cx", str(body.get("cx", 40.0)),
                "--cy", str(body.get("cy", 25.0)),
                "--w", str(body.get("w_or_r", 20.0)),
                "--h", str(body.get("h", 14.0)),
            ]
            if body.get("free_origin"):
                cmd.append("--free-origin")
            if body.get("free_dims"):
                cmd.append("--free-dims")
            if body.get("redundant"):
                cmd.append("--redundant")
            p = subprocess.run(cmd, env=make_env(), capture_output=True, text=True, timeout=10)
            if p.returncode != 0:
                return self._send_json(422, {"ok": False, "stderr": p.stderr, "stdout": p.stdout})
            return self._send_json(200, {"ok": True, "report": json.loads(p.stdout)})

        if parsed.path == "/api/solve-sketch-graph":
            cli = find_exe("tcad-cli")
            if not cli:
                return self._send_json(503, {"ok": False, "error": "tcad-cli binary not built"})
            with tempfile.TemporaryDirectory() as td:
                in_f = pathlib.Path(td) / "sketch.json"
                in_f.write_text(json.dumps(body), encoding="utf-8")
                p = subprocess.run([str(cli), "solve-sketch-graph", str(in_f)], env=make_env(), capture_output=True, text=True, timeout=10)
                if p.returncode != 0:
                    return self._send_json(422, {"ok": False, "stderr": p.stderr, "stdout": p.stdout})
                return self._send_json(200, {"ok": True, "report": json.loads(p.stdout)})

        if parsed.path in ("/api/export-2d", "/api/export-hlr-svg"):
            cli = find_exe("tcad-cli")
            if not cli:
                return self._send_json(503, {"ok": False, "error": "tcad-cli binary not built"})
            tcad_json = body.get("tcad_json") or json.dumps(body.get("project", body), indent=2)
            with tempfile.TemporaryDirectory() as td:
                tdp = pathlib.Path(td)
                in_f = tdp / "part.tcad"
                dxf_f = tdp / "part.dxf"
                svg_f = tdp / "part.svg"
                in_f.write_text(tcad_json, encoding="utf-8")
                p = subprocess.run(
                    [str(cli), "build", str(in_f), "--dxf", str(dxf_f), "--svg", str(svg_f)],
                    env=make_env(), capture_output=True, text=True, timeout=30
                )
                if p.returncode != 0:
                    return self._send_json(422, {"ok": False, "stderr": p.stderr, "stdout": p.stdout})
                return self._send_json(200, {
                    "ok": True,
                    "dxf": dxf_f.read_text(encoding="utf-8"),
                    "svg": svg_f.read_text(encoding="utf-8"),
                })

        if parsed.path == "/api/layout":
            cli = find_exe("tcad-cli")
            if not cli:
                return self._send_json(503, {"ok": False, "error": "tcad-cli binary not built"})
            cmd = [
                str(cli), "layout-solve",
                "--w", str(body.get("width_px", 390)),
                "--h", str(body.get("height_px", 844)),
                "--dpi", str(body.get("dpi", 160)),
                "--state", str(body.get("state", 0)),
                "--detent", str(body.get("detent", 0)),
                "--modality", str(body.get("modality", 0)),
                "--hand", str(body.get("handedness", 0)),
                "--font", str(body.get("font_scale", 1.0)),
                "--sel-count", str(body.get("selection_count", 0)),
                "--topo", str(body.get("primary_topo_kind", 0)),
            ]
            p = subprocess.run(cmd, env=make_env(), capture_output=True, text=True, timeout=10)
            if p.returncode != 0:
                return self._send_json(422, {"ok": False, "stderr": p.stderr, "stdout": p.stdout})
            return self._send_json(200, {"ok": True, "layout": json.loads(p.stdout)})

        if parsed.path == "/api/occt/eval":
            occt = find_exe("tcad-occt-cli")
            if not occt:
                return self._send_json(503, {"ok": False, "error": "tcad-occt-cli binary not built"})
            tcad_json = body.get("tcad_json")
            if not isinstance(tcad_json, str):
                tcad_json = json.dumps(body.get("project", body), indent=2)
            defl = float(body.get("deflection", 0.05))
            with tempfile.TemporaryDirectory() as td:
                tdp = pathlib.Path(td)
                in_f = tdp / "part.tcad"
                step_f = tdp / "part.step"
                mesh_f = tdp / "part.mesh.json"
                in_f.write_text(tcad_json, encoding="utf-8")
                p = subprocess.run(
                    [str(occt), "eval", str(in_f), "--step", str(step_f), "--mesh-json", str(mesh_f), "--deflection", str(defl)],
                    env=make_env(), capture_output=True, text=True, timeout=30
                )
                if p.returncode != 0:
                    return self._send_json(422, {"ok": False, "stderr": p.stderr, "stdout": p.stdout})
                json_line = next((ln.strip() for ln in reversed(p.stdout.splitlines()) if ln.strip().startswith("{")), "")
                if not json_line:
                    return self._send_json(500, {"ok": False, "error": "No JSON report from tcad-occt-cli", "stdout": p.stdout})
                return self._send_json(200, {
                    "ok": True,
                    "report": json.loads(json_line),
                    "mesh": json.loads(mesh_f.read_text(encoding="utf-8")),
                    "step": step_f.read_text(encoding="utf-8"),
                })

        if parsed.path == "/api/occt/build":
            occt = find_exe("tcad-occt-cli")
            if not occt:
                return self._send_json(503, {"ok": False, "error": "tcad-occt-cli binary not built"})
            kind = body.get("kind", "housing")
            if kind not in ("housing", "shell", "flange"):
                return self._send_json(400, {"ok": False, "error": "kind must be housing|shell|flange"})
            with tempfile.TemporaryDirectory() as td:
                step_f = pathlib.Path(td) / f"{kind}.step"
                mesh_f = pathlib.Path(td) / f"{kind}.mesh.json"
                cmd = [str(occt), kind, "--step", str(step_f), "--mesh-json", str(mesh_f)]
                for k in ("w", "d", "h", "fillet", "pocket", "hole", "wall", "rim-fillet"):
                    if k in body:
                        cmd += [f"--{k}", str(body[k])]
                p = subprocess.run(cmd, env=make_env(), capture_output=True, text=True, timeout=30)
                if p.returncode != 0:
                    return self._send_json(422, {"ok": False, "stderr": p.stderr, "stdout": p.stdout})
                json_line = next((ln.strip() for ln in reversed(p.stdout.splitlines()) if ln.strip().startswith("{")), "")
                if not json_line:
                    return self._send_json(500, {"ok": False, "error": "No JSON report from tcad-occt-cli", "stdout": p.stdout})
                return self._send_json(200, {
                    "ok": True,
                    "report": json.loads(json_line),
                    "mesh": json.loads(mesh_f.read_text(encoding="utf-8")),
                    "step": step_f.read_text(encoding="utf-8"),
                })

        if parsed.path == "/api/pmi/audit":
            cli = find_exe("tcad-cli")
            if not cli:
                return self._send_json(503, {"ok": False, "error": "tcad-cli binary not built"})
            tcad_json = body.get("tcad_json") or json.dumps(body.get("project", body), indent=2)
            with tempfile.TemporaryDirectory() as td:
                in_f = pathlib.Path(td) / "part.tcad"
                in_f.write_text(tcad_json, encoding="utf-8")
                p = subprocess.run([str(cli), "pmi-audit", str(in_f)], env=make_env(), capture_output=True, text=True, timeout=20)
                if p.returncode != 0:
                    return self._send_json(422, {"ok": False, "stderr": p.stderr, "stdout": p.stdout})
                return self._send_json(200, {"ok": True, "audit": json.loads(p.stdout)})

        if parsed.path == "/api/pmi/iso286":
            cli = find_exe("tcad-cli")
            if not cli:
                return self._send_json(503, {"ok": False, "error": "tcad-cli binary not built"})
            nom = float(body.get("nominal_mm", 8.0))
            fit = str(body.get("fit_spec", "H7/g6"))
            p = subprocess.run([str(cli), "iso286", str(nom), fit], env=make_env(), capture_output=True, text=True, timeout=10)
            if p.returncode != 0:
                return self._send_json(422, {"ok": False, "stderr": p.stderr, "stdout": p.stdout})
            return self._send_json(200, {"ok": True, "fit": json.loads(p.stdout)})

        return self._send_json(404, {"ok": False, "error": f"Unknown route: {parsed.path}"})


def main():
    ap = argparse.ArgumentParser(description="TactileCAD local PWA + native C++20/OCCT bridge server")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8765)
    args = ap.parse_args()
    srv = http.server.ThreadingHTTPServer((args.host, args.port), TactileHandler)
    print(f"TactileCAD Bridge serving http://{args.host}:{args.port}/ (Ctrl+C to stop)", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
