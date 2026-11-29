"""Read-only watcher of the remake's GameData while OoT runs: prints every Enum, String64, Int and Bool record that
changes, by name where the name is known (user, 2026-11-29: an item put on OoT's RT by the bridge doesn't change OoT's
own RT icon, though the same write switched it on 2026-11-25 - this shows what OoT's own item menu changes when an item
is equipped there, so the bridge can write the same).

    python -I tools/gamedata_watch.py [seconds]      (default 300; needs Longshot running with the control bridge)

Never writes. Uses the reader's own table search (ItemWatch._setup / _locate) without starting the reader's threads or
touching its shared memory block, over its own pipe connection.
"""
from __future__ import annotations

import base64
import importlib.util
import json
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def main() -> None:
    secs = float(sys.argv[1]) if len(sys.argv) > 1 else 300.0
    rd = load("ootbridge_reader_mod", HERE / "ootbridge_reader.py")
    lc = load("longshot_control", HERE / "longshot_control.py")
    mm3 = load("oot_enum_find", HERE / "oot_enum_find.py").mm3
    doc = load("gamedata_names", HERE / "gamedata_names.py").load_list()
    names = json.loads((HERE.parent / "work" / "items" / "gamedata_names.json").read_text())
    extra = {"String64": {9273100: "PlayerStatus.EquipArmor", 3073168380: "PlayerStatus.EquipOcarina",
                          3506939997: "PlayerStatus.EquipBoot"}}

    def name_of(typ: str, h: int) -> str:
        return names.get(typ, {}).get(str(h)) or extra.get(typ, {}).get(h) or f"{typ}#{h}"

    w = rd.ItemWatch.__new__(rd.ItemWatch)  # no __init__: no threads, no shared memory
    w._setup()
    c = lc.Control()
    w._locate(c)
    b = w.bases
    data = doc["Data"]
    hashes = {t: [int(e["Hash"]) & 0xFFFFFFFF for e in data[t]] for t in ("Bool", "Int", "Enum", "String64")}
    enum_vals = [{mm3(str(v).encode()): str(v) for v in e.get("RawValues", [])} for e in data["Enum"]]
    lo_e, hi_e = b["Enum"][0], b["Enum"][-1] + 0x40
    print(f"watching {secs:.0f} s: Bool {b['Bool']:#x} x{len(hashes['Bool'])}, Int {b['Int']:#x} x{len(hashes['Int'])}, "
          f"Enum {lo_e:#x}..{hi_e:#x} x{len(b['Enum'])}, String64 {b['String64']:#x} x{len(hashes['String64'])}", flush=True)

    def read(addr: int, size: int) -> bytes:
        out = bytearray()
        while size > 0:
            n = min(size, 0x100000)
            r = c.call("mem_read", addr=addr, size=n, format="base64")
            if not r.get("ok"):
                raise OSError(r.get("message"))
            out += base64.b64decode(r["data"])
            addr += n
            size -= n
        return bytes(out)

    def snap() -> dict:
        s = {}
        bools = read(b["Bool"], len(hashes["Bool"]) * 24)
        for i in range(len(hashes["Bool"])):
            s[("Bool", i)] = bools[i * 24 + 0x16]
        ints = read(b["Int"], len(hashes["Int"]) * 40)
        for i in range(len(hashes["Int"])):
            s[("Int", i)] = struct.unpack_from("<i", ints, i * 40 + 0x1C)[0]
        enums = read(lo_e, hi_e - lo_e)
        for i, a in enumerate(b["Enum"]):
            s[("Enum", i)] = struct.unpack_from("<I", enums, a - lo_e + 0x1C)[0]  # value hash (+0x20 its copy; 0x38-byte records)
        if b.get("String64"):
            ss = read(b["String64"], len(hashes["String64"]) * 264)
            for i in range(len(hashes["String64"])):
                s[("String64", i)] = ss[i * 264 + 0x74:i * 264 + 0x74 + 64].split(b"\0")[0].decode("ascii", "replace")
        return s

    def show(typ: str, i: int, v) -> str:
        if typ == "Enum":
            return enum_vals[i].get(v, f"{v:#x}")
        return repr(v)

    prev = snap()
    seen: dict = {}
    end = time.time() + secs
    while time.time() < end:
        time.sleep(0.25)
        try:
            cur = snap()
        except OSError as e:
            print("read failed:", e, flush=True)
            time.sleep(1.0)
            continue
        changes = [(k, prev[k], v) for k, v in cur.items() if prev.get(k) != v]
        for (typ, i), old, new in changes:
            # a record that keeps changing (timers, counters) is muted after 12 changes
            seen[(typ, i)] = seen.get((typ, i), 0) + 1
            if seen[(typ, i)] > 12:
                continue
            if seen[(typ, i)] == 12:
                print(f"           ({name_of(typ, hashes[typ][i])} keeps changing: muted)", flush=True)
            print(f"{time.strftime('%H:%M:%S')} {typ:8s} {name_of(typ, hashes[typ][i])}: {show(typ, i, old)} -> "
                  f"{show(typ, i, new)}", flush=True)
        prev = cur


if __name__ == "__main__":
    main()
