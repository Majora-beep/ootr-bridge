"""Bake the remake's tiled cloth weave into Link's tunic textures (Skyrim has one UV set per shape).

The remake's Mt_Angin (adult tunic + cap) and Mt_Cloth / Mt_Cloth_Pants (child) sample the woven tile Angin_Tile_A_*
(albedo, normal, roughness, AO) on UV set 1 through ns_tex_mtx0 (adult scale 9 x 10, child 7 x 7; tools/bfres2dae
MatDump), and the garment's own AO and normal (folds) on UV set 0. tools/convert_textures.py stretched the tile once
over UV0 and left its normal out, so the weave vanished (user, 2026-11-29: "the actual tunic texture of links tunic is
completely flat"). Here, per texel of the garment's UV0 layout: the UV1 point under it (rasterised triangles), the tile
sampled there at the material's tiling (child: garment on UV0, tile on UV1; the adult Simple Tunic's UV0 is collapsed,
so its garment and tile both use UV1 - stock adult UV0 == UV1), and
  diffuse = tile albedo * garment AO (0.7 strength, as convert_textures) * tile AO (0.5 strength, mean kept)
  normal  = garment normal + tile normal turned from UV1's tangent frame into UV0's (per-triangle polar part of
            d uv0 / d uv1), "UDN" blend; alpha = specular from the tile roughness (convert_textures' cloth numbers)
Texels outside the garment keep the plain (stretched) conversion; 8 px gutter. Written as DXT1 / DXT5 DDS with a full
mip chain (a weave this fine shimmers without mipmaps).

    python -I tools/bake_cloth_tile.py --dae <export.dae> --geom <geometry name>[,...] --src <PNG dir> \
        --garment Mt_Angin_Player_Adult --scale 9 10 --out <textures dir> --mat Mt_Angin [--alb Angin_Tile_A_Alb]
        [--garment-uv 0] [--tile-uv 1]
"""
from __future__ import annotations

import argparse
import io
import struct
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
from PIL import Image

NS = {"c": "http://www.collada.org/2005/11/COLLADASchema"}
AO_STRENGTH = 0.7      # tools/convert_textures.py
TILE_AO_STRENGTH = 0.5
SPEC_CLOTH = 0.12      # tools/convert_textures.py
GARMENT_UV, TILE_UV = 0, 1  # --garment-uv / --tile-uv


def load(src: Path, name: str, size=None) -> np.ndarray:
    im = Image.open(src / f"{name}.png").convert("RGBA")
    if size and im.size != size:
        im = im.resize(size, Image.LANCZOS)
    return np.asarray(im).astype(np.float32) / 255.0


def read_geoms(dae: Path, names: list[str]):
    root = ET.parse(dae).getroot()
    out = []
    for g in root.findall(".//c:library_geometries/c:geometry", NS):
        if g.get("name") not in names:
            continue
        mesh = g.find("c:mesh", NS)
        src = {s.get("id"): np.array(s.find("c:float_array", NS).text.split(), np.float64) for s in mesh.findall("c:source", NS)}
        tris = mesh.find("c:triangles", NS)
        uv = {}
        stride = 0
        for i in tris.findall("c:input", NS):
            stride = max(stride, int(i.get("offset")) + 1)
            if i.get("semantic") == "TEXCOORD":
                t_ = src[i.get("source")[1:]].reshape(-1, 2).copy()
                t_[:, 1] = 1.0 - t_[:, 1]  # Collada V points up; images (and the NIF, export_oot_skeleton_nif) V down
                uv[int(i.get("set") or 0)] = t_
        p = np.array(tris.find("c:p", NS).text.split(), np.int64).reshape(-1, stride)[:, 0].reshape(-1, 3)
        pos = src[mesh.find("c:vertices/c:input[@semantic='POSITION']", NS).get("source")[1:]].reshape(-1, 3)
        uv["pos"] = pos
        out.append((uv, p))
        print(f"  {g.get('name')}: {len(p)} triangles")
    if len(out) != len(names):
        raise SystemExit(f"geometries not all found in {dae}: {names}")
    return out


def sample(tx: np.ndarray, u: np.ndarray, v: np.ndarray) -> np.ndarray:
    """bilinear, wrapping, V down the image"""
    th, tw = tx.shape[:2]
    x = np.mod(u, 1) * tw - 0.5
    y = np.mod(v, 1) * th - 0.5
    x0 = np.floor(x).astype(int)
    y0 = np.floor(y).astype(int)
    fx = (x - x0)[..., None]
    fy = (y - y0)[..., None]
    x0 %= tw
    y0 %= th
    x1 = (x0 + 1) % tw
    y1 = (y0 + 1) % th
    return (tx[y0, x0] * (1 - fx) * (1 - fy) + tx[y0, x1] * fx * (1 - fy) + tx[y1, x0] * (1 - fx) * fy
            + tx[y1, x1] * fx * fy)


