"""Build the "OoTBridge Safe Field" Longshot mod: adult Hyrule Field with nothing that can pull Link away while he
walks Skyrim - no exits, enemies, NPCs, animals, talk/read prompts, events/cutscene triggers, grottos, chests or Navi
hints. Ground, terrain, rocks, trees and invisible boundary walls stay. (docs/WEAPONS.md, "Link's surroundings";
the TwilightBridge "white room" idea, first stage.)

Every reference to a removed actor is cleaned up too: Links (Src/Dst), AI groups that reference one (dropped whole,
their logic would miss an actor), and the SimultaneousGroups / FarDeleteGroups hash lists.

    python -I tools/make_safe_field.py [out mod dir]
default: mod/longshot/OoTBridge Safe Field  (copy that folder into <Longshot>/mods; Longshot loads it at start)
"""
from __future__ import annotations

import collections
import importlib.util
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("oot_banc", HERE / "oot_banc.py")
B = importlib.util.module_from_spec(spec)
spec.loader.exec_module(B)
import oead  # noqa: E402

# --child: the child Hyrule Field (HyruleField_Child_*) instead of the adult one. 2026-11-26, user: "fix the hyrule
# safe field so swapping to child link doesnt cause a black screen": the age switch reloads the field as child at
# HyruleField_FrontOfLostWoodBridge (Dm_SY_BancChangeArrive), and the child scene was never stripped.
SCENE, AGE = "HyruleField", "Child" if "--child" in sys.argv else "Adult"
REMOVE_PREFIXES = (
    "Enemy_", "Npc_", "Animal_",                                           # enemies, NPCs, horses, fish
    "FieldAndDungeonEntranceEventRequestActor",                            # the 9 exits (NextBancParamName...)
    "EventRequestActor", "EventProxyRequestActor", "Dm",                   # events and cutscene triggers
    "Obj_GossipStone", "Obj_SignBoard",                                    # talk / read prompts
    "Obj_Fairy_HidingHole",                                                # grotto holes (lead to other scenes)
    "ChangeBancBeforehandAnchor", "OwnedHorseOverwriteCurrentPositionAnchor",
    "GuaySpawnPosAnchor", "GuayBossSpawnPosAnchor", "StalchildAutoPlacementArea",  # enemy spawners
    "TBox", "Obj_ScarecrowMarker", "AreaCanCallPierre", "MiniGame", "Obj_SinkingLure", "FishAnchor",
    "NaviAnchorAction",                                                    # Navi's "Hey, listen!" hints
)


# "Blank" mode (default since 2026-11-22, user: "wouldn't a completely blank space make more sense?"): keep only
# what nothing can collide with or be stopped by; every solid piece goes (Land_* cliffs/rocks/ruins/trees, objects,
# fences, invisible walls), plus camera/horse zones. The bare terrain (TerrainArc) stays: gentle hills, no walls.
KEEP_PREFIXES = (
    "StartPos", "HrlField", "BGM", "AreaBgmOverrideActor", "LocationArea", "EnvPaletteTimeTableChangeArea",
    "WeatherPaletteChangeArea", "AreaOverwriteEnvParam", "VolumeFogArea", "SoundLocator", "SoundOcclusionArea",
    "PlayerIconMapWarpPosAnchor", "MapIcon", "DestinationAnchor", "AreaCulling", "IndoorAreaBox", "EftLoc",
    "EnvironmentalAnimal",
)
MODE = "blank"


def removable(name: str) -> bool:
    if MODE == "blank":
        return name != "Area" and not name.startswith(KEEP_PREFIXES)
    return name.startswith(REMOVE_PREFIXES)


def u64(v) -> int:
    return int(v)


def main():
    global MODE
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    MODE = "stripped" if "--stripped" in sys.argv else "blank"
    out_mod = Path(args[0]) if args else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    docs = {k: B.load(B.banc_path(SCENE, AGE, k))[0] for k in ("Static", "Dynamic")}
    removed, report = set(), collections.Counter()
    for k, doc in docs.items():
        for a in doc["Actors"]:
            if removable(B.name_of(a)):
                removed.add(u64(a["Hash"]))
                report[B.name_of(a).split("_")[0]] += 1
    stats = {}
    for k, doc in docs.items():
        before = len(doc["Actors"])
        kept = oead.byml.Array()
        links_cut = 0
        for a in doc["Actors"]:
            if u64(a["Hash"]) in removed:
                continue
            if "Links" in a:
                links = oead.byml.Array()
                for l in a["Links"]:
                    if u64(l.get("Dst", 0)) in removed or u64(l.get("Src", 0)) in removed:
                        links_cut += 1
                        continue
                    links.append(l)
                if len(links):
                    a["Links"] = links
                else:
                    del a["Links"]
            kept.append(a)
        doc["Actors"] = kept
        ai_dropped = 0
        if "AiGroups" in doc:
            groups = oead.byml.Array()
            for g in doc["AiGroups"]:
                refs = [u64(r.get("Reference", 0)) for r in g.get("References", [])]
                if any(r in removed for r in refs):
                    ai_dropped += 1
                    continue
                groups.append(g)
            doc["AiGroups"] = groups
        for key in ("SimultaneousGroups", "FarDeleteGroups"):
            if key in doc:
                lists = oead.byml.Array()
                for lst in doc[key]:
                    keep = oead.byml.Array([h for h in lst if u64(h) not in removed])
                    if len(keep):
                        lists.append(keep)
                doc[key] = lists
        out = B.banc_path(SCENE, AGE, k, root=out_mod / "romfs")
        size = B.save(doc, out)
        stats[k] = {"actors": [before, len(kept)], "links_cut": links_cut, "ai_groups_dropped": ai_dropped, "bytes": size}
        print(f"{k}: actors {before} -> {len(kept)}, links cut {links_cut}, AI groups dropped {ai_dropped}, "
              f"{size} bytes -> {out}")
    # check: reload, nothing removed is still referenced anywhere
    dangling = 0
    for k in docs:
        doc = B.load(B.banc_path(SCENE, AGE, k, root=out_mod / "romfs"))[0]
        for a in doc["Actors"]:
            dangling += removable(B.name_of(a))
            for l in a.get("Links", []):
                dangling += u64(l.get("Dst", 0)) in removed or u64(l.get("Src", 0)) in removed
        for g in doc.get("AiGroups", []):
            dangling += any(u64(r.get("Reference", 0)) in removed for r in g.get("References", []))
        for key in ("SimultaneousGroups", "FarDeleteGroups"):
            dangling += sum(u64(h) in removed for lst in doc.get(key, []) for h in lst)
    print("removed:", dict(report.most_common()))
    print("dangling references after reload:", dangling)
    report_name = "OoTBridge_safe_field.json" if AGE == "Adult" else "OoTBridge_safe_field_child.json"
    (out_mod / report_name).write_text(json.dumps({"removed": dict(report), "files": stats}, indent=1))
    (out_mod / "README.txt").write_text(
        "OoTBridge Safe Field (OoT x Skyrim bridge): Hyrule Field (adult and child) without exits, enemies, NPCs, animals, events,\n"
        "grottos, chests, signs or Navi hints, so Link can walk freely while you play Skyrim. Built by\n"
        "X:\\OoTLinkSkyrim\\tools\\make_safe_field.py from your own game files. Remove this folder to get the normal\n"
        "field back (Longshot reads mods at start).\n")


if __name__ == "__main__":
    main()
