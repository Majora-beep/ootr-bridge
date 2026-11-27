# Blender 5.0: give Link's arms and shoulders (gauntlets, sleeves, vest shoulders) Skyrim's own body weights.
# The remake's helper-bone weights don't survive Skyrim's arm/twist animation (the gauntlets flare and the
# vest shoulders swing out). For every vertex that follows an arm or clavicle bone, the weights are blended
# toward the weights of the nearest points of Skyrim's vanilla body, moved onto Link's skeleton
# (vanilla_weights_npz.py). The blend amount grows with the vertex's arm share, so pure torso areas
# (the chest, back panel) keep their current weights and there is no seam. Hand and finger weights are kept.
# usage: blender --background --python arm_weights.py -- <in.blend> <vanilla_on_link.npz> <out.blend>
import bpy, sys, re, os
import numpy as np
from mathutils import kdtree, Vector

argv = sys.argv[sys.argv.index('--') + 1:]
src, npz_path, dst = argv
bpy.ops.wm.open_mainfile(filepath=src)
sky = bpy.data.objects['SkyrimSkeleton']
data = np.load(npz_path)
vpos, vw, vbones = data['pos'], data['weights'], [str(b) for b in data['bones']]

def blender_name(nif):                       # 'NPC L Forearm [LLar]' -> 'NPC Forearm.L'
    n = re.sub(r'\s*\[.*\]$', '', nif)
    m = re.match(r'^(NPC) ([LR]) (.*)$', n)
    return f'{m.group(1)} {m.group(3)}.{m.group(2)}' if m else n
BN = {b.name.lower(): b.name for b in sky.data.bones}
vnames = []
for b in vbones:
    bn = blender_name(b)
    vnames.append(BN.get(bn.lower()))
    if vnames[-1] is None: print('  !! no blender bone for', b, '->', bn)

ARM = ('Clavicle', 'UpperArm', 'UpperarmTwist', 'Forearm', 'ForearmTwist')
def is_arm(n): return any(n.startswith('NPC ' + a) for a in ARM)
def is_hand(n): return n.startswith(('NPC Hand', 'NPC Finger')) or ' Finger' in n
TORSO = {'NPC Spine', 'NPC Spine1', 'NPC Spine2', 'NPC Neck', 'NPC Pelvis'}

SN = {b.name: sky.matrix_world @ b.head_local for b in sky.data.bones}
kd = kdtree.KDTree(len(vpos))
for i, p in enumerate(vpos): kd.insert(Vector(p), i)
kd.balance()
K = 8

def smooth(t):
    t = max(0.0, min(1.0, t)); return t * t * (3 - 2 * t)

# Skyrim's own split between the upper-arm bones (UpperArm / UpperarmTwist1 / 2 / Forearm) at each position along
# the upper arm, from the vanilla body on Link's skeleton. Every sleeve layer uses the SAME split at the same spot,
# so in twisting poses (bow draw) shirt and tunic sleeves turn together instead of crossing.
import math
ARM_PROFILE = {}
for s_ in 'LR':
    j, e = SN['NPC UpperArm.' + s_], SN['NPC Forearm.' + s_]; ax = e - j; L = ax.length; ax = ax / L
    acc = {}
    for i, p in enumerate(vpos):
        if (p[0] < 0) != (s_ == 'L'): continue
        d = Vector(p) - j; t = d.dot(ax) / L
        if t < -0.1 or t > 1.0 or (d - ax * d.dot(ax)).length > 9: continue
        ws = {vnames[jj]: float(vw[i, jj]) for jj in np.nonzero(vw[i])[0] if vnames[jj]}
        armw = {k: w for k, w in ws.items() if is_arm(k) and not k.startswith('NPC Clavicle')}
        sa = sum(armw.values())
        if sa < 0.6 * sum(ws.values()): continue
        b = int(math.floor(t / 0.05)); row = acc.setdefault(b, {})
        for k, w in armw.items(): row[k] = row.get(k, 0) + w / sa
    for b, row in acc.items():
        z = sum(row.values()); ARM_PROFILE[(s_, b)] = {k: w / z for k, w in row.items()}
# Cylindrical lookup of Skyrim's arm surface around Link's upper-arm axis: (side, t bin, angle bin) -> vanilla points
# (radius, weights). A sleeve vertex takes the weights of the vanilla ARM SURFACE at the same position along the arm
# and the same angle around it (innermost points in that cell), so the underarm gets Skyrim's armpit blend instead
# of swinging fully with the arm (which webbed the armpit), and all layers at one spot get identical weights.
CYL, CTB, CAB = {}, 0.05, 24
CYL_FRAME = {}
for s_ in 'LR':
    j, e = SN['NPC UpperArm.' + s_], SN['NPC Forearm.' + s_]; ax = e - j; L = ax.length; ax = ax / L
    ref = (Vector((0, 1, 0)) - ax * ax.y).normalized(); CYL_FRAME[s_] = (j, ax, L, ref, ax.cross(ref))
