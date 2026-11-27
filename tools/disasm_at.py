"""Disassemble Longshot's host code before a given address (read-only), e.g. the instruction after a watched store.

    python -I tools/disasm_at.py 0x7ff6c64047ab [bytes_before=0x300]
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

import capstone

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("ls", HERE / "longshot_scan.py")
LS = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LS)


def main():
    rip = int(sys.argv[1], 0)
    back = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x300
    pr = LS.Proc(LS.find_pid()[0])
    code = pr.read(rip - back, back + 0x40)
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    best = None
    for start in range(0, 64):          # find a start offset whose decode lands exactly on rip
        addrs = [i.address for i in md.disasm(code[start:], rip - back + start)]
        if rip in addrs:
            best = start
            break
    if best is None:
        print("no aligned decode found")
        return
    for i in md.disasm(code[best:], rip - back + best):
        mark = "  <== store just before this" if i.address == rip else ""
        print(f"{i.address:#x}: {i.mnemonic:10s} {i.op_str}{mark}")
        if i.address > rip + 0x20:
            break


if __name__ == "__main__":
    main()
