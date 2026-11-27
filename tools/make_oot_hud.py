"""Build the OoT-style HUD pieces the Skyrim plugin draws while following (src/oot_hud.inl), from the remake's own art.
User, 2026-11-26: "work on a game UI similar to OOTs for skyrim, so i can see what item i have selected among other
things".

    python tools/make_oot_hud.py
in:  exported/UI_Common/*.png (Common bntx) and exported/UI_Icon/*.png (romfs UI/Tex/Icon), both from
     tools/bfres2dae/bntxdump.ps1
out: mod/textures/oot/hud/hud.dds - 1024x384 B8G8R8A8, premultiplied alpha. Layout (the plugin's rects must match):
     btnBase    (   0,   0, 128, 128)  round button, dark (MinigameSubItemBase_00)
     btnRing    ( 128,   0, 128, 128)  its rim, white: tinted per button when drawn (MinigameSubItemBase_01)
     swordKid   ( 256,   0, 128, 128)  Kokiri Sword icon
     swordAdult ( 384,   0, 128, 128)  Master Sword icon
     rupee      ( 512,   0, 128, 128)  green rupee (Nt_RupeeIconNew_00, the HUD's own)
     letterA    ( 640,   0,  64,  64)  KeyTexFontA_00 (white)
     letterB    ( 704,   0,  64,  64)
     letterX    ( 768,   0,  64,  64)
     letterY    ( 832,   0,  64,  64)
     glow       ( 896,   0, 128, 128)  soft round glow behind a lit button (white, tinted when drawn)
     mpFrame    (   0, 128, 512,  24)  magic meter frame (white)
     mpBase     (   0, 152, 512,  24)  its empty inside (dark)
     mpFill     (   0, 176, 512,  24)  the green fill (MpGaugeCenter_00, 1024x43 squeezed)
     numBase    (   0, 208, 512,  80)  dark backing under the rupee count (NumBaseSide_00)
     smallKey   ( 512, 128, 128, 128)  small key icon (dungeon keys, later)
     bowPtr     ( 640, 128,  32,  64)  the aim reticle's pointer piece (BowPointer_00; drawn 4x round the centre)
     bowPtrSh   ( 672, 128,  32,  64)  its shadow (BowPointerSh_00)
     bowDot     ( 704, 128,  32,  32)  the reticle's centre (BowPointerTen_00)
     bowDotSh   ( 736, 128,  32,  32)  its shadow (BowPointerTenSh_00)
"""
from __future__ import annotations

import struct
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
COMMON = ROOT / "exported" / "UI_Common"
ICON = ROOT / "exported" / "UI_Icon"
OUT = ROOT / "mod" / "textures" / "oot" / "hud" / "hud.dds"
W, H = 1024, 384


def load(path: Path, size: tuple[int, int] | None = None) -> np.ndarray:
    im = Image.open(path).convert("RGBA")
    if size and im.size != size:
        im = im.resize(size, Image.LANCZOS)
    return np.asarray(im).astype(np.float32) / 255


def tint_mul(img: np.ndarray, rgb, alpha=1.0) -> np.ndarray:
    out = img.copy()
    out[..., :3] *= np.asarray(rgb, np.float32)
    out[..., 3] *= alpha
    return out


def white(img: np.ndarray, alpha=1.0) -> np.ndarray:
    out = img.copy()
    out[..., :3] = 1.0
    out[..., 3] *= alpha
    return out


def dds_bgra(rgba: np.ndarray) -> bytes:
    h, w = rgba.shape[:2]
    header = struct.pack(
        "<4s7I44x2I4s5I5I",
        b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8, h, w, w * 4, 0, 1,
        32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000,
        0x1000, 0, 0, 0, 0)
    pm = rgba.copy()
    pm[..., :3] *= pm[..., 3:4]
    px = (np.clip(pm, 0, 1) * 255 + 0.5).astype(np.uint8)
    return header + px[..., [2, 1, 0, 3]].tobytes()


def main() -> None:
    atlas = np.zeros((H, W, 4), np.float32)

    def put(img: np.ndarray, x: int, y: int) -> None:
        h, w = img.shape[:2]
        atlas[y:y + h, x:x + w] = img

    put(tint_mul(load(COMMON / "MinigameSubItemBase_00.png", (128, 128)), (0.06, 0.07, 0.11), 0.85), 0, 0)
    put(white(load(COMMON / "MinigameSubItemBase_01.png", (128, 128))), 128, 0)
    put(load(ICON / "Weapon_Sword_Kokiri.png", (128, 128)), 256, 0)
    put(load(ICON / "Weapon_Sword_Master.png", (128, 128)), 384, 0)
    put(load(COMMON / "Nt_RupeeIconNew_00.png", (128, 128)), 512, 0)
    for i, k in enumerate("ABXY"):
        put(white(load(COMMON / f"KeyTexFont{k}_00.png", (64, 64))), 640 + 64 * i, 0)
    # a soft round glow, made here (the remake's glows are layout effects)
    yy, xx = np.mgrid[0:128, 0:128]
    r = np.sqrt((xx - 63.5) ** 2 + (yy - 63.5) ** 2) / 64
    g = np.zeros((128, 128, 4), np.float32)
    g[..., :3] = 1
    g[..., 3] = np.clip(1 - r, 0, 1) ** 2
    put(g, 896, 0)
    put(white(load(COMMON / "MpGaugeBaseFrame_00.png", (512, 24))), 0, 128)
    put(tint_mul(load(COMMON / "MpGaugeBase_00.png", (512, 24)), (0.08, 0.08, 0.1), 0.9), 0, 152)
    put(load(COMMON / "MpGaugeCenter_00.png", (512, 24)), 0, 176)
    put(tint_mul(load(COMMON / "NumBaseSide_00.png", (512, 80)), (0.05, 0.06, 0.1), 0.75), 0, 208)
    put(load(ICON / "Item_Dungeon_SmallKey.png", (128, 128)), 512, 128)
    # aim reticle (2026-11-27: "oot bow camera and UI"): the remake's own pieces, as drawn by its HUD
    put(load(COMMON / "BowPointer_00.png", (32, 64)), 640, 128)
    put(load(COMMON / "BowPointerSh_00.png", (32, 64)), 672, 128)
    put(load(COMMON / "BowPointerTen_00.png", (32, 32)), 704, 128)
    put(load(COMMON / "BowPointerTenSh_00.png", (32, 32)), 736, 128)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(dds_bgra(atlas))
    prev = Image.new("RGBA", (W, H), (70, 100, 70, 255))
    prev.alpha_composite(Image.fromarray((np.clip(atlas, 0, 1) * 255).astype(np.uint8)))
    prev.convert("RGB").save(ROOT / "exported" / "oot_hud_atlas_preview.png")
    print("hud.dds", W, H)


if __name__ == "__main__":
    main()
