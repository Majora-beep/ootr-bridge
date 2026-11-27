"""OoTBridge Safe Field: put back the entrance actor that Longshot's Hyrule Field teleport arrives through.

Longshot's teleport to Hyrule Field (destination 1) arrives at start point "HyruleField_FrontOfLostWoodBridge" with
the generic arrival event Dm_SY_BancChangeArrive. With the field stripped (make_safe_field.py), the arrival never
gave Link back: black screen, Link frozen at the start point (2026-11-23, twice: once at the old start point 13 m up,
once on the floor at the safe spot after make_safe_startpos.py). The arrival looks for the entrance actor named
after its start point, which blank mode had removed.

An entrance is three things in the Banc: the FieldAndDungeonEntranceEventRequestActor (asks for the leave/arrive
events; linked to its DestinationAnchors FieldDungeonEntranceGo and HorsePos), an Area (the trigger zone), and the AI
group Common_FieldDungeonEntranceSet that turns "Link entered the Area" into "leave the field". Only the actor is put
back, without its AI group or its preload anchor (ChangeBancBeforehandAnchor), so walking over the spot can't take
Link out of the field. The actor and its two anchors move with the start point (same offset as in the original), so
the arrival sees the same layout.

    python -I tools/restore_field_entrance.py [out mod dir]      (run after make_safe_startpos.py)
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

NAME = "HyruleField_FrontOfLostWoodBridge"
SAFE = (110.7, 150.9, 90.6)                                                # make_safe_startpos.SAFE
DELTA = (0.0, 0.0, 0.0)  # set in main(): safe spot - the original start point of this age (StartPos.byml)


def moved(t):
    return type(t)([type(t[i])(float(t[i]) + DELTA[i]) for i in range(3)])


def main():
    global DELTA
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    out_mod = Path(args[0]) if args else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    # --child: the child field (2026-11-26: the age switch arrives there through this same entrance)
    age = "Child" if "--child" in sys.argv else "Adult"
    table, _ = B.load(B.ROMFS / "Banc/BancBasedResource/StartPos.byml.zs")
    orig_start = [float(v) for v in table[f"HyruleField_{age}"][NAME]["Trans"]]
    DELTA = tuple(s - o for s, o in zip(SAFE, orig_start))
    print(f"{age}: original start point {[round(v, 2) for v in orig_start]}")
    orig, _ = B.load(B.banc_path("HyruleField", age, "Static"))
    path = B.banc_path("HyruleField", age, "Static", root=out_mod / "romfs")
    doc, _ = B.load(path)
    ent = next(a for a in orig["Actors"]
               if B.name_of(a) == "FieldAndDungeonEntranceEventRequestActor" and str(a.get("Name")) == NAME)
    h = int(ent["Hash"])
    if any(int(a["Hash"]) == h for a in doc["Actors"]):
        print("entrance actor already present; nothing to do")
        return
    link_dsts = {int(l["Dst"]) for l in ent.get("Links", [])}
    present = {int(a["Hash"]): a for a in doc["Actors"]}
    missing = [d for d in link_dsts if d not in present]
    assert not missing, f"linked anchors missing from the safe field: {missing}"
    orig_t = [round(float(v), 2) for v in ent["Translate"]]
    new = ent  # the original document is only read, never saved
    new["Translate"] = moved(ent["Translate"])
    doc["Actors"].append(new)
    for d in link_dsts:
        a = present[d]
        a["Translate"] = moved(a["Translate"])
        print(f"  anchor {a.get('Name', '')}: -> {[round(float(v), 2) for v in a['Translate']]}")
    B.save(doc, path)
    check, _ = B.load(path)
    back = next(a for a in check["Actors"] if int(a["Hash"]) == h)
    print(f"entrance actor {NAME} restored at {[round(float(v), 2) for v in back['Translate']]} "
          f"(original {orig_t}), links {len(back.get('Links', []))}; "
          f"AI group and preload anchor left out -> {path}")


if __name__ == "__main__":
    main()
