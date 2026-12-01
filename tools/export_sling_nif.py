"""Child Link's Fairy Slingshot as a skinned NIF whose band can stretch (user, 2026-11-28: "does the slingshots band get
stretched when link pulls on it in skyrim?" -> "yes do it").

The remake rigs the band: the pouch is bone Ph_Belt, each side runs Ph_Belt_1_L/R -> Ph_String_1/2/3_L/R, and
Ph_String_3 sits on the fork's tip (Arm_2_L/R); the seed in the pouch is DekuSeed_Bullet on Ph_DekuSeed_1. In OoT the
pouch follows Link's drawing hand and the band bends after it. This writes the remake's slingshot with that rig -
its own bone nodes, prefixed "Sling_" (names such as Skl_Root and Arm_L are Link's too), the meshes skinned to them -
so the plugin (item_models.inl SlingBand) moves the pouch bone to the drawing hand and spaces the string bones from
the fork tips to it; the band follows on the GPU like Link's own body.
  out: mod/meshes/oot/items/slingshot_band.nif (model frame = Weapon_R's frame, as slingshot.nif), the textures the
       item exporter makes (slingshot_*), and the table's "slingshot" entry pointed at it ("band": true).
The demo seed (DekuSeed_Demo, a loose seed beside the model) is left out; the pouch seed is its own shape
("...DekuSeed") so the plugin shows it only while aiming. Game-derived output stays local.

    python -I tools/export_sling_nif.py      (after export_item_nifs.py)
"""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("eitems", ROOT / "tools" / "export_item_nifs.py")
E = importlib.util.module_from_spec(spec)
sys.argv = [sys.argv[0]]
spec.loader.exec_module(E)
LX, pynifly, PynBufferTypes, TransformBuf = E.LX, E.pynifly, E.PynBufferTypes, E.TransformBuf

KEY = "slingshot"
OUT = E.MESH_DIR / "slingshot_band.nif"
PREFIX = "Sling_"
SKIP = {"DekuSeed_Demo"}


def main() -> None:
    E.MODELS.clear()
    E.MODELS[KEY] = "Weapon_Range_SlingShot.Weapon_Range_SlingShot"
    E.export_daes(False)
    m = E.read_model(KEY)
    joints = m["joints"]
    _, cloth, feather = E.templates()
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(OUT), root_name="OoT_slingshot_band")
    report = []
    for gid, g in m["geoms"].items():
        if g["part"] in SKIP:
            continue
        sk = m["skins"].get(gid)
        if sk is None:
            raise SystemExit(f"{g['name']}: not skinned")
        nv = len(g["pos"])
        W = E.weights(sk, nv)
        W = W / np.maximum(W.sum(1, keepdims=True), 1e-9)
        used = [b for b in range(len(sk["names"])) if (W[:, b] > 0).any()]
        name = f"OoT_slingshot_{g['part']}"
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sh = nif.createShapeFromData(name, [tuple(v) for v in (g["pos"] * E.UNITS).tolist()],
                                     [tuple(int(x) for x in t) for t in g["tris"].tolist()],
                                     [(float(u), 1.0 - float(v)) for u, v in g["uv"]],
                                     [tuple(n) for n in g["nrm"].tolist()], props=props)
        sh.skin()
        sh.set_global_to_skin(TransformBuf())
        # every bone up to the root, parents first, so the NIF holds the whole chain
        chain = []
        for b in used:
            jn = sk["names"][b]
            path = []
            while jn is not None and jn not in chain and jn not in path:
                path.append(jn)
                jn = joints[jn]["parent"]
            chain += reversed(path)
        for jn in chain:
            jp = joints[jn]["parent"]
            sh.add_bone(PREFIX + jn, LX.xform_buf(joints[jn]["local"]), PREFIX + jp if jp else None)
        for b in used:
            jn = sk["names"][b]
            sh.set_skin_to_bone_xform(PREFIX + jn, LX.xform_buf(np.linalg.inv(joints[jn]["world"])))
            sh.setShapeWeights(PREFIX + jn, [(vi, float(W[vi, b])) for vi in np.nonzero(W[:, b])[0]])
        sh.set_partitions([pynifly.SkyPartition(part_id=32, flags=0, namedict=nif.dict)], [0] * len(g["tris"]))
        mode = E.material_mode(g["material"], m)
        tex = E.material_textures(m, g["material"], mode, "hard")   # same DDS files as slingshot.nif: same look
        for f, _ in type(cloth.shader.properties)._fields_:
            setattr(sh.shader.properties, f, getattr(cloth.shader.properties, f))
        q = sh.shader.properties
        q.Shader_Flags_1 = (q.Shader_Flags_1 | E.SF1_SKINNED | E.SF1_SPECULAR) & ~E.SF1_MODEL_SPACE_NORMALS
        q.Glossiness = 40.0 if tex["metal"] > 0.25 else 15.0
        if mode in ("opaque", "cutout"):   # look="hard", as export_item_nifs.write_nif
            q.Shader_Type = 1
            q.Shader_Flags_1 |= E.SF1_ENVIRONMENT_MAPPING
            q.Glossiness = tex["gloss"]
            q.Spec_Str = 1.0
            q.Env_Map_Scale = 1.0
        sh.shader.name = name
        sh.save_shader_attributes()
        sh.set_texture("Diffuse", E.TEX_PREFIX + tex["diffuse"])
        sh.set_texture("Normal", E.TEX_PREFIX + tex["normal"])
        if mode in ("opaque", "cutout"):
            sh.set_texture("EnvMap", E.CUBEMAPS.get(m["key"], E.DEFAULT_CUBEMAP))
            sh.set_texture("EnvMask", E.TEX_PREFIX + tex["env_mask"])
        if mode == "cutout":
            sh.has_alpha_property = True
            sh.alpha_property.properties.flags = feather.alpha_property.properties.flags
            sh.alpha_property.properties.threshold = feather.alpha_property.properties.threshold
            sh.save_alpha_property()
        report.append((name, nv, len(used)))
    nif.save()
    for r in report:
        print(f"{r[0]}: {r[1]} verts, {r[2]} bones")
    chk = pynifly.NifFile(str(OUT))
    print(f"wrote {OUT}: {len(chk.shapes)} shapes, nodes {sorted(n for n in chk.nodes if n.startswith(PREFIX))}")
    table = json.loads(E.JSON_OUT.read_text())
    for e in table["items"].get(KEY, []):
        e["nif"] = E.MESH_PREFIX + OUT.name
        e["band"] = True
        e["notes"] = ("Fairy Slingshot (child), skinned to its own band bones (Sling_*; tools/export_sling_nif.py): "
                      "item_models.inl moves Sling_Ph_Belt to the drawing hand while aiming. Model frame = Weapon_R's.")
    E.JSON_OUT.write_text(json.dumps(table, indent=1))
    print("model table updated:", E.JSON_OUT)


if __name__ == "__main__":
    main()
