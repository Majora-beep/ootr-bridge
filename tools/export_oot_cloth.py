"""Export the remake's Havok Cloth setup for Link (romfs Phive/Cloth/Player_<Age>.bphcl) into a compact JSON the
Skyrim plugin simulates (src/oot_cloth.inl), so Link's hat, tunic skirt, sleeves, hair, belt... move the way OoT moves
them. User, 2026-11-26: "watch how oot handles the movement physics on links clothing and hat and copy it correctly
into skyrim".

OoT simulates these after the pose the bridge streams (the Ph_* bones arrive at rest), and its result was never found in
memory (MODLOG 2026-11-22), so the plugin runs the same setup itself. Per cloth piece (22 for the adult):
  - particles: rest position, inverse mass, radius; fixed ones follow the skinned mesh
  - skin vertices: the reference mesh, skinned from body bones (object-space or bone-space skin operator, decoded to
    bone-space influences: pos = sum w * BoneWorld * local)
  - constraints: standard links, stretch links, local range (a particle stays within a radius of its skinned
    reference vertex), bend stiffness
  - collision capsules / spheres on body bones (collidable transform map), per-particle collision masks
  - output bones: each Ph_* bone rides a sim triangle: frame = [A - c, B - c, (A - c) x (B - c), c] (c = centroid),
    bone = frame * local (verified: reproduces the bind pose of every bone)
Everything is in OoT model space (metres, Y up), bones by name.

    python -I tools/export_oot_cloth.py            -> mod/SKSE/Plugins/OoTBridgeCloth_Adult.json, _Child.json
    python -I tools/export_oot_cloth.py --epona    -> mod/SKSE/Plugins/OoTBridgeCloth_Epona.json (her mane, tail...)
"""
from __future__ import annotations

import json
import struct
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import havok_tag as H  # noqa: E402

import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
ROMFS = (_OOTR_GAME / r"romfs")
OUT = HERE.parent / "mod" / "SKSE" / "Plugins"
SKELETONS = {"Adult": HERE.parent / "work" / "oot_skeleton.json", "Child": HERE.parent / "work" / "oot_skeleton_child.json"}
BLEND = {0: 4, 1: 3, 2: 2, 3: 1}  # control byte -> influences per vertex
# Collision shapes the game switches on only in some states (riding, which sword/shield Link carries). Left on, the
# 0.5 m horse-saddle capsules sit 10 cm inside the skirt's rest pose and blew it apart (offline test 2026-11-26).
SITUATIONAL = ("Horse", "Shield", "Sword", "Sheath")


def mat(v) -> np.ndarray:
    """Havok 4x4 (column-major storage) -> numpy, column vectors."""
    return np.array(v, dtype=np.float64).reshape(4, 4).T


def unpack_p3(values) -> np.ndarray:
    scale = struct.unpack("<f", struct.pack("<I", (values[3] & 0xFFFF) << 16))[0]
    return np.array([values[0], values[1], values[2]], dtype=np.float64) * 65536.0 * scale


def r(x, n=6):
    return [round(float(v), n) for v in x]


def export(age: str) -> dict:
    bind = {j["name"]: np.array(j["world"], dtype=np.float64) for j in json.loads(SKELETONS[age].read_text())}
    out = export_file(f"Player_{age}", bind)
    out["age"] = age
    return out


