"""The bomb's explosion and its red fuse glow for Skyrim (user, 2026-11-30: "for stuff like the bomb flashing, it should
be a proper red glow, light source style, it should also have a custom explosion, similar to the one in oot if not a
direct port").

The remake draws the blast with the Vfx3 emitter set Wpn_Explosion_Base_00 (romfs/Effect/static.vsetb); the particle
data lives only in that binary, but its textures are ordinary romfs textures, array textures holding single-shot
flipbooks:
  Explosion_Thick_SingleShot_00_Fca    12 frames, the fireball
  Explosion_Billowy_SingleShot_01_Fca  15 frames, the rolling cloud after it
They are packed data, not colour: R = heat (the fire), G = the cloud's lighting, B = a second light term, A = coverage.
Here they are coloured as OoT's blast reads (EffectSsBomb2's white-yellow core and orange fire, then grey-brown
smoke): smoke grey lit by G, a white-yellow-orange-red ramp on R that dies out over the frames. Plus the remake's
Flare_Radial_Impact_00_Fi (the white flash) and Flare_Ramp_01_Ring_FiL (the ground ring), and Glow_Square_Blur_00_Fi
for the fuse glow.

out (mod/meshes/oot/fx, mod/textures/oot/fx), 70 units per metre (the plugin hangs them on Link's model root):
  bomb_explosion.nif  nodes Flash (one quad), Fire (Fire_00..11, one quad per frame), Smoke (Smoke_00..14), Ring (a
                      flat quad); quads in XY facing +Z, 1 m across, centred - the plugin turns Flash / Fire / Smoke to
                      the camera, lays Ring on the ground, shows one frame at a time, scales and fades (bomb_fx.inl)
  bomb_glow.nif       Glow (one quad): the red halo round a flashing bomb, beside the plugin's red point light
  dekunut_flash.nif   Core, Star, Rays (one quad each): the Deku Nut's burst (user, 2026-11-30: "port over the deku
                      nut effect and add it to the deku nut"). The remake's own nut textures: Flare_Star_DekuNutStun_00_Fi
                      (a star glint, drawn off-centre in its texture: re-centred here) and Noise_Streak_DekuNut_Ray_00_Fi
                      (light streaks, wrapped round a centre here: rays bursting out), plus a soft white-yellow core
All unlit BSEffectShaderProperty, double sided, no depth write: fire / smoke alpha blended, flash / ring / glow
additive (white textures the plugin tints).

    python -I tools/export_bomb_fx.py
in:  work/bombfx/png/*.png (romfs Tex/<name>.bntx.zs -> extracted/Tex -> BntxDump; tools/build_assets.py step items)
"""
from __future__ import annotations

import importlib.util
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("linkexp", ROOT / "tools" / "export_oot_skeleton_nif.py")
LX = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LX)
pynifly, PynBufferTypes = LX.pynifly, LX.PynBufferTypes
spec = importlib.util.spec_from_file_location("nayru", ROOT / "tools" / "export_nayru_nif.py")
NAYRU = importlib.util.module_from_spec(spec)
spec.loader.exec_module(NAYRU)

PNG = ROOT / "work" / "bombfx" / "png"
MESH = ROOT / "mod" / "meshes" / "oot" / "fx"
TEXD = ROOT / "mod" / "textures" / "oot" / "fx"
TEXP = "textures\\oot\\fx\\"
UNITS = 70.0
# romfs Tex names (array textures: BntxDump writes <name>_Slice_<i>_.png)
TEXTURES = {"Explosion_Thick_SingleShot_00_Fca": 12, "Explosion_Billowy_SingleShot_01_Fca": 15,
            "Flare_Radial_Impact_00_Fi": 0, "Flare_Ramp_01_Ring_FiL": 0, "Glow_Square_Blur_00_Fi": 0,
            "Flare_Star_DekuNutStun_00_Fi": 0, "Noise_Streak_DekuNut_Ray_00_Fi": 0}

SF1_ZBUFFER_TEST = 1 << 31
SF2_DOUBLE_SIDED = 1 << 4
ALPHA_ADDITIVE = 1 | (6 << 1) | (0 << 5)   # SRC_ALPHA, ONE
ALPHA_BLEND = 1 | (6 << 1) | (7 << 5)      # SRC_ALPHA, INV_SRC_ALPHA
CELL = 256                                 # flipbook frames in a 4 x 4 atlas of 256 px cells

# OoT's blast colours: the fire ramp (heat 0..1) and the smoke (dark to lit)
FIRE_RAMP = [(0.00, (0.55, 0.10, 0.02)), (0.35, (0.95, 0.30, 0.05)), (0.60, (1.00, 0.58, 0.14)),
             (0.82, (1.00, 0.86, 0.42)), (1.00, (1.00, 0.98, 0.86))]
