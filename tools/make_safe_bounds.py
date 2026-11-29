"""OoTBridge Safe Field: widen Hyrule Field's VolumeStatsAABB, which is what voids Link out at the map edge.

2026-11-23: the autopilot (map_edges.py) found the void-out edge is an axis-aligned box: x -340.8 .. 247.4,
z -11.5 .. 606.6. romfs/Game/VolumeStatsAABB/HyruleField_<Age>.game__VolumeStatsAABB.bgyml holds
Min (-335, 98, -6), Max (242, 176, 601): the edge is ~5 m outside each face, so going that far outside the
volume-stats box counts as leaving the world. The volume chunks themselves are already empty (make_safe_volumes.py),
so the box is widened to the whole volume grid (9 x 9 chunks of 500 m from -2000), all heights a player can reach.

    python -I tools/make_safe_bounds.py [out mod dir]
"""
from __future__ import annotations

import sys
from pathlib import Path

import oead

HERE = Path(__file__).resolve().parent
import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
SRC = (_OOTR_GAME / r"romfs\Game\VolumeStatsAABB")
MIN = (-1990.0, 0.0, -1990.0)
MAX = (2490.0, 400.0, 2490.0)


def main():
    out_mod = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    out_dir = out_mod / "romfs" / "Game" / "VolumeStatsAABB"
    out_dir.mkdir(parents=True, exist_ok=True)
    for age in ("Adult", "Child"):
        name = f"HyruleField_{age}.game__VolumeStatsAABB.bgyml"
        raw = bytearray((SRC / name).read_bytes())
        version = raw[2]
        raw[2] = min(version, 4)
        doc = oead.byml.from_binary(bytes(raw))
        before = {k: [float(doc[k][a]) for a in ("X", "Y", "Z")] for k in ("Min", "Max")}
        for key, vals in (("Min", MIN), ("Max", MAX)):
            for axis, v in zip(("X", "Y", "Z"), vals):
                doc[key][axis] = oead.F32(v)
        out = bytearray(oead.byml.to_binary(doc, big_endian=False, version=4))
        out[2] = version
        (out_dir / name).write_bytes(bytes(out))
        check = bytearray(out)
        check[2] = 4
        back = oead.byml.from_binary(bytes(check))
        print(f"{age}: {before} -> Min {[float(back['Min'][a]) for a in 'XYZ']} "
              f"Max {[float(back['Max'][a]) for a in 'XYZ']} (BYML v{version}) -> {out_dir / name}")


if __name__ == "__main__":
    main()
