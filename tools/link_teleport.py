"""Instant teleport for OoT's Link: find the copy of his position the game obeys, and write it.

User, 2026-11-23: "when i said teleport i meant actually teleport, not use a transition". Longshot's own teleport is
a scene change (walk-in event, follow pauses). This moves Link in one frame by writing his position through
Longshot's control bridge (mem_write; needs HOS_CONTROL_MEM=rw in longshot_env.txt).

    python -I tools/link_teleport.py find            # list position copies (matrix layout and plain xyz)
    python -I tools/link_teleport.py test            # stand Link still first: tries each candidate with a 3 m nudge
    python -I tools/link_teleport.py go X Z          # move Link to (X, floor, Z) with the copies that worked

Findings go to work/bridge/link_teleport.json ("works": the addresses to write, and how).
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
OUT = HERE.parent / "work" / "bridge" / "link_teleport.json"
GUEST_HOST_BASE = 0x100000000000   # host address of guest 0 (checked against mem_read in find)


def load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / f"{name}.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


LC = load("longshot_control")


def status(c):
    g = c.call("status").get("game") or {}
    return g, (tuple(float(v) for v in g["pos"]) if g.get("pos") else None)


def read_f(c, addr, n):
    r = c.call("mem_read", addr=addr, size=4 * n, format="hex")
    if not r.get("ok"):
        raise RuntimeError(f"mem_read {addr:#x}: {r}")
    return list(struct.unpack(f"<{n}f", bytes.fromhex(r["data"])))


def write_f(c, addr, value):
    r = c.call("mem_write", addr=addr, hex=struct.pack("<f", value).hex())
    if not r.get("ok"):
        raise RuntimeError(f"mem_write {addr:#x}: {json.dumps(r)}")
    return r


def axes(kind, addr):
    """guest addresses of x, y, z for a candidate"""
    step = 16 if kind == "matrix" else 4
    return addr, addr + step, addr + 2 * step


def cmd_find(c=None):
    c = c or LC.Control()
    LS = load("longshot_scan")
    g, (x, y, z) = status(c)
    print(f"Link ({x:.3f}, {y:.3f}, {z:.3f}) map {g.get('map')} event {g.get('event')}")
    pr = LS.Proc(LS.find_pid()[0])
    cands = []
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base < GUEST_HOST_BASE:
            continue
        for off in range(0, size, 64 << 20):
            n = min(64 << 20, size - off)
            a = pr.read_np(base + off, n)
            if a is None or len(a) < 12:
                continue
            with np.errstate(invalid="ignore"):
                idx = np.nonzero(np.abs(a[:-8] - x) < 0.02)[0]
                for kind, s in (("matrix", 4), ("vec", 1)):
                    ok = idx[(np.abs(a[idx + s] - y) < 0.6) & (np.abs(a[idx + 2 * s] - z) < 0.02)]
                    for i in ok:
                        i = int(i)
                        after = [float(v) for v in a[i + 3:i + 8]]
                        if kind == "vec" and [round(v, 3) for v in after] == [0.3, 0.003, 0.003, 0.02, 0.02]:
                            continue  # particle / grass buffers
                        cands.append({"kind": kind, "guest": base + off + i * 4 - GUEST_HOST_BASE})
    # check the mapping through Longshot itself, and drop copies that don't follow Link
    good = []
    for cd in cands:
        try:
            v = [read_f(c, a, 1)[0] for a in axes(cd["kind"], cd["guest"])]
        except RuntimeError as e:
            print("  unreadable through the bridge:", hex(cd["guest"]), e)
            continue
        if abs(v[0] - x) < 0.05 and abs(v[2] - z) < 0.05:
            cd["value"] = [round(q, 3) for q in v]
            good.append(cd)
    print(f"{len(cands)} copies in guest memory, {len(good)} confirmed through mem_read:")
    for cd in good:
        print(f"  {cd['kind']:6s} guest {cd['guest']:#x}  {cd['value']}")
    OUT.write_text(json.dumps({"link": [x, y, z], "candidates": good}, indent=1))
    return good


def cmd_test():
    c = LC.Control()
    good = cmd_find(c)
    if not good:
        print("nothing to test")
        return
    results = []
    for cd in good:
        g, p0 = status(c)
        if g.get("event") or g.get("loading"):
            print("event or loading: stopping the test")
            break
        ax, ay, az = axes(cd["kind"], cd["guest"])
        cur = read_f(c, ax, 1)[0]
        if abs(cur - p0[0]) > 0.5:
            print(f"  {cd['guest']:#x}: no longer Link's x ({cur:.2f} vs {p0[0]:.2f}); skipped")
            continue
        target = p0[0] + 3.0
        write_f(c, ax, target)
        seen = []
        t0 = time.perf_counter()
        while time.perf_counter() - t0 < 1.0:
            seen.append(status(c)[1][0])
            time.sleep(0.05)
        after = read_f(c, ax, 1)[0]
        moved = sum(abs(s - target) < 0.6 for s in seen[-5:]) >= 4
        r = {**cd, "status_x_after": round(seen[-1], 3), "copy_after": round(after, 3), "moved_link": moved}
        results.append(r)
        print(f"  {cd['kind']:6s} {cd['guest']:#x}: wrote x {target:.2f}; status x went "
              f"{p0[0]:.2f} -> {seen[-1]:.2f}; the copy now holds {after:.2f} -> "
              f"{'LINK MOVED' if moved else 'no effect (overwritten)'}")
        if moved:
            break
        time.sleep(0.3)
    works = [r for r in results if r["moved_link"]]
    OUT.write_text(json.dumps({"tested": results, "works": works}, indent=1))
    print("works:", [hex(w["guest"]) for w in works] or "none (next: write several copies at once / find the "
          "physics body)")


def find_bodies(pos, hint: int | None = None, log=print) -> list[int]:
    """Guest address of Link's physics body position (found 2026-11-23: writing it moves Link in one frame and he
    stays; status, the body's bounding box and everything else follow). Layout: a 3x4 rotation (three unit columns
    with w) at -0x30, then x, y, z, w = 0.1, then the bounding box (max x y z at +0x30, min x y at +0x40). Link has
    two such bodies side by side (+0x180 apart, different boxes); both are returned and both are written. Searched
    near `hint` first, then all guest memory. Read-only (ReadProcessMemory)."""
    LS = load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])
    x, y, z = pos

    def scan(lo, hi):
        hits = []
        for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
            if base + size <= lo or base >= hi:
                continue
            a0, a1 = max(base, lo), min(base + size, hi)
            for off in range(a0, a1, 64 << 20):
                n = min(64 << 20, a1 - off)
                a = pr.read_np(off, n)
                if a is None or len(a) < 32:
                    continue
                with np.errstate(invalid="ignore"):
                    idx = np.nonzero(np.abs(a[12:-4] - x) < 0.05)[0] + 12
                    ok = idx[(np.abs(a[idx + 1] - y) < 0.6) & (np.abs(a[idx + 2] - z) < 0.05)
                             & (np.abs(a[idx + 3] - 0.1) < 1e-4)]
                for i in ok:
                    i = int(i)
                    if i + 18 > len(a):
                        continue
                    cols = a[i - 12:i].reshape(3, 4)[:, :3]
                    mx, mn = a[i + 12:i + 15], a[i + 16:i + 18]   # bounding box: max x y z, then min x y
                    if (np.all(np.abs(np.linalg.norm(cols, axis=1) - 1.0) < 1e-3)
                            and np.all(mx >= np.array([x, y, z]) - 0.01) and np.all(mn <= np.array([x, y]) + 0.01)
                            and np.all(mx - np.array([x, y, z]) < 5.0)):
                        hits.append(off + i * 4 - GUEST_HOST_BASE)
        return hits

    t0 = time.perf_counter()
    hits = []
    if hint:
        h = GUEST_HOST_BASE + hint
        hits = scan(h - (512 << 20), h + (512 << 20))
    if not hits:
        hits = scan(GUEST_HOST_BASE, GUEST_HOST_BASE + (1 << 40))
    log(f"link body: {len(hits)} match(es) {[hex(h) for h in hits]} in {time.perf_counter() - t0:.1f} s")
    return hits


def snap(c, bodies: list[int], x: float, y: float, z: float) -> list[dict]:
    """move Link's physics bodies to (x, y, z), one write each"""
    data = struct.pack("<3f", x, y, z).hex()
    return [c.call("mem_write", addr=b, hex=data) for b in bodies]


