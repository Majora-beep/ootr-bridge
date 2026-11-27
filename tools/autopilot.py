"""Drive OoT's Link through Longshot's control bridge (stick input), and find / refill his life (hearts).

Calibrated 2026-11-23: stick forward moves Link along world angle = status camera angle, with angles measured as
atan2(dx, dz) (the 'facing' convention); stick right moves along camera - 90. So for a world direction theta with
rel = theta - camera: stick y = cos(rel), stick x = -sin(rel).

    python -I tools/autopilot.py goto X Z [speed]          walk/run Link to (X, Z); stops on events (void-outs)
    python -I tools/autopilot.py lifescan                  remember every place holding Link's current life
    python -I tools/autopilot.py lifefind                  after life changed: which of them followed it
    python -I tools/autopilot.py refill                    write max life into the address found by lifefind
Life files: work/bridge/life_scan.npy, work/bridge/life_addr.txt
"""
from __future__ import annotations

import importlib.util
import json
import math
import struct
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("lc", HERE / "longshot_control.py")
LC = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LC)
GHB = 0x100000000000
WORK = HERE.parent / "work" / "bridge"


def game(c):
    return c.call("status")["game"]


def goto(c, tx, tz, speed=1.0, timeout=120.0, log=print):
    """steer toward (tx, tz); returns ('arrived'|'event'|'timeout', trace) with the path sampled ~10 Hz"""
    trace = []
    t0 = time.perf_counter()
    while time.perf_counter() - t0 < timeout:
        g = game(c)
        x, y, z = g["pos"]
        trace.append((round(time.perf_counter() - t0, 2), x, y, z, g["event"], g["life"]))
        if g["event"]:
            c.call("release")
            return "event", trace
        d = math.hypot(tx - x, tz - z)
        if d < 1.5:
            c.call("release")
            return "arrived", trace
        theta = math.degrees(math.atan2(tx - x, tz - z))
        rel = math.radians(theta - g["camera"])
        c.call("stick", x=round(-math.sin(rel) * speed, 3), y=round(math.cos(rel) * speed, 3), frames=30)
        time.sleep(0.03)
    c.call("release")
    return "timeout", trace


def guest_regions(pr):
    for base, size, _p, _t in pr.regions(writable_only=True, include_image=False):
        if base >= GHB:
            yield base, size


def lifescan(c):
    spec2 = importlib.util.spec_from_file_location("ls", HERE / "longshot_scan.py")
    LS = importlib.util.module_from_spec(spec2)
    spec2.loader.exec_module(LS)
    pr = LS.Proc(LS.find_pid()[0])
    life = game(c)["life"]
    hits = []
    for base, size in guest_regions(pr):
        for off in range(0, size, 64 << 20):
            n = min(64 << 20, size - off)
            raw = pr.read(base + off, n)
            if not raw:
                continue
            u = np.frombuffer(raw[: len(raw) // 4 * 4], "<u4")
            hits.append(base + off + np.nonzero(u == life)[0].astype(np.int64) * 4)
    a = np.concatenate(hits)
    np.save(WORK / "life_scan.npy", a)
    print(f"life {life}: {len(a)} 32-bit places hold it")


def lifefind(c):
    spec2 = importlib.util.spec_from_file_location("ls", HERE / "longshot_scan.py")
    LS = importlib.util.module_from_spec(spec2)
    spec2.loader.exec_module(LS)
    pr = LS.Proc(LS.find_pid()[0])
    life = game(c)["life"]
    a = np.load(WORK / "life_scan.npy")
    keep = []
    for addr in a.tolist():
        raw = pr.read(addr, 4)
        if raw and struct.unpack("<I", raw)[0] == life:
            keep.append(addr)
    print(f"life now {life}: {len(keep)} places followed it: {[hex(k - GHB) for k in keep[:20]]}")
    if len(keep) <= 8:
        (WORK / "life_addr.txt").write_text(json.dumps([hex(k - GHB) for k in keep]))
    np.save(WORK / "life_scan.npy", np.array(keep, np.int64))


def refill(c):
    g = game(c)
    addrs = [int(a, 16) for a in json.loads((WORK / "life_addr.txt").read_text())]
    for a in addrs:
        c.call("mem_write", addr=a, hex=struct.pack("<I", g["max_life"]).hex())
    time.sleep(0.3)
    print("life", g["life"], "->", game(c)["life"], "/", g["max_life"])


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    c = LC.Control()
    what = sys.argv[1]
    if what == "goto":
        res, trace = goto(c, float(sys.argv[2]), float(sys.argv[3]),
                          float(sys.argv[4]) if len(sys.argv) > 4 else 1.0)
        print(res, "at", trace[-1])
        if res == "event":
            print("last path:", trace[-12:])
    elif what == "lifescan":
        lifescan(c)
    elif what == "lifefind":
        lifefind(c)
    elif what == "refill":
        refill(c)


if __name__ == "__main__":
    main()
