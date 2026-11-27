"""Post-build fixes for OoTLink.esp (uncompressed plugin written by xEdit).

1. Self-references were saved with xEdit's load-order index (e.g. 05xxxxxx) instead of the
   plugin's own file index (01xxxxxx with one master). Rewrite them in reference subrecords.
2. Add the skin armor addon's world models (MOD2/MOD3) if missing.

usage: python -I esp_patch_oot.py <in.esp> <out.esp> <wrong index hex> <body nif path>
"""
import struct
import sys

src, dst, wrong_idx, body = sys.argv[1], sys.argv[2], int(sys.argv[3], 16), sys.argv[4]
data = bytearray(open(src, 'rb').read())
REF_SUBS = {b'LNAM', b'RNAM', b'HNAM', b'WNAM', b'HEAD', b'MODL', b'TNAM', b'RPRM'}
# preset head parts (low 24 bits): head, teeth, eyes, brows, hair
PRESET_PARTS = [0x000803, 0x000804, 0x000805, 0x000806, 0x000807]
own_idx = None


def subrecords(body):
    i, out = 0, []
    while i < len(body):
        sig = bytes(body[i:i + 4]); size = struct.unpack_from('<H', body, i + 4)[0]
        out.append([sig, bytes(body[i + 6:i + 6 + size])]); i += 6 + size
    return out


def pack(subs):
    return b''.join(s + struct.pack('<H', len(v)) + v for s, v in subs)


# header: count masters -> own index
hsize = struct.unpack_from('<I', data, 4)[0]
masters = [v for s, v in subrecords(data[24:24 + hsize]) if s == b'MAST']
own_idx = len(masters)
print('masters', [m[:-1].decode() for m in masters], 'own index', own_idx)

out = bytearray(data[:24 + hsize])
off = 24 + hsize
fixed_refs = 0
while off < len(data):
    assert data[off:off + 4] == b'GRUP'
    gsize = struct.unpack_from('<I', data, off + 4)[0]
    ghdr = bytearray(data[off:off + 24])
    goff, gend, gbody = off + 24, off + gsize, bytearray()
    while goff < gend:
        sig = bytes(data[goff:goff + 4]); rsize, flags, fid = struct.unpack_from('<III', data, goff + 4)
        rhdr = bytearray(data[goff:goff + 24])
        raw = bytes(data[goff + 24:goff + 24 + rsize])
        if flags & 0x40000:   # compressed (e.g. records copied from Skyrim.esm): store it uncompressed
            import zlib
            raw = zlib.decompress(raw[4:])
            struct.pack_into('<I', rhdr, 8, flags & ~0x40000)
        subs = subrecords(raw)
        for sv in subs:
            if sv[0] in REF_SUBS and len(sv[1]) == 4:
                v = struct.unpack('<I', sv[1])[0]
                if v >> 24 == wrong_idx:
                    sv[1] = struct.pack('<I', (own_idx << 24) | (v & 0xFFFFFF)); fixed_refs += 1
        edid = next((v[:-1].decode('cp1252') for s_, v in subs if s_ == b'EDID'), '')
        if sig == b'NPC_' and edid.endswith('Preset'):
            # xEdit re-sorts the PNAM list while a script fills it; write Link's head parts directly
            parts = [struct.pack('<I', (own_idx << 24) | x) for x in PRESET_PARTS]
            first = next(k for k, (s_, _) in enumerate(subs) if s_ == b'PNAM')
            subs = [sv for sv in subs if sv[0] != b'PNAM']
            subs[first:first] = [[b'PNAM', v] for v in parts]
            print('preset', edid, 'head parts set to', [hex((own_idx << 24) | x) for x in PRESET_PARTS])
        if sig == b'ARMA' and not any(s == b'MOD2' for s, _ in subs):
            i = next(k for k, (s, _) in enumerate(subs) if s == b'DNAM') + 1
            z = body.encode('cp1252') + b'\0'
            subs[i:i] = [[b'MOD2', z], [b'MOD3', z]]
            print('added MOD2/MOD3 to ARMA', hex(fid))
        new = pack(subs)
        struct.pack_into('<I', rhdr, 4, len(new))
        gbody += rhdr + new
        goff += 24 + rsize
    struct.pack_into('<I', ghdr, 4, 24 + len(gbody))
    out += ghdr + gbody
    off = gend
open(dst, 'wb').write(out)
print('fixed', fixed_refs, 'self-references; wrote', dst, len(out), 'bytes')
