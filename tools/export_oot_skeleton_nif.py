"""Write adult Link as a Skyrim SE NIF that keeps OoT's own 327-joint skeleton (for the live pose passthrough).

No Blender: geometry, skin weights, inverse bind matrices and the joint hierarchy come straight from the Collada file
bfres2dae wrote, and the NIF is built with PyNifly's low-level API, so every bone node has exactly OoT's bind transform
and name. The Skyrim plugin then sets each node's local transform from the pose OoT is drawing Link with.

Axes stay OoT's (Y up, Link faces +Z); the plugin's root node turns that into Skyrim's frame. Lengths are Skyrim units
(metres x 70, the bridge's default Scale), so the NIF looks normal-sized in NifSkope.

    python -I tools/export_oot_skeleton_nif.py [out.nif]
default out: mod/meshes/oot/link/bridge/linkadult_oot.nif
"""
from __future__ import annotations

import json
import os
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "work" / "pyn_all" / "io_scene_nifly"))
from pyn import pynifly  # noqa: E402
from pyn.nifdefs import PynBufferTypes  # noqa: E402
from pyn.structs import TransformBuf, VECTOR3, MATRIX3  # noqa: E402

DAE = ROOT / "exported" / "Player_Adult.Player_Adult" / "Player_Adult.dae"
SKEL = json.loads((ROOT / "work" / "oot_skeleton.json").read_text())
TEX = json.loads((ROOT / "mod" / "textures" / "oot" / "link" / "adult" / "materials.json").read_text())
TEMPLATE = ROOT / "mod" / "meshes" / "oot" / "link" / "adult" / "linkadult_body.nif"
# Without the race body NIF (bridge-only builds), the shipped shader template (tools/make_nif_template.py) stands in.
if os.environ.get("OOTR_NIF_TEMPLATE"):
    TEMPLATE = Path(os.environ["OOTR_NIF_TEMPLATE"])
elif not TEMPLATE.exists():
    TEMPLATE = ROOT / "tools" / "nif_template.nif"
TEX_PREFIX = "textures\\oot\\link\\adult\\"
UNITS = 70.0  # Skyrim units per metre (bridge Scale default)
# Bones one shape may be skinned to. Above it nifly splits the skin into several partitions sharing vertices (child
# Link's Head_Band 82 -> 78+25, Skin_Body 83 -> 80+14), and Skyrim died about a second after showing that model every
# time (2026-11-27/28); the adult's largest shape, 77 bones in one partition, is fine in game. A geometry over the
# limit is written as several shapes instead (split_by_bones), each one partition.
MAX_BONES = 77
# Link's clothing from another export (user, 2026-11-28: the tunic body still looked stock - the "Link Overhaul_Adult"
# Longshot mod re-meshes the clothing, ships no new tunic texture): env OOTR_CLOTHING_DAE = that DAE. Its geometries
# with these materials replace the stock ones; stock geometries the mod removed are left out. Face, hair, eyes stay.
# 2026-11-29: now the "Simple Tunic - Adult Link Kokiri Tunic" mod (vestless: no Hood_A/Mt_Vest, keeps the hem fringe
# Hood_Angin_Parts) - every clothing geometry comes from that DAE, whichever of these materials it has.
CLOTHING_MATERIALS = {"Mt_Vest", "Mt_Angin", "Mt_Angin_Acs", "Mt_Leater_Upper", "Mt_Angin_Acs_AlphaMask", "Mt_Feather"}
CLOTHING_DROPPED: set = set()

NS = {"c": "http://www.collada.org/2005/11/COLLADASchema"}

# Thighs under the tunic (user, 2026-11-29: with the vestless Simple Tunic "links legs ... are clipping through the tunic
# when walking and running"; reproduced offline with OoT's own Move_Walk/Move_Run and the plugin's cloth, keyed skirt
# lift included: the thigh pokes through the skirt's lower front near the hem). The pants (Mt_Inner) are pulled toward
# each thigh bone's axis where the skirt covers them: full amount from THIGH_TOP_Y up, nothing below THIGH_LOW_Y (the
# thigh under the hem keeps its shape), by the vertex's Leg_1 weight. Metres, bind pose. OOTR_THIGH_SHRINK=0 = off.
THIGH_SHRINK = float(os.environ.get("OOTR_THIGH_SHRINK", "0.025"))
THIGH_LOW_Y, THIGH_TOP_Y = 0.50, 0.64


