# Blender 5.0 + PyNifly. Proportion-preserving fit:
#  - each Link limb segment is only ROTATED to point the way Skyrim's bone points (no stretching),
#    with joints chained from Link's own pelvis, so his shape and proportions are kept;
#  - a copy of Skyrim's skeleton is moved onto Link's joints ("SkyrimSkeleton", Link-proportioned,
#    Skyrim bone names and orientations), the original is kept as "SkyrimReference";
#  - weights move onto Skyrim bone names; per-bone offsets (Link vs Skyrim, parent space) are written
#    for the SKSE plugin to apply after animation.
# usage: blender --background --python fit_rigid.py -- <adult_link_scaled.blend> <out_dir> <tag>
import bpy, sys, os, json
import numpy as np
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(__file__))
from bone_map import BONE_MAP, SIDES

argv = sys.argv[sys.argv.index('--') + 1:]
scaled_blend, out_dir, tag = argv
bpy.ops.wm.open_mainfile(filepath=scaled_blend)
link_arm = bpy.data.objects['LinkArmature']
ref = bpy.data.objects['SkyrimSkeleton']; ref.name = 'SkyrimReference'
link_meshes = [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == link_arm]
for o in list(bpy.data.objects):
    if o.type in ('MESH', 'ARMATURE') and o not in link_meshes and o not in (link_arm, ref):
        bpy.data.objects.remove(o)
for pb in ref.pose.bones:
    for c in list(pb.constraints): pb.constraints.remove(c)

LB = link_arm.data.bones
L = {b.name: (link_arm.matrix_world @ b.head_local) for b in LB}
S = {b.name: (ref.matrix_world @ b.head_local) for b in ref.data.bones}

# Chains in parent->child order: (OoT joint, Skyrim joint). Each segment between consecutive joints
# gets the rotation that turns Link's direction into Skyrim's; positions are chained (no stretch).
chains = [[('Skl_Root', 'NPC Pelvis'), ('Spine_1', 'NPC Spine'), ('Spine_2', 'NPC Spine2'), ('Neck', 'NPC Neck'), ('Head', 'NPC Head')]]
for os_, ss in SIDES:
    chains.append([('Spine_2', 'NPC Spine2'), ('Clavicle' + os_, 'NPC Clavicle' + ss), ('Arm_1' + os_, 'NPC UpperArm' + ss),
                   ('Arm_2' + os_, 'NPC Forearm' + ss), ('Wrist' + os_, 'NPC Hand' + ss)])
    chains.append([('Skl_Root', 'NPC Pelvis'), ('Leg_1' + os_, 'NPC Thigh' + ss), ('Leg_2' + os_, 'NPC Calf' + ss),
                   ('Ankle' + os_, 'NPC Foot' + ss), ('Toe' + os_, 'NPC Toe0' + ss)])
    # Fingers are NOT re-aimed: the hand stays rigid with the forearm, exactly as modelled (see below).

NEW = {'Skl_Root': L['Skl_Root'].copy()}   # Link's pelvis stays where it is (keeps his hip height)
ROT = {}
for chain in chains:
    for (a, sa), (b, sb) in zip(chain, chain[1:]):
        dl, ds = L[b] - L[a], S[sb] - S[sa]
        # Legs keep Link's own stance (only ~6 deg off Skyrim's); rotating them pushes the thighs through the tunic.
        # The torso keeps Link's own upright posture too (tilting it to Skyrim's spine angle caved the chest).
        spine = ('Skl_Root', 'Spine_1', 'Spine_2', 'Neck', 'Head')
        if (a.startswith(('Skl_Root', 'Leg_', 'Ankle_')) and b.startswith(('Leg_', 'Ankle_', 'Toe_')))                 or (a in spine and b in spine) or dl.length < 1e-4 or ds.length < 1e-4:
            q = Matrix.Identity(3)
        else:
            q = dl.normalized().rotation_difference(ds.normalized()).to_matrix()
        if a not in ROT: ROT[a] = q
        if b not in NEW: NEW[b] = NEW[a] + q @ dl
# end joints keep their parent's rotation; the head stays upright
for chain in chains:
    last, prev = chain[-1][0], chain[-2][0]
    ROT.setdefault(last, ROT[prev])
ROT['Head'] = Matrix.Identity(3)
ROT['Skl_Root'] = Matrix.Identity(3)
NEW.setdefault('Spine_1', NEW['Skl_Root'])

