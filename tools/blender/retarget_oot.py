# Blender 5.0 (PyNifly library): retarget a remake (OoT Switch 2) skeletal animation onto Link's Skyrim race skeleton
# and write a Skyrim SE .hkx.
#
# Why this works: fit_rigid.py posed Link's mesh onto Skyrim's skeleton by rotating each remake segment by ROT[j]
# (world). The remake animation moves a segment by D = W_raw(f) * W_raw(bind)^-1 (world delta). Skinning the fitted
# mesh reproduces the remake pose exactly when every mapped Skyrim bone's world rotation is
#     W_sky(f) = D * ROT^-1 * W_sky(bind)          (W_sky(bind) = Link's bind, read from his exported body NIF)
# The engine then needs local rotations relative to the race skeleton (including the OoTLink CME nodes, which may
# carry rotations): B_anim = (P_world * CME)^-1 * W_sky(f). Unmapped bones (twists, weapon nodes, ...) keep the
# skeleton's reference pose, so they follow their parents. The pelvis also gets the remake's hip motion.
#
# usage: blender --background --python retarget_oot.py -- <anim.json> <anim name> <remake.dae> <scaled.blend>
#        <fit_rot.json> <race skeleton.nif> <skeleton.hkx> <link body.nif> <out.hkx> [fps]
import sys, json, math, re, addon_utils
addon_utils.enable('io_scene_nifly')
import bpy
import xml.etree.ElementTree as ET
from mathutils import Matrix, Vector, Quaternion
from io_scene_nifly.pyn.blocks.niffile import NifFile
from io_scene_nifly.hkx import anim_skyrim as A
from io_scene_nifly.hkx.anim_fo4 import AnimationData, TrackData

argv = sys.argv[sys.argv.index('--') + 1:]
anim_json, anim_name, dae_path, scaled_blend, rot_json, skel_nif, skel_hkx, body_nif, out_hkx = argv[:9]
FPS = float(argv[9]) if len(argv) > 9 else 30.0
sys.path.insert(0, __import__('os').path.dirname(__file__))
from bone_map import CORE, PER_SIDE, SIDES

# ---------------- remake skeleton (DAE bind) ----------------
ns = {'c': 'http://www.collada.org/2005/11/COLLADASchema'}
root = ET.parse(dae_path).getroot()
R_PARENT, R_BIND = {}, {}
def walk(node, parent):
    if node.get('type') == 'JOINT':
        name = node.get('name')
        m = node.find('c:matrix', ns)
        vals = [float(x) for x in m.text.split()] if m is not None else [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]
        R_BIND[name] = Matrix([vals[0:4], vals[4:8], vals[8:12], vals[12:16]])
        R_PARENT[name] = parent; parent = name
    for ch in node.findall('c:node', ns): walk(ch, parent)
for vs in root.iter('{http://www.collada.org/2005/11/COLLADASchema}visual_scene'):
    for n in vs.findall('c:node', ns): walk(n, None)
def worlds(local):
    out = {}
    def w(n):
        if n in out: return out[n]
        p = R_PARENT[n]; out[n] = (w(p) if p else Matrix.Identity(4)) @ local[n]; return out[n]
    for n in local: w(n)
    return out
W0_RAW = worlds(R_BIND)

# ---------------- animation frames ----------------
data = json.load(open(anim_json))[anim_name]
bones = {k.split('|')[0]: v for k, v in data['bones'].items()}
NF = len(next(iter(bones.values())))
QUAT_BONES = {n for n, fr in bones.items() if any(abs(p[6] - 1.0) > 1e-6 for p in fr)}
print('QUATERNION BONES', len(QUAT_BONES), sorted(QUAT_BONES)[:12])
# Quaternion bones whose samples stop being unit quaternions (the clavicles: one component swings -1.9..1.6, a
# misread curve) are held at their frame-0 pose, which is a valid quaternion.
HOLD = {n for n in QUAT_BONES if any(abs(math.sqrt(sum(x * x for x in p[3:7])) - 1) > 0.05 for p in bones[n])}
for n in HOLD: bones[n] = [bones[n][0]] * len(bones[n])
print('HELD AT FRAME 0 (bad quaternion data)', sorted(HOLD))
def local_at(name, f):
    if name not in bones: return R_BIND[name]
    p = bones[name][min(f, len(bones[name]) - 1)]
    # The sampler labels every bone QUATERNION, but most store Euler XYZ radians (applied Rz*Ry*Rx) with a
    # placeholder w = 1; only some (e.g. clavicles) hold real quaternions. Decided once per bone: Euler bones have
    # w exactly 1 in every frame (quaternion curves are interpolated per component, so they drift off unit length).
    if name in QUAT_BONES:
        q = Quaternion((p[6], p[3], p[4], p[5])).normalized()
    else:
        q = (Matrix.Rotation(p[5], 3, 'Z') @ Matrix.Rotation(p[4], 3, 'Y') @ Matrix.Rotation(p[3], 3, 'X')).to_quaternion()
    return Matrix.Translation(Vector(p[0:3])) @ q.to_matrix().to_4x4() @ Matrix.Diagonal(Vector((p[7], p[8], p[9], 1)))

