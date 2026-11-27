"""Check the OoT-skeleton NIF offline: read it back, skin it with its own bind pose (must reproduce the mesh) and with
Link's live pose from the running game (through the control bridge), and render both as a PNG.

    python -I tools/verify_oot_nif.py [nif] [pose addr]
"""
import sys
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "work" / "pyn_all" / "io_scene_nifly"))
sys.path.insert(0, str(ROOT / "tools"))
from pyn import pynifly  # noqa: E402
import oot_pose  # noqa: E402

UNITS = 70.0


def mat(tb):
    m = np.eye(4)
    m[:3, :3] = np.array([list(r) for r in tb.rotation]) * tb.scale
    m[:3, 3] = list(tb.translation)
    return m


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else str(ROOT / "mod/meshes/oot/link/bridge/linkadult_oot.nif")
    addr = int(sys.argv[2], 0) if len(sys.argv) > 2 else None
    f = pynifly.NifFile(path)
    nodes = f.nodes
    names = [j["name"] for j in oot_pose.SKELETON]
    missing = [n for n in names if n not in nodes]
    print(f"{len(f.shapes)} shapes, {len(nodes)} nodes; OoT joints missing from NIF: {len(missing)} {missing[:5]}")
    # parents and bind locals as stored
    bad_parent = 0
    loc_err = 0.0
    for i, j in enumerate(oot_pose.SKELETON):
        n = nodes[j["name"]]
        want_parent = names[j["parent"]] if j["parent"] >= 0 else f.rootName
        if (n.parent.name if n.parent else None) != want_parent:
            bad_parent += 1
        L = np.array(j["local"]); L[:3, 3] *= UNITS
        loc_err = max(loc_err, float(np.abs(mat(n.transform) - L).max()))
    print(f"parent mismatches: {bad_parent}; max bind-local error: {loc_err:.2e}")

    def world_from_locals(locals_by_name):
        W = {}
        for j in oot_pose.SKELETON:
            p = names[j["parent"]] if j["parent"] >= 0 else None
            W[j["name"]] = locals_by_name[j["name"]] if p is None else W[p] @ locals_by_name[j["name"]]
        return W

    bindW = world_from_locals({n: mat(nodes[n].transform) for n in names})
    poseW = None
    if addr is not None or True:
        try:
            c = oot_pose.control()
            rec = oot_pose.read_records(c, addr or 0x105153F460)
            Lp = oot_pose.local_matrices(rec, transpose=True)
            Lp[:, :3, 3] *= UNITS
            poseW = world_from_locals({n: Lp[i] for i, n in enumerate(names)})
        except Exception as e:  # game not running
            print("no live pose:", e)

    def skin(W):
        out = []
        for s in f.shapes:
            v = np.array(s.verts)
            acc = np.zeros_like(v)
            g2s = mat(s.global_to_skin)
            for bn, wts in s.bone_weights.items():
                s2b = mat(s.get_shape_skin_to_bone(bn))
                M = W[bn] @ s2b @ g2s
                idx = np.array([a for a, _ in wts]); w = np.array([b for _, b in wts])[:, None]
                acc[idx] += w * (v[idx] @ M[:3, :3].T + M[:3, 3])
            out.append((s.name, v, acc))
        return out

    bind = skin(bindW)
    err = max(float(np.abs(a - v).max()) for _, v, a in bind)
    print(f"bind-pose skinning reproduces the mesh to {err:.4f} units")
    from PIL import Image, ImageDraw
    panels = [("bind front", np.concatenate([a for _, _, a in bind])[:, [0, 1]])]
    panels.append(("bind side", np.concatenate([a for _, _, a in bind])[:, [2, 1]]))
    if poseW:
        pose = skin(poseW)
        pp = np.concatenate([a for _, _, a in pose])
        print(f"live pose: height {pp[:, 1].min():.1f}..{pp[:, 1].max():.1f} units, x {pp[:, 0].min():.1f}..{pp[:, 0].max():.1f}")
        panels.append(("live front", pp[:, [0, 1]]))
        panels.append(("live side", pp[:, [2, 1]]))
    H = 600
    img = Image.new("RGB", (H * len(panels) // 2 + 40 * len(panels), H), "white")
    d = ImageDraw.Draw(img)
    for k, (title, xy) in enumerate(panels):
        x0 = k * (H // 2 + 40) + 20
        sc = (H - 40) / 130.0
        px = (x0 + H // 4 + xy[:, 0] * sc).astype(int)
        py = (H - 20 - xy[:, 1] * sc).astype(int)
        ok = (px >= 0) & (px < img.width) & (py >= 0) & (py < H)
        arr = np.array(img)
        arr[py[ok], px[ok]] = (0, 0, 120) if "live" in title else (0, 0, 0)
        img = Image.fromarray(arr); d = ImageDraw.Draw(img)
        d.text((x0, 4), title, fill=(200, 0, 0))
    out = ROOT / "work" / "bridge" / "oot_nif_check.png"
    img.save(out); print("render:", out)


if __name__ == "__main__":
    main()
