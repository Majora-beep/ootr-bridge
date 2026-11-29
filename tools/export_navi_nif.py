"""Write Navi (the remake's Npc_Navi model) as a Skyrim SE NIF for the bridge's lock-on, keeping her own skeleton.

Input: exported/Npc_Navi.Npc_Navi/Npc_Navi.dae (+ PNGs), made by
    extracted/: Model/Npc_Navi.Npc_Navi.bfres + Tex/Npc_Navi_*.bntx (decompressed from romfs with the zs dictionary)
    powershell -File tools/bfres2dae/run.ps1 Model/Npc_Navi.Npc_Navi.bfres
Same route as Link (export_oot_skeleton_nif.py): DAE geometry, skin weights, inverse binds and joint tree written with
PyNifly's low-level API, every bone node keeping Navi's bind transform and name, so the plugin can set each node's
local transform from her sampled OoT animations (tools/bake_navi_anims.py). Axes stay OoT's (Y up); lengths are
Skyrim units (metres x 70).

Shapes: body (her own geometry, lit by its emissive colour, which the plugin tints: near white in the middle of her
colour, like OoT's light ball), wings (her wing texture: iridescent colour from the _Emc map, cut-out from the albedo's
alpha, alpha-blended), and her light, all unlit BSEffectShaderProperty, additive, no z-write (2026-11-29, user: "she
should be a light source like in oot, she looks very flat"):
  Navi_Fur    her fur shell (Mt_Body_AlphaMask) again, now unskinned under Head and blown up a little, textured with the
              remake's own fur noise (Mt_Body_Npc_Navi2_Alb) and a view falloff (faint face-on, bright at the rim), so
              her body reads as a fuzzy ball of light instead of a flat disc
  NaviHalo    node the plugin turns to the camera every frame (+Z at the camera), with the sprites:
    Navi_Core   small white-hot blob just in front of her body (the bloom source)
    Navi_Glow   her colour, round her body
    Navi_Aura   wide faint haze (soft effect: fades where it meets walls / Link instead of cutting a hard line)
    NaviFlare   node the plugin spins slowly, with Navi_Flare: a four-point star glint
The sprite textures are generated here (no game data). The plugin tints every layer (BSEffectShaderMaterial baseColor),
breathes them, and hangs a real point light (NiPointLight) on her that lights Link and the world in her colour.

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
LAYERS = {
    # 2026-11-29 tests: too big indoors, then (smaller) flat outdoors -> outdoor sizes here, the plugin shrinks the
    # halo indoors (NaviIndoorSize)
    "Navi_Core": (0.065, 0.05),
    "Navi_Glow": (0.22, 0.0),
    "Navi_Aura": (0.55, 0.0),
    "Navi_Flare": (0.32, 0.03),
}
FUR_SCALE = 1.25  # her fur shell blown up round her body (0.049 m -> ~0.06 m)

SF1_SPECULAR, SF1_SKINNED, SF1_MODEL_SPACE_NORMALS, SF1_OWN_EMIT = 1 << 0, 1 << 1, 1 << 12, 1 << 22
SF1_USE_FALLOFF, SF1_SOFT_EFFECT, SF1_ZBUFFER_TEST = 1 << 6, 1 << 30, 1 << 31
SF2_ZBUFFER_WRITE, SF2_DOUBLE_SIDED = 1 << 0, 1 << 4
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
    wings = np.dstack([emc[..., :3], alb[..., 3] * 0.85])
    LX_save(wings, TEX_DIR / "navi_wings_d.dds", True)
    nrm = load("Npc_Navi_Wings_Nrm")
    n = nrm.copy()
    xy = nrm[..., :2] * 2 - 1
    n[..., 2] = (np.sqrt(np.clip(1 - (xy ** 2).sum(-1), 0, 1)) + 1) / 2  # two-channel source: rebuild blue
    n[..., 3] = 0.1
    LX_save(n, TEX_DIR / "navi_wings_n.dds", True)
    # her light: white colour (the plugin's tint is the colour), alpha = the shape. Each layer its own texture, so
    # Skyrim never shares one effect material between two layers the plugin tints differently.
    s = 128
    v, u = (np.mgrid[0:s, 0:s] + 0.5) / s * 2 - 1
    r = np.sqrt(u ** 2 + v ** 2)

    def sprite(a, name):
        out = np.ones((s, s, 4), np.float32)
        a = np.clip(a, 0, None) * (r < 1)
        out[..., 3] = a / a.max()
        LX_save(out, TEX_DIR / name, True)

    def gauss(w):
        return np.exp(-(r / w) ** 2) - np.exp(-(1 / w) ** 2)

    def streak(along, across, width, length):
        return np.exp(-(across / width) ** 2) * np.clip(1 - np.abs(along) / length, 0, 1) ** 2.5

    sprite(gauss(0.30), "navi_core_d.dds")
    sprite(gauss(0.42), "navi_glow_d.dds")
    sprite(np.clip(1 - r, 0, 1) ** 2.4, "navi_aura_d.dds")
    # four-point star: thin streaks along the axes, fainter ones on the diagonals, a small bright middle
    du, dv = (u - v) / np.sqrt(2), (u + v) / np.sqrt(2)
    star = (streak(u, v, 0.035, 1.0) + streak(v, u, 0.035, 1.0) + 0.35 * streak(du, dv, 0.025, 0.6)
            + 0.35 * streak(dv, du, 0.025, 0.6) + 0.6 * np.exp(-(r / 0.12) ** 2))
    sprite(star, "navi_flare_d.dds")
    # fur: the remake's own fur noise (greyscale), a little contrast so it sparkles; alpha 1 (the falloff fades it)
    fur = load("Mt_Body_Npc_Navi2_Alb")[..., 0]
    fur = np.clip((fur - 0.15) / 0.85, 0, 1) ** 1.4
    LX_save(np.dstack([fur, fur, fur, np.ones_like(fur)]), TEX_DIR / "navi_fur_d.dds", True)


def LX_save_dds(arr, path, alpha):
    im = Image.fromarray((np.clip(arr, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")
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
    halo_node = nif.add_node("NaviHalo", LX.xform_buf(np.eye(4)), "Head")

    def shader(sh, emissive, mult, sf1_set=0, sf1_clear=0, sf2_set=0, sf2_clear=0):
        for f, _ in type(cloth_tmpl.shader.properties)._fields_:
            setattr(sh.shader.properties, f, getattr(cloth_tmpl.shader.properties, f))
        p = sh.shader.properties
        p.Shader_Flags_1 = (p.Shader_Flags_1 & ~(SF1_SPECULAR | SF1_MODEL_SPACE_NORMALS | sf1_clear)) | SF1_OWN_EMIT | sf1_set
        p.Shader_Flags_2 = (p.Shader_Flags_2 & ~sf2_clear) | sf2_set
        for i, v in enumerate((*emissive, 1.0)):
            p.Emissive_Color[i] = v
        p.Emissive_Mult = mult
        p.Spec_Str = 0.0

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
            shader(sh, (0.9, 0.96, 1.0), 1.1)  # below the core: its falloff reads as depth, not a flat white disc
            tex = ("navi_body_d.dds", "navi_body_n.dds")
        else:
            shader(sh, (0.75, 0.88, 1.0), 0.5, sf2_set=SF2_DOUBLE_SIDED, sf2_clear=SF2_ZBUFFER_WRITE)
            tex = ("navi_wings_d.dds", "navi_wings_n.dds")
        sh.shader.name = shape_name
        sh.save_shader_attributes()
        sh.set_texture("Diffuse", TEX_PREFIX + tex[0])
        sh.set_texture("Normal", TEX_PREFIX + tex[1])
        if mat == "Mt_Wings":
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
        # faint where it faces the camera (her core shows through), bright at the rim: a fuzzy glowing edge
        effect(fs, "navi_fur_d.dds", (0.75, 0.88, 1.0), 1.4, falloff=(1.0, 0.0, 0.25, 1.0), clamp=3)
        print(f"Navi_Fur: {len(loc)} verts, {len(g['tris'])} tris, under Head")
        break

    # her light: sprites in the NaviHalo node's XY plane (the plugin turns NaviHalo so +Z faces the camera)
    flare_node = nif.add_node("NaviFlare", LX.xform_buf(np.eye(4)), "NaviHalo")
    looks = {  # texture, colour (the plugin re-tints), brightness, soft-effect depth (Skyrim units)
        "Navi_Core": ("navi_core_d.dds", (1.0, 1.0, 1.0), 2.2, 0.0),
        "Navi_Glow": ("navi_glow_d.dds", (0.75, 0.88, 1.0), 1.4, 0.0),
        "Navi_Aura": ("navi_aura_d.dds", (0.75, 0.88, 1.0), 0.5, 20.0),
        "Navi_Flare": ("navi_flare_d.dds", (0.85, 0.93, 1.0), 0.9, 0.0),
    }
    for name, (radius, toward) in LAYERS.items():
        r, z = radius * UNITS, toward * UNITS
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sp = nif.createShapeFromData(name, [(-r, -r, z), (r, -r, z), (r, r, z), (-r, r, z)], [(0, 1, 2), (0, 2, 3)],
                                     [(0, 1), (1, 1), (1, 0), (0, 0)], [(0, 0, 1)] * 4, props=props,
                                     parent=flare_node if name == "Navi_Flare" else halo_node)
        tex, color, scale, soft = looks[name]
        effect(sp, tex, color, scale, soft=soft)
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
