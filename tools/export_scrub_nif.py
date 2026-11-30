"""The wandering Business Scrub as a Skyrim NIF on his own skeleton (the remake's model, Model/Enemy_Scrub_Business.bfres),
for the scrub shop (src/scrub_shop.inl: he pops up in front of Link while the shop is open). User, 2026-11-27: "i want
the scrub to physically appear"; 2026-11-29: "he is far too small and he does a Tpose when spawned in and stays in that
pose".

Since 2026-11-29 he is skinned, like Epona (tools/export_epona_nif.py): every bone node keeps his bind transform and
name, so the plugin poses him from his own OoT clips (tools/bake_scrub_anims.py -> SKSE\\Plugins\\OoTBridgeScrub.bin):
Appear out of the ground, Talk_Wait / Talk while the shop is open, Disappear back into it. (Before, a rigid bind-pose
model with the arms turned down by script: a frozen T-pose.) Axes stay OoT's (Y up, +Z forward), lengths Skyrim units
(metres x 70); the plugin turns and scales the root. Textures and shader modes come from tools/export_item_nifs.py's
item route (mod/textures/oot/items/scrub_*.dds, the same files as before).

Size: the remake draws him at his model's own size (ModelInfo DebugModelScale 1, no Scale on any of his Banc
placements): feet at 0, body top 1.86 m, leaf tips 2.68 m in bind pose; in Talk_Wait his body sits ~0.1 m lower.

    python -I tools/export_scrub_nif.py [--no-export]
out: mod/meshes/oot/npc/scrub_business.nif (+ scrub_business.json: joints, shapes), textures in mod/textures/oot/items/
"""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("itemnifs", ROOT / "tools" / "export_item_nifs.py")
E = importlib.util.module_from_spec(spec)
spec.loader.exec_module(E)
LX = E.LX
pynifly, PynBufferTypes, TransformBuf = LX.pynifly, LX.PynBufferTypes, LX.TransformBuf

OUT = ROOT / "mod" / "meshes" / "oot" / "npc" / "scrub_business.nif"
MODEL = "Enemy_Scrub_Business.Enemy_Scrub_Business"
MAX_BONES = 60
SF1_SKINNED, SF1_MODEL_SPACE_NORMALS, SF1_OWN_EMIT = 1 << 1, 1 << 12, 1 << 22
SF2_DOUBLE_SIDED = 1 << 4


_READ_DAE = LX.read_dae


def read_dae_tolerant():
    """LX.read_dae, except that meshes without UVs (his mouth-hole meshes) get zero UVs instead of failing."""
    import xml.etree.ElementTree as ET
    try:
        return _READ_DAE()
    except KeyError:
        pass
    root = ET.parse(LX.DAE).getroot()
    NS = LX.NS
    geoms = {}
    for g in root.findall(".//c:library_geometries/c:geometry", NS):
        mesh = g.find("c:mesh", NS)
        src = {x.get("id"): LX.floats(x.find("c:float_array", NS)) for x in mesh.findall("c:source", NS)}
        pos = src[mesh.find("c:vertices/c:input[@semantic='POSITION']", NS).get("source")[1:]].reshape(-1, 3)
        tris = mesh.find("c:triangles", NS)
        inputs = {i.get("semantic") + (i.get("set") or ""): (int(i.get("offset")), i.get("source")[1:])
                  for i in tris.findall("c:input", NS)}
        stride = max(o for o, _ in inputs.values()) + 1
        pidx = np.array(tris.find("c:p", NS).text.split(), dtype=np.int64).reshape(-1, stride)
        nrm = src[inputs["NORMAL"][1]].reshape(-1, 3) if "NORMAL" in inputs else np.tile([0.0, 1.0, 0.0], (len(pos), 1))
        uv = src[inputs["TEXCOORD0"][1]].reshape(-1, 2) if "TEXCOORD0" in inputs else np.zeros((len(pos), 2))
        geoms[g.get("id")] = dict(name=g.get("name"), material=tris.get("material"), pos=pos, nrm=nrm, uv=uv,
                                  tris=pidx[:, 0].reshape(-1, 3))
    skins = {}
    for c in root.findall(".//c:library_controllers/c:controller", NS):
        sk = c.find("c:skin", NS)
        srcs = {x.get("id"): x for x in sk.findall("c:source", NS)}
        j_in = sk.find("c:joints/c:input[@semantic='JOINT']", NS).get("source")[1:]
        vw = sk.find("c:vertex_weights", NS)
        w_in = {i.get("semantic"): (int(i.get("offset")), i.get("source")[1:]) for i in vw.findall("c:input", NS)}
        skins[sk.get("source")[1:]] = dict(
            bsm=LX.floats(sk.find("c:bind_shape_matrix", NS)).reshape(4, 4),
            names=srcs[j_in].find("c:Name_array", NS).text.split(),
            vcount=np.array(vw.find("c:vcount", NS).text.split(), dtype=np.int64),
            v=np.array(vw.find("c:v", NS).text.split(), dtype=np.int64).reshape(-1, 2),
            joff=w_in["JOINT"][0], woff=w_in["WEIGHT"][0],
            wvals=LX.floats(srcs[w_in["WEIGHT"][1]].find("c:float_array", NS)))
    return geoms, skins


def skeleton(m: dict) -> list:
    """Joint list in tree order: name, parent index, local / world 4x4 (metres), from the DAE's Armature."""
    names = list(m["joints"])  # dae_joints walks the tree depth first, so a parent comes before its children
    index = {n: i for i, n in enumerate(names)}
    return [{"name": n, "parent": index[j["parent"]] if j["parent"] is not None else -1, "local": j["local"],
             "world": j["world"]} for n, j in m["joints"].items()]


