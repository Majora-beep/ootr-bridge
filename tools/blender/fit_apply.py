# Blender 5.0 + PyNifly. Stage 2 of the fit: deform Link's meshes so his joints sit on Skyrim's
# skeleton, move his skin weights onto Skyrim bones, and bind the meshes to Skyrim's skeleton.
# usage: blender --background --python fit_apply.py -- <adult_link_scaled.blend> <out_dir>
# Never saves user preferences.
import bpy, sys, os, json, math
import numpy as np
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(__file__))
from bone_map import BONE_MAP, SIDES

argv = sys.argv[sys.argv.index('--') + 1:]
scaled_blend, out_dir = argv
bpy.ops.wm.open_mainfile(filepath=scaled_blend)
link_arm = bpy.data.objects['LinkArmature']
sky_arm = bpy.data.objects['SkyrimSkeleton']
link_meshes = [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == link_arm]
# Drop the comparison body from stage 1.
for o in list(bpy.data.objects):
    if o.type in ('MESH', 'ARMATURE') and o not in link_meshes and o not in (link_arm, sky_arm):
        bpy.data.objects.remove(o)

LB = link_arm.data.bones
L = {b.name: (link_arm.matrix_world @ b.head_local) for b in LB}
S = {b.name: (sky_arm.matrix_world @ b.head_local) for b in sky_arm.data.bones}

# ---- segments to fit: (OoT bone, OoT end joint, Skyrim bone, Skyrim end joint) ----
segments = [('Skl_Root', 'Spine_2', 'NPC Pelvis', 'NPC Spine2'),   # lower torso
            ('Spine_1', 'Spine_2', 'NPC Spine', 'NPC Spine2'),
            ('Spine_2', 'Head', 'NPC Spine2', 'NPC Head'),        # chest + neck as one span
            ('Neck', 'Head', 'NPC Spine2', 'NPC Head')]
end_bones = {}  # bone -> parent bone whose rotation it reuses (no stretch)
for os_, ss in SIDES:
    segments += [('Clavicle' + os_, 'Arm_1' + os_, 'NPC Clavicle' + ss, 'NPC UpperArm' + ss),
                 ('Arm_1' + os_, 'Arm_2' + os_, 'NPC UpperArm' + ss, 'NPC Forearm' + ss),
                 ('Arm_2' + os_, 'Wrist' + os_, 'NPC Forearm' + ss, 'NPC Hand' + ss),
                 ('Leg_1' + os_, 'Leg_2' + os_, 'NPC Thigh' + ss, 'NPC Calf' + ss),
                 ('Leg_2' + os_, 'Ankle' + os_, 'NPC Calf' + ss, 'NPC Foot' + ss),
                 ('Ankle' + os_, 'Toe' + os_, 'NPC Foot' + ss, 'NPC Toe0' + ss)]
    end_bones['Wrist' + os_] = 'Arm_2' + os_
    end_bones['Toe' + os_] = 'Ankle' + os_
    for i, letter in enumerate('ABCDE'):
        f = [f'Finger_{letter}_{j}{os_}' for j in (1, 2, 3)]
        s = [f'NPC Finger{i}{j}{ss}' for j in (0, 1, 2)]
        segments += [(f[0], f[1], s[0], s[1]), (f[1], f[2], s[1], s[2])]
        end_bones[f[2]] = f[1]

def seg_matrix(lh, lc, sh, sc):
    """Map the Link segment lh->lc onto Skyrim's sh->sc: rotate onto it and stretch along it."""
    dl, ds = (lc - lh), (sc - sh)
    if dl.length < 1e-4 or ds.length < 1e-4:
        return Matrix.Translation(sh - lh)
    rot = dl.normalized().rotation_difference(ds.normalized()).to_matrix().to_4x4()
    k = ds.length / dl.length
    a = dl.normalized()
    stretch = Matrix.Identity(4)
    for r in range(3):
        for c in range(3):
            stretch[r][c] += (k - 1) * a[r] * a[c]
    return Matrix.Translation(sh) @ rot @ stretch @ Matrix.Translation(-lh)

M = {}
ROT = {}
for lb, lc, sb, sc in segments:
    M[lb] = seg_matrix(L[lb], L[lc], S[sb], S[sc])
    ROT[lb] = M[lb].to_3x3().normalized()
