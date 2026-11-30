"""Read-only memory scanner for the Longshot OoT recomp (longshot.exe).

Opens the process with PROCESS_VM_READ | PROCESS_QUERY_INFORMATION only: it never writes to the game.

Run the server in the background, then send it commands (each blocks until the server answers):
    python -I tools/longshot_scan.py serve
    python -I tools/longshot_scan.py send "attach"
    python -I tools/longshot_scan.py send "base"
    python -I tools/longshot_scan.py send "snap"
    python -I tools/longshot_scan.py send "filter changed"

Commands
  attach                    find longshot.exe and open it read-only
  regions [all]             summary of committed readable regions (default: writable, non-image)
  base                      locate guest address 0x80000000 in the process by matching the guest image's .rodata
  snap [lo hi]              start a new scan: every plausible float in writable non-image memory (optional host range)
  filter OP [args]          narrow the candidates by comparing now against their last values:
                              changed | unchanged | inc | dec | eq V [tol] | range LO HI | delta LO HI | absdelta LO HI
                            (delta = now - last)
  count                     number of candidates
  list [N]                  first N candidates: host addr, guest addr, value, and the two following floats
  triples [N]               candidates whose neighbours at +4/+8 are also still candidates (likely Vec3s)
  peek ADDR [N]             N floats at a host address (prefix g: for a guest address, e.g. g:0x812345670)
  watch ADDR [secs]         sample 3 floats at ADDR ~10x per second for secs
  save NAME | load NAME     store / restore the candidate set (work/scan/NAME.npz)
  quit
"""
from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import json
import os
import sys
import time
import traceback
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SCAN_DIR = ROOT / "work" / "scan"
CMD_FILE = SCAN_DIR / "cmd.json"
OUT_FILE = SCAN_DIR / "out.json"
IMAGE_DIR = Path(os.environ.get("OOTR_LONGSHOT_SA") or SystemExit(
    "set OOTR_LONGSHOT_SA to Longshot's analysis image folder (<LongshotLauncher-data>\\work\\sa\\image)"))
GUEST_IMAGE_BASE = 0x80000000
KNOWN_GUEST_BASE = 0x100000000000  # host address of guest address 0 in Longshot v3.0.0

PROCESS_VM_READ = 0x0010
PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
MEM_COMMIT = 0x1000
MEM_IMAGE = 0x1000000
MEM_MAPPED = 0x40000
MEM_PRIVATE = 0x20000
PAGE_GUARD = 0x100
PAGE_NOACCESS = 0x01
WRITABLE = {0x04, 0x08, 0x40, 0x80}
READABLE = {0x02, 0x04, 0x08, 0x20, 0x40, 0x80}

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
psapi = ctypes.WinDLL("psapi", use_last_error=True)


class MBI(ctypes.Structure):
    _fields_ = [
        ("BaseAddress", ctypes.c_uint64),
        ("AllocationBase", ctypes.c_uint64),
        ("AllocationProtect", wt.DWORD),
        ("PartitionId", wt.WORD),
        ("_pad", wt.WORD),
        ("RegionSize", ctypes.c_uint64),
        ("State", wt.DWORD),
        ("Protect", wt.DWORD),
        ("Type", wt.DWORD),
        ("_pad2", wt.DWORD),
    ]


k32.OpenProcess.restype = wt.HANDLE
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.VirtualQueryEx.restype = ctypes.c_size_t
k32.VirtualQueryEx.argtypes = [wt.HANDLE, ctypes.c_uint64, ctypes.POINTER(MBI), ctypes.c_size_t]
k32.ReadProcessMemory.restype = wt.BOOL
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_uint64, ctypes.c_void_p, ctypes.c_size_t,
                                  ctypes.POINTER(ctypes.c_size_t)]
k32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ctypes.POINTER(wt.DWORD)]
k32.CloseHandle.argtypes = [wt.HANDLE]
psapi.EnumProcesses.argtypes = [ctypes.POINTER(wt.DWORD), wt.DWORD, ctypes.POINTER(wt.DWORD)]


