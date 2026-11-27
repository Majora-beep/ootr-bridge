# Blender 5.0 (PyNifly library): Link's per-bone position offsets in Skyrim's node space, for NiOverride.
# For each bone b with skeleton parent p:  offset_local = R_p^T * ((L_b - L_p) - (S_b - S_p))
#   S = vanilla skeleton world positions/rotations (skeleton.nif), L = Link's bind positions (bone nodes
#   in his exported NIFs; parents not in his NIFs keep their vanilla position).
# NiOverride adds the offset to the node's local translation after animation; children follow.
# usage: blender --background --python compute_offsets.py -- <skeleton.nif> <out.json> <link nif> [...]
import sys, json, os, re, addon_utils
addon_utils.enable('io_scene_nifly')
from io_scene_nifly.pyn.blocks.niffile import NifFile
from mathutils import Matrix, Vector

argv = sys.argv[sys.argv.index('--') + 1:]
skel_path, out_path, link_paths = argv[0], argv[1], argv[2:]

def mat(xf):
    r = xf.rotation
    return Matrix([[r[0][0], r[0][1], r[0][2]], [r[1][0], r[1][1], r[1][2]], [r[2][0], r[2][1], r[2][2]]]), Vector(xf.translation)

skel = NifFile(skel_path)
S_rot, S_pos, PARENT = {}, {}, {}
for name, node in skel.nodes.items():
    try:
        R, t = mat(skel.get_node_xform_to_global(name))
    except Exception:
        continue
    S_rot[name], S_pos[name] = R, t
    try: PARENT[name] = node.parent.name if node.parent else None
    except Exception: PARENT[name] = None

L_pos = {}
for p in link_paths:
    nif = NifFile(p)
    for name, node in nif.nodes.items():
        if name in S_pos and name not in L_pos:
            L_pos[name] = Vector(node.transform.translation)   # flat under the root: these are world positions

# bones no exported mesh uses: Link's joint positions from the fitted blend (env BONE_HEADS, see arm_slim.py)
def blender_name(nif):                       # 'NPC L Forearm [LLar]' -> 'NPC Forearm.L'
    n = re.sub(r'\s*\[.*\]$', '', nif)
    m = re.match(r'^(NPC) ([LR]) (.*)$', n)
    return f'{m.group(1)} {m.group(3)}.{m.group(2)}' if m else n
bh = os.environ.get('BONE_HEADS')
if bh:
    heads = {k.lower(): Vector(v) for k, v in json.load(open(bh)).items()}
    diffs = [((heads[blender_name(n).lower()] - L_pos[n]).length, n) for n in L_pos if blender_name(n).lower() in heads]
    print('BONE_HEADS check vs mesh bones: max diff %.4f at %s (%d bones)' % (max(diffs) + (len(diffs),)) if diffs else 'BONE_HEADS no overlap')
    added = []
    for n in S_pos:
        k = blender_name(n).lower()
        if n not in L_pos and k in heads and n.startswith('NPC '):
            L_pos[n] = heads[k]; added.append(n)
    print('BONE_HEADS added', len(added), [a for a in added if 'Clav' in a])

def link(name):
    return L_pos.get(name, S_pos[name])

offsets, report = {}, {}
for b in L_pos:
    p = PARENT.get(b)
    if not p or p not in S_pos:
        continue
    d_world = (link(b) - link(p)) - (S_pos[b] - S_pos[p])
    d_local = S_rot[p].transposed() @ d_world
    report[b] = {'parent': p, 'world_delta': [round(v, 3) for v in d_world], 'local': [round(v, 3) for v in d_local]}
    if d_local.length > 0.05:
        offsets[b] = [round(v, 4) for v in d_local]

json.dump({'offsets': offsets, 'report': report}, open(out_path, 'w'), indent=1)
print('OFFSETS', len(offsets), 'of', len(L_pos), 'bones')
for k in ['NPC Pelvis [Pelv]', 'NPC Neck [Neck]', 'NPC Head [Head]', 'NPC L Forearm [LLar]', 'NPC L Thigh [LThg]']:
    if k in report: print(' ', k, 'parent', report[k]['parent'], 'local', report[k]['local'])
