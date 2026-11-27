"""Warp Link with the game's own physics code: inject a transform request at exactly the right moment.

2026-11-23 findings: Link's physics controller has a persistent transform-request object (found by
find_link_requests.py: request+0xf0 = controller; target 3x4 row-major matrix at +0, flags qword at +0x100). Each
frame the player code writes its flags (0x200 -> 0x280 -> 0x380), the physics queue processor (0x8037adc0 ->
0x804f5030) handles the request, then clears the flags to 0. Bit 6 (0x40) makes the physics update apply the request
matrix to the body (0x804f5d1c -> 0x804f8660 -> 0x804f8990: set transform, zero velocity) - the fall-off event's warp.
Writing bit 6 from outside at a random time failed (the player code's next store wipes it) or crashed (raced the
physics thread). So: a hardware watchpoint on the flags fires on the player's last write of the frame (value with
bit 8 set, 0x380); while the game is frozen in that debug event, this writes the target matrix (Link's current
rotation, new translation) and ORs in bit 6 with WriteProcessMemory, then lets the game run into the physics step.

    python -I tools/inject_warp.py X Y Z REQUEST_GUEST_ADDR [REQUEST_GUEST_ADDR ...]
Requests come from a pool and are reassigned between controllers (seen 2026-11-23), so at the frozen moment the
request's own controller (+0xf0) is read, and the injection happens only if that controller sits at Link's position.
"""
from __future__ import annotations

import ctypes
import importlib.util
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("ww", HERE / "watch_writes.py")
WW = importlib.util.module_from_spec(spec)
spec.loader.exec_module(WW)
LT, GHB, k32 = WW.LT, WW.GHB, WW.k32
k32.WriteProcessMemory.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                   ctypes.POINTER(ctypes.c_size_t)]
k32.WriteProcessMemory.restype = ctypes.c_int


def main():
    tx, ty, tz = (float(v) for v in sys.argv[1:4])
    reqs = [int(a, 0) for a in sys.argv[4:]][:4]
    LS = LT.load("longshot_scan")
    pid = LS.find_pid()[0]
    hp = k32.OpenProcess(0x1F0FFF, False, pid)

    def rd(addr, n):
        buf = ctypes.create_string_buffer(n)
        got = ctypes.c_size_t()
        ok = k32.ReadProcessMemory(hp, ctypes.c_void_p(addr), buf, n, ctypes.byref(got))
        return buf.raw[:got.value] if ok else b""

    def wr(addr, data):
        got = ctypes.c_size_t()
        return bool(k32.WriteProcessMemory(hp, ctypes.c_void_p(addr), data, len(data), ctypes.byref(got)))

    watch = [GHB + r + 0x100 for r in reqs]
    c = LT.LC.Control()
    link = LT.status(c)[1]
    print("Link before:", link, flush=True)
    if not k32.DebugActiveProcess(pid):
        print("DebugActiveProcess failed:", ctypes.get_last_error())
        return
    k32.DebugSetProcessKillOnExit(False)
    threads = {}
    ev = ctypes.create_string_buffer(256)
    armed = disarming = injected = False
    t0 = time.perf_counter()
    seen = []
    done_ctrls = set()   # inject once into every Link-attached controller seen (which one moves him?)
    try:
        while True:
            if armed and not disarming and time.perf_counter() - t0 > 3:
                disarming = True
                k32.DebugBreakProcess(hp)
            if not k32.WaitForDebugEvent(ev, 200):
                continue
            code, epid, tid = struct.unpack_from("<III", ev, 0)
            cont = WW.DBG_CONTINUE
            if code == WW.CREATE_PROCESS_DEBUG_EVENT:
                hfile, _hp2, hthr = struct.unpack_from("<QQQ", ev, 16)
                threads[tid] = hthr
                if hfile:
                    k32.CloseHandle(hfile)
            elif code == WW.CREATE_THREAD_DEBUG_EVENT:
                threads[tid] = struct.unpack_from("<Q", ev, 16)[0]
                if armed and not disarming:
                    WW.arm(threads[tid], watch)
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
                        sum(WW.arm(h, watch) for h in threads.values())
                        armed = True
                        t0 = time.perf_counter()
                    elif disarming:
                        sum(WW.arm(h, []) for h in threads.values())
                        k32.ContinueDebugEvent(epid, tid, WW.DBG_CONTINUE)
                        break
                elif exc == WW.EXC_SINGLE_STEP and tid in threads:
                    ctx = WW.Ctx()
                    ctx.get(threads[tid])
                    dr6 = ctx.u64(WW.O_DR6)
                    if dr6 & 0xF:
                        k = [i for i in range(4) if dr6 & (1 << i)][0]
                        req, flags_host = reqs[k], watch[k]
                        flags = struct.unpack("<Q", rd(flags_host, 8))[0]
                        ctrl = struct.unpack("<Q", rd(GHB + req + 0xf0, 8))[0]
                        rot = struct.unpack("<12f", rd(GHB + ctrl + 0x80, 48)) if 0x1000000000 <= ctrl < 0x1200000000                             else None
                        mine = rot is not None and abs(rot[3] - link[0]) < 3 and abs(rot[11] - link[2]) < 3
                        seen.append((hex(req), hex(flags), hex(ctrl), mine))
                        if mine and flags & 0x100 and ctrl not in done_ctrls:   # the player's last write (0x380)
                            m = list(rot)
                            m[3], m[7], m[11] = tx, ty, tz
                            ok1 = wr(GHB + req, struct.pack("<12f", *m))
                            ok2 = wr(flags_host, struct.pack("<Q", flags | 0x40))
                            done_ctrls.add(ctrl)
                            print(f"injected into request {req:#x} (controller {ctrl:#x}) at flags {flags:#x}: "
                                  f"matrix {ok1}, flags {ok2}", flush=True)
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
    print("writes seen (request, flags, controller, Link's):", seen[:16])
    for _ in range(6):
        time.sleep(0.3)
        print("Link after:", LT.status(c)[1])


if __name__ == "__main__":
    main()
