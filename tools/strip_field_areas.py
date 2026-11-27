"""OoTBridge Safe Field: remove every plain Area actor (trigger zone) from the field.

2026-11-23: with the field's AI groups gone (strip_field_logic.py) the plain Area zones have no logic left, except
the ones that carry behaviour in their own parameters: 6 autosave zones (Dynamic IsNeedAutoSave /
IsAlwaysAutoSaveWhenEnter; one at (70, 136, 84) beside the spawn) kept saving the game. All 240 are removed, and
any Link that pointed at one.

    python -I tools/strip_field_areas.py [out mod dir]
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


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    out_mod = Path(args[0]) if args else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    age = "Child" if "--child" in sys.argv else "Adult"  # --child: the child field (2026-11-26)
    removed = set()
    docs = {}
    for kind in ("Static", "Dynamic"):
        path = B.banc_path("HyruleField", age, kind, root=out_mod / "romfs")
        doc, _ = B.load(path)
        docs[kind] = (path, doc)
        removed |= {int(a["Hash"]) for a in doc["Actors"] if B.name_of(a) == "Area"}
    for kind, (path, doc) in docs.items():
        kept = oead.byml.Array()
        cut = 0
        for a in doc["Actors"]:
            if int(a["Hash"]) in removed:
                continue
            if "Links" in a:
                links = oead.byml.Array([l for l in a["Links"] if int(l.get("Dst", 0)) not in removed])
                cut += len(a["Links"]) - len(links)
                if len(links):
                    a["Links"] = links
                else:
                    del a["Links"]
            kept.append(a)
        n0 = len(doc["Actors"])
        doc["Actors"] = kept
        for key in ("SimultaneousGroups", "FarDeleteGroups"):
            if key in doc:
                doc[key] = oead.byml.Array([oead.byml.Array([h for h in lst if int(h) not in removed])
                                            for lst in doc[key] if any(int(h) not in removed for h in lst)])
        size = B.save(doc, path)
        print(f"{kind}: {n0} -> {len(kept)} actors ({n0 - len(kept)} Area zones removed, {cut} links cut), {size} bytes")


if __name__ == "__main__":
    main()
