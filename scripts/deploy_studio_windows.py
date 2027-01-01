#!/usr/bin/env python3
"""
Deploy the complete runtime DLL & Qt6 plugin closure beside a Windows TactileCAD binary.
Used as a CMake POST_BUILD step and by scripts/build_studio.ps1 so build/tcad-studio.exe
starts from a fresh PowerShell or Explorer with only the normal Windows user PATH.
"""

from __future__ import annotations

import argparse
import collections
import os
import pathlib
import re
import shutil
import subprocess
import sys

DLL_RE = re.compile(r"DLL Name:\s+(\S+)", re.IGNORECASE)

# Windows system DLL prefixes/names that must NOT be copied from MSYS2
SYSTEM_DLLS = {
    "advapi32.dll", "authz.dll", "bcrypt.dll", "bcryptprimitives.dll", "cabinet.dll",
    "cfgmgr32.dll", "comctl32.dll", "comdlg32.dll", "crypt32.dll", "cryptbase.dll",
    "d2d1.dll", "d3d9.dll", "d3d11.dll", "d3d12.dll", "dbghelp.dll", "dcomp.dll",
    "dnsapi.dll", "dwmapi.dll", "dwrite.dll", "dxgi.dll", "gdi32.dll", "gdiplus.dll",
    "glu32.dll", "hid.dll", "imm32.dll", "iphlpapi.dll", "kernel32.dll", "kernelbase.dll",
    "mpr.dll", "msimg32.dll", "msvcrt.dll", "mswsock.dll", "netapi32.dll", "normaliz.dll",
    "ntdll.dll", "ole32.dll", "oleaut32.dll", "opengl32.dll", "powrprof.dll", "propsys.dll",
    "psapi.dll", "rpcrt4.dll", "secur32.dll", "setupapi.dll", "shcore.dll", "shell32.dll",
    "shlwapi.dll", "ucrtbase.dll", "uiautomationcore.dll", "user32.dll", "userenv.dll",
    "uxtheme.dll", "version.dll", "winhttp.dll", "winmm.dll", "winspool.drv", "wldap32.dll",
    "ws2_32.dll", "wsock32.dll", "wtsapi32.dll", "netutils.dll", "srvcli.dll",
    "wkscli.dll", "samcli.dll", "wininet.dll", "pdh.dll", "wevtapi.dll", "ncrypt.dll",
    "cryptsp.dll", "imagehlp.dll", "msvcp_win.dll", "sechost.dll", "combase.dll", "usp10.dll",
}


def is_system_dll(name: str) -> bool:
    low = name.lower()
    if low in SYSTEM_DLLS:
        return True
    return low.startswith(("api-ms-win-", "ext-ms-win-"))


def pe_imports(objdump: str, binary: pathlib.Path) -> list[str]:
    cp = subprocess.run(
        [objdump, "-p", str(binary)],
        capture_output=True,
        text=True,
        check=True,
    )
    return DLL_RE.findall(cp.stdout)


def copy_if_newer(src: pathlib.Path, dst: pathlib.Path) -> bool:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists():
        ss, ds = src.stat(), dst.stat()
        if ss.st_size == ds.st_size and int(ss.st_mtime) <= int(ds.st_mtime):
            return False
    shutil.copy2(src, dst)
    return True


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("exe", type=pathlib.Path, help="Path to built executable (e.g. build/tcad-studio.exe)")
    ap.add_argument("--sysroot-bin", type=pathlib.Path, default=pathlib.Path(r"C:\msys64\ucrt64\bin"))
    args = ap.parse_args()

    exe = args.exe.resolve()
    if not exe.exists():
        print(f"ERROR: executable not found: {exe}", file=sys.stderr)
        return 1

    out_dir = exe.parent
    sys_bin = args.sysroot_bin.resolve()
    if not sys_bin.is_dir():
        print(f"ERROR: sysroot bin directory not found: {sys_bin}", file=sys.stderr)
        return 1

    objdump = str(sys_bin / "objdump.exe")
    windeployqt = sys_bin / "windeployqt6.exe"

    # 1. Deploy Qt6 plugins (platforms/qwindows.dll, styles, imageformats)
    if windeployqt.exists():
        env = os.environ.copy()
        env["PATH"] = str(sys_bin) + os.pathsep + env.get("PATH", "")
        subprocess.run(
            [
                str(windeployqt),
                "--no-translations",
                "--no-opengl-sw",
                "--no-system-d3d-compiler",
                "--dir", str(out_dir),
                str(exe),
            ],
            env=env,
            check=True,
        )
    else:
        # Fallback: copy essential Qt6 platform plugin directly
        qwin = sys_bin.parent / "share" / "qt6" / "plugins" / "platforms" / "qwindows.dll"
        if qwin.exists():
            copy_if_newer(qwin, out_dir / "platforms" / "qwindows.dll")

    # 2. Compute complete transitive non-system DLL closure across exe + sibling test binaries + Qt plugins
    queue: collections.deque[pathlib.Path] = collections.deque([exe])
    for extra_name in ("test_journeys.exe", "test_phase2.exe", "test_session_core.exe"):
        extra_bin = out_dir / extra_name
        if extra_bin.exists():
            queue.append(extra_bin)
    # Always ensure Qt6Test.dll is deployed beside build/ so QtTest suites run from plain PowerShell (R12)
    qt6test_src = sys_bin / "Qt6Test.dll"
    if qt6test_src.exists():
        qt6test_dst = out_dir / "Qt6Test.dll"
        copy_if_newer(qt6test_src, qt6test_dst)
        queue.append(qt6test_dst)
    for sub in ("platforms", "styles", "imageformats", "iconengines"):
        pdir = out_dir / sub
        if pdir.is_dir():
            for dll in pdir.glob("*.dll"):
                queue.append(dll)

    visited: set[str] = set()
    copied = 0
    missing: list[str] = []

    while queue:
        cur = queue.popleft()
        key = str(cur).lower()
        if key in visited:
            continue
        visited.add(key)
        try:
            imports = pe_imports(objdump, cur)
        except subprocess.CalledProcessError:
            continue
        for dll_name in imports:
            if is_system_dll(dll_name):
                continue
            src = sys_bin / dll_name
            if not src.exists():
                # Case-insensitive lookup in sys_bin
                matches = [p for p in sys_bin.glob("*") if p.name.lower() == dll_name.lower()]
                if matches:
                    src = matches[0]
            if not src.exists():
                if dll_name.lower() not in [m.lower() for m in missing]:
                    missing.append(dll_name)
                continue
            dst = out_dir / src.name
            if copy_if_newer(src, dst):
                copied += 1
            if str(dst).lower() not in visited:
                queue.append(dst)

    # 3. Deploy icon assets beside executable so standalone launches always find them (R9)
    repo_icons = pathlib.Path(__file__).resolve().parent.parent / "assets" / "icons"
    if repo_icons.is_dir():
        dst_icons = out_dir / "assets" / "icons"
        dst_icons.mkdir(parents=True, exist_ok=True)
        for ic in repo_icons.iterdir():
            if ic.is_file():
                copy_if_newer(ic, dst_icons / ic.name)

    print(f"[deploy] {exe.name}: scanned {len(visited)} binaries, copied/updated {copied} DLLs into {out_dir}")
    if missing:
        print(f"[deploy] WARNING: unresolved non-system DLLs: {', '.join(missing)}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
