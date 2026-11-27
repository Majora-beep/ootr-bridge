"""OoTBridge Safe Field: move every Hyrule Field start point onto the safe spot of the flat floor.

Longshot's teleport to Hyrule Field (destination 1) is the game's own scene change: event HOS_OOT_TELEPORT_EVENT
with NextStartPos "HyruleField_FrontOfLostWoodBridge" and the arrival event Dm_SY_BancChangeArrive (strings in
bin/longshot.exe). The game takes start positions from the precompiled table Banc/BancBasedResource/StartPos.byml
(and its AoC1 copy), not from the scene's Banc StartPos actors. That table still had the original
(198.2, 163.4, 309.6): 13 m above the flat floor, on the field's edge. On 2026-11-23 the teleport dropped Link there
and the arrival stayed on a black screen. Every Hyrule Field entry (adult and child) is moved to SAFE, keeping its
rotation.

    python -I tools/make_safe_startpos.py [out mod dir]
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("oot_banc", HERE / "oot_banc.py")
B = importlib.util.module_from_spec(spec)
spec.loader.exec_module(B)
import oead  # noqa: E402

SAFE = (110.7, 150.9, 90.6)   # where Link lands when the field loads; the treadmill's circle centre
TABLES = ("Banc/BancBasedResource/StartPos.byml.zs", "AoC1/Banc/BancBasedResource/StartPos.byml.zs")


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    out_mod = Path(args[0]) if args else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    age = "Child" if "--child" in sys.argv else "Adult"  # --child: the child field's StartPos actors (2026-11-26)
    for rel in TABLES:
        src = B.ROMFS / rel
        doc, raw = B.load(src)
        version = 4  # these tables are BYML v4 already
        moved = []
        for scene in ("HyruleField_Adult", "HyruleField_Child"):
            for name, entry in doc[scene].items():
                entry["Trans"] = oead.byml.Array([oead.F32(SAFE[0]), oead.F32(SAFE[1]), oead.F32(SAFE[2])])
                moved.append(f"{scene}/{name or '(default)'}")
        out = out_mod / "romfs" / rel
        B.save(doc, out, version=version)
        check, _ = B.load(out)
        t = [float(v) for v in check["HyruleField_Adult"]["HyruleField_FrontOfLostWoodBridge"]["Trans"]]
        same_rest = all(check[k] == doc[k] for k in doc.keys())
        orig, _ = B.load(src)
        others_same = all(check[k] == orig[k] for k in orig.keys() if not k.startswith("HyruleField_"))
        print(f"{rel}: {len(moved)} start points -> {SAFE}; LostWoodBridge now {t}; reload equal: {same_rest}; "
              f"other scenes unchanged: {others_same} -> {out}")
    # the scene's own StartPos actors (already on the floor height) follow, so the two sources agree
    for kind in ("Static", "Dynamic"):
        path = B.banc_path("HyruleField", age, kind, root=out_mod / "romfs")
        doc, _ = B.load(path)
        n = 0
        for a in doc["Actors"]:
            if B.name_of(a).startswith("StartPos") and "Translate" in a:
                t = a["Translate"]
                a["Translate"] = type(t)([type(t[0])(SAFE[0]), type(t[1])(SAFE[1]), type(t[2])(SAFE[2])])
                n += 1
        B.save(doc, path)
        print(f"Banc {kind}: {n} StartPos actors -> {SAFE}")


if __name__ == "__main__":
    main()
