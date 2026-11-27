"""Find the copy of Link's position the game obeys, while he RUNS (one 4-byte write per try).

2026-11-23: every earlier write test ran with Link standing still. His physics body sleeps then, so writes looked
like they stuck and later snapped back. The watchpoint trace (watch_writes.py) showed the body is rebuilt every frame
from a centre-of-mass value (+0.84 m) passed through the physics thread's stack. So the source is a heap copy
upstream. With Link running the body is awake: writing the right copy makes him jump at once, a wrong copy does
nothing.

This waits until Link is moving, scans for copies of his position (centre of mass +0.84 m first, then feet height,
plain xyz or a 16-byte-stride matrix column), and tries them one at a time: x += 10 m with a single write, then
watches his physics body for a second. It stops at the first copy that moves him and stays moved.

    python -I tools/link_teleport_live.py
Output: work/bridge/link_teleport_live.json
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
NUDGE = 10.0
MAX_TRIES = 300


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    c = LT.LC.Control()
    LS = LT.load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])
    out = HERE.parent / "work" / "bridge" / "link_teleport_live.json"

    def body_xyz(b):
        a = pr.read_np(GHB + b, 12)
        return None if a is None else tuple(float(v) for v in a)

    def moving(secs=0.6):
        p0 = LT.status(c)[1]
        time.sleep(secs)
        p1 = LT.status(c)[1]
        return np.hypot(p1[0] - p0[0], p1[2] - p0[2]) / secs > 2.0

    print("waiting for Link to run ...", flush=True)
    t0 = time.perf_counter()
    while not moving():
        if time.perf_counter() - t0 > 120:
            print("Link never started moving; stopping")
            return
    p = LT.status(c)[1]
    known = [int(a, 0) for a in sys.argv[1:]] or [0x10686bfb00, 0x10686bfc80]
    bodies = []
    for b in known:   # the bodies found this session; check they still follow Link (w = 0.1, within 3 m)
        v = pr.read_np(GHB + b, 16)
        if v is not None and abs(float(v[3]) - 0.1) < 1e-4 and np.hypot(v[0] - p[0], v[2] - p[2]) < 3.0:
            bodies.append(b)
    if not bodies:
        bodies = LT.find_bodies(p) or []
    print("bodies:", [hex(b) for b in bodies], flush=True)
    if not bodies:
        print("no body found")
        return
    ref = bodies[0]
    # candidates: scan each region against the body's position read just before that region (Link moves meanwhile)
    cands = []
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base < GHB:
            continue
        for off in range(0, size, 64 << 20):
            n = min(64 << 20, size - off)
            bx, by, bz = body_xyz(ref)
            a = pr.read_np(base + off, n)
            if a is None or len(a) < 12:
                continue
            with np.errstate(invalid="ignore"):
                idx = np.nonzero(np.abs(a[:-8] - bx) < 0.3)[0]
                for kind, s in (("vec", 1), ("matrix", 4)):
                    dy = a[idx + s] - by
                    ok = idx[(np.abs(a[idx + 2 * s] - bz) < 0.3) & (((np.abs(dy - 0.84) < 0.02)) | (np.abs(dy) < 0.02))]
                    for i in ok:
                        i = int(i)
                        g = base + off + i * 4 - GHB
                        if g in bodies or any(abs(g - b) < 0x40 for b in bodies):
                            continue
                        com = abs(float(a[i + s] - by) - 0.84) < 0.02
                        cands.append({"kind": kind, "guest": g, "com": com})
    # 2026-11-23 disassembly: Link's physics state is fed each frame from a 3x4 matrix (translation in lane 3 of
    # each row), so matrices go first; runs of evenly spaced copies (trail / history buffers) are dropped
    by_kind = {}
    for cd in cands:
        by_kind.setdefault(cd["kind"], []).append(cd["guest"])
    def in_run(cd):
        gs = sorted(by_kind[cd["kind"]])
        i = gs.index(cd["guest"])
        steps = [gs[k + 1] - gs[k] for k in range(max(0, i - 3), min(len(gs) - 1, i + 3))]
        return len(steps) >= 4 and len(set(steps)) == 1
    cands = [cd for cd in cands if not in_run(cd)]
    cands.sort(key=lambda cd: (cd["kind"] != "matrix", not cd["com"]))
    print(f"{len(cands)} candidates ({sum(cd['com'] for cd in cands)} centre-of-mass); testing up to {MAX_TRIES}",
          flush=True)
    tried = []
    found = None
    for cd in cands[:MAX_TRIES]:
        g, step = cd["guest"], (16 if cd["kind"] == "matrix" else 4)
        st = c.call("status").get("game") or {}
        if st.get("event") or st.get("loading"):
            print("event/loading: waiting", flush=True)
            time.sleep(2)
            continue
        if not moving(0.3):
            print("Link stopped; waiting for him to run again", flush=True)
            while not moving():
                time.sleep(0.2)
        cur = pr.read_np(GHB + g, 4 * 2 * step + 4)
        bx0, _, bz0 = body_xyz(ref)
        if cur is None or abs(float(cur[0]) - bx0) > 0.6 or abs(float(cur[2 * step // 4]) - bz0) > 0.6:
            tried.append({**cd, "result": "no longer Link's"})
            continue
        target = float(cur[0]) + NUDGE
        c.call("mem_write", addr=g, hex=struct.pack("<f", target).hex())
        xs = []
        t1 = time.perf_counter()
        while time.perf_counter() - t1 < 1.0:
            xs.append(body_xyz(ref)[0] - bx0)
            time.sleep(0.05)
        jumped = sum(abs(d) > NUDGE * 0.7 for d in xs[-8:]) >= 7
        tried.append({**cd, "result": "MOVED" if jumped else "no", "dx": [round(d, 2) for d in xs[::4]]})
        print(f"  {cd['kind']:6s} {'COM ' if cd['com'] else 'feet'} {g:#x}: body dx {[round(d, 1) for d in xs[::4]]}"
              f" -> {'MOVED HIM' if jumped else 'no'}", flush=True)
        if jumped:
            found = cd
            break
    out.write_text(json.dumps({"bodies": bodies, "found": found, "tried": tried}, indent=1))
    print("found:", found, "->", out)


if __name__ == "__main__":
    main()
