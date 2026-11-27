"""Add the scripted race ability that applies Link's bone offsets to OoTLink.esp.

Creates (copied from vanilla templates, references kept inside Skyrim.esm or pointed at our records):
  MGEF OoTLink_ProportionsEffect   - from AbAlduinInvulnerabilityEffect (script, constant, self, hidden);
                                     VMAD -> OoTLink_BoneOffsets
  SPEL OoTLink_ProportionsAbility  - from MQ201PartyPacify (ability, constant, self, one effect)
and adds the spell to every RACE in the plugin (SPLO + SPCT).

usage: python -I esp_add_ability.py <Skyrim.esm> <in.esp> <out.esp>
"""
import struct
import sys
sys.path.insert(0, __file__.rsplit('\\', 1)[0] if '\\' in __file__ else __file__.rsplit('/', 1)[0])
from esp_lib import subrecords, pack_subs, iter_records, edid

GROUP_ORDER = ['GMST', 'KYWD', 'LCRT', 'AACT', 'TXST', 'GLOB', 'CLAS', 'FACT', 'HDPT', 'HAIR', 'EYES', 'RACE',
               'SOUN', 'ASPC', 'MGEF', 'SCPT', 'LTEX', 'ENCH', 'SPEL', 'SCRL', 'ACTI', 'TACT', 'ARMO', 'BOOK',
               'CONT', 'DOOR', 'INGR', 'LIGH', 'MISC', 'APPA', 'STAT', 'SCOL', 'MSTT', 'PWAT', 'GRAS', 'TREE',
               'CLDC', 'FLOR', 'FURN', 'WEAP', 'AMMO', 'NPC_', 'LVLN', 'KEYM', 'ALCH', 'IDLM', 'COBJ', 'PROJ',
               'HAZD', 'SLGM', 'LVLI', 'WTHR', 'CLMT', 'SPGD', 'RFCT', 'REGN', 'NAVI', 'CELL', 'WRLD', 'DIAL',
               'QUST', 'IDLE', 'PACK', 'CSTY', 'LSCR', 'LVSP', 'ANIO', 'WATR', 'EFSH', 'EXPL', 'DEBR', 'IMGS',
               'IMAD', 'FLST', 'PERK', 'BPTD', 'ADDN', 'AVIF', 'CAMS', 'CPTH', 'VTYP', 'MATT', 'IPCT', 'IPDS',
               'ARMA', 'ECZN', 'LCTN', 'MESG', 'RGDL', 'DOBJ', 'LGTM', 'MUSC', 'FSTP', 'FSTS', 'SMBN', 'SMQN',
               'SMEN', 'DLBR', 'MUST', 'DLVW', 'WOOP', 'SHOU', 'EQUP', 'RELA', 'SCEN', 'ASTP', 'OTFT', 'ARTO',
               'MATO', 'MOVT', 'SNDR', 'DUAL', 'SNCT', 'SOPM', 'COLL', 'CLFM', 'REVB']

master_path, src, dst = sys.argv[1:4]
master = open(master_path, 'rb').read()
data = bytearray(open(src, 'rb').read())

tmpl = {}
for sig, flags, fid, hdr, body in iter_records(master, {b'MGEF', b'SPEL'}):
    subs = subrecords(body)
    if edid(subs) in ('AbAlduinInvulnerabilityEffect', 'MQ201PartyPacify'):
        tmpl[edid(subs)] = subs
assert len(tmpl) == 2, tmpl.keys()

# --- header: masters, next object id ---
hsize = struct.unpack_from('<I', data, 4)[0]
hsubs = subrecords(data[24:24 + hsize])
own = sum(1 for s, _ in hsubs if s == b'MAST') << 24
hedr = next(sv for sv in hsubs if sv[0] == b'HEDR')
ver, nrec, next_id = struct.unpack('<fiI', hedr[1])

# --- top-level groups ---
groups, off = [], 24 + hsize
while off < len(data):
    size = struct.unpack_from('<I', data, off + 4)[0]
    groups.append([data[off + 8:off + 12].decode(), bytearray(data[off:off + size])]); off += size
