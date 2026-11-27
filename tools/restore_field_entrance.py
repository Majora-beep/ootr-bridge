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


def restore(doc, orig, table_scene, name, moved_anchors) -> str:
    """Put one entrance actor back beside the safe spawn (same offset from its start point as in the original), with
    its DestinationAnchors moved along. Returns what happened."""
    global DELTA
    ent = next((a for a in orig["Actors"]
                if B.name_of(a) == "FieldAndDungeonEntranceEventRequestActor" and str(a.get("Name")) == name), None)
    if ent is None:
        return "not in the original field"
    h = int(ent["Hash"])
    if any(int(a["Hash"]) == h for a in doc["Actors"]):
        return "already present"
    start = table_scene.get(name)
    origin = [float(v) for v in start["Trans"]] if start is not None else [float(v) for v in ent["Translate"]]
    DELTA = tuple(s_ - o for s_, o in zip(SAFE, origin))
    link_dsts = {int(l["Dst"]) for l in ent.get("Links", [])}
    present = {int(a["Hash"]): a for a in doc["Actors"]}
    missing = [d for d in link_dsts if d not in present]
    if missing:
        return f"linked anchors missing {missing}; left out"
    ent["Translate"] = moved(ent["Translate"])  # the original document is only read, never saved
    doc["Actors"].append(ent)
    for d in link_dsts:
        if d in moved_anchors:
            continue
        moved_anchors.add(d)
        present[d]["Translate"] = moved(present[d]["Translate"])
    return f"restored at {[round(float(v), 2) for v in ent['Translate']]}" + ("" if start is not None else " (no start point: on the spot)")


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    out_mod = Path(args[0]) if args else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    # --child: the child field (2026-11-26: the age switch arrives there through this same entrance)
    age = "Child" if "--child" in sys.argv else "Adult"
    # --all: every entrance, not only the teleport's (2026-11-27, user: saves outside the field, "when i try to enter
    # hyrule field now my game gets a blackscreen" - walking in from the Market arrives through the Market's entrance,
    # which blank mode had removed, and the arrival never ends)
    table, _ = B.load(B.ROMFS / "Banc/BancBasedResource/StartPos.byml.zs")
    scene = table[f"HyruleField_{age}"]
    orig, _ = B.load(B.banc_path("HyruleField", age, "Static"))
    path = B.banc_path("HyruleField", age, "Static", root=out_mod / "romfs")
    doc, _ = B.load(path)
    names = [str(a.get("Name")) for a in orig["Actors"] if B.name_of(a) == "FieldAndDungeonEntranceEventRequestActor"]
    if "--all" not in sys.argv:
        names = [NAME]
    moved_anchors: set[int] = set()
    for name in names:
        print(f"  {age} {name}: {restore(doc, orig, scene, name, moved_anchors)}")
    B.save(doc, path)
    check, _ = B.load(path)
    n = sum(1 for a in check["Actors"] if B.name_of(a) == "FieldAndDungeonEntranceEventRequestActor")
    print(f"{age}: {n} entrance actors in the safe field (AI groups and preload anchors left out) -> {path}")


if __name__ == "__main__":
    main()
