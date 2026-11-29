"""Name the OoTBridgeSkyrim.dll offsets in the CRASH lines of OoTBridgeSkyrim.log (crash_report.inl).

    python -I tools/symbolize_crash.py [log] [dll]

Defaults: the SKSE log folder's OoTBridgeSkyrim.log and bridge/skyrim-adapter/build/Release/OoTBridgeSkyrim.dll (its
PDB beside it; it must be the build that was deployed). Uses the Windows SDK's dbghelp.dll (else System32's); other modules are printed as they are.
"""
import ctypes
import ctypes.wintypes as wt
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOG = os.path.join(os.path.expanduser("~"), "Documents", "My Games", "Skyrim Special Edition", "SKSE",
                   "OoTBridgeSkyrim.log")
DLL = os.path.join(ROOT, "bridge", "skyrim-adapter", "build", "Release", "OoTBridgeSkyrim.dll")
BASE = 0x10000000


class SYMBOL_INFOW(ctypes.Structure):
    _fields_ = [("SizeOfStruct", wt.ULONG), ("TypeIndex", wt.ULONG), ("Reserved", ctypes.c_uint64 * 2),
                ("Index", wt.ULONG), ("Size", wt.ULONG), ("ModBase", ctypes.c_uint64), ("Flags", wt.ULONG),
                ("Value", ctypes.c_uint64), ("Address", ctypes.c_uint64), ("Register", wt.ULONG),
                ("Scope", wt.ULONG), ("Tag", wt.ULONG), ("NameLen", wt.ULONG), ("MaxNameLen", wt.ULONG),
                ("Name", wt.WCHAR * 1024)]


class IMAGEHLP_LINEW64(ctypes.Structure):
    _fields_ = [("SizeOfStruct", wt.DWORD), ("Key", ctypes.c_void_p), ("LineNumber", wt.DWORD),
                ("FileName", wt.LPWSTR), ("Address", ctypes.c_uint64)]


def main():
    log = sys.argv[1] if len(sys.argv) > 1 else LOG
    dll = sys.argv[2] if len(sys.argv) > 2 else DLL
    # The Windows SDK's dbghelp reads current PDBs; System32's older one may load only the exports.
    kits = os.path.join(os.environ.get("ProgramFiles(x86)", ""), "Windows Kits", "10", "Debuggers", "x64", "dbghelp.dll")
    dh = ctypes.WinDLL(kits if os.path.exists(kits) else os.path.join(os.environ["SystemRoot"], "System32", "dbghelp.dll"))
    proc = wt.HANDLE(0x4F4F54)  # any unique value: no live process is read
    dh.SymSetOptions(0x2 | 0x10 | 0x200)  # UNDNAME | LOAD_LINES | FAIL_CRITICAL_ERRORS
    if not dh.SymInitializeW(proc, ctypes.c_wchar_p(os.path.dirname(dll)), False):
        sys.exit("SymInitialize failed")
    dh.SymLoadModuleExW.restype = ctypes.c_uint64
    dh.SymLoadModuleExW.argtypes = [wt.HANDLE, wt.HANDLE, wt.LPCWSTR, wt.LPCWSTR, ctypes.c_uint64, wt.DWORD,
                                    ctypes.c_void_p, wt.DWORD]
    # The PDB loaded by name: the DLL's debug record names "%%%OoTBridgeSkyrim.pdb%%%" (CMake's /PDBALTPATH:%_PDB%
    # comes out escaped), so a search from the DLL never finds it.
    pdb = os.path.splitext(dll)[0] + ".pdb"
    if not dh.SymLoadModuleExW(proc, None, pdb, None, BASE, 0x4000000, None, 0):
        sys.exit("SymLoadModuleEx failed for " + dll)

    def name(rva):
        sym = SYMBOL_INFOW()
        sym.SizeOfStruct = 88  # sizeof(SYMBOL_INFOW) in C, with its one-character Name
        sym.MaxNameLen = 1024
        disp = ctypes.c_uint64()
        out = "?"
        if dh.SymFromAddrW(proc, ctypes.c_uint64(BASE + rva), ctypes.byref(disp), ctypes.byref(sym)):
            out = f"{sym.Name}+0x{disp.value:X}"
        line = IMAGEHLP_LINEW64()
        line.SizeOfStruct = ctypes.sizeof(IMAGEHLP_LINEW64)
        d32 = wt.DWORD()
        if dh.SymGetLineFromAddrW64(proc, ctypes.c_uint64(BASE + rva), ctypes.byref(d32), ctypes.byref(line)):
            out += f"  ({os.path.basename(line.FileName)}:{line.LineNumber})"
        return out

    for raw in open(log, encoding="utf-8", errors="replace"):
        if "CRASH:" not in raw:
            continue
        print(raw.rstrip())
        for m in re.finditer(r"OoTBridgeSkyrim\.dll\+0x([0-9A-Fa-f]+)", raw):
            print("        ->", name(int(m.group(1), 16)))
        if "this DLL's addresses" in raw:
            for m in re.finditer(r"\+0x([0-9A-Fa-f]+)", raw):
                print(f"        +0x{m.group(1)} ->", name(int(m.group(1), 16)))


if __name__ == "__main__":
    main()
