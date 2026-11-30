"""Orthographic textured render of Link's NIF in bind pose (front and back), for checking texture/mesh swaps.
    python -I tools/render_link_preview.py <nif> "<texdir>[;<texdir>...]" <out.png>  (hair skipped unless env RENDER_HAIR=1)
Shapes with an alpha property are cut out per pixel at its threshold (as Skyrim's alpha test does); textures are
sampled bilinearly. Env RENDER_YAW turns the model (degrees, about Y) and RENDER_ASPECT widens the frame
(Epona from the side: RENDER_YAW=90 RENDER_ASPECT=1.7). RENDER_HEAD=1 frames the head only (top 22% of the model), RENDER_SIZE sets the image size.
RENDER_NORMALS=1 applies the normal maps (tangent frame from the UVs), RENDER_LIGHT="x,y,z" moves the light.
RENDER_TUNIC=Kokiri|Goron|Zora picks which tunic's Tunic_<Kind>_* shapes are drawn (default Kokiri).
"""
import sys, os
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "work", "pyn_all", "io_scene_nifly"))
from pyn import pynifly
nif_path, tex_dirs, out = sys.argv[1], sys.argv[2].split(";"), sys.argv[3]
H = int(os.environ.get("RENDER_SIZE", "700"))
W = int(H * float(os.environ.get("RENDER_ASPECT", "1")))  # wider frame (a horse from the side)
YAW = np.radians(float(os.environ.get("RENDER_YAW", "0")))  # turn the model about its up axis first
ROT = np.array([[np.cos(YAW), 0, np.sin(YAW)], [0, 1, 0], [-np.sin(YAW), 0, np.cos(YAW)]])
nif = pynifly.NifFile(nif_path)
texcache = {}
def tex(path):
    name = os.path.basename(path.replace("\\", "/"))
    if name not in texcache:
        im = None
        for d in tex_dirs:
            p = os.path.join(d, name)
            if os.path.exists(p):
                im = np.asarray(Image.open(p).convert("RGBA"), dtype=np.float32) / 255.0; break
        texcache[name] = im
    return texcache[name]
shapes = []
for s in nif.shapes:
    if "Hairs" in s.name and not os.environ.get("RENDER_HAIR"): continue
    # RENDER_TUNIC=Kokiri|Goron|Zora: only that tunic's Tunic_<Kind>_* shapes (give its texture folder first)
    if s.name.startswith("Tunic_") and not s.name.startswith(f"Tunic_{os.environ.get('RENDER_TUNIC', 'Kokiri')}_"): continue
    v = np.array(s.verts, np.float64); t = np.array(s.tris, np.int64); uv = np.array(s.uvs, np.float64); n = np.array(s.normals, np.float64)
    v = v @ ROT.T; n = n @ ROT.T
    xf = s.transform  # shape-to-parent; bind pose world for skinned shapes is identity here
    thr = None
    if s.has_alpha_property:
        thr = s.alpha_property.properties.threshold / 255.0
    nmap = tex(s.textures.get("Normal", "")) if os.environ.get("RENDER_NORMALS") else None
    shapes.append((s.name, v, t, uv, n, tex(s.textures.get("Diffuse", "")), thr, nmap))
allv = np.concatenate([s[1] for s in shapes]); lo, hi = allv.min(0), allv.max(0)
scale = 0.92 * H / (hi[1] - lo[1]); cx = 0.5 * (lo[0] + hi[0])
if os.environ.get("RENDER_HEAD"):  # the head: top 22% of the model, centred on the vertices up there
    top = allv[allv[:, 1] > hi[1] - 0.22 * (hi[1] - lo[1])]
    lo = np.array([lo[0], top[:, 1].min(), lo[2]]); cx = 0.5 * (top[:, 0].min() + top[:, 0].max())
    scale = 0.92 * H / (hi[1] - lo[1])