def export_file(model: str, bind: dict) -> dict:
    """One model's Phive/Cloth/<model>.bphcl against its bind pose (joint name -> world 4x4, metres, OoT axes)."""
    tf = H.TagFile(ROMFS / "Phive" / "Cloth" / f"{model}.Nin_Ounce_NVN2.bphcl")
    D = tf.deref
    variants = D(tf.item(1)[0]["namedVariants"])
    cloth_c = D(next(v for v in variants if v["className"] == "hclClothContainer")["variant"])
    anim_c = D(next(v for v in variants if v["className"] == "hkaAnimationContainer")["variant"])
    skels = {D(s)["name"]: D(s) for s in D(anim_c["skeletons"])}
    collidables = [D(c) for c in D(cloth_c["collidables"])]
    out = {"source": f"Phive/Cloth/{model}.bphcl", "units": "OoT model space, metres, Y up",
           "cloths": []}
    worst = {"skin": 0.0, "bone_pos": 0.0, "bone_rot": 0.0}
    for cd_ref in D(cloth_c["clothDatas"]):
        cd = D(cd_ref)
        name = cd["name"]
        skel = skels.get("cloth_skeleton_" + name)
        names = [b["name"] for b in D(skel["bones"])]
        ops = {}
        for o in (D(x) for x in D(cd["operators"])):
            ops.setdefault(o["__type"], []).append(o)
        sim = D(D(cd["simClothDatas"])[0])
        rest = np.array([p[:3] for p in D(D(D(sim["simClothPoses"])[0])["positions"])], dtype=np.float64)
        n_part = len(rest)
        missing = [n for n in names if n not in bind]
        if missing:
            print(f"  {name}: bones missing from the skeleton {missing}; skipped")
            continue

        # --- skin: reference mesh vertices as bone-space influences ---
        skin_op = (ops.get("hclObjectSpaceSkinPOperator") or ops.get("hclBoneSpaceSkinPOperator"))[0]
        subset = D(skin_op["transformSubset"])
        object_space = skin_op["__type"] == "hclObjectSpaceSkinPOperator"
        dfm = skin_op["objectSpaceDeformer"] if object_space else skin_op["boneSpaceDeformer"]
        blocks = {1: D(dfm["oneBlendEntries"]), 2: D(dfm["twoBlendEntries"]), 3: D(dfm["threeBlendEntries"]),
                  4: D(dfm["fourBlendEntries"])}
        used = {k: 0 for k in blocks}
        local_ps = D(skin_op["localPs"])
        skin_from = None
        if object_space:
            bfs = D(skin_op["boneFromSkinMeshTransforms"])
            # skin mesh space -> model space (the same for every bone: checked)
            ts = [bind[names[subset[k]]] @ mat(bfs[k]) for k in range(len(subset))]
            skin_from = np.mean(ts, axis=0)
            assert max(np.abs(t - skin_from).max() for t in ts) < 1e-4, f"{name}: skin space differs per bone"
        n_vert = int(dfm["endVertexIndex"])
        verts: dict[int, list] = {}
        vert_pos: dict[int, np.ndarray] = {}
        for k, cb in enumerate(D(dfm["controlBytes"])):
            nb = BLEND[cb]
            blk = blocks[nb][used[nb]]
            used[nb] += 1
            lp = local_ps[k]["localPosition"]
            # object space: 16 vertices a block, one local position each; bone space: 16 local positions a block,
            # so 16 / influences vertices
            for s in range(16 if object_space else 16 // nb):
                v = blk["vertexIndices"][s]
                if v in verts:
                    continue  # padding repeats a vertex
                bones = blk["boneIndices"][s * nb:(s + 1) * nb]
                if object_space:
                    w = [x / 255.0 for x in blk["boneWeights"][s * nb:(s + 1) * nb]] if nb > 1 else [1.0]
                    p_skin = unpack_p3(lp[s]["values"])
                    p = (skin_from @ np.append(p_skin, 1.0))[:3]
                    infl = []
                    for b, wt in zip(bones, w):
                        if wt <= 0.0:
                            continue
                        bn = names[subset[b]]
                        loc = (np.linalg.inv(bind[bn]) @ np.append(p, 1.0))[:3]
                        infl.append([bn, round(wt, 6), r(loc)])
                    tot = sum(i[1] for i in infl)
                    for i in infl:
                        i[1] = round(i[1] / tot, 6)
                else:
                    # bone space: one local position per vertex per influence, the weight in w
                    infl = []
                    for j, b in enumerate(bones):
                        q = lp[s * nb + j] if nb > 1 else lp[s]
                        q = np.array(q, dtype=np.float64)
                        if q[3] <= 0.0:
                            continue
                        infl.append([names[subset[b]], round(float(q[3]), 6), r(q[:3] / q[3])])
                    p = sum(i[1] * (bind[i[0]] @ np.append(i[2], 1.0))[:3] for i in infl)
                verts[v] = infl
                vert_pos[v] = p
        # check: skinned at bind = the reference position
        for v, infl in verts.items():
            p = sum(i[1] * (bind[i[0]] @ np.append(i[2], 1.0))[:3] for i in infl)
            worst["skin"] = max(worst["skin"], float(np.abs(p - vert_pos[v]).max()))
        skin_list = [verts.get(v, []) for v in range(max(n_vert, max(verts) + 1))]

        # particle -> reference vertex (gather / copy operators)
        part_vert = list(range(n_part))
        g = ops.get("hclGatherAllVerticesOperator")
        if g and g[0]["inputBufferIdx"] == 0:
            part_vert = list(g[0]["vertexInputFromVertexOutput"])[:n_part] if not isinstance(
                g[0]["vertexInputFromVertexOutput"], tuple) else D(g[0]["vertexInputFromVertexOutput"])[:n_part]
        c = ops.get("hclCopyVerticesOperator")
        if not g and c:
            part_vert = [c[0]["startVertexIn"] + i for i in range(n_part)]
        fixed = {pp["particleIndex"]: pp["vertexIndex"] for pp in D(ops["hclMoveParticlesOperator"][0]["vertexParticlePairs"])}

        pdata = D(sim["particleDatas"])
        masks = D(sim["staticCollisionMasks"])
        particles = []
        for i in range(n_part):
            particles.append({"p": r(rest[i]), "im": round(float(pdata[i]["invMass"]), 6), "r": round(float(pdata[i]["radius"]), 6),
                              "v": int(fixed.get(i, part_vert[i])), "fixed": i in fixed,
                              "f": round(float(pdata[i]["friction"]), 4),
                              "mask": int(masks[i]) if i < len(masks) else -1})

        # constraints
        links, stretch, ranges, bends, bendlinks = [], [], [], [], []
        set_kind = {}  # constraintId -> what it is (for the execution order)
        for cs_ref in D(sim["staticConstraintSets"]):
            cs = D(cs_ref)
            t = cs["__type"]
            set_kind[int(cs["constraintId"]["value"])] = {
                "hclStandardLinkConstraintSet": "links", "hclStretchLinkConstraintSet": "stretch",
                "hclLocalRangeConstraintSet": "ranges", "hclBendLinkConstraintSet": "bendlinks",
                "hclBendStiffnessConstraintSet": "bends", "hclTransitionConstraintSet": "transition"}.get(t, t)
            if t == "hclBendLinkConstraintSet":
                # keep the distance between bendMinLength and stretchMaxLength
                for l in D(cs["links"]):
                    bendlinks.append([l["particleA"], l["particleB"], round(l["bendMinLength"], 6),
                                      round(l["stretchMaxLength"], 6), round(l["bendStiffness"], 6),
                                      round(l["stretchStiffness"], 6)])
            if t == "hclStandardLinkConstraintSet":
                links += [[l["particleA"], l["particleB"], round(l["restLength"], 6), round(l["stiffness"], 6)] for l in D(cs["links"])]
            elif t == "hclStretchLinkConstraintSet":
                stretch += [[l["particleA"], l["particleB"], round(l["restLength"], 6), round(l["stiffness"], 6)] for l in D(cs["links"])]
            elif t == "hclLocalRangeConstraintSet":
                st = float(cs["stiffness"])
                for l in D(cs["localConstraints"]):
                    ranges.append([l["particleIndex"], l["referenceVertex"], round(l["shapeRadius"], 6), round(st, 6)])
                for l in D(cs["localStiffnessConstraints"]):
                    ranges.append([l["particleIndex"], l["referenceVertex"], round(l["shapeRadius"], 6),
                                   round(st * float(l["stiffness"]), 6)])
            elif t == "hclBendStiffnessConstraintSet":
                bends += [[l["particleA"], l["particleB"], l["particleC"], l["particleD"], round(l["weightA"], 6),
                           round(l["weightB"], 6), round(l["weightC"], 6), round(l["weightD"], 6),
                           round(l["bendStiffness"], 6), round(l["restCurvature"], 6)] for l in D(cs["links"])]

        # collision shapes on bones
        ctm = sim["collidableTransformMap"]
        tidx = ctm["transformIndices"] if not isinstance(ctm["transformIndices"], tuple) else D(ctm["transformIndices"])
        offs = ctm["offsets"] if not isinstance(ctm["offsets"], tuple) else D(ctm["offsets"])
        shapes = []
        for k, cref in enumerate(D(sim["perInstanceCollidables"])):
            col = D(cref)
            shape = D(col["shape"])
            bn = names[tidx[k]]
            off = mat(offs[k])
            if shape["__type"] == "hclCapsuleShape":
                a = (off @ np.append(np.array(shape["start"][:3]), 1.0))[:3]
                b = (off @ np.append(np.array(shape["end"][:3]), 1.0))[:3]
                shapes.append({"bone": bn, "a": r(a), "b": r(b), "r": round(float(shape["radius"]), 6), "name": col["name"],
                               "on": bool(col["enabled"]) and not any(k in col["name"] for k in SITUATIONAL)})
            elif shape["__type"] == "hclSphereShape":
                sp = shape["sphere"]
                cen = sp["pos"][:3] if isinstance(sp, dict) else sp[:3]
                rad = sp["pos"][3] if isinstance(sp, dict) else sp[3]
                a = (off @ np.append(np.array(cen), 1.0))[:3]
                shapes.append({"bone": bn, "a": r(a), "b": r(a), "r": round(float(rad), 6), "name": col["name"],
                               "on": bool(col["enabled"]) and not any(k in col["name"] for k in SITUATIONAL)})

        # output bones from triangles
        tris = np.array(D(sim["triangleIndices"]), dtype=np.int64).reshape(-1, 3)
        mb = ops["hclSimpleMeshBoneDeformOperator"][0]
        bones = []
        for pr, loc in zip(D(mb["triangleBonePairs"]), D(mb["localBoneTransforms"])):
            bn = names[pr["boneOffset"] // 64]
            tri = tris[pr["triangleOffset"] // 6]
            L = mat(loc)
            a, b, c3 = rest[tri[0]], rest[tri[1]], rest[tri[2]]
            cen = (a + b + c3) / 3.0
            F = np.eye(4)
            F[:3, 0], F[:3, 1] = a - cen, b - cen
            F[:3, 2] = np.cross(a - cen, b - cen)
            F[:3, 3] = cen
            G = F @ L
            worst["bone_pos"] = max(worst["bone_pos"], float(np.abs(G[:3, 3] - bind[bn][:3, 3]).max()))
            U, _, Vt = np.linalg.svd(G[:3, :3])
            worst["bone_rot"] = max(worst["bone_rot"], float(np.abs(U @ Vt - bind[bn][:3, :3]).max()))
            bones.append({"bone": bn, "tri": [int(t) for t in tri], "local": [r(L[i]) for i in range(4)]})

        si = sim["simulationInfo"]
        cfg = D(ops["hclSimulateOperator"][0]["simulateOpConfigs"])[0]
        # Havok's order for this cloth: constraint ids, -1 = collisions (e.g. ranges, links, links, stretch, collide)
        order = [("collide" if i == -1 else set_kind.get(int(i), "?")) for i in D(cfg["constraintExecution"])]
        out["cloths"].append({
            "name": name, "gravity": r(si["gravity"][:3]), "damping": round(float(si["globalDampingPerSecond"]), 6),
            "subSteps": int(cfg["subSteps"]), "iterations": int(cfg["numberOfSolveIterations"]),
            "order": order, "particles": particles, "skin": skin_list, "links": links, "stretch": stretch,
            "ranges": ranges, "bendlinks": bendlinks, "bends": bends, "shapes": shapes, "bones": bones})
        print(f"  {name}: {n_part} particles ({len(fixed)} fixed), {len(skin_list)} skin vertices, links {len(links)}, "
              f"stretch {len(stretch)}, ranges {len(ranges)}, bends {len(bends)}, shapes {len(shapes)}, bones {len(bones)}")
    print(f"{model}: checks at bind: skin {worst['skin']:.2e} m, bone position {worst['bone_pos']:.2e} m, "
          f"bone rotation {worst['bone_rot']:.2e}")
    return out


def export_epona() -> None:
    """Epona's mane, tail, saddle cloth... (src/epona_horse.inl), against the bind pose of her NIF's DAE."""
    spec = _ilu.spec_from_file_location("eponanif", HERE / "export_epona_nif.py")
    E = _ilu.module_from_spec(spec)
    spec.loader.exec_module(E)
    E.NV.DAE = E.DAE
    bind = {j["name"]: j["world"] for j in E.NV.joints()}
    data = export_file("Animal_Horse_Epona_Adult", bind)
    path = OUT / "OoTBridgeCloth_Epona.json"
    path.write_text(json.dumps(data, separators=(",", ":")))
    print(f"-> {path} ({path.stat().st_size // 1024} KB)")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    if "--epona" in sys.argv:
        export_epona()
        return
    for age in ("Adult", "Child"):
        if not SKELETONS[age].exists():
            print(f"{age}: no skeleton json; skipped")
            continue
        data = export(age)
        path = OUT / f"OoTBridgeCloth_{age}.json"
        path.write_text(json.dumps(data, separators=(",", ":")))
        print(f"-> {path} ({path.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
