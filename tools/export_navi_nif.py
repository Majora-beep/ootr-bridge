"""Write Navi (the remake's Npc_Navi model) as a Skyrim SE NIF for the bridge's lock-on, keeping her own skeleton.

Input: exported/Npc_Navi.Npc_Navi/Npc_Navi.dae (+ PNGs), made by
    extracted/: Model/Npc_Navi.Npc_Navi.bfres + Tex/Npc_Navi_*.bntx (decompressed from romfs with the zs dictionary)
    powershell -File tools/bfres2dae/run.ps1 Model/Npc_Navi.Npc_Navi.bfres
Same route as Link (export_oot_skeleton_nif.py): DAE geometry, skin weights, inverse binds and joint tree written with
PyNifly's low-level API, every bone node keeping Navi's bind transform and name, so the plugin can set each node's
local transform from her sampled OoT animations (tools/bake_navi_anims.py). Axes stay OoT's (Y up); lengths are
Skyrim units (metres x 70).

Shapes, ported from how the remake draws her (2026-11-29, user: "the way she gives off light and her model itself should
be much closer to how it is in oot ... feel free to completely port her over"; recon notes in work/navi_fx/NOTES.md):
  Navi_Body   her body: the remake's Mt_Body is an emissive "curve fuzz" ball (emission 1.5 in her colour, velvet rim,
              fur noise). Here: lighting shader, emissive in her colour (the plugin tints it), mult 0.9
  Navi_Fur    her fur shell (Mt_Body_AlphaMask, the same fuzz material with alpha): unskinned under Head, x1.2, the
              remake's fur noise (Mt_Body_Npc_Navi2_Alb) on an additive effect shader whose view falloff stands in for the
              fuzz rim (rim power 4: faint face-on, bright at the edge)
  Navi_Wings  her wings: the remake's are translucent with emission from their own _Emc map (intensity 0.8), so a glow
              shader here (glow map = _Emc, emissive mult 0.8, albedo alpha x0.7), not tinted by her colour
  NaviHalo    node the plugin turns to the camera, with her effect's two glows (Effect/Dm_Npc_Navi Npc_Navi_Wait_01:
              Glow_Inside, Glow_Outside, on octagon planes, textures Noise_Gaussian_00_Fi / Noise_Cloud_02_Fi and the
              pastel Gradation_Ramp_Color_01_Fc):
    NaviGlowIn  / Navi_GlowIn   inner glow round her body: soft falloff x Noise_Gaussian
    NaviGlowOut / Navi_GlowOut  outer glow: wider, fainter, x Noise_Cloud, a faint pastel shimmer from the ramp
              The plugin spins the two nodes against each other so the noise churns like the remake's scrolling noise.
The plugin tints the layers in her colour, flickers them with the effect's own brightness curve, and hangs a point light
on her (the effect's PointLight emitter; its colour in the file is 0.75 0.95 1.0).
The remake textures come from the user's romfs (work/navi_fx/png, made here on the first run).

    python -I tools/export_navi_nif.py
out: mod/meshes/oot/navi/navi.nif, mod/textures/oot/navi/*.dds
"""
from __future__ import annotations

import importlib.util
import json
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("linkexp", ROOT / "tools" / "export_oot_skeleton_nif.py")
LX = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LX)
pynifly, PynBufferTypes, TransformBuf = LX.pynifly, LX.PynBufferTypes, LX.TransformBuf
spec = importlib.util.spec_from_file_location("nayruexp", ROOT / "tools" / "export_nayru_nif.py")
NY = importlib.util.module_from_spec(spec)
spec.loader.exec_module(NY)  # fix_effect_shader: nifly's SE effect shader blocks

