"""The OoTBridge Safe Field's floor: replace Hyrule Field's baked collision with one flat plane (no objects, no hills).

Hyrule Field's collision lives in romfs/Phive/StaticCompoundBody/HyruleField/HyruleField_<Age>_X<i>_Z<j>
.Nin_Ounce_NVN2.bphsc.zs (16 x 16 chunks of 250 m from -2000 to +2000, per age; Phive header + Havok tagfile, zstd
with the zs.zsdic dictionary). Findings 2026-11-22: 208 of the 256 adult chunks (the outer ring) are one template
(the map's empty outer ground, origin height 0) that differs between chunks only in its name and its origin, stored
twice as x, y, z floats. Every chunk is rebuilt from that template with its own name and origin, and the origin's y
raised to the floor height, so the whole field is one flat floor with nothing on it. Child chunks are identical to
adult ones except the name. The field's spawn points (StartPos) are moved just above the floor.

    python -I tools/make_flat_collision.py [floor height m] [out mod dir]      (default 150.4 m)
"""
from __future__ import annotations

import importlib.util
import re
import struct
import sys
from pathlib import Path

import zstandard as zstd

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("oot_banc", HERE / "oot_banc.py")
B = importlib.util.module_from_spec(spec)
spec.loader.exec_module(B)

SRC = B.ROMFS / "Phive" / "StaticCompoundBody" / "HyruleField"
SUFFIX = ".Nin_Ounce_NVN2.bphsc.zs"
TEMPLATE_SIZE = 218032
CHUNK, ORIGIN = 250.0, -2000.0


def origin_of(i: int, j: int) -> tuple[float, float]:
    return ORIGIN + CHUNK * i, ORIGIN + CHUNK * j


def main():
    floor = float(sys.argv[1]) if len(sys.argv) > 1 else 150.4
    out_mod = Path(sys.argv[2]) if len(sys.argv) > 2 else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    zd = B.dictionaries()["zs.zsdic"]
    dec = zstd.ZstdDecompressor(dict_data=zd)
    enc = zstd.ZstdCompressor(level=10, dict_data=zd)
    # one template per name length, with x != z so the two origin fields can be told apart
    templates = {}
    for p in sorted(SRC.glob(f"HyruleField_Adult_*{SUFFIX}")):
        name = p.name[: -len(SUFFIX)]
        m = re.fullmatch(r"HyruleField_Adult_X(\d+)_Z(\d+)", name)
        i, j = int(m.group(1)), int(m.group(2))
        if i == j or len(name) in templates:
            continue
        raw = dec.decompress(p.read_bytes(), max_output_size=64 << 20)
        if len(raw) != TEMPLATE_SIZE:
            continue
        x, z = origin_of(i, j)
        fx = [mm.start() for mm in re.finditer(re.escape(struct.pack("<f", x)), raw)]
        fz = [mm.start() for mm in re.finditer(re.escape(struct.pack("<f", z)), raw)]
        pairs = [(a, a + 8) for a in fx if a + 8 in fz]  # x, y, z laid out as three floats
        if len(pairs) != 2 or raw.count(name.encode()) != 1:
            continue
        templates[len(name)] = (name, raw, pairs)
    print("templates:", {k: (v[0], [hex(a) for a, _ in v[2]]) for k, v in templates.items()})
    out_dir = out_mod / "romfs" / "Phive" / "StaticCompoundBody" / "HyruleField"
    out_dir.mkdir(parents=True, exist_ok=True)
    written = 0
    for age in ("Adult", "Child"):
        for i in range(16):
            for j in range(16):
                target = f"HyruleField_{age}_X{i}_Z{j}"
                if not (SRC / f"{target}{SUFFIX}").exists():
                    continue
                tname, traw, pairs = templates[len(target)]
                data = bytearray(traw.replace(tname.encode(), target.encode()))
                x, z = origin_of(i, j)
                for ox, oz in pairs:
                    struct.pack_into("<3f", data, ox, x, floor, z)
                (out_dir / f"{target}{SUFFIX}").write_bytes(enc.compress(bytes(data)))
                written += 1
    print(f"{written} collision chunks written (flat floor at {floor} m) -> {out_dir}")

    # spawn points just above the floor
    for kind in ("Static", "Dynamic"):
        path = B.banc_path("HyruleField", "Adult", kind, root=out_mod / "romfs")
        doc, _ = B.load(path)
        moved = 0
        for a in doc["Actors"]:
            if B.name_of(a).startswith("StartPos") and "Translate" in a:
                t = a["Translate"]
                a["Translate"] = type(t)([t[0], type(t[1])(floor + 0.5), t[2]])
                moved += 1
        B.save(doc, path)
        print(f"{kind}: {moved} spawn points moved to {floor + 0.5} m")


if __name__ == "__main__":
    main()
