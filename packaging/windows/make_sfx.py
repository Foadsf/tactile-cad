#!/usr/bin/env python3
"""Assemble a single-file monolithic self-extracting Windows GUI .exe from stub + portable ZIP."""
from __future__ import annotations

import argparse
import pathlib
import struct


MAGIC = b"TCADSFX1"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--stub", required=True, help="Compiled tcad_sfx_stub.exe")
    ap.add_argument("--zip", required=True, dest="zip_path", help="Portable Windows GUI .zip")
    ap.add_argument("--tag", required=True, help="Version tag e.g. v0.6.0-win-x64")
    ap.add_argument("--out", required=True, help="Output single-file .exe")
    args = ap.parse_args()

    stub_bytes = pathlib.Path(args.stub).read_bytes()
    zip_bytes = pathlib.Path(args.zip_path).read_bytes()
    tag_bytes = args.tag.encode("ascii")[:31].ljust(32, b"\x00")
    footer = struct.pack("<8sQQ32s", MAGIC, len(stub_bytes), len(zip_bytes), tag_bytes)
    assert len(footer) == 56

    out_path = pathlib.Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("wb") as f:
        f.write(stub_bytes)
        f.write(zip_bytes)
        f.write(footer)

    print(
        f"[OK] Built single-file Windows SFX GUI: {out_path} "
        f"(stub={len(stub_bytes)} B, payload={len(zip_bytes)} B, total={out_path.stat().st_size} B)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
