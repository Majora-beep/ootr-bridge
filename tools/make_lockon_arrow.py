"""The lock-on arrow sprite the Skyrim plugin draws (four of them, round the Z-target, on screen; made here, no game
data: the remake's own lock-on cursor is a 3D effect).

    python -I tools/make_lockon_arrow.py
out: mod/textures/oot/hud/lockon_arrow.dds - 64x64, one triangle pointing DOWN (tip at the bottom middle): a white
     fill with a soft bevel (the plugin tints it, red by default) and a thin dark rim so it reads on bright ground.
     Uncompressed B8G8R8A8, premultiplied alpha (DirectXTK SpriteBatch's default blend).
"""
from __future__ import annotations

import importlib.util
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "mod" / "textures" / "oot" / "hud" / "lockon_arrow.dds"
# User, 2026-11-27: "add a white trim along the arrows of the ztargetting feature, it will make it look closer to oot":
# a white band along the triangle's edges with a hairline dark rim outside it, drawn untinted over the tinted arrow
OUT_TRIM = ROOT / "mod" / "textures" / "oot" / "hud" / "lockon_arrow_trim.dds"
S = 64
SUPER = 4  # supersampling for smooth edges


def main() -> None:
    n = S * SUPER
    y, x = (np.mgrid[0:n, 0:n] + 0.5) / n  # 0..1, y down
    # triangle: top edge at y=0.12 from x=0.12..0.88, tip at (0.5, 0.9)
    ax, ay, bx, by, cx, cy = 0.12, 0.12, 0.88, 0.12, 0.5, 0.9

    def edge(px, py, qx, qy):  # signed distance to the line p->q (positive inside for this winding)
        dx, dy = qx - px, qy - py
        return ((x - px) * dy - (y - py) * dx) / np.hypot(dx, dy)

    d = np.minimum(np.minimum(-edge(ax, ay, bx, by), -edge(bx, by, cx, cy)), -edge(cx, cy, ax, ay))
    inside = (d > 0).astype(np.float32)
    rim = 0.035
    fill = (d > rim).astype(np.float32)
    bevel = np.clip(0.75 + 0.25 * (1 - y), 0, 1) * np.clip(0.8 + d * 4, 0, 1)
    rgb = np.where(fill[..., None] > 0, bevel[..., None] * np.ones(3), np.array([0.12, 0.0, 0.0]))
    a = inside
    img = np.dstack([rgb, a]).reshape(S, SUPER, S, SUPER, 4).mean(axis=(1, 3))
    img[..., :3] *= img[..., 3:4]  # premultiplied
    spec = importlib.util.spec_from_file_location("hh", ROOT / "tools" / "make_hud_hearts.py")
    hh = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(hh)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    hh.write_dds_bgra(OUT, img.astype(np.float32))
    print("wrote", OUT)
    # the trim: white from just inside the edge to 0.07 in, a hairline dark rim at the very edge
    band = ((d > 0.012) & (d < 0.075)).astype(np.float32)
    dark = ((d > 0.0) & (d <= 0.012)).astype(np.float32)
    trim_rgb = band[..., None] * np.ones(3) + dark[..., None] * np.array([0.08, 0.02, 0.02])
    trim_a = np.maximum(band, dark)
    t = np.dstack([trim_rgb, trim_a]).reshape(S, SUPER, S, SUPER, 4).mean(axis=(1, 3))
    t[..., :3] *= t[..., 3:4]
    hh.write_dds_bgra(OUT_TRIM, t.astype(np.float32))
    print("wrote", OUT_TRIM)


if __name__ == "__main__":
    main()
