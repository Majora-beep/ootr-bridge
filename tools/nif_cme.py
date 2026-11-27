"""Make a race skeleton with Link's proportions by inserting offset nodes (XPMSSE "CME" style).

Skyrim's animations overwrite every animated bone's local transform each frame, so offsets can't be
applied to the bones themselves. Instead, for each bone B with an offset, a new non-animated NiNode
"OoTLink CME <B>" is inserted between B and its parent, translated by B's offset (in the parent's frame).
The animation still drives B; B just hangs off a shifted pivot:  B_world = P_world * T(offset) * B_anim.

All other blocks (ragdoll, collision, constraints, extra data) are copied byte for byte; new blocks are
appended so existing block references stay valid.

Supports the Skyrim LE/SE skeleton.nif layout (NIF 20.2.0.7, user 12, BS version 83 or 100).
Optional arm abduction (4th argument, degrees): the CME node above each UpperArm also turns the whole arm outward
about the shoulder joint, so the arms hang further from Link's (wider than vanilla) waist in every animation:
  CME local = T(off + s - R s) * R,  s = UpperArm's local translation, R = abduction about the world forward axis
  expressed in the clavicle's bind frame.
Optional shoulder widening (5th argument, units): the UpperArm pivot moves further out along the clavicle, so the
arm hangs straight like vanilla's but clear of the waist (Link's clavicle is ~2 units shorter than vanilla's).
Optional elbow counter-tilt (6th argument, degrees): with the same value as the abduction the forearm hangs in its
original direction again, so the shoulders stay narrow, the forearms hang straight and the hands still clear the waist.
usage: python -I nif_cme.py <skeleton.nif> <offsets.json> <out skeleton.nif> [abduction deg] [shoulder widen] [elbow deg]
"""
import json
import struct
import sys

src, off_path, dst = sys.argv[1:4]
abduct = float(sys.argv[4]) if len(sys.argv) > 4 else 0.0
widen = float(sys.argv[5]) if len(sys.argv) > 5 else 0.0   # longer clavicle: shoulder joint moved out (units)
elbow = float(sys.argv[6]) if len(sys.argv) > 6 else 0.0   # counter-tilt at the elbow (degrees)
import math
offsets = json.load(open(off_path))['offsets']
d = open(src, 'rb').read()

# ---------------- header ----------------
p = d.index(b'\n') + 1
header_line = d[:p]
version, = struct.unpack_from('<I', d, p); p += 4
endian = d[p]; p += 1
user_version, num_blocks = struct.unpack_from('<II', d, p); p += 8
bs_version, = struct.unpack_from('<I', d, p); p += 4
bs_strings = []
for _ in range(3):                                   # author, process script, export script
    n = d[p]; bs_strings.append(d[p + 1:p + 1 + n]); p += 1 + n
assert bs_version in (83, 100), bs_version
num_types, = struct.unpack_from('<H', d, p); p += 2
types = []
for _ in range(num_types):
    n, = struct.unpack_from('<I', d, p); p += 4; types.append(d[p:p + n].decode()); p += n
type_index = list(struct.unpack_from(f'<{num_blocks}H', d, p)); p += 2 * num_blocks
block_sizes = list(struct.unpack_from(f'<{num_blocks}I', d, p)); p += 4 * num_blocks
num_strings, max_len = struct.unpack_from('<II', d, p); p += 8
strings = []
for _ in range(num_strings):
    n, = struct.unpack_from('<I', d, p); p += 4; strings.append(d[p:p + n].decode('latin1')); p += n
num_groups, = struct.unpack_from('<I', d, p); p += 4
groups = list(struct.unpack_from(f'<{num_groups}I', d, p)); p += 4 * num_groups
blocks = []
for size in block_sizes:
    blocks.append(bytearray(d[p:p + size])); p += size
footer = d[p:]

NODE_TYPES = {'NiNode', 'BSFadeNode', 'BSLeafAnimNode', 'BSTreeNode', 'BSMultiBoundNode', 'BSOrderedNode', 'BSValueNode'}

def parse_node(b):
    q = 0
    name, = struct.unpack_from('<i', b, q); q += 4
    nex, = struct.unpack_from('<I', b, q); q += 4 + 4 * nex
    q += 4                                            # controller
    q += 4                                            # flags (uint32 for BS > 26)
    q += 12 + 36 + 4                                  # translation, rotation, scale
    q += 4                                            # collision object
    children_at = q
    nchild, = struct.unpack_from('<I', b, q); q += 4
    children = list(struct.unpack_from(f'<{nchild}i', b, q)); q += 4 * nchild
    return name, children_at, children, q

def set_children(i, children):
    b = blocks[i]
    name, at, old, end = parse_node(b)
    blocks[i] = b[:at] + struct.pack('<I', len(children)) + struct.pack(f'<{len(children)}i', *children) + b[end:]

node_name, parent_of = {}, {}
for i, ti in enumerate(type_index):
    if types[ti] in NODE_TYPES:
        name, at, children, end = parse_node(blocks[i])
        node_name[i] = strings[name] if 0 <= name < len(strings) else None
        for c in children:
            if c >= 0: parent_of[c] = i
by_name = {n: i for i, n in node_name.items() if n}

if 'NiNode' not in types:
    types.append('NiNode')
ninode_t = types.index('NiNode')

def xform_at(b):
    q = 4
    nex, = struct.unpack_from('<I', b, q); q += 4 + 4 * nex + 4 + 4
    t = list(struct.unpack_from('<3f', b, q)); r = struct.unpack_from('<9f', b, q + 12)
    return t, [list(r[0:3]), list(r[3:6]), list(r[6:9])], q

