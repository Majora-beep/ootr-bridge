"""List a Skyrim SE NIF's blocks with their NiObjectNET header (name string index, extra data refs, controller).

usage: python -I tools/nif_blocks.py <file.nif> [...]
For checking what a generated NIF really contains (2026-11-28: the first Nayru's Love crystal crashed Skyrim's loader).
"""
import struct
import sys

NET = {"NiNode", "BSFadeNode", "BSTriShape", "BSDynamicTriShape", "BSEffectShaderProperty", "BSLightingShaderProperty",
       "NiAlphaProperty"}


def blocks(path):
    d = open(path, "rb").read()
    i = d.index(b"\n") + 1
    ver, endian, user, nblocks = struct.unpack_from("<IBII", d, i)
    i += 17
    for _ in range(3):
        i += 1 + d[i]
    ntypes = struct.unpack_from("<H", d, i)[0]
    i += 2
    types = []
    for _ in range(ntypes):
        n = struct.unpack_from("<I", d, i)[0]
        types.append(d[i + 4:i + 4 + n].decode())
        i += 4 + n
    idx = struct.unpack_from(f"<{nblocks}H", d, i)
    i += 2 * nblocks
    sizes = struct.unpack_from(f"<{nblocks}I", d, i)
    i += 4 * nblocks
    nstr = struct.unpack_from("<I", d, i)[0]
    i += 8
    strs = []
    for _ in range(nstr):
        n = struct.unpack_from("<I", d, i)[0]
        strs.append(d[i + 4:i + 4 + n].decode())
        i += 4 + n
    ng = struct.unpack_from("<I", d, i)[0]
    i += 4 + 4 * ng
    out = []
    for k in range(nblocks):
        b = d[i:i + sizes[k]]
        t = types[idx[k]]
        info = ""
        if t in NET:
            o = 4 if t == "BSLightingShaderProperty" else 0  # SSE: a lighting shader starts with its shader type
            name, nextra = struct.unpack_from("<iI", b, o)
            if o + 12 + 4 * nextra > len(b):  # not the layout we expect (e.g. an effect shader nifly wrote shifted)
                out.append((k, t, sizes[k], "unreadable header", i))
                i += sizes[k]
                continue
            refs = struct.unpack_from(f"<{nextra}i", b, o + 8) if nextra < 64 else ("?",)
            ctrl = struct.unpack_from("<i", b, o + 8 + 4 * min(nextra, 64))[0]
            info = f"name {strs[name] if 0 <= name < len(strs) else name!r}, extra {list(refs)}, controller {ctrl}"
        out.append((k, t, sizes[k], info, i))
        i += sizes[k]
    return d, types, out


if __name__ == "__main__":
    for path in sys.argv[1:]:
        print(path)
        for k, t, size, info, _ in blocks(path)[2]:
            print(f"  {k:3d} {t:28s} {size:6d}  {info}")
