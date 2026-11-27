"""Adult Link's tunic and cap textures from the user's two Longshot texture mods (user, 2026-11-27: "apply the textures
from the mod "Link Overhaul_Clothing Retexture" to links tunic, and only the cap textures from "Link Overhaul_Adult"").

- "Link Overhaul_Clothing Retexture": new cloth tiles Angin_Tile_A_* (the tunic's albedo and roughness). Used as-is.
- "Link Overhaul_Adult": a new Player_Adult model plus Mt_Angin_Player_Adult_AO/_Nrm. Its tunic+cap mesh (Hood_B) is
  the stock one below the cap; the cap itself is re-meshed (same shape within 3 cm, new UVs: the embroidered swirl
  is gone and the brim strip is merged into the cap's island). So its maps don't fit our stock Hood_B in the cap.
  The cap part is BAKED onto the stock UVs: for every texel of a stock cap triangle, the closest point on the
  overhaul's Hood_B gives the overhaul UV, whose AO and normal are copied (the normal re-expressed in the stock
  triangle's tangent frame). Everything outside the cap keeps the stock maps. Our mesh, skinning and cloth are
  unchanged; the face, hair and the rest of the overhaul model are not used.

inputs (work/overhaul/extract.py decompresses the mods; Switch Toolbox exports them):
  exported/Player_Adult.Player_Adult/              stock export (DAE + PNGs)
  work/overhaul/exported/Player_Adult.Player_Adult the overhaul model's export (DAE + its two maps)
  work/overhaul/retex_png/                         the retexture's tiles as PNG
out:
  work/overhaul/adult_src/   stock PNGs with the retexture tiles and the baked AO/Nrm, for convert_textures.py:
      python -I tools/convert_textures.py work/overhaul/adult_src work/overhaul/tex_out
  then Mt_Angin_d.dds / Mt_Angin_n.dds -> mod/textures/oot/link/adult
"""
import re
import shutil
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
STOCK = ROOT / "exported" / "Player_Adult.Player_Adult"
OVER = ROOT / "work" / "overhaul" / "exported" / "Player_Adult.Player_Adult"
RETEX = ROOT / "work" / "overhaul" / "retex_png"
OUT = ROOT / "work" / "overhaul" / "adult_src"
MESH = "Hood_B_low__Mt_Angin-mesh"
TWIN = 1e-4      # a vertex at the same spot in both models (m)
DILATE = 4       # px of gutter filled around the baked cap islands


def geo(dae, name):
    t = open(dae, encoding="utf-8").read()
    g = re.search(r'<geometry id="%s".*?</geometry>' % re.escape(name), t, re.S).group(0)
    src = {s.group(1): np.array(s.group(2).split(), float)
           for s in re.finditer(r'<source id="([^"]+)">\s*<float_array[^>]*>([^<]*)</float_array>', g)}
    P = [v for k, v in src.items() if "position" in k.lower()][0].reshape(-1, 3)
    U = src[name.replace("-mesh", "-texcoord")].reshape(-1, 2)          # UV set 0 (the maps' UVs)
    Nv = src[name.replace("-mesh", "-normal")].reshape(-1, 3)
    tri = re.search(r"<triangles.*?</triangles>", g, re.S).group(0)
    inputs = re.findall(r'<input semantic="(\w+)"[^>]*offset="(\d+)"', tri)
    stride = max(int(o) for _, o in inputs) + 1
    idx = np.array(re.search(r"<p>([^<]*)</p>", tri).group(1).split(), int).reshape(-1, stride)
    off = {}
    for sem, o in inputs:          # first TEXCOORD = set 0
        off.setdefault(sem, int(o))
    return (P, U, idx[:, off["VERTEX"]].reshape(-1, 3), idx[:, off["TEXCOORD"]].reshape(-1, 3),
            Nv, idx[:, off["NORMAL"]].reshape(-1, 3))


