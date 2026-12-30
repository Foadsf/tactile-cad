#!/usr/bin/env python3
"""
Bootstrap pinned FLOSS macOS cross-build toolchain (Zig 0.16, rcodesign, libdmg-hfsplus)
on Linux or Windows runners (zero Mac, zero Xcode, zero Apple SDK).

Adapted from Foadsf/floss-macos-gui-mwe (MIT).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import platform
import shutil
import subprocess
import sys
import tarfile
import tomllib
import urllib.request
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
TOOLS = ROOT / ".macos-tools"


def host() -> str:
    machine = platform.machine().lower()
    arch = {"amd64": "x86_64", "x86_64": "x86_64"}.get(machine)
    system = {"linux": "linux", "windows": "windows"}.get(platform.system().lower())
    if not arch or not system:
        sys.exit(f"unsupported build host: {platform.system()} {platform.machine()}")
    return f"{system}-{arch}"


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(name: str, spec: dict, dest: Path) -> Path:
    archive = TOOLS / "downloads" / spec["url"].rsplit("/", 1)[-1]
    archive.parent.mkdir(parents=True, exist_ok=True)
    if not archive.exists() or sha256(archive) != spec["sha256"]:
        print(f"  downloading {spec['url']}", flush=True)
        req = urllib.request.Request(spec["url"], headers={"User-Agent": "tactile-cad-macos-bootstrap"})
        with urllib.request.urlopen(req, timeout=300) as r, open(archive, "wb") as f:
            shutil.copyfileobj(r, f)
    got = sha256(archive)
    if got != spec["sha256"]:
        archive.unlink()
        sys.exit(f"{name}: SHA-256 mismatch\n  expected {spec['sha256']}\n  got      {got}")
    binary = dest / spec["bin"]
    if not binary.exists():
        dest.mkdir(parents=True, exist_ok=True)
        if archive.name.endswith(".zip"):
            with zipfile.ZipFile(archive) as z:
                z.extractall(dest)
        else:
            with tarfile.open(archive) as t:
                t.extractall(dest, filter="data")
        binary.chmod(binary.stat().st_mode | 0o111)
    print(f"  {name}: {binary}", flush=True)
    return binary


def build_libdmg(spec: dict) -> dict:
    src = TOOLS / "libdmg-hfsplus"
    out = {"dmg": src / "build" / "dmg" / "dmg", "hfsplus": src / "build" / "hfs" / "hfsplus"}
    if all(p.exists() for p in out.values()):
        print(f"  libdmg-hfsplus: {src} (cached)", flush=True)
        return {k: str(v) for k, v in out.items()}
    if not src.exists():
        subprocess.run(["git", "clone", "--quiet", spec["repo"], str(src)], check=True)
    subprocess.run(["git", "-C", str(src), "checkout", "--quiet", spec["commit"]], check=True)
    for cmd in (
        ["cmake", "-S", str(src), "-B", str(src / "build"), "-DCMAKE_BUILD_TYPE=Release"],
        ["cmake", "--build", str(src / "build"), "--target", "dmg-bin", "hfsplus", "-j", "4"],
    ):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            sys.exit(f"{' '.join(cmd)} failed:\n{r.stdout[-3000:]}\n{r.stderr[-3000:]}")
    print(f"  libdmg-hfsplus: built {spec['commit'][:12]}", flush=True)
    return {k: str(v) for k, v in out.items()}


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dmg", action="store_true", help="also build libdmg-hfsplus (Linux only)")
    args = ap.parse_args()

    spec = tomllib.loads((HERE / "toolchain.toml").read_text(encoding="utf-8"))
    h = host()
    print(f"bootstrap macOS cross-toolchain for {h}", flush=True)
    found = {"host": h}
    for name in ("zig", "rcodesign"):
        found[name] = str(fetch(name, spec[name][h], TOOLS / f"{name}-{spec[name]['version']}"))
        found[f"{name}_version"] = spec[name]["version"]
    if args.dmg:
        if not h.startswith("linux"):
            sys.exit("--dmg requires Linux with hfsprogs")
        found.update(build_libdmg(spec["libdmg-hfsplus"]))
        pylib = TOOLS / "pylib"
        if not (pylib / "ds_store").exists():
            subprocess.run(
                [sys.executable, "-m", "pip", "install", "--quiet", "--disable-pip-version-check",
                 "--no-deps", "--require-hashes", "--only-binary", ":all:", "--target", str(pylib),
                 "-r", str(HERE / "requirements-dmg.txt")],
                check=True,
            )
        found["pylib"] = str(pylib)
    TOOLS.mkdir(exist_ok=True)
    (TOOLS / "tools.json").write_text(json.dumps(found, indent=2), encoding="utf-8")
    print(f"wrote {TOOLS / 'tools.json'}", flush=True)


if __name__ == "__main__":
    main()