SMOKE_DARK, SMOKE_LIT = np.array([0.10, 0.09, 0.08]), np.array([0.52, 0.48, 0.42])


def png(name: str) -> np.ndarray:
    p = PNG / f"{name}.png"
    if not p.exists():
        raise SystemExit(f"{p} missing: run python tools/build_assets.py --only items (it extracts the remake's textures)")
    return np.asarray(Image.open(p).convert("RGBA"), np.float32) / 255.0


def ramp(h: np.ndarray) -> np.ndarray:
    xs = [k for k, _ in FIRE_RAMP]
    return np.stack([np.interp(h, xs, [c[i] for _, c in FIRE_RAMP]) for i in range(3)], -1)


def flipbook(stem: str, n: int, fire_gain: float, fire_life: float) -> str:
    """Colour the packed frames and lay them in a 4 x 4 atlas (row-major from the top left)."""
    atlas = np.zeros((4 * CELL, 4 * CELL, 4), np.float32)
    for k in range(n):
        f = png(f"{stem}_Slice_{k}_")
        f = np.asarray(Image.fromarray((f * 255).astype(np.uint8)).resize((CELL, CELL), Image.LANCZOS), np.float32) / 255
        heat, lit, a = f[..., 0], f[..., 1], f[..., 3]
        p = k / max(n - 1, 1)
        smoke = SMOKE_DARK + (SMOKE_LIT - SMOKE_DARK) * lit[..., None]
        w = np.clip(heat * 2.2 - 0.1, 0, 1) * fire_gain * max(0.0, 1.0 - p / fire_life) ** 1.3
        rgb = smoke * (1 - w[..., None]) + ramp(np.clip(heat * 1.3, 0, 1)) * w[..., None]
        a = np.clip(a * (1.0 + 0.4 * w), 0, 1)   # the hot core opaque (2026-12-01: "looks kinda weak still")
        r, c = divmod(k, 4)
        atlas[r * CELL:(r + 1) * CELL, c * CELL:(c + 1) * CELL] = np.dstack([rgb, a])
    return save(atlas, f"bomb_{stem.split('_')[1].lower()}", alpha=True)


def gray(name: str, out: str) -> str:
    g = png(name)[..., 0]
    g = g / max(float(g.max()), 1e-3)
    return save(np.dstack([g, g, g, np.ones_like(g)]), out, alpha=False)


def flash_tex(out: str) -> str:
    """The flash: a soft round core (OoT's white-yellow burst) under the remake's impact streaks."""
    streaks = png("Flare_Radial_Impact_00_Fi")[..., 0]
    streaks = streaks / max(float(streaks.max()), 1e-3)
    n = streaks.shape[0]
    yy, xx = np.mgrid[0:n, 0:n]
    r = np.hypot(xx - (n - 1) / 2, yy - (n - 1) / 2) / (n / 2)
    core = np.exp(-(r / 0.38) ** 2) + 0.35 * np.exp(-(r / 0.75) ** 2)
    g = np.clip(core + 0.8 * streaks, 0, 1) * np.clip((1 - r) / 0.15, 0, 1)
    return save(np.dstack([g, g, g, np.ones_like(g)]), out, alpha=False)


def nut_star(out: str) -> str:
    """The remake's nut star, centred on its brightest point (it sits near (0.24, 0.25) of its texture)."""
    g = png("Flare_Star_DekuNutStun_00_Fi")[..., 0]
    n = g.shape[0]
    cy, cx = np.unravel_index(np.argmax(np.asarray(Image.fromarray((g * 255).astype(np.uint8)).filter(
        __import__("PIL.ImageFilter", fromlist=["GaussianBlur"]).GaussianBlur(2)))), g.shape)
    half = min(cx, cy, n - cx, n - cy)
    c = g[cy - half:cy + half, cx - half:cx + half]
    c = np.asarray(Image.fromarray((c / max(float(c.max()), 1e-3) * 255).astype(np.uint8)).resize((256, 256), Image.LANCZOS),
                   np.float32) / 255
    yy, xx = np.mgrid[0:256, 0:256]
    r = np.hypot(xx - 127.5, yy - 127.5) / 128
    c = c * np.clip((1 - r) / 0.2, 0, 1)
    return save(np.dstack([c, c, c, np.ones_like(c)]), out, alpha=False)


