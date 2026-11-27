"""Build the remake-style compass bar pieces the Skyrim plugin draws over Skyrim's compass (src/compass_ui.inl).
User, 2026-11-26: "can you do something with the compass" -> "Restyle the compass bar".

    python tools/make_oot_compass.py
in:  exported/UI_Common/*.png (tools/bfres2dae/bntxdump.ps1 of the Common bntx)
out: mod/textures/oot/hud/compass.dds - 1024x400 B8G8R8A8, premultiplied alpha. Layout (the plugin's rects must match):
     body   (  0,   0, 858, 113)  the bar, dark navy, soft ends (MiniGameTimerBG_00)
     edges  (  0, 113, 858, 113)  thin top and bottom lines, white (MiniGameTimerBGEdge_00)
     swirl  (  0, 226, 170, 170)  end ornament, white, points left (CommonIcon_00); mirrored for the right end
     notch  (170, 226,  96,  96)  centre marker, gold, points down (Nt_ArrowS_01)
     dot    (266, 226,  32,  32)  tick between the directions (made here)
"""
from __future__ import annotations

import struct
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
COMMON = ROOT / "exported" / "UI_Common"
OUT = ROOT / "mod" / "textures" / "oot" / "hud" / "compass.dds"
W, H = 1024, 400


def load(name: str, size=None) -> np.ndarray:
    im = Image.open(COMMON / f"{name}.png").convert("RGBA")
    if size and im.size != size:
        im = im.resize(size, Image.LANCZOS)
    return np.asarray(im).astype(np.float32) / 255


def colour(img: np.ndarray, rgb, alpha=1.0, multiply=False) -> np.ndarray:
    out = img.copy()
    if multiply:
        out[..., :3] *= np.asarray(rgb, np.float32)
    else:
        out[..., :3] = np.asarray(rgb, np.float32)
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

    put(colour(load("MiniGameTimerBG_00"), (0.05, 0.065, 0.11), 0.38, multiply=True), 0, 0)  # light: drawn over Skyrim's markers
    put(colour(load("MiniGameTimerBGEdge_00"), (1, 1, 1), 0.95), 0, 113)
    put(colour(load("CommonIcon_00", (170, 170)), (1, 1, 1), 0.95), 0, 226)
    notch = load("Nt_ArrowS_01")
    put(colour(notch, (1.0, 0.82, 0.38), 1.0, multiply=True), 170, 226)
    yy, xx = np.mgrid[0:32, 0:32]
    r = np.sqrt((xx - 15.5) ** 2 + (yy - 15.5) ** 2) / 16
    dot = np.zeros((32, 32, 4), np.float32)
    dot[..., :3] = 1
    dot[..., 3] = np.clip((1 - r) * 3, 0, 1)
    put(dot, 266, 226)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(dds_bgra(atlas))
    prev = Image.new("RGBA", (W, H), (70, 100, 70, 255))
    prev.alpha_composite(Image.fromarray((np.clip(atlas, 0, 1) * 255).astype(np.uint8)))
    prev.convert("RGB").save(ROOT / "exported" / "oot_compass_atlas_preview.png")
    print("compass.dds", W, H)


if __name__ == "__main__":
    main()
