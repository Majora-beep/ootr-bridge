"""The lock-on arrow sprites the Skyrim plugin draws (four of them, round the Z-target, on screen; made here, no game
data: the remake's own lock-on cursor is a 3D effect).

    python -I tools/make_lockon_arrow.py
out (mod/textures/oot/hud/, uncompressed B8G8R8A8, premultiplied alpha - DirectXTK SpriteBatch's default blend):
  lockon_arrow.dds       64x64, one triangle pointing DOWN (tip at the bottom middle): a flat white fill the plugin
                         tints (LockArrowColor, the remake's pale salmon by default)
  lockon_arrow_trim.dds  64x64, the white trim along its edges, drawn untinted over the fill
  lockon_arrow_glow.dds  128x128, the soft halo round it (twice the sprite's area, same triangle size), drawn additively
                         under the fill and tinted LockArrowGlow

Look (user, 2026-11-29, a screenshot of the remake: "make my ztargetting arrows and navi glow color when locked on look
closer to this"): equilateral triangles with slightly rounded corners, a flat pale pink fill (sampled 222,167,154), a
thick white trim (~11% of the side) and a soft warm bloom round each one. Earlier versions (2026-11-25/27): a bevelled
fill and a thin trim with a dark hairline outside it.
"""
from __future__ import annotations

import importlib.util
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
HUD = ROOT / "mod" / "textures" / "oot" / "hud"
OUT = HUD / "lockon_arrow.dds"
OUT_TRIM = HUD / "lockon_arrow_trim.dds"
OUT_GLOW = HUD / "lockon_arrow_glow.dds"
S = 64
SUPER = 4  # supersampling for smooth edges

# the triangle in sprite units (0..1 of the 64 px sprite, y down): equilateral, side 0.78, pointing down, centred on
# the sprite's middle (the plugin turns it round (32, 32))
SIDE = 0.78
HEIGHT = SIDE * np.sqrt(3.0) / 2.0
TOP = 0.5 - HEIGHT * 0.5
TRI = np.array([[0.5 - SIDE / 2, TOP], [0.5 + SIDE / 2, TOP], [0.5, TOP + HEIGHT]])
ROUND = 0.03   # corner radius
TRIM = 0.06    # the white band's width, inward from the edge (0.085 read as too much white, 2026-11-29)


def triangle_sdf(x: np.ndarray, y: np.ndarray, tri: np.ndarray) -> np.ndarray:
    """Signed distance to a triangle: negative inside."""
    dist = np.full(x.shape, np.inf)
    for i in range(3):
        (px, py), (qx, qy) = tri[i], tri[(i + 1) % 3]
        ex, ey = qx - px, qy - py
        t = np.clip(((x - px) * ex + (y - py) * ey) / (ex * ex + ey * ey), 0.0, 1.0)
        dist = np.minimum(dist, np.hypot(x - px - ex * t, y - py - ey * t))
    # inside: on the same side of all three edges
    (ax, ay), (bx, by), (cx, cy) = tri
    s1 = (bx - ax) * (y - ay) - (by - ay) * (x - ax)
    s2 = (cx - bx) * (y - by) - (cy - by) * (x - bx)
    s3 = (ax - cx) * (y - cy) - (ay - cy) * (x - cx)
    inside = ((s1 >= 0) & (s2 >= 0) & (s3 >= 0)) | ((s1 <= 0) & (s2 <= 0) & (s3 <= 0))
    return np.where(inside, -dist, dist)


def rounded_sdf(x: np.ndarray, y: np.ndarray, tri: np.ndarray, r: float) -> np.ndarray:
    """The triangle with corners rounded by r (same outline size): an inset triangle grown back by r."""
    c = tri.mean(axis=0)
    # inset by r along each edge's normal = scale about the centroid (inradius shrinks by r)
    inr = HEIGHT / 3.0
    inset = c + (tri - c) * ((inr - r) / inr)
    return triangle_sdf(x, y, inset) - r


def blur(a: np.ndarray, sigma: float) -> np.ndarray:
    k = int(np.ceil(sigma * 3))
    g = np.exp(-0.5 * (np.arange(-k, k + 1) / sigma) ** 2)
    g /= g.sum()
    a = np.apply_along_axis(lambda v: np.convolve(v, g, mode="same"), 0, a)
    return np.apply_along_axis(lambda v: np.convolve(v, g, mode="same"), 1, a)


def down(img: np.ndarray, size: int) -> np.ndarray:
    return img.reshape(size, SUPER, size, SUPER, img.shape[-1]).mean(axis=(1, 3))


def main() -> None:
    spec = importlib.util.spec_from_file_location("hh", ROOT / "tools" / "make_hud_hearts.py")
    hh = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(hh)
    HUD.mkdir(parents=True, exist_ok=True)

    n = S * SUPER
    y, x = (np.mgrid[0:n, 0:n] + 0.5) / n  # 0..1, y down
    d = rounded_sdf(x, y, TRI, ROUND)  # negative inside

    # fill: flat white over the whole triangle (the trim covers its edge)
    a = (d < 0).astype(np.float32)
    img = down(np.dstack([a, a, a, a]), S)  # premultiplied white
    hh.write_dds_bgra(OUT, img.astype(np.float32))
    print("wrote", OUT)

    # trim: white from the edge to TRIM inside
    band = ((d < 0) & (d > -TRIM)).astype(np.float32)
    t = down(np.dstack([band, band, band, band]), S)
    hh.write_dds_bgra(OUT_TRIM, t.astype(np.float32))
    print("wrote", OUT_TRIM)

    # glow: 128 px covering twice the sprite (sprite units -0.5..1.5), the silhouette grown and blurred
    G = 2 * S
    gy, gx = (np.mgrid[0:G, 0:G] + 0.5) / G * 2.0 - 0.5
    gd = rounded_sdf(gx, gy, TRI, ROUND)
    sil = np.clip(1.0 - gd / 0.06, 0.0, 1.0) * (gd < 0.06)  # a little wider than the triangle
    halo = blur(sil.astype(np.float64), sigma=0.17 * G / 2.0)
    halo = np.clip(halo / halo.max(), 0.0, 1.0) ** 1.3
    # additive: premultiplied colour, alpha 0 (the plugin's tint gives the colour and strength)
    gimg = np.dstack([halo, halo, halo, np.zeros_like(halo)]).astype(np.float32)
    hh.write_dds_bgra(OUT_GLOW, gimg)
    print("wrote", OUT_GLOW)


if __name__ == "__main__":
    main()
