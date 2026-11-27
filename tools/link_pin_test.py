"""Small-step test of the hold-in-place idea: can Link's x be PINNED with many tiny corrections while he runs?

2026-11-23: every single 10 m write to a copy of Link's position was corrected within a frame. Hypothesis: the game
rejects big jumps. Holding Link in place (user's idea) only needs tiny corrections: Link moves ~0.1 m per frame.
For each group of copies this keeps writing x := X0 (his x when the window starts) as fast as the control bridge
allows, for WINDOW seconds, and compares how far his physics body's x wanders with how far it wanders in an equal
window without writes. A pin that works keeps x within a few centimetres while z keeps changing.

Groups come from work/bridge/link_teleport_live.json (copies tried by the live tester) plus the struct/controller
pairs found by the watchpoint trace.

    python -I tools/link_pin_test.py          (Link running)
"""
from __future__ import annotations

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
GHB = LT.GUEST_HOST_BASE
WINDOW = 1.5
BODIES = [0x10686bfb00, 0x10686bfc80]
TRACED = [0x105093bb7c, 0x105093be60, 0x10515188d8, 0x10515188e4, 0x1051518480, 0x1051518920, 0x1051518950,
          0x105151c930]


_next_id = [500000]


def batch_write(c, addrs, data_hex):
    """pipelined mem_writes: send them all, then read all the replies (2026-11-23: ~100,000 requests/s batched,
    ~176/s one at a time; the round trip, not the work, was the limit)"""
    first = _next_id[0]
    _next_id[0] += len(addrs)
    c.f.write(b"".join((json.dumps({"id": first + i, "cmd": "mem_write", "addr": a, "hex": data_hex}) + "\n").encode()
                       for i, a in enumerate(addrs)))
    got = 0
    while got < len(addrs):
        m = json.loads(c._read_line())
        if isinstance(m.get("id"), int) and m["id"] >= first:
            got += 1


def scan(pr):
    """foot-height matrix copies (x, y, z 16 bytes apart) and centre-of-mass vec copies (+0.84 m) of Link's position,
    each region compared with the body's position read just before it (Link moves meanwhile)"""
    mats, coms = [], []
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base < GHB:
            continue
        for off in range(0, size, 64 << 20):
            n = min(64 << 20, size - off)
            bx, by, bz = (float(v) for v in pr.read_np(GHB + BODIES[0], 12))
            a = pr.read_np(base + off, n)
            if a is None or len(a) < 12:
                continue
            with np.errstate(invalid="ignore"):
                idx = np.nonzero(np.abs(a[:-8] - bx) < 0.3)[0]
                m = idx[(np.abs(a[idx + 4] - by) < 0.02) & (np.abs(a[idx + 8] - bz) < 0.3)]
                v = idx[(np.abs(a[idx + 1] - by - 0.84) < 0.02) & (np.abs(a[idx + 2] - bz) < 0.3)]
            mats += [base + off + int(i) * 4 - GHB for i in m]
            coms += [base + off + int(i) * 4 - GHB for i in v]
    return mats, coms


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    c = LT.LC.Control()
    LS = LT.load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])
    mats, coms = scan(pr)
    groups = [("bodies", BODIES), ("traced struct+controller", TRACED), (f"all matrices ({len(mats)})", mats),
              (f"centre-of-mass vecs ({len(coms)})", coms), ("everything", BODIES + TRACED + mats + coms)]

    def bxz():
        a = pr.read_np(GHB + BODIES[0], 12)
        return float(a[0]), float(a[2])

    def window(addrs, pin):
        xs, zs = [], []
        x0 = bxz()[0]
        live = [a for a in addrs if abs(float(pr.read_np(GHB + a, 4)[0]) - x0) < 1.5] if pin else []
        data = struct.pack("<f", x0).hex()
        t = time.perf_counter()
        n = 0
        while time.perf_counter() - t < WINDOW:
            if live:   # one batch: send every write, then collect the replies (~100k requests/s vs ~176 one by one)
                batch_write(c, live, data)
                n += len(live)
            x, z = bxz()
            xs.append(x)
            zs.append(z)
            if not pin:
                time.sleep(0.01)
        return np.ptp(xs), np.ptp(zs), len(live), n / WINDOW

    print("Link running? body", bxz(), flush=True)
    results = []
    for label, addrs in groups:
        fx, fz, _, _ = window(addrs, pin=False)
        px, pz, nlive, rate = window(addrs, pin=True)
        ok = pz > 1.0 and px < 0.25 * max(fx, 0.5) and px < 0.5
        results.append({"group": label, "free_dx": fx, "free_dz": fz, "pinned_dx": px, "pinned_dz": pz,
                        "copies": nlive, "writes_per_s": rate, "works": bool(ok)})
        print(f"{label:32s} free: x range {fx:5.2f} z range {fz:5.2f} | pinned ({nlive} copies, {rate:5.0f} writes/s):"
              f" x range {px:5.2f} z range {pz:5.2f} -> {'PINS HIM' if ok else 'no'}", flush=True)
    (HERE.parent / "work" / "bridge" / "link_pin_test.json").write_text(json.dumps(results, indent=1, default=float))


if __name__ == "__main__":
    main()
