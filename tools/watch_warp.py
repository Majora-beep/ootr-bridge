"""Catch OoT's warp code: watch Link's physics body and record the call stack when his position JUMPS.

Goal (user, 2026-11-23, option 2): call the game's own warp function from a DLL inside Longshot, as TwilightBridge
calls setPlayerPosAndAngle through Dusklight's mod API. When Link walks off the map edge, the fall-off event
(DmF_SY_FallDown: EventPlayerPostAbyss / ReturnFromAbyss) puts him back with the game's own code, and that code
moves his physics body in one big jump. This watches the body's x (hardware write watchpoint, every thread) and
ignores normal per-frame writes; on a write that changes x by more than JUMP metres it saves the host call stack
(return addresses into longshot.exe found on the host stack, checked to follow a CALL instruction), the host
registers and the guest register file (Longshot keeps it in rsi/rcx: recompiled functions take the guest context in
rcx; [ctx+8*n] = x<n>). The warp function is in that call chain.

    python -I tools/watch_warp.py [body guest addr]     then walk Link off the edge (south of the spawn, ~15 s)
Output: work/bridge/watch_warp.json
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

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("ww", HERE / "watch_writes.py")
WW = importlib.util.module_from_spec(spec)
spec.loader.exec_module(WW)
LT, GHB, k32 = WW.LT, WW.GHB, WW.k32
JUMP, SECONDS, MAX_JUMPS = 5.0, 240.0, 1

psapi = ctypes.WinDLL("psapi", use_last_error=True)


class MODINFO(ctypes.Structure):
    _fields_ = [("base", ctypes.c_void_p), ("size", wt.DWORD), ("entry", ctypes.c_void_p)]


def module_range(hp):
    mods = (wt.HMODULE * 1024)()
    need = wt.DWORD()
    psapi.EnumProcessModulesEx(hp, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
    name = ctypes.create_unicode_buffer(512)
    for m in mods[:need.value // ctypes.sizeof(wt.HMODULE)]:
        if not m:
            continue
        psapi.GetModuleBaseNameW(hp, wt.HMODULE(m), name, 512)
        if name.value.lower() == "longshot.exe":
            mi = MODINFO()
            psapi.GetModuleInformation(hp, wt.HMODULE(m), ctypes.byref(mi), ctypes.sizeof(mi))
            return mi.base, mi.base + mi.size
    return None


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    c = LT.LC.Control()
    body = int(sys.argv[1], 0) if len(sys.argv) > 1 else LT.find_bodies(LT.status(c)[1])[0]
    global JUMP, MAX_JUMPS, SECONDS
    if "--all" in sys.argv:   # record every write (not just position jumps), e.g. on a request's flags
        JUMP, MAX_JUMPS, SECONDS = -1.0, int(sys.argv[sys.argv.index("--all") + 1]), 20.0
    host = GHB + body
    LS = LT.load("longshot_scan")
    pid = LS.find_pid()[0]
    hp = k32.OpenProcess(0x1F0FFF, False, pid)
    lo, hi = module_range(hp)
    print(f"watching body {body:#x}; longshot.exe {lo:#x}..{hi:#x}; walk Link off the edge now", flush=True)

    def rd(addr, n):
        buf = ctypes.create_string_buffer(n)
        got = ctypes.c_size_t()
        ok = k32.ReadProcessMemory(hp, ctypes.c_void_p(addr), buf, n, ctypes.byref(got))
        return buf.raw[:got.value] if ok else b""

    def callstack(rsp):
        blob = b""
        for k in range(0, 0x8000, 0x1000):   # page by page: one unreadable page must not lose the rest
            part = rd(rsp + k, 0x1000)
            if len(part) < 0x1000:
                break
            blob += part
        out = []
        for k in range(0, len(blob) - 8, 8):
            v = struct.unpack_from("<Q", blob, k)[0]
            if lo <= v < hi:
                pre = rd(v - 6, 6)
                # a CALL right before the return address: E8 rel32 (5 bytes) or FF /2 (2-6 bytes)
                if len(pre) == 6 and (pre[1] == 0xE8 or pre[4] == 0xFF or pre[3] == 0xFF or pre[0] == 0xFF):
                    out.append({"sp_off": hex(k), "ret": hex(v), "rva": hex(v - lo)})
        return out

    if not k32.DebugActiveProcess(pid):
        print("DebugActiveProcess failed:", ctypes.get_last_error())
        return
    k32.DebugSetProcessKillOnExit(False)
    threads, jumps = {}, []
    last_x = struct.unpack("<f", rd(host, 4))[0]
    ev = ctypes.create_string_buffer(256)
    armed = disarming = False
    t0 = time.perf_counter()
    writes = 0
    try:
        while True:
            if armed and not disarming and (len(jumps) >= MAX_JUMPS or time.perf_counter() - t0 > SECONDS):
                disarming = True
                k32.DebugBreakProcess(hp)
            if not k32.WaitForDebugEvent(ev, 200):
                continue
            code, epid, tid = struct.unpack_from("<III", ev, 0)
            cont = WW.DBG_CONTINUE
            if code == WW.CREATE_PROCESS_DEBUG_EVENT:
                hfile, _hproc, hthr = struct.unpack_from("<QQQ", ev, 16)
                threads[tid] = hthr
                if hfile:
                    k32.CloseHandle(hfile)
            elif code == WW.CREATE_THREAD_DEBUG_EVENT:
                threads[tid] = struct.unpack_from("<Q", ev, 16)[0]
                if armed and not disarming:
                    WW.arm(threads[tid], [host])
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
                        n = sum(WW.arm(h, [host]) for h in threads.values())
                        armed = True
                        t0 = time.perf_counter()
                        print(f"armed {n}/{len(threads)} threads", flush=True)
                    elif disarming:
                        n = sum(WW.arm(h, []) for h in threads.values())
                        print(f"disarmed {n}/{len(threads)} threads")
                        k32.ContinueDebugEvent(epid, tid, WW.DBG_CONTINUE)
                        break
                elif exc == WW.EXC_SINGLE_STEP and tid in threads:
                    ctx = WW.Ctx()
                    ctx.get(threads[tid])
                    if ctx.u64(WW.O_DR6) & 0xF:
                        writes += 1
                        x = struct.unpack("<f", rd(host, 4))[0]
                        if JUMP < 0 or abs(x - last_x) > JUMP:
                            regs = {r: ctx.u64(WW.O_RAX + 8 * i) for i, r in enumerate(WW.REGS)}
                            rip = ctx.u64(WW.O_RIP)
                            gctx = {}
                            for r in ("rsi", "rcx", "rbx", "rdi", "r13", "r14", "r15"):
                                v = regs[r]
                                if 0x10000 < v < GHB:
                                    blob = rd(v, 0x200)
                                    if len(blob) == 0x200:
                                        gctx[r] = [hex(q) for q in struct.unpack("<64Q", blob)]
                            # the game's own call chain: frame pointer x29 -> [fp] = caller's fp, [fp+8] = return
                            gframes = []
                            gc = regs.get("rsi")
                            raw = rd(gc, 0x100) if gc and 0x10000 < gc < GHB else b""
                            if len(raw) == 0x100:
                                fp, lr = struct.unpack_from("<QQ", raw, 29 * 8)
                                gframes.append({"fp": hex(fp), "lr": hex(lr)})
                                for _ in range(24):
                                    if not (0x1000000000 <= fp < 0x1200000000):
                                        break
                                    pair = rd(GHB + fp, 16)
                                    if len(pair) < 16:
                                        break
                                    fp, lr = struct.unpack("<QQ", pair)
                                    gframes.append({"fp": hex(fp), "lr": hex(lr)})
                            # 0x804f8660 (applies a transform request) saves its caller's x20 (the request: 3x4
                            # matrix at +0, flags at +0x100) and x19 (the rigid body) at fp+0x40 / fp+0x48; its frame
                            # is the second in the chain (return 0x804f5d2c). Dump both while the game is frozen.
                            req = {}
                            if len(gframes) >= 2 and gframes[1]["lr"] == "0x804f5d2c":
                                fp1 = int(gframes[0]["fp"], 16)
                                pair = rd(GHB + int(gframes[1]["fp"], 16) + 0x40, 16)
                                if len(pair) == 16:
                                    x20, x19 = struct.unpack("<QQ", pair)
                                    for nm, a in (("x20_request", x20), ("x19_body", x19)):
                                        blob = rd(GHB + a, 0x180) if 0x1000000000 <= a < 0x1200000000 else b""
                                        req[nm] = {"addr": hex(a), "floats": [round(f, 4) for f in struct.unpack(
                                            f"<{len(blob) // 4}f", blob)], "hex": blob.hex()}
                                req["fp_chain"] = [g["fp"] for g in gframes[:4]]
                                req["frame1_dump"] = rd(GHB + fp1, 0x400).hex()
                            jumps.append({"request": req, "guest_frames": gframes, "from_x": last_x, "to": struct.unpack("<3f", rd(host, 12)),
                                          "thread": tid, "rip": hex(rip), "rip_rva": hex(rip - lo),
                                          "regs": {r: hex(v) for r, v in regs.items()},
                                          "callstack": callstack(regs["rsp"]), "guest_ctx_candidates": gctx,
                                          "code": rd(rip - 32, 48).hex()})
                            print(f"JUMP {last_x:.1f} -> {x:.1f} (rip {rip:#x}, rva {rip - lo:#x}, "
                                  f"{len(jumps[-1]['callstack'])} return addresses)", flush=True)
                        last_x = x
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
    print(f"{writes} writes watched, {len(jumps)} jumps caught")
    for j in jumps:
        print(f"  {j['from_x']:.1f} -> {j['to']} at rva {j['rip_rva']}; call chain (rva): "
              f"{[f['rva'] for f in j['callstack'][:14]]}")
        print(f"     guest return addresses: {[g['lr'] for g in j['guest_frames'][:16]]}")
        for nm in ("x20_request", "x19_body"):
            r = j.get("request", {}).get(nm)
            if r:
                print(f"     {nm} {r['addr']}: {r['floats'][:16]}  ... +0x100: {r['hex'][0x200:0x220]}")
    (HERE.parent / "work" / "bridge" / "watch_warp.json").write_text(json.dumps(
        {"body": hex(body), "module": [hex(lo), hex(hi)], "jumps": jumps}, indent=1, default=str))


if __name__ == "__main__":
    main()
