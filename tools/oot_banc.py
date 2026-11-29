"""Read and write the OoT remake's Banc scene placement files (romfs/Banc/<Scene>/<Scene>_<Age>_<Static|Dynamic>.bcett.byml.zs).

Same engine family as Tears of the Kingdom: zstd-compressed BYML using dictionaries from romfs/Pack/ZsDic.pack.zs.
Needs `oead` and `zstandard` (pip).

    python -I tools/oot_banc.py summary HyruleField Adult        # actor counts by type, per file
    python -I tools/oot_banc.py dump HyruleField Adult Dynamic   # every actor: name, position, hash
"""
from __future__ import annotations

import collections
import sys
from pathlib import Path

import oead
import zstandard as zstd

import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
GAME = _OOTR_GAME
ROMFS = GAME / "romfs"


def dictionaries() -> dict[str, zstd.ZstdCompressionDict]:
    raw = zstd.ZstdDecompressor().decompress((ROMFS / "Pack" / "ZsDic.pack.zs").read_bytes(), max_output_size=64 << 20)
    sarc = oead.Sarc(raw)
    return {f.name: zstd.ZstdCompressionDict(bytes(f.data)) for f in sarc.get_files()}


_DICTS = None


def _dict_for(name: str):
    global _DICTS
    if _DICTS is None:
        _DICTS = dictionaries()
    for key in ("bcett.byml.zsdic", "zs.zsdic"):
        if name.endswith(".bcett.byml.zs") and key == "bcett.byml.zsdic" and key in _DICTS:
            return _DICTS[key]
    return _DICTS.get("zs.zsdic")


def banc_path(scene: str, age: str, kind: str, root: Path = ROMFS) -> Path:
    return root / "Banc" / scene / f"{scene}_{age}_{kind}.bcett.byml.zs"


def load(path: Path):
    d = _dict_for(path.name)
    raw = bytearray(zstd.ZstdDecompressor(dict_data=d).decompress(path.read_bytes(), max_output_size=256 << 20))
    # BYML v7 (TotK engine). oead reads up to v4; these files use no v5+ node types (round trip checked
    # 2026-11-22: identical size and equal documents), so they are read as v4 and written back stamped v7.
    assert raw[:2] == b"YB" and raw[2] in (4, 7), raw[:4]
    raw[2] = 4
    return oead.byml.from_binary(bytes(raw)), bytes(raw)


def save(doc, path: Path, version: int = 7):
    d = _dict_for(path.name)
    raw = bytearray(oead.byml.to_binary(doc, big_endian=False, version=4))
    raw[2] = version
    raw = bytes(raw)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(zstd.ZstdCompressor(level=19, dict_data=d).compress(raw))
    return len(raw)


def actors(doc):
    return list(doc.get("Actors", [])) if hasattr(doc, "get") else []


def name_of(a) -> str:
    return str(a.get("Gyaml", "?"))


def pos_of(a):
    t = a.get("Translate")
    return [float(x) for x in t] if t is not None else None


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return
    cmd, scene, age = sys.argv[1:4]
    kinds = [sys.argv[4]] if len(sys.argv) > 4 else ["Static", "Dynamic"]
    for kind in kinds:
        p = banc_path(scene, age, kind)
        doc, raw = load(p)
        acts = actors(doc)
        print(f"== {p.name}: {len(raw)} bytes, top-level keys {list(doc.keys())}, {len(acts)} actors")
        if cmd == "summary":
            prefix = collections.Counter(name_of(a).split("_")[0] for a in acts)
            print("  by prefix:", dict(prefix.most_common()))
            print("  names:", sorted(collections.Counter(name_of(a) for a in acts).items(), key=lambda t: -t[1])[:80])
        elif cmd == "dump":
            for a in acts:
                p_ = pos_of(a)
                print(f"  {name_of(a):48s} {[round(x, 1) for x in p_] if p_ else '-':>28}  keys {sorted(a.keys())}")


if __name__ == "__main__":
    main()
