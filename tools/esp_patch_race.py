"""Race-level fixes for OoTLink.esp:
  - Hylian race uses Link's own skeleton (offset nodes give his proportions under Skyrim animations)
  - teeth become an extra part of the face head part (the race default slot isn't applied by the game)
usage: python -I esp_patch_race.py <in.esp> <out.esp> <skeleton path relative to meshes>
"""
import struct, sys
sys.path.insert(0, __file__.rsplit('\\', 1)[0] if '\\' in __file__ else __file__.rsplit('/', 1)[0])
from esp_lib import subrecords, pack_subs, edid

src, dst, skel = sys.argv[1:4]
data = bytearray(open(src, 'rb').read())
hsize = struct.unpack_from('<I', data, 4)[0]
own = sum(1 for s, _ in subrecords(data[24:24 + hsize]) if s == b'MAST') << 24
TEETH = own | 0x000804
out = bytearray(data[:24 + hsize]); off = 24 + hsize
while off < len(data):
    gsize = struct.unpack_from('<I', data, off + 4)[0]; label = data[off + 8:off + 12]
    ghdr = bytearray(data[off:off + 24]); gbody = bytearray(); o = off + 24
    while o < off + gsize:
        rsize = struct.unpack_from('<I', data, o + 4)[0]
        rhdr = bytearray(data[o:o + 24]); subs = subrecords(data[o + 24:o + 24 + rsize])
        name = edid(subs)
        if label == b'RACE' and name.startswith('OoTLink_'):
            n = 0
            for sv in subs:
                if sv[0] == b'ANAM':
                    sv[1] = skel.encode('cp1252') + b'\0'; n += 1
            print(f'{name}: skeleton set on {n} ANAM entries ->', skel)
        if label == b'HDPT' and name == 'OoTLink_AdultHead':
            if not any(s == b'HNAM' and struct.unpack('<I', v)[0] == TEETH for s, v in subs):
                last = max(k for k, (s, _) in enumerate(subs) if s == b'HNAM')
                subs.insert(last + 1, [b'HNAM', struct.pack('<I', TEETH)])
            print(name, 'extra parts:', [hex(struct.unpack('<I', v)[0]) for s, v in subs if s == b'HNAM'])
        if label == b'HDPT' and name == 'OoTLink_AdultTeeth':
            for sv in subs:
                if sv[0] == b'DATA': sv[1] = bytes([sv[1][0] | 0x08])
            print(name, 'DATA flags:', [hex(v[0]) for s, v in subs if s == b'DATA'])
        nb = pack_subs(subs); struct.pack_into('<I', rhdr, 4, len(nb)); gbody += rhdr + nb
        o += 24 + rsize
    struct.pack_into('<I', ghdr, 4, 24 + len(gbody)); out += ghdr + gbody; off += gsize
open(dst, 'wb').write(out)
