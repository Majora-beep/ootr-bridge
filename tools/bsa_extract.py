"""Minimal Skyrim SE BSA (v105) reader with a pure-Python LZ4 frame decoder.

usage: python -I bsa_extract.py <archive.bsa> <out dir> <pattern> [pattern ...]
Patterns are case-insensitive substrings of the internal path (folder\\file).
"""
import struct
import sys
from pathlib import Path


def lz4_block(src: bytes, out: bytearray, limit: int):
    i, n = 0, len(src)
    while i < n:
        token = src[i]; i += 1
        lit = token >> 4
        if lit == 15:
            while True:
                b = src[i]; i += 1; lit += b
                if b != 255: break
        out += src[i:i + lit]; i += lit
        if i >= n: break
        off = src[i] | (src[i + 1] << 8); i += 2
        ml = token & 15
        if ml == 15:
            while True:
                b = src[i]; i += 1; ml += b
                if b != 255: break
        ml += 4
        start = len(out) - off
        if off >= ml:
            out += out[start:start + ml]
        else:
            for k in range(ml):
                out.append(out[start + k])


def lz4_frame(data: bytes) -> bytes:
    assert struct.unpack_from('<I', data, 0)[0] == 0x184D2204, 'not an LZ4 frame'
    flg, bd = data[4], data[5]
    i = 6
    if flg & 0x08: i += 8  # content size
    if flg & 0x01: i += 4  # dict id
    i += 1  # header checksum
    block_checksum = flg & 0x10
    out = bytearray()
    while True:
        size = struct.unpack_from('<I', data, i)[0]; i += 4
        if size == 0: break
        raw = size & 0x80000000
        size &= 0x7FFFFFFF
        blk = data[i:i + size]; i += size
        if raw: out += blk
        else: lz4_block(blk, out, 0)
        if block_checksum: i += 4
    return bytes(out)


def read_bsa(path: Path):
    f = open(path, 'rb')
    hdr = f.read(36)
    magic, ver, off, flags, nfold, nfile, folder_names_len, file_names_len, ftype = struct.unpack('<4sIIIIIIIH', hdr[:34])
    assert magic == b'BSA\0' and ver == 105, (magic, ver)
    compressed_default = bool(flags & 0x4)
    embed_names = bool(flags & 0x100)
    folders = []
    f.seek(off)
    for _ in range(nfold):
        _h, count, _pad, _ofs = struct.unpack('<QIIQ', f.read(24))
        folders.append(count)
    entries = []
    for count in folders:
        ln = f.read(1)[0]
        fname = f.read(ln)[:-1].decode('cp1252')
        for _ in range(count):
            _h, size, offset = struct.unpack('<QII', f.read(16))
            entries.append([fname, size, offset])
    names = f.read(file_names_len).split(b'\0')
    for e, n in zip(entries, names):
        e.append(n.decode('cp1252'))
    return f, entries, compressed_default, embed_names


def extract(f, entry, compressed_default, embed_names) -> bytes:
    folder, size, offset, name = entry
    comp = compressed_default != bool(size & 0x40000000)
    size &= 0x3FFFFFFF
    f.seek(offset)
    if embed_names:
        ln = f.read(1)[0]; f.read(ln); size -= ln + 1
    if comp:
        orig = struct.unpack('<I', f.read(4))[0]
        data = lz4_frame(f.read(size - 4))
        assert len(data) == orig, (name, len(data), orig)
        return data
    return f.read(size)


def main():
    bsa, out = Path(sys.argv[1]), Path(sys.argv[2])
    pats = [p.lower() for p in sys.argv[3:]]
    f, entries, comp, embed = read_bsa(bsa)
    for e in entries:
        full = e[0] + '\\' + e[3]
        if any(p in full.lower() for p in pats):
            data = extract(f, e, comp, embed)
            dst = out / full.replace('\\', '/')
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(data)
            print(full, len(data))


if __name__ == '__main__':
    main()
