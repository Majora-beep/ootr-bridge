"""Dump subrecords of selected records from a Skyrim SE plugin (read-only).
usage: python -I esp_dump.py <plugin> <SIG> <editor id or formid hex> [...]"""
import struct, sys, zlib
path, sig = sys.argv[1], sys.argv[2].encode()
wanted = set(sys.argv[3:])
data = open(path, 'rb').read()
def subrecords(buf):
    i, out, big = 0, [], None
    while i < len(buf):
        s, size = buf[i:i+4], struct.unpack_from('<H', buf, i+4)[0]
        if s == b'XXXX':
            big = struct.unpack_from('<I', buf, i+6)[0]; i += 10; continue
        if big is not None: size, big = big, None
        out.append((s.decode('latin1'), buf[i+6:i+6+size])); i += 6 + size
    return out
def walk(off, end):
    while off < end:
        t = data[off:off+4]
        size = struct.unpack_from('<I', data, off+4)[0]
        if t == b'GRUP':
            label = data[off+8:off+12]
            if struct.unpack_from('<I', data, off+12)[0] != 0 or label == sig:
                walk(off+24, off+size)
            off += size; continue
        flags, fid = struct.unpack_from('<II', data, off+8)
        body = data[off+24:off+24+size]
        if t == sig:
            if flags & 0x40000: body = zlib.decompress(body[4:])
            subs = subrecords(body)
            edid = next((v[:-1].decode('latin1') for k, v in subs if k == 'EDID'), '')
            if edid in wanted or ('%08X' % fid) in wanted:
                print(f'== {t.decode()} {fid:08X} {edid} flags={flags:08X}')
                for k, v in subs:
                    txt = v[:-1].decode('latin1') if (v.endswith(b'\0') and all(32 <= c < 127 for c in v[:-1]) and len(v) > 1) else v[:24].hex()
                    print(f'   {k} {len(v):5d}  {txt}')
        off += 24 + size
walk(0, len(data))
