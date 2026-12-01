"""The remake's hit effects for Link's sword hits in Skyrim (user, 2026-12-01: "can your work on porting the hit effects
from links attacks to skyrim").

The remake plays Vfx3 emitter sets from romfs/Effect/static.vsetb when an attack lands. Their emitters and textures
(read from the set's PtclBin: each emitter's name and its NnVfx3SamplerTexture GUIDs, matched to the set's Textures list;
see work/hitfx/README.txt):
  RctHit_Damage_00             a hit that hurts: spark_after / spark_stop_unite / spark_stop_outer (Spark_Line_01_Fi,
                               streaks flying out) and spark_chip (Spark_Chip_01_Fi, glowing chips)
  RctHit_Damage_Lethal_00      the killing blow: the same sparks plus flare_line_dir_bill (Flare_Burst_00_Fi masked by
                               Noise_Abstract_12_Fi, a flare along the swing), flare_burst_add (Flare_Radial_00_Fi) and a
                               light; RctHit_Damage_00_noslow adds flare_burst_center (Flare_Radial_03_Fi)
  RctHit_Ineffective_Enemy_00  a hit that does nothing (a guard, armour): ripple_front/back (Liquid_Specular_00_Fi),
                               flash_Circle (Glow_Sphere_02_Fi), flash_flare (Flare_Radial_04_Fi), impact_lens
                               (Flare_Lens_00_Fi)
  RctHit_Ineffective_Ground_00 the sword striking a wall: impact_ (Flare_Radial_Impact_00_Fi), spark_flare
                               (Glow_Sphere_00_Fi), Smoke / Smoke_jet (Smoke_Thin_00_Fca, 8 frames) and a point light
The particle settings (counts, speeds, colours) live in Vfx3's reflection data, not decoded here: the plugin
(src/hit_fx.inl) plays the textures as sprites with its own timings and OoT's hit-mark colours.

out (mod/meshes/oot/fx, mod/textures/oot/fx), 70 units per metre, one node per sprite (the plugin places, scales, tints
and fades each; each holds one quad named <node>Quad):
  sword_hit.nif  Line_00..11   spark streaks: 0.25 x 1 m quads along +Y (the plugin points +Y along the spark's flight)
                 Chip_00..07   spark chips: 1 m quads, 4 shapes
                 Burst, Add    the flares (Flare_Radial_03 / _00)
                 Dir           the flare along the swing: 0.5 x 1 m, its bright end on the origin, reaching along +Y
                 Lens, Circle, Star4, Ripple  the ineffective hit's ring, flash and ripple
                 Impact, Glow  the wall strike's flash; Smoke_00..07 its smoke (alpha blended, the rest additive)
All unlit BSEffectShaderProperty, double sided, no depth write; additive ones are white textures the plugin tints.

    python -I tools/export_hit_fx.py
in:  work/hitfx/png/*.png (romfs Tex/<name>.bntx.zs -> extracted/Tex -> BntxDump; tools/build_assets.py step items)
"""
from __future__ import annotations

import importlib.util
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("bombfx", ROOT / "tools" / "export_bomb_fx.py")
BFX = importlib.util.module_from_spec(spec)
spec.loader.exec_module(BFX)
pynifly = BFX.pynifly

PNG = ROOT / "work" / "hitfx" / "png"
MESH = ROOT / "mod" / "meshes" / "oot" / "fx"
UNITS = BFX.UNITS
TEXTURES = ["Spark_Line_01_Fi", "Spark_Chip_01_Fi", "Flare_Radial_03_Fi", "Flare_Radial_00_Fi", "Flare_Burst_00_Fi",
            "Noise_Abstract_12_Fi", "Glow_Sphere_02_Fi", "Flare_Radial_04_Fi", "Flare_Lens_00_Fi", "Glow_Sphere_00_Fi",
            "Smoke_Thin_00_Fca", "Flare_Radial_Impact_00_Fi", "Liquid_Specular_00_Fi"]
N_LINES, N_CHIPS, N_SMOKE = 12, 8, 8