SRC = ROOT / "exported" / "Npc_Navi.Npc_Navi"
DAE = SRC / "Npc_Navi.dae"
OUT = ROOT / "mod" / "meshes" / "oot" / "navi" / "navi.nif"
TEX_DIR = ROOT / "mod" / "textures" / "oot" / "navi"
TEX_PREFIX = "textures\\oot\\navi\\"
UNITS = LX.UNITS
NS = LX.NS
# metres (her body is 0.09 m across; the plugin scales her by NaviScale): sprite radius, distance toward the camera
LAYERS = {  # name: (node, radius, toward the camera)
    # 2026-11-29 test: "she needs some more light at her core" -> in front of her body (its middle lights up)
    # 2026-11-30 screenshot: "navi's brightness is correct but the size of the ball of light is too big" - the inner
    # glow (0.06 m, brighter than white) was a disc wider than her body (0.045 m radius): now inside her body's outline
    "Navi_GlowIn": ("NaviGlowIn", 0.035, 0.03),  # was 0.06 / 0.045 (2026-11-29: 0.09)
    "Navi_GlowOut": ("NaviGlowOut", 0.065, 0.0),  # was 0.11: the remake's bloom is tight round the orb
}
FUR_SCALE = 1.08  # her fur shell just round her body (0.049 m -> ~0.053 m)
DUST_COUNT, DUST_RADIUS = 32, 0.03  # her fairy dust trail (Npc_Fairy FairyDust_Follow_00): sparkles the plugin places
NAVI_COLOR = (0.75, 0.95, 1.0)  # her light's colour in Effect/Dm_Npc_Navi (PointLight)
FX_PNG = ROOT / "work" / "navi_fx" / "png"
FX_TEX = ["Noise_Gaussian_00_Fi", "Noise_Cloud_02_Fi", "Gradation_Ramp_Color_01_Fc"]

SF1_SPECULAR, SF1_SKINNED, SF1_MODEL_SPACE_NORMALS, SF1_OWN_EMIT = 1 << 0, 1 << 1, 1 << 12, 1 << 22
SF1_USE_FALLOFF, SF1_SOFT_EFFECT, SF1_ZBUFFER_TEST = 1 << 6, 1 << 30, 1 << 31
SF2_ZBUFFER_WRITE, SF2_DOUBLE_SIDED, SF2_GLOW_MAP = 1 << 0, 1 << 4, 1 << 6
# NiAlphaProperty: bit 0 blend on, bits 1-4 source factor, bits 5-8 destination factor (6 = SRC_ALPHA,
# 7 = INV_SRC_ALPHA, 0 = ONE)
ALPHA_BLEND = 1 | (6 << 1) | (7 << 5)
ALPHA_ADDITIVE = 1 | (6 << 1) | (0 << 5)


def load(name: str) -> np.ndarray:
    return np.asarray(Image.open(SRC / f"{name}.png").convert("RGBA")).astype(np.float32) / 255


