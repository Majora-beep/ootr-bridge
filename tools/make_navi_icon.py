"""The remake's HUD Navi icon for src/navi_hints.inl (user, 2026-11-29: "change the navi UI icon to an actual icon of navi
instead of just the letters typed out"): her "wants to talk" prompt and the badge on her hint window.

    python -I tools/make_navi_icon.py
in:  exported/UI_Common/HUDNaviIcon*.png (tools/bfres2dae/bntxdump.ps1 of the Common bntx, as make_oot_hud.py uses)
out: mod/textures/oot/hud/navi_icon.dds - 768x128 B8G8R8A8, premultiplied alpha, six 128x128 cells (the plugin's
     rects must match), each piece centred in its cell at its own size:
     0 shadow (HUDNaviIconSh_00)          1 body shadow (HUDNaviIcon_BodySh_00)   2 body (HUDNaviIcon_Body_00)
     3 soft glow (HUDNaviIcon_Flare_00)   4 rays (HUDNaviIcon_Flare_01)           5 ring (HUDNaviIcon_Flare_02)
Game-derived: stays local.
"""
from __future__ import annotations

import importlib.util
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
COMMON = ROOT / "exported" / "UI_Common"
OUT = ROOT / "mod" / "textures" / "oot" / "hud" / "navi_icon.dds"
PIECES = ["HUDNaviIconSh_00", "HUDNaviIcon_BodySh_00", "HUDNaviIcon_Body_00", "HUDNaviIcon_Flare_00",
          "HUDNaviIcon_Flare_01", "HUDNaviIcon_Flare_02"]

_spec = importlib.util.spec_from_file_location("hud", ROOT / "tools" / "make_oot_hud.py")
HUD = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(HUD)


def main() -> None:
    atlas = np.zeros((128, 128 * len(PIECES), 4), np.float32)
    for i, name in enumerate(PIECES):
        p = COMMON / f"{name}.png"
        if not p.exists():
            raise SystemExit(f"missing {p} (run bntxdump on the Common bntx first; tools/build_assets.py step ui)")
        im = Image.open(p).convert("RGBA")
        if max(im.size) > 128:
            im.thumbnail((128, 128), Image.LANCZOS)
        a = np.asarray(im).astype(np.float32) / 255
        h, w = a.shape[:2]
        x, y = 128 * i + (128 - w) // 2, (128 - h) // 2
        atlas[y:y + h, x:x + w] = a
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(HUD.dds_bgra(atlas))
    prev = Image.new("RGBA", (atlas.shape[1], 128), (60, 60, 90, 255))
    prev.alpha_composite(Image.fromarray((np.clip(atlas, 0, 1) * 255).astype(np.uint8)))
    prev.convert("RGB").save(ROOT / "exported" / "navi_icon_preview.png")
    print(f"{OUT.name}: {atlas.shape[1]}x128, {len(PIECES)} pieces")


if __name__ == "__main__":
    main()