def frames(P, U, tv, tu):
    """Per triangle orthonormal tangent frame (T along +u, B along +v, N the face normal)."""
    p0, p1, p2 = P[tv[:, 0]], P[tv[:, 1]], P[tv[:, 2]]
    u0, u1, u2 = U[tu[:, 0]], U[tu[:, 1]], U[tu[:, 2]]
    e1, e2 = p1 - p0, p2 - p0
    d1, d2 = u1 - u0, u2 - u0
    det = d1[:, 0] * d2[:, 1] - d2[:, 0] * d1[:, 1]
    det = np.where(np.abs(det) < 1e-12, 1e-12, det)
    dpdu = (e1 * d2[:, 1:2] - e2 * d1[:, 1:2]) / det[:, None]
    dpdv = (e2 * d1[:, 0:1] - e1 * d2[:, 0:1]) / det[:, None]
    N = np.cross(e1, e2)
    N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-12)
    T = dpdu - N * (N * dpdu).sum(1, keepdims=True)
    T /= np.maximum(np.linalg.norm(T, axis=1, keepdims=True), 1e-12)
    B = dpdv - N * (N * dpdv).sum(1, keepdims=True) - T * (T * dpdv).sum(1, keepdims=True)
    B /= np.maximum(np.linalg.norm(B, axis=1, keepdims=True), 1e-12)
    return T, B, N


def smooth_frame(T, B, Nv, tn, bary):
    N = (bary[:, :, None] * Nv[tn]).sum(1)
    N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-12)
    T = T - N * (N * T).sum(1, keepdims=True)
    T /= np.maximum(np.linalg.norm(T, axis=1, keepdims=True), 1e-12)
    B = B - N * (N * B).sum(1, keepdims=True) - T * (T * B).sum(1, keepdims=True)
    B /= np.maximum(np.linalg.norm(B, axis=1, keepdims=True), 1e-12)
    return T, B, N


def closest_on_tris(p, a, b, c):
    """Closest point on triangles (a, b, c) to points p (all (n, 3)); returns barycentrics (n, 3) and distance."""
    ab, ac, ap = b - a, c - a, p - a
    d1, d2 = (ab * ap).sum(1), (ac * ap).sum(1)
    bp = p - b
    d3, d4 = (ab * bp).sum(1), (ac * bp).sum(1)
    cp = p - c
    d5, d6 = (ab * cp).sum(1), (ac * cp).sum(1)
    va = d3 * d6 - d5 * d4
    vb = d5 * d2 - d1 * d6
    vc = d1 * d4 - d3 * d2
    n = len(p)
    bary = np.zeros((n, 3))
    done = np.zeros(n, bool)

    def put(mask, w):
        m = mask & ~done
        bary[m] = w[m]
        done[m] = True

    one = np.ones(n)
    z = np.zeros(n)
    put((d1 <= 0) & (d2 <= 0), np.stack([one, z, z], 1))
    put((d3 >= 0) & (d4 <= d3), np.stack([z, one, z], 1))
    with np.errstate(divide="ignore", invalid="ignore"):
        v = d1 / (d1 - d3)
        put((vc <= 0) & (d1 >= 0) & (d3 <= 0), np.stack([1 - v, v, z], 1))
        put((d6 >= 0) & (d5 <= d6), np.stack([z, z, one], 1))
        w = d2 / (d2 - d6)
        put((vb <= 0) & (d2 >= 0) & (d6 <= 0), np.stack([1 - w, z, w], 1))
        w = (d4 - d3) / ((d4 - d3) + (d5 - d6))
        put((va <= 0) & ((d4 - d3) >= 0) & ((d5 - d6) >= 0), np.stack([z, 1 - w, w], 1))
        den = 1 / (va + vb + vc)
        v, w = vb * den, vc * den
        put(np.ones(n, bool), np.stack([1 - v - w, v, w], 1))
    bary = np.nan_to_num(bary)
    q = bary[:, :1] * a + bary[:, 1:2] * b + bary[:, 2:3] * c
    return bary, np.linalg.norm(p - q, axis=1)


def bilinear(img, uv):
    h, w = img.shape[:2]
    x = np.clip(uv[:, 0] * w - 0.5, 0, w - 1)
    y = np.clip((1 - uv[:, 1]) * h - 0.5, 0, h - 1)
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    x1, y1 = np.minimum(x0 + 1, w - 1), np.minimum(y0 + 1, h - 1)
    fx, fy = (x - x0)[:, None], (y - y0)[:, None]
    return (img[y0, x0] * (1 - fx) * (1 - fy) + img[y0, x1] * fx * (1 - fy) +
            img[y1, x0] * (1 - fx) * fy + img[y1, x1] * fx * fy)