def polar2(J: np.ndarray) -> np.ndarray:
    U, _, Vt = np.linalg.svd(J)
    return U @ Vt  # rotation, or a reflection where the UV1 island is mirrored against UV0


def bake(geoms, N: int, tile_alb, tile_nrm, tile_rgh, tile_ao, scale):
    """per texel of an N x N UV0 image: covered mask, tile albedo / AO / roughness and the tile normal's xy in UV0's
    tangent frame"""
    cov = np.zeros((N, N), bool)
    alb = np.zeros((N, N, 3), np.float32)
    tao = np.ones((N, N), np.float32)
    rgh = np.zeros((N, N), np.float32)
    txy = np.zeros((N, N, 2), np.float32)
    xyz = np.zeros((N, N, 3), np.float32)  # bind position (metres) under each texel
    sx, sy = scale
    for uvs, tris in geoms:
        uv0, uv1, P = uvs[GARMENT_UV], uvs[TILE_UV], uvs["pos"]
        for t in tris:
            a0, b0, c0 = uv0[t] * N  # pixel space (x = u*N, y = v*N)
            a1, b1, c1 = uv1[t]
            x0, x1 = int(max(0, np.floor(min(a0[0], b0[0], c0[0])))), int(min(N - 1, np.ceil(max(a0[0], b0[0], c0[0]))))
            y0, y1 = int(max(0, np.floor(min(a0[1], b0[1], c0[1])))), int(min(N - 1, np.ceil(max(a0[1], b0[1], c0[1]))))
            if x1 < x0 or y1 < y0:
                continue
            d = (b0[1] - c0[1]) * (a0[0] - c0[0]) + (c0[0] - b0[0]) * (a0[1] - c0[1])
            if abs(d) < 1e-9:
                continue
            X, Y = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
            l1 = ((b0[1] - c0[1]) * (X - c0[0]) + (c0[0] - b0[0]) * (Y - c0[1])) / d
            l2 = ((c0[1] - a0[1]) * (X - c0[0]) + (a0[0] - c0[0]) * (Y - c0[1])) / d
            l3 = 1 - l1 - l2
            eps = -0.5 / max(1.0, abs(d) ** 0.5)  # a hair of overlap so neighbouring triangles leave no cracks
            m = (l1 >= eps) & (l2 >= eps) & (l3 >= eps)
            if not m.any():
                continue
            u1 = (l1 * a1[0] + l2 * b1[0] + l3 * c1[0])[m] * sx
            v1 = (l1 * a1[1] + l2 * b1[1] + l3 * c1[1])[m] * sy
            ys, xs = np.nonzero(m)
            ys += y0
            xs += x0
            cov[ys, xs] = True
            pa, pb, pc = P[t]
            xyz[ys, xs] = l1[m][:, None] * pa + l2[m][:, None] * pb + l3[m][:, None] * pc
            alb[ys, xs] = sample(tile_alb, u1, v1)[:, :3]
            tao[ys, xs] = sample(tile_ao, u1, v1)[:, 0]
            rgh[ys, xs] = sample(tile_rgh, u1, v1)[:, 0]
            n = sample(tile_nrm, u1, v1)[:, :2] * 2 - 1
            # tile tangent frame (UV1, scaled) -> garment tangent frame (UV0): J = d uv0 / d uv1
            D1 = np.array([[b1[0] - a1[0], c1[0] - a1[0]], [b1[1] - a1[1], c1[1] - a1[1]]]) * np.array([[sx], [sy]])
            D0 = np.array([[b0[0] - a0[0], c0[0] - a0[0]], [b0[1] - a0[1], c0[1] - a0[1]]]) / N
            if abs(np.linalg.det(D1)) < 1e-12:
                continue
            R = polar2(D0 @ np.linalg.inv(D1))
            txy[ys, xs] = n @ R.T
    return cov, alb, tao, rgh, txy, xyz


def dilate(cov: np.ndarray, arrays: list[np.ndarray], px: int) -> np.ndarray:
    """grow the covered area by px pixels, copying the nearest covered neighbour's values (UV gutter)"""
    cov = cov.copy()
    for _ in range(px):
        grow = np.zeros_like(cov)
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            sh = np.roll(np.roll(cov, dy, 0), dx, 1)
            new = sh & ~cov & ~grow
            if new.any():
                for a in arrays:
                    a[new] = np.roll(np.roll(a, dy, 0), dx, 1)[new]
                grow |= new
        cov |= grow
    return cov


