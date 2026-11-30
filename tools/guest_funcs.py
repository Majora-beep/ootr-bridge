"""Map OoT guest code addresses (ARM64, image at 0x80000000) to functions and disassemble them (read-only).

Uses Longshot own analysis: <LongshotLauncher-data>/work/sa/image/functions.json (env OOTR_LONGSHOT_SA) ({start hex: [size,
name]}) and image.bin (the guest image).

    python -I tools/guest_funcs.py 0x804f8798 0x804f5d2c ...     (return addresses: which function, and the call)
"""
from __future__ import annotations

import bisect
import json
import os
import struct
import sys
from pathlib import Path

import capstone

SA = Path(os.environ.get("OOTR_LONGSHOT_SA") or SystemExit(
    "set OOTR_LONGSHOT_SA to Longshot's analysis image folder (<LongshotLauncher-data>\\work\\sa\\image)"))
FUNCS = json.loads((SA / "functions.json").read_text())
STARTS = sorted(int(k, 16) for k in FUNCS)
IMAGE = (SA / "image.bin").read_bytes()
BASE = 0x80000000
MD = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)


def func_of(addr):
    i = bisect.bisect_right(STARTS, addr) - 1
    s = STARTS[i]
    size, name = FUNCS[f"{s:x}"][:2] if isinstance(FUNCS[f"{s:x}"], list) else (FUNCS[f"{s:x}"], "")
    return s, size, name


def disasm(start, count):
    off = start - BASE
    return list(MD.disasm(IMAGE[off:off + 4 * count], start))


def main():
    for a in sys.argv[1:]:
        lr = int(a, 0)
        s, size, name = func_of(lr)
        call = disasm(lr - 4, 1)
        print(f"return {lr:#x}: in function {s:#x} (size {size}, '{name}'); call before it: "
              f"{call[0].mnemonic} {call[0].op_str}" if call else f"return {lr:#x}: in {s:#x}")


if __name__ == "__main__":
    main()
