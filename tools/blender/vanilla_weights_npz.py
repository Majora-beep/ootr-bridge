# Blender 5.0 (PyNifly library): Skyrim's vanilla body (and hands) moved onto Link's race skeleton bind pose,
# with its bone weights, for nearest-point weight transfer onto Link's clothing.
#   v_link = sum_b w_b * LinkWorld_b * SkinToBone_vanilla_b * v
# LinkWorld = skeleton.nif world transforms (including the OoTLink CME offset nodes), i.e. Link's bind pose.
# usage: blender --background --python vanilla_weights_npz.py -- <link skeleton.nif> <out.npz> <vanilla nif> [...]
import sys, addon_utils
addon_utils.enable('io_scene_nifly')
import numpy as np
from mathutils import Matrix, Vector
from io_scene_nifly.pyn.blocks.niffile import NifFile

argv = sys.argv[sys.argv.index('--') + 1:]
skel_path, out_path, nifs = argv[0], argv[1], argv[2:]

def xf(x):
    r, t, s = x.rotation, x.translation, x.scale
    m = Matrix([[r[0][0], r[0][1], r[0][2], 0], [r[1][0], r[1][1], r[1][2], 0], [r[2][0], r[2][1], r[2][2], 0], [0, 0, 0, 1]])
    return Matrix.Translation(Vector(t)) @ m @ Matrix.Scale(s, 4)

sk = NifFile(skel_path)
W = {}
for name in sk.nodes:
    try: W[name] = xf(sk.get_node_xform_to_global(name))
    except Exception: pass

pos, wts, names = [], [], []
idx = {}
for path in nifs:
    nif = NifFile(path)
    for s in nif.shapes:
        verts = [Vector(v) for v in s.verts]
        acc = [Vector((0, 0, 0)) for _ in verts]; tot = [0.0] * len(verts)
        vw = [dict() for _ in verts]
        for b, lst in s.bone_weights.items():
            M = W[b] @ xf(s.get_shape_skin_to_bone(b))
            if b not in idx: idx[b] = len(names); names.append(b)
            for vi, w in lst:
                acc[vi] += w * (M @ verts[vi]); tot[vi] += w; vw[vi][b] = vw[vi].get(b, 0) + w
        for a, t, d in zip(acc, tot, vw):
            if t <= 0: continue
            pos.append(tuple(a / t)); wts.append({k: v / t for k, v in d.items()})
        print('  ', path.split('\\')[-1], s.name, len(verts), 'verts')
dense = np.zeros((len(pos), len(names)), np.float32)
for i, d in enumerate(wts):
    for b, w in d.items(): dense[i, idx[b]] = w
np.savez(out_path, pos=np.array(pos, np.float32), weights=dense, bones=np.array(names))
print('VANILLA_NPZ_OK', len(pos), 'verts', len(names), 'bones')