def raster(U, tu, tris, w, h):
    """Texel centres inside the given triangles: (pixel ys, xs, triangle, barycentrics)."""
    ys_all, xs_all, t_all, b_all = [], [], [], []
    for k in tris:
        q = np.stack([U[tu[k], 0] * w, (1 - U[tu[k], 1]) * h], 1)
        x0, x1 = int(np.floor(q[:, 0].min())), int(np.ceil(q[:, 0].max()))
        y0, y1 = int(np.floor(q[:, 1].min())), int(np.ceil(q[:, 1].max()))
        xs, ys = np.meshgrid(np.arange(max(x0, 0), min(x1 + 1, w)), np.arange(max(y0, 0), min(y1 + 1, h)))
        xs, ys = xs.ravel(), ys.ravel()
        if not len(xs):
            continue
        px = np.stack([xs + 0.5, ys + 0.5], 1)
        v0, v1 = q[1] - q[0], q[2] - q[0]
        den = v0[0] * v1[1] - v1[0] * v0[1]
        if abs(den) < 1e-12:
            continue
        r = px - q[0]
        b1 = (r[:, 0] * v1[1] - v1[0] * r[:, 1]) / den
        b2 = (v0[0] * r[:, 1] - r[:, 0] * v0[1]) / den
        b0 = 1 - b1 - b2
        m = (b0 >= -1e-6) & (b1 >= -1e-6) & (b2 >= -1e-6)
        ys_all.append(ys[m]); xs_all.append(xs[m]); t_all.append(np.full(m.sum(), k))
        b_all.append(np.stack([b0[m], b1[m], b2[m]], 1))
    return np.concatenate(ys_all), np.concatenate(xs_all), np.concatenate(t_all), np.concatenate(b_all)


