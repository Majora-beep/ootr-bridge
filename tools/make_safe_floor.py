"""OoTBridge Safe Field: an invisible floor under the whole field, so Link can't walk off the map.

Findings 2026-11-23: the field's walkable ground is the flattened terrain (TerrainArc). It ends where Hyrule Field's
boundary cliffs stood and still has the grotto holes. The flat Phive collision from make_flat_collision.py never
collided: baked collision in StaticCompoundBody chunks belongs to placed actors (Phive.Placement.ID), and the empty
outer-ring template references none. The user wants no scene-change teleport ("it causes Link to play certain
animations"), so the floor itself must not end.

This tiles FldObj_AirWall_Player plates (a 4 x 4 x 4 m box standing on its base point; layer GroundHighRes, hits
only the player) scaled flat, with no Phive.Placement (so the actor makes its own body at runtime instead of looking
for a baked one). Their tops sit 5 cm ABOVE the terrain, so Link always walks on the plates: with the plates 5 cm below, the step
down at a terrain hole made him hop, and the game started its fell-into-a-pit sequence.

    python -I tools/make_safe_floor.py [out mod dir] [--remove]
NOT IN USE: the plates never collided (2026-11-23); --remove takes them out of the field.
"""
from __future__ import annotations

import hashlib
import importlib.util
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("oot_banc", HERE / "oot_banc.py")
B = importlib.util.module_from_spec(spec)
spec.loader.exec_module(B)
import oead  # noqa: E402

ACTOR = "FldObj_AirWall_Player"
BOX = 4.0                   # the shape's size at scale 1 (half extents 2, offset +2 in y: stands on its base)
FLOOR, DROP = 150.4, -0.05  # floor height; plate tops this far below it (negative: above; 2026-11-23 a 5 cm step down at a hole edge made Link hop, and the game voided him out)
TILE, THICK = 125.0, 1.0    # plate size and thickness (m)
CENTRE = (110.7, 90.6)      # the field's spawn
REACH = 1000.0              # metres covered in every direction from the centre


def plate_hash(i: int, j: int) -> int:
    return int.from_bytes(hashlib.sha256(f"OoTBridgeFloor/{i}/{j}".encode()).digest()[:8], "little")


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    out_mod = Path(args[0]) if args else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    path = B.banc_path("HyruleField", "Adult", "Dynamic", root=out_mod / "romfs")
    doc, _ = B.load(path)
    n = int(round(2 * REACH / TILE))
    ours = {plate_hash(i, j) for i in range(n) for j in range(n)}
    kept = oead.byml.Array([a for a in doc["Actors"] if int(a["Hash"]) not in ours])
    if "--remove" in sys.argv:
        # 2026-11-23: these plates never collided (loose FldObj_AirWall actors get no physics body; the game memory
        # held only their placement record). The map edge was the scene's VolumeStatsAABB (make_safe_bounds.py).
        removed = len(doc["Actors"]) - len(kept)
        doc["Actors"] = kept
        size = B.save(doc, path)
        print(f"{removed} floor plates removed; Dynamic banc {size} bytes -> {path}")
        return
    taken = set()
    for kind in ("Static", "Dynamic"):
        d, _ = B.load(B.banc_path("HyruleField", "Adult", kind, root=out_mod / "romfs"))
        taken |= {int(a["Hash"]) for a in d["Actors"]}
    assert not (taken - ours) & ours, "hash collision with an existing actor"
    s_xz, s_y = TILE / BOX, THICK / BOX
    y = FLOOR - DROP - THICK
    x0, z0 = CENTRE[0] - REACH + TILE / 2, CENTRE[1] - REACH + TILE / 2
    for i in range(n):
        for j in range(n):
            h = plate_hash(i, j)
            a = oead.byml.Hash()
            a["Gyaml"] = ACTOR
            a["Hash"] = oead.U64(h)
            a["SRTHash"] = oead.U32(h & 0xFFFFFFFF)
            a["Rotate"] = oead.byml.Array([oead.F32(0.0)] * 3)
            a["Scale"] = oead.byml.Array([oead.F32(s_xz), oead.F32(s_y), oead.F32(s_xz)])
            a["Translate"] = oead.byml.Array([oead.F32(x0 + i * TILE), oead.F32(y), oead.F32(z0 + j * TILE)])
            kept.append(a)
    doc["Actors"] = kept
    size = B.save(doc, path)
    print(f"{n * n} floor plates ({TILE:.0f} m, {THICK:.0f} m thick, top at {FLOOR - DROP:.2f} m) covering "
          f"x {CENTRE[0] - REACH:.0f}..{CENTRE[0] + REACH:.0f}, z {CENTRE[1] - REACH:.0f}..{CENTRE[1] + REACH:.0f}; "
          f"Dynamic banc {size} bytes -> {path}")


if __name__ == "__main__":
    main()