# ---------------- raw (remake) -> blend world similarity, from joint positions ----------------
bpy.ops.wm.open_mainfile(filepath=scaled_blend)
la = bpy.data.objects['LinkArmature']
LH = {b.name: la.matrix_world @ b.head_local for b in la.data.bones}
pairs = [n for n in ('Skl_Root', 'Spine_2', 'Head', 'Arm_1_L', 'Arm_2_L', 'Wrist_L', 'Arm_1_R', 'Arm_2_R', 'Wrist_R',
                     'Leg_1_L', 'Leg_2_L', 'Ankle_L', 'Leg_1_R', 'Leg_2_R', 'Ankle_R') if n in LH and n in W0_RAW]
import numpy as np
P = np.array([list(W0_RAW[n].to_translation()) for n in pairs]); Q = np.array([list(LH[n]) for n in pairs])
pc, qc = P.mean(0), Q.mean(0); H = (P - pc).T @ (Q - qc)
U, S_, Vt = np.linalg.svd(H); dd = np.sign(np.linalg.det(Vt.T @ U.T))
Rm = Vt.T @ np.diag([1, 1, dd]) @ U.T
scale = S_.sum() / ((P - pc) ** 2).sum() if dd > 0 else (S_[0] + S_[1] - S_[2]) / ((P - pc) ** 2).sum()
scale = float(scale); CR = Matrix(Rm.tolist()); CT = Vector((qc - scale * Rm @ pc).tolist())
res = max(((scale * (CR @ Vector(p.tolist())) + CT) - Vector(q.tolist())).length for p, q in zip(P, Q))
print('SIMILARITY scale %.4f max joint error %.3f' % (scale, res))
def raw_rot(m):
    r = m.to_3x3(); return Matrix([c.normalized() for c in r.transposed()]).transposed()

# ---------------- fitted (Skyrim) side ----------------
ROT = {k: Matrix(v) for k, v in json.load(open(rot_json)).items()}
def xf(x):
    r, t, s = x.rotation, x.translation, x.scale
    return Matrix.Translation(Vector(t)) @ Matrix([[*r[0], 0], [*r[1], 0], [*r[2], 0], [0, 0, 0, 1]]) @ Matrix.Scale(s, 4)
body = NifFile(body_nif)
W_BIND = {n: xf(node.transform) for n, node in body.nodes.items()}      # flat under the root: world bind
sk = NifFile(skel_nif)
S_LOCAL, S_PARENT = {}, {}
for n, node in sk.nodes.items():
    try: S_LOCAL[n] = xf(node.transform); S_PARENT[n] = node.parent.name if node.parent else None
    except Exception: pass
hsk = A.load_skyrim_skeleton(skel_hkx)
def qs(t, q): return Matrix.Translation(Vector(t[:3])) @ Quaternion((q[3], q[0], q[1], q[2])).to_matrix().to_4x4()
REF = {hsk.bones[i]: qs(p.translation, p.rotation) for i, p in enumerate(hsk.reference_pose)}

def nif_name(blender):           # 'NPC Clavicle.L' -> the NIF node name in the skeleton
    m = re.match(r'^NPC (.*)\.([LR])$', blender)
    key = f'NPC {m.group(2)} {m.group(1)}' if m else blender
    for n in S_LOCAL:
        if re.sub(r'\s*\[.*\]$', '', n).lower() == key.lower(): return n
    return None
MAP = {}                          # remake joint -> skyrim NIF node
for oot, skb in CORE.items():
    if oot in ('Root', 'Waist'): continue
    MAP[oot] = nif_name(skb)
for oot, skb in PER_SIDE.items():
    if oot.startswith(('Weapon', 'Wrist_Finger')): continue
    for os_, ss in SIDES: MAP[oot + os_] = nif_name(skb + ss)
MAP = {k: v for k, v in MAP.items() if v and k in W0_RAW and v in W_BIND}
SPINE1 = nif_name('NPC Spine1')
print('MAPPED', len(MAP), 'bones; Spine1 =', SPINE1)

