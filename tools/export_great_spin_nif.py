"""The Great Spin's look for Skyrim (user, 2026-11-29: "make sure great spin has the same or very similar visual effect
as it does in oot").

The remake draws the spin attack with the Vfx3 emitter sets Ply_Attack_Rotation_00/01 (and _Light_ for the magic one)
in romfs/Effect/static.vsetb: a cylinder-volume emitter ("Spin", "MainEffect") of the light-streak texture
Glow_Shape_Attack_00_Fi (short horizontal streaks), broken up by the wispy Noise_Web_00_Fi; the charge on the blade is
Ply_ChargeLv2/Lv3 (glows, Glow_Square_Blur_00_Fi among them). OoT itself (En_M_Thunder) draws the same thing: a band of
light whirling round Link at sword height, a big golden one for the Great Spin.

This builds, in OoT model units (70 per metre; the plugin hangs them on Link's model root / sword joint):
  great_spin.nif       GreatSpin_Core  - a band round Link (radius 1 m, 0.26 m tall), the streak texture twice
                                         round, masked by the web noise, soft top and bottom
                       GreatSpin_Haze  - a wider, taller band of the web noise alone (the glow round the streaks)
  great_spin_glow.nif  GreatSpin_Glow  - three crossed quads along the blade (joint +Z), the remake's soft glow:
                                         the charged blade
All unlit BSEffectShaderProperty, additive, double sided, no depth write. White textures: the plugin tints them
(baseColor) gold to orange as OoT's prim/env colours do, spins, grows and fades them (src/great_spin.inl).

in:  work/greatspin/png/{Glow_Shape_Attack_00_Fi,Noise_Web_00_Fi,Glow_Square_Blur_00_Fi}.png (tools/build_assets.py,
     step "items": romfs Tex/*.bntx.zs -> BntxDump)
out: mod/meshes/oot/fx/great_spin.nif, great_spin_glow.nif; mod/textures/oot/fx/great_spin_{streaks,haze,glow}.dds
"""
from __future__ import annotations

import importlib.util
import math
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

PNG = ROOT / "work" / "greatspin" / "png"
MESH = ROOT / "mod" / "meshes" / "oot" / "fx"
TEXD = ROOT / "mod" / "textures" / "oot" / "fx"
UNITS = 70.0

SF1_ZBUFFER_TEST = 1 << 31
SF2_DOUBLE_SIDED = 1 << 4
ALPHA_ADDITIVE = 1 | (6 << 1) | (0 << 5)  # SRC_ALPHA, ONE


def load(name: str) -> np.ndarray:
    p = PNG / f"{name}.png"
    if not p.exists():
        raise SystemExit(f"{p} missing: run python tools/build_assets.py --only items (it extracts the remake's textures)")
    return np.asarray(Image.open(p).convert("RGBA")).astype(np.float32)[..., 0] / 255.0


def save(gray: np.ndarray, name: str) -> str:
    TEXD.mkdir(parents=True, exist_ok=True)
    g = np.clip(gray, 0.0, 1.0)
    rgba = np.dstack([g, g, g, np.ones_like(g)])
    Image.fromarray((rgba * 255 + 0.5).astype(np.uint8), "RGBA").save(TEXD / f"{name}.dds", pixel_format="DXT1")
    return f"textures\\oot\\fx\\{name}.dds"


def resize(a: np.ndarray, w: int, h: int) -> np.ndarray:
    return np.asarray(Image.fromarray((a * 255).astype(np.uint8)).resize((w, h), Image.BILINEAR)).astype(np.float32) / 255


def textures() -> dict[str, str]:
    streak = load("Glow_Shape_Attack_00_Fi")  # 256x256, streaks up to ~0.78
    web = load("Noise_Web_00_Fi")             # 512x512, 0.25..0.95
    glow = load("Glow_Square_Blur_00_Fi")
    h, w = streak.shape
    v = (np.arange(h) + 0.5) / h
    edge = np.sin(np.pi * v)[:, None] ** 0.8              # soft top and bottom (V runs across the band once)
    webs = resize(web, w, h)
    mask = np.clip((webs - 0.35) / 0.55, 0.0, 1.0)        # the wisps: dark gaps, bright strands
    # the streaks drawn out along the spin (the remake's particles fly round fast: long trails, not dots)
    s = streak / max(streak.max(), 1e-3)
    trail = sum(np.roll(s, k, axis=1) * (1.0 - k / 48.0) for k in range(48))
    trail = trail / max(np.percentile(trail, 99.5), 1e-3)
    core = np.clip(trail * (0.45 + 0.55 * mask), 0, 1)
    core = np.clip(np.maximum(core, 0.45 * mask) + 0.12, 0, 1) * edge  # the whirl's sheet of light between them
    hv = (np.arange(web.shape[0]) + 0.5) / web.shape[0]
    haze = np.clip((web - 0.3) / 0.65, 0, 1) * (np.sin(np.pi * hv)[:, None] ** 1.5) * 0.85
    glow = glow / max(glow.max(), 1e-3)
    return {"streaks": save(core, "great_spin_streaks"), "haze": save(haze, "great_spin_haze"),
            "glow": save(glow, "great_spin_glow")}