def cyl(s_, co):
    j, ax, L, ref, side = CYL_FRAME[s_]
    d = co - j; along = d.dot(ax); radial = d - ax * along
    return along / L, radial.length, int((math.atan2(radial.dot(side), radial.dot(ref)) + math.pi) / (2 * math.pi) * CAB) % CAB
for i, p in enumerate(vpos):
    s_ = 'L' if p[0] < 0 else 'R'
    t, r, ab = cyl(s_, Vector(p))
    if t < -0.6 or t > 1.0 or r > 12: continue
    ws = {vnames[jj]: float(vw[i, jj]) for jj in np.nonzero(vw[i])[0] if vnames[jj]}
    ws = {k: w for k, w in ws.items() if is_arm(k) or k in TORSO}
    if ws: CYL.setdefault((s_, int(math.floor(t / CTB)), ab), []).append((r, ws))
def vanilla_surface(s_, co):
    t, r, ab = cyl(s_, co); tb = int(math.floor(t / CTB))
    cand = [c for dt in (-1, 0, 1) for da in (-1, 0, 1) for c in CYL.get((s_, tb + dt, (ab + da) % CAB), [])]
    if not cand: return None
    rmin = min(c[0] for c in cand)
    acc = {}
    for rr, ws in cand:
        if rr > rmin + 1.0: continue
        for k, w in ws.items(): acc[k] = acc.get(k, 0) + w
    z = sum(acc.values())
    return {k: w / z for k, w in acc.items()} if z else None

def arm_profile(s_, t):
    b = int(math.floor(t / 0.05))
    for db in (0, -1, 1, -2, 2):
        if (s_, b + db) in ARM_PROFILE: return ARM_PROFILE[(s_, b + db)]
    return None
print('ARM_PROFILE', {k: {n.split(' ')[1]: round(w, 2) for n, w in v.items()} for k, v in sorted(ARM_PROFILE.items()) if k[0] == 'R' and k[1] % 4 == 0})

