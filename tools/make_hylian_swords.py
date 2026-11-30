"""New models for Relics of Hyrule's Goddess Sword and Phantom Sword, built from scratch (user, 2026-11-29: "can you make
a better version of the goddess sword to replace the one in relics of hyrule?", then "do the same thing for the phantom
sword"). Everything here is procedural - geometry from measured outlines, textures painted in numpy - so nothing
game-derived goes in; the output goes to the same MO2 mod as export_relics_nifs.py ("OoTBridge Relics Models", above
Relics of Hyrule): the records, stats, scripts and quests stay Relics of Hyrule's, only the look changes.

Goddess Sword (Skyward Sword's, from the user's references: the official art, BotW's in-game sword and a replica):
  blade    pale steel with flat faces and wide bevels, a fuller with a light-cyan outline around a long white window
           and a small diamond window at each pointed end; a shouldered ricasso at the base; a faint cyan halo shell
           (BotW's glow) always on
  hilt     three stacked mint-teal tiers swept like wings, a blue diamond gem in a gold bezel on both faces, a twisted
           three-strand grip between two collars, a six-petal flared pommel
  scabbard sage green with silver throat, knot emblem, down chevron, diamond, up chevron, centre line and chape
Phantom Sword (Phantom Hourglass's): see PHANTOM below.

Frame: Skyrim weapon NIFs - grip at the origin (the hand), blade +Y, flat of the blade facing Z. Sizes follow the
bridge's Master Sword (the remake's, metres x 70: guard ~12 units up, tip ~76, pommel ~-15), and the root carries
"OoTBridgeGear" = "true-scale" so Link holds them at that size, as with the other Relics replacements.
Kept from Relics of Hyrule's NIF: root name, BSXFlags, BSInvMarker, "Prn" and the collision body (its shape becomes a
convex box round the new model). Scabbards are a shape named "Scb" (the bridge shows / hides it by that prefix).

    python -I tools/make_hylian_swords.py [--roh <Relics of Hyrule mod folder>] [--only goddess|phantom]
                                          [--preview] [--deploy]
out: work/relics_models/meshes/<Relics path>.nif, work/relics_models/textures/oot/relics/<sword>_*.dds;
     --preview: work/sword_preview/<sword>/*.obj + .png (for tools/render_sword_preview.py in Blender);
     --deploy: also copies them into the "OoTBridge Relics Models" MO2 mod (its folder: "relics_models_mod" in
     ootr_paths.json).
"""
from __future__ import annotations

import argparse
import json
import shutil
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "work" / "pyn_all" / "io_scene_nifly"))
from pyn import pynifly  # noqa: E402
from pyn.blocks.extradata import BSInvMarker  # noqa: E402

PynBufferTypes = pynifly.PynBufferTypes
OUT = ROOT / "work" / "relics_models"
TEXD = OUT / "textures" / "oot" / "relics"
TEX_PREFIX = "textures\\oot\\relics\\"
PREVIEW = ROOT / "work" / "sword_preview"
CFG = ROOT / "ootr_paths.json"
HAVOK = 69.99124
SF1_SPECULAR, SF1_ENVMAP, SF1_OWN_EMIT = 1 << 0, 1 << 7, 1 << 22
SF2_ZBUFFER_WRITE, SF2_DOUBLE_SIDED = 1 << 0, 1 << 4
ALPHA_ADDITIVE = 1 | (6 << 1) | (0 << 5)
ALPHA_BLEND = 1 | (6 << 1) | (7 << 5)


# ---------------------------------------------------------------- mesh building

def _unit(v):
    n = np.linalg.norm(v, axis=-1, keepdims=True)
    return v / np.maximum(n, 1e-12), n[..., 0]


class Part:
    """One shape: positions, normals, UVs (v down, as in the image), triangles."""

    def __init__(self, name: str, mat: str):
        self.name, self.mat = name, mat
        self.pos, self.nrm, self.uv, self.tris = [], [], [], []
        self.n = 0

    def add(self, P, UV, tris, N):
        self.pos.append(P)
        self.uv.append(UV)
        self.nrm.append(N)
        self.tris.append(tris + self.n)
        self.n += len(P)

    def arrays(self):
        return (np.vstack(self.pos), np.vstack(self.nrm), np.vstack(self.uv), np.vstack(self.tris))


def _outward(tris, P, out):
    a, b, c = P[tris[:, 0]], P[tris[:, 1]], P[tris[:, 2]]
    fn = np.cross(b - a, c - a)
    ctr = (a + b + c) / 3
    d = out(ctr) if callable(out) else np.broadcast_to(np.asarray(out, float), ctr.shape)
    return float((fn * d).sum()) >= 0, fn


def _vertex_normals(P, tris, fn, out):
    N = np.zeros_like(P)
    for k in range(3):
        np.add.at(N, tris[:, k], fn)
    N, ln = _unit(N)
    bad = ln < 1e-12
    if bad.any():
        d = out(P[bad]) if callable(out) else np.broadcast_to(np.asarray(out, float), P[bad].shape)
        N[bad] = _unit(np.asarray(d, float))[0]
    return N


def add_grid(part: Part, P, UV, out, wrap=False):
    """A smooth n x m grid patch (P: n x m x 3, UV: n x m x 2); wound so its faces point along `out` (a vector or
    a function of position). wrap: the m direction is a closed loop (last column joins the first)."""
    n, m = P.shape[:2]
    idx = np.arange(n * m).reshape(n, m)
    cols = m if wrap else m - 1
    i, j = np.meshgrid(np.arange(n - 1), np.arange(cols), indexing="ij")
    a, b = idx[i, j], idx[i + 1, j]
    c, d = idx[i + 1, (j + 1) % m], idx[i, (j + 1) % m]
    tris = np.concatenate([np.stack([a, b, c], -1).reshape(-1, 3), np.stack([a, c, d], -1).reshape(-1, 3)])
    Pf, UVf = P.reshape(-1, 3), UV.reshape(-1, 2)
    ok, fn = _outward(tris, Pf, out)
    if not ok:
        tris, fn = tris[:, ::-1], -fn
    part.add(Pf, UVf, tris, _vertex_normals(Pf, tris, fn, out))


def add_flat(part: Part, P, UV, tris, out):
    """Flat-shaded triangles (each its own vertices)."""
    P, UV, tris = np.asarray(P, float), np.asarray(UV, float), np.asarray(tris, int)
    ok, fn = _outward(tris, P, out)
    if not ok:
        tris, fn = tris[:, ::-1], -fn
    fn = _unit(fn)[0]
    part.add(P[tris].reshape(-1, 3), UV[tris].reshape(-1, 2), np.arange(len(tris) * 3).reshape(-1, 3),
             np.repeat(fn, 3, axis=0))


def earclip(poly):
    """Triangles of a simple polygon (k x 2), any winding."""
    pts = np.asarray(poly, float)
    area = 0.5 * np.sum(pts[:, 0] * np.roll(pts[:, 1], -1) - np.roll(pts[:, 0], -1) * pts[:, 1])
    idx = list(range(len(pts))) if area > 0 else list(range(len(pts)))[::-1]
    tris = []

    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])

    guard = 0
    while len(idx) > 3 and guard < 10000:
        guard += 1
        for k in range(len(idx)):
            i0, i1, i2 = idx[k - 1], idx[k], idx[(k + 1) % len(idx)]
            a, b, c = pts[i0], pts[i1], pts[i2]
            if cross(a, b, c) <= 1e-12:
                continue
            inside = False
            for q in idx:
                if q in (i0, i1, i2):
                    continue
                p = pts[q]
                if cross(a, b, p) >= 0 and cross(b, c, p) >= 0 and cross(c, a, p) >= 0:
                    inside = True
                    break
            if not inside:
                tris.append((i0, i1, i2))
                idx.pop(k)
                break
        else:
            break
    if len(idx) == 3:
        tris.append(tuple(idx))
    return np.array(tris, int)


def inset(poly, d):
    """The polygon moved inward by d (per vertex, along the corner's bisector)."""
    P = np.asarray(poly, float)
    area = 0.5 * np.sum(P[:, 0] * np.roll(P[:, 1], -1) - np.roll(P[:, 0], -1) * P[:, 1])
    s = 1.0 if area > 0 else -1.0
    e_prev = P - np.roll(P, 1, axis=0)
    e_next = np.roll(P, -1, axis=0) - P
    n1 = _unit(np.stack([-e_prev[:, 1], e_prev[:, 0]], -1) * s)[0]   # inward normals (CCW: left)
    n2 = _unit(np.stack([-e_next[:, 1], e_next[:, 0]], -1) * s)[0]
    bis = _unit(n1 + n2)[0]
    k = np.maximum((bis * n1).sum(-1), 0.35)
    return P + bis * (d / k)[:, None]


def extrude(part: Part, poly, z0, z1, uvf, bevel=0.0, both=True, zmid=0.0):
    """A plate: outline `poly` (x, y) from z = zmid - z1 .. zmid + z1, walls flat per edge; each face capped (bevelled
    inward by `bevel` over its last `bevel` of thickness). uvf(x, y) -> (u, v). z0 unused (kept for symmetry)."""
    P = np.asarray(poly, float)
    k = len(P)
    Pin = inset(P, bevel) if bevel > 0 else P
    zt = z1 - bevel
    c2 = P.mean(0)

    def outdir(q):
        d = q.copy()
        d[:, 0] -= c2[0]
        d[:, 1] -= c2[1]
        d[:, 2] = 0
        return d

    # walls: one flat quad per edge, facing away from the outline (by winding, not the centre: concave outlines)
    area = 0.5 * np.sum(P[:, 0] * np.roll(P[:, 1], -1) - np.roll(P[:, 0], -1) * P[:, 1])
    s = 1.0 if area > 0 else -1.0
    for i in range(k):
        a, b = P[i], P[(i + 1) % k]
        e = b - a
        out = np.array([e[1], -e[0], 0.0]) * s
        Q = np.array([[a[0], a[1], zmid - zt], [b[0], b[1], zmid - zt], [b[0], b[1], zmid + zt], [a[0], a[1], zmid + zt]])
        UV = np.array([uvf(*q[:2]) for q in Q])
        add_flat(part, Q, UV, [[0, 1, 2], [0, 2, 3]], out)
    for sgn in ((1.0, -1.0) if both else (1.0,)):
        if bevel > 0:
            for i in range(k):
                a, b = P[i], P[(i + 1) % k]
                ai, bi = Pin[i], Pin[(i + 1) % k]
                e = b - a
                out = np.array([e[1] * s, -e[0] * s, 0.0])
                out = _unit(out)[0] + np.array([0, 0, sgn])
                Q = np.array([[a[0], a[1], zmid + sgn * zt], [b[0], b[1], zmid + sgn * zt],
                              [bi[0], bi[1], zmid + sgn * z1], [ai[0], ai[1], zmid + sgn * z1]])
                UV = np.array([uvf(*q[:2]) for q in Q])
                add_flat(part, Q, UV, [[0, 1, 2], [0, 2, 3]], out)
        tris = earclip(Pin)
        Q = np.column_stack([Pin, np.full(k, zmid + sgn * z1)])
        UV = np.array([uvf(*q[:2]) for q in Q])
        add_flat(part, Q, UV, tris, (0, 0, sgn))


