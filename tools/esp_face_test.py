"""TEST VARIANT: point Link's face head part at the vanilla male head (mesh, tris, texture set) to find out
whether the missing head is caused by Link's face mesh/record or by something else.
usage: python -I esp_face_test.py <in.esp> <out.esp>
"""
import struct, sys
sys.path.insert(0, __file__.rsplit('\\', 1)[0] if '\\' in __file__ else __file__.rsplit('/', 1)[0])
from esp_lib import subrecords, pack_subs, edid

src, dst = sys.argv[1:3]
data = bytearray(open(src, 'rb').read())
hsize = struct.unpack_from('<I', data, 4)[0]
out = bytearray(data[:24 + hsize]); off = 24 + hsize
CA = 'Actors\\Character\\Character Assets\\'
def z(s): return s.encode('cp1252') + b'\0'
while off < len(data):
    gsize = struct.unpack_from('<I', data, off + 4)[0]; label = data[off + 8:off + 12]
    ghdr = bytearray(data[off:off + 24]); gbody = bytearray(); o = off + 24
    while o < off + gsize:
        rsize = struct.unpack_from('<I', data, o + 4)[0]
        rhdr = bytearray(data[o:o + 24]); subs = subrecords(data[o + 24:o + 24 + rsize])
        if label == b'HDPT' and edid(subs) == 'OoTLink_AdultHead':
            keep = [sv for sv in subs if sv[0] in (b'EDID', b'FULL', b'DATA', b'PNAM', b'HNAM', b'RNAM')]
            new = []
            for s, v in keep:
                new.append([s, v])
                if s == b'FULL':
                    new.append([b'MODL', z(CA + 'MaleHead.nif')])
                if s == b'HNAM' or (s == b'PNAM' and not any(k == b'HNAM' for k, _ in keep)):
                    new += [[b'NAM0', struct.pack('<I', 0)], [b'NAM1', z(CA + 'MaleHeadRaces.tri')],
                            [b'NAM0', struct.pack('<I', 1)], [b'NAM1', z(CA + 'MaleHead.tri')],
                            [b'NAM0', struct.pack('<I', 2)], [b'NAM1', z(CA + 'MaleHeadCustomizations.tri')],
                            [b'TNAM', struct.pack('<I', 0x0003D2AB)]]
            subs = new
            print('face test record:', [(s.decode(), v[:60]) for s, v in subs])
        nb = pack_subs(subs); struct.pack_into('<I', rhdr, 4, len(nb)); gbody += rhdr + nb
        o += 24 + rsize
    struct.pack_into('<I', ghdr, 4, 24 + len(gbody)); out += ghdr + gbody; off += gsize
open(dst, 'wb').write(out)
