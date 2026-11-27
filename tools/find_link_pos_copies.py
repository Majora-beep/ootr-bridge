"""Find every copy of Link's position (x, y, z float triple) in Longshot's memory, read-only.

Step one towards an instant teleport (user, 2026-11-23: "when i said teleport i meant actually teleport, not use a
transition"): the game keeps Link's position in several places (actor transform, physics body, camera target, copies
for rendering). This lists them all; a later write test (needs HOS_CONTROL_MEM=rw) finds the one the game obeys.

    python -I tools/find_link_pos_copies.py            # Link's position from Longshot's status, then a full scan
"""
from __future__ import annotations

import importlib.util
import json
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent


def load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / f"{name}.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    LC, LS = load("longshot_control"), load("longshot_scan")
    c = LC.Control()
    g = c.call("status").get("game") or {}
    x, y, z = (float(v) for v in g["pos"])
    print(f"Link (status): ({x:.3f}, {y:.3f}, {z:.3f}) map {g.get('map')} event {g.get('event')}")
    found = LS.find_pid()
    assert found, "longshot.exe not found"
    pr = LS.Proc(found[0])
    tol = 0.02
    hits = []
    t0 = time.perf_counter()
    scanned = 0
    for base, size, _prot, _typ in pr.regions(writable_only=True, include_image=False):
        step = 64 << 20
        for off in range(0, size, step):
            n = min(step, size - off)
            a = pr.read_np(base + off, n)
            if a is None or len(a) < 3:
                continue
            scanned += n
            # float32 view at every 4-byte alignment
            m = np.abs(a[:-2] - x) < tol
            idx = np.nonzero(m)[0]
            if len(idx):
                ok = idx[(np.abs(a[idx + 1] - y) < 0.6) & (np.abs(a[idx + 2] - z) < tol)]
                for i in ok:
                    hits.append(base + off + int(i) * 4)
    print(f"scanned {scanned / 2**30:.1f} GiB in {time.perf_counter() - t0:.1f} s: {len(hits)} copies")
    rows = []
    for h in hits:
        v = pr.read_np(h - 16, 48)
        rows.append({"host": hex(h), "around": [round(float(q), 3) for q in v] if v is not None else None})
        print(hex(h), " ".join(f"{float(q):9.3f}" for q in v) if v is not None else "?")
    out = HERE.parent / "work" / "bridge" / "link_pos_copies.json"
    out.write_text(json.dumps({"link": [x, y, z], "hits": rows}, indent=1))
    print("->", out)


if __name__ == "__main__":
    main()
