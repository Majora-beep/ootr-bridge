"""Name the remake's GameData flags: collect every identifier-like string in the romfs (game logic, AI, UI, sequences
and actor packs refer to flags by name), hash each with murmur3 and match it against GameDataList's flag hashes.

Output work/items/gamedata_names.json: {type: {hash: name}} for every flag whose name turned up.
    python -I tools/gamedata_names.py
"""
from __future__ import annotations

import json
import re
import sys
import time
from pathlib import Path

import oead
import zstandard as zstd

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import oot_banc  # noqa: E402
from oot_enum_find import mm3  # noqa: E402

import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
ROMFS = (_OOTR_GAME / r"romfs")
SKIP = {"Model", "Tex", "Sound", "Movie", "TerrainArc", "Phive", "Bake", "Shader", "Foliage", "Voice", "Font2",
        "PreComputedCulling", "Layout2Shader", "Effect", "Env", "agl", "gsys"}
OUT = HERE.parent / "work" / "items" / "gamedata_names.json"
WORD = re.compile(rb"[A-Za-z_][A-Za-z0-9_.\[\]]{2,80}")


def load_list():
    p = ROMFS / "GameData" / "GameDataList.Product.110.byml.zs"
    raw = bytearray(zstd.ZstdDecompressor(dict_data=oot_banc._dict_for(p.name)).decompress(p.read_bytes(),
                                                                                           max_output_size=512 << 20))
    raw[3] = 4
    return oead.byml.from_binary(bytes(raw))


def main() -> None:
    doc = load_list()
    want: dict[int, str] = {}
    for typ, entries in doc["Data"].items():
        for e in entries:
            h = e["Hash"]
            want[int(h) & 0xFFFFFFFF] = typ
    words: set[bytes] = set()
    t = time.perf_counter()
    nfiles = 0
    for p in ROMFS.rglob("*"):
        if not p.is_file() or p.relative_to(ROMFS).parts[0] in SKIP or p.stat().st_size > 64 << 20:
            continue
        data = p.read_bytes()
        if p.name.endswith(".zs"):
            try:
                data = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for(p.name)).decompress(data, max_output_size=256 << 20)
            except Exception:
                try:
                    data = zstd.ZstdDecompressor().decompress(data, max_output_size=256 << 20)
                except Exception:
                    continue
        words.update(WORD.findall(data))
        nfiles += 1
    print(f"{nfiles} files, {len(words)} distinct strings ({time.perf_counter() - t:.0f} s)")
    # also every dotted/underscored suffix and prefix piece (flags are often built as "A.B.C")
    extra = set()
    for w in words:
        parts = re.split(rb"[.]", w)
        for i in range(len(parts)):
            for j in range(i + 1, len(parts) + 1):
                extra.add(b".".join(parts[i:j]))
    words |= extra
    found: dict[str, dict[str, str]] = {}
    for w in words:
        h = mm3(w)
        if h in want:
            found.setdefault(want[h], {})[str(h)] = w.decode("ascii", "replace")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(found, indent=1, sort_keys=True))
    for typ, m in sorted(found.items()):
        print(typ, len(m), "of", sum(1 for v in want.values() if v == typ))


if __name__ == "__main__":
    main()
