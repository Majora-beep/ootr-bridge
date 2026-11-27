# Blender 5.0 (PyNifly library): print skinning data of NIF shapes: shape transform, global-to-skin,
# bone names, per-bone skin-to-bone transforms, and where a few vertices land when skinned with the
# REAL Skyrim skeleton's bind pose (skeleton.nif), so in-game placement can be predicted.
# usage: blender --background --python nif_skin_inspect.py -- <skeleton.nif> <nif> [nif ...]
import sys, addon_utils
addon_utils.enable('io_scene_nifly')
from io_scene_nifly.pyn.blocks.niffile import NifFile
from mathutils import Matrix, Vector, Quaternion

def xf_to_matrix(xf):
    try:
        t = xf.translation; r = xf.rotation; s = xf.scale
        m = Matrix([[r[0][0], r[0][1], r[0][2], 0], [r[1][0], r[1][1], r[1][2], 0], [r[2][0], r[2][1], r[2][2], 0], [0, 0, 0, 1]])
        m = Matrix.Translation(Vector(t)) @ m @ Matrix.Scale(s, 4)
        return m
    except Exception:
        return Matrix(xf.as_matrix()) if hasattr(xf, 'as_matrix') else None

argv = sys.argv[sys.argv.index('--') + 1:]
skel = NifFile(argv[0])
def skel_world(name):
    try:
        return xf_to_matrix(skel.get_node_xform_to_global(name))
    except Exception as e:
        return None

for path in argv[1:]:
    nif = NifFile(path)
    print(f'=== {path.split(chr(92))[-1]}')
    for s in nif.shapes[:4]:
        try: shp_xf = xf_to_matrix(s.transform)
        except Exception: shp_xf = None
        g2s = xf_to_matrix(s.global_to_skin) if s.global_to_skin is not None else None
        print(f'  - {s.name} verts={len(s.verts)}')
        print(f'      shape xf t={tuple(round(v,2) for v in shp_xf.to_translation()) if shp_xf else None} scale={round(shp_xf.to_scale()[0],3) if shp_xf else None}')
        print(f'      global_to_skin t={tuple(round(v,2) for v in g2s.to_translation()) if g2s else None}')
        for b in list(s.bone_names)[:5]:
            s2b = xf_to_matrix(s.get_shape_skin_to_bone(b))
            sw = skel_world(b)
            # vertex v (skin space) lands at  bone_world * skin_to_bone * v  ; for v at a bone's bind position
            # this should reproduce the skeleton position if bind == skeleton.
            bind_world = s2b.inverted() if s2b else None
            print(f'      bone {b:24s} s2b.t={tuple(round(v,2) for v in s2b.to_translation())}  bind_world.t={tuple(round(v,2) for v in bind_world.to_translation())}  skel_world.t={tuple(round(v,2) for v in sw.to_translation()) if sw else None}')
        # predict where the first vertices land in game using the skeleton's bind pose
        try:
            wts = s.bone_weights   # {bone: [(vert, weight)]}
            v_idx = 0
            acc = Vector((0, 0, 0)); tot = 0
            for b, lst in wts.items():
                for vi, w in lst:
                    if vi == v_idx:
                        m = skel_world(b) @ xf_to_matrix(s.get_shape_skin_to_bone(b))
                        acc += w * (m @ Vector(s.verts[v_idx])); tot += w
            print(f'      vert0 skin-space={tuple(round(c,2) for c in s.verts[0])}  in-game(skeleton bind)={tuple(round(c/tot,2) for c in acc) if tot else None}')
        except Exception as e:
            print('      weight check failed', e)
