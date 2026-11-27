"""Record the exact transform request the game's fall-off event sends (one edge void-out; read-only).

2026-11-23: injecting target matrix + bit 6 into each Link-attached controller's request (inject_warp.py) didn't
move Link and didn't crash. The warp request caught earlier also had flag bit 18 (0x40000) and extra fields
(+0x58 = 0.671, +0x60 = 1,1,1,10, +0x70 = 1,1,1,1, +0x80 = 1,0,0,0). This watches up to four request pool slots
(hardware write watchpoints on their flags) while Link walks off the edge, and on every flags write that has bit 6
or bit 18 set it dumps the whole request (0x120 bytes) and its controller (+0xf0), with the controller's transform.

    python -I tools/record_warp_request.py SLOT [SLOT ...]       then walk Link off the edge
Output: work/bridge/warp_request.json
"""
from __future__ import annotations

import ctypes
import importlib.util
import json
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("ww", HERE / "watch_writes.py")
WW = importlib.util.module_from_spec(spec)
spec.loader.exec_module(WW)
LT, GHB, k32 = WW.LT, WW.GHB, WW.k32


def main():
    slots = [int(a, 0) for a in sys.argv[1:]][:4]
    watch = [GHB + s + 0x100 for s in slots]
    LS = LT.load("longshot_scan")
    pid = LS.find_pid()[0]
    hp = k32.OpenProcess(0x1F0FFF, False, pid)

    def rd(addr, n):
        buf = ctypes.create_string_buffer(n)
        got = ctypes.c_size_t()
        ok = k32.ReadProcessMemory(hp, ctypes.c_void_p(addr), buf, n, ctypes.byref(got))
        return buf.raw[:got.value] if ok else b""

    if not k32.DebugActiveProcess(pid):
        print("DebugActiveProcess failed:", ctypes.get_last_error())
        return
    k32.DebugSetProcessKillOnExit(False)
    threads, records = {}, []
    ev = ctypes.create_string_buffer(256)
    armed = disarming = False
    t0 = time.perf_counter()
    print("watching", [hex(s) for s in slots], "- walk Link off the edge", flush=True)
    try:
        while True:
            if armed and not disarming and (len(records) >= 6 or time.perf_counter() - t0 > 240):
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
                        flags = struct.unpack("<Q", rd(watch[k], 8))[0]
                        if flags & 0x40:   # bit 6 only (bit 18 = 0x40000 is the per-frame velocity request)
                            blob = rd(GHB + slots[k], 0x120)
                            ctrl = struct.unpack_from("<Q", blob, 0xf0)[0]
                            ct = rd(GHB + ctrl + 0x70, 0x70) if 0x1000000000 <= ctrl < 0x1200000000 else b""
                            rip = ctx.u64(WW.O_RIP)
                            records.append({"slot": hex(slots[k]), "flags": hex(flags), "controller": hex(ctrl),
                                            "rip": hex(rip), "request_hex": blob.hex(),
                                            "request_floats": [round(f, 4) for f in struct.unpack("<72f", blob)],
                                            "controller_70_hex": ct.hex()})
                            print(f"request {slots[k]:#x} flags {flags:#x} controller {ctrl:#x} (rip {rip:#x})",
                                  flush=True)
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
    (HERE.parent / "work" / "bridge" / "warp_request.json").write_text(json.dumps(records, indent=1))
    for r in records:
        f = r["request_floats"]
        print(f"  {r['slot']} flags {r['flags']} ctrl {r['controller']}: matrix t=({f[3]:.2f},{f[7]:.2f},{f[11]:.2f})"
              f" +0x30.. {f[12:36]}")


if __name__ == "__main__":
    main()