def lathe(part: Part, rings, uvf, segs=48, squash=1.0, lobes=None, flat=False, offset=0.0):
    """Surface of revolution about Y. rings: [(y, r)]; lobes(y, theta) -> (r factor, y offset) for petals.
    flat: faceted (each quad its own flat face; an octagonal collar with segs=8, offset=pi/8)."""
    th = np.linspace(0, 2 * np.pi, segs, endpoint=False) + offset
    P = np.zeros((len(rings), segs, 3))
    for i, (y, r) in enumerate(rings):
        f, dy = (np.ones(segs), np.zeros(segs)) if lobes is None else lobes(y, th)
        rr = r * f
        P[i, :, 0] = rr * np.sin(th)
        P[i, :, 1] = y + dy
        P[i, :, 2] = rr * np.cos(th) * squash
    UV = np.array([[uvf(p[0], p[1]) for p in row] for row in P])

    def radial(q):
        return q * np.array([1.0, 0.0, 1.0 / max(squash, 1e-3)]) + np.array([0.0, 1e-9, 0.0])

    if not flat:
        add_grid(part, P, UV, radial, wrap=True)
        return P
    for i in range(len(rings) - 1):
        for j in range(segs):
            k = (j + 1) % segs
            Q = np.array([P[i, j], P[i + 1, j], P[i + 1, k], P[i, k]])
            UVq = np.array([UV[i, j], UV[i + 1, j], UV[i + 1, k], UV[i, k]])
            add_flat(part, Q, UVq, [[0, 1, 2], [0, 2, 3]], radial(Q.mean(0, keepdims=True))[0])
    return P


def tulip(part: Part, uvf, rows, n=5, tip=15.0, squash=0.8, gap=0.22, thick=0.86):
    """n petals round Y (art rows / half-widths in px), each a curved shell with an inner face and a rim, its bottom
    edge pointed `tip` px lower at the middle."""
    span = 2 * np.pi / n - gap
    for k in range(n):
        phi = 2 * np.pi * k / n
        dth = np.linspace(-0.5, 0.5, 15) * span
        a = np.abs(dth) / (span / 2)
        shells = []
        for f in (1.0, thick):
            P = np.zeros((len(rows), len(dth), 3))
            for i, (ypx, rpx) in enumerate(rows):
                yy = np.full(len(dth), float(ypx))
                if i == len(rows) - 1:
                    yy = yy + tip * (1 - a ** 1.3)
                elif i == len(rows) - 2:
                    yy = yy + 0.45 * tip * (1 - a ** 1.3)
                rr = gx(rpx) * f
                P[i, :, 0] = rr * np.sin(phi + dth)
                P[i, :, 1] = gy(yy)
                P[i, :, 2] = rr * np.cos(phi + dth) * squash
            shells.append(P)
            UV = np.array([[uvf(q[0], q[1]) for q in row] for row in P])
            sgn = 1.0 if f == 1.0 else -1.0
            add_grid(part, P, UV, lambda q, s_=sgn: s_ * (q * np.array([1.0, 0.0, 1.0 / squash]) + 1e-9))
        o, i_ = shells
        path = [(r, 0) for r in range(len(rows))] + [(len(rows) - 1, c) for c in range(1, len(dth))] +                [(r, len(dth) - 1) for r in range(len(rows) - 2, -1, -1)]
        R = np.stack([np.array([o[r, c] for r, c in path]), np.array([i_[r, c] for r, c in path])], 1)
        ctr = o.mean((0, 1)) * 0.5 + i_.mean((0, 1)) * 0.5
        UVr = np.array([[uvf(q[0], q[1]) for q in row] for row in R])
        add_grid(part, R, UVr, lambda q, c_=ctr: q - c_)


# ---------------------------------------------------------------- textures

