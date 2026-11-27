"""Find where OoT keeps the item on Link's item button (RT slot), by switching it through OoT's own item screen and
diffing guest memory (control pipe reads; the switching is ordinary pad input).

All 3 GiB of guest memory, in 256 MiB windows: snapshot with item A on the button, switch to item B, snapshot; bytes
that changed and are small (< 0x80 both times, plausible item ids or slot numbers) are kept, then re-checked after
switching back to A and to B again. Survivors: work/items/equip_diff.json.

Start with A on the button. Moves in OoT's item screen: --to-b (default Left: hammer -> bow), --to-a (Right).
    python -I tools/oot_equip_diff.py [--to-b Left] [--to-a Right]
"""
from __future__ import annotations

import argparse
import base64
import json
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from longshot_control import Control  # noqa: E402

LO, HI = 0x1000000000, 0x10C0000000
WINDOW = 0x10000000
M = 0x100000
OUT = HERE.parent / "work" / "items" / "equip_diff.json"


def read(c: Control, lo: int, size: int) -> np.ndarray:
    parts = []
    for a in range(lo, lo + size, M):
        r = c.call("mem_read", addr=a, size=M, format="base64")
        parts.append(np.frombuffer(base64.b64decode(r["data"]), np.uint8) if r.get("ok") else np.zeros(M, np.uint8))
    return np.concatenate(parts)


def read_bytes(c: Control, addrs: list[int]) -> list[int]:
    """Current byte at each address (grouped into 4 KiB reads)."""
    out = {}
    pages = sorted({a & ~0xFFF for a in addrs})
    for p in pages:
        r = c.call("mem_read", addr=p, size=0x1000, format="base64")
        if r.get("ok"):
            data = base64.b64decode(r["data"])
            for a in addrs:
                if a & ~0xFFF == p:
                    out[a] = data[a - p]
    return [out.get(a, -1) for a in addrs]


def press(c: Control, *buttons: str, wait: float = 0.6) -> None:
    for b in buttons:
        c.call("press", buttons=[b], frames=4)
        time.sleep(wait)


def switch(c: Control, direction: str) -> None:
    """Open the item screen, move one step, select (Switch A), close (Switch B)."""
    press(c, "Plus", wait=1.2)
    press(c, direction)
    press(c, "A")
    press(c, "B", wait=1.2)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--to-b", default="Left")
    ap.add_argument("--to-a", default="Right")
    args = ap.parse_args()
    c = Control()
    t0 = time.perf_counter()
    cands: list[tuple[int, int, int]] = []  # (addr, value with A, value with B)
    on_a = True
    for w in range(LO, HI, WINDOW):
        if not on_a:
            switch(c, args.to_a)
            on_a = True
        a = read(c, w, WINDOW)
        switch(c, args.to_b)
        on_a = False
        b = read(c, w, WINDOW)
        idx = np.nonzero((a != b) & (a < 0x80) & (b < 0x80))[0]
        cands += [(w + int(i), int(a[i]), int(b[i])) for i in idx]
        print(f"{w:#x}: {len(idx)} candidates ({time.perf_counter() - t0:.0f} s)", flush=True)
    for _ in range(2):  # back to A, then B: keep only bytes that follow every switch
        switch(c, args.to_a)
        now = read_bytes(c, [x[0] for x in cands])
        cands = [x for x, v in zip(cands, now) if v == x[1]]
        switch(c, args.to_b)
        now = read_bytes(c, [x[0] for x in cands])
        cands = [x for x, v in zip(cands, now) if v == x[2]]
        print(f"re-check: {len(cands)} left", flush=True)
    switch(c, args.to_a)  # leave A on the button, as it was
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps([{"addr": hex(x[0]), "a": x[1], "b": x[2]} for x in cands], indent=1))
    for x in cands[:120]:
        print(hex(x[0]), x[1], x[2])


if __name__ == "__main__":
    main()
