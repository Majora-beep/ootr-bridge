# Blender 5.0: slim Link's forearms (gauntlets, metal plates, sleeve under them) toward Skyrim's proportions.
# The remake's gauntlets are ~1.3-1.5x thicker than Skyrim's forearm on the same skeleton, which reads as
# bulky in game. Every arm vertex near the forearm is pulled toward the forearm bone axis by ONE factor that
# depends only on the position along the forearm (not on the mesh), so stacked layers (sleeve < glove <
# metal plate) keep their order and cannot clip. Full slimming mid-forearm, easing back to 1 at the elbow
# and partly at the wrist so the hand still fits.
# usage: blender --background --python arm_slim.py -- <in.blend> <out.blend>   (env ARM_SLIM, default 0.8)
import bpy, sys, os
from mathutils import Vector
argv = sys.argv[sys.argv.index('--') + 1:]
src, dst = argv
SLIM = float(os.environ.get('ARM_SLIM', 0.8)); WRIST = 1 - (1 - SLIM) * 0.5
bpy.ops.wm.open_mainfile(filepath=src)
sky = bpy.data.objects['SkyrimSkeleton']
def H(n): return sky.matrix_world @ sky.data.bones[n].head_local
def smooth(t):
    t = max(0.0, min(1.0, t)); return t * t * (3 - 2 * t)
AX = {}
for s in 'LR':
    a, b = H('NPC Forearm.' + s), H('NPC Hand.' + s); AX[s] = (a, (b - a).normalized(), (b - a).length)
def factor(t):
    if t < -0.15 or t > 1.1: return 1.0
    up = smooth((t + 0.15) / 0.35)                          # elbow -> full at t 0.2
    down = SLIM + (WRIST - SLIM) * smooth((t - 0.7) / 0.3)  # full until t 0.7 -> WRIST at t 1.0
    tail = smooth((t - 1.0) / 0.1)                          # -> 1 just past the wrist
    f = 1 - (1 - down) * up
    return f + (1 - f) * tail
ARMB = ('NPC UpperArm', 'NPC UpperarmTwist', 'NPC Forearm', 'NPC ForearmTwist', 'NPC Hand', 'NPC Finger', 'NPC Clavicle')
report = {}
for ob in bpy.data.objects:
    if ob.type != 'MESH' or ob.parent != sky: continue
    gname = {g.index: g.name for g in ob.vertex_groups}
    mw = ob.matrix_world; mi = mw.inverted()
    keys = ob.data.shape_keys.key_blocks if ob.data.shape_keys else None
    n = 0
    for v in ob.data.vertices:
        w = {gname[g.group]: g.weight for g in v.groups if g.weight > 0}
        tot = sum(w.values())
        if tot <= 0 or sum(x for k, x in w.items() if k.startswith(ARMB)) / tot < 0.5: continue
        co = mw @ v.co
        a, ax, L = AX['L' if co.x < 0 else 'R']
        d = co - a; along = d.dot(ax); f = factor(along / L)
        if f >= 0.999: continue
        radial = d - ax * along
        delta = mi.to_3x3() @ (-radial * (1 - f))           # same offset for every shape key
        v.co += delta
        if keys:
            for kb in keys: kb.data[v.index].co += delta
        n += 1
    if n: report[ob.name.split('__')[0]] = n
