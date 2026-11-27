"""Build the heart sprites the Skyrim plugin draws in place of Skyrim's health bar (follow mode), from the remake's
own HUD textures.

    python -I tools/make_hud_hearts.py
in:  exported/UI_Common/ (tools/bfres2dae/bntxdump.ps1 of UI/Layout2Archive/Common.Product.100.Nin_Ounce_NVN2.bntx,
     decompressed from romfs with the zs dictionary)
out: mod/textures/oot/hud/hearts.dds  - 5 tiles of 96x96 side by side: 0, 1, 2, 3, 4 quarters filled.
     Uncompressed B8G8R8A8 with premultiplied alpha (DirectXTK SpriteBatch's default blend), sRGB values as stored.

Each tile, bottom to top: the soft shadow (HeartSh_01, black, 60%), the empty heart (HeartBase_00 darkened), the red
heart (HeartW_00) cut to the remake's own quarter shapes (HeartGlowBase_01/02/03 alpha, sharpened), the gold rim
(HeartFrame_00).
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
    im = Image.open(SRC / f"{name}.png").convert("RGBA")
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
    red, base, frame, shadow = load("HeartW_00_ASTC4x4"), load("HeartBase_00"), load("HeartFrame_00"), load("HeartSh_01_BC4A")
    tiles = []
    for k in range(5):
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
        t = over(t, frame)
        tiles.append(t)
    atlas = np.concatenate(tiles, axis=1)
    atlas[..., :3] *= atlas[..., 3:4]  # premultiplied alpha
    OUT.parent.mkdir(parents=True, exist_ok=True)
    write_dds_bgra(OUT, atlas)
    Image.fromarray((np.clip(atlas, 0, 1) * 255).astype(np.uint8)).save(OUT.with_suffix(".preview.png"))
    print(f"wrote {OUT} ({atlas.shape[1]}x{atlas.shape[0]})")


if __name__ == "__main__":
    main()
