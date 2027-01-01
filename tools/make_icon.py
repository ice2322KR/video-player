#!/usr/bin/env python3
"""Render assets/icon.svg into a multi-size Windows .ico.
Usage: python tools/make_icon.py [output.ico]
Sizes 16-32 use assets/icon-small.svg. If rsvg-convert is missing, keep the committed .ico.
"""
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]

def render(svg: Path, size: int, dest: Path) -> None:
    subprocess.check_call([
        "rsvg-convert", "-w", str(size), "-h", str(size), "-o", str(dest), str(svg)
    ])

def write_ico(pngs, dest: Path) -> None:
    count = len(pngs)
    offset = 6 + 16 * count
    entries = []
    blobs = []
    for size, data in pngs:
        w = 0 if size >= 256 else size
        entries.append(struct.pack("<BBBBHHII", w, w, 0, 0, 1, 32, len(data), offset))
        blobs.append(data)
        offset += len(data)
    dest.write_bytes(struct.pack("<HHH", 0, 1, count) + b"".join(entries) + b"".join(blobs))

def main() -> None:
    root = Path(__file__).resolve().parent.parent
    svg = root / "assets" / "icon.svg"
    small = root / "assets" / "icon-small.svg"
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "assets" / "icon.ico"
    out.parent.mkdir(parents=True, exist_ok=True)
    if shutil.which("rsvg-convert") is None:
        if out.exists():
            print(f"rsvg-convert not found; keeping existing {out}")
            return
        raise SystemExit("rsvg-convert is required to render assets/icon.svg")
    pngs = []
    with tempfile.TemporaryDirectory() as td:
        for size in SIZES:
            png = Path(td) / f"{size}.png"
            render(small if size <= 32 else svg, size, png)
            pngs.append((size, png.read_bytes()))
    write_ico(pngs, out)
    print(f"wrote {out}")

if __name__ == "__main__":
    main()