class Atlas:
    """A colour atlas of named rectangles. paint(name, f): f(u, v) -> (rgb [..,3], spec [..], env [..]) over the
    rectangle's pixels (u, v in 0..1). uv(name, u, v) -> atlas UV."""

    def __init__(self, w=1024, h=1024):
        self.w, self.h = w, h
        self.rgb = np.zeros((h, w, 3), np.float32)
        self.spec = np.zeros((h, w), np.float32)
        self.env = np.zeros((h, w), np.float32)
        self.height = np.zeros((h, w), np.float32)
        self.rects = {}

    def rect(self, name, x0, y0, x1, y1):
        self.rects[name] = (x0, y0, x1, y1)

    def paint(self, name, f):
        x0, y0, x1, y1 = self.rects[name]
        u, v = np.meshgrid((np.arange(x0, x1) - x0 + 0.5) / (x1 - x0), (np.arange(y0, y1) - y0 + 0.5) / (y1 - y0))
        out = f(u, v)
        rgb, spec, env = out[:3]
        self.rgb[y0:y1, x0:x1] = rgb
        self.spec[y0:y1, x0:x1] = spec
        self.env[y0:y1, x0:x1] = env
        if len(out) > 3:
            self.height[y0:y1, x0:x1] = out[3]

    def uv(self, name, u, v):
        x0, y0, x1, y1 = self.rects[name]
        u = np.clip(u, 0, 1)
        v = np.clip(v, 0, 1)
        return np.stack([(x0 + 1.5 + u * (x1 - x0 - 3)) / self.w, (y0 + 1.5 + v * (y1 - y0 - 3)) / self.h], -1)

    def save(self, stem: str, bump=0.0):
        """<stem>_d.dds (colour), <stem>_n.dds (normal, alpha = specular), <stem>_m.dds (environment mask) + PNGs
        for the preview."""
        TEXD.mkdir(parents=True, exist_ok=True)
        if bump > 0:
            hgt = self.height
            gx = (np.roll(hgt, -1, 1) - np.roll(hgt, 1, 1)) * 0.5 * bump
            gy = (np.roll(hgt, -1, 0) - np.roll(hgt, 1, 0)) * 0.5 * bump
            n = _unit(np.stack([-gx, gy, np.ones_like(gx)], -1))[0]   # DirectX normal map: green = -dV
        else:
            n = np.zeros((self.h, self.w, 3), np.float32)
            n[..., 2] = 1.0
        nm = np.concatenate([n * 0.5 + 0.5, self.spec[..., None]], -1)
        d = np.concatenate([self.rgb, np.ones((self.h, self.w, 1), np.float32)], -1)
        e = np.repeat(self.env[..., None], 3, -1)
        e = np.concatenate([e, np.ones((self.h, self.w, 1), np.float32)], -1)
        out = {}
        for suf, arr, alpha in (("d", d, False), ("n", nm, True), ("m", e, False)):
            im = Image.fromarray((np.clip(arr, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")
            im.save(TEXD / f"{stem}_{suf}.dds", pixel_format="DXT5" if alpha else "DXT1")
            out[suf] = f"{stem}_{suf}.dds"
            PREVIEW.mkdir(parents=True, exist_ok=True)
            im.save(PREVIEW / f"{stem}_{suf}.png")
        return out


def mix(a, b, t):
    t = np.asarray(t, np.float32)[..., None]
    return np.asarray(a, np.float32) * (1 - t) + np.asarray(b, np.float32) * t


def solid(c, spec, env, shade=0.06):
    """A flat colour with a slight vertical falloff (reads as cast light on the stylised metal)."""
    def f(u, v):
        rgb = mix(np.array(c) * (1 + shade), np.array(c) * (1 - shade), v)
        return rgb, np.full(u.shape, spec), np.full(u.shape, env)
    return f


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)


# ---------------------------------------------------------------- the Goddess Sword

GODDESS = dict(
    key="goddess",
    outputs=[("sword", "Weapons\\hylian\\Goddess Sword\\GoddessSword.nif"),
             ("sheath", "Weapons\\hylian\\Goddess Sword\\GoddessSwordsheath.nif"),
             ("static", "Weapons\\hylian\\Static\\GoddessSwordStatic.nif")],
    donor="Weapons\\hylian\\Goddess Sword\\GoddessSword.nif",
)

# Measured pixel by pixel on the user's reference art (1080 x 1525; blade centred on x 650, hilt on 655; rows are the
# art's y). 0.069 units / px with the hand on row 1110 (just under the upper collar) puts the guard top at 12.6, the tip
# at 75.2 and the pommel at -17.4 units (the bridge's Master Sword: 12.7 / 76 / -15).
GK = 0.069
GY0 = 1110.0

# blade half-width (px) per row, from the art's silhouette: ogive tip, straight body widening slightly, the flared
# shoulders at 820-850 and the narrow ricasso into the guard
BLADE_HW = ([14, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 140, 300, 500, 780, 806, 822, 834, 840, 846, 852, 858,
             864, 928, 1000],
            [0.4, 2.5, 9.5, 14.5, 20, 24, 28, 32, 35, 37, 39, 40.5, 42, 43.5, 45, 46.5, 48, 55, 59.5, 61, 58, 49, 41,
             37.5, 39, 39])


def gx(px):
    return np.asarray(px, float) * GK


def gy(py):
    return (GY0 - np.asarray(py, float)) * GK


def _save_maps(stem, rgb, spec, env, hgt=None, bump=0.0):
    A = Atlas(rgb.shape[1], rgb.shape[0])
    A.rgb[:], A.spec[:], A.env[:] = rgb, spec, env
    if hgt is not None:
        A.height[:] = hgt
    return A.save(stem, bump=bump)


def goddess_atlas() -> Atlas:
    A = Atlas(1024, 1024)
    A.rect("tealA", 0, 0, 256, 256)       # top feather tier (lightest)
    A.rect("tealB", 256, 0, 512, 256)
    A.rect("tealC", 512, 0, 768, 256)     # main wing + keel
    A.rect("pommel", 768, 0, 1024, 256)
    A.rect("collar", 0, 256, 256, 512)
    A.rect("gold", 256, 256, 512, 512)
    A.rect("gem", 512, 256, 768, 512)
    A.rect("glow", 768, 256, 1024, 512)
    A.rect("under", 0, 512, 256, 768)
    A.paint("under", solid((0.42, 0.62, 0.58), 0.45, 0.22))
    A.paint("tealA", solid((0.62, 0.82, 0.77), 0.55, 0.3))
    A.paint("tealB", solid((0.56, 0.77, 0.72), 0.5, 0.28))
    A.paint("tealC", solid((0.50, 0.72, 0.67), 0.5, 0.26))
    A.paint("pommel", solid((0.56, 0.77, 0.72), 0.55, 0.3))
    A.paint("collar", solid((0.54, 0.75, 0.70), 0.55, 0.3))
    A.paint("gold", solid((0.88, 0.68, 0.25), 0.9, 0.65, 0.1))

    def gem(u, v):
        r = np.hypot(u - 0.42, v - 0.38) / 0.6
        rgb = mix(np.array([0.62, 0.92, 1.0]), np.array([0.04, 0.45, 0.85]), np.clip(r, 0, 1) ** 0.8)
        return rgb, np.full(u.shape, 1.0), np.full(u.shape, 0.85)

    A.paint("gem", gem)
    A.paint("glow", lambda u, v: (np.zeros(u.shape + (3,)), np.zeros(u.shape), np.zeros(u.shape)))
    return A


def goddess_blade_texture():
    """The blade seen flat: u = x (art px -64..64 from the centre line), v = art rows 10..1000. Pale steel, brighter
    toward the edges; the inlay: a light-cyan frame (pointed hexagonal caps, a waist, a long body) round a narrow
    white strip, with a small diamond window in each cap - the same at both ends (mirrored about row 471.5)."""
    H, W = 2048, 256
    u, v = np.meshgrid((np.arange(W) + 0.5) / W, (np.arange(H) + 0.5) / H)
    X = (u - 0.5) * 128
    Yp = 10 + v * 990
    ax = np.abs(X)
    hw = np.interp(Yp, *BLADE_HW)
    edge = smoothstep(0.78, 0.96, ax / np.maximum(hw, 1))
    rgb = mix(np.array([0.85, 0.90, 0.92]), np.array([0.97, 0.985, 0.99]), edge)
    ym = np.minimum(Yp, 943 - Yp)
    outer = np.where(ym >= 178, np.interp(ym, [178, 210, 228, 245, 262, 500], [0, 22, 22, 14, 22, 22]), 0)
    strip = np.where(ym >= 252, np.interp(ym, [252, 266, 500], [0, 7.5, 7.5]), 0)
    hole = ax / 5.5 + np.abs(ym - 215) / 9.5 < 1
    inside = ax < outer
    band = inside & ~(ax < strip) & ~hole
    win = inside & ~band
    er = band.copy()
    for dx, dy in ((3, 0), (-3, 0), (0, 3), (0, -3), (2, 2), (-2, -2), (2, -2), (-2, 2)):
        er &= np.roll(np.roll(band, dx, 1), dy, 0)
    outline = band & ~er
    cyan = mix(np.array([0.50, 0.80, 0.81]), np.array([0.66, 0.89, 0.89]), (ax / 22.0))
    rgb = np.where(band[..., None], cyan, rgb)
    rgb = np.where(win[..., None], np.array([0.97, 0.99, 1.0]), rgb)
    rgb = np.where(outline[..., None], np.array([0.33, 0.60, 0.62]), rgb)
    spec = np.where(band, 0.6, 0.9)
    env = np.where(band, 0.3, 0.6)
    hgt = -band.astype(np.float32) * 0.6
    return _save_maps("goddess_blade", rgb, spec, env, hgt, bump=1.5)


def goddess_grip_texture():
    """The grip's own tiling texture: u runs across the two spiral lines (a dark line at whole u, a highlight
    just after it), v unused."""
    w = 256
    u = (np.arange(w) + 0.5) / w
    g = np.exp(-((np.minimum(u, 1 - u)) / 0.045) ** 2)
    hi = np.exp(-((u - 0.09) / 0.04) ** 2)
    base = np.array([0.55, 0.76, 0.71])
    rgb = base[None, :] * (1 - 0.6 * g[:, None]) + 0.12 * hi[:, None]
    rgb = np.tile(rgb[None], (64, 1, 1))
    spec = np.tile((0.6 - 0.45 * g)[None, :], (64, 1))
    env = np.tile((0.3 - 0.25 * g)[None, :], (64, 1))
    return _save_maps("goddess_grip", rgb, spec, env)


def goddess_scabbard_texture():
    """Front / back of the scabbard: u across (0 = -X edge), v from the mouth (0) to the tip (0.98); the strip below
    v 0.985 is the dark mouth. Laid out from the art's scabbard (rows 560 - 1490): silver locket, a green band with a
    silver knot, a down chevron strap, a double-outlined diamond, an up chevron strap, a double centre line, and the
    chape with an inner green chevron."""
    H, W = 2048, 512
    u, v = np.meshgrid((np.arange(W) + 0.5) / W, (np.arange(H) + 0.5) / H)
    t = v / 0.98
    X = u * 2 - 1
    ax = np.abs(X)
    green = np.array([0.37, 0.60, 0.48])
    silver = np.array([0.82, 0.86, 0.85])
    dark = np.array([0.17, 0.28, 0.23])
    ASP = 64.0 / 4.7          # scabbard length over its half-width (units)
    silv = np.zeros(t.shape, bool)
    line = np.zeros(t.shape, bool)

    def strap(tc, half):
        d = np.abs(t - tc)
        return d < half, (d >= half) & (d < half + 0.004)

    silv |= t < 0.046                                   # locket
    line |= (t >= 0.046) & (t < 0.050)
    m, o = strap(0.105, 0.004)                          # the band's lower rule
    silv |= m
    line |= o
    tk = 0.078                                          # knot: a square ring and a circle, interlaced
    rx, ry = X * 1.0, (t - tk) * ASP
    r = np.hypot(rx, ry)
    knot = (np.abs(r - 0.33) < 0.065) | (np.abs(np.maximum(np.abs(rx + ry), np.abs(rx - ry)) / 1.41 - 0.36) < 0.065)
    knot_o = (np.abs(r - 0.33) < 0.095) | (np.abs(np.maximum(np.abs(rx + ry), np.abs(rx - ry)) / 1.41 - 0.36) < 0.095)
    silv |= knot
    line |= knot_o & ~knot
    m, o = strap(0.23 + 0.066 * (1 - ax), 0.019)        # down chevron (V)
    silv |= m
    line |= o
    d = ax / 0.61 + np.abs(t - 0.36) / 0.05            # diamond, two outlines
    for c in (1.0, 0.72):
        silv |= np.abs(d - c) < 0.07
        line |= (np.abs(d - c) >= 0.07) & (np.abs(d - c) < 0.11)
    m, o = strap(0.435 + 0.043 * ax, 0.019)             # up chevron
    silv |= m
    line |= o
    dl = (np.abs(ax - 0.07) < 0.022) & (t > 0.108) & (t < 0.88)   # double centre line
    silv |= dl
    line |= (np.abs(ax - 0.07) >= 0.022) & (np.abs(ax - 0.07) < 0.04) & (t > 0.108) & (t < 0.88)
    tch = 0.882 + 0.043 * ax                            # chape, its top an up-pointing chevron
    chape = t > tch
    line |= (t > tch - 0.005) & ~chape
    inner, inner_o = strap(0.918 + 0.040 * ax, 0.011)
    inner &= ax < 0.72
    silv |= chape & ~inner
    line |= inner_o & (ax < 0.75) & chape & ~inner
    line &= ~silv
    shade = (0.88 + 0.12 * (1 - ax ** 2))[..., None]
    rgb = np.where(silv[..., None], silver * shade, green * shade)
    rgb = np.where(line[..., None], dark, rgb)
    rgb = np.where((v > 0.985)[..., None], np.array([0.05, 0.07, 0.06]), rgb)
    hgt = silv.astype(np.float32) - line * 0.3
    return _save_maps("goddess_scb", rgb, np.where(silv, 0.9, 0.35), np.where(silv, 0.6, 0.15), hgt, bump=2.5)


def mirror(right):
    """A right-half outline (art px from the centre, rows) closed into the full outline, in units."""
    right = np.asarray(right, float)
    left = right[::-1].copy()
    left[:, 0] *= -1
    full = np.vstack([right, left[1:-1]]) if right[0, 0] == 0 and right[-1, 0] == 0 else np.vstack([right, left])
    return np.column_stack([gx(full[:, 0]), gy(full[:, 1])])


def build_goddess():
    A = goddess_atlas()
    tex = A.save("goddess")
    blade_tex = goddess_blade_texture()
    grip_tex = goddess_grip_texture()
    scb_tex = goddess_scabbard_texture()
    parts = {k: Part(f"GoddessSword_{k}", k) for k in ("blade", "teal", "gold", "gem", "grip")}
    glow = Part("GoddessSwordGlow", "glow")

    # ---- blade: a centre ridge (two-tone faces, as in the art), narrow edge bevels; inlay painted
    ys = np.unique(np.concatenate([[14.0], np.linspace(20, 140, 31), np.linspace(140, 800, 34),
                                   np.linspace(800, 870, 36), np.linspace(870, 1000, 6)]))
    hw = np.interp(ys, *BLADE_HW)
    w = gx(hw)
    tr = np.interp(ys, [14, 120, 838, 856, 1000], [0.04, 0.5, 0.62, 0.46, 0.46])
    te = np.interp(ys, [14, 120, 1000], [0.02, 0.05, 0.05])
    tb = np.minimum(te + 0.15, tr * 0.8)
    b = 0.13 * w
    Y = gy(ys)

    def buv(x):
        return np.stack([np.asarray(x) / GK / 128 + 0.5, (ys - 10) / 990], -1)

    for sgn in (1.0, -1.0):
        sec = [(-w, te), (-(w - b), tb), (0 * w, tr), (w - b, tb), (w, te)]
        for (xa, za), (xb, zb) in zip(sec[:-1], sec[1:]):
            P = np.stack([np.stack([xa, Y, za * sgn], -1), np.stack([xb, Y, zb * sgn], -1)], 1)
            add_grid(parts["blade"], P, np.stack([buv(xa), buv(xb)], 1), (0, 0, sgn))
    for side in (-1.0, 1.0):
        P = np.stack([np.stack([side * w, Y, te], -1), np.stack([side * w, Y, -te], -1)], 1)
        add_grid(parts["blade"], P, np.stack([buv(side * w), buv(side * w)], 1), (side, 0, 0))

    # glow: the blade above the guard, pushed out (BotW's faint cyan)
    keep = ys < 926
    for sgn in (1.0, -1.0):
        sec = [(-w - 0.3, te), (-(w - b) - 0.2, tb + 0.3), (0 * w, tr + 0.3), (w - b + 0.2, tb + 0.3), (w + 0.3, te)]
        for (xa, za), (xb, zb) in zip(sec[:-1], sec[1:]):
            P = np.stack([np.stack([xa, Y, za * sgn], -1), np.stack([xb, Y, zb * sgn], -1)], 1)[keep]
            add_grid(glow, P, np.tile(A.uv("glow", 0.5, 0.5), P.shape[:2] + (1,)), (0, 0, sgn))

    # ---- guard (art px from the centre, rows). After the user's 3D references: each arm is a thick curved band
    # sweeping out from the centre and bending toward the handle at its tip, the tip cut square across the band;
    # on the blade side two shorter, thinner plates stack on it (each set further back, ends cut on the same
    # curve), and a darker lip runs under it on the handle side. A V-shaped centre piece carries the gem and
    # narrows into the neck; a rounded collar ring sits round the neck.
    def bez(p0, p1, p2, p3, t):
        t = t[:, None]
        return ((1 - t) ** 3) * p0 + 3 * ((1 - t) ** 2) * t * p1 + 3 * (1 - t) * t * t * p2 + (t ** 3) * p3

    ARM = [np.array(q, float) for q in ((0, 978), (64, 960), (104, 976), (111, 1013))]

    def arm(shift=0.0, t1=1.0, hw0=20.0, hw1=17.0, slant=0.0):
        """Right arm outline (art px): the centre curve moved `shift` px toward the blade, cut at t1."""
        t = np.linspace(0, t1, 28)
        c = bez(*ARM, t) + np.array([0.0, -shift])
        d = np.gradient(c, axis=0)
        d /= np.linalg.norm(d, axis=1, keepdims=True)
        n = np.stack([d[:, 1], -d[:, 0]], -1)          # toward the blade side (rows go down the page)
        hw = np.interp(t, [0, 1], [hw0, hw1])[:, None]
        top, bot = c + n * hw, c - n * hw
        top[-1] += d[-1] * slant                       # a slanted end: the blade-side corner reaches further
        pts = np.vstack([bot, top[::-1]])
        pts[:, 0] = np.maximum(pts[:, 0], 0.0)
        return pts

    def both(right):
        left = right[::-1].copy()
        left[:, 0] *= -1
        return [np.column_stack([gx(q[:, 0]), gy(q[:, 1])]) for q in (right, left)]

    def tier_uv(name):
        return lambda x, y: A.uv(name, x / gx(260) + 0.5, (gy(920) - y) / (gy(920) - gy(1045)))

    for poly in both(arm(shift=25, t1=0.6, hw0=12, hw1=11)):
        extrude(parts["teal"], poly, 0, 0.72, tier_uv("tealC"), bevel=0.18)
    for poly in both(arm(shift=13, t1=0.82, hw0=15, hw1=14)):
        extrude(parts["teal"], poly, 0, 1.05, tier_uv("tealB"), bevel=0.2)
    for poly in both(arm(shift=-7, t1=1.0, hw0=17, hw1=15, slant=4)):
        extrude(parts["teal"], poly, 0, 1.1, tier_uv("under"), bevel=0.2)
    for poly in both(arm()):
        extrude(parts["teal"], poly, 0, 1.45, tier_uv("tealA"), bevel=0.28)
    keel = mirror([(0, 926), (20, 945), (34, 966), (33, 990), (28, 1012), (24, 1030), (23, 1044), (0, 1044)])
    extrude(parts["teal"], keel, 0, 1.35, tier_uv("tealA"), bevel=0.25)

    # ---- the gem in a gold bezel, both faces
    gcy = gy(965)

    def rhomb(hwp, hhp):
        return np.array([[0, gcy + gx(hhp)], [gx(hwp), gcy], [0, gcy - gx(hhp)], [-gx(hwp), gcy]])

    outer, inner, table = rhomb(27, 42), rhomb(20, 33), rhomb(8, 13)
    zb0, zb1, zg = 1.52, 1.86, 2.3
    for sgn in (1.0, -1.0):
        for i in range(4):
            a, bq = outer[i], outer[(i + 1) % 4]
            ai, bi = inner[i], inner[(i + 1) % 4]
            mid = (a + bq) / 2 - np.array([0, gcy])
            Q = np.array([[a[0], a[1], zb0 * sgn], [bq[0], bq[1], zb0 * sgn], [bi[0], bi[1], zb1 * sgn],
                          [ai[0], ai[1], zb1 * sgn]])
            add_flat(parts["gold"], Q, A.uv("gold", np.array([0.2, 0.8, 0.7, 0.3]), np.array([0.3, 0.3, 0.7, 0.7])),
                     [[0, 1, 2], [0, 2, 3]], np.array([mid[0], mid[1], sgn * 0.6]))
            Q = np.array([[a[0], a[1], 0.6 * sgn], [bq[0], bq[1], 0.6 * sgn], [bq[0], bq[1], zb0 * sgn],
                          [a[0], a[1], zb0 * sgn]])
            add_flat(parts["gold"], Q, A.uv("gold", np.array([0.1, 0.9, 0.9, 0.1]), np.array([0.8, 0.8, 0.2, 0.2])),
                     [[0, 1, 2], [0, 2, 3]], np.array([mid[0], mid[1], 0.0]))
            Qg = np.array([[ai[0], ai[1], (zb1 - 0.02) * sgn], [bi[0], bi[1], (zb1 - 0.02) * sgn],
                           [table[(i + 1) % 4][0], table[(i + 1) % 4][1], zg * sgn],
                           [table[i][0], table[i][1], zg * sgn]])
            add_flat(parts["gem"], Qg, A.uv("gem", 0.5 + Qg[:, 0] / gx(44), 0.5 - (Qg[:, 1] - gcy) / gx(70)),
                     [[0, 1, 2], [0, 2, 3]], np.array([mid[0], mid[1], sgn * 0.8]))
        Qt = np.column_stack([table, np.full(4, zg * sgn)])
        add_flat(parts["gem"], Qt, A.uv("gem", 0.5 + Qt[:, 0] / gx(44), 0.5 - (Qt[:, 1] - gcy) / gx(70)),
                 [[0, 1, 2], [0, 2, 3]], (0, 0, sgn))

    def lathe_uv(name):
        return lambda x, y: A.uv(name, 0.5 + x / gx(110), (gy(1030) - y) / (gy(1030) - gy(1370)))[()]

    oct_r = 1 / np.cos(np.pi / 8)          # an octagon's corner radius for a given flat half-width
    # ---- upper collar: an octagonal block, flat front, bevelled toward the grip
    lathe(parts["teal"], [(gy(py), gx(pr)) for py, pr in
                          [(1034, 22), (1037, 34), (1041, 42), (1047, 46), (1054, 46), (1060, 42), (1065, 34),
                           (1069, 25), (1071, 21)]],
          lathe_uv("collar"), segs=48, squash=0.72)

    # ---- grip: a round shaft with two spiral lines (own tiling texture)
    ys_g = np.linspace(1068, 1268, 110)
    th = np.linspace(0, 2 * np.pi, 64, endpoint=False)
    Yg, TH = np.meshgrid(ys_g, th, indexing="ij")
    phase = 3 * TH + 2 * np.pi * (Yg - 1068) / 32.0
    wrapd = np.angle(np.exp(1j * phase))
    r = gx(21.5) * (1 - 0.05 * np.exp(-(wrapd / 0.3) ** 2))
    P = np.stack([r * np.sin(TH), gy(Yg), r * np.cos(TH)], -1)
    UV = np.stack([phase / (2 * np.pi), np.full_like(phase, 0.5)], -1)
    P = np.concatenate([P, P[:, :1]], 1)
    UV = np.concatenate([UV, UV[:, :1] + np.array([3.0, 0.0])], 1)
    add_grid(parts["grip"], P, UV, lambda q: q * np.array([1.0, 0.0, 1.0]))

    # ---- lower collar (octagonal, widening down) and the five-petal tulip pommel
    lathe(parts["teal"], [(gy(py), gx(pr)) for py, pr in
                          [(1264, 21), (1270, 30), (1277, 38), (1281, 39), (1288, 32), (1295, 26), (1303, 24)]],
          lathe_uv("collar"), segs=48, squash=0.8)

    # five separate curved petals (a tulip, as in the art: the front one seen face-on, the side ones flaring out),
    # pointed at the bottom, round a core
    tulip(parts["teal"], lathe_uv("pommel"),
          [(1300, 24), (1306, 27), (1312, 32), (1318, 38), (1324, 45), (1330, 51), (1336, 55)], tip=15)
    lathe(parts["teal"], [(gy(py), gx(pr)) for py, pr in [(1299, 23), (1316, 30), (1334, 40), (1342, 26), (1346, 0)]],
          lathe_uv("pommel"), segs=40, squash=0.8)

    # ---- scabbard: from the guard's top edge past the tip; flat lens section; a short rounded point
    scb = Part("Scb", "scb")
    ts = np.concatenate([np.linspace(0, 0.9, 46), np.linspace(0.9, 1.0, 16)[1:]])
    y0, y1 = gy(930), gy(20) + 1.0
    Ys = y0 + ts * (y1 - y0)
    s_ = np.clip((ts - 0.905) / 0.095, 0, 1)
    Wt = np.interp(ts, [0, 0.9], [4.76, 4.1]) * np.sqrt(np.clip(1 - s_ ** 1.6, 0, 1))
    Wt = np.maximum(Wt, 0.15)
    Tz = np.interp(ts, [0, 0.9, 1.0], [1.5, 1.25, 0.35])
    ang = np.linspace(0, 2 * np.pi, 56, endpoint=False)
    c, s = np.cos(ang), np.sin(ang)
    pe = 0.42
    cx, sz = np.sign(c) * np.abs(c) ** pe, np.sign(s) * np.abs(s) ** pe
    P = np.stack([Wt[:, None] * cx[None, :], np.repeat(Ys[:, None], len(ang), 1), Tz[:, None] * sz[None, :]], -1)
    U = (cx[None, :] + 1) / 2 * np.ones_like(Ys)[:, None]
    V = (ts * 0.98)[:, None] * np.ones_like(ang)[None, :]
    P = np.concatenate([P, P[:, :1]], 1)
    UV = np.concatenate([np.stack([U, V], -1), np.stack([U[:, :1], V[:, :1]], -1)], 1)
    add_grid(scb, P, UV, lambda q: q * np.array([1.0, 0.0, 1.0]))
    ring = P[0, :-1]
    poly = ring[:, [0, 2]]
    add_flat(scb, ring, np.column_stack([(poly[:, 0] / 9.6) + 0.5, np.full(len(poly), 0.993)]), earclip(poly),
             (0, -1, 0))

    shapes = [
        (None, parts["blade"], blade_tex, "Blade", "textures\\cubemaps\\ore_steel_e.dds", {}),
        (None, parts["teal"], tex, "Hilt", "textures\\cubemaps\\shinydull_e.dds", {}),
        (None, parts["grip"], grip_tex, "Hilt", "textures\\cubemaps\\shinydull_e.dds", {}),
        (None, parts["gold"], tex, "Gold", "textures\\cubemaps\\ore_gold_e.dds", {}),
        (None, parts["gem"], tex, "Gem", "textures\\cubemaps\\ShinyGlass_e.dds", {"emit": (0.25, 0.65, 1.0, 0.35)}),
        (None, glow, tex, "Blade", None, {"glow": (0.45, 0.95, 0.9, 0.12)}),
    ]
    return {"sword": shapes, "scb": (None, scb, scb_tex, "Scb", "textures\\cubemaps\\shinydull_e.dds", {})}


# ---------------------------------------------------------------- the Phantom Sword

# Phantom Hourglass's sword, after the user's references (a front-on replica, the game model, the official art):
#   blade   broad, pale blue, flat faces with bevelled edges and a straight-edged point; a dark-blue line down the
#           middle ending under the point in a keyhole drop between two dots, and at the base splitting into a V
#           over the crescent-and-eye emblem; the base section a little wider, with an angled step
#   hilt    royal-blue guard: two arms rising from beside the hourglass and curling up into blocky hooks; the gold
#           Phantom Hourglass (a spool) between two blue collar discs, open at the front and back; dark grip; a
#           forked blue pommel (two crossed fishtails)
#   scabbard (the game shows none): slim, deep blue leather, gold piping, locket (blue enamel, emblem), band, chape
# Units directly (hand at the origin): blade 10 - 76.5, pommel to -15.5 (the Master Sword's envelope).
PHANTOM = dict(
    key="phantom",
    outputs=[("sword", "Weapons\\hylian\\Noble\\PHPhantomSword.nif"),
             ("sword", "Weapons\\hylian\\Noble\\PHPhantomSwordHilt.nif"),
             ("lesser", "Weapons\\hylian\\Noble\\PHPhantomSwordLesser.nif"),
             ("blade", "Weapons\\hylian\\Noble\\PHPhantomSwordBlade.nif"),
             ("sheath", "Weapons\\hylian\\Noble\\PHPhantomSwordSheath.nif"),
             ("sheath", "Weapons\\hylian\\Noble\\PHPhantomSwordLesserSheath.nif")],
    donor="Weapons\\hylian\\Noble\\PHPhantomSword.nif",
)

# Proportions (user, 2026-11-29: "a bit more realistic so a longer thinner blade ... somewhat similar to the master
# sword overall", "i mean the entire sword"): the whole sword in the bridge's Master Sword's envelope, measured slice
# by slice on its NIF - guard 2 .. 11.5 units with wings 11.75 out, grip 2 .. -11 (1.6 thick), pommel -11 .. -15.5
# (2.8 wide), blade half-width 3.85 up to ~76; its sheath ~1.43 blade widths wide. The hilt keeps the game model's
# design (Hyrule Warriors render: collars, hourglass between two posts, arms rising into scroll tips), modelled at the
# game's proportions and fitted into that envelope (PH_FRAME, below).
PH_HW = ([10.0, 15.6, 16.8, 68.0, 76.5], [3.2, 3.2, 3.0, 3.0, 0.04])   # blade half-width (user: "the blade should also be thinner")
PH_TEX_X, PH_Y0, PH_Y1 = 3.6, 9.9, 77.0                               # the blade texture's extent
PH_FRAME = 0.56                                                       # the guard's scale (modelled at 1.0)
PH_DEPTH = 1.625          # posts and arms, half-depth as modelled (x 0.8 when fitted: 1.3 units, the same for both)
PH_ARM_HW = 1.6           # the arm band's half-width as modelled (0.9 units fitted), constant along it


def phantom_arm(hw=PH_ARM_HW, R=2.2, sweep=200.0):
    """The right arm's outline (modelled frame): a cubic from inside the post out and up, then a circular curl of
    radius R turning outward and down by `sweep` degrees; offset +-hw either side of that centre line."""
    S, C1, C2, E = (np.array(q, float) for q in ((4.6, 9.8), (9.5, 9.2), (14.2, 11.6), (15.8, 16.5)))
    t = np.linspace(0, 1, 30)[:, None]
    main = (1 - t) ** 3 * S + 3 * (1 - t) ** 2 * t * C1 + 3 * (1 - t) * t ** 2 * C2 + t ** 3 * E
    d = (E - C2) / np.linalg.norm(E - C2)
    centre = E + R * np.array([d[1], -d[0]])           # to the right of the heading: the curl turns outward
    a0 = np.arctan2(*(E - centre)[::-1])
    a = a0 - np.radians(np.linspace(0, sweep, 28))[1:]
    curl = centre + R * np.stack([np.cos(a), np.sin(a)], -1)
    c = np.vstack([main, curl])
    g = np.gradient(c, axis=0)
    g /= np.linalg.norm(g, axis=1, keepdims=True)
    n = np.stack([-g[:, 1], g[:, 0]], -1)              # left of the direction of travel
    return np.vstack([c + n * hw, (c - n * hw)[::-1]])


def mirror_u(right):
    right = np.asarray(right, float)
    left = right[::-1].copy()
    left[:, 0] *= -1
    return np.vstack([right, left[1:-1]]) if right[0, 0] == 0 and right[-1, 0] == 0 else np.vstack([right, left])


def merge_scaled(dst: Part, src: Part, scale, offset=(0.0, 0.0, 0.0), R=None):
    """src added to dst, scaled (a number, or per axis) then moved; normals follow (inverse-transpose)."""
    pos, nrm, uv, tri = src.arrays()
    if R is not None:
        pos, nrm = pos @ R.T, nrm @ R.T
    sc = np.broadcast_to(np.asarray(scale, float), (3,))
    dst.add(pos * sc + np.asarray(offset), uv, tri, _unit(nrm / sc)[0])


def phantom_atlas() -> Atlas:
    A = Atlas(512, 512)
    A.rect("blue", 0, 0, 256, 256)
    A.rect("blue2", 256, 0, 512, 256)
    A.rect("gold", 0, 256, 128, 384)
    A.rect("glass", 128, 256, 256, 384)
    A.rect("grip", 256, 256, 384, 384)
    A.rect("steel", 384, 256, 512, 384)
    A.paint("blue", solid((0.16, 0.27, 0.74), 0.7, 0.35, 0.1))
    A.paint("blue2", solid((0.13, 0.22, 0.64), 0.65, 0.3, 0.1))
    A.paint("gold", solid((0.92, 0.66, 0.24), 0.9, 0.7, 0.15))
    A.paint("glass", solid((0.80, 0.90, 1.0), 1.0, 0.8, 0.0))
    A.paint("steel", solid((0.55, 0.60, 0.66), 0.6, 0.4, 0.05))

    def grip(u, v):   # dark wrapped leather: slanted bands
        s = 0.5 + 0.5 * np.cos(2 * np.pi * (u * 3 + v * 8))
        rgb = mix(np.array([0.13, 0.14, 0.18]), np.array([0.24, 0.25, 0.31]), s ** 3)
        return rgb, 0.3 + 0.2 * s, np.full(u.shape, 0.1)

    A.paint("grip", grip)
    return A


def phantom_blade_texture():
    """The blade seen flat: u = x (-PH_TEX_X..PH_TEX_X units), v = height PH_Y1 (top) .. PH_Y0 (bottom)."""
    H, W = 2048, 256
    u, v = np.meshgrid((np.arange(W) + 0.5) / W, (np.arange(H) + 0.5) / H)
    X = (u - 0.5) * 2 * PH_TEX_X
    Y = PH_Y1 - v * (PH_Y1 - PH_Y0)
    ax = np.abs(X)
    hw = np.interp(Y, *PH_HW)
    edge = smoothstep(0.66, 0.95, ax / np.maximum(hw, 0.1))
    rgb = mix(np.array([0.70, 0.79, 0.88]), np.array([0.88, 0.93, 0.98]), edge)   # steel, a blue cast
    ink = np.zeros(X.shape, bool)
    ink |= (ax < 0.2) & (Y > 19.9) & (Y < 66.2)                                     # centre line
    ink |= np.hypot(X, Y - 66.8) < 0.62                                             # keyhole drop
    ink |= (Y > 65.8) & (Y < 66.8) & (ax < 0.2 + (Y - 65.8) * 0.42)
    ink |= (np.hypot(X - 1.2, Y - 67.3) < 0.24) | (np.hypot(X + 1.2, Y - 67.3) < 0.24)   # the two dots
    for sx in (1.0, -1.0):                                                           # the V over the emblem
        p0, p1 = np.array([0.0, 20.0]), np.array([2.0 * sx, 17.6])
        d = p1 - p0
        t = np.clip(((X - p0[0]) * d[0] + (Y - p0[1]) * d[1]) / (d @ d), 0, 1)
        ink |= np.hypot(X - (p0[0] + t * d[0]), Y - (p0[1] + t * d[1])) < 0.22
    e = np.hypot(X / 0.56, (Y - 14.0) / 0.85)                                        # the eye: an oval ring
    ink |= (e > 0.55) & (e < 1.0)
    r = np.hypot(X, Y - 14.2)                                                        # the crescent cupping it
    ink |= (np.abs(r - 1.35) < 0.28) & (Y < 14.2 - 0.4 * np.abs(X))
    # slightly embedded (user: "the blue designs on the blade they should be slightly embedded"): the inlay sits in a
    # shallow groove - sloped walls (the mask softened over ~0.06 units) in the normal map, the groove's floor
    # shadowed along its inner edges and the steel lip just outside caught a little lighter
    from PIL import ImageFilter
    soft = np.asarray(Image.fromarray((ink * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(2.2)),
                      np.float32) / 255
    rim_in = ink & (soft < 0.85)                      # just inside the groove's edge
    rim_out = ~ink & (soft > 0.08)                    # the steel lip round it
    blue = np.array([0.15, 0.28, 0.70])
    rgb = np.where(ink[..., None], blue * np.where(rim_in, 0.62, 1.0)[..., None], rgb)
    rgb = np.where(rim_out[..., None], np.minimum(rgb * 1.06, 1.0), rgb)
    return _save_maps("phantom_blade", rgb, np.where(ink, 0.45, 0.95), np.where(ink, 0.2, 0.6), -soft, bump=7.0)


# scabbard layout along its length (t: mouth 0 .. tip 1)
PH_SCB_LOCKET, PH_SCB_BAND, PH_SCB_CHAPE = (0.0, 0.12), (0.40, 0.43), (0.84, 1.0)


def phantom_scabbard_texture():
    """u across (0 = -X edge), v = t * 0.98 (mouth .. tip); below v 0.985 the dark mouth. Deep blue leather with gold
    edge piping; a gold locket with a blue enamel panel carrying the eye-and-crescent in gold; a gold band; a gold
    chape with a blue chevron inset."""
    H, W = 2048, 512
    u, v = np.meshgrid((np.arange(W) + 0.5) / W, (np.arange(H) + 0.5) / H)
    t = v / 0.98
    X = u * 2 - 1
    ax = np.abs(X)
    leather = np.array([0.09, 0.15, 0.38])
    gold = np.array([0.88, 0.66, 0.28])
    enamel = np.array([0.12, 0.22, 0.62])
    shade = (0.82 + 0.18 * (1 - ax ** 2))[..., None]
    grain = (0.94 + 0.06 * np.sin(v * 1400 + np.sin(u * 40) * 2))[..., None]
    rgb = leather * shade * grain
    metal = (t < PH_SCB_LOCKET[1]) | ((t > PH_SCB_BAND[0]) & (t < PH_SCB_BAND[1])) | (t > PH_SCB_CHAPE[0])
    piping = (ax > 0.88) & (ax < 0.94)
    goldm = metal | piping
    rgb = np.where(goldm[..., None], gold * shade, rgb)
    ASP = 68.3 / 3.5
    panel = (ax < 0.62) & (t > 0.018) & (t < 0.102)
    ex, ey = X, (t - 0.058) * ASP
    e = np.hypot(ex / 0.17, ey / 0.24)
    r = np.hypot(ex, ey + 0.04)                        # the crescent toward the tip: upright with the hilt up
    emblem = ((e > 0.55) & (e < 1.0)) | ((np.abs(r - 0.4) < 0.07) & (ey > -0.04 + 0.4 * np.abs(ex)))
    rgb = np.where((panel & ~emblem)[..., None], enamel, rgb)
    tch = PH_SCB_CHAPE[0] + 0.045 + 0.04 * ax          # chevron inset on the chape, pointing to the mouth
    inset = (np.abs(t - tch) < 0.008) & (ax < 0.7)
    rgb = np.where(inset[..., None], enamel, rgb)
    rgb = np.where((v > 0.985)[..., None], np.array([0.03, 0.04, 0.07]), rgb)
    hgt = goldm.astype(np.float32) * 0.6 - (panel & ~emblem) * 0.3 - inset * 0.3
    spec = np.where(goldm & ~(panel & ~emblem), 0.9, 0.35)
    env = np.where(goldm & ~(panel & ~emblem), 0.65, 0.1)
    return _save_maps("phantom_scb", rgb, spec, env, hgt, bump=2.0)


def build_phantom():
    A = phantom_atlas()
    tex = A.save("phantom")
    blade_tex = phantom_blade_texture()
    scb_tex = phantom_scabbard_texture()
    P_ = {k: Part(f"PhantomSword_{k}", k) for k in ("blade", "blue", "gold", "glass", "grip", "tang")}

    # ---- blade: long and slim, flat faces, bevelled edges, a long straight-edged point
    ys = np.unique(np.concatenate([np.linspace(10.0, 15.6, 6), np.linspace(15.6, 16.8, 4), np.linspace(16.8, 68.0, 36),
                                   np.linspace(68.0, 76.5, 14)]))
    hw = np.interp(ys, *PH_HW)
    tf = np.interp(ys, [10, 68, 76.5], [0.40, 0.36, 0.04])
    te = np.interp(ys, [10, 68, 76.5], [0.06, 0.06, 0.02])
    b = 0.24 * hw

    def buv(x):
        return np.stack([np.asarray(x) / (2 * PH_TEX_X) + 0.5, (PH_Y1 - ys) / (PH_Y1 - PH_Y0)], -1)

    for sgn in (1.0, -1.0):
        sec = [(-hw, te), (-(hw - b), tf), (hw - b, tf), (hw, te)]
        for (xa, za), (xb, zb) in zip(sec[:-1], sec[1:]):
            P = np.stack([np.stack([xa, ys, za * sgn], -1), np.stack([xb, ys, zb * sgn], -1)], 1)
            add_grid(P_["blade"], P, np.stack([buv(xa), buv(xb)], 1), (0, 0, sgn))
    for side in (-1.0, 1.0):
        P = np.stack([np.stack([side * hw, ys, te], -1), np.stack([side * hw, ys, -te], -1)], 1)
        add_grid(P_["blade"], P, np.stack([buv(side * hw), buv(side * hw)], 1), (side, 0, 0))
    extrude(P_["tang"], np.array([[-0.8, -11.0], [0.8, -11.0], [0.8, 10.2], [-0.8, 10.2]]), 0, 0.28,
            lambda x, y: A.uv("steel", 0.5, 0.5), bevel=0.06)          # the tang (only seen on the loose blade)

    def uvb(name):
        return lambda x, y: A.uv(name, 0.5 + x / 44.0, (24.0 - y) / 45.0)

    # ---- the guard, modelled at the game model's proportions (bottom collar at 4.0) and fitted into the Master
    # Sword's guard (2 .. 11.5, wings 11.75 out): PH_FRAME overall, the collars a little wider than the blade, the
    # arms a little deeper so they read as solid from the side
    H = {k: Part("tmp", k) for k in ("collar", "post", "arm", "gold", "glass")}

    def ring(rings, part, name, squash=0.6, segs=48):
        lathe(part, rings, uvb(name), segs=segs, squash=squash)

    ring([(4.0, 1.6), (4.1, 6.6), (4.5, 7.1), (6.3, 7.1), (6.7, 6.6), (6.8, 3.6)], H["collar"], "blue")
    ring([(15.6, 3.6), (15.7, 6.8), (16.1, 7.3), (17.7, 7.3), (18.1, 6.8), (18.2, 2.0)], H["collar"], "blue")
    for sx in (1.0, -1.0):
        post = np.array([[3.95, 6.5], [5.25, 6.5], [5.25, 16.0], [3.95, 16.0]]) * np.array([sx, 1.0])
        extrude(H["post"], post, 0, PH_DEPTH, uvb("blue2"), bevel=0.25)
    hg = [(6.8, 1.0), (6.9, 3.7), (7.4, 3.8), (9.4, 2.8), (11.25, 1.2), (13.1, 2.8), (15.1, 3.8), (15.6, 3.7),
          (15.7, 1.0)]
    lathe(H["gold"], hg, uvb("gold"), segs=48, squash=1.0)
    lathe(H["glass"], hg, uvb("glass"), segs=48, squash=1.0)
    # the arms (user: "they're not the same thickness throughout ... it looks uneven"): one band of constant width
    # following a single curve - out from the post, sweeping up, then curling outward and down into the scroll
    for sx in (1.0, -1.0):
        extrude(H["arm"], phantom_arm() * np.array([sx, 1.0]), 0, PH_DEPTH, uvb("blue"), bevel=0.3)
    f = PH_FRAME
    off = (0.0, 2.0 - 4.0 * f, 0.0)                    # the bottom collar's underside at 2.0 (the grip's top)
    merge_scaled(P_["blue"], H["collar"], (0.6, f, 0.6), (0.0, 2.0 - 4.0 * f, 0.0))
    merge_scaled(P_["blue"], H["post"], (f, f, 0.8), off)
    merge_scaled(P_["blue"], H["arm"], (f, f, 0.8), off)
    merge_scaled(P_["gold"], H["gold"], f, off)
    merge_scaled(P_["glass"], H["glass"], f, off)

    # ---- grip (2 .. -11, as thick as the Master Sword's) and the forked pommel (-11 .. -15.5)
    lathe(P_["grip"], [(2.1, 1.2), (2.0, 1.6), (-11.0, 1.5), (-11.1, 1.2)],
          lambda x, y: A.uv("grip", (np.arctan2(x, 1.0) / np.pi + 1) / 2, (2.0 - y) / 13.0), segs=32)
    Pm = Part("tmp", "blue")
    ring([(-7.8, 1.2), (-7.9, 2.3), (-8.2, 2.6), (-9.1, 2.6), (-9.4, 2.2), (-9.5, 1.0)], Pm, "blue", squash=0.85)
    fish = mirror_u([(0, -9.3), (1.8, -9.4), (2.8, -10.8), (3.7, -14.6), (2.7, -13.9), (1.8, -12.6), (0.8, -13.4),
                     (0, -16.6)])
    extrude(Pm, fish, 0, 0.9, uvb("blue"), bevel=0.25)
    side = Part("tmp", "blue")                     # the second fishtail, turned 90 degrees, a little smaller
    extrude(side, (fish - np.array([0, -9.3])) * 0.8 + np.array([0, -9.3]), 0, 0.8, uvb("blue2"), bevel=0.22)
    merge_scaled(Pm, side, 1.0, R=np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0]], float))
    py = 4.5 / 8.8                                     # modelled -7.8 .. -16.6 -> -11 .. -15.5
    merge_scaled(P_["blue"], Pm, (0.76, py, 0.76), (0.0, -11.0 + 7.8 * py, 0.0))

    # ---- scabbard: fitted to the blade (user: "just make the scabbard fit the blade"), rounded point; raised fittings
    scb = Part("Scb", "scb")
    y0, y1 = 10.2, 78.5
    pe = 0.45
    ang = np.linspace(0, 2 * np.pi, 48, endpoint=False)
    c, s = np.cos(ang), np.sin(ang)
    cx, sz = np.sign(c) * np.abs(c) ** pe, np.sign(s) * np.abs(s) ** pe

    def width(ts):
        s_ = np.clip((ts - 0.9) / 0.1, 0, 1)
        return np.maximum(np.interp(ts, [0, 0.9], [3.5, 3.3]) * np.sqrt(np.clip(1 - s_ ** 1.7, 0, 1)), 0.12)

    def thick(ts):
        return np.interp(ts, [0, 0.9, 1.0], [1.15, 1.0, 0.35])

    def loft(part, ts, grow=0.0):
        Ys = y0 + ts * (y1 - y0)
        Wt, Tz = width(ts) + grow, thick(ts) + grow * 0.8
        P = np.stack([Wt[:, None] * cx[None, :], np.repeat(Ys[:, None], len(ang), 1), Tz[:, None] * sz[None, :]], -1)
        U = (cx[None, :] + 1) / 2 * np.ones_like(Ys)[:, None]
        V = (ts * 0.98)[:, None] * np.ones_like(ang)[None, :]
        P = np.concatenate([P, P[:, :1]], 1)
        UV = np.concatenate([np.stack([U, V], -1), np.stack([U[:, :1], V[:, :1]], -1)], 1)
        add_grid(part, P, UV, lambda q: q * np.array([1.0, 0.0, 1.0]))
        return P

    P = loft(scb, np.concatenate([np.linspace(0, 0.9, 46), np.linspace(0.9, 1.0, 14)[1:]]))
    for a_, b_ in (PH_SCB_LOCKET, PH_SCB_BAND):       # raised gold fittings, each with its two edge walls
        Q = loft(scb, np.linspace(a_, b_, 6), grow=0.14)
        for tt, rq in ((a_, Q[0]), (b_, Q[-1])):
            base = np.stack([width(np.array([tt]))[0] * cx, np.full(len(ang), y0 + tt * (y1 - y0)),
                             thick(np.array([tt]))[0] * sz], -1)
            base = np.concatenate([base, base[:1]], 0)
            Pw = np.stack([base, rq], 0)
            UVw = np.tile(np.stack([(cx[None, :] + 1) / 2, np.full((1, len(ang)), tt * 0.98)], -1), (2, 1, 1))
            UVw = np.concatenate([UVw, UVw[:, :1]], 1)
            add_grid(scb, Pw, UVw, (0, -1 if tt == a_ else 1, 0))
    Qc = loft(scb, np.concatenate([np.linspace(PH_SCB_CHAPE[0], 0.9, 4), np.linspace(0.9, 1.0, 14)[1:]]), grow=0.12)
    base = np.stack([width(np.array([PH_SCB_CHAPE[0]]))[0] * cx, np.full(len(ang), y0 + PH_SCB_CHAPE[0] * (y1 - y0)),
                     thick(np.array([PH_SCB_CHAPE[0]]))[0] * sz], -1)
    base = np.concatenate([base, base[:1]], 0)
    UVw = np.tile(np.stack([(cx[None, :] + 1) / 2, np.full((1, len(ang)), PH_SCB_CHAPE[0] * 0.98)], -1), (2, 1, 1))
    add_grid(scb, np.stack([base, Qc[0]], 0), np.concatenate([UVw, UVw[:, :1]], 1), (0, -1, 0))
    ringp = P[0, :-1]                                  # the mouth: a dark cap
    poly = ringp[:, [0, 2]]
    add_flat(scb, ringp, np.column_stack([(poly[:, 0] / 10.0) + 0.5, np.full(len(poly), 0.993)]), earclip(poly),
             (0, -1, 0))

    blade = (None, P_["blade"], blade_tex, "Blade", "textures\\cubemaps\\ore_steel_e.dds", {})
    blue = (None, P_["blue"], tex, "Hilt", "textures\\cubemaps\\shinydull_e.dds", {})
    grip = (None, P_["grip"], tex, "Hilt", None, {})
    gold = (None, P_["gold"], tex, "Hourglass Sand", "textures\\cubemaps\\ore_gold_e.dds", {})
    glass = (None, P_["glass"], tex, "Hourglass Glass", "textures\\cubemaps\\ShinyGlass_e.dds", {"alpha": 0.35})
    tang = (None, P_["tang"], tex, "Blade", "textures\\cubemaps\\ore_steel_e.dds", {})
    return {"sword": [blade, blue, grip, gold], "lesser": [blade, blue, grip, glass], "blade": [blade, tang],
            "scb": (None, scb, scb_tex, "Scabbard", "textures\\cubemaps\\shinydull_e.dds", {})}


