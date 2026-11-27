"""Hardware write-watchpoint on Longshot memory: who writes Link's position? (Windows debug API, no extra tools.)

2026-11-23: writing Link's physics body (or any feet-height / centre-of-mass copy) moves him for a frame at most; the
game rebuilds the body from a source we haven't found. This attaches to longshot.exe as a debugger, sets a CPU data
breakpoint (DR0/DR1, write, 4 bytes) on the body's x in every thread, and records each write: the host instruction
(RIP and its bytes), all registers, and, for every register that points into guest memory, the floats around it
that look like Link's position. Those structs are the candidates for the source. After MAX_HITS (or SECONDS) it clears
the breakpoints in every thread and detaches; the game keeps running.

Walk Link around while it runs (a resting body may not be written).

    python -I tools/watch_writes.py [guest addr ...]      (default: Link's physics bodies, found automatically)
Output: work/bridge/watch_writes.json
"""
from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import importlib.util
import json
import struct
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("lt", HERE / "link_teleport.py")
LT = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LT)
GHB = LT.GUEST_HOST_BASE

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
MAX_HITS, SECONDS = 60, 15.0
ONLY_LINK = True   # record only writes whose value is near Link's position

EXCEPTION_DEBUG_EVENT, CREATE_THREAD_DEBUG_EVENT, CREATE_PROCESS_DEBUG_EVENT = 1, 2, 3
EXIT_THREAD_DEBUG_EVENT, EXIT_PROCESS_DEBUG_EVENT, LOAD_DLL_DEBUG_EVENT = 4, 5, 6
DBG_CONTINUE, DBG_EXCEPTION_NOT_HANDLED = 0x00010002, 0x80010001
EXC_BREAKPOINT, EXC_SINGLE_STEP = 0x80000003, 0x80000004
CTX_ALL = 0x10001F   # CONTEXT_AMD64 | CONTROL | INTEGER | SEGMENTS | FLOATING_POINT | DEBUG_REGISTERS
# CONTEXT (AMD64) offsets
O_FLAGS, O_DR0, O_DR6, O_DR7, O_RAX, O_RIP, O_XMM0 = 0x30, 0x48, 0x68, 0x70, 0x78, 0xF8, 0x1A0
REGS = ["rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"]

for fn, res, args in (
        ("DebugActiveProcess", wt.BOOL, [wt.DWORD]), ("DebugActiveProcessStop", wt.BOOL, [wt.DWORD]),
        ("DebugSetProcessKillOnExit", wt.BOOL, [wt.BOOL]), ("DebugBreakProcess", wt.BOOL, [wt.HANDLE]),
        ("WaitForDebugEvent", wt.BOOL, [ctypes.c_void_p, wt.DWORD]),
        ("ContinueDebugEvent", wt.BOOL, [wt.DWORD, wt.DWORD, wt.DWORD]),
        ("GetThreadContext", wt.BOOL, [wt.HANDLE, ctypes.c_void_p]),
        ("SetThreadContext", wt.BOOL, [wt.HANDLE, ctypes.c_void_p]),
        ("OpenProcess", wt.HANDLE, [wt.DWORD, wt.BOOL, wt.DWORD]), ("CloseHandle", wt.BOOL, [wt.HANDLE]),
        ("ReadProcessMemory", wt.BOOL, [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                        ctypes.POINTER(ctypes.c_size_t)])):
    f = getattr(k32, fn)
    f.restype, f.argtypes = res, args


class Ctx:
    """16-byte aligned AMD64 CONTEXT buffer"""

    def __init__(self):
        self.raw = ctypes.create_string_buffer(1232 + 16)
        self.addr = (ctypes.addressof(self.raw) + 15) & ~15
        self.off = self.addr - ctypes.addressof(self.raw)

    def u64(self, o):
        return struct.unpack_from("<Q", self.raw, self.off + o)[0]

    def set_u64(self, o, v):
        struct.pack_into("<Q", self.raw, self.off + o, v)

    def get(self, h):
        struct.pack_into("<I", self.raw, self.off + O_FLAGS, CTX_ALL)
        return bool(k32.GetThreadContext(h, self.addr))

    def put(self, h):
        return bool(k32.SetThreadContext(h, self.addr))


