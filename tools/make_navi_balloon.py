"""The remake's Navi speech balloon for her little comments in Skyrim (src/navi_comments.inl; user, 2026-11-29: "have
navi make little comments when certain things happen in skyrim like she does in oot with the speech bubbles").

    python -I tools/make_navi_balloon.py
in:  exported/UI_Common/BalloonWindowNavi_00.png (the fill) and BalloonWindowNaviGlow_00.png (its glowing edge) - the
     pieces of the remake's PaBalloonMessage_00 layout (Common.blarc: W_NaviBase_00, W_NaviBaseGlow_00), white, tinted
     when drawn
out: mod/textures/oot/hud/navi_balloon.dds - 512x128 B8G8R8A8 premultiplied: fill at (0,0), edge at (256,0), each
     171x117 as in the remake. The plugin draws it in three slices (left cap with the tail 0-60, middle 60-112
     stretched to the text, right cap 112-171); the tail's tip is at (35, 103).
Game-derived: stays local.
"""
from __future__ import annotations

import importlib.util
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
COMMON = ROOT / "exported" / "UI_Common"
OUT = ROOT / "mod" / "textures" / "oot" / "hud" / "navi_balloon.dds"

_spec = importlib.util.spec_from_file_location("hud", ROOT / "tools" / "make_oot_hud.py")
HUD = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(HUD)


def main() -> None:
    atlas = np.zeros((128, 512, 4), np.float32)
    for x, name in ((0, "BalloonWindowNavi_00"), (256, "BalloonWindowNaviGlow_00")):
        p = COMMON / f"{name}.png"
        if not p.exists():
            raise SystemExit(f"missing {p} (run bntxdump on the Common bntx first; tools/build_assets.py step ui)")
        a = np.asarray(Image.open(p).convert("RGBA")).astype(np.float32) / 255
        if a.shape[:2] != (117, 171):
            raise SystemExit(f"{name} is {a.shape[1]}x{a.shape[0]}, the plugin expects 171x117")
        atlas[0:117, x:x + 171] = a
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(HUD.dds_bgra(atlas))
    print(f"{OUT.name}: 512x128")


if __name__ == "__main__":
    main()