def shrink_thighs(pos, W, names, world, amount=THIGH_SHRINK):
    """pos (nv,3) bind metres, W (nv,bones) weights over `names`, world: joint name -> 4x4 bind -> new pos."""
    if amount <= 0:
        return pos
    pos = pos.copy()
    for side in "LR":
        if f"Leg_1_{side}" not in names or f"Leg_2_{side}" not in world:
            continue
        w = W[:, names.index(f"Leg_1_{side}")]
        A, B = world[f"Leg_1_{side}"][:3, 3], world[f"Leg_2_{side}"][:3, 3]
        ab = B - A
        t = np.clip(((pos - A) @ ab) / (ab @ ab), 0.0, 1.0)
        q = A + t[:, None] * ab
        d = pos - q
        r = np.linalg.norm(d, axis=1)
        y = np.clip((pos[:, 1] - THIGH_LOW_Y) / (THIGH_TOP_Y - THIGH_LOW_Y), 0.0, 1.0)
        f = y * y * (3 - 2 * y) * np.clip(w, 0.0, 1.0)
        k = np.where(r > 1e-6, np.maximum(r - amount * f, 0.5 * r) / np.maximum(r, 1e-6), 1.0)
        pos = q + d * k[:, None]
    return pos


def floats(el):
    return np.array(el.text.split(), dtype=np.float64)


def xform_buf(m: np.ndarray, units: float = UNITS) -> TransformBuf:
    """4x4 (column-vector convention, metres) -> TransformBuf in Skyrim units. Scale is split out of the rotation."""
    R = m[:3, :3]
    s = np.linalg.norm(R, axis=0)
    sc = float(s.mean()) if s.mean() > 1e-6 else 1.0
    tb = TransformBuf()
    tb.store(m[:3, 3] * units, (R / sc).tolist(), [sc, sc, sc])
    return tb


def read_dae():
    root = ET.parse(DAE).getroot()
    geoms = {}
    for g in root.findall(".//c:library_geometries/c:geometry", NS):
        name = g.get("name")
        mesh = g.find("c:mesh", NS)
        src = {s.get("id"): floats(s.find("c:float_array", NS)) for s in mesh.findall("c:source", NS)}
        vert_input = mesh.find("c:vertices/c:input[@semantic='POSITION']", NS)
        pos = src[vert_input.get("source")[1:]].reshape(-1, 3)
        tris = mesh.find("c:triangles", NS)
        inputs = {i.get("semantic") + (i.get("set") or ""): (int(i.get("offset")), i.get("source")[1:])
                  for i in tris.findall("c:input", NS)}
        stride = max(o for o, _ in inputs.values()) + 1
        p = np.array(tris.find("c:p", NS).text.split(), dtype=np.int64).reshape(-1, stride)
        # bfres2dae writes one index for all inputs (every vertex already unique); check that holds.
        if not all((p[:, o] == p[:, 0]).all() for o, _ in inputs.values()):
            raise SystemExit(f"{name}: inputs use different indices; the exporter assumes one index per vertex")
        nrm = src[inputs["NORMAL"][1]].reshape(-1, 3)
        uv = src[inputs["TEXCOORD0"][1]].reshape(-1, 2)
        # a mod mesh with a collapsed UV0 (the Simple Tunic's Hood_B: 4558 of 5800 triangles zero-area; its garment
        # layout is UV1, which stock models carry identical to UV0): take UV1
        if "TEXCOORD1" in inputs:
            t_ = p[:, 0].reshape(-1, 3)
            def _zero(u):
                e1, e2 = u[t_[:, 1]] - u[t_[:, 0]], u[t_[:, 2]] - u[t_[:, 0]]
                return float((np.abs(e1[:, 0] * e2[:, 1] - e1[:, 1] * e2[:, 0]) < 1e-10).mean())
            uv1 = src[inputs["TEXCOORD1"][1]].reshape(-1, 2)
            if _zero(uv) > 0.2 and _zero(uv1) < 0.02:
                print(f"{name}: UV0 collapsed ({_zero(uv) * 100:.0f}% zero-area triangles), using UV1")
                uv = uv1
        geoms[g.get("id")] = dict(name=name, material=tris.get("material"), pos=pos, nrm=nrm, uv=uv,
                                  tris=p[:, 0].reshape(-1, 3))
    skins = {}
    for c in root.findall(".//c:library_controllers/c:controller", NS):
        sk = c.find("c:skin", NS)
        gid = sk.get("source")[1:]
        bsm = floats(sk.find("c:bind_shape_matrix", NS)).reshape(4, 4)
        srcs = {s.get("id"): s for s in sk.findall("c:source", NS)}
        j_in = sk.find("c:joints/c:input[@semantic='JOINT']", NS).get("source")[1:]
        ib_in = sk.find("c:joints/c:input[@semantic='INV_BIND_MATRIX']", NS).get("source")[1:]
        names = srcs[j_in].find("c:Name_array", NS).text.split()
        inv_bind = floats(srcs[ib_in].find("c:float_array", NS)).reshape(-1, 4, 4)
        vw = sk.find("c:vertex_weights", NS)
        w_in = {i.get("semantic"): (int(i.get("offset")), i.get("source")[1:]) for i in vw.findall("c:input", NS)}
        wvals = floats(srcs[w_in["WEIGHT"][1]].find("c:float_array", NS))
        vcount = np.array(vw.find("c:vcount", NS).text.split(), dtype=np.int64)
        v = np.array(vw.find("c:v", NS).text.split(), dtype=np.int64).reshape(-1, 2)
        skins[gid] = dict(bsm=bsm, names=names, inv_bind=inv_bind, vcount=vcount, v=v,
                          joff=w_in["JOINT"][0], woff=w_in["WEIGHT"][0], wvals=wvals)
    return geoms, skins