def find_pid(exe_name: str = "longshot.exe") -> tuple[int, str] | None:
    arr = (wt.DWORD * 8192)()
    needed = wt.DWORD()
    psapi.EnumProcesses(arr, ctypes.sizeof(arr), ctypes.byref(needed))
    for pid in arr[: needed.value // 4]:
        h = k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
        if not h:
            continue
        buf = ctypes.create_unicode_buffer(1024)
        size = wt.DWORD(1024)
        ok = k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size))
        k32.CloseHandle(h)
        if ok and os.path.basename(buf.value).lower() == exe_name:
            # the small launcher stub in the game root is also longshot.exe; the game is the one in bin\
            if os.path.basename(os.path.dirname(buf.value)).lower() == "bin":
                return pid, buf.value
    return None


class Proc:
    def __init__(self, pid: int):
        self.pid = pid
        self.h = k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
        if not self.h:
            raise OSError(f"OpenProcess failed: {ctypes.get_last_error()}")

    def regions(self, writable_only=True, include_image=False):
        addr = 0
        mbi = MBI()
        while k32.VirtualQueryEx(self.h, addr, ctypes.byref(mbi), ctypes.sizeof(mbi)):
            base, size = mbi.BaseAddress, mbi.RegionSize
            prot = mbi.Protect & 0xFF
            ok = (mbi.State == MEM_COMMIT and not (mbi.Protect & PAGE_GUARD) and prot in READABLE
                  and (include_image or mbi.Type != MEM_IMAGE)
                  and (not writable_only or prot in WRITABLE))
            if ok:
                yield base, size, mbi.Protect, mbi.Type
            addr = base + size
            if addr >= 0x7FFFFFFFFFFF:
                break

    def read(self, addr: int, size: int) -> bytes | None:
        buf = ctypes.create_string_buffer(size)
        got = ctypes.c_size_t()
        if not k32.ReadProcessMemory(self.h, addr, buf, size, ctypes.byref(got)) or got.value != size:
            return None
        return buf.raw

    def read_np(self, addr: int, size: int) -> np.ndarray | None:
        out = np.empty(size // 4, dtype=np.float32)
        got = ctypes.c_size_t()
        if not k32.ReadProcessMemory(self.h, addr, out.ctypes.data, out.nbytes, ctypes.byref(got)) or got.value != out.nbytes:
            return None
        return out


CHUNK = 64 << 20


class Scanner:
    def __init__(self):
        self.proc: Proc | None = None
        self.exe = ""
        self.guest_base: int | None = None  # host address of guest address 0
        # candidates: list of (region_base, idx uint32 array, last float32 array)
        self.cands: list[tuple[int, np.ndarray, np.ndarray]] = []

    # --- helpers -------------------------------------------------------------------------------
    def need(self):
        if not self.proc:
            raise RuntimeError("not attached: send 'attach' first")

    def parse_addr(self, s: str) -> int:
        if s.startswith("g:"):
            if self.guest_base is None:
                raise RuntimeError("guest base unknown: send 'base' first")
            return self.guest_base + int(s[2:], 0)
        return int(s, 0)

    def guest_of(self, host: int) -> str:
        if self.guest_base is None:
            return "-"
        g = host - self.guest_base
        return hex(g) if 0 <= g < (1 << 40) else "-"

    def total(self) -> int:
        return int(sum(len(i) for _, i, _ in self.cands))

    # --- commands ------------------------------------------------------------------------------
    def cmd_attach(self):
        found = find_pid()
        if not found:
            return "longshot.exe (bin\\) is not running"
        pid, exe = found
        self.proc = Proc(pid)
        self.exe = exe
        self.cands = []
        return f"attached read-only to pid {pid} ({exe})"

    def cmd_regions(self, which="writable"):
        self.need()
        rows = list(self.proc.regions(writable_only=which != "all", include_image=which == "all"))
        total = sum(r[1] for r in rows)
        big = sorted(rows, key=lambda r: -r[1])[:25]
        lines = [f"{len(rows)} regions, {total / 2**30:.2f} GiB"]
        for b, s, p, t in big:
            kind = {MEM_IMAGE: "image", MEM_MAPPED: "mapped", MEM_PRIVATE: "private"}.get(t, hex(t))
            lines.append(f"  {b:#014x} {s / 2**20:10.1f} MiB prot={p:#x} {kind} guest={self.guest_of(b)}")
        return "\n".join(lines)

    def cmd_base(self):
        self.need()
        info = json.loads((IMAGE_DIR / "image.json").read_text())
        main = next(m for m in info["modules"] if m["name"] == "main")
        ro = next(s for s in main["segments"] if s["name"] == ".rodata")
        image = (IMAGE_DIR / "image.bin").open("rb")
        samples = []
        for frac in (0.11, 0.23, 0.37, 0.52, 0.68, 0.81):
            off = ro["addr"] + int(ro["size"] * frac) & ~0xF
            for step in range(0, 1 << 16, 64):
                image.seek(off + step - GUEST_IMAGE_BASE)
                b = image.read(48)
                if len(set(b)) >= 28:
                    samples.append((off + step, b))
                    break
        # Longshot v3.0.0 maps guest memory at a fixed host offset (measured 2026-11-22); check it first.
        known = KNOWN_GUEST_BASE
        if samples and all(self.proc.read(known + g, len(p)) == p for g, p in samples):
            self.guest_base = known
            return f"guest base {known:#x} confirmed ({len(samples)}/{len(samples)} .rodata samples match)"
        hits: dict[int, list[str]] = {}
        for base, size, prot, typ in self.proc.regions(writable_only=False, include_image=True):
            for pos in range(0, size, CHUNK):
                n = min(CHUNK + 64, size - pos)
                data = self.proc.read(base + pos, n)
                if data is None:
                    continue
                for gaddr, pat in samples:
                    i = data.find(pat)
                    while i != -1:
                        host = base + pos + i
                        kind = {MEM_IMAGE: "image", MEM_MAPPED: "mapped", MEM_PRIVATE: "private"}.get(typ, hex(typ))
                        hits.setdefault(host - gaddr, []).append(f"{gaddr:#x}@{host:#x} {kind} prot={prot:#x}")
                        i = data.find(pat, i + 1)
        if not hits:
            return f"no copy of the guest .rodata found ({len(samples)} samples)"
        ranked = sorted(hits.items(), key=lambda kv: -len(kv[1]))
        lines = [f"{len(samples)} samples; candidate host-minus-guest offsets:"]
        for off, where in ranked[:6]:
            lines.append(f"  offset {off:#x}: {len(where)} hits  e.g. {where[0]}")
        best_off, best = ranked[0]
        if len(best) >= max(3, len(samples) // 2):
            self.guest_base = best_off
            lines.append(f"guest base set to {best_off:#x} (guest 0x80000000 = host {best_off + GUEST_IMAGE_BASE:#x})")
        else:
            lines.append("no offset matched most samples; guest base left unset")
        return "\n".join(lines)

    def cmd_snap(self, lo=None, hi=None):
        self.need()
        lo = int(lo, 0) if lo else 0
        hi = int(hi, 0) if hi else 1 << 48
        self.cands = []
        t0 = time.time()
        scanned = 0
        for base, size, _, _ in self.proc.regions():
            if base + size <= lo or base >= hi:
                continue
            for pos in range(0, size, CHUNK):
                n = min(CHUNK, size - pos)
                v = self.proc.read_np(base + pos, n)
                if v is None:
                    continue
                scanned += n
                a = np.abs(v)
                with np.errstate(invalid="ignore"):
                    keep = np.isfinite(v) & (a > 1e-3) & (a < 1e6)
                idx = np.nonzero(keep)[0].astype(np.uint32)
                if len(idx):
                    self.cands.append((base + pos, idx, v[idx].copy()))
        return f"snapshot: {scanned / 2**30:.2f} GiB scanned, {self.total():,} candidates in {time.time() - t0:.1f}s"

    def cmd_filter(self, op, *args):
        self.need()
        t0 = time.time()
        before = self.total()
        new = []
        for base, idx, last in self.cands:
            span = (int(idx[-1]) + 1) * 4
            cur_all = None
            # read in pieces to bound memory, but only the span that holds candidates
            pieces = []
            for pos in range(0, span, CHUNK):
                n = min(CHUNK, span - pos)
                v = self.proc.read_np(base + pos, n)
                if v is None:
                    pieces = None
                    break
                pieces.append(v)
            if pieces is None:
                continue  # region gone
            cur_all = np.concatenate(pieces) if len(pieces) > 1 else pieces[0]
            cur = cur_all[idx]
            d = cur - last
            with np.errstate(invalid="ignore"):
                if op == "changed":
                    m = cur != last
                elif op == "unchanged":
                    m = cur == last
                elif op == "inc":
                    m = cur > last
                elif op == "dec":
                    m = cur < last
                elif op == "eq":
                    tol = float(args[1]) if len(args) > 1 else 1e-3
                    m = np.abs(cur - float(args[0])) <= tol
                elif op == "range":
                    m = (cur >= float(args[0])) & (cur <= float(args[1]))
                elif op == "delta":
                    m = (d >= float(args[0])) & (d <= float(args[1]))
                elif op == "absdelta":
                    m = (np.abs(d) >= float(args[0])) & (np.abs(d) <= float(args[1]))
                else:
                    raise ValueError(f"unknown filter {op}")
                m &= np.isfinite(cur)
            if m.any():
                new.append((base, idx[m], cur[m]))
        self.cands = new
        return f"filter {op} {' '.join(args)}: {before:,} -> {self.total():,} in {time.time() - t0:.1f}s"

    def cmd_mats(self, x, y, z, radius="2.5", lo="0x100000000000", hi="0x108000000000"):
        """Find bone-like matrices: an orthonormal rotation whose translation is within `radius` of (x, y, z).
        Tries row-major 3x4 (translation at floats 3, 7, 11) and column-major 4x4 (translation at 12, 13, 14) at
        every 16-byte boundary, then reports runs of hits laid out back to back (a skeleton's matrix array)."""
        self.need()
        cx, cy, cz, rad = float(x), float(y), float(z), float(radius)
        lo, hi = int(lo, 0), int(hi, 0)
        t0 = time.time()
        hits = {"m34": [], "m44": [], "m34c": [], "m4r": []}
        for base, size, _, _ in self.proc.regions():
            if base + size <= lo or base >= hi:
                continue
            for pos in range(0, size, CHUNK):
                n = min(CHUNK, size - pos)
                f = self.proc.read_np(base + pos, n)
                if f is None or len(f) < 16:
                    continue
                idx = np.arange(0, len(f) - 16, 4)
                with np.errstate(all="ignore"):
                    for kind in ("m34", "m44", "m34c", "m4r"):
                        if kind == "m34":
                            r = [f[idx + k] for k in (0, 1, 2, 4, 5, 6, 8, 9, 10)]
                            tx, ty, tz = f[idx + 3], f[idx + 7], f[idx + 11]
                        elif kind == "m4r":  # Longshot's skeleton layout: padded rotation rows, translation 12..14
                            r = [f[idx + k] for k in (0, 1, 2, 4, 5, 6, 8, 9, 10)]
                            tx, ty, tz = f[idx + 12], f[idx + 13], f[idx + 14]
                        elif kind == "m34c":  # column-major 3x4: 3 rotation columns, then translation
                            r = [f[idx + k] for k in (0, 1, 2, 3, 4, 5, 6, 7, 8)]
                            tx, ty, tz = f[idx + 9], f[idx + 10], f[idx + 11]
                        else:
                            r = [f[idx + k] for k in (0, 1, 2, 4, 5, 6, 8, 9, 10)]
                            tx, ty, tz = f[idx + 12], f[idx + 13], f[idx + 14]
                        near = ((tx - cx) ** 2 + (ty - cy) ** 2 + (tz - cz) ** 2) < rad * rad
                        if not near.any():
                            continue
                        a, b, c, d, e, g, h, i_, j = r
                        n0 = a * a + b * b + c * c
                        n1 = d * d + e * e + g * g
                        n2 = h * h + i_ * i_ + j * j
                        o01 = a * d + b * e + c * g
                        o02 = a * h + b * i_ + c * j
                        o12 = d * h + e * i_ + g * j
                        ok = near & (np.abs(n0 - 1) < 0.02) & (np.abs(n1 - 1) < 0.02) & (np.abs(n2 - 1) < 0.02) \
                            & (np.abs(o01) < 0.02) & (np.abs(o02) < 0.02) & (np.abs(o12) < 0.02)
                        if kind == "m44":
                            ok &= (np.abs(f[idx + 3]) < 1e-4) & (np.abs(f[idx + 7]) < 1e-4) \
                                & (np.abs(f[idx + 11]) < 1e-4) & (np.abs(f[idx + 15] - 1) < 1e-4)
                        for k in np.nonzero(ok)[0].tolist():
                            hits[kind].append(base + pos + int(idx[k]) * 4)
        lines = [f"scanned in {time.time() - t0:.1f}s: {len(hits['m34'])} 3x4, {len(hits['m34c'])} 3x4 column-major, "
                 f"{len(hits['m44'])} 4x4, {len(hits['m4r'])} padded-row hits (saved to work/scan/mats.json)"]
        (SCAN_DIR / "mats.json").write_text(json.dumps({k: sorted(set(v)) for k, v in hits.items()}))
        self.mat_runs = []
        for kind, stride in (("m34", 48), ("m44", 64), ("m34c", 48), ("m4r", 64)):
            addrs = sorted(set(hits[kind]))
            run = [addrs[0]] if addrs else []
            runs = []
            for a in addrs[1:]:
                if a - run[-1] == stride:
                    run.append(a)
                else:
                    runs.append(run)
                    run = [a]
            if run:
                runs.append(run)
            runs = [r for r in runs if len(r) >= 8]
            runs.sort(key=len, reverse=True)
            for r in runs[:15]:
                self.mat_runs.append((kind, r[0], len(r)))
                lines.append(f"  {kind} run of {len(r):4d} at {r[0]:#014x} guest={self.guest_of(r[0])}")
        return "\n".join(lines)

    def cmd_chain(self, where="host", chunk_mib="8"):
        """Find Link's cap chain (Ph_Cap_1..7) by its joint spacing ratios, like tools/find_cloth_chain.py does in
        guest memory, but over the recomp's OWN memory (where="host": everything outside the guest window, e.g. the
        Vulkan upload buffers the final bone matrices may only exist in) or everywhere (where="all"). Read-only."""
        self.need()
        import importlib.util
        spec = importlib.util.spec_from_file_location("fcc", Path(__file__).resolve().parent / "find_cloth_chain.py")
        fcc = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(fcc)
        step = int(chunk_mib) << 20
        overlap = 4096
        guest_lo, guest_hi = 0x100000000000, 0x110000000000
        t0 = time.time()
        hits, scanned, regions = [], 0, 0
        for base, size, prot, typ in self.proc.regions(writable_only=False):
            if where == "host" and base < guest_hi and base + size > guest_lo:
                continue
            regions += 1
            for pos in range(0, size, step):
                n = min(step + overlap, size - pos) & ~3
                f = self.proc.read_np(base + pos, n)
                if f is None or len(f) < 64:
                    continue
                scanned += n
                for name, i, d0 in fcc.scan_chunk(f):
                    hits.append({"addr": hex(base + pos + 4 * i), "layout": name, "first_seg": round(d0, 5),
                                 "prot": hex(prot), "type": hex(typ)})
            if regions % 200 == 0:
                print(f"  chain: {regions} regions, {scanned >> 20} MiB, {len(hits)} hits, {time.time() - t0:.0f} s",
                      flush=True)
        seen, uniq = set(), []
        for h in hits:
            if h["addr"] not in seen:
                seen.add(h["addr"]); uniq.append(h)
        (SCAN_DIR / f"chain_{where}_hits.json").write_text(json.dumps(uniq, indent=1))
        near = [h for h in uniq if abs(h["first_seg"] - 0.1) < 0.005 or abs(h["first_seg"] - 10.0) < 0.5
                or abs(h["first_seg"] - 7.0) < 0.35]
        lines = [f"chain ({where}): {regions} regions, {scanned >> 20} MiB in {time.time() - t0:.0f} s; {len(uniq)} hits, "
                 f"{len(near)} with a metre/cm/Skyrim-unit first segment (saved chain_{where}_hits.json)"]
        lines += [f"  {h}" for h in near[:60]]
        return "\n".join(lines)

    def cmd_count(self):
        return f"{self.total():,} candidates"

    def _rows(self, limit, only_triples=False):
        rows = []
        for base, idx, last in self.cands:
            sel = idx
            if only_triples:
                s = set(idx.tolist()) if len(idx) < 2_000_000 else None
                if s is None:
                    continue
                sel = np.array([i for i in idx.tolist() if i + 1 in s and i + 2 in s], dtype=np.uint32)
            for i in sel[: max(0, limit - len(rows))].tolist():
                host = base + i * 4
                v = self.proc.read_np(host, 12)
                vals = ", ".join(f"{x:.3f}" for x in v) if v is not None else "?"
                rows.append(f"{host:#014x} guest={self.guest_of(host)}  [{vals}]")
            if len(rows) >= limit:
                break
        return "\n".join(rows) if rows else "(none)"

    def cmd_list(self, n="40"):
        self.need()
        return self._rows(int(n))

    def cmd_triples(self, n="40"):
        self.need()
        return self._rows(int(n), only_triples=True)

    def cmd_peek(self, addr, n="16"):
        self.need()
        a = self.parse_addr(addr)
        raw = self.proc.read(a, int(n) * 4)
        if raw is None:
            return "unreadable"
        f = np.frombuffer(raw, dtype=np.float32)
        u = np.frombuffer(raw, dtype=np.uint32)
        return "\n".join(f"{a + 4 * i:#014x} +{4 * i:#05x}  {f[i]: .5g}  {u[i]:#010x}" for i in range(len(f)))

    def cmd_watch(self, addr, secs="3"):
        self.need()
        a = self.parse_addr(addr)
        lines = []
        end = time.time() + float(secs)
        while time.time() < end:
            v = self.proc.read_np(a, 12)
            lines.append(f"{time.time():.2f}  " + (", ".join(f"{x:.3f}" for x in v) if v is not None else "?"))
            time.sleep(0.1)
        return "\n".join(lines)

    def cmd_save(self, name):
        arrays = {}
        for k, (base, idx, last) in enumerate(self.cands):
            arrays[f"b{k}"] = np.array([base], dtype=np.uint64)
            arrays[f"i{k}"] = idx
            arrays[f"v{k}"] = last
        np.savez(SCAN_DIR / f"{name}.npz", **arrays)
        return f"saved {self.total():,} candidates to work/scan/{name}.npz"

    def cmd_load(self, name):
        z = np.load(SCAN_DIR / f"{name}.npz")
        n = len([k for k in z.files if k.startswith("b")])
        self.cands = [(int(z[f"b{k}"][0]), z[f"i{k}"], z[f"v{k}"]) for k in range(n)]
        return f"loaded {self.total():,} candidates"

    def handle(self, line: str) -> str:
        parts = line.split()
        if not parts:
            return ""
        fn = getattr(self, f"cmd_{parts[0]}", None)
        if not fn:
            return f"unknown command {parts[0]}"
        return fn(*parts[1:])


def serve():
    SCAN_DIR.mkdir(parents=True, exist_ok=True)
    for f in (CMD_FILE, OUT_FILE):
        f.unlink(missing_ok=True)
    sc = Scanner()
    print("scanner serving; commands via", CMD_FILE, flush=True)
    while True:
        if CMD_FILE.exists():
            try:
                req = json.loads(CMD_FILE.read_text())
            except (json.JSONDecodeError, OSError):
                time.sleep(0.05)
                continue
            CMD_FILE.unlink(missing_ok=True)
            line = req.get("cmd", "")
            if line == "quit":
                OUT_FILE.write_text(json.dumps({"id": req.get("id"), "out": "bye"}))
                return
            try:
                out = sc.handle(line)
            except Exception:
                out = "ERROR\n" + traceback.format_exc()
            tmp = OUT_FILE.with_suffix(".tmp")
            tmp.write_text(json.dumps({"id": req.get("id"), "out": out}))
            os.replace(tmp, OUT_FILE)
            print(f"> {line}\n{out}", flush=True)
        time.sleep(0.05)


def send(line: str, timeout: float = 600):
    rid = f"{time.time_ns()}"
    tmp = CMD_FILE.with_suffix(".tmp")
    tmp.write_text(json.dumps({"id": rid, "cmd": line}))
    os.replace(tmp, CMD_FILE)
    end = time.time() + timeout
    while time.time() < end:
        if OUT_FILE.exists():
            try:
                res = json.loads(OUT_FILE.read_text())
            except (json.JSONDecodeError, OSError):
                res = None
            if res and res.get("id") == rid:
                print(res["out"])
                return
        time.sleep(0.05)
    print("timeout waiting for the scanner (is 'serve' running?)")


if __name__ == "__main__":
    if len(sys.argv) >= 2 and sys.argv[1] == "serve":
        serve()
    elif len(sys.argv) >= 3 and sys.argv[1] == "send":
        send(" ".join(sys.argv[2:]))
    else:
        print(__doc__)
