"""Nayru's Love's crystal for Skyrim, from the remake's own effect (user, 2026-11-28: "i dont want dragonhides look i want
you to make an effect that looks like nayru's love"; 2026-12-01: "it should look closer to this" with a photo, "can you
get the actual nayrus love effect from the game files", "you had the shape right by the way it is a diamond").

The remake's effect is romfs/Effect/Item_NayruLove.vsetb (a Vfx3 set, BYML-wrapped; emitters magic_in_01, magic_edge_01,
magic_out_01, sp, bg). Its particle mesh Shape_Octahedron_NayruLove_Mesh_01_Sphere is stored in the file's primitive
data (read 2026-12-01 in the decompressed file: 340 vertices, positions float3 at 0x635F0, UV0 float2 at 0x645E0, 576
triangles as u32 indices at 0x61AF0): an octahedron-topology sphere of radius 0.5 with a latitude / longitude UV0 whose
triangles do not follow the diamond's edges - the remake makes the diamond in its shader, from the HardEdge normal map
(Shape_Octahedron_NayruLove_Mesh_01_HardEdge_Nrm), which lays the eight faces out as four diamonds. So this builds that
diamond exactly (eight flat faces on the normal map's layout), stretched to the size the user's photo shows. Its textures are the remake's: Noise_Perlin_Nayru_00_Fc
(the iridescent shimmer) on the glass, the faces' borders on UV0 (from the mesh's own face boundaries) for the edges.

Two shapes, both of that mesh, in OoT model space (Y up, 70 units per metre; the plugin hangs it on Link's model root):
  NayruLove_Glass    BSLightingShaderProperty, alpha blended, double sided, no depth write: Skyrim's glass (lit, the
                     vanilla ShinyGlass cubemap, high specular - as the game's own glass bottles), pale icy cyan with
                     the remake's Nayru noise faintly through it
  NayruLove_Crystal  BSEffectShaderProperty, additive: the bright edges (lines + glow along the face borders) and a
                     falloff that brightens faces turning edge-on (the remake's magic_edge_01)
The plugin (oot_magic.inl) grows it in, turns it slowly, drifts the glass's noise, and fades / pulses both as OoT's
Magic_Dark does.

in:  romfs Effect/Item_NayruLove.Nin_Ounce_NVN2.vsetb.byml.zs, Tex/Noise_Perlin_Nayru_00_Fc.bntx.zs (PNG via BntxDump into
     work/nayru/png; tools/build_assets.py)
out: mod/meshes/oot/fx/nayru_love.nif, mod/textures/oot/fx/nayru_love_{d,n,m,edge}.dds
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("linkexp", ROOT / "tools" / "export_oot_skeleton_nif.py")
LX = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LX)
pynifly, PynBufferTypes = LX.pynifly, LX.PynBufferTypes

NOISE = ROOT / "work" / "nayru" / "png" / "Noise_Perlin_Nayru_00_Fc.png"
OUT = ROOT / "mod" / "meshes" / "oot" / "fx" / "nayru_love.nif"
TEXD = ROOT / "mod" / "textures" / "oot" / "fx"
TEXP = "textures\\oot\\fx\\"
UNITS = 70.0                 # Link's model units per OoT metre (plugin kModelUnits)
# metres, round adult Link (the plugin centres it at his waist and scales it for young Link): from the user's photo of
# young Link inside it - wider than he is tall, the top point well over his head
HALF_W, HALF_H = 1.25, 1.7
GLASS_RGB = (0.70, 0.90, 1.00)   # icy cyan (the photo)
GLASS_ALPHA = 0.20               # mostly clear
EDGE_RGB = (0.62, 0.88, 1.00)

SF1_SPECULAR, SF1_SKINNED, SF1_ENVMAP, SF1_MODEL_SPACE_NORMALS = 1 << 0, 1 << 1, 1 << 7, 1 << 12
SF1_USE_FALLOFF, SF1_ZBUFFER_TEST = 1 << 6, 1 << 31
SF2_ZBUFFER_WRITE, SF2_DOUBLE_SIDED = 1 << 0, 1 << 4
ALPHA_ADDITIVE = 1 | (6 << 1) | (0 << 5)  # SRC_ALPHA, ONE
ALPHA_BLEND = 1 | (6 << 1) | (7 << 5)     # SRC_ALPHA, INV_SRC_ALPHA


# The remake's UV layout for the diamond (its HardEdge normal map, 1024 px): four diamonds, each a top face over a bottom
# face - (centre u, top v) of each, the faces' half width and height
DIAMONDS = [(0.195, 0.03), (0.40, 0.34), (0.60, 0.03), (0.81, 0.34)]
D_HW, D_FH = 0.165, 0.32


def diamond():
    """The eight flat faces on the remake's UV layout. Returns verts, uvs, normals, tris and each face's UV triangle."""
    w, h = HALF_W * UNITS, HALF_H * UNITS
    top, bottom = np.array([0, h, 0.0]), np.array([0, -h, 0.0])
    eq = [np.array([w, 0, 0.0]), np.array([0, 0, w]), np.array([-w, 0, 0.0]), np.array([0, 0, -w])]
    verts, uvs, norms, tris, faces_uv = [], [], [], [], []
    for k in range(4):
        a, b = eq[k], eq[(k + 1) % 4]
        cx, y0 = DIAMONDS[k]
        for face, uv in (((top, b, a), ((cx, y0), (cx + D_HW, y0 + D_FH), (cx - D_HW, y0 + D_FH))),
                         ((bottom, a, b), ((cx, y0 + 2 * D_FH), (cx - D_HW, y0 + D_FH), (cx + D_HW, y0 + D_FH)))):
            n = np.cross(face[1] - face[0], face[2] - face[0])
            n /= np.linalg.norm(n)
            if np.dot(n, sum(face) / 3) < 0:  # outward
                face, uv = (face[0], face[2], face[1]), (uv[0], uv[2], uv[1])
                n = -n
            base = len(verts)
            for q, t in zip(face, uv):
                verts.append(tuple(float(x) for x in q))
                uvs.append((float(t[0]), float(t[1])))
                norms.append(tuple(float(x) for x in n))
            tris.append((base, base + 1, base + 2))
            faces_uv.append(uv)
    return verts, uvs, norms, tris, faces_uv


def save(rgba, name, alpha):
    TEXD.mkdir(parents=True, exist_ok=True)
    Image.fromarray((np.clip(rgba, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA").save(
        TEXD / f"{name}.dds", pixel_format="DXT5" if alpha else "DXT1")
    return TEXP + f"{name}.dds"


def textures(faces_uv):
    n = 512
    # glass: pale cyan, the remake's iridescent noise faint through it (desaturated toward the cyan), alpha = GLASS_ALPHA
    noise = np.asarray(Image.open(NOISE).convert("RGB").resize((n, n), Image.BILINEAR), np.float32) / 255
    rgb = np.array(GLASS_RGB) * (0.82 + 0.18 * noise / max(float(noise.mean()), 1e-3) * 0.75)
    d = save(np.dstack([rgb, np.full((n, n), GLASS_ALPHA)]), "nayru_love_d", alpha=True)
    nrm = np.zeros((4, 4, 4)); nrm[..., :3] = (0.5, 0.5, 1.0); nrm[..., 3] = 1.0      # flat faces; alpha = full specular
    nn = save(nrm, "nayru_love_n", alpha=True)
    env = np.full((4, 4, 4), 0.85); env[..., 3] = 1.0                                 # grey: a plain env mask
    m = save(env, "nayru_love_m", alpha=False)
    # edges: each face's triangle on the remake's layout, a line and a glow inside it
    im = Image.new("L", (n, n), 0)
    dr = ImageDraw.Draw(im)
    for uv in faces_uv:
        pts = [(u * n, v * n) for u, v in uv]
        dr.line(pts + [pts[0]], fill=255, width=3)
    line = np.asarray(im, np.float32) / 255
    glow = np.asarray(im.filter(ImageFilter.GaussianBlur(14)), np.float32) / 255
    g = np.clip(line + 2.2 * glow, 0, 1)
    e = save(np.dstack([g, g, g, np.ones_like(g)]), "nayru_love_edge", alpha=False)
    return d, nn, m, e


def glass_shape(nif, mesh, tex):
    verts, uvs, norms, tris = mesh
    t = pynifly.NifFile(str(LX.TEMPLATE))
    cloth = {s.name: s for s in t.shapes}["Link_Angin_Hood_B"]
    props = pynifly.NiShapeBuf()
    props.bufType = PynBufferTypes.BSTriShapeBufType
    sh = nif.createShapeFromData("NayruLove_Glass", verts, tris, uvs, norms, props=props)
    for f, _ in type(cloth.shader.properties)._fields_:
        setattr(sh.shader.properties, f, getattr(cloth.shader.properties, f))
    q = sh.shader.properties
    q.Shader_Type = 1
    q.Shader_Flags_1 = (q.Shader_Flags_1 & ~(SF1_SKINNED | SF1_MODEL_SPACE_NORMALS)) | SF1_SPECULAR | SF1_ENVMAP
    q.Shader_Flags_2 = (q.Shader_Flags_2 | SF2_DOUBLE_SIDED) & ~SF2_ZBUFFER_WRITE
    q.Glossiness = 180.0
    q.Spec_Str = 2.0
    q.Env_Map_Scale = 1.0
    q.Alpha = 1.0
    for k in range(4):
        q.Emissive_Color[k] = 0.0
    sh.shader.name = "NayruLove_Glass"
    sh.save_shader_attributes()
    sh.set_texture("Diffuse", tex[0])
    sh.set_texture("Normal", tex[1])
    sh.set_texture("EnvMap", "textures\\cubemaps\\ShinyGlass_e.dds")
    sh.set_texture("EnvMask", tex[2])
    sh.has_alpha_property = True
    sh.alpha_property.properties.flags = ALPHA_BLEND
    sh.alpha_property.properties.threshold = 0
    sh.save_alpha_property()


def edge_shape(nif, mesh, tex_edge):
    verts, uvs, norms, tris = mesh
    props = pynifly.NiShapeBuf()
    props.bufType = PynBufferTypes.BSTriShapeBufType
    sh = nif.createShapeFromData("NayruLove_Crystal", verts, tris, uvs, norms, props=props)
    p = sh.shader.properties
    p.bufType = PynBufferTypes.BSEffectShaderPropertyBufType
    p.extraDataCount = 0
    p.controllerID = 0xFFFFFFFF
    p.Shader_Type = 0
    p.Shader_Flags_1 = SF1_ZBUFFER_TEST | SF1_USE_FALLOFF
    p.Shader_Flags_2 = SF2_DOUBLE_SIDED  # no z-buffer write: Link stays visible inside
    p.UV_Offset_U, p.UV_Offset_V, p.UV_Scale_U, p.UV_Scale_V = 0.0, 0.0, 1.0, 1.0
    p.textureClampMode = 0
    for i, v in enumerate((*EDGE_RGB, 1.0)):
        p.baseColor[i] = v
    p.baseColorScale = 1.4
    p.falloffStartAngle, p.falloffStopAngle = 1.0, 0.0       # cosines: facing the camera .. edge-on
    p.falloffStartOpacity, p.falloffStopOpacity = 0.75, 1.0  # the edges everywhere, a little brighter at the rim
    p.softFalloffDepth = 0.0
    p.LightingInfluence = 0
    p.EnvMapMinLOD = 0
    sh.shader.name = "NayruLove_Crystal"
    sh.set_texture("Diffuse", tex_edge)
    sh.save_shader_attributes()
    sh.has_alpha_property = True
    sh.alpha_property.properties.flags = ALPHA_ADDITIVE
    sh.alpha_property.properties.threshold = 0
    sh.save_alpha_property()


def fix_effect_shader(path: Path) -> None:
    """2026-11-28: Skyrim crashed loading the first build. nifly writes a BSEffectShaderProperty for Skyrim SE with a
    lighting shader's leading 4-byte shader type (124 bytes, not 120), so every field after it is shifted. Drop those 4
    bytes and shrink the block's size in the header.
    2026-11-29: every effect shader block in the file (Navi has several), whatever its texture path's length: a block
    has the prefix when its source texture's sized string starts 40 bytes in (36 without the prefix)."""
    while _fix_one_effect_shader(path):
        pass