# Snug short sleeves (env SLEEVE_SNUG, default 0.55, 1 = off): the remake models the short tunic sleeves flared for arms-down and
# moves them with cloth physics. Without physics a raised arm opens them into a stiff bell. Only the GAP between a
# sleeve and the shirt sleeve under it is compressed, measured against the real shirt surface (max shirt radius per
# position along the arm and angle around it, + MARGIN): r' = R_in + (r - R_in) * k. The shirt itself is not moved,
# so layers keep their order. (A fixed inner radius pushed the tunic sleeve inside the 5-6 unit thick shirt sleeve.)
import math
SNUG = float(os.environ.get('SLEEVE_SNUG', 0.55)); MARGIN = 0.5; TB, AB = 0.05, 24
if SNUG < 0.999:
    UA = {}
    for s_ in 'LR':
        j, e = H('NPC UpperArm.' + s_), H('NPC Forearm.' + s_); ax = (e - j).normalized()
        ref = (Vector((0, 1, 0)) - ax * ax.y).normalized(); UA[s_] = (j, ax, (e - j).length, ref, ax.cross(ref))
    def arm_share(ob, v, gname):
        w = {gname[g.group]: g.weight for g in v.groups if g.weight > 0}; tot = sum(w.values())
        return sum(x for k, x in w.items() if k.startswith(('NPC UpperArm', 'NPC UpperarmTwist'))) / tot if tot else 0
    def polar(co):
        s_ = 'L' if co.x < 0 else 'R'; j, ax, L, ref, side = UA[s_]
        d = co - j; along = d.dot(ax); radial = d - ax * along
        ang = math.atan2(radial.dot(side), radial.dot(ref))
        return s_, along / L, radial, int((ang + math.pi) / (2 * math.pi) * AB) % AB
    shirt = {}
    for ob in bpy.data.objects:
        if ob.type == 'MESH' and ob.parent == sky and ob.name.split('__')[0].startswith('Shirt_Inner'):
            gn = {g.index: g.name for g in ob.vertex_groups}
            for v in ob.data.vertices:
                if arm_share(ob, v, gn) < 0.3: continue
                s_, t, radial, ab = polar(ob.matrix_world @ v.co)
                key = (s_, int(math.floor(t / TB)), ab)
                shirt[key] = max(shirt.get(key, 0.0), radial.length)
    def r_in(s_, t, ab):
        tb = int(math.floor(t / TB)); best = 0.0
        for dt in (-1, 0, 1):
            for da in (-1, 0, 1):
                best = max(best, shirt.get((s_, tb + dt, (ab + da) % AB), 0.0))
        return best + MARGIN if best > 0 else None
    rep = {}
    for ob in bpy.data.objects:
        if ob.type != 'MESH' or ob.parent != sky: continue
        if ob.name.split('__')[0].startswith(('Glove', 'Hand', 'Shirt_Inner')): continue
        gname = {g.index: g.name for g in ob.vertex_groups}
        mw = ob.matrix_world; mi = mw.inverted()
        keys = ob.data.shape_keys.key_blocks if ob.data.shape_keys else None
        n = 0
        for v in ob.data.vertices:
            ua = arm_share(ob, v, gname)
            if ua < 0.3: continue
            s_, t, radial, ab = polar(mw @ v.co)
            g = smooth((t + 0.1) / 0.35) * (1 - smooth((t - 0.8) / 0.2)) * smooth((ua - 0.3) / 0.4)
            if g <= 0: continue
            R0 = r_in(s_, t, ab); r = radial.length
            if R0 is None or r <= R0: continue
            k = 1 - (1 - SNUG) * g
            delta = mi.to_3x3() @ (radial.normalized() * ((R0 + (r - R0) * k) - r))
            v.co += delta
            if keys:
                for kb in keys: kb.data[v.index].co += delta
            n += 1
        if n: rep[ob.name.split('__')[0]] = n
    print('SLEEVE_SNUG_OK', SNUG, 'shirt bins', len(shirt), rep)

# Link's bind joint positions for every bone, so compute_offsets.py can place bones no mesh is weighted to
# (e.g. the clavicles once clothes stop following them) instead of leaving them at vanilla positions.
import json
json.dump({b.name: list(sky.matrix_world @ b.head_local) for b in sky.data.bones},
          open(os.path.join(os.path.dirname(dst), 'bone_heads.json'), 'w'), indent=0)
bpy.ops.wm.save_as_mainfile(filepath=dst)
print('ARM_SLIM_OK', SLIM, report)