def main():
    Pa, Ua, tva, tua, NVa, tna = geo(STOCK / "Player_Adult.dae", MESH)
    Pb, Ub, tvb, tub, NVb, tnb = geo(OVER / "Player_Adult.dae", MESH)
    da = np.sqrt(((Pa[:, None, :] - Pb[None, :, :]) ** 2).sum(2)).min(1)
    cap_v = da >= TWIN
    cap_t = np.nonzero(cap_v[tva].any(1))[0]
    print(f"stock cap: {cap_v.sum()} vertices, {len(cap_t)} triangles (of {len(tva)})")
    Ta, Ba, Na = frames(Pa, Ua, tva, tua)
    Tb, Bb, Nb = frames(Pb, Ub, tvb, tub)

    ao_s = np.asarray(Image.open(STOCK / "Mt_Angin_Player_Adult_AO.png").convert("RGBA"), np.float32) / 255
    nr_s = np.asarray(Image.open(STOCK / "Mt_Angin_Player_Adult_Nrm.png").convert("RGBA"), np.float32) / 255
    ao_o = np.asarray(Image.open(OVER / "Mt_Angin_Player_Adult_AO.png").convert("RGBA"), np.float32) / 255
    nr_o = np.asarray(Image.open(OVER / "Mt_Angin_Player_Adult_Nrm.png").convert("RGBA"), np.float32) / 255
    h, w = ao_s.shape[:2]
    assert nr_s.shape[:2] == (h, w)

    # stock coverage: texels of non-cap triangles are never touched
    other = np.setdiff1d(np.arange(len(tva)), cap_t)
    oy, ox, _, _ = raster(Ua, tua, other, w, h)
    covered_other = np.zeros((h, w), bool)
    covered_other[oy, ox] = True

    ys, xs, tk, bc = raster(Ua, tua, cap_t, w, h)
    keep = ~covered_other[ys, xs]
    ys, xs, tk, bc = ys[keep], xs[keep], tk[keep], bc[keep]
    p = (bc[:, :, None] * Pa[tva[tk]]).sum(1)

    # closest point on the overhaul's Hood_B: prefilter by centroid distance, then exact
    cen = Pb[tvb].mean(1)
    K = 48
    best_d = np.full(len(p), np.inf)
    best_t = np.zeros(len(p), int)
    best_b = np.zeros((len(p), 3))
    any_d = np.full(len(p), np.inf)   # nearest regardless of facing: fallback when no same-facing face is near
    any_t = np.zeros(len(p), int)
    any_b = np.zeros((len(p), 3))
    for s in range(0, len(p), 2048):
        q = p[s:s + 2048]
        dc = ((q[:, None, :] - cen[None, :, :]) ** 2).sum(2)
        cand = np.argpartition(dc, K, axis=1)[:, :K]
        for j in range(K):
            t = cand[:, j]
            b, d = closest_on_tris(q, Pb[tvb[t, 0]], Pb[tvb[t, 1]], Pb[tvb[t, 2]])
            nb = d < any_d[s:s + 2048]
            any_d[s:s + 2048][nb] = d[nb]
            any_t[s:s + 2048][nb] = t[nb]
            any_b[s:s + 2048][nb] = b[nb]
            # only faces turned the same way (not the cap's lining on the other side of a thin shell)
            d = np.where((Nb[t] * Na[tk[s:s + 2048]]).sum(1) > 0.3, d, np.inf)
            better = d < best_d[s:s + 2048]
            best_d[s:s + 2048][better] = d[better]
            best_t[s:s + 2048][better] = t[better]
            best_b[s:s + 2048][better] = b[better]
    miss = ~np.isfinite(best_d)
    best_d[miss], best_t[miss], best_b[miss] = any_d[miss], any_t[miss], any_b[miss]
    print(f"{miss.sum()} texels had no same-facing face near: nearest used")
    print(f"baked {len(p)} texels; distance to the overhaul cap: median {np.median(best_d)*1000:.1f} mm, "
          f"p99 {np.percentile(best_d, 99)*1000:.1f} mm, max {best_d.max()*1000:.1f} mm")
    uv_o = (best_b[:, :, None] * Ub[tub[best_t]]).sum(1)

    ao = ao_s.copy()
    ao[ys, xs] = bilinear(ao_o, uv_o)
    n_o = bilinear(nr_o, uv_o)
    x, y = n_o[:, 0] * 2 - 1, n_o[:, 1] * 2 - 1
    z = np.sqrt(np.clip(1 - x * x - y * y, 0, 1))
    # tangent frames as the shader builds them: the interpolated vertex normal, the triangle's u/v directions
    # made orthogonal to it (face normals would leave every triangle's own tilt in the result)
    tb_, bb_, nb_ = smooth_frame(Tb[best_t], Bb[best_t], NVb, tnb[best_t], best_b)
    ta_, ba_, na_ = smooth_frame(Ta[tk], Ba[tk], NVa, tna[tk], bc)
    world = x[:, None] * tb_ + y[:, None] * bb_ + z[:, None] * nb_
    xs_n = (world * ta_).sum(1)
    ys_n = (world * ba_).sum(1)
    zs_n = (world * na_).sum(1)
    flip = zs_n < 0   # facing away from the stock face: keep it flat-ish rather than inverted
    xs_n[flip] *= 0.2
    ys_n[flip] *= 0.2
    nr = nr_s.copy()
    nr[ys, xs, 0] = np.clip((xs_n + 1) / 2, 0, 1)
    nr[ys, xs, 1] = np.clip((ys_n + 1) / 2, 0, 1)
    if nr_o.shape[2] > 2:
        nr[ys, xs, 2:] = n_o[:, 2:]
    print(f"normals: {flip.mean()*100:.2f}% faced away from the stock surface")

    # gutter: grow the baked texels into uncovered neighbours, a pixel ring at a time
    baked = np.zeros((h, w), bool)
    baked[ys, xs] = True
    cover_cap = baked.copy()
    for _ in range(DILATE):
        grow = np.zeros((h, w), bool)
        acc_a = np.zeros_like(ao)
        acc_n = np.zeros_like(nr)
        cnt = np.zeros((h, w), np.float32)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            src = np.roll(np.roll(cover_cap, dy, 0), dx, 1)
            acc_a += np.roll(np.roll(ao, dy, 0), dx, 1) * src[..., None]
            acc_n += np.roll(np.roll(nr, dy, 0), dx, 1) * src[..., None]
            cnt += src
        grow = (cnt > 0) & ~cover_cap & ~covered_other
        ao[grow] = acc_a[grow] / cnt[grow][:, None]
        nr[grow] = acc_n[grow] / cnt[grow][:, None]
        cover_cap |= grow

    OUT.mkdir(parents=True, exist_ok=True)
    for f in STOCK.glob("*.png"):
        shutil.copy2(f, OUT / f.name)
    for f in RETEX.glob("Angin_Tile_A_*.png"):
        shutil.copy2(f, OUT / f.name)
    Image.fromarray((np.clip(ao, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA").save(OUT / "Mt_Angin_Player_Adult_AO.png")
    Image.fromarray((np.clip(nr, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA").save(OUT / "Mt_Angin_Player_Adult_Nrm.png")
    print("wrote", OUT)


if __name__ == "__main__":
    main()
