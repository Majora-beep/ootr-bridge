"""Blender side of tools/export_oot_bmd.py: decimate skinned meshes, keeping corner UVs and bone weights.

    blender -b --factory-startup --python-exit-code 1 --python tools/blender_decimate.py -- in.npz out.npz

in.npz, per mesh g (0..n-1): pos{g} (P,3) positions, tri{g} (T,3) position indices, uv{g} (T*3,2) corner UVs,
wj{g}/ww{g} (P,K) joint indices / weights (-1 = unused), ratio{g} (decimate ratio; 1 = untouched), plus n.
out.npz: the same keys after decimation, with nrm{g} (T*3,3) smooth corner normals added. Only geometry passes
through Blender; the skeleton never does, so joint names and bind matrices stay exactly as SuperBMD expects.
"""
import sys

import bpy
import numpy as np
from mathutils import kdtree

args = sys.argv[sys.argv.index("--") + 1:]


def transfer_normals(pos, tri, nin, co, tris_v, lt):
    """Corner normals from the original model instead of Blender's recomputed smooth normals. Recomputed, 10-30% of
    the corners on boots, belt, gloves and hood pointed inwards (thin layers, triangles the collapse turned over), and
    TP lights those near-black. Each output corner takes the normal of the original corner nearest to it whose normal
    agrees best with the output triangle's facing (so the two sides of a thin layer don't swap)."""
    corners = pos[tri].reshape(-1, 3)
    tree = kdtree.KDTree(len(corners))
    for i, c in enumerate(corners):
        tree.insert(c, i)
    tree.balance()
    fn = np.empty(len(lt) * 3, np.float32)
    lt.foreach_get("normal", fn)
    fn = fn.reshape(-1, 3)
    out = np.empty((len(tris_v) * 3, 3), np.float32)
    for t, (a, b, c) in enumerate(tris_v):
        f = fn[t]
        for k, v in enumerate((a, b, c)):
            best, bd = None, -2.0
            for _, idx, _ in tree.find_n(co[v], 8):
                d = float(np.dot(nin[idx], f))
                if d > bd:
                    best, bd = idx, d
            out[t * 3 + k] = nin[best]
    return out
src = np.load(args[0])
out = {"n": src["n"]}

for g in range(int(src["n"])):
    pos, tri, uv = src[f"pos{g}"], src[f"tri{g}"], src[f"uv{g}"]
    wj, ww, ratio = src[f"wj{g}"], src[f"ww{g}"], float(src[f"ratio{g}"])

    me = bpy.data.meshes.new(f"m{g}")
    me.from_pydata(pos.tolist(), [], tri.tolist())
    # from_pydata keeps face order, so corner UVs line up with tri rows (validate below may drop duplicates; set the
    # UVs first)
    layer = me.uv_layers.new(name="uv")
    layer.data.foreach_set("uv", uv.astype(np.float32).ravel())
    me.validate(clean_customdata=False)
    ob = bpy.data.objects.new(f"o{g}", me)
    bpy.context.scene.collection.objects.link(ob)

    groups = {}
    for v in range(len(pos)):
        for j, w in zip(wj[v], ww[v]):
            if j < 0 or w <= 0:
                continue
            vg = groups.get(int(j))
            if vg is None:
                vg = groups[int(j)] = ob.vertex_groups.new(name=str(int(j)))
            vg.add([v], float(w), "REPLACE")

    if ratio < 1.0:
        mod = ob.modifiers.new("dec", "DECIMATE")
        mod.decimate_type = "COLLAPSE"
        mod.ratio = ratio
        mod.use_collapse_triangulate = True
        bpy.context.view_layer.objects.active = ob
        for o in bpy.context.view_layer.objects:
            o.select_set(o is ob)
        bpy.ops.object.modifier_apply(modifier=mod.name)

    me = ob.data
    me.calc_loop_triangles()
    for p in me.polygons:
        p.use_smooth = True
    nv = len(me.vertices)
    co = np.empty(nv * 3, np.float32)
    me.vertices.foreach_get("co", co)
    lt = me.loop_triangles
    tris_v = np.empty(len(lt) * 3, np.int64)
    lt.foreach_get("vertices", tris_v)
    loops = np.empty(len(lt) * 3, np.int64)
    lt.foreach_get("loops", loops)
    luv = np.empty(len(me.loops) * 2, np.float32)
    me.uv_layers["uv"].data.foreach_get("uv", luv)
    lnrm = np.empty(len(me.loops) * 3, np.float32)
    me.corner_normals.foreach_get("vector", lnrm)

    K = wj.shape[1]
    oj = np.full((nv, K), -1, np.int64)
    ow = np.zeros((nv, K), np.float32)
    names = {vg.index: int(vg.name) for vg in ob.vertex_groups}
    for v in me.vertices:
        best = sorted(((ge.weight, names[ge.group]) for ge in v.groups if ge.weight > 0), reverse=True)[:K]
        for k, (w, j) in enumerate(best):
            oj[v.index, k], ow[v.index, k] = j, w

    out[f"pos{g}"] = co.reshape(-1, 3)
    out[f"tri{g}"] = tris_v.reshape(-1, 3)
    out[f"uv{g}"] = luv.reshape(-1, 2)[loops]
    out[f"nrm{g}"] = transfer_normals(pos, tri, src[f"nin{g}"], co.reshape(-1, 3), tris_v.reshape(-1, 3), lt)
    out[f"wj{g}"], out[f"ww{g}"] = oj, ow
    print(f"mesh {g}: {len(tri)} -> {len(lt)} triangles, {len(pos)} -> {nv} vertices", flush=True)

np.savez(args[1], **out)