def split_by_bones(tris: np.ndarray, W: np.ndarray, limit: int) -> list[np.ndarray]:
    """Triangle index groups, each skinned to at most `limit` bones. Triangles go in order of their strongest bone
    (the skeleton's depth-first order keeps neighbours together), so each group is one coherent region."""
    tri_bones = [set(np.nonzero(W[list(t)].sum(axis=0))[0].tolist()) for t in tris]
    main_bone = [int(np.argmax(W[list(t)].sum(axis=0))) for t in tris]
    order = sorted(range(len(tris)), key=lambda i: main_bone[i])
    groups, cur, cur_bones = [], [], set()
    for i in order:
        nb = cur_bones | tri_bones[i]
        if cur and len(nb) > limit:
            groups.append(np.array(cur))
            cur, nb = [], set(tri_bones[i])
        cur.append(i)
        cur_bones = nb
    if cur:
        groups.append(np.array(cur))
    return groups


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "mod" / "meshes" / "oot" / "link" / "bridge" / "linkadult_oot.nif"
    out.parent.mkdir(parents=True, exist_ok=True)
    geoms, skins = read_dae()
    if os.environ.get("OOTR_CLOTHING_DAE"):
        global DAE
        stock_dae, DAE = DAE, Path(os.environ["OOTR_CLOTHING_DAE"])
        cg, cs = read_dae()
        DAE = stock_dae
        for gid in [g for g, v in geoms.items() if v["material"] in CLOTHING_MATERIALS | CLOTHING_DROPPED]:
            print("clothing: stock", geoms[gid]["name"], "out")
            del geoms[gid]
        for gid, v in cg.items():
            if v["material"] in CLOTHING_MATERIALS:
                print("clothing:", v["name"], "from the clothing DAE")
                geoms["clothing_" + gid] = v
                skins["clothing_" + gid] = cs[gid]

    names = [j["name"] for j in SKEL]
    index = {n: i for i, n in enumerate(names)}
    world = np.array([np.array(j["world"]) for j in SKEL])
    local = np.array([np.array(j["local"]) for j in SKEL])

    # Shader templates from the in-game-tested body NIF (skinned BSLightingShaderProperty).
    tmpl = pynifly.NifFile(str(TEMPLATE))
    t_by = {s.name: s for s in tmpl.shapes}
    cloth_tmpl = t_by["Link_Angin_Hood_B"]
    skin_tmpl = t_by["Link_Hand_Hand"]
    alpha_tmpl = t_by["Link_Feather_Feather"]

    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(out))
    for i, j in enumerate(SKEL):
        parent = names[j["parent"]] if j["parent"] >= 0 else None
        nif.add_node(j["name"], xform_buf(local[i]), parent)

    report = {"shapes": [], "max_inv_bind_err": 0.0}
    for gid, g in geoms.items():
        mat = g["material"]
        if mat in TEX["skip"] or mat not in TEX["materials"]:
            print("skip", g["name"], mat)
            continue
        sk = skins[gid]
        if not np.allclose(sk["bsm"], np.eye(4)):
            raise SystemExit(f"{g['name']}: bind shape matrix is not identity")
        # The shape's bind must be the skeleton's bind, or setting OoT's joint transforms would tear it.
        for jn, ib in zip(sk["names"], sk["inv_bind"]):
            err = float(np.abs(ib @ world[index[jn]] - np.eye(4)).max())
            report["max_inv_bind_err"] = max(report["max_inv_bind_err"], err)
        # per-vertex weights: strongest 4, renormalised
        nv = len(g["pos"])
        W = np.zeros((nv, len(sk["names"])))
        k = 0
        for vi, n in enumerate(sk["vcount"]):
            for _ in range(n):
                row = sk["v"][k]
                W[vi, row[sk["joff"]]] += sk["wvals"][row[sk["woff"]]]
                k += 1
        order = np.argsort(-W, axis=1)
        keep = np.zeros_like(W, dtype=bool)
        np.put_along_axis(keep, order[:, :4], True, axis=1)
        W = np.where(keep, W, 0.0)
        W /= np.maximum(W.sum(axis=1, keepdims=True), 1e-9)
        if mat == "Mt_Inner" and THIGH_SHRINK > 0:  # pants under the tunic (shrink_thighs above)
            g = dict(g, pos=shrink_thighs(g["pos"], W, sk["names"], {n: world[index[n]] for n in names}))
            print(f"thighs: Mt_Inner pulled in up to {THIGH_SHRINK * 100:.1f} cm under the skirt")
        base_name = mat.replace("Mt_", "Link_") + "_" + g["name"].split("__")[0].replace("_low", "")
        all_used = [b for b in range(len(sk["names"])) if (W[:, b] > 0).any()]
        parts = [np.arange(len(g["tris"]))] if len(all_used) <= MAX_BONES else split_by_bones(g["tris"], W, MAX_BONES)
        if len(parts) > 1:
            print(f"{base_name}: {len(all_used)} bones > {MAX_BONES}: written as {len(parts)} shapes")
        for pi, tri_ids in enumerate(parts):
            write_shape(nif, g, sk, W, tri_ids, base_name if pi == 0 else f"{base_name}_{pi + 1}", mat, names, index,
                        world, local, skin_tmpl, cloth_tmpl, alpha_tmpl, report)

    nif.save()
    report["joints"] = len(SKEL)
    (out.with_suffix(".json")).write_text(json.dumps(report, indent=1))
    print(f"wrote {out}; max |inv_bind*world - I| = {report['max_inv_bind_err']:.2e}")


