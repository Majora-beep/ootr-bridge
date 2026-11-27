"""Write adult Link as two Twilight Princess models (BMD) that keep OoT's own 327-joint skeleton, for Dusklight.

Same source as the Skyrim NIF (tools/export_oot_skeleton_nif.py): the bfres2dae Collada plus the finished per-material
diffuse textures from tools/convert_textures.py, so Link looks the same in both hosts. Steps:
  1. Copy the Collada twice, body and hair (BMD indexes vertex positions with 16 bits; OoT Link has ~70k unique
     positions, the hair alone ~34k), dropping the eye overlays Skyrim skips too (Eye_Outer, EyeShadow).
  2. Scale to TP units (metres x 100: Link is 166 u in TP and 1.68 m in OoT) in joint matrices, positions and inverse
     bind matrices, so the game draws him with an unscaled base matrix (scaled bases darken J3D's normal lighting).
  3. Rename the "Armature" node to "skeleton_root" (SuperBMD finds the skeleton by that name), keep only position,
     normal and the first UV per vertex (no vertex colours: GX would multiply them into the lighting), and give every
     material one diffuse texture <material>.png (512 px DXT from the Skyrim build, decoded to PNG).
  4. Simplify skin weights to 2 bones per vertex in tenths and cluster triangles by bone set (see simplify_skin):
     keeps the draw-packet count low enough for Dusklight's per-frame uniform buffer.
  5. Run SuperBMD (tools/superbmd/app) -> body.bmd / hair.bmd in bridge/dusklight-adapter/res/.
Joint names are kept, so the Dusklight adapter maps the pose stream onto J3D joints by name.

    python -I tools/export_oot_bmd.py [--no-convert]
"""
from __future__ import annotations

import copy
import json
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
DAE = ROOT / "exported" / "Player_Adult.Player_Adult" / "Player_Adult.dae"
TEXDIR = ROOT / "mod" / "textures" / "oot" / "link" / "adult"
WORK = ROOT / "work" / "dusklight" / "model"
OUT = ROOT / "bridge" / "dusklight-adapter" / "res"
SUPERBMD = ROOT / "tools" / "superbmd" / "app" / "SuperBMD.exe"
UNITS = 100.0  # TP units per metre
NSURI = "http://www.collada.org/2005/11/COLLADASchema"
NS = {"c": NSURI}
C = "{%s}" % NSURI
SKIP = ("Eye_Outer", "EyeShadow")
PARTS = {"hair": lambda name: name.startswith("Hairbase"), "body": lambda name: not name.startswith("Hairbase")}

ET.register_namespace("", NSURI)


def fl(el) -> np.ndarray:
    return np.array(el.text.split(), dtype=np.float64)


def put(el, arr: np.ndarray) -> None:
    el.text = " ".join(f"{v:.9g}" for v in np.asarray(arr).ravel())


def scale_matrix_text(el) -> None:
    """COLLADA <matrix>/float_array of 4x4 row-major matrices: scale the translation column."""
    m = fl(el).reshape(-1, 4, 4)
    m[:, :3, 3] *= UNITS
    put(el, m)


MIP_LEVELS = 4  # extra levels below the base image, written as <name>_mip<N>.png (SuperBMD's naming)
MAX_TEX = 512   # TP-like sharpness; also keeps the body's TEX1 near 3.5 MB


def pot_size(n: int) -> int:
    """Largest power of two <= n, capped: GX repeat-wrap and SuperBMD's mip chains need power-of-two sizes (the Skyrim
    textures are 384/768/1152/1536 wide in places)."""
    p = 1
    while p * 2 <= min(n, MAX_TEX):
        p *= 2
    return p


def is_cutout(mat: str) -> bool:
    return any(w in mat for w in CUTOUT_WORDS)