def sample(tx, u, w):
    """Bilinear, wrapping (V down the image)."""
    th, tw = tx.shape[:2]
    x = np.mod(u, 1) * tw - 0.5; y = np.mod(w, 1) * th - 0.5
    x0 = np.floor(x).astype(int); y0 = np.floor(y).astype(int); fx = (x - x0)[..., None]; fy = (y - y0)[..., None]
    x0 %= tw; y0 %= th; x1 = (x0 + 1) % tw; y1 = (y0 + 1) % th
    return (tx[y0, x0] * (1 - fx) * (1 - fy) + tx[y0, x1] * fx * (1 - fy)
            + tx[y1, x0] * (1 - fx) * fy + tx[y1, x1] * fx * fy)
def render(back):
    img = np.ones((H, W, 3), np.float32) * 0.18; zb = np.full((H, W), -1e9)
    light = np.array([0.3, 0.4, -1.0 if back else 1.0])
    if os.environ.get("RENDER_LIGHT"):  # "x,y,z" (front view; z is flipped for the back view)
        light = np.array([float(q) for q in os.environ["RENDER_LIGHT"].split(",")]); light[2] *= -1 if back else 1
    light /= np.linalg.norm(light)
    for name, v, t, uv, n, tx, thr, nmap in shapes:
        sx = (v[:, 0] - cx) * scale * (1 if back else -1) + W / 2; sy = (hi[1] - v[:, 1]) * scale + 0.04 * H
        sz = -v[:, 2] if back else v[:, 2]
        for tri in t:
            xs, ys = sx[tri], sy[tri]
            x0, x1 = int(max(0, np.floor(xs.min()))), int(min(W - 1, np.ceil(xs.max())))
            y0, y1 = int(max(0, np.floor(ys.min()))), int(min(H - 1, np.ceil(ys.max())))
            if x1 < x0 or y1 < y0: continue
            gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
            d = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
            if abs(d) < 1e-9: continue
            a = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / d
            b = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / d
            c = 1 - a - b
            m = (a >= 0) & (b >= 0) & (c >= 0)
            if not m.any(): continue
            z = a * sz[tri[0]] + b * sz[tri[1]] + c * sz[tri[2]]
            sub = zb[y0:y1 + 1, x0:x1 + 1]; m &= z > sub
            if not m.any(): continue
            if tx is not None:
                u = a * uv[tri[0], 0] + b * uv[tri[1], 0] + c * uv[tri[2], 0]; w = a * uv[tri[0], 1] + b * uv[tri[1], 1] + c * uv[tri[2], 1]
                col = sample(tx, u, w)
                if thr is not None:
                    m &= col[..., 3] > thr
                    if not m.any(): continue
                rgb = col[..., :3]
            else:
                rgb = np.ones(gx.shape + (3,)) * 0.6
            nn = a[..., None] * n[tri[0]] + b[..., None] * n[tri[1]] + c[..., None] * n[tri[2]]
            nn /= np.linalg.norm(nn, axis=-1, keepdims=True) + 1e-9
            if nmap is not None and tx is not None:  # RENDER_NORMALS=1: tangent-space normal map, per-triangle T/B from UVs
                P0, P1, P2 = v[tri]; U0, U1, U2 = uv[tri]
                e1, e2, d1, d2 = P1 - P0, P2 - P0, U1 - U0, U2 - U0
                r = d1[0] * d2[1] - d2[0] * d1[1]
                if abs(r) > 1e-12:
                    T = (e1 * d2[1] - e2 * d1[1]) / r; B = (e2 * d1[0] - e1 * d2[0]) / r
                    T /= np.linalg.norm(T) + 1e-12; B /= np.linalg.norm(B) + 1e-12
                    tn = sample(nmap, u, w)[..., :3] * 2 - 1
                    nn = tn[..., 0:1] * T + tn[..., 1:2] * B + tn[..., 2:3] * nn
                    nn /= np.linalg.norm(nn, axis=-1, keepdims=True) + 1e-9
            sh = 0.35 + 0.65 * np.clip(nn @ light, 0, 1)
            region = img[y0:y1 + 1, x0:x1 + 1]
            region[m] = (rgb * sh[..., None])[m]; sub[m] = z[m]
    return img
out_img = np.concatenate([render(False), render(True)], axis=1)
Image.fromarray((np.clip(out_img, 0, 1) * 255).astype(np.uint8)).save(out)
print("wrote", out)
