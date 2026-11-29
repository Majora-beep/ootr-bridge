"""Build Epona's carrot sprites (the spur gauge the Skyrim plugin shows while Link rides a horse), from the remake's own
HUD pieces.

    python -I tools/make_horse_hud.py
in:  exported/UI_Common/HorseGauge*.png (tools/bfres2dae/bntxdump.ps1 of UI/Layout2Archive/Common...bntx, as for
     tools/make_hud_hearts.py)
out: mod/textures/oot/hud/carrots.dds - 2 tiles of 128x128 side by side: a carrot ready, a carrot spent.
     Uncompressed B8G8R8A8 with premultiplied alpha (DirectXTK SpriteBatch's default blend), sRGB values as stored.

Each tile, bottom to top: the soft shadow (HorseGaugeIconSh_00, black, 55%), the dark base (HorseGaugeIconBase_00
darkened), then for a ready carrot the coloured carrot (HorseGaugeIcon_00) and the white outline
(HorseGaugeIconOutline_00); a spent carrot keeps only the base and a dim outline.
"""
from __future__ import annotations

from pathlib import Path

import numpy as np
from PIL import Image

import importlib.util as _ilu  # noqa: E402  (run with python -I: no script dir on sys.path)
_hspec = _ilu.spec_from_file_location("make_hud_hearts", Path(__file__).resolve().parent / "make_hud_hearts.py")
_hearts = _ilu.module_from_spec(_hspec)
_hspec.loader.exec_module(_hearts)
over, write_dds_bgra = _hearts.over, _hearts.write_dds_bgra

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "exported" / "UI_Common"
OUT = ROOT / "mod" / "textures" / "oot" / "hud" / "carrots.dds"
TILE = 128


def load(name: str) -> np.ndarray:
    im = Image.open(SRC / f"{name}.png").convert("RGBA")
    if im.size != (TILE, TILE):
        im = im.resize((TILE, TILE), Image.LANCZOS)
    return np.asarray(im).astype(np.float32) / 255


def main() -> None:
    icon, base, outline, shadow = (load("HorseGaugeIcon_00"), load("HorseGaugeIconBase_00"),
                                   load("HorseGaugeIconOutline_00"), load("HorseGaugeIconSh_00"))
    tiles = []
    for ready in (True, False):
        t = np.zeros_like(icon)
        s = shadow.copy()
        s[..., :3] = 0
        s[..., 3] *= 0.55
        t = over(t, s)
        b = base.copy()
        b[..., :3] *= 0.3
        b[..., 3] *= 0.85
        t = over(t, b)
        o = outline.copy()
        if ready:
            t = over(t, icon)
        else:
            o[..., 3] *= 0.45
        t = over(t, o)
        tiles.append(t)
    atlas = np.concatenate(tiles, axis=1)
    atlas[..., :3] *= atlas[..., 3:4]  # premultiplied alpha
    OUT.parent.mkdir(parents=True, exist_ok=True)
    write_dds_bgra(OUT, atlas)
    Image.fromarray((np.clip(atlas, 0, 1) * 255).astype(np.uint8)).save(OUT.with_suffix(".preview.png"))
    print(f"wrote {OUT} ({atlas.shape[1]}x{atlas.shape[0]})")


if __name__ == "__main__":
    main()