def bleed(rgba: np.ndarray, threshold: float = 0.5) -> np.ndarray:
    """Fill the colour of see-through texels from their opaque neighbours (repeatedly, until all are filled). The
    source leaves them black, and filtering / mipmaps then pulled that black into every cut-out edge: dark, blocky
    eyebrows and lashes in game. Alpha is untouched."""
    out = rgba.copy()
    rgb = out[..., :3].astype(np.float64)
    have = out[..., 3] >= threshold * 255
    if have.all() or not have.any():
        return out
    for _ in range(64):
        if have.all():
            break
        acc = np.zeros_like(rgb)
        cnt = np.zeros(have.shape)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)):
            h = np.roll(np.roll(have, dy, 0), dx, 1)
            acc += np.roll(np.roll(rgb, dy, 0), dx, 1) * h[..., None]
            cnt += h
        grow = (~have) & (cnt > 0)
        rgb[grow] = acc[grow] / cnt[grow][:, None]
        have = have | grow
    rgb[~have] = rgb[have].mean(axis=0)
    out[..., :3] = np.clip(np.rint(rgb), 0, 255).astype(np.uint8)
    return out


def cutout_mip(base: np.ndarray, size: tuple, coverage: float) -> np.ndarray:
    """One mip level of a cut-out texture: colour averaged with alpha weighting (premultiplied), alpha scaled so the
    share of texels passing the alpha test stays the base level's (thin brows / lashes otherwise fade out at range)."""
    im = Image.fromarray(base)
    a = np.asarray(im.getchannel("A").resize(size, Image.BOX), np.float64) / 255.0
    pre = base.astype(np.float64)
    pre[..., :3] *= pre[..., 3:4] / 255.0
    small = np.stack([np.asarray(Image.fromarray(pre[..., c].astype(np.float32), "F").resize(size, Image.BOX))
                      for c in range(3)], -1)
    rgb = np.where(a[..., None] > 1e-3, small / np.maximum(a[..., None], 1e-3), 0.0)
    lo, hi = 0.5, 8.0
    for _ in range(20):  # alpha gain k with mean(min(a * k, 1) >= 0.5) ~= base coverage
        k = (lo + hi) / 2
        if (np.minimum(a * k, 1.0) >= 0.5).mean() < coverage:
            lo = k
        else:
            hi = k
    out = np.dstack([np.clip(rgb, 0, 255), np.minimum(a * hi, 1.0) * 255]).astype(np.uint8)
    return bleed(out)


