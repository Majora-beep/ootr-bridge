"""Find OoT Link's action state (attacks, shield, items) in Longshot's memory by recording and diffing.

Longshot (Switch 2 remake, closed static recomp, no symbols) reports no attack state through its control bridge
(status / oot / state events carry pos, facing, camera, life, rupees, prompt; no actions). This tool:
  record   finds Link's player object (the block holding several copies of his position, each followed by his facing
           vector), then reads +-64 KiB around it ~20 times a second while a scripted sequence plays: stand, slash,
           stand, spin attack, ... A beep and a printed line mark every step, so the player can watch OoT, not this
           window. Saves work/oot_state/<name>.npz (snapshots, times, phase labels, Link's pos/facing).
  analyze  ranks bytes / 16-bit / 32-bit values that hold one value while standing and change only in one kind of
           step (slash, spin, ...), and prints their values per step.

Read-only on the game (mem_read through the control bridge, HOS_CONTROL_MEM=ro is enough). Close Dusklight/Skyrim
first so the reader doesn't hold OoT's input (host flag kWantsPad) while you play.

    python -I tools/oot_state_probe.py record [name]
    python -I tools/oot_state_probe.py analyze [name]
"""
from __future__ import annotations

import base64
import importlib.util
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
OUT = HERE.parent / "work" / "oot_state"
SEARCH_CENTRE = 0x1007400000
SEARCH_SPAN = 64           # MiB each side
WINDOW = 64 * 1024         # bytes each side of the object anchor
RATE = 20.0                # snapshots per second

# (label, seconds, what to do). Labels starting with "idle" are the baseline.
SCRIPT = [
    ("idle", 5, "Stand still, sword sheathed."),
    ("slash", 8, "Slash with the sword (B), again and again."),
    ("idle2", 5, "Stand still."),
    ("spin", 9, "Spin attack: hold B to charge, release. Repeat."),
    ("idle3", 5, "Stand still."),
    ("jump", 9, "Jump attack: target (Z) and press A. Repeat."),
    ("idle4", 5, "Stand still."),
    ("stab", 8, "Stab: target (Z), hold forward, press B. Repeat."),
    ("idle5", 5, "Stand still."),
    ("shield", 8, "Hold the shield up (R)."),
    ("idle6", 5, "Stand still."),
    ("run", 8, "Run around (no attacks)."),
    ("idle7", 5, "Stand still. Done after this."),
]


def control():
    spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.Control()


def read(c, addr: int, size: int) -> bytes | None:
    r = c.call("mem_read", addr=addr, size=size, format="base64")
    return base64.b64decode(r["data"]) if r.get("ok") else None


def find_player(c) -> tuple[int, list[int]]:
    """Anchor = the densest cluster of position copies that are followed by Link's (cos f, 0, sin f) vector."""
    st = c.call("status")["game"]
    pos = np.array(st["pos"], np.float32)
    f = np.radians(float(st["facing"]))
    want = np.array([np.cos(f), 0.0, np.sin(f)], np.float32)
    hits = []
    mib = 1 << 20
    for k in [0] + [s * j for j in range(1, SEARCH_SPAN + 1) for s in (1, -1)]:
        base = SEARCH_CENTRE + k * mib
        data = read(c, base, mib)
        if data is None:
            continue
        a = np.frombuffer(data, dtype="<f4")
        with np.errstate(all="ignore"):
            m = (np.abs(a[:-6] - pos[0]) < 0.02) & (np.abs(a[1:-5] - pos[1]) < 0.02) & (np.abs(a[2:-4] - pos[2]) < 0.02)
            m &= (np.abs(a[3:-3] - want[0]) < 0.02) & (np.abs(a[4:-2]) < 0.02) & (np.abs(a[5:-1] - want[2]) < 0.02)
        hits += [base + int(i) * 4 for i in np.nonzero(m)[0]]
    if not hits:
        raise SystemExit("Link's player object not found (is a save loaded and Link standing in the field?)")
    hits.sort()
    best = max(hits, key=lambda h: sum(1 for x in hits if abs(x - h) < 0x20000))
    group = [x for x in hits if abs(x - best) < 0x20000]
    anchor = (min(group) + max(group)) // 2 & ~0xF
    return anchor, group


