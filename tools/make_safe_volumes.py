"""OoTBridge Safe Field: empty Hyrule Field's Phive VolumeStats (the baked water/volume map).

Findings 2026-11-23: after the floor was flattened and the level logic removed, Link was still voided out at floor
height at fixed spots, all beside the original water pits and the ravine, all in VolumeStats chunk X4_Z4. Each
time he "hopped" (dropped into a swim) as the event began. romfs/Phive/VolumeStats/HyruleField holds a 9 x 9 grid of
500 m chunks (header ints at 0x14/0x18/0x1c = chunk origin x, y, z). 76 are empty (1158 bytes, identical except
the origin); 5 carry data, exactly over Lake Hylia and the pits/river around the spawn, with variants keyed to water
states (Dm_Awake_Water, LakeHrl ice). This is the water volume map baked from the original terrain, which the
flattening left in place. Every chunk (adult, child, presence variants) is replaced by the empty one with its own
origin.

    python -I tools/make_safe_volumes.py [out mod dir]
"""
from __future__ import annotations

import importlib.util
import io
import struct
import sys
from pathlib import Path

import zstandard as zstd

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("oot_banc", HERE / "oot_banc.py")
B = importlib.util.module_from_spec(spec)
spec.loader.exec_module(B)

SRC = B.ROMFS / "Phive" / "VolumeStats" / "HyruleField"


def main():
    out_mod = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    zd = B.dictionaries()["zs.zsdic"]
    dec = zstd.ZstdDecompressor(dict_data=zd)
    enc = zstd.ZstdCompressor(level=19, dict_data=zd)
    empty = bytearray(dec.stream_reader(io.BytesIO((SRC / "HyruleField_Adult_X0_Z0.bpvsts.zs").read_bytes())).read())
    assert len(empty) == 1158, len(empty)
    out_dir = out_mod / "romfs" / "Phive" / "VolumeStats" / "HyruleField"
    out_dir.mkdir(parents=True, exist_ok=True)
    n = emptied = 0
    for p in sorted(SRC.glob("*.bpvsts.zs")):
        raw = dec.stream_reader(io.BytesIO(p.read_bytes())).read()
        ox, oy, oz = struct.unpack_from("<3i", raw, 0x14)
        data = bytearray(empty)
        struct.pack_into("<3i", data, 0x14, ox, oy, oz)
        (out_dir / p.name).write_bytes(enc.compress(bytes(data)))
        n += 1
        emptied += len(raw) != len(empty)
    print(f"{n} volume chunks written empty ({emptied} had data) -> {out_dir}")


if __name__ == "__main__":
    main()
