"""Flatten Hyrule Field's terrain for the OoTBridge Safe Field mod (the "white room" ground).

Terrain = romfs/TerrainArc/HyruleField_02.tscb (index, v0x10d) + HyruleField_02/*.hght tiles (findings 2026-11-22):
- .hght: "TARB" v1 header (u16 1, u16 data offset 20, u32 decompressed size 688244, u32 compressed size) + one zstd
  frame. 62 tiles are "constant" (154 bytes): their data is a neutral pattern (two 130x130 grids of 0x8888 / 0x7777).
- .tscb: one record per tile; the u32 at record+0 is a self-relative pointer to the tile's name string; the floats at
  name-pointer -0x60/-0x5C/-0x58 are the tile's centre x, z and edge (world units of 500 m), and at name-pointer
  +0x30/+0x34 its minimum and maximum height (fraction of the 800 m maximum).
Every tile gets the constant tile's data and every record the same minimum and maximum, so the whole field is one
flat plane (at HEIGHT if tile data is relative to the tile's range, which the constant tiles' min = max = 0 suggest).

    python -I tools/make_flat_terrain.py [height metres] [out mod dir]     (default 150.4 m: where Link stood)
"""
from __future__ import annotations

import re
import struct
import sys
from pathlib import Path

import numpy as np

import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
GAME = _OOTR_GAME
TERRAIN = GAME / "romfs" / "TerrainArc"
NAME = "HyruleField_02"
MAX_HEIGHT = 800.0


def main():
    height_m = float(sys.argv[1]) if len(sys.argv) > 1 else 150.4
    out_mod = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parent.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    h = height_m / MAX_HEIGHT
    tscb = bytearray((TERRAIN / f"{NAME}.tscb").read_bytes())
    names = {m.start(): m.group().decode() for m in re.finditer(rb"[0-9A-F]{10}(?=\x00)", tscb)}
    u = np.frombuffer(bytes(tscb[: len(tscb) // 4 * 4]), "<u4")
    done = set()
    patched = 0
    for i, v in enumerate(u):
        r = i * 4
        n = names.get(r + int(v))
        if not n or n in done:
            continue
        done.add(n)
        x, z, e = struct.unpack_from("<3f", tscb, r - 0x60)
        if not (0.0 <= e <= 16.0 and abs(x) <= 16 and abs(z) <= 16):  # not a tile record
            continue
        struct.pack_into("<2f", tscb, r + 0x30, h, h)
        patched += 1
    src_dir = TERRAIN / NAME
    tiles = sorted(src_dir.glob("*.hght"))
    const = next(p for p in tiles if p.stat().st_size == 154).read_bytes()
    out_dir = out_mod / "romfs" / "TerrainArc"
    (out_dir / NAME).mkdir(parents=True, exist_ok=True)
    (out_dir / f"{NAME}.tscb").write_bytes(bytes(tscb))
    for p in tiles:
        (out_dir / NAME / p.name).write_bytes(const)
    print(f"{patched} tile records set to min = max = {h:.5f} ({height_m} m); {len(tiles)} height tiles made constant "
          f"-> {out_dir}")


if __name__ == "__main__":
    main()
