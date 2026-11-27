# Blender 5.0: make tunic/skirt/tassel/pouch vertices below the hips follow the thighs.
# Any vertex below the hip joints that has no leg weight gets a share of NPC Thigh.L/.R that grows
# with depth below the hips and depends on which side it's on; the rest stays on the torso.
# usage: blender --background --python skirt_weights.py -- <in.blend> <out.blend>
import bpy, sys, math

argv = sys.argv[sys.argv.index('--') + 1:]
src, dst = argv
bpy.ops.wm.open_mainfile(filepath=src)
sky = bpy.data.objects['SkyrimSkeleton']
S = {b.name: sky.matrix_world @ b.head_local for b in sky.data.bones}
hip_z = S['NPC Pelvis'].z      # ramp starts at the waist so short tunics blend smoothly
knee_z = S['NPC Calf.L'].z
half_w = abs(S['NPC Thigh.L'].x) * 1.4   # side blend width
MAX_FOLLOW = 0.4                          # gentle sway; more than this drags and stretches the short tunic
LEG = {'NPC Thigh.L', 'NPC Thigh.R', 'NPC Calf.L', 'NPC Calf.R', 'NPC Foot.L', 'NPC Foot.R', 'NPC Toe0.L', 'NPC Toe0.R'}
TORSO = {'NPC Pelvis', 'NPC Spine', 'NPC Spine1', 'NPC Spine2'}

def smooth(t):
    t = max(0.0, min(1.0, t)); return t * t * (3 - 2 * t)

changed = {}
for ob in bpy.data.objects:
    if ob.type != 'MESH' or ob.parent != sky:
        continue
    groups = {g.index: g.name for g in ob.vertex_groups}
    def vg(name):
        return ob.vertex_groups.get(name) or ob.vertex_groups.new(name=name)
    gl, gr = None, None
    n = 0
    for v in ob.data.vertices:
        co = ob.matrix_world @ v.co
        if co.z >= hip_z:
            continue
        ws = {groups[g.group]: g.weight for g in v.groups if g.weight > 0}
        if not ws or any(k in LEG for k in ws) or not all(k in TORSO for k in ws):
            continue
        depth = smooth((hip_z - co.z) / max(hip_z - knee_z, 1e-3) * 1.6)
        follow = MAX_FOLLOW * depth
        if follow <= 0.01:
            continue
        side_l = smooth(0.5 - co.x / (2 * half_w))   # Skyrim's left side is -X
        if gl is None:
            gl, gr = vg('NPC Thigh.L'), vg('NPC Thigh.R')
        for name, w in ws.items():
            ob.vertex_groups[name].add([v.index], w * (1 - follow), 'REPLACE')
        total = sum(ws.values())
        gl.add([v.index], total * follow * side_l, 'REPLACE')
        gr.add([v.index], total * follow * (1 - side_l), 'REPLACE')
        n += 1
    if n:
        changed[ob.name.split('__')[0]] = n

bpy.ops.wm.save_as_mainfile(filepath=dst)
print('SKIRT_OK', changed)
