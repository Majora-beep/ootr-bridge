"""Which copies of Link's position must be written for a teleport to stick? (Link standing still.)

2026-11-23: writing his two physics bodies alone moved him for one frame, then he snapped back; an earlier run that
had written ~90 copies one after another did stick. This writes every confirmed copy at once (must stick), then
bisects: keeps half, moves Link back and forth, and narrows to the copies that matter.

    python -I tools/link_teleport_bisect.py
"""
from __future__ import annotations

import importlib.util
import json
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("lt", HERE / "link_teleport.py")
LT = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LT)


def write_set(c, cands, x, y, z):
    for cd in cands:
        ax, ay, az = LT.axes(cd["kind"], cd["guest"])
        if cd["kind"] == "vec":
            c.call("mem_write", addr=ax, hex=struct.pack("<3f", x, y, z).hex())
        else:
            for a, v in ((ax, x), (ay, y), (az, z)):
                c.call("mem_write", addr=a, hex=struct.pack("<f", v).hex())


def sticks(c, target, secs=1.2):
    time.sleep(secs)
    p = LT.status(c)[1]
    return abs(p[0] - target[0]) < 0.6 and abs(p[2] - target[2]) < 0.6, p


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    c = LT.LC.Control()
    cands = LT.cmd_find(c)
    g, p0 = LT.status(c)
    home = (p0[0], 150.5, p0[2])
    away = (p0[0], 150.5, p0[2] - 10.0)
    log = []

    def trial(subset, label):
        # from wherever Link is, try to move him to `away`, then back home with the same subset
        write_set(c, subset, *away)
        ok1, q1 = sticks(c, away)
        write_set(c, subset, *home)
        ok2, q2 = sticks(c, home)
        ok = ok1 and ok2
        print(f"  {label}: {len(subset)} copies -> away {'ok' if ok1 else 'NO'} {q1}, home {'ok' if ok2 else 'NO'} {q2}")
        log.append({"label": label, "n": len(subset), "ok": ok, "guests": [hex(s["guest"]) for s in subset]})
        if not ok2:   # make sure Link ends at home before the next trial: write everything
            write_set(c, cands, *home)
            time.sleep(0.8)
        return ok

    if not trial(cands, "all"):
        print("writing every copy doesn't stick either; stopping")
        return
    need = list(cands)
    # greedy shrink: drop halves / single copies while it still sticks
    chunk = max(1, len(need) // 2)
    while chunk >= 1:
        i = 0
        changed = False
        while i < len(need):
            trial_set = need[:i] + need[i + chunk:]
            if trial_set and trial(trial_set, f"without {i}..{i + chunk - 1}"):
                need = trial_set
                changed = True
            else:
                i += chunk
        if chunk == 1 and not changed:
            break
        chunk = max(1, chunk // 2) if chunk > 1 else 1
        if chunk == 1 and not changed and len(need) <= 1:
            break
    print("minimal set:", [(n["kind"], hex(n["guest"])) for n in need])
    out = HERE.parent / "work" / "bridge" / "link_teleport_bisect.json"
    out.write_text(json.dumps({"need": need, "trials": log}, indent=1))
    print("->", out)


if __name__ == "__main__":
    main()
