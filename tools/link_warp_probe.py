"""Probe: does shifting EVERY copy of Link's position (feet, centre of mass, body points, camera targets) by the same
horizontal offset in one burst move him for good? Then bisect by height group to find the copies that matter.

2026-11-23 findings so far: writing his physics bodies (feet height, w = 0.1) moves him for one frame, then he snaps
back; writing all 446 feet-height copies at once doesn't stick either. Candidates left: the centre-of-mass copies
(+0.84 m) and other points above the feet. Every copy is moved by (dx, dz) and keeps its own height.

    python -I tools/link_warp_probe.py [dz]          (default dz = -6 m; Link standing still)
"""
from __future__ import annotations

import collections
import importlib.util
import json
import struct
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("lt", HERE / "link_teleport.py")
LT = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LT)


def collect(pos):
    """all guest copies of Link's x, z with y between feet - 0.6 and feet + 2.5; contiguous (vec) or 16-byte stride
    (matrix column). Returns [(kind, guest addr of x, dy)]"""
    LS = LT.load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])
    x, y, z = pos
    out = []
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base < LT.GUEST_HOST_BASE:
            continue
        for off in range(0, size, 64 << 20):
            n = min(64 << 20, size - off)
            a = pr.read_np(base + off, n)
            if a is None or len(a) < 12:
                continue
            with np.errstate(invalid="ignore"):
                idx = np.nonzero(np.abs(a[:-8] - x) < 0.02)[0]
                for kind, s in (("vec", 1), ("matrix", 4)):
                    dy = a[idx + s] - y
                    ok = idx[(dy > -0.6) & (dy < 2.5) & (np.abs(a[idx + 2 * s] - z) < 0.02)]
                    for i in ok:
                        i = int(i)
                        out.append((kind, base + off + i * 4 - LT.GUEST_HOST_BASE, round(float(a[i + s] - y), 2)))
    return out


def shift(c, copies, x, z):
    for kind, g, _dy in copies:
        step = 16 if kind == "matrix" else 4
        c.call("mem_write", addr=g, hex=struct.pack("<f", x).hex())
        c.call("mem_write", addr=g + 2 * step, hex=struct.pack("<f", z).hex())


def shot(c, label):
    r = c.call("shot")
    print(f"  screenshot {label}: {r.get('path')}")
    return r.get("path")


def stuck(c, target, secs=1.5):
    time.sleep(secs)
    p = LT.status(c)[1]
    return abs(p[0] - target[0]) < 0.6 and abs(p[2] - target[1]) < 0.6, p


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    dz = float(sys.argv[1]) if len(sys.argv) > 1 else -6.0
    c = LT.LC.Control()
    p0 = LT.status(c)[1]
    copies = collect(p0)
    groups = collections.Counter(round(dy, 1) for _k, _g, dy in copies)
    print(f"Link {p0}; {len(copies)} copies; by height above the feet: {dict(sorted(groups.items()))}")
    shot(c, "before")
    t = (p0[0], p0[2] + dz)
    t0 = time.perf_counter()
    shift(c, copies, *t)
    print(f"  {len(copies)} copies shifted in {time.perf_counter() - t0:.2f} s")
    ok, p = stuck(c, t)
    shot(c, "after")
    print(f"shift all by dz {dz}: status {p} -> {'STUCK' if ok else 'snapped back'}")
    res = {"link": p0, "dz": dz, "n": len(copies), "groups": groups, "stuck_all": ok, "status_after": p}
    if ok:
        # bisect by height group: put him back home using only some groups
        home = (p0[0], p0[2])
        order = sorted(groups, key=lambda g: abs(g))
        for gsel in order:
            sub = [cp for cp in copies if round(cp[2], 1) == gsel]
            # re-collect at the current spot so addresses are current
            cur = LT.status(c)[1]
            fresh = [cp for cp in collect(cur) if round(cp[2], 1) == gsel]
            dest = home if abs(cur[2] - home[1]) > 1 else t
            shift(c, fresh, *dest)
            ok2, p2 = stuck(c, dest)
            print(f"  only the +{gsel} m group ({len(fresh)} copies): {'MOVES HIM' if ok2 else 'no'} -> {p2}")
            res.setdefault("groups_alone", {})[str(gsel)] = ok2
            if ok2:
                break
    out = HERE.parent / "work" / "bridge" / "link_warp_probe.json"
    out.write_text(json.dumps(res, indent=1, default=str))
    print("->", out)


if __name__ == "__main__":
    main()
