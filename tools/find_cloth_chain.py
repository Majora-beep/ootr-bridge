"""Find OoT's cloth-physics output by shape (read-only, control bridge).

The pose array we stream holds the cloth bones at rest; OoT simulates them later. However the cap swings, the
distances between its chain joints stay the same (Ph_Cap_1..7: 0.100, 0.090, 0.080, 0.080, 0.080, 0.080 m). This sweeps
guest memory for 7 points, evenly strided, whose successive distances have exactly those ratios (unit-free) - as
plain Vec3 runs or as the translation of 3x4 / 4x4 matrices.

    python -I tools/find_cloth_chain.py [lo hi]
"""
from __future__ import annotations

import base64
import importlib.util
import json
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("op", HERE / "oot_pose.py")
P = importlib.util.module_from_spec(spec)
spec.loader.exec_module(P)
NAMES = [j["name"] for j in P.SKELETON]
CHAIN = [NAMES.index(f"Ph_Cap_{k}") for k in range(1, 8)]
SEG = np.array([P.BIND_LEN[j] for j in CHAIN[1:]])  # metres
RATIO = SEG / SEG[0]
TOL = 0.03

# (name, stride in floats, offsets of x, y, z within a record)
LAYOUTS = [(f"vec3/{s * 4}", s, (0, 1, 2)) for s in (3, 4, 8, 12, 16, 24, 28, 32)]
LAYOUTS += [("m34rows/48", 12, (3, 7, 11)), ("m44rows/64", 16, (3, 7, 11)), ("m44cols/64", 16, (12, 13, 14)),
            ("pose96/96", 24, (12, 13, 14)), ("m34rows/64pad", 16, (3, 7, 11))]


def scan_chunk(fl: np.ndarray):
    """Float offsets in fl where 7 strided points have the cap chain's spacing ratios, per layout."""
    out = []
    n = len(fl)
    if n < 256:
        return out
    with np.errstate(all="ignore"):
        f = np.where(np.isfinite(fl) & (np.abs(fl) < 1e5), fl, np.float32(np.nan)).astype(np.float32)
    if np.count_nonzero(np.nan_to_num(f)) < 64:  # empty or not float data
        return out
    for name, s, (ox, oy, oz) in LAYOUTS:
        top = n - 7 * s - max(ox, oy, oz) - 1
        if top <= 0:
            continue

        def seg2(k, lo=0, hi=top):  # squared distance between point k and k+1, for record starts lo..hi
            a, b = lo + k * s, lo + (k + 1) * s
            dx = f[b + ox:hi + (k + 1) * s + ox] - f[a + ox:hi + k * s + ox]
            dy = f[b + oy:hi + (k + 1) * s + oy] - f[a + oy:hi + k * s + oy]
            dz = f[b + oz:hi + (k + 1) * s + oz] - f[a + oz:hi + k * s + oz]
            return dx * dx + dy * dy + dz * dz

        with np.errstate(all="ignore"):
            d1 = seg2(0)
            d2 = seg2(1)
            r = d2 / d1
            keep = (d1 > 1e-6) & (d1 < 1e8) & (np.abs(r - RATIO[1] ** 2) < 2 * TOL * RATIO[1] ** 2)
        idx = np.nonzero(keep)[0]
        if len(idx) == 0:
            continue
        with np.errstate(all="ignore"):
            P = np.stack([np.stack([f[idx + k * s + ox], f[idx + k * s + oy], f[idx + k * s + oz]], 1) for k in range(7)], 1)
            d = np.linalg.norm(np.diff(P.astype(np.float64), axis=1), axis=2)
            ok = np.isfinite(d).all(1) & (d[:, 0] > 0) & (np.abs(d / d[:, :1] - RATIO[None, :]) < TOL).all(1)
        for j in np.nonzero(ok)[0]:
            out.append((name, int(idx[j]), float(d[j, 0])))
    return out


def main():
    lo = int(sys.argv[1], 0) if len(sys.argv) > 2 else 0x1000000000
    hi = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x1080000000
    print("cap segment lengths (m):", np.round(SEG, 4))
    c = P.control()
    mib = 1 << 20
    step = mib - 4096
    t0 = time.perf_counter()
    hits = []
    for base in range(lo, hi, step):
        r = c.call("mem_read", addr=base, size=mib, format="base64")
        if not r.get("ok"):
            continue
        fl = np.frombuffer(base64.b64decode(r["data"]), dtype="<f4")
        for name, i, d0 in scan_chunk(fl):
            a = base + 4 * i
            if not any(h["addr"] == hex(a) for h in hits[-50:]):
                hits.append({"addr": hex(a), "layout": name, "first_seg": round(d0, 5)})
        if (base - lo) // step % 256 == 0:
            print(f"  {base:#x} ... {len(hits)} hits, {time.perf_counter() - t0:.0f} s", flush=True)
    print(f"done in {time.perf_counter() - t0:.0f} s: {len(hits)} hits")
    for h in hits[:60]:
        print(" ", h)
    out = HERE.parent / "work" / "scan" / "cloth_chain_hits.json"
    out.write_text(json.dumps(hits, indent=1))


if __name__ == "__main__":
    main()