def band(radius: float, height: float, segments: int, u_repeat: float):
    verts, uvs, norms, tris = [], [], [], []
    for i in range(segments + 1):  # the seam gets its own column (u 0 and u_repeat)
        a = 2 * math.pi * i / segments
        c, s = math.cos(a), math.sin(a)
        for k, y in enumerate((-height / 2, height / 2)):
            verts.append((radius * c, y, radius * s))
            uvs.append((u_repeat * i / segments, 1.0 - k))
            norms.append((c, 0.0, s))
    for i in range(segments):
        a, b, c2, d = 2 * i, 2 * i + 1, 2 * i + 2, 2 * i + 3
        tris += [(a, c2, b), (b, c2, d)]
    return verts, uvs, norms, tris


def crossed_quads(z0: float, z1: float, half_w: float, planes: int = 3):
    verts, uvs, norms, tris = [], [], [], []
    for p in range(planes):
        a = math.pi * p / planes
        dx, dy = math.cos(a) * half_w, math.sin(a) * half_w
        n = (-math.sin(a), math.cos(a), 0.0)
        base = len(verts)
        for (x, y, z), uv in (((-dx, -dy, z0), (0, 1)), ((dx, dy, z0), (1, 1)), ((dx, dy, z1), (1, 0)), ((-dx, -dy, z1), (0, 0))):
            verts.append((x, y, z))
            uvs.append(uv)
            norms.append(n)
        tris += [(base, base + 1, base + 2), (base, base + 2, base + 3)]
    return verts, uvs, norms, tris


def add_shape(nif, name: str, mesh, tex: str) -> None:
    verts, uvs, norms, tris = mesh
    props = pynifly.NiShapeBuf()
    props.bufType = PynBufferTypes.BSTriShapeBufType
    sh = nif.createShapeFromData(name, verts, tris, uvs, norms, props=props)
    p = sh.shader.properties
    p.bufType = PynBufferTypes.BSEffectShaderPropertyBufType
    p.extraDataCount = 0
    p.controllerID = 0xFFFFFFFF
    p.Shader_Type = 0
    p.Shader_Flags_1 = SF1_ZBUFFER_TEST
    p.Shader_Flags_2 = SF2_DOUBLE_SIDED  # no depth write: Link stays visible inside
    p.UV_Offset_U, p.UV_Offset_V, p.UV_Scale_U, p.UV_Scale_V = 0.0, 0.0, 1.0, 1.0
    p.textureClampMode = 3
    for i, v in enumerate((1.0, 0.85, 0.45, 1.0)):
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
    sh.alpha_property.properties.flags = ALPHA_ADDITIVE
    sh.alpha_property.properties.threshold = 0
    sh.save_alpha_property()


def write(path: Path, shapes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(path))
    for name, mesh, tex in shapes:
        add_shape(nif, name, mesh, tex)
    nif.save()
    NAYRU.fix_effect_shader(path)
    chk = pynifly.NifFile(str(path))
    for s in chk.shapes:
        print(f"  {path.name} {s.name}: {len(s.verts)} verts, {len(s.tris)} tris, {s.shader.blockname}")


def main() -> None:
    tex = textures()
    write(MESH / "great_spin.nif", [
        ("GreatSpin_Core", band(1.0 * UNITS, 0.26 * UNITS, 48, 2.0), tex["streaks"]),
        ("GreatSpin_Haze", band(1.08 * UNITS, 0.42 * UNITS, 48, 2.0), tex["haze"]),
    ])
    # along the blade: OoT's sword joint has the blade on +Z (plugin.cpp kHandMount), ~0.1-0.9 m from the grip
    write(MESH / "great_spin_glow.nif", [("GreatSpin_Glow", crossed_quads(0.05 * UNITS, 0.95 * UNITS, 0.13 * UNITS), tex["glow"])])
    print("wrote", MESH / "great_spin.nif", MESH / "great_spin_glow.nif", "and", ", ".join(tex.values()))


if __name__ == "__main__":
    main()