# ---------------------------------------------------------------- NIF writing

def read_original(path: Path) -> dict:
    nif = pynifly.NifFile(str(path))
    root = nif.rootNode
    info = {"root_type": root.blockname, "root_name": root.name, "bsx": None, "inv": None, "prn": None,
            "body": None, "material": 0, "shaders": {}, "scb_xf": None}
    for ed in root.extra_data():
        if ed.blockname == "BSXFlags":
            info["bsx"] = int(ed.properties.integerData)
        elif ed.blockname == "BSInvMarker":
            info["inv"] = (ed.properties.rot0, ed.properties.rot1, ed.properties.rot2, ed.properties.zoom)
        elif ed.blockname == "NiStringExtraData" and ed.name == "Prn":
            info["prn"] = ed.string_data
    coll = root.collision_object
    if coll is not None and coll.body is not None:
        info["body"] = coll.body.properties
        info["coll_flags"] = coll.flags
        try:
            info["material"] = int(coll.body.shape.properties.bhkMaterial)
        except Exception:
            pass
    for s in nif.shapes:
        p = s.shader.properties
        info["shaders"][s.name] = {f: _copy(getattr(p, f)) for f, _ in type(p)._fields_}
        if s.name == "Scb":
            info["scb_xf"] = s.transform
    return info


