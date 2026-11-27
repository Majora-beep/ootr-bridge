"""Second try at the drawn (post-physics) pose: search by ROTATION, which does not depend on units or position.

For a few strongly posed joints, the live pose gives four candidate rotations: model space M, world Ry*M, skinning
M*invBind, world skinning Ry*M*invBind. Each is searched as rows and as columns (3 floats, tolerance 0.01). A hit
where a second row/column of the same matrix sits 12 or 16 bytes later is reported.

    python -I tools/find_final_rot.py [lo hi]
"""
from __future__ import annotations

import base64
import importlib.util
import json
import math
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("ffp", HERE / "find_final_pose.py")
F = importlib.util.module_from_spec(spec)
spec.loader.exec_module(F)
P = F.P
TOL = 0.01
JOINTS = ["Arm_2_L", "Arm_1_R", "Head", "Leg_1_L"]


def candidates(c):
    rec = P.read_records(c, P.find_pose(c, log=lambda m: None) or 0x105153F460)
    W = P.compose(P.local_matrices(rec, transpose=True))
    g = c.call("status").get("game") or {}
    f = math.radians(float(g.get("facing") or 0.0))
    Ry = np.array([[math.cos(f), 0, math.sin(f)], [0, 1, 0], [-math.sin(f), 0, math.cos(f)]])
    out = []
    for jn in JOINTS:
        j = F.NAMES.index(jn)
        M = W[j, :3, :3]
        inv = np.linalg.inv(P.BIND_WORLD[j])[:3, :3]
        for kind, R in (("model", M), ("world", Ry @ M), ("skin", M @ inv), ("worldskin", Ry @ M @ inv)):
            out.append((jn, kind, R))
    return out


def main():
    lo = int(sys.argv[1], 0) if len(sys.argv) > 2 else 0x1000000000
    hi = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x1080000000
    c = P.control()
    cands = candidates(c)
    mib = 1 << 20
    t0 = time.perf_counter()
    hits = []
    for base in range(lo, hi, mib):
        r = c.call("mem_read", addr=base, size=mib, format="base64")
        if not r.get("ok"):
            continue
        fl = np.frombuffer(base64.b64decode(r["data"]), dtype="<f4")
        with np.errstate(all="ignore"):
            for jn, kind, R in cands:
                for order, A in (("rows", R), ("cols", R.T)):
                    for i in F.hits_in_tol(fl, A[0], TOL) if hasattr(F, "hits_in_tol") else hits3(fl, A[0]):
                        i = int(i)
                        for gap in (3, 4):  # next row/column 12 or 16 bytes on
                            k = i + gap
                            if k + 3 <= len(fl) and np.abs(fl[k:k + 3] - A[1]).max() < TOL:
                                k2 = i + 2 * gap
                                third = k2 + 3 <= len(fl) and np.abs(fl[k2:k2 + 3] - A[2]).max() < TOL
                                hits.append({"addr": hex(base + 4 * i), "joint": jn, "kind": kind, "order": order,
                                             "gap": gap * 4, "third": bool(third),
                                             "after": [round(float(x), 4) for x in fl[i:i + 16]]})
        if (base - lo) % (256 * mib) == 0:
            print(f"  {base:#x} ... {len(hits)} hits, {time.perf_counter() - t0:.0f} s", flush=True)
    print(f"swept in {time.perf_counter() - t0:.0f} s: {len(hits)} hits")
    for h in hits[:40]:
        print(" ", {k: v for k, v in h.items() if k != "after"}, h["after"][:16])
    out = HERE.parent / "work" / "scan" / "final_rot_hits.json"
    out.write_text(json.dumps(hits, indent=1))


def hits3(fl, p):
    n = len(fl) - 2
    ok = np.abs(fl[:n] - p[0]) < TOL
    ok &= np.abs(fl[1:n + 1] - p[1]) < TOL
    ok &= np.abs(fl[2:n + 2] - p[2]) < TOL
    return np.nonzero(ok)[0]


if __name__ == "__main__":
    main()