def beep(freq: int, ms: int):
    try:
        import winsound
        winsound.Beep(freq, ms)
    except Exception:
        print("\a", end="", flush=True)


def record(name: str):
    c = control()
    anchor, group = find_player(c)
    lo = anchor - WINDOW
    print(f"player object: {len(group)} position copies {', '.join(hex(g) for g in group)}; window {lo:#x}+{2 * WINDOW:#x}")
    total = sum(s for _, s, _ in SCRIPT)
    print(f"Script ({total} s). Switch to OoT now; a high beep starts each step, the steps are also printed here.")
    for i in range(5, 0, -1):
        print(f"  starting in {i}...", flush=True)
        time.sleep(1)
    snaps, times, labels, poses = [], [], [], []
    t0 = time.perf_counter()
    for label, secs, what in SCRIPT:
        print(f"[{time.perf_counter() - t0:5.1f}s] {label.upper():7s} {what}", flush=True)
        beep(1200 if not label.startswith("idle") else 700, 150)
        end = time.perf_counter() + secs
        while time.perf_counter() < end:
            t = time.perf_counter()
            data = read(c, lo, 2 * WINDOW)
            st = c.call("status").get("game", {})
            if data is not None:
                snaps.append(np.frombuffer(data, np.uint8))
                times.append(t - t0)
                labels.append(label)
                poses.append(list(st.get("pos", [0, 0, 0])) + [float(st.get("facing", 0))])
            time.sleep(max(0.0, 1.0 / RATE - (time.perf_counter() - t)))
    beep(500, 400)
    OUT.mkdir(parents=True, exist_ok=True)
    path = OUT / f"{name}.npz"
    np.savez_compressed(path, snaps=np.stack(snaps), times=np.array(times), labels=np.array(labels), base=lo,
                        group=np.array(group, dtype=np.uint64), poses=np.array(poses, np.float32))
    print(f"saved {len(snaps)} snapshots ({len(snaps) / max(times[-1], 1e-6):.1f}/s) to {path}")


def analyze(name: str, top: int = 12):
    d = np.load(OUT / f"{name}.npz")
    snaps, labels, base = d["snaps"], d["labels"], int(d["base"])
    kinds = [l for l, _, _ in SCRIPT if not l.startswith("idle")]
    idle = np.array([l.startswith("idle") for l in labels])
    print(f"{len(snaps)} snapshots, window {base:#x}+{snaps.shape[1]:#x}, steps: {', '.join(kinds)}")
    views = {"u8": snaps, "u16": snaps.view("<u2"), "u32": snaps.view("<u4")}
    for vname, v in views.items():
        step = v.dtype.itemsize
        # baseline: the value seen while standing (the median; only offsets where it holds in >= 97% of idle
        # frames count, so the median is that steady value)
        iv = v[idle]
        mode = np.median(iv, axis=0).astype(v.dtype)
        idle_ok = (iv == mode).mean(axis=0) >= 0.97
        print(f"\n== {vname}: {int(idle_ok.sum())} offsets steady while standing")
        for kind in kinds:
            sel = labels == kind
            other = ~idle & ~sel
            frac_k = (v[sel] != mode).mean(axis=0)
            frac_o = (v[other] != mode).mean(axis=0)
            score = np.where(idle_ok, frac_k - frac_o, -1.0)
            order = np.argsort(-score)[:top]
            print(f"-- {kind}: offsets that change in {kind} and not in the other steps")
            for o in order:
                if score[o] <= 0.05:
                    break
                vals_k = np.unique(v[sel][:, o])[:8]
                print(f"   {base + o * step:#x} (+{o * step:#06x}) idle={mode[o]:#x} in-{kind} {frac_k[o]:.0%} "
                      f"others {frac_o[o]:.0%} values {[hex(int(x)) for x in vals_k]}")


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("record", "analyze"):
        print(__doc__)
        return
    name = sys.argv[2] if len(sys.argv) > 2 else "session1"
    (record if sys.argv[1] == "record" else analyze)(name)


if __name__ == "__main__":
    main()
