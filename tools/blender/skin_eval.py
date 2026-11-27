# Blender 5.0 (PyNifly library): pose NIF meshes EXACTLY the way the Skyrim engine does, without Blender
# armatures, and render the result.
#   - skeleton: the race skeleton.nif (node hierarchy + local transforms, including OoTLink CME nodes)
#   - animation: hkx tracks replace the local transform of the node with the same name
#   - skinning: v' = sum_b w_b * World_b * SkinToBone_b * v   (linear blend skinning, as in game)
# Self-checks: the hkx reference pose must reproduce skeleton.nif's bind pose (prints the max error).
# usage: blender --background --python skin_eval.py -- <skeleton.nif> <skeleton.hkx> <anim.hkx|REF> <frame>
#                <out_prefix> <tex root> <nif> [nif ...]
import sys, os, math, addon_utils
addon_utils.enable('io_scene_nifly')
import bpy
from mathutils import Matrix, Vector, Quaternion
from io_scene_nifly.pyn.blocks.niffile import NifFile
from io_scene_nifly.hkx import anim_skyrim

argv = sys.argv[sys.argv.index('--') + 1:]
skel_nif, skel_hkx, anim_path, frame, prefix, tex_root, nifs = argv[0], argv[1], argv[2], int(argv[3]), argv[4], argv[5], argv[6:]

def xf(x):
    r, t, s = x.rotation, x.translation, x.scale
    m = Matrix([[r[0][0], r[0][1], r[0][2], 0], [r[1][0], r[1][1], r[1][2], 0], [r[2][0], r[2][1], r[2][2], 0], [0, 0, 0, 1]])
    return Matrix.Translation(Vector(t)) @ m @ Matrix.Scale(s, 4)

# ---- skeleton.nif hierarchy
sk = NifFile(skel_nif)
local, parent = {}, {}
for name, node in sk.nodes.items():
    try: local[name] = xf(node.transform)
    except Exception: continue
    try: parent[name] = node.parent.name if node.parent else None
    except Exception: parent[name] = None
bind_world = {}
for name in local:
    try: bind_world[name] = xf(sk.get_node_xform_to_global(name))
    except Exception: pass

def world_of(loc):
    cache = {}
    def w(n):
        if n in cache: return cache[n]
        p = parent.get(n)
        m = (w(p) if p in loc else Matrix.Identity(4)) @ loc[n]
        cache[n] = m; return m
    return {n: w(n) for n in loc}

def qs(t, q):
    return Matrix.Translation(Vector(t[:3])) @ Quaternion((q[3], q[0], q[1], q[2])).to_matrix().to_4x4()

# ---- hkx
hsk = anim_skyrim.load_skyrim_skeleton(skel_hkx)
ref = {hsk.bones[i]: qs(p.translation, p.rotation) for i, p in enumerate(hsk.reference_pose)}

# self-check: reference pose -> bind pose (only meaningful for the vanilla skeleton / non-CME bones)
chk = dict(local); chk.update({n: m for n, m in ref.items() if n in chk})
wc = world_of(chk)
errs = sorted(((wc[n].to_translation() - bind_world[n].to_translation()).length, n) for n in wc if n in bind_world and n in ref)
print('REFPOSE_CHECK max pos error %.4f at %s' % errs[-1] if errs else 'REFPOSE_CHECK none')
rerr = max((((wc[n].to_3x3() - bind_world[n].to_3x3()).transposed() @ (wc[n].to_3x3() - bind_world[n].to_3x3())).median_scale if False else
            max(abs(a - b) for ra, rb in zip(wc[n].to_3x3(), bind_world[n].to_3x3()) for a, b in zip(ra, rb)), n) for n in wc if n in bind_world and n in ref)
print('REFPOSE_CHECK max rot element error %.4f at %s' % rerr)

