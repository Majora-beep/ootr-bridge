"""Find OoT GameData enum flags in guest memory by value (enum values are stored as murmur3 hashes of their names).

Snapshot: every 4-byte-aligned u32 equal to murmur3(--now) in the given range. Then switch the item on Link's RT slot
through OoT's own item screen (--move, a pad direction from the current item to the other one) and keep the
addresses that now hold murmur3(--then). Repeats back and forth to be sure.

    python -I tools/oot_enum_find.py --now Bow --then Hammer --move Right --back Left
"""
from __future__ import annotations

import argparse
import base64
import json
import struct
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from longshot_control import Control  # noqa: E402

M = 0x100000


def mm3(key: bytes, seed: int = 0) -> int:
    c1, c2 = 0xCC9E2D51, 0x1B873593
    h, n = seed, len(key)
    for i in range(0, n - n % 4, 4):
        k = struct.unpack_from("<I", key, i)[0]
        k = (k * c1) & 0xFFFFFFFF
        k = ((k << 15) | (k >> 17)) & 0xFFFFFFFF
        k = (k * c2) & 0xFFFFFFFF
        h ^= k
        h = ((h << 13) | (h >> 19)) & 0xFFFFFFFF
        h = (h * 5 + 0xE6546B64) & 0xFFFFFFFF
    tail, k = key[n - n % 4:], 0
    for i, b in enumerate(tail):
        k |= b << (8 * i)
    if tail:
        k = (k * c1) & 0xFFFFFFFF
        k = ((k << 15) | (k >> 17)) & 0xFFFFFFFF
        k = (k * c2) & 0xFFFFFFFF
        h ^= k
    h ^= n
    h ^= h >> 16
    h = (h * 0x85EBCA6B) & 0xFFFFFFFF
    h ^= h >> 13
    h = (h * 0xC2B2AE35) & 0xFFFFFFFF
    h ^= h >> 16
    return h


def find_all(c: Control, lo: int, hi: int, value: int) -> list[int]:
    out = []
    for a in range(lo, hi, M):
        r = c.call("mem_read", addr=a, size=M, format="base64")
        if not r.get("ok"):
            continue
        arr = np.frombuffer(base64.b64decode(r["data"]), "<u4")
        out += [a + 4 * int(i) for i in np.nonzero(arr == value)[0]]
    return out


def values_at(c: Control, addrs: list[int]) -> dict[int, int]:
    out = {}
    for a in addrs:
        r = c.call("mem_read", addr=a, size=4, format="base64")
        if r.get("ok"):
            out[a] = struct.unpack("<I", base64.b64decode(r["data"]))[0]
    return out


def switch(c: Control, direction: str) -> None:
    for b, w in (("Plus", 1.2), (direction, 0.6), ("A", 0.6), ("B", 1.2)):
        c.call("press", buttons=[b], frames=4)
        time.sleep(w)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--now", default="Bow")
    ap.add_argument("--then", default="Hammer")
    ap.add_argument("--move", default="Right")
    ap.add_argument("--back", default="Left")
    ap.add_argument("--lo", type=lambda s: int(s, 0), default=0x1000000000)
    ap.add_argument("--hi", type=lambda s: int(s, 0), default=0x10C0000000)
    a = ap.parse_args()
    hn, ht = mm3(a.now.encode()), mm3(a.then.encode())
    c = Control()
    t = time.perf_counter()
    cands = find_all(c, a.lo, a.hi, hn)
    print(f"{len(cands)} addresses hold murmur3({a.now})={hn:#x} ({time.perf_counter() - t:.0f} s)", flush=True)
    for rnd in range(2):
        switch(c, a.move)
        v = values_at(c, cands)
        cands = [x for x in cands if v.get(x) == ht]
        print(f"after -> {a.then}: {len(cands)}", flush=True)
        switch(c, a.back)
        v = values_at(c, cands)
        cands = [x for x in cands if v.get(x) == hn]
        print(f"after -> {a.now}: {len(cands)}", flush=True)
    out = HERE.parent / "work" / "items" / "enum_find.json"
    out.write_text(json.dumps([hex(x) for x in cands]))
    print([hex(x) for x in cands])


if __name__ == "__main__":
    main()