def nut_rays(out: str) -> str:
    """Light rays bursting from a centre: the remake's streak texture (streaks along V) wrapped round, V outward."""
    st = png("Noise_Streak_DekuNut_Ray_00_Fi")[..., 0]
    h, w = st.shape
    n = 512
    yy, xx = np.mgrid[0:n, 0:n]
    dx, dy = (xx - (n - 1) / 2) / (n / 2), (yy - (n - 1) / 2) / (n / 2)
    r = np.hypot(dx, dy)
    ang = (np.arctan2(dy, dx) / (2 * np.pi) + 0.5) * 2.0          # the texture twice round
    u = ((ang % 1.0) * w).astype(int) % w
    v = (np.clip(r, 0, 0.999) * h).astype(int)
    rays = st[v, u]
    rays = np.clip((rays - 0.45) / 0.55, 0, 1) ** 1.5               # the bright streaks only: separate rays
    fall = np.clip(1 - r, 0, 1) ** 1.2 * np.clip(r / 0.08, 0, 1)    # fade out to the rim, open centre (the core is there)
    g = np.clip(rays * fall * 1.4, 0, 1)
    return save(np.dstack([g, g, g, np.ones_like(g)]), out, alpha=False)


def save(rgba: np.ndarray, name: str, alpha: bool) -> str:
    TEXD.mkdir(parents=True, exist_ok=True)
    Image.fromarray((np.clip(rgba, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA").save(
        TEXD / f"{name}.dds", pixel_format="DXT5" if alpha else "DXT1")
    return TEXP + f"{name}.dds"


def quad(cell: int | None = None, flat: bool = False):
    """A 1 m quad centred on the origin: in XY facing +Z (camera-facing sprites), or flat = the same (the plugin lays the
    Ring node flat in the world; XY is Skyrim's ground plane). cell: the 4 x 4 atlas cell its UVs cover."""
    h = 0.5 * UNITS
    verts = [(-h, -h, 0.0), (h, -h, 0.0), (h, h, 0.0), (-h, h, 0.0)]
    if cell is None:
        u0, v0, u1, v1 = 0.0, 0.0, 1.0, 1.0
    else:
        r, c = divmod(cell, 4)
        e = 0.5 / (4 * CELL)   # half a texel in, so neighbouring frames don't bleed
        u0, u1 = c / 4 + e, (c + 1) / 4 - e
        v0, v1 = r / 4 + e, (r + 1) / 4 - e
    uvs = [(u0, v1), (u1, v1), (u1, v0), (u0, v0)]
    return verts, uvs, [(0.0, 0.0, 1.0)] * 4, [(0, 1, 2), (0, 2, 3)]


def add_shape(nif, parent, name: str, mesh, tex: str, additive: bool, color=(1.0, 1.0, 1.0, 1.0)) -> None:
    verts, uvs, norms, tris = mesh
    props = pynifly.NiShapeBuf()
    props.bufType = PynBufferTypes.BSTriShapeBufType
    sh = nif.createShapeFromData(name, verts, tris, uvs, norms, props=props, parent=parent)
    p = sh.shader.properties
    p.bufType = PynBufferTypes.BSEffectShaderPropertyBufType
    p.extraDataCount = 0
    p.controllerID = 0xFFFFFFFF
    p.Shader_Type = 0
    p.Shader_Flags_1 = SF1_ZBUFFER_TEST
    p.Shader_Flags_2 = SF2_DOUBLE_SIDED   # no depth write
    p.UV_Offset_U, p.UV_Offset_V, p.UV_Scale_U, p.UV_Scale_V = 0.0, 0.0, 1.0, 1.0
    p.textureClampMode = 0                # clamp: atlas cells and sprites never wrap
    for i, v in enumerate(color):
        p.baseColor[i] = v
    p.baseColorScale = 1.0
    p.falloffStartAngle, p.falloffStopAngle = 1.0, 0.0
    p.falloffStartOpacity, p.falloffStopOpacity = 1.0, 1.0
    p.softFalloffDepth = 0.0
    p.LightingInfluence = 0
    p.EnvMapMinLOD = 0
    sh.shader.name = name
    sh.set_texture("Diffuse", tex)
    sh.save_shader_attributes()
    sh.has_alpha_property = True
    sh.alpha_property.properties.flags = ALPHA_ADDITIVE if additive else ALPHA_BLEND
    sh.alpha_property.properties.threshold = 0
    sh.save_alpha_property()


def write(path: Path, build) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(path))
    build(nif)
    nif.save()
    NAYRU.fix_effect_shader(path)
    chk = pynifly.NifFile(str(path))
    print(f"  {path.name}: {len(chk.shapes)} shapes, nodes {sorted(n for n in chk.nodes if n != chk.rootNode.name)}")


def red_overlays() -> None:
    """The bomb's / bombchu's red as an additive layer over the model (2026-12-01, user: "bomb isnt glowing red like you
    showed"): Community Shaders adds a lit shader's emissive to the light before the albedo multiplies it
    (Lighting.hlsl `diffuseColor += emitColor`), so a red emissive on the navy bomb came out near black. This layer adds
    its red whatever the colour under it. Same geometry as the item NIF (mod/meshes/oot/items/<name>.nif, read back),
    pushed 0.25 units out along the normals; its texture is the remake's own emissive map (Mt_Obj_Bomb_Emm: the bomb's
    cellular heat pattern; Mt_Item_Bombchu_Emm) over a base fill of the body, times the albedo's alpha (the fuse's cut-out
    fibres add nothing). White: the plugin tints it and fades it with the fuse (item_models.inl UpdateBombs).
      bomb_red.nif / bombchu_red.nif: shapes Red_<shape>; textures bomb_red.dds / bombchu_red.dds"""
    items = ROOT / "mod" / "meshes" / "oot" / "items"
    for name, export, pre, fill in (("bomb", "Obj_Bomb.Obj_Bomb", "Mt_Obj_Bomb", "blue"),
                                    ("bombchu", "Item_Bombchu.Item_Bombchu", "Mt_Item_Bombchu", "all")):
        d = ROOT / "exported" / export
        emm = np.asarray(Image.open(d / f"{pre}_Emm.png").convert("L"), np.float32) / 255
        alb = np.asarray(Image.open(d / f"{pre}_Alb.png").convert("RGBA").resize(emm.shape[::-1], Image.LANCZOS),
                         np.float32) / 255
        if fill == "blue":   # the bomb's navy shell (blue-dominant), not the gold cap or the rope fuse
            body = np.clip((alb[..., 2] - np.maximum(alb[..., 0], alb[..., 1]) - 0.02) / 0.06, 0, 1)
        else:
            body = np.ones_like(emm)
        g = np.clip(0.4 * body + 0.85 * emm * np.maximum(body, 0.3), 0, 1) * alb[..., 3]
        tex = save(np.dstack([g, g, g, np.ones_like(g)]), f"{name}_red", alpha=False)
        src = pynifly.NifFile(str(items / f"{name}.nif"))
        meshes = []
        for s in src.shapes:
            v = np.asarray(s.verts, float)
            n = np.asarray(s.normals, float)
            v = v + n * 0.25
            meshes.append((f"Red_{s.name}", ([tuple(x) for x in v.tolist()], [tuple(x) for x in s.uvs],
                                              [tuple(x) for x in n.tolist()], [tuple(t) for t in s.tris])))

        def build(nif, meshes=meshes, tex=tex):
            for nm, mesh in meshes:
                add_shape(nif, nif.rootNode, nm, mesh, tex, additive=True, color=(1.0, 0.12, 0.05, 0.0))

        write(MESH / f"{name}_red.nif", build)


def main() -> None:
    red_overlays()
    fire = flipbook("Explosion_Thick_SingleShot_00_Fca", 12, fire_gain=1.0, fire_life=0.85)
    smoke = flipbook("Explosion_Billowy_SingleShot_01_Fca", 15, fire_gain=0.45, fire_life=0.35)
    flash = flash_tex("bomb_flash")
    ring = gray("Flare_Ramp_01_Ring_FiL", "bomb_ring")
    glow = gray("Glow_Square_Blur_00_Fi", "bomb_glow")

    def blast(nif):
        nodes = {}
        for n in ("Smoke", "Fire", "Flash", "Ring"):   # drawn in this order: smoke behind the fire, the flash on top
            nodes[n] = nif.add_block(n, pynifly.NiNodeBuf(), nif.rootNode)
        for k in range(15):
            add_shape(nif, nodes["Smoke"], f"Smoke_{k:02d}", quad(k), smoke, additive=False)
        for k in range(12):
            add_shape(nif, nodes["Fire"], f"Fire_{k:02d}", quad(k), fire, additive=False)
        add_shape(nif, nodes["Flash"], "FlashQuad", quad(), flash, additive=True, color=(1.0, 0.95, 0.75, 1.0))
        add_shape(nif, nodes["Ring"], "RingQuad", quad(flat=True), ring, additive=True, color=(1.0, 0.8, 0.45, 1.0))

    def halo(nif):
        add_shape(nif, nif.rootNode, "Glow", quad(), glow, additive=True, color=(1.0, 0.12, 0.06, 1.0))

    write(MESH / "bomb_explosion.nif", blast)
    write(MESH / "bomb_glow.nif", halo)

    star, rays = nut_star("dekunut_star"), nut_rays("dekunut_rays")

    def nut(nif):
        for n, tex, col in (("Rays", rays, (1.0, 0.97, 0.8, 1.0)), ("Core", flash, (1.0, 0.98, 0.85, 1.0)),
                            ("Star", star, (1.0, 1.0, 0.92, 1.0))):
            node = nif.add_block(n, pynifly.NiNodeBuf(), nif.rootNode)
            add_shape(nif, node, f"{n}Quad", quad(), tex, additive=True, color=col)

    write(MESH / "dekunut_flash.nif", nut)
    print("textures:", fire, smoke, flash, ring, glow)


if __name__ == "__main__":
    main()