existing = {g[0] for g in groups}
assert 'MGEF' not in existing and 'SPEL' not in existing, 'ability already added'

def zstr(s): return s.encode('cp1252') + b'\0'
def wstr(s): b = s.encode('cp1252'); return struct.pack('<H', len(b)) + b

def record(sig, fid, subs):
    body = pack_subs(subs)
    return sig.encode() + struct.pack('<IIIIHH', len(body), 0, fid, 0, 44, 0) + body

def group(label, records):
    body = b''.join(records)
    return bytearray(b'GRUP' + struct.pack('<I', 24 + len(body)) + label.encode() + struct.pack('<IIHH', 0, 0, 0, 0) + body)

mgef_id, spel_id = own | next_id, own | (next_id + 1)

m = tmpl['AbAlduinInvulnerabilityEffect']
vmad = struct.pack('<hhH', 5, 2, 1) + wstr('OoTLink_BoneOffsets') + b'\x00' + struct.pack('<H', 0)
mgef_subs = [[b'EDID', zstr('OoTLink_ProportionsEffect')], [b'VMAD', vmad], [b'FULL', zstr('Hylian Proportions')],
             [b'DATA', next(v for s, v in m if s == b'DATA')], [b'DNAM', zstr('')]]

s_ = tmpl['MQ201PartyPacify']
spel_subs = [[b'EDID', zstr('OoTLink_ProportionsAbility')], [b'OBND', next(v for s, v in s_ if s == b'OBND')],
             [b'FULL', zstr('Hylian Proportions')], [b'ETYP', next(v for s, v in s_ if s == b'ETYP')],
             [b'DESC', zstr('')], [b'SPIT', next(v for s, v in s_ if s == b'SPIT')],
             [b'EFID', struct.pack('<I', mgef_id)], [b'EFIT', struct.pack('<fII', 0.0, 0, 0)]]

new_groups = {'MGEF': group('MGEF', [record('MGEF', mgef_id, mgef_subs)]),
              'SPEL': group('SPEL', [record('SPEL', spel_id, spel_subs)])}

# --- races: add the ability ---
for g in groups:
    if g[0] != 'RACE': continue
    gb, o, out = g[1], 24, bytearray(g[1][:24])
    while o < len(gb):
        rsize, rflags, rfid = struct.unpack_from('<III', gb, o + 4)
        rhdr = bytearray(gb[o:o + 24]); subs = subrecords(gb[o + 24:o + 24 + rsize])
        assert not rflags & 0x40000
        last = max(k for k, (s, _) in enumerate(subs) if s == b'SPLO')
        subs.insert(last + 1, [b'SPLO', struct.pack('<I', spel_id)])
        for sv in subs:
            if sv[0] == b'SPCT': sv[1] = struct.pack('<I', struct.unpack('<I', sv[1])[0] + 1)
        nb = pack_subs(subs); struct.pack_into('<I', rhdr, 4, len(nb))
        out += rhdr + nb; o += 24 + rsize
        print('race', edid(subs), 'abilities:', [hex(struct.unpack('<I', v)[0]) for s, v in subs if s == b'SPLO'])
    struct.pack_into('<I', out, 4, len(out)); g[1] = out

# --- reassemble in canonical group order ---
for label, gb in new_groups.items(): groups.append([label, gb])
groups.sort(key=lambda g: GROUP_ORDER.index(g[0]) if g[0] in GROUP_ORDER else 999)
hedr[1] = struct.pack('<fiI', ver, nrec + 2, next_id + 2)
hb = pack_subs(hsubs); hdr = bytearray(data[:24]); struct.pack_into('<I', hdr, 4, len(hb))
out = hdr + hb + b''.join(g[1] for g in groups)
open(dst, 'wb').write(out)
print('added MGEF', hex(mgef_id), 'SPEL', hex(spel_id), '; groups:', [g[0] for g in groups], '; records', nrec + 2)