def png(name: str) -> np.ndarray:
    p = PNG / f"{name}.png"
    if not p.exists():
        raise SystemExit(f"{p} missing: run python tools/build_assets.py --only items (it extracts the remake's textures)")
    return np.asarray(Image.open(p).convert("RGBA"), np.float32) / 255.0


def norm(g: np.ndarray) -> np.ndarray:
    return g / max(float(g.max()), 1e-3)


def resize(g: np.ndarray, w: int, h: int) -> np.ndarray:
    return np.asarray(Image.fromarray((np.clip(g, 0, 1) * 255).astype(np.uint8)).resize((w, h), Image.LANCZOS),
                      np.float32) / 255.0


def white(g: np.ndarray, name: str) -> str:
    """An intensity map as a white additive texture (the plugin tints it)."""
    g = np.clip(g, 0, 1)
    return BFX.save(np.dstack([g, g, g, np.ones_like(g)]), name, alpha=False)


def soft_edge(g: np.ndarray, margin: float = 0.06) -> np.ndarray:
    """Fade to black at the texture's edges so a clamped quad never shows a hard border."""
    h, w = g.shape
    yy, xx = np.mgrid[0:h, 0:w]
    ex = np.minimum(xx, w - 1 - xx) / (w * margin)
    ey = np.minimum(yy, h - 1 - yy) / (h * margin)
    return g * np.clip(np.minimum(ex, ey), 0, 1)


def lines_tex() -> str:
    """The 4 spark streak shapes side by side (each slice is 128 x 512, the streak along V)."""
    cols = [norm(png(f"Spark_Line_01_Fi_Slice_{k}_")[..., 0]) for k in range(4)]
    return white(soft_edge(np.hstack(cols), 0.03), "hit_spark_lines")


def chips_tex() -> str:
    """The 4 chip shapes in a 2 x 2 atlas (128 px slices)."""
    s = [norm(png(f"Spark_Chip_01_Fi_Slice_{k}_")[..., 0]) for k in range(4)]
    return white(soft_edge(np.vstack([np.hstack(s[0:2]), np.hstack(s[2:4])]), 0.03), "hit_spark_chips")


def dir_tex() -> str:
    """flare_line_dir_bill: the remake samples the noise (texture 0) times the burst shape (texture 1). Baked: the burst's
    shape with the noise breaking it up, as the emitter's first frames show it."""
    burst = norm(png("Flare_Burst_00_Fi")[..., 0])                       # 256 x 512, bright near the bottom
    h, w = burst.shape
    noise = norm(resize(png("Noise_Abstract_12_Fi")[..., 0], w, h))
    g = burst * (0.45 + 0.75 * noise)
    # the texture's broad top would read as a box on a quad: taper it to a flame-like blade - narrow across (an ellipse
    # round the bright point), fading out towards the far end
    yy, xx = np.mgrid[0:h, 0:w]
    u = (xx - (w - 1) / 2) / (w / 2)                # -1..1 across
    v = 1.0 - yy / (h - 1)                          # 0 at the bottom (bright end) .. 1 at the far end
    width = 0.95 - 0.75 * v                         # the flare narrows along its length
    taper = np.clip(1 - (u / width) ** 2, 0, 1) ** 1.5 * np.clip(1 - v, 0, 1) ** 1.2
    return white(soft_edge(norm(g * taper), 0.04), "hit_flare_dir")


def smoke_tex() -> str:
    """Smoke_Thin_00_Fca's 8 frames, packed like the explosion's (G = lighting, A = coverage), coloured as OoT's grey
    dust in a 4 x 4 atlas (row-major from the top left; 8 cells used)."""
    cell = BFX.CELL
    atlas = np.zeros((4 * cell, 4 * cell, 4), np.float32)
    dark, lit = np.array([0.20, 0.18, 0.16]), np.array([0.62, 0.58, 0.52])
    for k in range(N_SMOKE):
        f = png(f"Smoke_Thin_00_Fca_Slice_{k}_")
        f = np.dstack([resize(f[..., c], cell, cell) for c in range(4)])
        rgb = dark + (lit - dark) * f[..., 1:2]
        r, c = divmod(k, 4)
        atlas[r * cell:(r + 1) * cell, c * cell:(c + 1) * cell] = np.dstack([rgb, f[..., 3]])
    return BFX.save(atlas, "hit_smoke", alpha=True)