report = {}
for ob in bpy.data.objects:
    if ob.type != 'MESH' or ob.parent != sky: continue
    gname = {g.index: g.name for g in ob.vertex_groups}
    mw = ob.matrix_world
    newv = {}
    n_changed = 0
    old_arm = {}                                   # the remake's own arm share, used to recognise sleeves later
    for v in ob.data.vertices:
        old = {gname[g.group]: g.weight for g in v.groups if g.weight > 0}
        tot = sum(old.values())
        if tot <= 0: continue
        old = {k: w / tot for k, w in old.items()}
        arm = sum(w for k, w in old.items() if is_arm(k))
        old_arm[v.index] = arm
        if arm <= 0.001: continue
        alpha = smooth(arm / 0.25)
        hand = {k: w for k, w in old.items() if is_hand(k)}
        rest = 1.0 - sum(hand.values())
        # vanilla weights at the nearest body points (inverse distance squared), arm + torso bones only
        acc = {}
        hits = kd.find_n(mw @ v.co, K)
        for co, i, d in hits:
            f = 1.0 / (d * d + 0.25)
            for j in np.nonzero(vw[i])[0]:
                bn = vnames[j]
                if bn and (is_arm(bn) or bn in TORSO):
                    acc[bn] = acc.get(bn, 0.0) + f * float(vw[i, j])
        s = sum(acc.values())
        if s <= 0: continue
        van = {k: w / s * rest for k, w in acc.items()}
        new = dict(hand)
        old_nonhand = {k: w for k, w in old.items() if k not in hand}
        for k in set(old_nonhand) | set(van):
            new[k] = new.get(k, 0.0) + (1 - alpha) * old_nonhand.get(k, 0.0) + alpha * van.get(k, 0.0)
        newv[v.index] = new; n_changed += 1
    # Rigid garments: rules on top of the transfer.
    #  - gauntlets are stiff leather: nothing above the elbow may pull on them (it flares their elbow end)
    #  - clothes do not follow the clavicle (env CLAV_RULE=0 turns this off): Skyrim's idle is asymmetric and rolls
    #    the right clavicle ~14 deg (the left ~3), which visibly tilted Link's right shoulder (vest, tunic, strap)
    #    compared with the bind pose. Clavicle weight goes to the chest near the spine and to the upper arm toward
    #    the shoulder joint, for every garment layer alike so the layers keep moving together.
    base = ob.name.split('__')[0]
    rule = 'glove' if base.startswith('Glove_Arm') else 'vest' if os.environ.get('CLAV_RULE', '1') == '1' else None
    if rule:
        for v in ob.data.vertices:
            cur = newv.get(v.index) or {gname[g.group]: g.weight for g in v.groups if g.weight > 0}
            co = mw @ v.co
            side = 'L' if co.x < 0 else 'R'                       # Skyrim's left is -X
            out = {}
            for k, w in cur.items():
                if rule == 'glove' and k.startswith(('NPC UpperArm', 'NPC UpperarmTwist', 'NPC Clavicle')):
                    out['NPC Forearm.' + k[-1]] = out.get('NPC Forearm.' + k[-1], 0) + w
                elif rule == 'vest' and k.startswith('NPC Clavicle'):
                    s = k[-1]
                    x0 = abs(SN['NPC Clavicle.' + s].x); x1 = abs(SN['NPC UpperArm.' + s].x)
                    t = smooth((abs(co.x) - x0) / max(x1 - x0, 1e-3) * 1.15 - 0.15)
                    out['NPC Spine2'] = out.get('NPC Spine2', 0) + w * (1 - t)
                    out['NPC UpperArm.' + s] = out.get('NPC UpperArm.' + s, 0) + w * t
                else:
                    out[k] = out.get(k, 0) + w
            # the sleeveless vest (Hood_A) barely follows the arm: its shoulder corners were ~65% upper-arm (twist)
            # weighted from the vanilla transfer, so Skyrim's idle (right upper arm turned ~17 deg) tilted them.
            if base.startswith('Hood_A') and rule == 'vest':
                k_arm = float(os.environ.get('VEST_ARM', 0.35))
                moved = 0.0
                for k in list(out):
                    if k.startswith(('NPC UpperArm', 'NPC UpperarmTwist')):
                        moved += out[k] * (1 - k_arm); out[k] *= k_arm
                if moved: out['NPC Spine2'] = out.get('NPC Spine2', 0) + moved
            if out != cur:
                newv[v.index] = out; n_changed += 1
    # Sleeves (tunic Hood_B, shirt) move with the upper arm like a tube. The nearest-point transfer gave the inner
    # side of the sleeves 30-50% chest weight (the nearest vanilla points there are on the torso), so the sleeves
    # stretched and flared whenever the arm moved. Below the shoulder joint a sleeve vertex now follows only the
    # arm bones (their current ratio), blending into the chest over a short seam at the top; past mid upper arm it
    # eases back to the transferred weights (elbow / forearm handled there). Sleeve = the remake weighted it mostly
    # to the arm.
    # also the stitched hem trim (Angin_Shirt_Rope), so it stays on the sleeve edge. The rule fades in with the remake's
    # arm share (no hard cutoff: a cutoff left a crumpled band in the sleeve cap where ruled and unruled vertices met).
    if base.startswith(('Hood_B', 'Shirt_Inner', 'Angin_Shirt_Rope')) and os.environ.get('SLEEVE_RULE', '1') == '1':
        ns = 0
        for v in ob.data.vertices:
            f_in = smooth((old_arm.get(v.index, 0) - 0.1) / 0.4)
            if f_in <= 0: continue
            co = mw @ v.co
            s_ = 'L' if co.x < 0 else 'R'
            j, e = SN['NPC UpperArm.' + s_], SN['NPC Forearm.' + s_]
            ax = e - j; L = ax.length; ax = ax / L
            t = (co - j).dot(ax) / L
            if t < -0.45 or t > 0.85: continue
            cur = newv.get(v.index) or {gname[g.group]: g.weight for g in v.groups if g.weight > 0}
            tot = sum(cur.values())
            armw = arm_profile(s_, t) if os.environ.get('SLEEVE_PROFILE', '1') == '1' else None
            if armw is None: armw = {k: w for k, w in cur.items() if is_arm(k) and not k.startswith('NPC Clavicle')}
            sa = sum(armw.values())
            if sa <= 0: armw, sa = {'NPC UpperArm.' + s_: 1.0}, 1.0
            # seam profile copied from Skyrim's own sleeves (farm clothes, blacksmith, body): the shoulder seam rides
            # on the clavicle (~50% from t -0.3 to -0.1), the chest fades out above it, the arm takes over from t 0
            vs = vanilla_surface(s_, co) if os.environ.get('SLEEVE_CYL', '0') == '1' else None
            if vs is not None:
                back = smooth((t - 0.6) / 0.25)
                keep = 1 - (1 - back) * f_in
                newv[v.index] = {k: (1 - keep) * vs.get(k, 0) + keep * cur.get(k, 0) / tot for k in set(vs) | set(cur)}
                ns += 1; continue
            a = smooth((t + 0.2) / 0.3)                       # arm: 0 at t -0.2, 1 at t 0.1
            c = float(os.environ.get('SLEEVE_CMAX', 1.0)) * smooth((t + 0.45) / 0.25) if os.environ.get('SLEEVE_CLAV', '1') == '1' else 0.0
            back = smooth((t - 0.6) / 0.25)                   # t 0.6 -> 0.85: back to the transferred weights
            out = {k: w / sa * a for k, w in armw.items()}
            out['NPC Clavicle.' + s_] = out.get('NPC Clavicle.' + s_, 0) + (1 - a) * c
            out['NPC Spine2'] = out.get('NPC Spine2', 0) + (1 - a) * (1 - c)
            keep = 1 - (1 - back) * f_in                       # share of the transferred weights that stays
            out = {k: (1 - keep) * out.get(k, 0) + keep * cur.get(k, 0) / tot for k in set(out) | set(cur)}
            newv[v.index] = out; ns += 1
        print('SLEEVE', base, ns)
    for vi, new in newv.items():
        for g in ob.vertex_groups: g.remove([vi])
        for k, w in new.items():
            if w < 0.002: continue
            g = ob.vertex_groups.get(k) or ob.vertex_groups.new(name=k)
            g.add([vi], w, 'REPLACE')
    if n_changed: report[ob.name.split('__')[0]] = n_changed