def textures() -> None:
    TEX_DIR.mkdir(parents=True, exist_ok=True)
    flat = np.zeros((8, 8, 4), np.float32)
    flat[..., :2] = 0.5
    flat[..., 2] = 1.0
    LX_save = LX_save_dds
    # body: her albedo is a 1x1 neutral grey; lightened so the emissive tint reads as her colour
    LX_save(np.full((8, 8, 4), 0.85, np.float32), TEX_DIR / "navi_body_d.dds", False)
    LX_save(flat, TEX_DIR / "navi_body_n.dds", False)
    alb, emc = load("Npc_Navi_Wings_Alb.00"), load("Npc_Navi_Wings_Emc.00")
    # 2026-11-29, the user's screenshots of the remake: every fairy's wings are soft white glowing petals, so the
    # _Emc colours are kept only as a faint pearly tint (15%) and the wings are mostly opaque
    white = np.ones_like(emc[..., :3])
    LX_save(np.dstack([white, alb[..., 3] * 0.9]), TEX_DIR / "navi_wings_d.dds", True)
    LX_save(np.dstack([white * 0.85 + emc[..., :3] * 0.15, np.ones_like(emc[..., 0])]), TEX_DIR / "navi_wings_g.dds",
            False)
    nrm = load("Npc_Navi_Wings_Nrm")
    n = nrm.copy()
    xy = nrm[..., :2] * 2 - 1
    n[..., 2] = (np.sqrt(np.clip(1 - (xy ** 2).sum(-1), 0, 1)) + 1) / 2  # two-channel source: rebuild blue
    n[..., 3] = 0.1
    LX_save(n, TEX_DIR / "navi_wings_n.dds", True)
    # her glows: the remake's noise on a soft radial falloff (white rgb: the plugin's tint is the colour)
    fx = fx_textures()
    s = 256  # 2026-11-29: 128 px DXT5 looked pixelated up close; 256 px uncompressed
    v, u = (np.mgrid[0:s, 0:s] + 0.5) / s * 2 - 1
    r = np.sqrt(u ** 2 + v ** 2)
    ang = (np.arctan2(v, u) / (2 * np.pi)) % 1.0

    def noise(name):
        im = Image.fromarray((fx[name] * 255).astype(np.uint8)).resize((s, s), Image.BILINEAR)
        return np.asarray(im).astype(np.float32)[..., 0] / 255

    def save_glow(a, rgb, name):
        out = np.ones((s, s, 4), np.float32)
        out[..., :3] = rgb
        a = np.clip(a, 0, None) * (r < 1)
        out[..., 3] = a / a.max()
        LX_save(out, TEX_DIR / name, "raw")

    falloff_in = np.exp(-(r / 0.5) ** 2) - np.exp(-(1 / 0.5) ** 2)
    save_glow(falloff_in * (0.55 + 0.45 * noise("Noise_Gaussian_00_Fi")), 1.0, "navi_glowin_d.dds")
    ramp = fx["Gradation_Ramp_Color_01_Fc"][:, 0, :3]  # 256 pastel colours top to bottom
    shimmer = ramp[np.clip((ang * (len(ramp) - 1)).astype(int), 0, len(ramp) - 1)]
    save_glow(np.clip(1 - r, 0, 1) ** 2 * (0.5 + 0.5 * noise("Noise_Cloud_02_Fi")), 0.7 + 0.3 * shimmer,
              "navi_glowout_d.dds")
    # fairy dust: a soft dot with a faint four-point glint
    dust = np.exp(-(r / 0.28) ** 2) + 0.35 * (np.exp(-(v / 0.05) ** 2) + np.exp(-(u / 0.05) ** 2)) * np.clip(1 - r, 0, 1) ** 2
    save_glow(dust, 1.0, "navi_dust_d.dds")
    # fur: the remake's own fur noise (greyscale); its fuzz noise intensity is 0.7; alpha 1 (the falloff fades it)
    fur = load("Mt_Body_Npc_Navi2_Alb")[..., 0]
    fur = 0.3 + 0.7 * np.clip((fur - 0.15) / 0.85, 0, 1)
    LX_save(np.dstack([fur, fur, fur, np.ones_like(fur)]), TEX_DIR / "navi_fur_d.dds", True)


def fx_textures() -> dict:
    """The remake's effect textures as float RGBA arrays, from work/navi_fx/png; made from the user's romfs when missing
    (zs dictionary, then tools/bfres2dae/bntxdump.ps1)."""
    if not all((FX_PNG / f"{n}.png").exists() for n in FX_TEX):
        import subprocess
        sys.path.insert(0, str(ROOT / "tools"))
        import oot_banc
        import zstandard as zstd
        game = Path(json.loads((ROOT / "ootr_paths.json").read_text())["game"])
        out = ROOT / "work" / "navi_fx" / "bntx"
        out.mkdir(parents=True, exist_ok=True)
        for n in FX_TEX:
            src = game / "romfs" / "Tex" / f"{n}.bntx.zs"
            d = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for(src.name)).decompress(src.read_bytes(),
                                                                                     max_output_size=64 << 20)
            (out / f"{n}.bntx").write_bytes(d)
            subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                            str(ROOT / "tools" / "bfres2dae" / "bntxdump.ps1"), str(out / f"{n}.bntx"), str(FX_PNG)],
                           check=True)
    return {n: np.asarray(Image.open(FX_PNG / f"{n}.png").convert("RGBA")).astype(np.float32) / 255 for n in FX_TEX}


