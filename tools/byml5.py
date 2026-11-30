"""Minimal reader for the remake's BYML v5+ files (oead stops at v4), e.g. Effect/*.vsetb.byml.

    python -I tools/byml5.py <file.byml> [max depth]    prints the tree (binary blobs as <bytes n>)
    from byml5 import load; tree = load(data)

Node types: A0 string, A1 binary, A2 binary + alignment, C0 array, C1 hash, C2 string table, D0 bool, D1 int,
D2 float, D3 uint, D4 int64, D5 uint64, D6 double, FF null; 20/21 hash dictionaries (key hash -> value) as dicts
keyed by the hash. Unknown types come back as ("?type", raw value).
"""
from __future__ import annotations

import struct
import sys


class Reader:
    def __init__(self, d: bytes):
        self.d = d
        if d[:2] != b"YB":
            raise ValueError("not a little-endian BYML")
        self.version = struct.unpack_from("<H", d, 2)[0]
        kt, st, root = struct.unpack_from("<III", d, 4)
        self.keys = self.strtab(kt) if kt else []
        self.strs = self.strtab(st) if st else []
        self.root = self.node(d[root], root) if root else None

    def u32(self, o):
        return struct.unpack_from("<I", self.d, o)[0]

    def strtab(self, o):
        assert self.d[o] == 0xC2, hex(self.d[o])
        n = self.u32(o) >> 8
        offs = struct.unpack_from(f"<{n + 1}I", self.d, o + 4)
        out = []
        for k in range(n):
            s = self.d[o + offs[k]:o + offs[k + 1]]
            out.append(s.split(b"\0", 1)[0].decode("utf-8", "replace"))
        return out

    def value(self, t, raw):
        d = self.d
        if t == 0xA0:
            return self.strs[raw]
        if t == 0xA1:
            n = self.u32(raw)
            return bytes(d[raw + 4:raw + 4 + n])
        if t == 0xA2:
            n = self.u32(raw)
            return bytes(d[raw + 8:raw + 8 + n])
        if t in (0xC0, 0xC1, 0x20, 0x21):
            return self.node(t, raw)
        if t == 0xD0:
            return bool(raw)
        if t == 0xD1:
            return struct.unpack("<i", struct.pack("<I", raw))[0]
        if t == 0xD2:
            return struct.unpack("<f", struct.pack("<I", raw))[0]
        if t == 0xD3:
            return raw
        if t == 0xD4:
            return struct.unpack_from("<q", d, raw)[0]
        if t == 0xD5:
            return struct.unpack_from("<Q", d, raw)[0]
        if t == 0xD6:
            return struct.unpack_from("<d", d, raw)[0]
        if t == 0xFF:
            return None
        return (f"?{t:02X}", raw)

    def node(self, t, o):
        d = self.d
        assert d[o] == t, (hex(d[o]), hex(t), o)
        n = self.u32(o) >> 8
        if t == 0xC0:
            types = d[o + 4:o + 4 + n]
            vo = o + 4 + ((n + 3) & ~3)
            return [self.value(types[i], self.u32(vo + 4 * i)) for i in range(n)]
        if t == 0xC1:
            out = {}
            for i in range(n):
                e = o + 4 + 8 * i
                k = self.u32(e) & 0xFFFFFF
                out[self.keys[k]] = self.value(d[e + 3], self.u32(e + 4))
            return out
        if t in (0x20, 0x21):  # hash dictionaries: (hash, value) pairs, then the value types
            hs = 4 if t == 0x20 else 8
            es = hs + 4
            types = d[o + 4 + es * n:o + 4 + es * n + n]
            out = {}
            for i in range(n):
                e = o + 4 + es * i
                h = struct.unpack_from("<I" if hs == 4 else "<Q", d, e)[0]
                out[f"#{h:x}"] = self.value(types[i], self.u32(e + hs))
            return out
        raise ValueError(f"node type {t:02X}")


def load(data: bytes):
    return Reader(data).root


def show(n, ind=0, depth=0, maxdepth=99):
    pad = "  " * ind
    if isinstance(n, dict):
        items = n.items()
    elif isinstance(n, list):
        items = ((f"[{i}]", v) for i, v in enumerate(n))
    else:
        print(pad + repr(n)[:200])
        return
    for k, v in items:
        if isinstance(v, bytes):
            print(f"{pad}{k}: <bytes {len(v)}> {v[:12]!r}")
        elif isinstance(v, (dict, list)):
            print(f"{pad}{k}: ({'dict' if isinstance(v, dict) else 'list'} {len(v)})")
            if depth < maxdepth:
                show(v, ind + 1, depth + 1, maxdepth)
        else:
            print((f"{pad}{k}: {v!r}")[:200])


if __name__ == "__main__":
    data = open(sys.argv[1], "rb").read()
    show(load(data), maxdepth=int(sys.argv[2]) if len(sys.argv) > 2 else 99)
