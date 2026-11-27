"""Offline preview of the Dusklight OoT Link model: the body + hair Collada files and PNG textures that
tools/export_oot_bmd.py hands to SuperBMD (TP units, bind pose), rendered with a small numpy z-buffer rasteriser.
Front and three-quarter views, simple lambert light, cut-out alpha. TP's own lighting is not reproduced.

    python -I tools/render_oot_bmd_preview.py [out.png]      default: work/dusklight/preview.png
"""
from __future__ import annotations

import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
WORK = ROOT / "work" / "dusklight" / "model"
NS = {"c": "http://www.collada.org/2005/11/COLLADASchema"}
W, H = 700, 1000           # per view
CUTOUT = ("AlphaMask", "Eyebrow", "Eyelashes", "Feather", "Hairs")


def load_meshes():
    meshes = []
    for part in ("body", "hair"):
        r = ET.parse(WORK / f"{part}.dae").getroot()
        for g in r.findall(".//c:library_geometries/c:geometry", NS):
            m = g.find("c:mesh", NS)
            src = {s.get("id"): np.array(s.find("c:float_array", NS).text.split(), np.float64)
                   for s in m.findall("c:source", NS)}
            tris = m.find("c:triangles", NS)
            ins = {i.get("semantic"): (i.get("source")[1:], int(i.get("offset"))) for i in tris.findall("c:input", NS)}
            pos = src[m.find("c:vertices/c:input[@semantic='POSITION']", NS).get("source")[1:]].reshape(-1, 3)
            nrm = src[ins["NORMAL"][0]].reshape(-1, 3)
            uv = src[ins["TEXCOORD"][0]].reshape(-1, 2)
            stride = max(o for _, o in ins.values()) + 1
            p = np.array(tris.find("c:p", NS).text.split(), np.int64).reshape(-1, stride)
            # flatten to per-corner attributes so every index below is a corner index
            pos, nrm, uv = pos[p[:, ins["VERTEX"][1]]], nrm[p[:, ins["NORMAL"][1]]], uv[p[:, ins["TEXCOORD"][1]]]
            idx = np.arange(len(p)).reshape(-1, 3)
            mat = tris.get("material")
            tex = np.asarray(Image.open(WORK / f"{mat}.png").convert("RGBA"), np.float32) / 255
            meshes.append(dict(pos=pos, nrm=nrm, uv=uv, idx=idx, tex=tex, cut=any(w in mat for w in CUTOUT)))
    return meshes


def render(meshes, yaw_deg: float) -> np.ndarray:
    a = np.radians(yaw_deg)
    rot = np.array([[np.cos(a), 0, np.sin(a)], [0, 1, 0], [-np.sin(a), 0, np.cos(a)]])
    allp = np.vstack([m["pos"] for m in meshes]) @ rot.T
    lo, hi = allp.min(0), allp.max(0)
    scale = 0.9 * min(W / (hi[0] - lo[0]), H / (hi[1] - lo[1]))
    cx, cy = (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2
    img = np.zeros((H, W, 3), np.float32) + np.array([0.20, 0.22, 0.26], np.float32)
    zbuf = np.full((H, W), -np.inf, np.float32)
    light = np.array([-0.4, 0.6, 0.7]); light /= np.linalg.norm(light)
    for m in meshes:
        p = m["pos"] @ rot.T
        n = m["nrm"] @ rot.T
        # camera on +Z looking at -Z: screen x = -X (Link's right hand on the viewer's left), rows go down
        sx = W / 2 - (p[:, 0] - cx) * scale
        sy = H / 2 - (p[:, 1] - cy) * scale
        sz = p[:, 2]
        shade = 0.38 + 0.62 * np.abs(n @ light)   # two-sided so thin hair cards don't go black
        th, tw = m["tex"].shape[:2]
        for t in m["idx"]:
            x, y = sx[t], sy[t]
            x0, x1 = int(max(np.floor(x.min()), 0)), int(min(np.ceil(x.max()), W - 1))
            y0, y1 = int(max(np.floor(y.min()), 0)), int(min(np.ceil(y.max()), H - 1))
            if x0 > x1 or y0 > y1:
                continue
            den = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2])
            if abs(den) < 1e-9:
                continue
            gy, gx = np.mgrid[y0:y1 + 1, x0:x1 + 1]
            px, py = gx + 0.5, gy + 0.5
            w0 = ((y[1] - y[2]) * (px - x[2]) + (x[2] - x[1]) * (py - y[2])) / den
            w1 = ((y[2] - y[0]) * (px - x[2]) + (x[0] - x[2]) * (py - y[2])) / den
            w2 = 1 - w0 - w1
            inside = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
            if not inside.any():
                continue
            z = w0 * sz[t[0]] + w1 * sz[t[1]] + w2 * sz[t[2]]
            vis = inside & (z > zbuf[gy, gx])
            if not vis.any():
                continue
            u = w0 * m["uv"][t[0], 0] + w1 * m["uv"][t[1], 0] + w2 * m["uv"][t[2], 0]
            v = w0 * m["uv"][t[0], 1] + w1 * m["uv"][t[1], 1] + w2 * m["uv"][t[2], 1]
            tx = (np.mod(u, 1.0) * tw).astype(int) % tw
            ty = (np.mod(1.0 - v, 1.0) * th).astype(int) % th   # COLLADA v goes up
            c = m["tex"][ty, tx]
            if m["cut"]:
                vis &= c[..., 3] > 0.5
            s = w0 * shade[t[0]] + w1 * shade[t[1]] + w2 * shade[t[2]]
            yy, xx = gy[vis], gx[vis]
            zbuf[yy, xx] = z[vis]
            img[yy, xx] = c[..., :3][vis] * s[vis][:, None]
    return img


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "work" / "dusklight" / "preview.png"
    meshes = load_meshes()
    views = [render(meshes, 0.0), render(meshes, -35.0)]
    sheet = np.concatenate(views, axis=1)
    Image.fromarray((np.clip(sheet, 0, 1) * 255).astype(np.uint8)).save(out)
    print(out)


if __name__ == "__main__":
    main()
