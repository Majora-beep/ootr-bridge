# Blender 5.0: bake Skyrim expression morphs from the remake's own facial animations.
# Uses the scaled-but-unfitted Link (original face rig, original vertex groups). For each morph it
# evaluates the chosen animation frame on a subset of face bones, skins the head meshes (linear blend
# skinning) and stores per-vertex offsets. Offsets are translation-invariant, so they apply to the
# fitted head (whose fit is a pure translation in the face area).
# usage: blender --background --python bake_morphs.py -- <scaled.blend> <face_anims.json> <out.npz> <report.json>
import bpy, sys, json, re
import numpy as np
from mathutils import Matrix, Quaternion, Vector

argv = sys.argv[sys.argv.index('--') + 1:]
blend, anim_json, out_npz, report_path, dae_path = argv
bpy.ops.wm.open_mainfile(filepath=blend)
arm = bpy.data.objects['LinkArmature']

# True joint matrices from the DAE (Blender's Collada importer re-orients bones, so its bone frames
# don't match the frames the animations use). Everything below runs in the original space (metres,
# Y up) and is conjugated into the scaled Skyrim-axis space with C = scale * axis swap.
import xml.etree.ElementTree as ET
ns = {'c': 'http://www.collada.org/2005/11/COLLADASchema'}
scene = ET.parse(dae_path).getroot().find('.//c:library_visual_scenes/c:visual_scene', ns)
J_LOCAL, PARENT = {}, {}
def walk(node, parent):
    m = node.find('c:matrix', ns)
    loc = Matrix.Identity(4)
    if m is not None:
        v = [float(x) for x in m.text.split()]
        loc = Matrix([v[0:4], v[4:8], v[8:12], v[12:16]])
    name = node.get('name')
    if node.get('type') == 'JOINT':
        J_LOCAL[name] = loc; PARENT[name] = parent
        parent = name
    for ch in node.findall('c:node', ns): walk(ch, parent)
for n in scene.findall('c:node', ns): walk(n, None)
J_REST = {}
def rest_world(n):
    if n not in J_REST:
        J_REST[n] = (rest_world(PARENT[n]) if PARENT[n] else Matrix.Identity(4)) @ J_LOCAL[n]
    return J_REST[n]
