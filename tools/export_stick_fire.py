"""The lit Deku Stick's flame (user, 2026-12-01: a Deku Stick that catches fire at torches and campfires, as in OoT).

The remake's own looping stick flame (Tex/Fire_DekuStick_Loop_01_Fia: 12 frames) - the atlas export_enemy_nifs.py
already makes for the red Bubble (textures/oot/enemies/bubble_fire_red_d.dds, white-hot core -> orange -> dark red, 4 x 3
cells) - on three small camera-facing sprites at the stick's tip, built the way export_enemy_nifs.add_flame builds the
Bubble's aura: node OoTFlame (the plugin turns it to the camera, keeps it upright and plays one frame per sprite), sprites
Puff0..2, each with its 12 frames as child quads Puff<i>_<f>. Additive, soft, unlit; the flame's base at the node.

    python -I tools/export_stick_fire.py
out: mod/meshes/oot/fx/stick_fire.nif (needs mod/textures/oot/enemies/bubble_fire_red_d.dds, from export_enemy_nifs.py)
Game-derived: stays local (the .gitignore whitelist leaves mod/meshes and mod/textures out).
"""
from __future__ import annotations

import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("enemynifs", ROOT / "tools" / "export_enemy_nifs.py")
EN = importlib.util.module_from_spec(spec)
spec.loader.exec_module(EN)
LX, E, NY = EN.LX, EN.E, EN.NY
pynifly, PynBufferTypes = LX.pynifly, LX.PynBufferTypes

OUT = ROOT / "mod" / "meshes" / "oot" / "fx" / "stick_fire.nif"
TEX = EN.TEX_PREFIX + "bubble_fire_red_d.dds"
# name, base x (m, across), base y (m, up from the tip), width, height, toward the camera (m), brightness, phase.
# The remake's stick flame is about a hand tall over the tip, a narrow tongue with a brighter core in front.
SPRITES = (("Puff0", 0.0, -0.03, 0.16, 0.30, -0.01, 0.9, 0.0),
           ("Puff1", 0.0, -0.02, 0.11, 0.22, 0.0, 1.0, 0.45),
           ("Puff2", 0.0, -0.01, 0.07, 0.14, 0.01, 1.2, 0.8))


def build(nif) -> None:
    import numpy as np
    root = nif.add_node("OoTFlame", LX.xform_buf(np.eye(4)), None)
    U = E.UNITS
    e = 0.5 / 512.0
    for name, bx, by, w, h, toward, bright, _phase in SPRITES:
        sn = nif.add_node(name, LX.xform_buf(np.eye(4)), "OoTFlame")
        x0, x1, y0, y1, z = (bx - w / 2) * U, (bx + w / 2) * U, by * U, (by + h) * U, toward * U
        for f in range(EN.FIRE_FRAMES):
            r, c = divmod(f, 4)
            u0, u1 = c / 4 + e, (c + 1) / 4 - e
            v0, v1 = r / 3 + e, (r + 1) / 3 - e
            props = pynifly.NiShapeBuf()
            props.bufType = PynBufferTypes.BSTriShapeBufType
            # quads in the node's XY plane facing +Z (the plugin points +Z at the camera, +Y up)
            sp = nif.createShapeFromData(f"{name}_{f:02d}", [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)],
                                         [(0, 1, 2), (0, 2, 3)], [(u0, v1), (u1, v1), (u1, v0), (u0, v0)],
                                         [(0, 0, 1)] * 4, props=props, parent=sn)
            q = sp.shader.properties
            q.bufType = PynBufferTypes.BSEffectShaderPropertyBufType
            q.extraDataCount = 0
            q.controllerID = 0xFFFFFFFF
            q.Shader_Type = 0
            q.Shader_Flags_1 = EN.SF1_ZBUFFER_TEST | EN.SF1_SOFT_EFFECT
            q.Shader_Flags_2 = EN.SF2_DOUBLE_SIDED
            q.UV_Offset_U, q.UV_Offset_V, q.UV_Scale_U, q.UV_Scale_V = 0.0, 0.0, 1.0, 1.0
            q.textureClampMode = 0
            for i in range(4):
                q.baseColor[i] = 1.0
            q.baseColorScale = bright
            q.falloffStartAngle, q.falloffStopAngle, q.falloffStartOpacity, q.falloffStopOpacity = 1.0, 0.0, 1.0, 1.0
            q.softFalloffDepth = 3.0
            q.LightingInfluence = 0
            q.EnvMapMinLOD = 0
            sp.shader.name = sp.name
            sp.set_texture("Diffuse", TEX)
            sp.save_shader_attributes()
            sp.has_alpha_property = True
            sp.alpha_property.properties.flags = EN.ALPHA_ADDITIVE_FX
            sp.alpha_property.properties.threshold = 0
            sp.save_alpha_property()


def main() -> None:
    tex = ROOT / "mod" / "textures" / "oot" / "enemies" / "bubble_fire_red_d.dds"
    if not tex.exists():
        raise SystemExit(f"missing {tex}: run tools/export_enemy_nifs.py first (it makes the Bubble's flame atlas)")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(OUT))
    build(nif)
    nif.save()
    NY.fix_effect_shader(OUT)
    chk = pynifly.NifFile(str(OUT))
    print(f"{OUT.name}: {len(chk.shapes)} shapes, nodes {sorted(n for n in chk.nodes if n != chk.rootNode.name)}")


if __name__ == "__main__":
    main()