def _copy(x):
    try:
        return type(x).from_buffer_copy(x)
    except Exception:
        return x


def convex_box(lo, hi):
    lo, hi = lo / HAVOK, hi / HAVOK
    verts = [(x, y, z) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]
    planes = []
    for ax in range(3):
        for sgn, val in ((-1.0, lo[ax]), (1.0, hi[ax])):
            n = [0.0, 0.0, 0.0]
            n[ax] = sgn
            planes.append((n[0], n[1], n[2], -sgn * val))
    return verts, planes


def shader_from(orig, want):
    sh = orig["shaders"]
    if want in sh:
        return sh[want]
    for k in sh:   # "Hilt True" etc. or a sheath file's unnamed shapes
        if k.lower().startswith(want.lower()):
            return sh[k]
    return next(iter(sh.values()))


def write_nif(path: Path, orig: dict, shapes: list, donor: dict, node_xf: dict | None = None) -> list:
    """shapes: (node name | None, Part, textures {d, n, m}, donor shape name, env map | None, extra).
    node_xf: {node name: (translation, 3x3 rotation)}."""
    path.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(path), root_type=orig["root_type"], root_name=orig["root_name"])
    if orig["inv"] is not None:
        r0, r1, r2, zoom = orig["inv"]
        BSInvMarker.New(nif, name="INV", rotation=(r0, r1, r2), zoom=zoom, parent=nif.rootNode)
    if orig["bsx"] is not None:
        buf = pynifly.BSXFlagsBuf()
        buf.integerData = orig["bsx"]
        nif.add_block("BSX", buf, nif.rootNode)
    if orig["prn"]:
        pynifly.NiStringExtraData.New(nif, name="Prn", string_value=orig["prn"], parent=nif.rootNode)
    pynifly.NiStringExtraData.New(nif, name="OoTBridgeGear", string_value="true-scale", parent=nif.rootNode)
    nodes, report, allpts = {}, [], []
    for node_name, part, tex, donor_name, env, extra in shapes:
        parent = None
        xf = np.eye(4)
        if node_name:
            if node_name not in nodes:
                buf = pynifly.NiNodeBuf()
                if node_xf and node_name in node_xf:
                    t, R = node_xf[node_name]
                    for k in range(3):
                        buf.transform.translation[k] = t[k]
                        for j in range(3):
                            buf.transform.rotation[k][j] = R[k][j]
                    buf.transform.scale = 1.0
                nodes[node_name] = nif.add_block(node_name, buf, nif.rootNode)
            parent = nodes[node_name]
            if node_xf and node_name in node_xf:
                t, R = node_xf[node_name]
                xf[:3, :3], xf[:3, 3] = np.asarray(R), np.asarray(t)
        pos, nrm, uv, tris = part.arrays()
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sh = nif.createShapeFromData(part.name, [tuple(v) for v in pos.tolist()],
                                     [tuple(int(x) for x in t) for t in tris.tolist()],
                                     [(float(a), float(b)) for a, b in uv.tolist()],
                                     [tuple(n) for n in nrm.tolist()], props=props, parent=parent)
        src = shader_from(donor, donor_name)
        q = sh.shader.properties
        for f, _ in type(q)._fields_:
            try:
                setattr(q, f, src[f])
            except Exception:
                pass
        if "glow" in extra:
            q.Shader_Type = 0
            q.bslspShaderType = 0
            q.Shader_Flags_1 = (q.Shader_Flags_1 & ~(SF1_ENVMAP | SF1_SPECULAR)) | SF1_OWN_EMIT
            q.Shader_Flags_2 = (q.Shader_Flags_2 | SF2_DOUBLE_SIDED) & ~SF2_ZBUFFER_WRITE
            r, g, b_, mult = extra["glow"]
            for k, v in enumerate((r, g, b_, 1.0)):
                q.Emissive_Color[k] = v
            q.Emissive_Mult = mult
            q.Env_Map_Scale = 0.0
        if "alpha" in extra:
            q.Alpha = extra["alpha"]
            q.Shader_Flags_2 = (q.Shader_Flags_2 | SF2_DOUBLE_SIDED) & ~SF2_ZBUFFER_WRITE
        if "emit" in extra:
            q.Shader_Flags_1 |= SF1_OWN_EMIT
            r, g, b_, mult = extra["emit"]
            for k, v in enumerate((r, g, b_, 1.0)):
                q.Emissive_Color[k] = v
            q.Emissive_Mult = mult
        sh.shader.name = part.name
        sh.save_shader_attributes()
        if "glow" in extra:
            g = glow_texture()
            sh.set_texture("Diffuse", TEX_PREFIX + g["d"])
            sh.set_texture("Normal", TEX_PREFIX + g["n"])
            sh.has_alpha_property = True
            sh.alpha_property.properties.flags = ALPHA_ADDITIVE
            sh.alpha_property.properties.threshold = 0
            sh.save_alpha_property()
        else:
            sh.set_texture("Diffuse", TEX_PREFIX + tex["d"])
            sh.set_texture("Normal", TEX_PREFIX + tex["n"])
            if env:
                sh.set_texture("EnvMap", env)
                sh.set_texture("EnvMask", TEX_PREFIX + tex["m"])
            if "alpha" in extra:
                sh.has_alpha_property = True
                sh.alpha_property.properties.flags = ALPHA_BLEND
                sh.alpha_property.properties.threshold = 0
                sh.save_alpha_property()
        allpts.append(pos @ xf[:3, :3].T + xf[:3, 3])
        report.append({"shape": part.name, "verts": int(len(pos)), "tris": int(len(tris))})
    if orig["body"] is not None:
        allp = np.vstack(allpts)
        coll = nif.rootNode.add_collision(None, flags=orig.get("coll_flags", 129),
                                          collision_type=PynBufferTypes.bhkCollisionObjectBufType)
        body = type(orig["body"])()
        for f, _ in type(orig["body"])._fields_:
            setattr(body, f, getattr(orig["body"], f))
        body.bufType = PynBufferTypes.bhkRigidBodyBufType
        for k in range(4):
            body.translation[k] = 0.0
            body.rotation[k] = 0.0 if k < 3 else 1.0
        bd = coll.add_body(body)
        verts, planes = convex_box(allp.min(0), allp.max(0))
        cv = pynifly.bhkConvexVerticesShapeProps()
        cv.bhkMaterial = orig["material"]
        cv.bhkRadius = 0.01
        nif.add_shape(cv, parent=bd, vertices=verts, normals=planes)
    nif.save()
    chk = pynifly.NifFile(str(path))
    got = {s.name: (len(s.verts), len(s.tris)) for s in chk.shapes}
    for r in report:
        if got.get(r["shape"]) != (r["verts"], r["tris"]):
            raise SystemExit(f"{path}: {r['shape']} did not read back as written ({got.get(r['shape'])})")
    return report


