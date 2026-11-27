"""Find Link's physics controller and the transform-request objects that point at it (read-only).

2026-11-23 (warp catch): Link's physics controller holds his transform as a 3x4 row-major matrix at +0x80 and a copy
at +0xb0 (translation in lane 3 of each row), flags at +0x70. Transform requests (target matrix at +0, flags qword
at +0x100) point back at their controller at +0xf0. The player code sends such requests every frame; the warp is the
bit-6 kind. This finds the controller from Link's position, then every qword in guest memory equal to it, and shows
those whose owner looks like a request (offset 0xf0).

    python -I tools/find_link_requests.py
"""
from __future__ import annotations

import importlib.util
import struct
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("lt", HERE / "link_teleport.py")
LT = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LT)
GHB = LT.GUEST_HOST_BASE


def find_controllers(pr, x, y, z):
    """matrix at +0x80 and an identical one at +0xb0 with Link's translation"""
    out = []
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base < GHB:
            continue
        for off in range(0, size, 64 << 20):
            n = min(64 << 20, size - off)
            a = pr.read_np(base + off, n)
            if a is None or len(a) < 64:
                continue
            with np.errstate(invalid="ignore"):
                idx = np.nonzero(np.abs(a[:-40] - x) < 0.05)[0]
                ok = idx[(np.abs(a[idx + 4] - y) < 0.05) & (np.abs(a[idx + 8] - z) < 0.05)
                         & (np.abs(a[idx + 12] - x) < 0.05) & (np.abs(a[idx + 20] - z) < 0.05)]
            for i in ok:
                g = base + off + int(i) * 4 - GHB - 0x8c       # x is at +0x8c (row 0 lane 3 of the +0x80 matrix)
                out.append(g)
    return out


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    c = LT.LC.Control()
    LS = LT.load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])
    x, y, z = LT.status(c)[1]
    bodies = LT.find_bodies((x, y, z))
    if bodies:
        x, y, z = (float(v) for v in pr.read_np(GHB + bodies[0], 12))
    print(f"Link {x:.3f} {y:.3f} {z:.3f}; bodies {[hex(b) for b in bodies]}", flush=True)
    ctrls = find_controllers(pr, x, y, z)
    print("controller candidates:", [hex(g) for g in ctrls], flush=True)
    for ctrl in ctrls:
        refs = []
        for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
            if base < GHB:
                continue
            for off in range(0, size, 64 << 20):
                n = min(64 << 20, size - off)
                raw = pr.read(base + off, n)
                if not raw:
                    continue
                q = np.frombuffer(raw[: len(raw) // 8 * 8], "<u8")
                for i in np.nonzero(q == ctrl)[0]:
                    refs.append(base + off + int(i) * 8 - GHB)
        print(f"controller {ctrl:#x}: {len(refs)} pointers to it", flush=True)
        for r in refs:
            owner = r - 0xf0
            blob = pr.read(GHB + owner, 0x110)
            if not blob:
                continue
            m = struct.unpack_from("<12f", blob, 0)
            flags = struct.unpack_from("<Q", blob, 0x100)[0]
            tag = "REQUEST?" if all(abs(v) < 1e5 for v in m) else ""
            print(f"   ptr at {r:#x} (owner if +0xf0: {owner:#x}) matrix t=({m[3]:.2f},{m[7]:.2f},{m[11]:.2f}) "
                  f"flags {flags:#x} {tag}")


if __name__ == "__main__":
    main()
