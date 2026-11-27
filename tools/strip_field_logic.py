"""OoTBridge Safe Field: drop every remaining AI group (level logic) from the field.

make_safe_field.py dropped only the AI groups that referenced a removed actor. 85 survived, because they reference
only the plain Area volumes blank mode keeps, and they still run:
- Gimmick_AreaContact_FallDown / _FallDown_Item: touching the Area counts as falling (void-out, a heart of damage,
  back to the restart point);
- SwapRestartPos (where a fall puts you back), HidingHole_Level_Hole_* (grotto holes), Gimmick_AutoSave (autosave
  zones), NaviChatArea (Navi hints), weather/env prefabs.
On 2026-11-23 Link was voided out at floor height (y 150.4, no drop) beside the old pits at (133, 6.5), (72, 155) and
(155, 182). That was these areas, not holes in the floor. The safe field needs none of this logic.

    python -I tools/strip_field_logic.py [out mod dir]
"""
from __future__ import annotations

import collections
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
    for kind in ("Static", "Dynamic"):
        path = B.banc_path("HyruleField", age, kind, root=out_mod / "romfs")
        doc, _ = B.load(path)
        groups = list(doc.get("AiGroups", []))
        kinds = collections.Counter(str(g.get("Logic", "?")).split("/")[-1].split("_")[0] for g in groups)
        if "AiGroups" in doc:
            doc["AiGroups"] = oead.byml.Array()
        size = B.save(doc, path)
        print(f"{kind}: {len(groups)} AI groups removed {dict(kinds)} -> {size} bytes")


if __name__ == "__main__":
    main()
