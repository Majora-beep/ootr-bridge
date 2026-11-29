"""Build the heart sprites the Skyrim plugin draws in place of Skyrim's health bar (follow mode), from the remake's
own HUD textures.

    python -I tools/make_hud_hearts.py [--src exported/UI_Common_hearts]
in:  exported/UI_Common/ (or --src: the same textures from a Longshot heart mod's Common bntx, e.g. "Classic HUD
     Hearts", which only swaps HeartW_00; tools/build_assets.py --hearts-mod dumps it to exported/UI_Common_hearts/)
     exported/UI_Common/ (tools/bfres2dae/bntxdump.ps1 of UI/Layout2Archive/Common.Product.100.Nin_Ounce_NVN2.bntx,
     decompressed from romfs with the zs dictionary)
out: mod/textures/oot/hud/hearts.dds  - 96x96 tiles, 5 across, 3 rows (480x288):
       row 0: normal hearts, 0, 1, 2, 3, 4 quarters filled;
       row 1: the same with Double Defense (the gold rim);
       row 2: Double Defense's gain flash: the rim's glow (HeartFrameGlow_00), the white rim (HeartFrame_01).
     Uncompressed B8G8R8A8 with premultiplied alpha (DirectXTK SpriteBatch's default blend), sRGB values as stored.

Each heart tile, bottom to top: the soft shadow (HeartSh_01, black, 60%), the empty heart (HeartBase_00 darkened), the
red heart (HeartW_00) cut to the remake's own quarter shapes (HeartGlowBase_01/02/03 alpha, sharpened), then the rim:
the thin container outline (HeartBaseFrame_00, 60%) on normal hearts, the gold rim (HeartFrame_00) with Double Defense.
The remake's layouts say which is which (Common.blarc, PaHeartGaugeChild*/PaDataFileHeart_00: P_HeartNormal_* panes and
P_DoubleDefense_* panes, HeartFrame_00 / HeartFrameGlow_00 / HeartFrame_01, the IsDoubleDefense state and the
DefenceBorn animation). User, 2026-11-29: the Double Defense perk "would add a gold trim around the hearts just like in
oot" - so plain hearts have no gold rim (they had one from 2026-11-25 to 2026-11-29).
"""
from __future__ import annotations

import struct
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "exported" / "UI_Common"
OUT = ROOT / "mod" / "textures" / "oot" / "hud" / "hearts.dds"
TILE = 96


def load(name: str) -> np.ndarray:
    p = SRC / f"{name}.png"
    if not p.exists():  # a heart mod's dump may hold only what it changes
        p = ROOT / "exported" / "UI_Common" / f"{name}.png"
    im = Image.open(p).convert("RGBA")
    if im.size != (TILE, TILE):
        im = im.resize((TILE, TILE), Image.LANCZOS)
    return np.asarray(im).astype(np.float32) / 255


def over(dst: np.ndarray, src: np.ndarray) -> np.ndarray:
    a = src[..., 3:4]
    out = dst.copy()
    out[..., :3] = src[..., :3] * a + dst[..., :3] * (1 - a)
    out[..., 3:4] = a + dst[..., 3:4] * (1 - a)
    return out


def write_dds_bgra(path: Path, rgba: np.ndarray) -> None:
    h, w = rgba.shape[:2]
    header = struct.pack(
        "<4s7I44x2I4s5I5I",
        b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8, h, w, w * 4, 0, 1,
        32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000,
        0x1000, 0, 0, 0, 0)
    px = (np.clip(rgba, 0, 1) * 255 + 0.5).astype(np.uint8)
    bgra = px[..., [2, 1, 0, 3]]
    path.write_bytes(header + bgra.tobytes())


def main() -> None:
    global SRC
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", type=Path, default=SRC, help="folder of the Common bntx's PNGs to take the hearts from")
    SRC = ap.parse_args().src
    print(f"hearts from {SRC}")
    red, base, frame, shadow = load("HeartW_00_ASTC4x4"), load("HeartBase_00"), load("HeartFrame_00"), load("HeartSh_01_BC4A")
    outline = load("HeartBaseFrame_00")
    outline[..., 3] *= 0.6

    def heart(k: int, rim: np.ndarray) -> np.ndarray:
        if k == 0:
            m = np.zeros(red.shape[:2], np.float32)
        elif k == 4:
            m = np.ones(red.shape[:2], np.float32)
        else:
            m = np.clip((load(f"HeartGlowBase_0{k}")[..., 3] - 0.45) * 5, 0, 1)
        t = np.zeros_like(red)
        s = shadow.copy()
        s[..., :3] = 0
        s[..., 3] *= 0.6
        t = over(t, s)
        b = base.copy()
        b[..., :3] *= 0.35
        t = over(t, b)
        f = red.copy()
        f[..., 3] *= m
        t = over(t, f)
        return over(t, rim)

    blank = np.zeros_like(red)
    rows = [[heart(k, outline) for k in range(5)],
            [heart(k, frame) for k in range(5)],
            [load("HeartFrameGlow_00"), load("HeartFrame_01"), blank, blank, blank]]
    atlas = np.concatenate([np.concatenate(r, axis=1) for r in rows], axis=0)
    atlas[..., :3] *= atlas[..., 3:4]  # premultiplied alpha
    OUT.parent.mkdir(parents=True, exist_ok=True)
    write_dds_bgra(OUT, atlas)
    Image.fromarray((np.clip(atlas, 0, 1) * 255).astype(np.uint8)).save(OUT.with_suffix(".preview.png"))
    print(f"wrote {OUT} ({atlas.shape[1]}x{atlas.shape[0]})")


if __name__ == "__main__":
    main()