def _fix_one_effect_shader(path: Path) -> bool:
    import struct
    import sys
    sys.path.insert(0, str(ROOT / "tools"))
    import nif_blocks
    d, types, blks = nif_blocks.blocks(str(path))

    def texture_at(off, at):
        n = struct.unpack_from("<I", d, off + at)[0]
        return 9 <= n < 260 and d[off + at + 4:off + at + 13].lower() in (b"textures\\", b"textures/")

    for k, t, size, _, off in blks:
        if t != "BSEffectShaderProperty":
            continue
        if struct.unpack_from("<I", d, off)[0] != 0 or not texture_at(off, 40) or texture_at(off, 36):
            continue
        # the block-size table: find it from the header (after the type indices)
        i = d.index(b"\n") + 1
        nblocks = struct.unpack_from("<I", d, i + 9)[0]
        j = i + 17
        for _ in range(3):
            j += 1 + d[j]
        ntypes = struct.unpack_from("<H", d, j)[0]
        j += 2
        for _ in range(ntypes):
            j += 4 + struct.unpack_from("<I", d, j)[0]
        sizes_at = j + 2 * nblocks + 4 * k
        assert struct.unpack_from("<I", d, sizes_at)[0] == size
        d = d[:sizes_at] + struct.pack("<I", size - 4) + d[sizes_at + 4:off] + d[off + 4:]
        path.write_bytes(d)
        print(f"effect shader block {k}: dropped nifly's 4-byte shader type prefix ({size} -> {size - 4} bytes)")
        return True
    return False


def main() -> None:
    verts, uvs, norms, tris, faces_uv = diamond()
    tex = textures(faces_uv)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(OUT))
    mesh = (verts, uvs, norms, tris)
    glass_shape(nif, mesh, tex)
    edge_shape(nif, mesh, tex[3])
    nif.save()
    fix_effect_shader(OUT)
    chk = pynifly.NifFile(str(OUT))
    for s in chk.shapes:
        print(f"{s.name}: {len(s.verts)} verts, {len(s.tris)} tris, {s.shader.blockname}, {dict(s.textures)}")
    print("wrote", OUT)


if __name__ == "__main__":
    main()