ANIMATED = set(hsk.bones)
order = []
def topo(n):
    if n in order: return
    if S_PARENT.get(n) in S_LOCAL: topo(S_PARENT[n])
    order.append(n)
for n in S_LOCAL: topo(n)

# ---------------- per frame ----------------
step = max(1, int(round(30.0 / FPS)))
frames = list(range(0, NF, 1))
tracks = {b: TrackData() for b in hsk.bones}
pelvis = MAP['Skl_Root']
for f in frames:
    Wr = worlds({n: local_at(n, f) for n in R_BIND})
    target = {}
    for oot, skn in MAP.items():
        D = CR @ (raw_rot(Wr[oot]) @ raw_rot(W0_RAW[oot]).inverted()) @ CR.inverted()
        target[skn] = (D @ ROT.get(oot, Matrix.Identity(3)).inverted() @ W_BIND[skn].to_3x3()).to_quaternion()
    if SPINE1 and SPINE1 in W_BIND:
        Da = CR @ (raw_rot(Wr['Spine_1']) @ raw_rot(W0_RAW['Spine_1']).inverted()) @ CR.inverted()
        Db = CR @ (raw_rot(Wr['Spine_2']) @ raw_rot(W0_RAW['Spine_2']).inverted()) @ CR.inverted()
        Dm = Da.to_quaternion().slerp(Db.to_quaternion(), 0.5).to_matrix()
        target[SPINE1] = (Dm @ W_BIND[SPINE1].to_3x3()).to_quaternion()
    hip = W_BIND[pelvis].to_translation() + scale * (CR @ (Wr['Skl_Root'].to_translation() - W0_RAW['Skl_Root'].to_translation()))
    W = {}
    for n in order:
        p = S_PARENT.get(n); Pw = W[p] if p in W else Matrix.Identity(4)
        if n in ANIMATED:
            ref = REF[n]
            if n in target:
                rot = (Pw.to_3x3().inverted() @ target[n].to_matrix()).to_quaternion()
                t = ref.to_translation()
                if n == pelvis: t = Pw.inverted() @ hip
                loc = Matrix.Translation(t) @ rot.to_matrix().to_4x4()
            else:
                loc = ref
            tr = tracks[n]; q = loc.to_quaternion(); t = loc.to_translation()
            if tr.rotations and sum(a * b for a, b in zip((q.x, q.y, q.z, q.w), tr.rotations[-1])) < 0: q = -q
            tr.translations.append([t.x, t.y, t.z]); tr.rotations.append([q.x, q.y, q.z, q.w]); tr.scales.append([1.0, 1.0, 1.0])
        else:
            loc = S_LOCAL[n]
        W[n] = Pw @ loc

# sanity: largest frame-to-frame rotation per mapped bone (an idle should never jump)
jumps = []
for n in MAP.values():
    tr = tracks.get(n)
    if not tr or len(tr.rotations) < 2: continue
    m = max(2 * math.degrees(math.acos(min(1.0, abs(sum(a * b for a, b in zip(r0, r1)))))) for r0, r1 in zip(tr.rotations, tr.rotations[1:]))
    jumps.append((round(m, 1), n))
print('MAX FRAME-TO-FRAME ROTATION', sorted(jumps)[-5:])

# ---------------- write ----------------
anim = AnimationData()
anim.num_frames = len(frames); anim.frame_duration = 1.0 / 30.0
anim.duration = (len(frames) - 1) * anim.frame_duration
names = [b for b in hsk.bones][:99]           # vanilla animations carry 99 tracks (the animated body bones)
missing = []
for b in names:                               # havok bones with no node in the race skeleton: hold the reference pose
    tr = tracks[b]
    if len(tr.rotations) != len(frames):
        ref = REF[b]; q = ref.to_quaternion(); t = ref.to_translation()
        tr.translations = [[t.x, t.y, t.z]] * len(frames); tr.rotations = [[q.x, q.y, q.z, q.w]] * len(frames)
        tr.scales = [[1.0, 1.0, 1.0]] * len(frames); missing.append(b)
print('REF-ONLY TRACKS', missing)
anim.bone_names = names
anim.tracks = [tracks[b] for b in names]
anim.num_tracks = len(anim.tracks)
A.write_skyrim_animation(out_hkx, anim, ptr_size=8)
back = A.load_skyrim_animation(out_hkx)
print('RETARGET_OK', anim_name, 'frames', back.num_frames, 'tracks', len(back.tracks), '->', out_hkx)
