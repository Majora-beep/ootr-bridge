"""The wandering Business Scrub as a Skyrim NIF (the remake's own model, Model/Enemy_Scrub_Business.bfres), for the
scrub shop (src/scrub_shop.inl: he pops up in front of Link while the shop is open). User, 2026-11-27: "i want the
scrub to physically appear".

Reuses tools/export_item_nifs.py (the other session's item route: romfs bfres -> Switch Toolbox DAE -> pynifly NIF,
textures to mod/textures/oot/items/) with its model table swapped for the scrub's; nothing of the item exports changes.
Static bind pose (no animation): the plugin pops him up, bobs and turns him to face Link.

    python -I tools/export_scrub_nif.py [--no-export]
out: mod/meshes/oot/npc/scrub_business.nif (+ textures), work/items/models/scrub_business.png (preview)
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("itemnifs", ROOT / "tools" / "export_item_nifs.py")
E = importlib.util.module_from_spec(spec)
spec.loader.exec_module(E)

OUT = ROOT / "mod" / "meshes" / "oot" / "npc" / "scrub_business.nif"


def subtree(joints: dict, top: str) -> set:
    out, grew = {top}, True
    while grew:
        grew = False
        for n, j in joints.items():
            if j["parent"] in out and n not in out:
                out.add(n)
                grew = True
    return out


def lower_arms(m: dict, deg: float = 52.0) -> None:
    """The model is in its T-pose: turn each arm down about its shoulder (Arm_1_*) around the forward axis, every
    vertex by how much the arm's bones carry it (its skin weights)."""
    J = m["joints"]
    for side, sign in (("L", -1.0), ("R", 1.0)):
        top = f"Arm_1_{side}"
        if top not in J:
            print("no", top)
            continue
        bones = subtree(J, top)
        pivot = J[top]["world"][:3, 3]
        a = np.radians(deg) * sign  # left arm (+X) turns clockwise seen from the front to point down
        R = np.array([[np.cos(a), -np.sin(a), 0.0], [np.sin(a), np.cos(a), 0.0], [0.0, 0.0, 1.0]])
        moved = 0
        for gid, g in m["geoms"].items():
            sk = m["skins"].get(gid)
            if sk is None:
                continue
            W = E.weights(sk, len(g["pos"]))
            cols = [k for k, n in enumerate(sk["names"]) if n in bones]
            if not cols:
                continue
            w = W[:, cols].sum(1).clip(0, 1)[:, None]
            rp = (g["pos"] - pivot) @ R.T + pivot
            g["pos"] = g["pos"] * (1 - w) + rp * w
            rn = g["nrm"] @ R.T
            nn = g["nrm"] * (1 - w) + rn * w
            g["nrm"] = nn / np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-9)
            moved += int((w[:, 0] > 0.01).sum())
        print(f"arm {side}: {moved} vertices turned {deg:.0f} deg about {np.round(pivot, 3).tolist()}")


def main() -> None:
    E.MODELS = {"scrub": "Enemy_Scrub_Business.Enemy_Scrub_Business"}
    if "--no-export" not in sys.argv:
        E.export_daes(force=False)
    # some of the scrub's meshes have no UVs (the shared reader expects TEXCOORD0 on every mesh): a tolerant copy
    LX = E.LX
    orig = LX.read_dae

    def read_dae_tolerant():
        import xml.etree.ElementTree as ET
        root = ET.parse(LX.DAE).getroot()
        NS = LX.NS
        for tris in root.findall(".//c:library_geometries/c:geometry/c:mesh/c:triangles", NS):
            if not any(i.get("semantic") == "TEXCOORD" for i in tris.findall("c:input", NS)):
                tris.set("_nouv", "1")
        try:
            return orig()
        except KeyError:
            pass
        # retry mesh by mesh, giving UV-less meshes zero UVs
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
        LX.read_dae = orig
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

    LX.read_dae = read_dae_tolerant
    m = E.read_model("scrub")
    LX.read_dae = orig
    print("parts:", sorted({g["part"] for g in m["geoms"].values()}))
    pos = np.concatenate([g["pos"] for g in m["geoms"].values()])
    print("bounds (m):", np.round(pos.min(0), 3).tolist(), np.round(pos.max(0), 3).tolist())
    lower_arms(m)
    keep = [p for p in sorted({g["part"] for g in m["geoms"].values()}) if not p.startswith("Hole_")]  # mouth insides: no colour map
    parts = E.hand_parts(m, keep, (0.0, 0.0, 0.0))  # model origin = between his feet, Y up (the NIF root turns it)
    report = E.write_nif(OUT, "OoTScrubBusiness", parts, m)
    for r in report:
        print(f"  {r['shape']}: {r['mode']}, {r['verts']} verts, diffuse {r['diffuse']}")
    try:
        E.preview_piece(OUT, ROOT / "work" / "items" / "models" / "scrub_business.png", "Business Scrub")
    except Exception as e:  # noqa: BLE001 - the preview is only a look
        print("preview skipped:", e)
    print("->", OUT)


if __name__ == "__main__":
    main()