for n in J_LOCAL: rest_world(n)
R = Matrix(((-1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
SCALE = (arm.matrix_world @ arm.data.bones['Head'].head_local).z / J_REST['Head'].to_translation().y
C = Matrix.Scale(SCALE, 4) @ R
C_INV = C.inverted()
B = J_REST
anims = json.load(open(anim_json))
for a in anims.values():   # keys are "Bone|RotType"; the rotation channels are Euler XYZ (Rz*Ry*Rx) in radians
    a['bones'] = {k.split('|')[0]: v for k, v in a['bones'].items()}

HEAD_MESHES = ['Face_low', 'Upper_Eyelid_low', 'Lower_Eyelid_low', 'Eye_Inner_low', 'Eyebrow_A_low', 'Eyelashe_low', 'Teeth_Under_low']
meshes = {o.name.split('__')[0]: o for o in bpy.data.objects if o.type == 'MESH' and o.name.split('__')[0] in HEAD_MESHES}

def local_from(v):
    p = Vector(v[0:3])
    from mathutils import Euler
    return Matrix.Translation(p) @ Euler((v[3], v[4], v[5]), 'XYZ').to_matrix().to_4x4()

FACE = set(anims['Face_Default']['bones'].keys())
def pose_world(anim, frame, bones):
    """Armature-space matrices with `bones` taken from the animation frame and everything else at rest."""
    a = anims[anim]['bones']
    W = {}
    def world(n):
        if n in W: return W[n]
        p = PARENT[n]
        if n in bones and n in a:
            W[n] = (world(p) if p else Matrix.Identity(4)) @ local_from(a[n][frame])
        else:
            # keep this bone's rest offset from its parent, but follow the parent's pose
            W[n] = (world(p) @ (B[p].inverted() @ B[n])) if p else B[n]
        return W[n]
    for n in B: world(n)
    return W

rest_co = {}
weights = {}
for name, ob in meshes.items():
    me = ob.data; n = len(me.vertices)
    co = np.empty(n * 3); me.vertices.foreach_get('co', co)
    rest_co[name] = (np.c_[co.reshape(n, 3), np.ones(n)] @ np.array(ob.matrix_world).T)[:, :3]
    gname = {g.index: g.name for g in ob.vertex_groups}
    w = {}
    for v in me.vertices:
        for g in v.groups:
            if g.weight > 0 and gname[g.group] in B:
                w.setdefault(gname[g.group], ([], []))
                w[gname[g.group]][0].append(v.index); w[gname[g.group]][1].append(g.weight)
    weights[name] = {k: (np.array(i), np.array(x)) for k, (i, x) in w.items()}

def deform(W):
    out = {}
    for name, co in rest_co.items():
        acc = np.zeros_like(co); ws = np.zeros(len(co))
        h = np.c_[co, np.ones(len(co))]
        for bone, (idx, wt) in weights[name].items():
            m = np.array(C @ W[bone] @ B[bone].inverted() @ C_INV)   # skinning matrix, moved into scaled space
            acc[idx] += wt[:, None] * (h[idx] @ m.T)[:, :3]; ws[idx] += wt
        miss = ws == 0
        acc[miss] = co[miss]; ws[miss] = 1
        out[name] = acc / ws[:, None] - co
    return out

# ---- consistency check: Face_Default frame 0 should be (near) the rest pose ----
d0 = deform(pose_world('Face_Default', 0, FACE))
check = {k: float(np.abs(v).max()) for k, v in d0.items()}

# ---- bone subsets ----
def sel(pattern, side=None):
    r = re.compile(pattern)
    out = {b for b in FACE if r.search(b)}
    if side: out = {b for b in out if b.endswith('_' + side)}
    return out
EYELIDS = sel(r'^Eyelid')
BROWS = sel(r'^Eyebrow')
EYES = sel(r'^Eyeball')
MOUTH = sel(r'^(Lip|Chin|Mouth|Teeth|Tongue|Cheek|SmileLine|Nose)')
UPPER = FACE - MOUTH

def strength(anim, bones):
    a = anims[anim]; n = a['frames']
    ref = anims['Face_Default']['bones']
    s = np.zeros(n + 1)
    for b in bones:
        if b not in a['bones']: continue
        arr = np.array(a['bones'][b]); r = np.array(ref[b][0])
        s += np.abs(arr[:, :3] - r[:3]).sum(1) * 100 + np.abs(arr[:, 3:6] - r[3:6]).sum(1) * 10
    return s

def peak(anim, bones, avoid=None):
    s = strength(anim, bones)
    if avoid: s = s - 0.7 * strength(anim, avoid)
    return int(np.argmax(s))

def eye_dir_frames(anim):
    """Frames where the left eye looks most left/right/up/down (character's left = +X before the axis swap)."""
    a = anims[anim]; n = a['frames']; res = []
    for f in range(n + 1):
        W = pose_world(anim, f, EYES)
        fwd = (W['Eyeball_L'].to_3x3() @ B['Eyeball_L'].to_3x3().inverted()) @ Vector((0, 0, 1))   # rest gaze is +Z (forward)
        res.append(fwd)
    ref = res[0]
    xs = [v.x for v in res]; ys = [v.y for v in res]
    return {'LookLeft': int(np.argmax(xs)), 'LookRight': int(np.argmin(xs)),   # original space: character's left is +X, up is +Y
            'LookUp': int(np.argmax(ys)), 'LookDown': int(np.argmin(ys))}

# Skyrim morph (PyNifly Blender name) -> (animation, bones, frame chooser, strength)
plan = {}
bl = peak('Face_Blink', EYELIDS)
plan['Blink.L'] = ('Face_Blink', sel(r'^Eyelid', 'L'), bl, 1.0)
plan['Blink.R'] = ('Face_Blink', sel(r'^Eyelid', 'R'), bl, 1.0)
# Face_Careful doesn't move the lids, so a squint is a partial blink.
plan['Squint.L'] = ('Face_Blink', sel(r'^Eyelid', 'L'), bl, 0.35)
plan['Squint.R'] = ('Face_Blink', sel(r'^Eyelid', 'R'), bl, 0.35)
for side, s_ in (('L', 'L'), ('R', 'R')):
    brows_side = {b for b in BROWS if b.endswith('_' + s_) or b == 'Eyebrow'}
    plan[f'BrowUp.{side}'] = ('Face_Talk_Surprise', brows_side, peak('Face_Talk_Surprise', BROWS), 1.0)
    plan[f'BrowDown.{side}'] = ('Face_Battle', brows_side, peak('Face_Battle', BROWS), 1.0)
    plan[f'BrowIn.{side}'] = ('Face_Talk_Angry', brows_side, peak('Face_Talk_Angry', BROWS), 1.0)
look = eye_dir_frames('EyeScroll_Around')
for k, f in look.items():
    plan[{'LookLeft': 'Look.L', 'LookRight': 'Look.R'}.get(k, k)] = ('EyeScroll_Around', EYES, f, 1.0)
moods = {'Anger': 'Face_Talk_Angry', 'Happy': 'Face_Talk_Joy', 'Sad': 'Face_Talk_Sad', 'Surprise': 'Face_Talk_Surprise',
         'Puzzled': 'Face_Talk_Think', 'Fear': 'Face_Danger', 'Disgusted': 'Face_Serious'}
for mood, anim in moods.items():
    f = peak(anim, UPPER | MOUTH, avoid=sel(r'^(Chin|Teeth_Down|Lip_Down)'))
    plan['Mood' + mood] = (anim, UPPER | MOUTH, f, 1.0)
    plan['Dialogue' + mood] = (anim, UPPER | MOUTH, f, 1.0)
plan['DialogueFear'] = ('Face_Damage_L', FACE, peak('Face_Damage_L', FACE), 1.0)   # pain face, for being hit
plan['CombatAnger'] = ('Face_Battle', FACE, peak('Face_Battle', FACE), 1.0)
plan['CombatShout'] = ('Voice_Attack_A', FACE, peak('Voice_Attack_A', MOUTH), 1.0)
phon = {'Aah': ('Voice_A', 1.0), 'BigAah': ('Voice_Attack_A', 1.0), 'Eh': ('Voice_Attack_E', 1.0),
        'Eee': ('Voice_I', 1.0), 'I': ('Voice_I', 0.8), 'ChJSh': ('Voice_I', 0.6), 'FV': ('Voice_I', 0.4),
        'K': ('Voice_N', 1.0), 'DST': ('Voice_N', 0.9), 'N': ('Voice_N', 1.0), 'Th': ('Voice_N', 0.7), 'R': ('Voice_N', 0.8),
        'Oh': ('Voice_U', 0.8), 'OohQ': ('Voice_U', 1.0), 'W': ('Voice_U', 1.0), 'BMP': ('Voice_N', 0.0)}
for ph, (anim, st) in phon.items():
    plan[ph] = (anim, MOUTH, peak(anim, MOUTH), st)

# ---- tweaks requested by the user ----
def d_of(anim, frame, bones, st=1.0):
    return {m: v * st for m, v in deform(pose_world(anim, frame, bones)).items()}
def add(*ds):
    out = {}
    for d in ds:
        for m, v in d.items(): out[m] = out.get(m, 0) + v
    return out
def smooth(t): t = np.clip(t, 0, 1); return t * t * (3 - 2 * t)
def mirror_from_left(d):
    """Make a morph symmetric: keep the character's left side (-X here) and mirror it onto the right."""
    out = {}
    for m, dd in d.items():
        co = rest_co[m]
        target = co * np.array([-1, 1, 1])
        # nearest mirrored partner (brute force; head meshes are small)
        part = np.empty(len(co), int)
        for i0 in range(0, len(co), 512):
            blk = target[i0:i0 + 512]
            part[i0:i0 + 512] = np.argmin(((blk[:, None, :] - co[None, :, :]) ** 2).sum(-1), axis=1)
        mirrored = dd[part] * np.array([-1, 1, 1])
        w_left = smooth((0.4 - co[:, 0]) / 0.8)          # 1 on the left (x < -0.4), 0 on the right, blended across the middle
        out[m] = dd * w_left[:, None] + mirrored * (1 - w_left[:, None])
    return out

LIDS_UP = sel(r'^Eyelid_Up')
SMILE = sel(r'^(SmileLine|Cheek|Lip_Sticky|Lip_Up_3|Lip_Down_2)')
custom = {}
# Combat shout: battle brows/eyes + the wide "aah" mouth opened further, symmetric.
fb = peak('Face_Battle', UPPER)
custom['CombatShout'] = (add(d_of('Face_Battle', fb, UPPER), d_of('Voice_A', peak('Voice_A', MOUTH), MOUTH, 1.3)), True)
# Pain: the remake's hit-from-the-left grimace, mirrored so both sides squeeze.
custom['DialogueFear'] = (mirror_from_left(d_of('Face_Damage_L', peak('Face_Damage_L', FACE), FACE)), True)
# Happy: joyful upper face + the frame with the strongest smile bones, boosted.
fj_up = peak('Face_Talk_Joy', UPPER)
fj_sm = peak('Face_Talk_Joy', SMILE, avoid=sel(r'^(Chin|Teeth_Down|Lip_Down$)'))
def d_offsets(offsets):
    """Move bones by world-space offsets (metres, original space: +X = character's left, +Y up, +Z forward)."""
    W = {}
    def world(n):
        if n in W: return W[n]
        p = PARENT[n]
        base = (world(p) @ (B[p].inverted() @ B[n])) if p else B[n]
        if n in offsets:
            base = Matrix.Translation(Vector(offsets[n]) * 1.0) @ base
            # children keep following via world(p); only translation is added here
        W[n] = base
        return W[n]
    for n in B: world(n)
    return deform(W)
SMILE_GAIN = 2.5   # ~1-1.4 cm at the mouth corners; 1.0 was too subtle to read
smile = {}
for side, sx in (('L', 1), ('R', -1)):
    for b, off in {'Lip_Sticky_Up': (0.0035, 0.0055, -0.0015), 'Lip_Sticky_Down': (0.0035, 0.0045, -0.0015),
                   'Lip_Up_3': (0.0025, 0.0045, -0.001), 'Lip_Down_2': (0.002, 0.003, -0.001),
                   'Lip_Up_2': (0.001, 0.002, 0.0), 'Lip_Down_1': (0.0005, 0.0015, 0.0),
                   'Cheek_Up_1': (0.001, 0.003, 0.0005), 'Cheek_Up_2': (0.0015, 0.0035, 0.0005),
                   'SmileLine_1': (0.001, 0.0025, 0.0), 'SmileLine_2': (0.0015, 0.003, 0.0),
                   'SmileLine_3': (0.0015, 0.0025, -0.0005), 'SmileLine_4': (0.001, 0.002, -0.0005)}.items():
        name = f'{b}_{side}'
        if name in B: smile[name] = (off[0] * sx * SMILE_GAIN, off[1] * SMILE_GAIN, off[2] * SMILE_GAIN)
happy = add(d_of('Face_Talk_Joy', fj_up, UPPER), d_offsets(smile))
custom['MoodHappy'] = (happy, True)
custom['DialogueHappy'] = (happy, True)
for k in custom: plan.pop(k, None)

# Calmer resting face: upper lids lowered a little in the base mesh.
REST_LIDS = 0.18
rest_adj = d_of('Face_Blink', bl, LIDS_UP, REST_LIDS)

result = {}
report = {'scale': SCALE, 'rest_check_max_offset': check, 'rest_lids': REST_LIDS, 'morphs': {}}
def store(morph, d, uses_lids, info):
    for mesh, dd in d.items():
        if uses_lids and mesh in rest_adj:
            dd = dd - rest_adj[mesh]            # morph targets stay absolute, so measure from the new resting lids
        if np.abs(dd).max() > 1e-4:
            result[f'{mesh}|{morph}'] = np.asarray(dd, np.float32)
    info['max_offset'] = {m: round(float(np.abs(v).max()), 3) for m, v in d.items()}
    report['morphs'][morph] = info
for morph, (anim, bones, frame, st) in plan.items():
    store(morph, d_of(anim, frame, bones, st), bool(bones & sel(r'^Eyelid')), {'anim': anim, 'frame': frame, 'strength': st})
for morph, (d, uses_lids) in custom.items():
    store(morph, d, uses_lids, {'anim': 'custom'})
for mesh, dd in rest_adj.items():
    if np.abs(dd).max() > 1e-4:
        result[f'{mesh}|_RestBasis'] = np.asarray(dd, np.float32)
np.savez_compressed(out_npz, **result)
json.dump(report, open(report_path, 'w'), indent=1)
print('BAKE_OK', len(plan) + len(custom), 'morphs', len(result), 'arrays; rest check', {k: round(v, 3) for k, v in check.items()})