def cmd_comtest(max_cands: int = 20, nudge: float = 2.0):
    """Careful test (after the 2026-11-23 crash from blanket writes): the centre-of-mass copies (+0.84 m above the
    feet, capsule centre) one at a time. Each try writes 3 floats: that copy's x, and both physics bodies' x, so body
    and motion agree. A screenshot is taken whenever Link's position sticks."""
    c = LC.Control()
    g, p = status(c)
    if g.get("event") or g.get("loading"):
        print("event or loading; stand Link still in the field first")
        return
    bodies = find_bodies(p)
    LS = load("longshot_scan")
    pr = LS.Proc(LS.find_pid()[0])
    x, y, z = p
    cands = []
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base < GUEST_HOST_BASE:
            continue
        for off in range(0, size, 64 << 20):
            n = min(64 << 20, size - off)
            a = pr.read_np(base + off, n)
            if a is None or len(a) < 8:
                continue
            with np.errstate(invalid="ignore"):
                idx = np.nonzero(np.abs(a[:-4] - x) < 0.02)[0]
                ok = idx[(np.abs(a[idx + 1] - (y + 0.84)) < 0.003) & (np.abs(a[idx + 2] - z) < 0.02)]
            cands += [base + off + int(i) * 4 - GUEST_HOST_BASE for i in ok]
    print(f"Link {p}; bodies {[hex(b) for b in bodies]}; {len(cands)} centre-of-mass copies "
          f"(testing up to {max_cands})")
    results = []
    for cand in cands[:max_cands]:
        g, p0 = status(c)
        if g.get("event") or g.get("loading"):
            print("event started; stopping")
            break
        cur = read_f(c, cand, 3)
        if abs(cur[0] - p0[0]) > 0.1 or abs(cur[2] - p0[2]) > 0.1:
            print(f"  {cand:#x}: no longer Link's ({[round(v, 2) for v in cur]}); skipped")
            continue
        tx = p0[0] + nudge
        for a in [cand] + list(bodies):
            write_f(c, a, tx)
        time.sleep(1.2)
        p1 = status(c)[1]
        moved = abs(p1[0] - tx) < 0.5
        shot = c.call("shot").get("path") if moved else None
        results.append({"guest": cand, "moved": moved, "status_after": p1, "shot": shot})
        print(f"  {cand:#x}: Link x {p0[0]:.2f} -> {p1[0]:.2f} -> {'STAYED MOVED' if moved else 'snapped back'}"
              + (f" (screenshot {shot})" if shot else ""))
        if moved:
            break
        time.sleep(0.3)
    data = json.loads(OUT.read_text()) if OUT.exists() else {}
    data["comtest"] = results
    data["bodies"] = bodies
    OUT.write_text(json.dumps(data, indent=1, default=str))


def cmd_go(x, z, floor=150.4):
    c = LC.Control()
    data = json.loads(OUT.read_text())
    works = data.get("works") or []
    if not works:
        print("no working copy recorded; run test first")
        return
    for w in works:
        ax, ay, az = axes(w["kind"], w["guest"])
        write_f(c, ax, float(x))
        write_f(c, ay, float(floor))
        write_f(c, az, float(z))
    time.sleep(0.3)
    print("Link now at", status(c)[1])


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    what = sys.argv[1] if len(sys.argv) > 1 else "find"
    if what == "find":
        cmd_find()
    elif what == "test":
        cmd_test()
    elif what == "go":
        cmd_go(float(sys.argv[2]), float(sys.argv[3]))
    elif what == "comtest":
        cmd_comtest()
    elif what == "body":
        c = LC.Control()
        print([hex(b) for b in find_bodies(status(c)[1])])
    else:
        print(__doc__)


if __name__ == "__main__":
    main()
