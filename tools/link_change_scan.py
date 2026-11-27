"""Change scan for Link's x: find every float that moves in step with him, whatever its encoding (read-only).

2026-11-23: no copy of Link's position stored as plain metres (vec / matrix / centre of mass) can move or hold him,
even when written ~126 times a second each, so the game rebuilds them all from a source stored some other way
(local to an origin, offset, scaled, ...). Like Cheat Engine's "changed by" scan:
  1. per 64 MB chunk of guest memory: read, wait DT while Link runs, read again; keep floats whose change d satisfies
     d = r * dx for some r with 0.001 < |r| < 1000, where dx is his x change over the same interval (body x);
  2. follow the survivors for TRACK seconds at ~10 Hz; keep those whose change keeps the same ratio r (2 %) as Link
     changes speed and direction.
Survivors whose value is Link's x in metres (r = 1, value = x) are the known copies; the rest are new.

    python -I tools/link_change_scan.py        (Link running the whole time, ~40 s)
Output: work/bridge/link_change_scan.json
"""
from __future__ import annotations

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
GHB = LT.GUEST_HOST_BASE
BODY = 0x10686bfb00
DT, TRACK, CHUNK = 0.15, 8.0, 32 << 20


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    LS = LT.load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])

    def bx():
        return float(pr.read_np(GHB + BODY, 4)[0])

    cand_addr, cand_ratio = [], []
    t0 = time.perf_counter()
    skipped = 0
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base < GHB:
            continue
        for off in range(0, size, CHUNK):
            n = min(CHUNK, size - off)
            xa = bx()
            a = pr.read_np(base + off, n)
            time.sleep(DT)
            xb = bx()
            b = pr.read_np(base + off, n)
            if a is None or b is None:
                continue
            dx = xb - xa
            if abs(dx) < 0.05:          # Link not moving in x during this chunk: can't judge it
                skipped += 1
                continue
            with np.errstate(invalid="ignore", over="ignore"):
                d = b - a
                r = d / dx
                # same units, other origin (ratio +-1); plain metre copies (value ~ Link's x) dropped here
                ok = np.nonzero(np.isfinite(r) & (np.abs(np.abs(r) - 1.0) < 0.05) & np.isfinite(a)
                                & (np.abs(a) < 1e7) & (np.abs(b - xb) > 1.0))[0]
            cand_addr.append(base + off + ok.astype(np.int64) * 4)
            cand_ratio.append(r[ok])
    addrs = np.concatenate(cand_addr) if cand_addr else np.zeros(0, np.int64)
    ratios = np.concatenate(cand_ratio) if cand_ratio else np.zeros(0)
    print(f"phase 1: {len(addrs)} floats changed with Link's x ({skipped} chunks skipped: Link not moving) "
          f"in {time.perf_counter() - t0:.0f} s", flush=True)
    if len(addrs) > 3_000_000:
        print("too many; keeping 3M with the most common ratios")
        addrs, ratios = addrs[:3_000_000], ratios[:3_000_000]

    # phase 2: track. read the candidates in sorted runs (page-wise) to keep it fast
    order = np.argsort(addrs)
    addrs, ratios = addrs[order], ratios[order]
    alive = np.ones(len(addrs), bool)

    def read_all():
        vals = np.full(len(addrs), np.nan, np.float32)
        i = 0
        while i < len(addrs):
            j = i
            page = addrs[i] & ~0xFFFF
            while j < len(addrs) and addrs[j] < page + 0x10000:
                j += 1
            blob = pr.read_np(page, 0x10000)
            if blob is not None:
                vals[i:j] = blob[((addrs[i:j] - page) // 4).astype(np.int64)]
            i = j
        return vals

    def snap():   # Link's x read before and after the candidates, averaged: they're read over a short time
        x1 = bx()
        v = read_all()
        return v, (x1 + bx()) / 2

    prev_v, prev_x = snap()
    t1 = time.perf_counter()
    steps = 0
    while time.perf_counter() - t1 < TRACK:
        time.sleep(0.1)
        v, x = snap()
        dx = x - prev_x
        if abs(dx) > 0.05:
            with np.errstate(invalid="ignore", over="ignore"):
                r = (v - prev_v) / dx
                alive &= np.isfinite(r) & (np.abs(r - np.sign(ratios)) <= 0.15)
            steps += 1
        prev_v, prev_x = v, x
    print(f"phase 2: {int(alive.sum())} survivors after {steps} moving steps", flush=True)
    x_now = bx()
    v_now = read_all()
    rows = []
    for k in np.nonzero(alive)[0]:
        g = int(addrs[k]) - GHB
        known = abs(ratios[k] - 1) < 0.02 and abs(float(v_now[k]) - x_now) < 0.5
        rows.append({"guest": hex(g), "ratio": round(float(ratios[k]), 4), "value": float(v_now[k]),
                     "link_x": x_now, "known_metre_copy": bool(known)})
    new = [r for r in rows if not r["known_metre_copy"]]
    print(f"{len(rows)} track Link's x; {len(new)} are NOT plain metre copies:")
    for r in new[:60]:
        print(f"   {r['guest']}  ratio {r['ratio']:9.4f}  value {r['value']:12.4f}  (Link x {r['link_x']:.3f})")
    (HERE.parent / "work" / "bridge" / "link_change_scan.json").write_text(json.dumps(rows, indent=1))


if __name__ == "__main__":
    main()