pose = dict(local)
if anim_path != 'REF':
    an = anim_skyrim.load_skyrim_animation(anim_path)
    idx = an.track_to_bone_indices or list(range(len(an.tracks)))
    f = min(frame, an.num_frames - 1)
    n_set = 0
    for ti, tr in enumerate(an.tracks):
        bname = hsk.bones[idx[ti]]
        if bname in pose and bname not in ('NPC Root [Root]',):
            pose[bname] = qs(tr.translations[f], tr.rotations[f]); n_set += 1
    print('ANIM', os.path.basename(anim_path), 'frames', an.num_frames, 'frame', f, 'bones posed', n_set)
else:
    for n, m in ref.items():
        if n in pose: pose[n] = m
W = world_of(pose)

# ---- skin and build meshes
bpy.ops.wm.read_homefile(use_empty=True)
DUMP = {}
for path in nifs:
    nif = NifFile(path)
    only = os.environ.get('EVAL_SHAPES')
    for s in nif.shapes:
        if only and not any(k in s.name for k in only.split(',')): continue
        verts = [Vector(v) for v in s.verts]
        acc = [Vector((0, 0, 0)) for _ in verts]; tot = [0.0] * len(verts)
        for b, lst in s.bone_weights.items():
            if b not in W:
                print('  !! bone missing from skeleton', b); continue
            M = W[b] @ xf(s.get_shape_skin_to_bone(b))
            for vi, wgt in lst:
                acc[vi] += wgt * (M @ verts[vi]); tot[vi] += wgt
        out = [a / t if t > 0 else v for a, t, v in zip(acc, tot, verts)]
        if os.environ.get('EVAL_DUMP'):
            DUMP.setdefault(s.name, []).extend([tuple(v) for v in out])
        me = bpy.data.meshes.new(s.name)
        me.from_pydata([tuple(v) for v in out], [], [tuple(t) for t in s.tris])
        uvl = me.uv_layers.new()
        for poly in me.polygons:
            for li in poly.loop_indices:
                u, v = s.uvs[me.loops[li].vertex_index]; uvl.data[li].uv = (u, 1 - v)
        ob = bpy.data.objects.new(s.name, me); bpy.context.scene.collection.objects.link(ob)
        mat = bpy.data.materials.new(s.name); mat.use_nodes = True
        try:
            tx = s.textures
            d = tx['Diffuse'] if 'Diffuse' in tx else None
            p = os.path.join(tex_root, d) if d else None
            if p and os.path.exists(p):
                tn = mat.node_tree.nodes.new('ShaderNodeTexImage'); tn.image = bpy.data.images.load(p, check_existing=True)
                bsdf = mat.node_tree.nodes.get('Principled BSDF')
                mat.node_tree.links.new(tn.outputs['Color'], bsdf.inputs['Base Color'])
        except Exception as e:
            print('  tex', s.name, e)
        me.materials.append(mat)

if os.environ.get('EVAL_DUMP'):
    import json; json.dump(DUMP, open(os.environ['EVAL_DUMP'], 'w'))
    if os.environ.get('EVAL_DUMP_ONLY'): print('SKIN_EVAL_OK'); sys.exit(0)
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 600, 900
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = float(os.environ.get('EVAL_SCALE', 140))
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
tb = os.environ.get('EVAL_TARGET', 'NPC Pelvis [Pelv]')
cxy = W[tb].to_translation(); cz = cxy.z + (5 if tb == 'NPC Pelvis [Pelv]' else 0)
CAMS = [('back', (0, -1), (90, 0, 0)), ('side', (1, 0), (90, 0, 90)), ('front', (0, 1), (90, 0, 180)),
        ('q', (0.7, 0.7), (90, 0, 135))]
if os.environ.get('EVAL_LEFT') == '1':     # view Link's left side instead of his right (side / q from -X)
    CAMS[1] = ('side', (-1, 0), (90, 0, -90)); CAMS[3] = ('q', (-0.7, 0.7), (90, 0, -135))
for name, d, rot in CAMS:
    cam.location = (cxy.x + d[0] * 500, cxy.y + d[1] * 500, cz - 5)
    cam.rotation_euler = tuple(math.radians(a) for a in rot)
    scene.render.filepath = f'{prefix}_{name}.png'
    bpy.ops.render.render(write_still=True)
print('SKIN_EVAL_OK')
