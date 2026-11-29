"""Nayru's Love's crystal for Skyrim (user, 2026-11-28: "i dont want dragonhides look i want you to make an effect that
looks like nayru's love").

The remake's effect (romfs/Effect/Item_NayruLove.vsetb, a Vfx3 particle set) draws one mesh,
Shape_Octahedron_NayruLove_Mesh_01_Sphere, textured with Noise_Perlin_Nayru_00_Fc (iridescent pastel noise) and its
_Wave_ variant; the mesh itself lives only inside the Vfx3 binary, but it is an octahedron, and the remake's normal map
(Shape_Octahedron_NayruLove_Mesh_01_HardEdge_Nrm) shows its UV layout: four diamonds, each a top face over a bottom
face. This builds that octahedron (flat faces, the same UV layout) round Link, in OoT model space (Y up, 70 units per
metre, the units of Link's model, whose root the plugin hangs it on), with an unlit BSEffectShaderProperty: the remake's
noise times a pale blue, additive, double sided, falloff so the faces turned to the camera are faint and the edges
bright, like a crystal. The plugin spins it, scrolls the noise, and fades/pulses it as OoT's Magic_Dark does.

in:  romfs Tex/Noise_Perlin_Nayru_00_Fc.bntx.zs (decompressed to work/nayru/bntx, PNG via tools/bfres2dae/bntxdump.ps1
     into work/nayru/png - see work/nayru/tex.py)
out: mod/meshes/oot/fx/nayru_love.nif, mod/textures/oot/fx/nayru_love_d.dds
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

SRC = ROOT / "work" / "nayru" / "png" / "Noise_Perlin_Nayru_00_Fc.png"
OUT = ROOT / "mod" / "meshes" / "oot" / "fx" / "nayru_love.nif"
TEX = ROOT / "mod" / "textures" / "oot" / "fx" / "nayru_love_d.dds"
TEX_PATH = "textures\\oot\\fx\\nayru_love_d.dds"
UNITS = 70.0               # Link's model units per OoT metre (plugin kModelUnits)
HALF_W, HALF_H = 0.78, 1.15  # metres: round adult Link (the plugin centres it at his waist, smaller for young Link)

SF1_USE_FALLOFF, SF1_ZBUFFER_TEST = 1 << 6, 1 << 31
SF2_DOUBLE_SIDED = 1 << 4
ALPHA_ADDITIVE = 1 | (6 << 1) | (0 << 5)  # SRC_ALPHA, ONE


def texture() -> None:
    TEX.parent.mkdir(parents=True, exist_ok=True)
    im = Image.open(SRC).convert("RGBA")
    a = np.asarray(im).astype(np.float32) / 255
    a[..., 3] = 1.0
    Image.fromarray((a * 255 + 0.5).astype(np.uint8), "RGBA").save(TEX, pixel_format="DXT1")


def octahedron():
    w, h = HALF_W * UNITS, HALF_H * UNITS
    top, bottom = np.array([0, h, 0.0]), np.array([0, -h, 0.0])
    eq = [np.array([w, 0, 0.0]), np.array([0, 0, w]), np.array([-w, 0, 0.0]), np.array([0, 0, -w])]
    # the remake's UV diamonds (from the hard-edge normal map): top apex, half width, face height
    diamonds = [(0.195, 0.03), (0.40, 0.34), (0.60, 0.03), (0.81, 0.34)]
    hw, fh = 0.165, 0.32
    verts, uvs, norms, tris = [], [], [], []
    for k in range(4):
        a, b = eq[k], eq[(k + 1) % 4]
        cx, y0 = diamonds[k]
        for face, uv in (((top, b, a), ((cx, y0), (cx + hw, y0 + fh), (cx - hw, y0 + fh))),
                         ((bottom, a, b), ((cx, y0 + 2 * fh), (cx - hw, y0 + fh), (cx + hw, y0 + fh)))):
            n = np.cross(face[1] - face[0], face[2] - face[0])
            n /= np.linalg.norm(n)
            if np.dot(n, sum(face) / 3) < 0:  # outward
                face, uv = (face[0], face[2], face[1]), (uv[0], uv[2], uv[1])
                n = -n
            base = len(verts)
            for p, t in zip(face, uv):
                verts.append(tuple(float(x) for x in p))
                uvs.append((float(t[0]), float(t[1])))
                norms.append(tuple(float(x) for x in n))
            tris.append((base, base + 1, base + 2))
    return verts, uvs, norms, tris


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
    texture()
    OUT.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(OUT))
    verts, uvs, norms, tris = octahedron()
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
    p.textureClampMode = 3  # wrap both ways
    for i, v in enumerate((0.55, 0.78, 1.0, 1.0)):
        p.baseColor[i] = v
    p.baseColorScale = 1.0
    p.falloffStartAngle, p.falloffStopAngle = 1.0, 0.0       # cosines: facing the camera .. edge-on
    p.falloffStartOpacity, p.falloffStopOpacity = 0.22, 1.0  # faint face-on, bright at the edges
    p.softFalloffDepth = 0.0
    p.LightingInfluence = 0
    p.EnvMapMinLOD = 0
    sh.shader.name = "NayruLove_Crystal"
    sh.set_texture("Diffuse", TEX_PATH)
    sh.save_shader_attributes()
    sh.has_alpha_property = True
    sh.alpha_property.properties.flags = ALPHA_ADDITIVE
    sh.alpha_property.properties.threshold = 0
    sh.save_alpha_property()
    nif.save()
    fix_effect_shader(OUT)

    chk = pynifly.NifFile(str(OUT))
    for s in chk.shapes:
        q = s.shader.properties
        print(f"{s.name}: {len(s.verts)} verts, {len(s.tris)} tris, shader {s.shader.blockname} SF1 {q.Shader_Flags_1:#010x} "
              f"SF2 {q.Shader_Flags_2:#010x}, texture {s.shader.textures.get('Diffuse') if hasattr(s.shader.textures, 'get') else s.shader.textures['Diffuse']}, "
              f"alpha {s.alpha_property.properties.flags if s.has_alpha_property else '-'}")
    print("wrote", OUT, "and", TEX)


if __name__ == "__main__":
    main()