def arm(h, addrs):
    c = Ctx()
    if not c.get(h):
        return False
    dr7 = 0
    for i in range(4):
        a = addrs[i] if i < len(addrs) else 0
        c.set_u64(O_DR0 + 8 * i, a)
        if a:
            dr7 |= (1 << (2 * i)) | (0b01 << (16 + 4 * i)) | (0b11 << (18 + 4 * i))   # local, write, 4 bytes
    c.set_u64(O_DR7, dr7)
    c.set_u64(O_DR6, 0)
    return c.put(h)


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    c = LT.LC.Control()
    pos = LT.status(c)[1]
    targets = [int(a, 0) for a in sys.argv[1:]] or LT.find_bodies(pos)[:2]
    if not targets:
        print("no physics body found")
        return
    host = [GHB + t for t in targets]
    print("watching writes to guest", [hex(t) for t in targets], "Link at", pos)
    LS = LT.load("longshot_scan")
    pid = LS.find_pid()[0]
    hp = k32.OpenProcess(0x1F0FFF, False, pid)

    def rd(addr, n):
        buf = ctypes.create_string_buffer(n)
        got = ctypes.c_size_t()
        ok = k32.ReadProcessMemory(hp, addr, buf, n, ctypes.byref(got))
        return buf.raw[:got.value] if ok else b""

    if not k32.DebugActiveProcess(pid):
        print("DebugActiveProcess failed:", ctypes.get_last_error())
        return
    k32.DebugSetProcessKillOnExit(False)
    threads = {}
    hits = []
    ev = ctypes.create_string_buffer(256)
    armed = False
    disarming = False
    t0 = time.perf_counter()
    try:
        while True:
            if armed and not disarming and (len(hits) >= MAX_HITS or time.perf_counter() - t0 > SECONDS):
                disarming = True
                k32.DebugBreakProcess(hp)
            if not k32.WaitForDebugEvent(ev, 200):
                if armed and not disarming and (len(hits) >= MAX_HITS or time.perf_counter() - t0 > SECONDS):
                    disarming = True
                    k32.DebugBreakProcess(hp)   # stops the process in a debug event, so all threads can be disarmed
                continue
            code, epid, tid = struct.unpack_from("<III", ev, 0)
            cont = DBG_CONTINUE
            if code == CREATE_PROCESS_DEBUG_EVENT:
                hfile, hproc, hthr = struct.unpack_from("<QQQ", ev, 16)
                threads[tid] = hthr
                if hfile:
                    k32.CloseHandle(hfile)
            elif code == CREATE_THREAD_DEBUG_EVENT:
                threads[tid] = struct.unpack_from("<Q", ev, 16)[0]
                if armed and not disarming:
                    arm(threads[tid], host)
            elif code == EXIT_THREAD_DEBUG_EVENT:
                threads.pop(tid, None)
            elif code == LOAD_DLL_DEBUG_EVENT:
                hfile = struct.unpack_from("<Q", ev, 16)[0]
                if hfile:
                    k32.CloseHandle(hfile)
            elif code == EXIT_PROCESS_DEBUG_EVENT:
                print("the game exited")
                break
            elif code == EXCEPTION_DEBUG_EVENT:
                exc = struct.unpack_from("<I", ev, 16)[0]
                if exc == EXC_BREAKPOINT:
                    if not armed:
                        n = sum(arm(h, host) for h in threads.values())
                        armed = True
                        t0 = time.perf_counter()
                        print(f"armed {n}/{len(threads)} threads")
                    elif disarming:
                        n = sum(arm(h, []) for h in threads.values())
                        print(f"disarmed {n}/{len(threads)} threads")
                        k32.ContinueDebugEvent(epid, tid, DBG_CONTINUE)
                        break
                elif exc == EXC_SINGLE_STEP and tid in threads:
                    ctx = Ctx()
                    ctx.get(threads[tid])
                    dr6 = ctx.u64(O_DR6)
                    if dr6 & 0xF:
                        regs = {r: ctx.u64(O_RAX + 8 * i) for i, r in enumerate(REGS)}
                        rip = ctx.u64(O_RIP)
                        xmm = [struct.unpack_from("<4f", ctx.raw, ctx.off + O_XMM0 + 16 * i) for i in range(8)]
                        which = [i for i in range(4) if dr6 & (1 << i)]
                        val = struct.unpack("<3f", rd(host[which[0]], 12)) if which else None
                        linkish = bool(val) and abs(val[0] - pos[0]) < 30 and abs(val[2] - pos[2]) < 30 and                             abs(val[1] - pos[1]) < 2.5
                        if ONLY_LINK and not linkish:   # stack slots are reused by unrelated code: skip those writes
                            ctx.set_u64(O_DR6, 0)
                            ctx.put(threads[tid])
                            k32.ContinueDebugEvent(epid, tid, DBG_CONTINUE)
                            continue
                        near = {}
                        for r, v in regs.items():
                            if GHB <= v < GHB + (1 << 40):
                                blob = rd(v - 0x100, 0x300)
                                if len(blob) >= 0x300:
                                    f = np.frombuffer(blob, "<f4")
                                    hitsx = np.nonzero(np.abs(f - val[0]) < 0.6)[0] if val else []
                                    near[r] = {"guest": hex(v - GHB),
                                               "x_like_at": [hex(v - 0x100 + int(i) * 4 - GHB) for i in hitsx][:8]}
                        # rsi = Longshot's guest CPU context (2026-11-23: the body store copies [rsi+0x130]);
                        # save it, and follow every qword in it that points into guest memory
                        # the guest register file: the host register r with [r+0x130] == the value just written
                        # (rsi in the body-store function, rcx in the centre-of-mass function)
                        ctxreg = "rsi"
                        wrote = rd(host[which[0]], 12) if which else b""
                        for r, v in regs.items():
                            if not (GHB <= v < GHB + (1 << 40)) and v > 0x10000 and rd(v + 0x130, 12) == wrote:
                                ctxreg = r
                                break
                        gctx = rd(regs[ctxreg], 0x400) if len(hits) < 400 else b""
                        gptr = {}
                        if gctx and val:
                            q = np.frombuffer(gctx, "<u8")
                            for k, v in enumerate(q.tolist()):
                                g = v - GHB if v >= GHB else v
                                if 0x1000000000 <= g < 0x1200000000:   # guest heap range seen so far
                                    blob = rd(GHB + g - 0x400, 0xC00)
                                    if len(blob) == 0xC00:
                                        f = np.frombuffer(blob, "<f4")
                                        with np.errstate(invalid="ignore"):
                                            ix = np.nonzero((np.abs(f[:-2] - val[0]) < 1.0) &
                                                            (np.abs(f[2:] - val[2]) < 1.0))[0]
                                        if len(ix):
                                            gptr[hex(k * 8)] = {"guest": hex(g), "xyz_at": [
                                                (hex(g - 0x400 + int(i) * 4), [round(float(f[i + j]), 3)
                                                                                for j in range(3)]) for i in ix[:6]]}
                        hits.append({"thread": tid, "rip": hex(rip), "code": rd(rip - 24, 40).hex(),
                                     "watch": [hex(targets[i]) for i in which], "value": val,
                                     "regs": {r: hex(v) for r, v in regs.items()},
                                     "xmm": [[round(q, 3) for q in x] for x in xmm], "guest_ptrs": near,
                                     "gctx": gctx.hex(), "gctx_ptrs": gptr, "ctxreg": ctxreg})
                        ctx.set_u64(O_DR6, 0)
                        ctx.put(threads[tid])
                    else:
                        cont = DBG_EXCEPTION_NOT_HANDLED
                else:
                    cont = DBG_EXCEPTION_NOT_HANDLED   # the game's own exceptions (fastmem faults etc.) pass through
            k32.ContinueDebugEvent(epid, tid, cont)
    finally:
        k32.DebugActiveProcessStop(pid)
        k32.CloseHandle(hp)
    by_rip = {}
    for h in hits:
        by_rip.setdefault(h["rip"], []).append(h)
    print(f"{len(hits)} writes caught from {len(by_rip)} code sites:")
    for rip, hs in by_rip.items():
        h = hs[0]
        print(f"  rip {rip} x{len(hs)} value {h['value']} code {h['code']}")
        for r, info in h["guest_ptrs"].items():
            print(f"     {r} -> guest {info['guest']}  Link-x-like floats at {info['x_like_at']}")
        for i, hh in enumerate(hs[:3]):
            print(f"     hit {i} ctx={hh.get('ctxreg')}: guest-context pointers near Link's x,z:")
            for off, info in hh["gctx_ptrs"].items():
                print(f"        ctx+{off}: guest {info['guest']} -> {info['xyz_at'][:3]}")
    out = HERE.parent / "work" / "bridge" / "watch_writes.json"
    out.write_text(json.dumps({"targets": [hex(t) for t in targets], "hits": hits}, indent=1))
    print("->", out)


if __name__ == "__main__":
    main()
