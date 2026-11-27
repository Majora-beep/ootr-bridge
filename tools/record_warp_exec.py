"""Record the warp request at the moment the game APPLIES it: execute breakpoint on the apply function (read-only).

2026-11-23: guest 0x804f8660 (apply a transform request's matrix to the body; called by the physics update 0x804f5030
only on the bit-6 path) is host code 0x7ff6deb17f60 (rva 0x18dd7f60) in this build. Recompiled functions take the
guest register file in rcx: [rcx + 8n] = x<n>. At entry x1 = request (matrix at +0, flags at +0x100), x2 = the
body's controller, x0 = [controller+0x78]. An execute breakpoint (DR0, RW=00) there fires on every warp, from any
request slot; this dumps the request (0x120 bytes), the controller (0x100 bytes from +0x60) and x0..x8, x30.
Walk Link off the edge while it runs.

    python -I tools/record_warp_exec.py
Output: work/bridge/warp_exec.json
"""
from __future__ import annotations

import ctypes
import importlib.util
import json
import struct
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("ww", HERE / "watch_writes.py")
WW = importlib.util.module_from_spec(spec)
spec.loader.exec_module(WW)
spec2 = importlib.util.spec_from_file_location("wp", HERE / "watch_warp.py")
WP = importlib.util.module_from_spec(spec2)
spec2.loader.exec_module(WP)
LT, GHB, k32 = WW.LT, WW.GHB, WW.k32
APPLY_RVA = 0x18dd7f60
O_EFLAGS = 0x44


def arm_exec(h, addr):
    c = WW.Ctx()
    if not c.get(h):
        return False
    c.set_u64(WW.O_DR0, addr)
    c.set_u64(WW.O_DR0 + 8, 0)
    c.set_u64(WW.O_DR0 + 16, 0)
    c.set_u64(WW.O_DR0 + 24, 0)
    c.set_u64(WW.O_DR7, 1 if addr else 0)        # L0, RW0 = 00 (execute), LEN0 = 00
    c.set_u64(WW.O_DR6, 0)
    return c.put(h)


def main():
    LS = LT.load("longshot_scan")
    pid = LS.find_pid()[0]
    hp = k32.OpenProcess(0x1F0FFF, False, pid)
    lo, _hi = WP.module_range(hp)
    target = lo + APPLY_RVA

    def rd(addr, n):
        buf = ctypes.create_string_buffer(n)
        got = ctypes.c_size_t()
        ok = k32.ReadProcessMemory(hp, ctypes.c_void_p(addr), buf, n, ctypes.byref(got))
        return buf.raw[:got.value] if ok else b""

    head = rd(target, 4)
    print(f"apply function at {target:#x}: first bytes {head.hex()} (expect 4157 = push r15)", flush=True)
    if head[:2] != b"\x41\x57":
        print("unexpected code there; not arming")
        return
    if not k32.DebugActiveProcess(pid):
        print("DebugActiveProcess failed:", ctypes.get_last_error())
        return
    k32.DebugSetProcessKillOnExit(False)
    threads, hits = {}, []
    ev = ctypes.create_string_buffer(256)
    armed = disarming = False
    t0 = time.perf_counter()
    print("armed: walk Link off the edge", flush=True)
    try:
        while True:
            if armed and not disarming and (len(hits) >= 3 or time.perf_counter() - t0 > 240):
                disarming = True
                k32.DebugBreakProcess(hp)
            if not k32.WaitForDebugEvent(ev, 200):
                continue
            code, epid, tid = struct.unpack_from("<III", ev, 0)
            cont = WW.DBG_CONTINUE
            if code == WW.CREATE_PROCESS_DEBUG_EVENT:
                hfile, _x, hthr = struct.unpack_from("<QQQ", ev, 16)
                threads[tid] = hthr
                if hfile:
                    k32.CloseHandle(hfile)
            elif code == WW.CREATE_THREAD_DEBUG_EVENT:
                threads[tid] = struct.unpack_from("<Q", ev, 16)[0]
                if armed and not disarming:
                    arm_exec(threads[tid], target)
            elif code == WW.EXIT_THREAD_DEBUG_EVENT:
                threads.pop(tid, None)
            elif code == WW.LOAD_DLL_DEBUG_EVENT:
                hfile = struct.unpack_from("<Q", ev, 16)[0]
                if hfile:
                    k32.CloseHandle(hfile)
            elif code == WW.EXIT_PROCESS_DEBUG_EVENT:
                print("the game exited")
                break
            elif code == WW.EXCEPTION_DEBUG_EVENT:
                exc = struct.unpack_from("<I", ev, 16)[0]
                if exc == WW.EXC_BREAKPOINT:
                    if not armed:
                        sum(arm_exec(h, target) for h in threads.values())
                        armed = True
                        t0 = time.perf_counter()
                    elif disarming:
                        sum(arm_exec(h, 0) for h in threads.values())
                        k32.ContinueDebugEvent(epid, tid, WW.DBG_CONTINUE)
                        break
                elif exc == WW.EXC_SINGLE_STEP and tid in threads:
                    ctx = WW.Ctx()
                    ctx.get(threads[tid])
                    if ctx.u64(WW.O_DR6) & 1 and ctx.u64(WW.O_RIP) == target:
                        gctx = ctx.u64(WW.O_RAX + 8)       # rcx
                        regs = struct.unpack("<32Q", rd(gctx, 0x100))
                        x0, x1, x2 = regs[0], regs[1], regs[2]
                        req = rd(GHB + x1, 0x120)
                        ctl = rd(GHB + x2 + 0x60, 0x100)
                        hits.append({"x": [hex(v) for v in regs[:9]], "x30": hex(regs[30]), "request": hex(x1),
                                     "controller": hex(x2), "request_hex": req.hex(), "controller_60_hex": ctl.hex()})
                        m = struct.unpack_from("<12f", req, 0) if len(req) >= 48 else ()
                        fl = struct.unpack_from("<Q", req, 0x100)[0] if len(req) >= 0x108 else 0
                        print(f"APPLY: request {x1:#x} flags {fl:#x} controller {x2:#x} x0 {x0:#x} "
                              f"target t=({m[3]:.2f},{m[7]:.2f},{m[11]:.2f}) lr {regs[30]:#x}", flush=True)
                        eflags = struct.unpack_from("<I", ctx.raw, ctx.off + O_EFLAGS)[0]
                        struct.pack_into("<I", ctx.raw, ctx.off + O_EFLAGS, eflags | 0x10000)   # resume flag
                        ctx.set_u64(WW.O_DR6, 0)
                        ctx.put(threads[tid])
                    else:
                        cont = WW.DBG_EXCEPTION_NOT_HANDLED
                else:
                    cont = WW.DBG_EXCEPTION_NOT_HANDLED
            k32.ContinueDebugEvent(epid, tid, cont)
    finally:
        k32.DebugActiveProcessStop(pid)
        k32.CloseHandle(hp)
    (HERE.parent / "work" / "bridge" / "warp_exec.json").write_text(json.dumps(hits, indent=1))
    print(f"{len(hits)} applies recorded")


if __name__ == "__main__":
    main()