# Hand + fingers: rigid with the forearm (keeps Link's flat, natural hand); finger joints follow the wrist,
# so Skyrim's finger bones sit on his real knuckles.
for os_, ss in SIDES:
    w = 'Wrist' + os_
    mw = Matrix.Translation(NEW[w]) @ ROT[w].to_4x4() @ Matrix.Translation(-L[w])
    for letter in 'ABCDE':
        for j in (1, 2, 3):
            f = f'Finger_{letter}_{j}{os_}'
            NEW[f] = mw @ L[f]; ROT[f] = ROT[w]
# the per-joint fit rotations (world), for retargeting the remake's animations onto the fitted skeleton
json.dump({b: [list(r) for r in ROT[b]] for b in ROT}, open(os.path.join(out_dir, f'{tag}_fit_rot.json'), 'w'), indent=0)
M = {b: Matrix.Translation(NEW[b]) @ ROT[b].to_4x4() @ Matrix.Translation(-L[b]) for b in NEW if b in ROT}
M['Root'] = Matrix.Identity(4)

def nearest(name, table):
    b = LB.get(name)
    while b is not None and b.name not in table: b = b.parent
    return b.name if b is not None else None

mats = {n: np.array(M[nearest(n, M)] if nearest(n, M) else Matrix.Identity(4)) for n in LB.keys()}
for ob in link_meshes:
    me = ob.data; n = len(me.vertices)
    co = np.empty(n * 3); me.vertices.foreach_get('co', co); co = co.reshape(n, 3)
    world = np.array(ob.matrix_world); co_h = np.c_[co, np.ones(n)] @ world.T
    acc = np.zeros((n, 4)); wsum = np.zeros(n)
    gname = {g.index: g.name for g in ob.vertex_groups}
    for v in me.vertices:
        for g in v.groups:
            if g.weight > 0 and gname[g.group] in mats:
                acc[v.index] += g.weight * (mats[gname[g.group]] @ co_h[v.index]); wsum[v.index] += g.weight
    hm = np.array(M['Head'])
    for i in np.where(wsum == 0)[0]:
        acc[i] = hm @ co_h[i]; wsum[i] = 1
    new_local = (np.c_[acc[:, :3] / wsum[:, None], np.ones(n)] @ np.linalg.inv(world).T)[:, :3]
    me.vertices.foreach_set('co', new_local.ravel()); me.update()

# ---- Link-proportioned copy of Skyrim's skeleton ----
sky = ref.copy(); sky.data = ref.data.copy(); sky.name = 'SkyrimSkeleton'
bpy.context.scene.collection.objects.link(sky)
sky_to_new = {}
for oot, sk in BONE_MAP.items():
    if oot in NEW and sk not in sky_to_new:
        sky_to_new[sk] = NEW[oot]
sky_to_new['NPC Spine1'] = NEW['Spine_1'].lerp(NEW['Spine_2'], (S['NPC Spine1'].z - S['NPC Spine'].z) / max(S['NPC Spine2'].z - S['NPC Spine'].z, 1e-3))
# Pivots: Skyrim's spine/neck/head joints sit toward the back of the body and its animations are authored
# for that; the remake's sit mid-torso. Keep Link's heights but use Skyrim's front-back (Y) placement, so
# spine bends pivot where Skyrim expects. The mesh isn't moved (only bone positions change).
for sk in ('NPC Spine', 'NPC Spine1', 'NPC Spine2', 'NPC Neck', 'NPC Head'):
    v = sky_to_new[sk].copy(); v.y = S[sk].y; sky_to_new[sk] = v
bpy.ops.object.select_all(action='DESELECT')
bpy.context.view_layer.objects.active = sky; sky.select_set(True)
bpy.ops.object.mode_set(mode='EDIT')
inv = sky.matrix_world.inverted()
delta = {}
def walk(eb):
    if eb.name in sky_to_new:
        d = inv @ sky_to_new[eb.name] - eb.head
    else:
        d = delta.get(eb.parent.name, Vector()) if eb.parent else Vector()
    delta[eb.name] = d.copy()
    for c in eb.children: walk(c)
    eb.head += d; eb.tail += d
roots = [eb for eb in sky.data.edit_bones if eb.parent is None]
for r in roots: walk(r)
bpy.ops.object.mode_set(mode='OBJECT')
SN = {b.name: sky.matrix_world @ b.head_local for b in sky.data.bones}