def dds_with_mips(rgba: np.ndarray, path: Path, fmt: str) -> None:
    """DXT1 / DXT5 DDS with a mip chain down to 4 x 4 (each level compressed by Pillow, headers merged)"""
    im = Image.fromarray((np.clip(rgba, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")
    levels = []
    while True:
        buf = io.BytesIO()
        im.save(buf, format="DDS", pixel_format=fmt)
        levels.append(buf.getvalue())
        if min(im.size) <= 4:
            break
        # colour and alpha resized apart: Pillow's RGBA resize premultiplies by alpha, and the normal map's alpha is
        # its specular (near 0), so the mips blew up into white / magenta noise (in game: bands, sparkles)
        size = (max(4, im.width // 2), max(4, im.height // 2))
        rgb, alpha = im.convert("RGB").resize(size, Image.BOX), im.getchannel("A").resize(size, Image.BOX)
        im = Image.merge("RGBA", (*rgb.split(), alpha))
    head = bytearray(levels[0][:128])
    if head[:4] != b"DDS " or head[84:88] != fmt.encode():
        raise SystemExit("unexpected DDS header from Pillow")
    flags = struct.unpack_from("<I", head, 8)[0] | 0x20000          # DDSD_MIPMAPCOUNT
    struct.pack_into("<I", head, 8, flags)
    struct.pack_into("<I", head, 28, len(levels))                  # mip count
    struct.pack_into("<I", head, 108, 0x1000 | 0x8 | 0x400000)     # TEXTURE | COMPLEX | MIPMAP
    path.write_bytes(bytes(head) + b"".join(l[128:] for l in levels))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dae", type=Path, required=True)
    ap.add_argument("--geom", required=True, help="geometry name(s) in the DAE, comma separated")
    ap.add_argument("--src", type=Path, required=True, help="PNG folder: tile + garment textures")
    ap.add_argument("--garment", required=True, help="garment texture prefix (its _AO and _Nrm), e.g. Mt_Angin_Player_Adult")
    ap.add_argument("--tile", default="Angin_Tile_A")
    ap.add_argument("--alb", help="tile albedo name (default <tile>_Alb; the child's pants use Angin_Tile_A_Dark_Alb)")
    ap.add_argument("--scale", type=float, nargs=2, required=True)
    ap.add_argument("--size", type=int, default=4096)
    ap.add_argument("--garment-uv", type=int, default=0, help="UV set of the garment AO / normal (= the NIF's UVs)")
    ap.add_argument("--tile-uv", type=int, default=1, help="UV set the tile is repeated on")
    ap.add_argument("--ao-fill", type=float, nargs=5, metavar=("X0", "X1", "Y0", "Y1", "AO"),
                    help="raise the garment AO to at least AO and flatten the garment normal inside this bind-pose box (metres)")
    ap.add_argument("--smooth-above", type=float, nargs=2, metavar=("Y", "SIGMA"),
                    help="low-pass the garment AO / normal above bind height Y (metres), SIGMA in pixels at 512")
    ap.add_argument("--cap-ao-floor", type=float, default=0.0, help="with --smooth-above: lowest garment AO up there")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--mat", required=True, help="output names <mat>_d.dds / <mat>_n.dds")
    a = ap.parse_args()
    global GARMENT_UV, TILE_UV
    GARMENT_UV, TILE_UV = a.garment_uv, a.tile_uv
    N = a.size
    print(f"{a.mat}: {a.geom} at {a.scale[0]:g} x {a.scale[1]:g}, {N} px")
    geoms = read_geoms(a.dae, a.geom.split(","))
    tile_alb = load(a.src, a.alb or f"{a.tile}_Alb")
    tile_nrm = load(a.src, f"{a.tile}_Nrm")
    tile_rgh = load(a.src, f"{a.tile}_Rgh")
    tile_ao = load(a.src, f"{a.tile}_AO")
    cov, alb, tao, rgh, txy, xyz = bake(geoms, N, tile_alb, tile_nrm, tile_rgh, tile_ao, a.scale)
    print(f"  covered {cov.mean() * 100:.1f}% of the image")
    cov = dilate(cov, [alb, tao, rgh, txy, xyz], 8)
    g_ao = load(a.src, f"{a.garment}_AO", (N, N))[..., 0]
    if a.ao_fill:
        # the garment AO is replaced inside a box (bind metres, soft 5 cm edge) by an even value: the Simple Tunic's AO
        # still carries the removed vest's shadow over the torso (stock AO there is near black; the mod painted over
        # parts of it, leaving dark blocks)
        x0, x1, y0, y1, fill = a.ao_fill
        X, Y = xyz[..., 0], xyz[..., 1]
        dx = np.maximum(np.maximum(x0 - X, X - x1), 0)
        dy = np.maximum(np.maximum(y0 - Y, Y - y1), 0)
        w = np.clip(1 - np.hypot(dx, dy) / 0.05, 0, 1) * cov
        g_ao = g_ao * (1 - w) + np.maximum(g_ao, fill) * w
        fill_w = w
        print(f"  AO filled to >= {fill} in x {x0}..{x1}, y {y0}..{y1} m ({(w > 0.5).mean() * 100:.1f}% of the image)")
    g_n = load(a.src, f"{a.garment}_Nrm", (N, N))
    if a.smooth_above:
        # above this bind height (the cap): the garment AO and normal low-passed (blur weighted by coverage, so the
        # black gutter doesn't bleed in). The Simple Tunic dropped the cap's raised gold embroidery (Mt_Angin_Acs
        # geometry) but kept its imprint in the stock AO / normal: a ghost emblem of bumps and dark marks. Broad folds
        # survive the blur, the embroidery's thin relief doesn't.
        from PIL import ImageFilter
        y0, sig = a.smooth_above
        r = sig * N / 512.0
        def blur(ch):  # 0..1 float through an 8-bit Pillow blur (its GaussianBlur takes no float images)
            im = Image.fromarray((np.clip(ch, 0, 1) * 255 + 0.5).astype(np.uint8), "L")
            return np.asarray(im.filter(ImageFilter.GaussianBlur(r))).astype(np.float32) / 255
        cw = cov.astype(np.float32)
        den = np.maximum(blur(cw), 1e-4)
        w = np.clip((xyz[..., 1] - y0) / 0.05, 0, 1) * cov
        g_ao = g_ao * (1 - w) + np.maximum(blur(g_ao * cw) / den, a.cap_ao_floor) * w  # the emblem's dark AO marks
        g_n = g_n.copy()
        for c in (0, 1):
            g_n[..., c] = g_n[..., c] * (1 - w) + (blur(g_n[..., c] * cw) / den) * w
        print(f"  cap (y > {y0} m): AO / normal blurred, sigma {sig} px at 512 ({(w > 0.5).mean() * 100:.1f}% of the image)")
    # outside the garment: the plain conversion (stretched tile colour, flat tile normal)
    plain = np.asarray(Image.fromarray((tile_alb * 255).astype(np.uint8)).resize((N, N), Image.LANCZOS)).astype(np.float32) / 255
    alb = np.where(cov[..., None], alb, plain[..., :3])
    tao_m = float(tao[cov].mean()) if cov.any() else 1.0
    tao = np.where(cov, tao / max(tao_m, 1e-3), 1.0)  # mean 1: the weave's crevices, not a darker tunic
    rgb = alb * (1 - AO_STRENGTH + AO_STRENGTH * g_ao)[..., None] * (1 - TILE_AO_STRENGTH + TILE_AO_STRENGTH * tao)[..., None]
    dds_with_mips(np.dstack([rgb, np.ones((N, N), np.float32)]), a.out / f"{a.mat}_d.dds", "DXT1")
    gx, gy = g_n[..., 0] * 2 - 1, g_n[..., 1] * 2 - 1
    if a.ao_fill:
        # same box: the Simple Tunic ships the stock garment normal, whose torso/skirt area (hidden under the vest in
        # stock) doesn't fit the mod's UV1 there - its fold ridges showed as horizontal bands; only the weave stays
        gx, gy = gx * (1 - fill_w), gy * (1 - fill_w)
    gz = np.sqrt(np.clip(1 - gx * gx - gy * gy, 0, 1))
    tx = np.where(cov, txy[..., 0], 0.0)
    ty = np.where(cov, txy[..., 1], 0.0)
    n = np.dstack([gx + tx, gy + ty, gz])
    n /= np.linalg.norm(n, axis=2, keepdims=True) + 1e-9
    smooth = np.where(cov, 1 - rgh, 0.3)
    spec = SPEC_CLOTH * smooth ** 2
    dds_with_mips(np.dstack([(n + 1) / 2, spec]), a.out / f"{a.mat}_n.dds", "DXT5")
    print(f"  wrote {a.mat}_d.dds, {a.mat}_n.dds -> {a.out}")


if __name__ == "__main__":
    main()