for b, parent in end_bones.items():
    rot = M[parent].to_3x3()
    # Reuse the parent's rotation without its stretch, pinned at the Skyrim joint.
    q = rot.to_quaternion().to_matrix().to_4x4()
    sk = BONE_MAP[b]
    M[b] = Matrix.Translation(S[sk]) @ q @ Matrix.Translation(-L[b])
M['Head'] = Matrix.Translation(S['NPC Head'] - L['Head'])
M['Root'] = Matrix.Identity(4)

def nearest(bone_name, table):
    b = LB.get(bone_name)
    while b is not None and b.name not in table:
        b = b.parent
    return b.name if b is not None else None

# ---- deform meshes (linear blend skinning with the per-bone matrices) ----
mats = {}
for bname in LB.keys():
    key = nearest(bname, M)
    mats[bname] = np.array(M[key] if key else Matrix.Identity(4))

for ob in link_meshes:
    me = ob.data
    n = len(me.vertices)
    co = np.empty(n * 3); me.vertices.foreach_get('co', co); co = co.reshape(n, 3)
    world = np.array(ob.matrix_world)
    co_h = np.c_[co, np.ones(n)] @ world.T
    acc = np.zeros((n, 4)); wsum = np.zeros(n)
    gname = {g.index: g.name for g in ob.vertex_groups}
    for v in me.vertices:
        for g in v.groups:
            if g.weight <= 0: continue
            m = mats.get(gname[g.group])
            if m is None: continue
            acc[v.index] += g.weight * (m @ co_h[v.index])
            wsum[v.index] += g.weight
    head_m = np.array(M['Head'])
    for i in np.where(wsum == 0)[0]:
        acc[i] = head_m @ co_h[i]; wsum[i] = 1
    new_world = acc[:, :3] / wsum[:, None]
    inv = np.linalg.inv(world)
    new_local = (np.c_[new_world, np.ones(n)] @ inv.T)[:, :3]
    me.vertices.foreach_set('co', new_local.ravel())
    me.update()

# ---- move weights onto Skyrim bones ----
def sky_target(bname):
    key = nearest(bname, BONE_MAP)
    return BONE_MAP[key] if key else 'NPC Head'

spine_z = [S['NPC Spine'].z, S['NPC Spine1'].z, S['NPC Spine2'].z]
def spine_split(z):
    """Share a torso weight between Spine/Spine1/Spine2 by height."""
    a, b, c = spine_z
    if z <= a: return {'NPC Spine': 1.0}
    if z >= c: return {'NPC Spine2': 1.0}
    if z <= b:
        t = (z - a) / (b - a); return {'NPC Spine': 1 - t, 'NPC Spine1': t}
    t = (z - b) / (c - b); return {'NPC Spine1': 1 - t, 'NPC Spine2': t}

summary = {}
for ob in link_meshes:
    me = ob.data
    gname = {g.index: g.name for g in ob.vertex_groups}
    new_w = {}
    for v in me.vertices:
        z = (ob.matrix_world @ v.co).z
        for g in v.groups:
            if g.weight <= 0: continue
            tgt = sky_target(gname[g.group])
            parts = spine_split(z) if tgt in ('NPC Spine', 'NPC Spine2') else {tgt: 1.0}
            for t, f in parts.items():
                new_w.setdefault(t, {}).setdefault(v.index, 0.0)
                new_w[t][v.index] += g.weight * f
    for g in list(ob.vertex_groups):
        ob.vertex_groups.remove(g)
    for t, d in new_w.items():
        vg = ob.vertex_groups.new(name=t)
        for idx, w in d.items():
            vg.add([idx], min(w, 1.0), 'REPLACE')
    summary[ob.name] = sorted(new_w)
    # rebind to the Skyrim skeleton
    mw = ob.matrix_world.copy()
    for mod in list(ob.modifiers):
        if mod.type == 'ARMATURE':
            ob.modifiers.remove(mod)
    ob.parent = sky_arm
    ob.matrix_world = mw
    mod = ob.modifiers.new('Armature', 'ARMATURE'); mod.object = sky_arm

bpy.data.objects.remove(link_arm)
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out_dir, 'adult_link_fitted.blend'))
json.dump(summary, open(os.path.join(out_dir, 'weights_summary.json'), 'w'), indent=1)
print('FIT_APPLY_OK', len(link_meshes), 'meshes')