# per-bone local offsets (parent space) for the SKSE plugin: Link minus Skyrim
offsets = {}
for b in sky.data.bones:
    rb = ref.data.bones[b.name]
    if b.parent is None: continue
    lt_link = (b.parent.matrix_local.inverted() @ b.matrix_local).to_translation()
    lt_sky = (rb.parent.matrix_local.inverted() @ rb.matrix_local).to_translation()
    d = lt_link - lt_sky
    if d.length > 0.05: offsets[b.name] = [round(v, 3) for v in d]

# ---- weights onto Skyrim names (torso split by the new joint heights) ----
spine_z = [SN['NPC Spine'].z, SN['NPC Spine1'].z, SN['NPC Spine2'].z]
def spine_split(z):
    a, b, c = spine_z
    if z <= a: return {'NPC Spine': 1.0}
    if z >= c: return {'NPC Spine2': 1.0}
    if z <= b: t = (z - a) / (b - a); return {'NPC Spine': 1 - t, 'NPC Spine1': t}
    t = (z - b) / (c - b); return {'NPC Spine1': 1 - t, 'NPC Spine2': t}
def target(n):
    k = nearest(n, BONE_MAP); return BONE_MAP[k] if k else 'NPC Head'

# The remake's "assist" helper bones are rotated partway between two bones in its own game; tying them fully
# to one Skyrim bone makes cloth swing with the whole arm/shoulder. Split them, and use Skyrim's own twist
# bones for the wrist helpers.
def split_for(n):
    for os_, ss in SIDES:
        table = {
            'Ph_Wrist_Assist_A' + os_: {'NPC ForearmTwist2' + ss: 1.0},
            'Ph_Wrist_Assist_B' + os_: {'NPC ForearmTwist1' + ss: 1.0},
            'Ph_Arm_1_Assist' + os_:   {'NPC UpperArm' + ss: 0.5, 'NPC Clavicle' + ss: 0.5},
            'Ph_Arm_1_Assist_B' + os_: {'NPC UpperArm' + ss: 0.5, 'NPC Clavicle' + ss: 0.5},
            'Ph_Elbow' + os_:          {'NPC UpperArm' + ss: 0.5, 'NPC Forearm' + ss: 0.5},
            'Ph_Clavicle_Assist' + os_: {'NPC Clavicle' + ss: 0.5, 'NPC Spine2': 0.5},
            'Ph_Shlder_Vest' + os_:    {'NPC Clavicle' + ss: 0.4, 'NPC Spine2': 0.6},
            'Ph_Shlder_Vest_Front' + os_: {'NPC Clavicle' + ss: 0.4, 'NPC Spine2': 0.6},
            'Ph_Eri' + os_:            {'NPC Clavicle' + ss: 0.4, 'NPC Spine2': 0.6},
        }
        if n in table: return table[n]
    return None
for ob in link_meshes:
    gname = {g.index: g.name for g in ob.vertex_groups}; new_w = {}
    for v in ob.data.vertices:
        z = (ob.matrix_world @ v.co).z
        for g in v.groups:
            if g.weight <= 0: continue
            parts = split_for(gname[g.group])
            if parts is None:
                t = target(gname[g.group])
                parts = spine_split(z) if t in ('NPC Spine', 'NPC Spine2') else {t: 1.0}
            for tt, f in parts.items():
                new_w.setdefault(tt, {}).setdefault(v.index, 0.0); new_w[tt][v.index] += g.weight * f
    for g in list(ob.vertex_groups): ob.vertex_groups.remove(g)
    for t, d in new_w.items():
        vg = ob.vertex_groups.new(name=t)
        for i, w in d.items(): vg.add([i], min(w, 1.0), 'REPLACE')
    mw = ob.matrix_world.copy()
    for md in list(ob.modifiers):
        if md.type == 'ARMATURE': ob.modifiers.remove(md)
    ob.parent = sky; ob.matrix_world = mw
    ob.modifiers.new('Armature', 'ARMATURE').object = sky

bpy.data.objects.remove(link_arm)
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out_dir, f'{tag}_rigid.blend'))
json.dump({'note': 'local translation offsets (Skyrim units, parent bone space) to add after animation for this race',
           'offsets': offsets}, open(os.path.join(out_dir, f'{tag}_bone_offsets.json'), 'w'), indent=1)
print('FIT_RIGID_OK', len(offsets), 'bones offset; pelvis', [round(v, 1) for v in SN['NPC Pelvis']], 'vs', [round(v, 1) for v in S['NPC Pelvis']])
