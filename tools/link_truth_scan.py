"""Find the copy of Link's position the game restores him from (read-mostly; one body write to set up).

2026-11-23: writing Link's physics bodies (and centre-of-mass copies) changes the status for a while, then he
snaps back to his true spot when the body wakes. So right after such a write, while status shows the fake spot,
the authoritative copy is one that still holds the TRUE position. This writes the bodies once (+2 m in x), then scans
for copies still at the true x/z (feet .. +2.5 m), and for copies that already followed the fake value.

    python -I tools/link_truth_scan.py
"""
from __future__ import annotations

import collections
import importlib.util
import json
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("lt", HERE / "link_teleport.py")
LT = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LT)


def scan(pr, x, y, z):
    out = []
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base < LT.GUEST_HOST_BASE:
            continue
        for off in range(0, size, 64 << 20):
            n = min(64 << 20, size - off)
            a = pr.read_np(base + off, n)
            if a is None or len(a) < 16:
                continue
            with np.errstate(invalid="ignore"):
                idx = np.nonzero(np.abs(a[:-8] - x) < 0.005)[0]
                for kind, s in (("vec", 1), ("matrix", 4)):
                    dy = a[idx + s] - y
                    ok = idx[(dy > -0.6) & (dy < 2.5) & (np.abs(a[idx + 2 * s] - z) < 0.005)]
                    for i in ok:
                        i = int(i)
                        ctx = [round(float(v), 4) for v in a[max(0, i - 4):i + 12]]
                        out.append({"kind": kind, "guest": base + off + i * 4 - LT.GUEST_HOST_BASE,
                                    "dy": round(float(a[i + s] - y), 3), "ctx": ctx})
    return out


def particle(r):
    c = r["ctx"]
    return any(abs(c[k] - 0.3) < 1e-3 and abs(c[k + 1] - 0.0026) < 2e-4 for k in range(len(c) - 1)) or \
        any(abs(c[k] - 1.4681) < 1e-3 for k in range(len(c)))


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    c = LT.LC.Control()
    LS = LT.load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])
    g, (x, y, z) = LT.status(c)
    if g.get("event") or g.get("loading"):
        print("event/loading: stand Link still first")
        return
    # exact true position from a body (status rounds to 2 decimals)
    bodies = LT.find_bodies((x, y, z))
    bx, by, bz = LT.read_f(c, bodies[0], 3)
    print(f"true position (body): ({bx:.4f}, {by:.4f}, {bz:.4f}); bodies {[hex(b) for b in bodies]}")
    fake = bx + 2.0
    for b in bodies:
        LT.write_f(c, b, fake)
    time.sleep(0.4)
    print("status now:", LT.status(c)[1], "(expect the fake x", round(fake, 2), ")")
    t0 = time.perf_counter()
    truth = [r for r in scan(pr, bx, by, bz) if not particle(r)]
    follow = [r for r in scan(pr, fake, by, bz) if not particle(r)]
    print(f"scanned in {time.perf_counter() - t0:.1f} s; status after scan: {LT.status(c)[1]}")
    print(f"{len(truth)} copies still hold the TRUE position (candidates), {len(follow)} followed the fake one")
    by_dy = collections.defaultdict(list)
    for r in truth:
        by_dy[(r["kind"], r["dy"])].append(r)
    for (kind, dy), rs in sorted(by_dy.items(), key=lambda kv: (abs(kv[0][1]), kv[0][0])):
        print(f"  {kind:6s} +{dy:5.2f} m: {len(rs):3d}  e.g. {hex(rs[0]['guest'])} {rs[0]['ctx']}")
    out = HERE.parent / "work" / "bridge" / "link_truth_scan.json"
    out.write_text(json.dumps({"true": [bx, by, bz], "fake_x": fake, "bodies": bodies, "truth": truth,
                               "follow": follow}, indent=1))
    print("->", out)


if __name__ == "__main__":
    main()