def LX_save_dds(arr, path, alpha):
    """alpha: True DXT5, False DXT1, "raw" uncompressed 32-bit RGBA (soft gradients without block artefacts)."""
    im = Image.fromarray((np.clip(arr, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")
    if alpha == "raw":
        im.save(path)
    else:
        im.save(path, pixel_format="DXT5" if alpha else "DXT1")


def joints():
    """Joint tree from the DAE's Armature node: name, parent index, local 4x4 (metres)."""
    root = ET.parse(DAE).getroot()
    arm = root.find(".//c:node[@id='Armature']", NS)
    out = []

    def walk(node, parent):
        for ch in node.findall("c:node", NS):
            if ch.get("type") != "JOINT":
                continue
            m = np.array(ch.find("c:matrix", NS).text.split(), float).reshape(4, 4)
            out.append({"name": ch.get("name"), "parent": parent, "local": m})
            walk(ch, len(out) - 1)

    walk(arm, -1)
    for j in out:
        j["world"] = j["local"] if j["parent"] < 0 else out[j["parent"]]["world"] @ j["local"]
    return out


def main() -> None:
    OUT.parent.mkdir(parents=True, exist_ok=True)
    textures()
    LX.DAE = DAE
    geoms, skins = LX.read_dae()
    skel = joints()
    names = [j["name"] for j in skel]
    index = {n: i for i, n in enumerate(names)}

    tmpl = pynifly.NifFile(str(LX.TEMPLATE))
    cloth_tmpl = {s.name: s for s in tmpl.shapes}["Link_Angin_Hood_B"]

    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(OUT))
    head_node = None
    for j in skel:
        n = nif.add_node(j["name"], LX.xform_buf(j["local"]), names[j["parent"]] if j["parent"] >= 0 else None)
        if j["name"] == "Head":
            head_node = n
    nif.add_node("NaviHalo", LX.xform_buf(np.eye(4)), "Head")

    def shader(sh, emissive, mult, sf1_set=0, sf1_clear=0, sf2_set=0, sf2_clear=0, shader_type=None):
        for f, _ in type(cloth_tmpl.shader.properties)._fields_:
            setattr(sh.shader.properties, f, getattr(cloth_tmpl.shader.properties, f))
        p = sh.shader.properties
        p.Shader_Flags_1 = (p.Shader_Flags_1 & ~(SF1_SPECULAR | SF1_MODEL_SPACE_NORMALS | sf1_clear)) | SF1_OWN_EMIT | sf1_set
        p.Shader_Flags_2 = (p.Shader_Flags_2 & ~sf2_clear) | sf2_set
        for i, v in enumerate((*emissive, 1.0)):
            p.Emissive_Color[i] = v
        p.Emissive_Mult = mult
        p.Spec_Str = 0.0
        if shader_type is not None:
            p.Shader_Type = shader_type

    report = []
    for gid, g in geoms.items():
        mat = g["material"]
        if mat not in ("Mt_Body", "Mt_Wings"):
            print("skip", g["name"], mat)
            continue
        sk = skins[gid]
        nv = len(g["pos"])
        W = np.zeros((nv, len(sk["names"])))
        k = 0
        for vi, n in enumerate(sk["vcount"]):
            for _ in range(n):
                row = sk["v"][k]
                W[vi, row[sk["joff"]]] += sk["wvals"][row[sk["woff"]]]
                k += 1
        order = np.argsort(-W, axis=1)
        keep = np.zeros_like(W, bool)
        np.put_along_axis(keep, order[:, :4], True, axis=1)
        W = np.where(keep, W, 0.0)
        W /= np.maximum(W.sum(axis=1, keepdims=True), 1e-9)
        used = [b for b in range(len(sk["names"])) if (W[:, b] > 0).any()]
        shape_name = "Navi_Body" if mat == "Mt_Body" else "Navi_Wings"
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sh = nif.createShapeFromData(shape_name, [tuple(v) for v in (g["pos"] * UNITS).tolist()],
                                     [tuple(t) for t in g["tris"].tolist()], [(u, 1.0 - v) for u, v in g["uv"]],
                                     [tuple(n) for n in g["nrm"].tolist()], props=props)
        sh.skin()
        sh.set_global_to_skin(TransformBuf())
        for b in used:
            jn = sk["names"][b]
            jp = skel[index[jn]]["parent"]
            sh.add_bone(jn, LX.xform_buf(skel[index[jn]]["local"]), names[jp] if jp >= 0 else None)
        for b in used:
            jn = sk["names"][b]
            sh.set_skin_to_bone_xform(jn, LX.xform_buf(np.linalg.inv(skel[index[jn]]["world"])))
            sh.setShapeWeights(jn, [(vi, float(W[vi, b])) for vi in np.nonzero(W[:, b])[0]])
        sh.set_partitions([pynifly.SkyPartition(part_id=32, flags=0, namedict=nif.dict)], [0] * len(g["tris"]))
        if mat == "Mt_Body":
            shader(sh, NAVI_COLOR, 1.3)
            tex = ("navi_body_d.dds", "navi_body_n.dds")
        else:  # glow shader: emission from her wings' own _Emc colours (the remake's ns_emission_intensity 0.8)
            shader(sh, (1.0, 1.0, 1.0), 1.1, sf2_set=SF2_DOUBLE_SIDED | SF2_GLOW_MAP, sf2_clear=SF2_ZBUFFER_WRITE,
                   shader_type=2)
            tex = ("navi_wings_d.dds", "navi_wings_n.dds")
        sh.shader.name = shape_name
        sh.save_shader_attributes()
        sh.set_texture("Diffuse", TEX_PREFIX + tex[0])
        sh.set_texture("Normal", TEX_PREFIX + tex[1])
        if mat == "Mt_Wings":
            sh.set_texture("Glow", TEX_PREFIX + "navi_wings_g.dds")
            sh.has_alpha_property = True
            sh.alpha_property.properties.flags = ALPHA_BLEND
            sh.alpha_property.properties.threshold = 0
            sh.save_alpha_property()
        report.append({"name": shape_name, "verts": nv, "tris": len(g["tris"]), "bones": [sk["names"][b] for b in used]})
        print(f"{shape_name}: {nv} verts, {len(g['tris'])} tris, bones {[sk['names'][b] for b in used]}")

    def effect(sh, tex, color, scale, falloff=None, soft=0.0, clamp=0):
        """Unlit additive BSEffectShaderProperty (as tools/export_nayru_nif.py; fixed up after saving)."""
        p = sh.shader.properties
        p.bufType = PynBufferTypes.BSEffectShaderPropertyBufType
        p.extraDataCount = 0
        p.controllerID = 0xFFFFFFFF
        p.Shader_Type = 0
        p.Shader_Flags_1 = SF1_ZBUFFER_TEST | (SF1_USE_FALLOFF if falloff else 0) | (SF1_SOFT_EFFECT if soft else 0)
        p.Shader_Flags_2 = SF2_DOUBLE_SIDED  # no z-buffer write
        p.UV_Offset_U, p.UV_Offset_V, p.UV_Scale_U, p.UV_Scale_V = 0.0, 0.0, 1.0, 1.0
        p.textureClampMode = clamp  # 0 clamp both ways (sprites), 3 wrap both ways
        for i, c in enumerate((*color, 1.0)):
            p.baseColor[i] = c
        p.baseColorScale = scale
        fs = falloff or (1.0, 0.0, 1.0, 1.0)
        p.falloffStartAngle, p.falloffStopAngle, p.falloffStartOpacity, p.falloffStopOpacity = fs
        p.softFalloffDepth = soft
        p.LightingInfluence = 0
        p.EnvMapMinLOD = 0
        sh.shader.name = sh.name
        sh.set_texture("Diffuse", TEX_PREFIX + tex)
        sh.save_shader_attributes()
        sh.has_alpha_property = True
        sh.alpha_property.properties.flags = ALPHA_ADDITIVE
        sh.alpha_property.properties.threshold = 0
        sh.save_alpha_property()

    # her fur shell: unskinned under Head (her body follows Head; the fur bones only jiggle), in Head's bind space
    head_inv = np.linalg.inv(skel[index["Head"]]["world"])
    for g in geoms.values():
        if g["material"] != "Mt_Body_AlphaMask":
            continue
        pos = np.asarray(g["pos"], float)
        c = pos.mean(axis=0)
        pos = c + (pos - c) * FUR_SCALE
        loc = (head_inv @ np.c_[pos, np.ones(len(pos))].T).T[:, :3] * UNITS
        nrm = (head_inv[:3, :3] @ np.asarray(g["nrm"], float).T).T
        nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        fs = nif.createShapeFromData("Navi_Fur", [tuple(v) for v in loc.tolist()], [tuple(t) for t in g["tris"].tolist()],
                                     [(u, 1.0 - v) for u, v in g["uv"]], [tuple(n) for n in nrm.tolist()], props=props,
                                     parent=head_node)
        # the fuzz rim (power 4): faint where it faces the camera, bright toward the edge
        effect(fs, "navi_fur_d.dds", NAVI_COLOR, 0.5, falloff=(0.6, 0.0, 0.5, 1.0), clamp=3)  # no visible ring
        print(f"Navi_Fur: {len(loc)} verts, {len(g['tris'])} tris, under Head")
        break

    # her effect's glows: planes in the NaviHalo node's XY plane (the plugin turns NaviHalo so +Z faces the camera),
    # each on its own node the plugin spins
    looks = {  # texture, colour (the plugin re-tints), brightness, soft-effect depth (Skyrim units)
        "Navi_GlowIn": ("navi_glowin_d.dds", NAVI_COLOR, 2.0, 0.0),
        "Navi_GlowOut": ("navi_glowout_d.dds", NAVI_COLOR, 0.4, 10.0),
    }
    for name, (node, radius, toward) in LAYERS.items():
        parent = nif.add_node(node, LX.xform_buf(np.eye(4)), "NaviHalo")
        r, z = radius * UNITS, toward * UNITS
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sp = nif.createShapeFromData(name, [(-r, -r, z), (r, -r, z), (r, r, z), (-r, r, z)], [(0, 1, 2), (0, 2, 3)],
                                     [(0, 1), (1, 1), (1, 0), (0, 0)], [(0, 0, 1)] * 4, props=props, parent=parent)
        tex, color, scale, soft = looks[name]
        effect(sp, tex, color, scale, soft=soft)
    # her fairy dust: small sparkles on their own nodes under NaviDust; the plugin places each in the world (it spawns
    # them along her path, drifts, shrinks and hides them)
    nif.add_node("NaviDust", LX.xform_buf(np.eye(4)), None)
    r = DUST_RADIUS * UNITS
    for k in range(DUST_COUNT):
        node = nif.add_node(f"NaviDust{k:02d}", LX.xform_buf(np.eye(4)), "NaviDust")
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sp = nif.createShapeFromData(f"Navi_Dust{k:02d}", [(-r, -r, 0), (r, -r, 0), (r, r, 0), (-r, r, 0)],
                                     [(0, 1, 2), (0, 2, 3)], [(0, 1), (1, 1), (1, 0), (0, 0)], [(0, 0, 1)] * 4,
                                     props=props, parent=node)
        effect(sp, "navi_dust_d.dds", NAVI_COLOR, 1.6)
    nif.save()
    NY.fix_effect_shader(OUT)

    chk = pynifly.NifFile(str(OUT))
    for s in chk.shapes:
        q = s.shader.properties
        print(f"  {s.name}: {len(s.verts)} verts, SF1 {q.Shader_Flags_1:#010x} SF2 {q.Shader_Flags_2:#010x}, "
              f"alpha {s.alpha_property.properties.flags if s.has_alpha_property else '-'}, parent "
              f"{s.parent.name if s.parent else '?'}")
    print("nodes:", [n for n in chk.nodes])
    OUT.with_suffix(".json").write_text(json.dumps({"shapes": report, "joints": names}, indent=1))
    print("wrote", OUT)


if __name__ == "__main__":
    main()
