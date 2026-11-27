"""Reader for Havok tag files (TAG0, the 2017+ layout with TST1/TNA1/FST1/TBDY) as found in the remake's Phive files
(Phive/Cloth/*.bphcl: a "Phive" header, then TAG0). Read-only; enough to walk hclClothContainer for the cloth export
(tools/export_oot_cloth.py).

    python -I tools/havok_tag.py <file> [--types] [--item N]
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path


class Reader:
    def __init__(self, data: bytes, off: int = 0):
        self.d, self.o = data, off

    def u8(self):
        v = self.d[self.o]
        self.o += 1
        return v

    def packed(self) -> int:
        b = self.u8()
        if not b & 0x80:
            return b
        k = b >> 3
        if 0x10 <= k <= 0x17:
            v = (b << 8) | self.u8()
            return v & 0x3FFF
        if 0x18 <= k <= 0x1B:
            v = (b << 16) | (self.u8() << 8) | self.u8()
            return v & 0x1FFFFF
        if k == 0x1C:
            v = b
            for _ in range(3):
                v = (v << 8) | self.u8()
            return v & 0x7FFFFFF
        if k == 0x1D:
            v = b
            for _ in range(4):
                v = (v << 8) | self.u8()
            return v & 0x7FFFFFFFF
        if k == 0x1E:
            v = b
            for _ in range(7):
                v = (v << 8) | self.u8()
            return v & 0x7FFFFFFFFFFFFFF
        raise ValueError(f"bad packed int {b:#x} at {self.o - 1:#x}")


def chunks(d: bytes, off: int, end: int):
    while off < end:
        h = struct.unpack(">I", d[off:off + 4])[0]
        size, flags, tag = h & 0x3FFFFFFF, h >> 30, d[off + 4:off + 8].decode("latin1")
        yield tag, off + 8, off + size, flags
        if size == 0:
            return
        off += size


class Type:
    __slots__ = ("index", "name", "templates", "parent", "flags", "sub", "pointer", "version", "size", "align",
                 "tflags", "members", "interfaces", "attr")

    def __init__(self, index):
        self.index, self.name, self.templates = index, "", []
        self.parent = self.flags = self.sub = self.pointer = self.version = self.size = self.align = self.tflags = 0
        self.members, self.interfaces, self.attr = [], [], None

    def __repr__(self):
        t = ",".join(f"{n}={v}" for n, v in self.templates)
        return f"{self.name}<{t}>" if t else self.name


KIND = {0: "void", 1: "opaque", 2: "bool", 3: "string", 4: "int", 5: "float", 6: "pointer", 7: "record", 8: "array"}


class TagFile:
    def __init__(self, path: Path | str):
        d = Path(path).read_bytes()
        start = d.find(b"TAG0") - 4
        assert start >= 0, "no TAG0"
        self.d = d
        tag0 = next(chunks(d, start, len(d)))
        assert tag0[0] == "TAG0"
        parts = {}
        for tag, a, b, flags in chunks(d, tag0[1], tag0[2]):
            if tag in ("TYPE", "INDX"):
                for t2, a2, b2, _ in chunks(d, a, b):
                    parts[t2] = (a2, b2)
            else:
                parts[tag] = (a, b)
        self.sdk = d[parts["SDKV"][0]:parts["SDKV"][1]].decode("latin1")
        self.data_off = parts["DATA"][0]
        strs = lambda k: d[parts[k][0]:parts[k][1]].split(b"\0")
        self.tstr = [s.decode("latin1") for s in strs("TST1")]
        self.fstr = [s.decode("latin1") for s in strs("FST1")]
        # type names
        r = Reader(d, parts["TNA1"][0])
        n = r.packed()
        self.types = [Type(i) for i in range(n)]
        for t in self.types[1:]:
            t.name = self.tstr[r.packed()]
            for _ in range(r.packed()):
                tn = self.tstr[r.packed()]
                tv = r.packed()
                t.templates.append((tn, tv))
        # type bodies
        r = Reader(d, parts["TBDY"][0])
        end = parts["TBDY"][1]
        while r.o < end:
            ti = r.packed()
            if ti == 0:
                continue
            t = self.types[ti]
            t.parent = r.packed()
            f = r.packed()
            t.flags = f
            # flag bits (worked out from Player_Adult.bphcl): 0x01 sub-type (format), 0x02 pointer/element type,
            # 0x04 version, 0x08 size + alignment, 0x10 abstract value, 0x20 members, 0x40 interfaces, 0x80 attribute
            if f & 0x01:
                t.sub = r.packed()
            if f & 0x02:
                t.pointer = r.packed()
            if f & 0x04:
                t.version = r.packed()
            if f & 0x08:
                t.size = r.packed()
                t.align = r.packed()
            if f & 0x10:
                t.tflags = r.packed()
            if f & 0x20:
                cnt = r.packed() & 0xFFFF
                for _ in range(cnt):
                    mn = self.fstr[r.packed()]
                    mf = r.packed()
                    if mf & 0x80:  # an extra value comes first (seen on hkPackedVector3::values)
                        r.packed()
                    mo = r.packed()
                    mt = r.packed()
                    t.members.append((mn, mf, mo, mt))
            if f & 0x40:
                for _ in range(r.packed()):
                    t.interfaces.append((r.packed(), r.packed()))
            if f & 0x80:
                t.attr = self.tstr[r.packed()]
        # items
        a, b = parts["ITEM"]
        self.items = []
        for o in range(a, b, 12):
            tf, off, cnt = struct.unpack("<III", d[o:o + 12])
            self.items.append((tf & 0xFFFFFF, tf >> 24, off, cnt))

    # -- type helpers --
    def resolve(self, ti: int) -> Type:
        """The type that holds the format (typedefs/templates without a body point at their parent)."""
        t = self.types[ti]
        seen = 0
        while not (t.flags & 0x01) and t.parent and seen < 32:
            t = self.types[t.parent]
            seen += 1
        return t

    def size_of(self, ti: int) -> int:
        t = self.types[ti]
        seen = 0
        while not (t.flags & 0x08) and t.parent and seen < 32:
            t = self.types[t.parent]
            seen += 1
        return t.size

    def all_members(self, ti: int):
        chain = []
        t = self.types[ti]
        seen = 0
        while t.index and seen < 32:
            chain.append(t)
            t = self.types[t.parent] if t.parent else self.types[0]
            seen += 1
        out = []
        for t in reversed(chain):
            out.extend(t.members)
        return out

    def kind(self, ti: int) -> int:
        return self.resolve(ti).sub & 0xFF

    # -- values --
    def read(self, ti: int, off: int, depth: int = 0):
        """Decode one value of type ti at absolute file offset off."""
        rt = self.resolve(ti)
        sub = rt.sub
        k = sub & 0xF
        d = self.d
        if k == 0 or k == 1:
            if rt.members or self.all_members(ti):
                return self.read_record(ti, off, depth)
            return None
        if k == 2:
            return d[off] != 0
        if k == 3:
            idx = struct.unpack("<Q", d[off:off + 8])[0]
            return self.string_item(idx)
        if k == 4:
            size = self.size_of(ti)
            signed = bool(sub & 0x200)
            fmt = {1: "b", 2: "h", 4: "i", 8: "q"}[size]
            return struct.unpack("<" + (fmt if signed else fmt.upper()), d[off:off + size])[0]
        if k == 5:
            size = self.size_of(ti)
            return struct.unpack("<f" if size == 4 else "<d", d[off:off + size])[0]
        if k == 6:
            idx = struct.unpack("<Q", d[off:off + 8])[0]
            return ("ptr", idx)
        if k == 7:
            if sub & 0x20:  # fixed-size tuple: count in the upper bits, element type = pointer
                count = sub >> 8
                es = self.size_of(rt.pointer)
                return [self.read(rt.pointer, off + i * es, depth + 1) for i in range(count)]
            return self.read_record(ti, off, depth)
        if k == 8:
            if sub & 0x20:  # fixed-size tuple (T[N], hkVector4f...): count in the upper bits
                count = sub >> 8
                es = self.size_of(rt.pointer)
                return [self.read(rt.pointer, off + i * es, depth + 1) for i in range(count)]
            idx = struct.unpack("<Q", d[off:off + 8])[0]
            return ("array", idx, rt.pointer)
        return None

    def read_record(self, ti: int, off: int, depth: int = 0):
        rec = {"__type": self.types[ti].name}
        for name, mf, mo, mt in self.all_members(ti):
            try:
                rec[name] = self.read(mt, off + mo, depth + 1)
            except Exception as e:  # noqa: BLE001
                rec[name] = f"<{e}>"
        return rec

    def string_item(self, idx: int):
        if idx == 0 or idx >= len(self.items):
            return None
        _, _, off, cnt = self.items[idx]
        a = self.data_off + off
        return self.d[a:a + cnt].split(b"\0")[0].decode("latin1")

    def item(self, idx: int):
        """All values of an item (a list for arrays)."""
        if idx == 0 or idx >= len(self.items):
            return None
        ti, flags, off, cnt = self.items[idx]
        es = self.size_of(ti)
        base = self.data_off + off
        vals = [self.read(ti, base + i * es) for i in range(cnt)]
        return vals

    def deref(self, v):
        if isinstance(v, tuple) and v and v[0] in ("ptr", "array"):
            got = self.item(v[1])
            if v[0] == "ptr":
                return got[0] if got else None
            return got if got is not None else []
        return v


def main():
    tf = TagFile(sys.argv[1])
    print("SDK", tf.sdk, "types", len(tf.types), "items", len(tf.items))
    if "--types" in sys.argv:
        for t in tf.types[1:]:
            kind = KIND.get(t.sub & 0xF, "?") if t.flags & 1 else "-"
            print(f"{t.index:4} {t!r:60} parent {tf.types[t.parent]!r:30} kind {kind:7} sub {t.sub:#x} size {t.size} "
                  f"members {[m[0] for m in t.members]}")
    if "--item" in sys.argv:
        n = int(sys.argv[sys.argv.index("--item") + 1])
        ti, fl, off, cnt = tf.items[n]
        print("item", n, tf.types[ti], "flags", hex(fl), "count", cnt)
        for v in tf.item(n)[:4]:
            print(v)


if __name__ == "__main__":
    main()