def textures(materials: list[str]) -> None:
    for mat in materials:
        src = TEXDIR / f"{mat}_d.dds"
        if not src.exists():
            raise SystemExit(f"missing texture {src}")
        im = Image.open(src).convert("RGBA")
        size = (pot_size(im.width), pot_size(im.height))
        if im.size != size:
            im = im.resize(size, Image.LANCZOS)
        if is_cutout(mat):
            base = bleed(np.asarray(im))
            Image.fromarray(base).save(WORK / f"{mat}.png")
            coverage = float((base[..., 3] >= 128).mean())
            w, h = base.shape[1], base.shape[0]
            for level in range(1, MIP_LEVELS + 1):
                w, h = max(w // 2, 4), max(h // 2, 4)
                Image.fromarray(cutout_mip(base, (w, h), coverage)).save(WORK / f"{mat}_mip{level}.png")
            continue
        im.save(WORK / f"{mat}.png")
        for level in range(1, MIP_LEVELS + 1):
            im = im.resize((max(im.width // 2, 4), max(im.height // 2, 4)), Image.LANCZOS)
            im.save(WORK / f"{mat}_mip{level}.png")


# GX can load at most 10 position matrices per draw, and SuperBMD starts a new draw packet whenever the next triangle
# (in file order) would need an 11th. Every distinct bone-weight mix is its own matrix, and the HD model has ~26k of
# them, so it came out as 6,912 packets. Dusklight's renderer pushes one uniform block (up to 3.8 KB) per packet into a
# fixed 24 MB per-frame buffer and aborts when it overflows, which is what crashed the game on F7. So: keep the two
# strongest bones per vertex, round the weights to tenths, and order each mesh's triangles so a packet's 10 matrices
# cover as many triangles as possible. About 977 packets for both parts.
MAX_INFLUENCES = 2
WEIGHT_STEPS = 10  # weights become multiples of 1/10


def simplify_weights(vcount: np.ndarray, v: np.ndarray, weights: np.ndarray) -> list[tuple]:
    """Per vertex: ((joint, steps), ...) with at most MAX_INFLUENCES entries whose steps add up to WEIGHT_STEPS."""
    out, k = [], 0
    for n in vcount:
        infl = sorted(((int(j), float(weights[w])) for j, w in v[k:k + n]), key=lambda t: -t[1])[:MAX_INFLUENCES]
        k += n
        tot = sum(w for _, w in infl) or 1.0
        q = [(j, round(w / tot * WEIGHT_STEPS)) for j, w in infl]
        q = [(j, s) for j, s in q if s > 0] or [(infl[0][0], WEIGHT_STEPS)]
        q[0] = (q[0][0], q[0][1] + WEIGHT_STEPS - sum(s for _, s in q))
        out.append(tuple(sorted(q)))
    return out


def cluster_triangles(keys: list[tuple], tris: np.ndarray) -> tuple[list[int], int]:
    """Triangle order that packs triangles into groups needing <= 10 distinct weight mixes. Greedy: seed a group with
    the most common triangle signature, then keep adding the signature that brings the most triangles per new matrix,
    always taking every signature already covered."""
    sigs: dict[frozenset, list[int]] = {}
    for t, tri in enumerate(tris):
        sigs.setdefault(frozenset(keys[i] for i in tri), []).append(t)
    by_mtx: dict[tuple, set] = {}
    for s in sigs:
        for m in s:
            by_mtx.setdefault(m, set()).add(s)
    left = set(sigs)
    order: list[int] = []
    groups = 0
    while left:
        cover = set(max(left, key=lambda s: len(sigs[s])))

        def take() -> None:
            for s in {s for m in cover for s in by_mtx[m] if s in left and s <= cover}:
                left.discard(s)
                order.extend(sigs[s])

        take()
        while len(cover) < 10:
            best, score = None, 0.0
            for s in {s for m in cover for s in by_mtx[m] if s in left}:
                new = len(s - cover)
                if 0 < new and len(cover) + new <= 10 and len(sigs[s]) / new > score:
                    best, score = s, len(sigs[s]) / new
            if best is None:
                break
            cover |= best
            take()
        groups += 1
    return order, groups


def simplify_skin(sk, mesh) -> int:
    """Rewrite a skin's vertex weights (simplify_weights) and its mesh's triangle order (cluster_triangles)."""
    vw = sk.find("c:vertex_weights", NS)
    joint_off = int(vw.find("c:input[@semantic='JOINT']", NS).get("offset"))
    w_in = vw.find("c:input[@semantic='WEIGHT']", NS)
    w_off, w_src = int(w_in.get("offset")), w_in.get("source")[1:]
    w_fa = next(s for s in sk.findall("c:source", NS) if s.get("id") == w_src).find("c:float_array", NS)
    vcount = np.array(vw.find("c:vcount", NS).text.split(), dtype=np.int64)
    v = np.array(vw.find("c:v", NS).text.split(), dtype=np.int64).reshape(-1, 2)[:, [joint_off, w_off]]
    keys = simplify_weights(vcount, v, fl(w_fa))

    # weights source: index s holds s / WEIGHT_STEPS
    put(w_fa, np.arange(WEIGHT_STEPS + 1) / WEIGHT_STEPS)
    w_fa.set("count", str(WEIGHT_STEPS + 1))
    for s in sk.findall("c:source", NS):
        if s.get("id") == w_src:
            s.find("c:technique_common/c:accessor", NS).set("count", str(WEIGHT_STEPS + 1))
    pairs = np.zeros((sum(len(k) for k in keys), 2), dtype=np.int64)
    r = 0
    for key in keys:
        for j, steps in key:
            pairs[r, joint_off], pairs[r, w_off] = j, steps
            r += 1
    vw.find("c:vcount", NS).text = " ".join(str(len(k)) for k in keys)
    vw.find("c:v", NS).text = " ".join(str(int(x)) for x in pairs.ravel())

    tris_el = mesh.find("c:triangles", NS)
    stride = max(int(i.get("offset")) for i in tris_el.findall("c:input", NS)) + 1
    vtx_off = int(tris_el.find("c:input[@semantic='VERTEX']", NS).get("offset"))
    p = np.array(tris_el.find("c:p", NS).text.split(), dtype=np.int64).reshape(-1, 3, stride)
    order, groups = cluster_triangles(keys, p[:, :, vtx_off])
    tris_el.find("c:p", NS).text = " ".join(str(int(x)) for x in p[order].ravel())
    return groups


# Dusklight's renderer also copies every draw's raw vertex data (7 bytes per triangle corner here: matrix index plus
# three u16 indices) into a fixed 5 MB per-frame vertex buffer shared with the whole scene, and aborts on overflow.
# The HD model is ~107k triangles (2.2 MB); TP Link is ~10k. So the big meshes are decimated in Blender (edge
# collapse, keeping UVs and bone weights) to ~36k triangles, ~0.75 MB. Small meshes (eyes, lashes, trims) stay as is.
BLENDER = Path(r"C:\Program Files\Blender Foundation\Blender 5.0\blender.exe")
KEEP_BELOW = 1000                     # triangles; smaller meshes are not decimated
# the face stays whole: decimating it moved its surface under the (undecimated) eyebrows, lashes and eyelids
# 2026-11-25, the user's call after the decimated build showed spikes and holes in game: full detail, as in Longshot
# (~107k triangles, ~2.2 MB of the 5 MB per-frame vertex buffer; the adapter's per-part caps were raised to match).
# Set FULL_DETAIL = False to go back to the decimated ~36k-triangle build.
FULL_DETAIL = True
RATIOS = {"Face_low": 1.0, "Hand_low": 0.5, "Teeth": 0.4}
PART_RATIO = {"body": 0.3, "hair": 0.25}


def ratio_for(part: str, geo_id: str, tris: int) -> float:
    if FULL_DETAIL or tris < KEEP_BELOW:
        return 1.0
    return next((r for k, r in RATIOS.items() if geo_id.startswith(k)), PART_RATIO[part])


def set_source(src, arr: np.ndarray) -> None:
    fa = src.find("c:float_array", NS)
    put(fa, arr)
    fa.set("count", str(arr.size))
    src.find("c:technique_common/c:accessor", NS).set("count", str(len(arr)))


def decimate(part: str, skinned: list) -> None:
    """Round-trip each skinned mesh through tools/blender_decimate.py and write the result back into the DAE."""
    data, meta = {"n": len(skinned)}, []
    for g, (sk, geo) in enumerate(skinned):
        mesh = geo.find("c:mesh", NS)
        srcs = {s.get("id"): s for s in mesh.findall("c:source", NS)}
        tris_el = mesh.find("c:triangles", NS)
        ins = {i.get("semantic"): (int(i.get("offset")), i.get("source")[1:]) for i in tris_el.findall("c:input", NS)}
        stride = max(o for o, _ in ins.values()) + 1
        pos_src = srcs[mesh.find("c:vertices/c:input[@semantic='POSITION']", NS).get("source")[1:]]
        uv_src, nrm_src = srcs[ins["TEXCOORD"][1]], srcs[ins["NORMAL"][1]]
        p = np.array(tris_el.find("c:p", NS).text.split(), dtype=np.int64).reshape(-1, 3, stride)
        pos = fl(pos_src.find("c:float_array", NS)).reshape(-1, 3)
        uv = fl(uv_src.find("c:float_array", NS)).reshape(-1, 2)
        nrm_in = fl(nrm_src.find("c:float_array", NS)).reshape(-1, 3)[p[:, :, ins["NORMAL"][0]].ravel()]

        vw = sk.find("c:vertex_weights", NS)
        joff = int(vw.find("c:input[@semantic='JOINT']", NS).get("offset"))
        w_in = vw.find("c:input[@semantic='WEIGHT']", NS)
        woff, wsrc_id = int(w_in.get("offset")), w_in.get("source")[1:]
        wsrc = next(s for s in sk.findall("c:source", NS) if s.get("id") == wsrc_id)
        wts = fl(wsrc.find("c:float_array", NS))
        vcount = np.array(vw.find("c:vcount", NS).text.split(), dtype=np.int64)
        v = np.array(vw.find("c:v", NS).text.split(), dtype=np.int64).reshape(-1, 2)
        K = 4
        wj = np.full((len(pos), K), -1, np.int64)
        ww = np.zeros((len(pos), K), np.float32)
        k = 0
        for vi, n in enumerate(vcount):
            best = sorted(((wts[e[woff]], e[joff]) for e in v[k:k + n]), reverse=True)[:K]
            k += n
            for c, (w, j) in enumerate(best):
                wj[vi, c], ww[vi, c] = j, w

        # Weld vertices that share a position (the HD model splits them at UV / hard-edge seams). Unwelded, each seam
        # is an open border to Blender: decimation pulled the two sides apart and opened cracks (dark holes in game).
        # UVs and normals stay per corner, so the seams themselves survive.
        _, first, weld = np.unique(np.round(pos, 3), axis=0, return_index=True, return_inverse=True)
        weld = weld.ravel()
        tri = weld[p[:, :, ins["VERTEX"][0]]]
        data.update({f"pos{g}": pos[first], f"tri{g}": tri,
                     f"uv{g}": uv[p[:, :, ins["TEXCOORD"][0]].ravel()], f"nin{g}": nrm_in,
                     f"wj{g}": wj[first], f"ww{g}": ww[first],
                     f"ratio{g}": ratio_for(part, geo.get("id"), len(p))})
        meta.append((tris_el, ins, stride, pos_src, uv_src, nrm_src, vw, joff, woff, wsrc))

    din, dout = WORK / f"{part}_decimate_in.npz", WORK / f"{part}_decimate_out.npz"
    np.savez(din, **data)
    cmd = [str(BLENDER), "-b", "--factory-startup", "--python-exit-code", "1",
           "--python", str(ROOT / "tools" / "blender_decimate.py"), "--", str(din), str(dout)]
    res = subprocess.run(cmd, capture_output=True, text=True)
    print("\n".join(l for l in res.stdout.splitlines() if l.startswith("mesh ")))
    if res.returncode != 0:
        raise SystemExit(f"Blender decimation failed for {part}:\n{res.stdout[-2000:]}\n{res.stderr[-2000:]}")
    out = np.load(dout)

    for g, (tris_el, ins, stride, pos_src, uv_src, nrm_src, vw, joff, woff, wsrc) in enumerate(meta):
        pos, tri = out[f"pos{g}"], out[f"tri{g}"]
        uv_u, uv_i = np.unique(np.round(out[f"uv{g}"], 6), axis=0, return_inverse=True)
        nrm_u, nrm_i = np.unique(np.round(out[f"nrm{g}"], 5), axis=0, return_inverse=True)
        set_source(pos_src, pos.astype(np.float64))
        set_source(uv_src, uv_u.astype(np.float64))
        set_source(nrm_src, nrm_u.astype(np.float64))
        p = np.zeros((len(tri), 3, stride), dtype=np.int64)
        p[:, :, ins["VERTEX"][0]] = tri
        p[:, :, ins["TEXCOORD"][0]] = uv_i.reshape(-1, 3)
        p[:, :, ins["NORMAL"][0]] = nrm_i.reshape(-1, 3)
        tris_el.set("count", str(len(tri)))
        tris_el.find("c:p", NS).text = " ".join(str(int(x)) for x in p.ravel())

        wj, ww = out[f"wj{g}"], out[f"ww{g}"]
        used = (wj >= 0) & (ww > 0)
        for vi in np.where(~used.any(axis=1))[0]:   # every vertex needs a bone; borrow the nearest weighted one
            ok = np.where(used.any(axis=1))[0]
            near = ok[np.argmin(((pos[ok] - pos[vi]) ** 2).sum(1))]
            wj[vi], ww[vi], used[vi] = wj[near], ww[near], used[near]
        set_source(wsrc, ww[used].astype(np.float64))
        pairs = np.zeros((int(used.sum()), 2), dtype=np.int64)
        pairs[:, joff] = wj[used]
        pairs[:, woff] = np.arange(int(used.sum()))
        vw.set("count", str(len(pos)))
        vw.find("c:vcount", NS).text = " ".join(str(int(c)) for c in used.sum(axis=1))
        vw.find("c:v", NS).text = " ".join(str(int(x)) for x in pairs.ravel())


def build(part: str, keep) -> tuple[Path, list[str]]:
    tree = ET.parse(DAE)
    r = tree.getroot()
    lib_geo = r.find("c:library_geometries", NS)
    lib_ctl = r.find("c:library_controllers", NS)
    scene = r.find(".//c:library_visual_scenes/c:visual_scene", NS)

    # which mesh nodes stay
    kept_geo, kept_mats = set(), []
    for node in list(scene.findall("c:node", NS)):
        name = node.get("name")
        if name == "Armature":
            continue
        if name.startswith(SKIP) or not keep(name):
            scene.remove(node)
            continue
        ic = node.find("c:instance_controller", NS)
        kept_geo.add(ic.get("url")[1:])
        for im in ic.iter(C + "instance_material"):
            kept_mats.append(im.get("target")[1:])
        # only the first UV set is bound
        bm = ic.find("c:bind_material/c:technique_common", NS)
        for bvi in list(bm.findall("c:bind_vertex_input", NS)):
            if bvi.get("input_set") not in (None, "0"):
                bm.remove(bvi)

    # controllers + geometries
    kept_geom_ids = set()
    for ctl in list(lib_ctl.findall("c:controller", NS)):
        if ctl.get("id") not in kept_geo:
            lib_ctl.remove(ctl)
            continue
        sk = ctl.find("c:skin", NS)
        kept_geom_ids.add(sk.get("source")[1:])
        scale_matrix_text(sk.find("c:bind_shape_matrix", NS))
        ib = sk.find("c:joints/c:input[@semantic='INV_BIND_MATRIX']", NS).get("source")[1:]
        for s in sk.findall("c:source", NS):
            if s.get("id") == ib:
                scale_matrix_text(s.find("c:float_array", NS))
    for g in list(lib_geo.findall("c:geometry", NS)):
        if g.get("id") not in kept_geom_ids:
            lib_geo.remove(g)
            continue
        mesh = g.find("c:mesh", NS)
        pos_id = mesh.find("c:vertices/c:input[@semantic='POSITION']", NS).get("source")[1:]
        tris = mesh.find("c:triangles", NS)
        inputs = tris.findall("c:input", NS)
        stride = max(int(i.get("offset")) for i in inputs) + 1
        p = np.array(tris.find("c:p", NS).text.split(), dtype=np.int64).reshape(-1, stride)
        keep_inputs = [i for i in inputs if i.get("semantic") in ("VERTEX", "NORMAL") or
                       (i.get("semantic") == "TEXCOORD" and i.get("set") in (None, "0"))]
        drop_sources = {i.get("source")[1:] for i in inputs if i not in keep_inputs}
        cols = [int(i.get("offset")) for i in keep_inputs]
        for i in inputs:
            if i not in keep_inputs:
                tris.remove(i)
        for k, i in enumerate(keep_inputs):
            i.set("offset", str(k))
        tris.find("c:p", NS).text = " ".join(str(int(v)) for v in p[:, cols].ravel())
        for s in list(mesh.findall("c:source", NS)):
            if s.get("id") in drop_sources:
                mesh.remove(s)
            elif s.get("id") == pos_id:
                fa = s.find("c:float_array", NS)
                put(fa, fl(fa) * UNITS)

    skinned = []
    for ctl in lib_ctl.findall("c:controller", NS):
        sk = ctl.find("c:skin", NS)
        skinned.append((sk, lib_geo.find(f"c:geometry[@id='{sk.get('source')[1:]}']", NS)))
    decimate(part, skinned)
    for sk, geo in skinned:
        packets = simplify_skin(sk, geo.find("c:mesh", NS))
        print(f"  {part}/{geo.get('id')}: ~{packets} draw packets")

    # skeleton: rename the dummy parent, scale joint translations
    arm = scene.find("c:node[@name='Armature']", NS)
    arm.set("name", "skeleton_root")
    arm.set("id", "skeleton_root")
    for node in arm.iter(C + "node"):
        mtx = node.find("c:matrix", NS)
        if mtx is not None and node is not arm:
            scale_matrix_text(mtx)

    # materials: one diffuse texture per material, <material>.png
    mats = sorted(set(kept_mats))
    for lib in ("library_images", "library_effects", "library_materials"):
        old = r.find(f"c:{lib}", NS)
        if old is not None:
            r.remove(old)
    images = ET.Element(C + "library_images")
    effects = ET.Element(C + "library_effects")
    materials = ET.Element(C + "library_materials")
    for mat in mats:
        img = ET.SubElement(images, C + "image", id=f"{mat}_tex", name=f"{mat}_tex")
        ET.SubElement(img, C + "init_from").text = f"{mat}.png"
        eff = ET.SubElement(effects, C + "effect", id=f"Effect_{mat}")
        prof = ET.SubElement(eff, C + "profile_COMMON")
        np1 = ET.SubElement(prof, C + "newparam", sid=f"{mat}-surface")
        surf = ET.SubElement(np1, C + "surface", type="2D")
        ET.SubElement(surf, C + "init_from").text = f"{mat}_tex"
        np2 = ET.SubElement(prof, C + "newparam", sid=f"{mat}-sampler")
        samp = ET.SubElement(np2, C + "sampler2D")
        ET.SubElement(samp, C + "source").text = f"{mat}-surface"
        tech = ET.SubElement(prof, C + "technique", sid="common")
        lam = ET.SubElement(tech, C + "lambert")
        dif = ET.SubElement(lam, C + "diffuse")
        ET.SubElement(dif, C + "texture", texture=f"{mat}-sampler", texcoord="CHANNEL0")
        m = ET.SubElement(materials, C + "material", id=mat, name=mat)
        ET.SubElement(m, C + "instance_effect", url=f"#Effect_{mat}")
    # COLLADA wants images/effects/materials before geometries
    idx = list(r).index(r.find("c:library_geometries", NS))
    for k, el in enumerate((images, effects, materials)):
        r.insert(idx + k, el)

    asset = r.find("c:asset", NS)
    if asset is not None and asset.find("c:up_axis", NS) is None:
        ET.SubElement(asset, C + "up_axis").text = "Y_UP"

    out = WORK / f"{part}.dae"
    tree.write(out, encoding="utf-8", xml_declaration=True)
    return out, mats


# Materials lit the way TP lights its characters: dScnKy_env_light_c::setLightTevColorType_MAJI fills the ambient colour
# register, light 0 (main light) and lights 2-7 (point lights) of every material, so channel 0 is lit from registers
# with those lights and TEV stage 0 is texture x lit colour. SuperBMD's default TEV passes the texture through unlit.
# Cut-out parts (hair, lashes, brows, feather, alpha-masked trims) are material mode 2 (J3DPEBlockTexEdge: alpha test,
# no blending) and double-sided. Fog is not set here: the model is loaded with PE flag 0, so J3D uses the fixed
# Opa/TexEdge PE blocks, which leave TP's own GX fog in place.
CUTOUT_WORDS = ("AlphaMask", "Eyebrow", "Eyelashes", "Feather", "Hairs")
TEMPLATE_MAT = ROOT / "tools" / "superbmd" / "oot_material_template.json"
LIT_MASK = "Light0, Light2, Light3, Light4, Light5, Light6, Light7"
LIGHT_GAIN = 1.5  # overall brightness vs TP's raw lighting (see material())
# 2026-11-25, the user's call: OoT's own look. The colour is the texture alone (TEV: texture x 1), so TP's lights,
# normals and back faces can't darken any part; TP's fog still applies. UNLIT = False goes back to TP's lighting.
UNLIT = True


def material(name: str, cutout: bool) -> dict:
    m = copy.deepcopy(json.loads(TEMPLATE_MAT.read_text())[0])
    m["Name"] = name
    m["Flag"] = 2 if cutout else 1
    # double-sided everywhere: back-face culling showed small holes in game (thin parts meant to be seen from both
    # sides, and triangles the decimation flipped)
    m["CullMode"] = "None"
    m["TextureNames"] = [None] + [""] * 7  # keep each material's own texture
    # material colour x TEV scale 2 = 1.5x TP's light: at 1x he was near-black next to TP's own actors in a dark room
    m["MaterialColors"] = [{"R": LIGHT_GAIN / 2, "G": LIGHT_GAIN / 2, "B": LIGHT_GAIN / 2, "A": 1.0}] * 2
    chan = m["ChannelControls"]
    chan[0].update({"Enable": True, "MaterialSrcColor": "Register", "AmbientSrcColor": "Register",
                    "LitMask": LIT_MASK, "DiffuseFunction": "Clamp", "AttenuationFunction": "Spot"})
    chan[1].update({"Enable": False, "MaterialSrcColor": "Register", "AmbientSrcColor": "Register",
                    "LitMask": "None"})
    if UNLIT:
        chan[0].update({"Enable": False, "LitMask": "None"})
    st = m["TevStages"][0]
    st.update({"ColorInA": "Zero", "ColorInB": "TexColor", "ColorInC": "One" if UNLIT else "RasColor",
               "ColorInD": "Zero", "ColorOp": "Add", "ColorBias": "Zero",
               "ColorScale": "Scale_1" if UNLIT else "Scale_2", "ColorClamp": True,
               "ColorRegId": "TevPrev",
               "AlphaInA": "TexAlpha", "AlphaInB": "Zero", "AlphaInC": "Zero", "AlphaInD": "Zero",
               "AlphaOp": "Add", "AlphaBias": "Zero", "AlphaScale": "Scale_1", "AlphaClamp": True,
               "AlphaRegId": "TevPrev"})
    m["TevOrders"][0] = {"TexCoord": "TexCoord0", "TexMap": "TexMap0", "ChannelId": "Color0A0"}
    return m


def write_materials(part: str, mats: list[str]) -> Path:
    entries = [material(name, is_cutout(name)) for name in mats]
    path = WORK / f"{part}_materials.json"
    path.write_text(json.dumps(entries, indent=1))
    return path


def write_texheaders(part: str, mats: list[str]) -> Path:
    """CMPR (4 bpp) with mipmaps, so distant Link doesn't shimmer. Cut-outs are RGB5A3 (16 bpp, 3-bit alpha): CMPR's
    4x4 blocks with one transparent colour made blocky, dark-edged brows and lashes."""
    heads = [{"Name": name, "Format": "RGB5A3" if is_cutout(name) else "CMPR", "AlphaSetting": 1, "WrapS": "Repeat", "WrapT": "Repeat",
              "PaletteFormat": "IA8", "MipMap": MIP_LEVELS, "EdgeLOD": False, "BiasClamp": False, "MaxAniso": 0,
              "MinFilter": "LinearMipmapLinear", "MagFilter": "Linear", "MinLOD": 0.0, "MaxLOD": float(MIP_LEVELS),
              "LodBias": 0.0} for name in mats]
    path = WORK / f"{part}_tex_headers.json"
    path.write_text(json.dumps(heads, indent=1))
    return path


def configure_superbmd() -> None:
    """Float positions: the default Signed16 with 8 fraction bits only reaches +-128, and Link is 166 TP units tall."""
    cfg_path = SUPERBMD.parent / "config.json"
    cfg = json.loads(cfg_path.read_text())
    want = {"vertextype": "Float32",
            "material_order_strict": False}  # strict mode demands a --mat entry for every material
    if any(cfg.get(k) != v for k, v in want.items()):
        cfg.update(want)
        cfg_path.write_text(json.dumps(cfg, indent="\t"))


def main() -> None:
    WORK.mkdir(parents=True, exist_ok=True)
    OUT.mkdir(parents=True, exist_ok=True)
    only = next((a.split("=", 1)[1] for a in sys.argv if a.startswith("--part=")), None)
    built = {}
    all_mats = set()
    for part, keep in PARTS.items():
        if only and part != only:
            continue
        dae, mats = build(part, keep)
        built[part] = (dae, write_materials(part, mats), write_texheaders(part, mats))
        all_mats.update(mats)
        print(f"{part}: {dae} ({len(mats)} materials)")
    textures(sorted(all_mats))
    print(f"textures: {len(all_mats)} PNGs in {WORK}")
    if "--no-convert" in sys.argv:
        return
    configure_superbmd()
    for part, (dae, mat_json, tex_json) in built.items():
        bmd = OUT / f"oot_link_{part}.bmd"
        # --texfloat32: float UVs (the default s16 with 8 fraction bits is ~2 texels of error on 512 px; the config's
        # "fraction" only applies to positions)
        cmd = [str(SUPERBMD), str(dae), str(bmd), "--tristrip", "none", "--mat", str(mat_json),
               "--texheader", str(tex_json), "--texfloat32"]
        print(">", " ".join(cmd))
        res = subprocess.run(cmd, cwd=SUPERBMD.parent, capture_output=True, text=True)
        print(res.stdout[-3000:], res.stderr[-3000:])
        if res.returncode != 0 or not bmd.exists():
            raise SystemExit(f"SuperBMD failed for {part} (exit {res.returncode})")
        for extra in OUT.glob(f"oot_link_{part}_*.json"):  # SuperBMD drops its material dump next to the BMD
            extra.unlink()
        print(f"{part}: {bmd} {bmd.stat().st_size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