def glow_texture():
    TEXD.mkdir(parents=True, exist_ok=True)
    if not (TEXD / "sword_glow_d.dds").exists():
        black = np.zeros((4, 4, 4), np.uint8)
        black[..., 3] = 255
        Image.fromarray(black, "RGBA").save(TEXD / "sword_glow_d.dds", pixel_format="DXT1")
        flat = np.zeros((4, 4, 4), np.uint8)
        flat[..., :3] = (128, 128, 255)
        Image.fromarray(flat, "RGBA").save(TEXD / "sword_glow_n.dds", pixel_format="DXT5")
    return {"d": "sword_glow_d.dds", "n": "sword_glow_n.dds"}


def write_obj(path: Path, shapes: list):
    """Preview: one OBJ per sword with a material per shape (textures as PNG next to it)."""
    path.parent.mkdir(parents=True, exist_ok=True)
    lines, mtl, base = [f"mtllib {path.stem}.mtl"], [], 1
    for node, part, tex, _, _, extra, *xf in shapes:
        pos, nrm, uv, tris = part.arrays()
        if xf and xf[0] is not None:
            t, R = xf[0]
            pos = pos @ np.asarray(R).T + np.asarray(t)
            nrm = nrm @ np.asarray(R).T
        name = part.name
        lines.append(f"o {name}\nusemtl {name}")
        lines += [f"v {p[0]:.5f} {p[1]:.5f} {p[2]:.5f}" for p in pos]
        lines += [f"vt {a:.5f} {1 - b:.5f}" for a, b in uv]
        lines += [f"vn {n[0]:.5f} {n[1]:.5f} {n[2]:.5f}" for n in nrm]
        lines += [f"f {a + base}/{a + base}/{a + base} {b + base}/{b + base}/{b + base} {c + base}/{c + base}/{c + base}"
                  for a, b, c in tris]
        base += len(pos)
        if "glow" in extra:
            mtl.append(f"newmtl {name}\nKd 0 0 0\nKe {extra['glow'][0]} {extra['glow'][1]} {extra['glow'][2]}\nd 0.25\n")
        else:
            mtl.append(f"newmtl {name}\nKd 1 1 1\nmap_Kd {tex['d'].replace('.dds', '.png')}\n"
                       + (f"d {extra['alpha']}\n" if "alpha" in extra else ""))
    path.write_text("\n".join(lines))
    path.with_suffix(".mtl").write_text("\n".join(mtl))


