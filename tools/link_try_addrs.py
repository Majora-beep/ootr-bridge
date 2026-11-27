"""Nudge specific copies of Link's position while he runs: does writing x += 10 at a guest address move him?

    python -I tools/link_try_addrs.py 0x1052a89e64 0x1052a89ff0 [...]
Each address gets one 4-byte write (its x); Link's physics body is watched for a second.
"""
from __future__ import annotations

import importlib.util
import struct
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("lt", HERE / "link_teleport.py")
LT = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LT)
GHB = LT.GUEST_HOST_BASE


def main():
    c = LT.LC.Control()
    LS = LT.load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])
    body = 0x10686bfb00
    for a in sys.argv[1:]:
        g = int(a, 0)
        cur = pr.read_np(GHB + g, 12)
        b0 = pr.read_np(GHB + body, 12)
        print(f"{g:#x}: holds {[round(float(v), 2) for v in cur]}, body {[round(float(v), 2) for v in b0]}")
        if abs(float(cur[0]) - float(b0[0])) > 2 or abs(float(cur[2]) - float(b0[2])) > 2:
            print("   not Link's position any more; skipped")
            continue
        c.call("mem_write", addr=g, hex=struct.pack("<f", float(cur[0]) + 10.0).hex())
        xs = []
        t = time.perf_counter()
        while time.perf_counter() - t < 1.0:
            xs.append(float(pr.read_np(GHB + body, 4)[0]) - float(b0[0]))
            time.sleep(0.05)
        moved = sum(abs(d) > 7 for d in xs[-8:]) >= 7
        print(f"   body dx {[round(d, 1) for d in xs[::4]]} -> {'MOVED HIM' if moved else 'no'}")
        if moved:
            break


if __name__ == "__main__":
    main()
