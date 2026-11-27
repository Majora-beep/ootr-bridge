"""Small helpers for reading/writing Skyrim SE plugin records (uncompressed output)."""
import struct, zlib

def subrecords(body):
    i, out, big = 0, [], None
    while i < len(body):
        sig = bytes(body[i:i+4]); size = struct.unpack_from('<H', body, i+4)[0]
        if sig == b'XXXX':
            big = struct.unpack_from('<I', body, i+6)[0]; i += 10; continue
        if big is not None: size, big = big, None
        out.append([sig, bytes(body[i+6:i+6+size])]); i += 6 + size
    return out

def pack_subs(subs):
    out = b''
    for s, v in subs:
        if len(v) > 0xFFFF:
            out += b'XXXX' + struct.pack('<HI', 4, len(v)) + s + struct.pack('<H', 0) + v
        else:
            out += s + struct.pack('<H', len(v)) + v
    return out

def iter_records(data, want=None):
    """yield (sig, flags, formid, header_bytes, body_bytes_decompressed) for every record."""
    def walk(off, end):
        while off < end:
            t = data[off:off+4]; size = struct.unpack_from('<I', data, off+4)[0]
            if t == b'GRUP':
                yield from walk(off+24, off+size); off += size; continue
            flags, fid = struct.unpack_from('<II', data, off+8)
            if want is None or t in want:
                body = data[off+24:off+24+size]
                if flags & 0x40000: body = zlib.decompress(body[4:])
                yield t, flags, fid, bytes(data[off:off+24]), body
            off += 24 + size
    hsize = struct.unpack_from('<I', data, 4)[0]
    yield from walk(24 + hsize, len(data))

def edid(subs):
    return next((v[:-1].decode('cp1252') for s, v in subs if s == b'EDID'), '')