def rect(w_m: float, h_m: float, y0_m: float, uv=(0.0, 0.0, 1.0, 1.0)):
    """A w x h metre quad in XY facing +Z, from y0 to y0 + h along Y, centred on X. uv = (u0, v0, u1, v1), v0 at the top
    of the texture (drawn at +Y)."""
    hw = 0.5 * w_m * UNITS
    y0, y1 = y0_m * UNITS, (y0_m + h_m) * UNITS
    verts = [(-hw, y0, 0.0), (hw, y0, 0.0), (hw, y1, 0.0), (-hw, y1, 0.0)]
    u0, v0, u1, v1 = uv
    uvs = [(u0, v1), (u1, v1), (u1, v0), (u0, v0)]
    return verts, uvs, [(0.0, 0.0, 1.0)] * 4, [(0, 1, 2), (0, 2, 3)]


def main() -> None:
    lines, chips, dirt = lines_tex(), chips_tex(), dir_tex()
    burst = white(soft_edge(norm(png("Flare_Radial_03_Fi")[..., 0])), "hit_flare_burst")
    add = white(soft_edge(norm(png("Flare_Radial_00_Fi")[..., 0])), "hit_flare_add")
    lens = white(soft_edge(norm(png("Flare_Lens_00_Fi")[..., 0]), 0.02), "hit_lens")
    circle = white(soft_edge(norm(png("Glow_Sphere_02_Fi")[..., 0])), "hit_circle")
    star4 = white(soft_edge(norm(png("Flare_Radial_04_Fi")[..., 0])), "hit_star4")
    ripple = white(soft_edge(norm(png("Liquid_Specular_00_Fi")[..., 0]), 0.02), "hit_ripple")
    impact = white(soft_edge(norm(png("Flare_Radial_Impact_00_Fi")[..., 0])), "hit_impact")
    glow = white(soft_edge(norm(png("Glow_Sphere_00_Fi")[..., 0])), "hit_glow")
    smoke = smoke_tex()

    def build(nif):
        def node(name):
            return nif.add_block(name, pynifly.NiNodeBuf(), nif.rootNode)
        # drawn in this order: smoke behind, then the wide flares, the sparks on top
        for k in range(N_SMOKE):
            BFX.add_shape(nif, node(f"Smoke_{k:02d}"), f"Smoke_{k:02d}Quad", BFX.quad(k), smoke, additive=False)
        for name, tex in (("Glow", glow), ("Impact", impact), ("Circle", circle), ("Ripple", ripple), ("Lens", lens),
                          ("Star4", star4), ("Add", add), ("Burst", burst)):
            BFX.add_shape(nif, node(name), f"{name}Quad", BFX.quad(), tex, additive=True)
        # the flare along the swing: its bright point (v ~ 0.85 of the texture) on the origin
        BFX.add_shape(nif, node("Dir"), "DirQuad", rect(0.5, 1.0, -0.15), dirt, additive=True)
        e = 0.5 / 512
        for k in range(N_LINES):
            c = k % 4
            BFX.add_shape(nif, node(f"Line_{k:02d}"), f"Line_{k:02d}Quad",
                          rect(0.25, 1.0, -0.5, (c / 4 + e, 0.0, (c + 1) / 4 - e, 1.0)), lines, additive=True)
        e = 0.5 / 256
        for k in range(N_CHIPS):
            r, c = divmod(k % 4, 2)
            BFX.add_shape(nif, node(f"Chip_{k:02d}"), f"Chip_{k:02d}Quad",
                          rect(1.0, 1.0, -0.5, (c / 2 + e, r / 2 + e, (c + 1) / 2 - e, (r + 1) / 2 - e)), chips,
                          additive=True)

    BFX.write(MESH / "sword_hit.nif", build)


if __name__ == "__main__":
    main()