# Covered inner layers copy the weights of the layer over them, so hidden cloth moves with the cloth that hides
# it. Without this the open top end of the shirt sleeves (separate tubes) follows the upper arm alone and swings
# out through the green tunic at the back of the shoulder when the arm reaches forward.
COVER = {}   # tried shirt <- tunic: it stretched the sleeve under the arm; kept for other layers
D_FULL, D_NONE = 3.0, 5.0
def weights_of(ob, v, gname):
    return {gname[g.group]: g.weight for g in v.groups if g.weight > 0}
for ob in [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == sky]:
    base = ob.name.split('__')[0]
    outer_keys = next((v for k, v in COVER.items() if base.startswith(k)), None)
    if not outer_keys: continue
    outer = [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == sky and o.name.split('__')[0].startswith(outer_keys)]
    pts = []
    for o in outer:
        gn = {g.index: g.name for g in o.vertex_groups}
        for v in o.data.vertices:
            w = weights_of(o, v, gn); t = sum(w.values())
            if t > 0: pts.append((o.matrix_world @ v.co, {k: x / t for k, x in w.items()}))
    okd = kdtree.KDTree(len(pts))
    for i, (co, _) in enumerate(pts): okd.insert(co, i)
    okd.balance()
    gname = {g.index: g.name for g in ob.vertex_groups}
    n = 0; upd = {}
    for v in ob.data.vertices:
        w = weights_of(ob, v, gname); t = sum(w.values())
        if t <= 0 or sum(x for k, x in w.items() if is_arm(k) or is_hand(k)) / t < 0.5: continue   # sleeves only
        co = ob.matrix_world @ v.co
        hits = okd.find_n(co, 4)
        if not hits or hits[0][2] >= D_NONE: continue
        b = 1 - smooth((hits[0][2] - D_FULL) / (D_NONE - D_FULL))
        acc = {}
        for _, i, d in hits:
            f = 1.0 / (d * d + 0.25)
            for k, x in pts[i][1].items(): acc[k] = acc.get(k, 0) + f * x
        sa = sum(acc.values())
        new = {k: (1 - b) * w.get(k, 0) / t + b * acc.get(k, 0) / sa for k in set(w) | set(acc)}
        upd[v.index] = new; n += 1
    for vi, new in upd.items():
        for g in ob.vertex_groups: g.remove([vi])
        for k, x in new.items():
            if x < 0.002: continue
            g = ob.vertex_groups.get(k) or ob.vertex_groups.new(name=k)
            g.add([vi], x, 'REPLACE')
    print('COVER', base, 'vertices', n, 'from', [o.name.split('__')[0] for o in outer])

# coordinate sanity check: Link's pelvis bone in the blend vs the npz space is printed for comparison
print('PELVIS_BLEND', tuple(round(c, 2) for c in sky.matrix_world @ sky.data.bones['NPC Pelvis'].head_local))
bpy.ops.wm.save_as_mainfile(filepath=dst)
print('ARM_WEIGHTS_OK', report)
