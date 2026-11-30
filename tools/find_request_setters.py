"""Static search of OoT's ARM64 code for functions that set the physics "apply transform" request bit (offline).

2026-11-23: the warp is a temporary request object: target 3x4 matrix at +0, flags qword at +0x100; the physics
update 0x804f5030 applies the matrix when bit 6 (0x40) is set. The physics code sets its own bits atomically:
    add x9, x20, #0x100 ; mov w8, #0x80 ; ldset x8, x8, [x9]
so the code that REQUESTS a warp likely does the same with #0x40. This finds every
    add xN, xR, #0x100  ...  mov wM, #0x40  ...  ldset/ldsetl/ldseta/ldsetal xM, x?, [xN]   (within a few instructions)
plus plain stores of a value OR'd with 0x40 to [x, #0x100], and lists the functions they're in.

    python -I tools/find_request_setters.py
"""
from __future__ import annotations

import bisect
import json
import os
from pathlib import Path

import numpy as np

SA = Path(os.environ.get("OOTR_LONGSHOT_SA") or SystemExit(
    "set OOTR_LONGSHOT_SA to Longshot's analysis image folder (<LongshotLauncher-data>\\work\\sa\\image)"))
FUNCS = json.loads((SA / "functions.json").read_text())
STARTS = sorted(int(k, 16) for k in FUNCS)
IMAGE = np.frombuffer((SA / "image.bin").read_bytes()[: (SA / "image.bin").stat().st_size // 4 * 4], "<u4")
BASE = 0x80000000
WIN = 6


def func_of(a):
    i = bisect.bisect_right(STARTS, a) - 1
    return STARTS[i]


def main():
    w = IMAGE
    rd = w & 0x1F
    rn = (w >> 5) & 0x1F
    # add xd, xn, #0x100 (64-bit, no shift): 0x91040000 | rn<<5 | rd
    add100 = np.nonzero((w & 0xFFFFFC00) == 0x91040000)[0]
    # movz w/x, #0x40 : 0x52800800 | rd (32-bit) or 0xD2800800 | rd (64-bit)
    mov40 = (w & 0x7FFFFFE0) == 0x52800800
    # ldset family 64-bit: size=11, 111000, A, R, 1, Rs, 0 011 00, Rn, Rt : mask 0xFF20FC00 == 0xF8203000
    ldset = (w & 0xFF20FC00) == 0xF8203000
    hits = []
    for i in add100:
        base_reg = int(rd[i])
        for j in range(i + 1, min(i + 1 + WIN, len(w))):
            if ldset[j] and int(rn[j]) == base_reg:
                rs = int((w[j] >> 16) & 0x1F)
                if any(mov40[k] and int(rd[k]) == rs for k in range(max(0, j - WIN), j)):
                    a = BASE + 4 * int(j)
                    hits.append((func_of(a), a))
                break
    funcs = {}
    for f, a in hits:
        funcs.setdefault(f, []).append(a)
    print(f"{len(hits)} 'set bit 6 at +0x100' sites in {len(funcs)} functions")
    for f, sites in sorted(funcs.items()):
        v = FUNCS[f"{f:x}"]
        size = v[0] if isinstance(v, list) else v
        print(f"  function {f:#x} (size {size}): sites {[hex(s) for s in sites]}")


if __name__ == "__main__":
    main()