def main() -> None:
    E.MODELS = {"scrub": MODEL}
    if "--no-export" not in sys.argv:
        E.export_daes(force=False)
    orig = LX.read_dae
    LX.read_dae = read_dae_tolerant
    try:
        m = E.read_model("scrub")
    finally:
        LX.read_dae = orig
    skel = skeleton(m)
    names = [j["name"] for j in skel]
    index = {n: i for i, n in enumerate(names)}
    _, cloth, feather = E.templates()  # Link's lit cloth shader (a skinned shape) and his feather cut-out alpha

    OUT.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(OUT), root_name="OoTScrubBusiness")
    for j in skel:
        nif.add_node(j["name"], LX.xform_buf(j["local"]), names[j["parent"]] if j["parent"] >= 0 else None)

    report = []
    for gid, g in m["geoms"].items():
        if g["part"].startswith("Hole_"):  # the mouth / head-hole insides: no colour map
            continue
        sk = m["skins"].get(gid)
        if sk is None:
            print("skip (not skinned)", g["name"])
            continue
        mat = g["material"]
        mode = E.material_mode(mat, m)
        tex = E.material_textures(m, mat, mode)
        W = E.weights(sk, len(g["pos"]))
        order = np.argsort(-W, axis=1)
        keep = np.zeros_like(W, bool)
        np.put_along_axis(keep, order[:, :4], True, axis=1)
        W = np.where(keep, W, 0.0)
        W /= np.maximum(W.sum(axis=1, keepdims=True), 1e-9)
        for b in sk["names"]:
            if b not in index:
                raise SystemExit(f"{g['name']}: skin bone {b} not in the skeleton")
        groups = LX.split_by_bones(g["tris"], W, MAX_BONES)
        for gi, tri_ids in enumerate(groups):
            tris_all = g["tris"][tri_ids]
            vids = np.unique(tris_all)
            remap = np.full(len(g["pos"]), -1, np.int64)
            remap[vids] = np.arange(len(vids))
            tris = remap[tris_all]
            Wg = W[vids]
            used = [b for b in range(len(sk["names"])) if (Wg[:, b] > 0).any()]
            shape_name = f"Scrub_{g['part']}" + (f"_{gi}" if len(groups) > 1 else "")
            props = pynifly.NiShapeBuf()
            props.bufType = PynBufferTypes.BSTriShapeBufType
            sh = nif.createShapeFromData(shape_name, [tuple(v) for v in (g["pos"][vids] * E.UNITS).tolist()],
                                         [tuple(int(x) for x in t) for t in tris.tolist()],
                                         [(float(u), 1.0 - float(v)) for u, v in g["uv"][vids]],
                                         [tuple(n) for n in g["nrm"][vids].tolist()], props=props)
            sh.skin()
            sh.set_global_to_skin(TransformBuf())
            for b in used:
                jn = sk["names"][b]
                jp = skel[index[jn]]["parent"]
                sh.add_bone(jn, LX.xform_buf(skel[index[jn]]["local"]), names[jp] if jp >= 0 else None)
            for b in used:
                jn = sk["names"][b]
                sh.set_skin_to_bone_xform(jn, LX.xform_buf(np.linalg.inv(skel[index[jn]]["world"])))
                sh.setShapeWeights(jn, [(vi, float(Wg[vi, b])) for vi in np.nonzero(Wg[:, b])[0]])
            sh.set_partitions([pynifly.SkyPartition(part_id=32, flags=0, namedict=nif.dict)], [0] * len(tris))
            for f, _ in type(cloth.shader.properties)._fields_:
                setattr(sh.shader.properties, f, getattr(cloth.shader.properties, f))
            q = sh.shader.properties
            q.Shader_Flags_1 = (q.Shader_Flags_1 | SF1_SKINNED) & ~(SF1_MODEL_SPACE_NORMALS | SF1_OWN_EMIT)
            for k in range(3):
                q.Emissive_Color[k] = 0.0
            q.Emissive_Mult = 0.0
            q.Glossiness = 15.0
            if mode in ("cutout", "blend"):
                q.Shader_Flags_2 |= SF2_DOUBLE_SIDED  # fur cards and leaves seen from both sides
            sh.shader.name = shape_name
            sh.save_shader_attributes()
            sh.set_texture("Diffuse", E.TEX_PREFIX + tex["diffuse"])
            sh.set_texture("Normal", E.TEX_PREFIX + tex["normal"])
            if mode != "opaque":
                sh.has_alpha_property = True
                sh.alpha_property.properties.flags = feather.alpha_property.properties.flags if mode == "cutout" \
                    else E.ALPHA_BLEND
                sh.alpha_property.properties.threshold = feather.alpha_property.properties.threshold if mode == "cutout" \
                    else 0
                sh.save_alpha_property()
            report.append({"name": shape_name, "material": mat, "mode": mode, "verts": int(len(vids)),
                           "tris": int(len(tris)), "bones": len(used)})
            print(f"{shape_name}: {mode}, {len(vids)} verts, {len(tris)} tris, {len(used)} bones")
    nif.save()
    pts = np.vstack([g["pos"] for g in m["geoms"].values()])
    OUT.with_suffix(".json").write_text(json.dumps({
        "shapes": report, "joints": names,
        "bounds_m": [pts.min(0).round(3).tolist(), pts.max(0).round(3).tolist()],
    }, indent=1))
    chk = pynifly.NifFile(str(OUT))
    print(f"-> {OUT} ({len(chk.shapes)} shapes, {len(names)} joints, skinned: "
          f"{all(getattr(s, 'is_skinned', True) for s in chk.shapes)})")


if __name__ == "__main__":
    main()
