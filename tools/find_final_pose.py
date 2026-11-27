"""Look for the pose OoT actually draws Link with (after cloth physics) - read-only, through the control bridge.

The local pose array (oot_pose.py) holds the cloth bones (Ph_*) at their bind pose: physics is applied later. This
composes the live local pose into model space and world space, then sweeps guest memory for the head joint's position
in either, and for each hit tries record strides at which other joints line up in skeleton order.

    python -I tools/find_final_pose.py [lo hi]      (guest range, default 0x1000000000 0x1080000000)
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
spec = importlib.util.spec_from_file_location("oot_pose", HERE / "oot_pose.py")
P = importlib.util.module_from_spec(spec)
spec.loader.exec_module(P)
NAMES = [j["name"] for j in P.SKELETON]
PROBE = [NAMES.index(n) for n in ("Head", "Spine_2", "Arm_2_L", "Leg_2_R", "Wrist_R", "Ankle_L")]
HEAD = PROBE[0]
TOL = 0.006  # metres; the idle pose drifts a few mm between our read and the sweep


def frames(c):
    rec = P.read_records(c, P.find_pose(c, log=lambda m: None) or 0x105153F460)
    W = P.compose(P.local_matrices(rec, transpose=True))
    st = c.call("status")
    g = st.get("game") or {}
    pos = np.array(g.get("pos") or [0, 0, 0], dtype=float)
    f = math.radians(float(g.get("facing") or 0.0))
    Ry = np.array([[math.cos(f), 0, math.sin(f)], [0, 1, 0], [-math.sin(f), 0, math.cos(f)]])
    model = W[:, :3, 3]
    world = model @ Ry.T + pos
    return {"model": model, "world": world}, pos, math.degrees(f)


def hits_in(fl: np.ndarray, p: np.ndarray) -> np.ndarray:
    n = len(fl) - 2
    ok = np.abs(fl[:n] - p[0]) < TOL
    ok &= np.abs(fl[1:n + 1] - p[1]) < TOL
    ok &= np.abs(fl[2:n + 2] - p[2]) < TOL
    return np.nonzero(ok)[0]


def main():
    lo = int(sys.argv[1], 0) if len(sys.argv) > 2 else 0x1000000000
    hi = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x1080000000
    c = P.control()
    sp, pos, facing = frames(c)
    print(f"Link at {np.round(pos, 3)} facing {facing:.1f}; head model {np.round(sp['model'][HEAD], 3)} "
          f"world {np.round(sp['world'][HEAD], 3)}")
    mib = 1 << 20
    t0 = time.perf_counter()
    found = []
    unreadable = 0
    for base in range(lo, hi, mib):
        r = c.call("mem_read", addr=base, size=mib, format="base64")
        if not r.get("ok"):
            unreadable += 1
            continue
        fl = np.frombuffer(base64.b64decode(r["data"]), dtype="<f4")
        with np.errstate(all="ignore"):
            for space, pts in sp.items():
                for i in hits_in(fl, pts[HEAD]):
                    a = base + 4 * int(i)
                    # which strides put the other probe joints where skeleton order says?
                    good = []
                    for stride in range(16, 257, 4):
                        score = 0
                        for j in PROBE[1:]:
                            k = int(i) + (j - HEAD) * stride // 4
                            if 0 <= k and k + 3 <= len(fl) and np.abs(fl[k:k + 3] - pts[j]).max() < TOL * 2:
                                score += 1
                        if score >= 3:
                            good.append((stride, score))
                    found.append({"addr": hex(a), "space": space, "strides": good})
        if (base - lo) % (64 * mib) == 0:
            print(f"  {base:#x} ... {len(found)} hits, {time.perf_counter() - t0:.0f} s", flush=True)
    print(f"swept {(hi - lo) // mib} MiB in {time.perf_counter() - t0:.0f} s ({unreadable} unreadable); {len(found)} head hits")
    for h in found:
        if h["strides"]:
            print("  ARRAY?", h)
    loose = [h for h in found if not h["strides"]]
    print(f"  {len(loose)} hits without a matching stride, first: {[(h['addr'], h['space']) for h in loose[:12]]}")
    out = HERE.parent / "work" / "scan" / "final_pose_hits.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(found, indent=1))


if __name__ == "__main__":
    main()