def write_shape(nif, g, sk, W, tri_ids, shape_name, mat, names, index, world, local, skin_tmpl, cloth_tmpl,
                alpha_tmpl, report):
    """One BSTriShape from the triangles `tri_ids` of geometry g (its own vertices, renumbered)."""
    tris_all = g["tris"][tri_ids]
    vids = np.unique(tris_all)
    remap = {int(v): i for i, v in enumerate(vids)}
    tris = np.vectorize(remap.get)(tris_all) if len(tris_all) else tris_all
    W = W[vids]
    pos, nrm, uvsrc = g["pos"][vids], g["nrm"][vids], g["uv"][vids]
    nv = len(vids)
    used = [b for b in range(len(sk["names"])) if (W[:, b] > 0).any()]

    verts = [tuple(v) for v in (pos * UNITS).tolist()]
    uvs = [(u, 1.0 - v) for u, v in uvsrc]  # Collada V points up, NIF V points down
    props = pynifly.NiShapeBuf()
    props.bufType = PynBufferTypes.BSTriShapeBufType
    sh = nif.createShapeFromData(shape_name, verts, [tuple(t) for t in tris.tolist()], uvs,
                                 [tuple(n) for n in nrm.tolist()], props=props)
    sh.skin()
    sh.set_global_to_skin(TransformBuf())
    for b in used:
        jn = sk["names"][b]
        jp = SKEL[index[jn]]["parent"]
        sh.add_bone(jn, xform_buf(local[index[jn]]), names[jp] if jp >= 0 else None)
    for b in used:
        jn = sk["names"][b]
        sh.set_skin_to_bone_xform(jn, xform_buf(np.linalg.inv(world[index[jn]])))
        sh.setShapeWeights(jn, [(vi, float(W[vi, b])) for vi in np.nonzero(W[:, b])[0]])
    sh.set_partitions([pynifly.SkyPartition(part_id=32, flags=0, namedict=nif.dict)], [0] * len(tris))

    spec = TEX["materials"][mat]
    src = skin_tmpl if spec["skin"] else cloth_tmpl
    for f, _ in type(src.shader.properties)._fields_:
        setattr(sh.shader.properties, f, getattr(src.shader.properties, f))
    sh.shader.properties.Glossiness = 40.0 if spec["metal"] else 12.0
    sh.shader.name = shape_name
    sh.save_shader_attributes()
    sh.set_texture("Diffuse", TEX_PREFIX + spec["diffuse"])
    sh.set_texture("Normal", TEX_PREFIX + spec["normal"])
    if spec["cutout"]:
        sh.has_alpha_property = True
        sh.alpha_property.properties.flags = alpha_tmpl.alpha_property.properties.flags
        sh.alpha_property.properties.threshold = alpha_tmpl.alpha_property.properties.threshold
        sh.save_alpha_property()
    report["shapes"].append({"name": shape_name, "verts": nv, "tris": len(tris), "bones": len(used)})
    print(f"{shape_name}: {nv} verts, {len(tris)} tris, {len(used)} bones")


if __name__ == "__main__":
    main()