# ---------------------------------------------------------------- main

SWORDS = {"goddess": (GODDESS, build_goddess), "phantom": (PHANTOM, build_phantom)}


def relics_folder(arg):
    cfg = json.loads(CFG.read_text(encoding="utf-8")) if CFG.exists() else {}
    if not (arg or cfg.get("relics")):
        raise SystemExit("give --roh <the Relics of Hyrule mod folder> once (saved in ootr_paths.json as \"relics\")")
    p = Path(arg or cfg.get("relics"))
    if not (p / "meshes").is_dir():
        raise SystemExit(f"{p} has no meshes folder (give --roh)")
    return p, cfg


def _renamed(part: Part, name: str) -> Part:
    q = Part(name, part.mat)
    q.pos, q.nrm, q.uv, q.tris, q.n = part.pos, part.nrm, part.uv, part.tris, part.n
    return q


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--roh")
    ap.add_argument("--only")
    ap.add_argument("--preview", action="store_true")
    ap.add_argument("--deploy", action="store_true")
    a = ap.parse_args()
    roh, cfg = relics_folder(a.roh)
    written = []
    for key, (spec, build) in SWORDS.items():
        if a.only and a.only != key:
            continue
        built = build()
        scb = built["scb"]
        donor = read_original(roh / "meshes" / spec["donor"])
        for kind, rel in spec["outputs"]:
            src = roh / "meshes" / rel
            if not src.exists():
                print(f"  (not in this Relics of Hyrule: {rel})")
                continue
            orig = read_original(src)
            node_xf = None
            if kind in ("sword", "lesser"):        # the sword with its scabbard
                shapes = built[kind] + [scb]
            elif kind == "blade":                  # the loose blade, no scabbard
                shapes = built["blade"]
            elif kind == "sheath":                 # the off-hand sheath: the scabbard alone, under the original's node
                shapes = [("ScbLeft", _renamed(scb[1], "ScbLeft_" + key)) + scb[2:]]
            else:                                  # "static": the display piece, the scabbard where the original put it
                xf = orig["scb_xf"]
                if xf is not None:
                    node_xf = {"ScbStatic": ([xf.translation[k] for k in range(3)],
                                             [[xf.rotation[r][c] for c in range(3)] for r in range(3)])}
                shapes = built["sword"] + [("ScbStatic" if node_xf else None, _renamed(scb[1], "Scb")) + scb[2:]]
            rep = write_nif(OUT / "meshes" / rel, orig, shapes, donor, node_xf)
            written.append(rel)
            print(f"{kind:6s} {rel}: {sum(r['verts'] for r in rep)} verts, {sum(r['tris'] for r in rep)} tris")
        if a.preview:
            write_obj(PREVIEW / key / f"{key}.obj", built["sword"] + [scb])
            if "lesser" in built:
                write_obj(PREVIEW / key / f"{key}_lesser.obj", built["lesser"] + [scb])
            for f in PREVIEW.glob(f"{key}*.png"):
                shutil.copyfile(f, PREVIEW / key / f.name)
    if a.deploy:
        if not cfg.get("relics_models_mod"):
            raise SystemExit("set \"relics_models_mod\" in ootr_paths.json to your OoTBridge Relics Models mod folder")
        mod = Path(cfg["relics_models_mod"])
        if not mod.is_dir():
            raise SystemExit(f"{mod} not found")
        keys = [k for k in SWORDS if not a.only or a.only == k]
        for rel in written:
            dst = mod / "meshes" / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(OUT / "meshes" / rel, dst)
        for f in TEXD.glob("*.dds"):
            if any(f.name.startswith(k) for k in keys) or f.name.startswith("sword_glow"):
                dst = mod / "textures" / "oot" / "relics" / f.name
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(f, dst)
        print(f"deployed {len(written)} NIFs + textures to {mod}")


if __name__ == "__main__":
    main()