def mmul(a, b): return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
def mvec(a, v): return [sum(a[i][k] * v[k] for k in range(3)) for i in range(3)]
def mT(a): return [list(r) for r in zip(*a)]
# NIF rotation rows as read are the column-vector matrix (v_parent = M v_local + t), as PyNifly reads them;
# checked below against a known bind position: world(hand) must match the value the body was fitted to.
def local_rot(i): return xform_at(blocks[i])[1]
def world(i):
    t, _, _ = xform_at(blocks[i]); R = local_rot(i)
    pi = parent_of.get(i)
    if pi is None or pi not in node_name: return t, R
    pt, pR = world(pi)
    return [a + b for a, b in zip(pt, mvec(pR, t))], mmul(pR, R)

def new_node(name, translation, child):
    if name not in strings: strings.append(name)
    si = strings.index(name)
    b = struct.pack('<iI', si, 0)                     # name, no extra data
    b += struct.pack('<i', -1)                        # controller
    b += struct.pack('<I', 14)                        # flags (selective update, like vanilla bones)
    b += struct.pack('<3f', *translation)
    b += struct.pack('<9f', 1, 0, 0, 0, 1, 0, 0, 0, 1)
    b += struct.pack('<f', 1.0)
    b += struct.pack('<i', -1)                        # collision
    b += struct.pack('<Ii', 1, child)                 # children
    b += struct.pack('<I', 0)                         # effects
    return bytearray(b)

added = 0
for bone, off in offsets.items():
    if bone not in by_name:
        print('  !! bone not in skeleton:', bone); continue
    bi = by_name[bone]; pi = parent_of.get(bi)
    if pi is None:
        print('  !! bone has no parent:', bone); continue
    ni = len(blocks)
    blocks.append(new_node(f'OoTLink CME {bone}', off, bi)); type_index.append(ninode_t)
    _, _, kids, _ = parse_node(blocks[pi])
    set_children(pi, [ni if k == bi else k for k in kids])
    parent_of[bi] = ni; parent_of[ni] = pi; node_name[ni] = f'OoTLink CME {bone}'
    added += 1

def rot_axis(axis, ang):
    x, y, z = axis; c, s_ = math.cos(ang), math.sin(ang); C = 1 - c
    return [[c + x*x*C, x*y*C - z*s_, x*z*C + y*s_], [y*x*C + z*s_, c + y*y*C, y*z*C - x*s_], [z*x*C - y*s_, z*y*C + x*s_, c + z*z*C]]
def tilt(bone, deg, widen=0.0):
    """Turn <bone> (and everything below it) about its own joint, around the world forward axis expressed in the
    parent's bind frame; optionally push the joint out along the parent bone (widen, units)."""
    bi = by_name[bone]; ni = parent_of[bi]
    assert node_name.get(ni, '').startswith('OoTLink CME'), 'needs a CME node above ' + bone
    _, pR = world(parent_of[ni])
    axis = mvec(mT(pR), [0.0, 1.0, 0.0])
    R = rot_axis(axis, math.radians(deg))
    off, _, q = xform_at(blocks[ni])
    st, _, _ = xform_at(blocks[bi])
    Rs = mvec(R, st)
    sl = math.sqrt(sum(x * x for x in st)) or 1.0
    t = [off[k] + st[k] - Rs[k] + st[k] / sl * widen for k in range(3)]
    blocks[ni][q:q + 48] = struct.pack('<3f', *t) + struct.pack('<9f', *[x for r in R for x in r])  # file rows = matrix rows

if abduct or widen or elbow:
    for side, sign in (('L', 1), ('R', -1)):
        hand = by_name[f'NPC {side} Hand [{side}Hnd]']; fa = by_name[f'NPC {side} Forearm [{side}Lar]']
        before = world(hand)[0]
        tilt(f'NPC {side} UpperArm [{side}Uar]', abduct * sign, widen)
        if elbow: tilt(f'NPC {side} Forearm [{side}Lar]', -elbow * sign)   # after the shoulder: uses the new frame
        after = world(hand)[0]
        d = [a - b for a, b in zip(after, world(fa)[0])]; n = math.sqrt(sum(x * x for x in d))
        print(f'  arm {side}: shoulder {abduct} deg, widen {widen}, elbow -{elbow} deg: hand {[round(x, 1) for x in before]}'
              f' -> {[round(x, 1) for x in after]}, forearm dir {[round(x / n, 2) for x in d]}')

# ---------------- write ----------------
out = bytearray(header_line)
out += struct.pack('<I', version) + bytes([endian]) + struct.pack('<II', user_version, len(blocks))
out += struct.pack('<I', bs_version)
for s in bs_strings: out += bytes([len(s)]) + s
out += struct.pack('<H', len(types))
for t in types: out += struct.pack('<I', len(t)) + t.encode()
out += struct.pack(f'<{len(blocks)}H', *type_index)
out += struct.pack(f'<{len(blocks)}I', *[len(b) for b in blocks])
out += struct.pack('<II', len(strings), max(max_len, max(len(s) for s in strings)))
for s in strings: out += struct.pack('<I', len(s)) + s.encode('latin1')
out += struct.pack('<I', len(groups)) + struct.pack(f'<{len(groups)}I', *groups)
for b in blocks: out += b
out += footer
open(dst, 'wb').write(out)
print(f'inserted {added} offset nodes; blocks {num_blocks} -> {len(blocks)}; wrote {dst} ({len(out)} bytes)')
