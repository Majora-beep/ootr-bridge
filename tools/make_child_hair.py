"""Child Link's hair textures for Skyrim, built from the remake's own adult hair strands.

The remake's child hair has no strand texture: its shader colours the hair cards from a ramp (Player_Child_Hairs_Gn0)
and Player_Child_Hairs_Gn3 is only a rounded card mask. A flat colour read as yellow plastic, and drawn noise strands
(round 13) read as chunky cards (user, 2026-11-28: "do it the same quality as you did with the adult link model").

So this lays the adult hair's real strands (Mt_Hairs_Player_Adult_Alb, the same texture the adult model uses) onto the
child's cards:
  - the child cards use 7 strips across U (0-0.165, 0.165-0.33, ... measured from linkchild_oot.nif), each running
    root (V 0) -> tip (V 1); the adult atlas's strips run root (top) -> tip (bottom) the same way.
  - each child strip gets both of the adult's dense strips (atlas columns 16-113 and 545-637) side by side, so the
    strands stay near the adult's width; the order alternates and every other card is mirrored.
  - colour: the adult strands' own colour, unchanged, so both ages have the same hair (user, 2026-11-28).
  - colour: the adult's, with its dark roots lifted to the strand's mid-to-tip brightness (child Link's roots show).
  - alpha: the strands' own cut-out, a little fuller along the lock (x1.15) so the child's fewer, wider cards don't go thin;
    the roots keep the strands' own wispy ends (a filled root showed as flat-cut blocks where cards poke out above the
    hat); colour bled into the cut-out so edges stay blond.
  - normal: the adult's converted hair normal (mod/textures/oot/link/adult/Mt_Hairs_n.dds), same strips, x mirrored
    with the colour.
  - eyebrows: the adult's converted Mt_Eyebrow_d/_n copied over (same source texture; the child's was ramp-tinted).
  - eyelashes: the child's Mt_Eyelashes_01/02/03_d recoloured to the brows' colour (they were neutral grey).
Run after convert_textures.py (it replaces the flat-colour child Mt_Hairs and the ramp-tinted brows it writes).

    python -I tools/make_child_hair.py [out_dir]     (default: mod/textures/oot/link/child)
"""
from __future__ import annotations

import shutil
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
ADULT_ALB = ROOT / "exported" / "Player_Adult.Player_Adult" / "Mt_Hairs_Player_Adult_Alb.png"
ADULT_NRM = ROOT / "mod" / "textures" / "oot" / "link" / "adult" / "Mt_Hairs_n.dds"
OUT = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "mod" / "textures" / "oot" / "link" / "child"
N = 1024
# child card strips across U (card U ranges clustered from linkchild_oot.nif's Hairs shape, 2026-11-28)
CHILD_STRIPS = [(0.0, 0.165), (0.165, 0.33), (0.33, 0.44), (0.44, 0.545), (0.545, 0.70), (0.70, 0.845), (0.845, 1.0)]
# the adult atlas's dense strips, in its 768-px frame: (col0, col1, row0, row1)
ADULT_STRIPS = [(16, 113, 39, 677), (545, 637, 26, 737)]
ADULT_SIZE = 768.0
PARTS = 3  # adult strip copies across one child card
ADULT_TEX = ROOT / "mod" / "textures" / "oot" / "link" / "adult"


def load(path: Path) -> np.ndarray:
    return np.asarray(Image.open(path).convert("RGBA"), np.float32) / 255.0


def sample(tx: np.ndarray, u: np.ndarray, v: np.ndarray) -> np.ndarray:
    """Bilinear at fractional (u, v) of the image (v down), clamped."""
    th, tw = tx.shape[:2]
    x = np.clip(u * tw - 0.5, 0, tw - 1.001)
    y = np.clip(v * th - 0.5, 0, th - 1.001)
    x0 = x.astype(int); y0 = y.astype(int); fx = (x - x0)[..., None]; fy = (y - y0)[..., None]
    return (tx[y0, x0] * (1 - fx) * (1 - fy) + tx[y0, x0 + 1] * fx * (1 - fy)
            + tx[y0 + 1, x0] * (1 - fx) * fy + tx[y0 + 1, x0 + 1] * fx * fy)


def save_dds(arr: np.ndarray, path: Path) -> None:
    Image.fromarray((np.clip(arr, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA").save(path, pixel_format="DXT5")


def bleed(rgb: np.ndarray, a: np.ndarray) -> np.ndarray:
    """Fill the cut-out texels with nearby strand colour (bilinear edges then stay blond, not black)."""
    out = rgb.copy()
    w = (a > 0.5).astype(np.float32)
    acc = rgb * w[..., None]
    def box(img: np.ndarray, r: int) -> np.ndarray:  # separable box blur, edges clamped
        for axis in (0, 1):
            p = np.pad(img, [(r + 1, r) if k == axis else (0, 0) for k in range(2)], mode="edge")
            c = np.cumsum(p, axis=axis)
            img = (np.take(c, range(2 * r + 1, c.shape[axis]), axis=axis)
                   - np.take(c, range(0, c.shape[axis] - 2 * r - 1), axis=axis)) / (2 * r + 1)
        return img

    for radius in (2, 6, 16, 48):
        blur = lambda img: box(img, radius)
        wb = blur(w)
        cb = np.dstack([blur(acc[..., k]) for k in range(3)])
        fill = (w < 0.5) & (wb > 1e-3)
        out[fill] = cb[fill] / wb[fill][:, None]
        w = np.maximum(w, (wb > 1e-3).astype(np.float32))
        acc = out * w[..., None]
    return out


def main() -> None:
    alb = load(ADULT_ALB)
    nrm = load(ADULT_NRM)
    v = (np.arange(N) + 0.5) / N
    u = (np.arange(N) + 0.5) / N
    V, U = np.meshgrid(v, u, indexing="ij")
    rgb = np.zeros((N, N, 3), np.float32)
    a = np.zeros((N, N), np.float32)
    n = np.zeros((N, N, 4), np.float32)
    # each adult strip's brightness root -> tip (opaque texels, per row), and the gain that lifts the darker rows to
    # its mid-to-tip level
    lum_all = alb[..., :3] @ np.array([0.299, 0.587, 0.114])
    prof_v, prof_gain = [], []
    for c0, c1, r0, r1 in ADULT_STRIPS:
        vs = np.linspace(0.0, 1.0, 41)
        lv = []
        for f in vs:
            r = min(int(r0 + f * (r1 - r0)), r1 - 4)
            a_ = alb[r - 4:r + 5, c0:c1, 3] > 0.5
            l_ = lum_all[r - 4:r + 5, c0:c1][a_]
            lv.append(float(l_.mean()) if l_.size else np.nan)
        lv = np.array(lv)
        lv = np.where(np.isnan(lv), np.nanmean(lv), lv)
        lv = np.convolve(np.r_[lv[0], lv[0], lv, lv[-1], lv[-1]], np.ones(5) / 5, "valid")
        target = float(np.mean(lv[(vs >= 0.4) & (vs <= 0.9)]))
        prof_v.append(vs)
        prof_gain.append(np.clip(target / np.maximum(lv, 1e-3), 1.0, 1.6))
    for i, (u0, u1) in enumerate(CHILD_STRIPS):
        # three dense adult strip copies side by side across each card (2026-11-28 "still seems a little thick": one
        # strip stretched over a child card drew every strand ~1.7x as wide as on adult Link; two were "almost perfect";
        # three "as thin as adult links"). The strips alternate and every other card is mirrored.
        mirror = (i // 2) % 2 == 1
        cols_all = (U >= u0) & (U < u1)
        s_all = (U[cols_all] - u0) / (u1 - u0)
        if mirror:
            s_all = 1.0 - s_all
        idx = np.flatnonzero(cols_all.ravel())
        for part in range(PARTS):
            k = (part + i) % 2  # which adult strip fills this part
            c0, c1, r0, r1 = ADULT_STRIPS[k]
            sel = (s_all >= part / PARTS) & (s_all < (part + 1) / PARTS) if part < PARTS - 1 else (s_all >= part / PARTS)
            if not sel.any():
                continue
            s = (s_all[sel] - part / PARTS) * PARTS
            if part % 2 == 1:
                s = 1.0 - s  # the middle copy mirrored, so the same strip doesn't repeat edge to edge
            cells = idx[sel]
            vv = V.ravel()[cells]
            su = (c0 + 1.5 + s * (c1 - c0 - 3.0)) / ADULT_SIZE  # 1.5 px inset: the strip's very edge is empty
            sv = (r0 + vv * (r1 - r0)) / ADULT_SIZE
            px = sample(alb, su, sv)
            # the adult's own hair colour (user, 2026-11-28: match adult Link), its dark roots lifted: the adult strips
            # run 0.35 -> 0.57 in brightness root to tip (his roots hide under his hair and hat), and child Link's cards
            # stand with their roots on top of his head ("dark in certain places near the top"). Each row is brightened
            # up to the strip's own mid-to-tip level (never darkened), so the strand detail and colour stay the adult's.
            gain = np.interp(vv, prof_v[k], prof_gain[k])
            rgb.reshape(-1, 3)[cells] = np.clip(px[:, :3] * gain[:, None], 0, 1)
            # the strands' own cut-out, as on adult Link (was x1.5, then x1.15 along the lock)
            fuller = 1.0
            a.reshape(-1)[cells] = np.clip(px[:, 3] * fuller, 0, 1)
            pn = sample(nrm, su, sv)
            if mirror != (part % 2 == 1):  # mirrored (the card or this copy): the normal's x mirrored with it
                pn[:, 0] = 1.0 - pn[:, 0]
            n.reshape(-1, 4)[cells] = pn
    rgb = bleed(np.clip(rgb, 0, 1), a)
    OUT.mkdir(parents=True, exist_ok=True)
    save_dds(np.dstack([rgb, a]), OUT / "Mt_Hairs_d.dds")
    save_dds(n, OUT / "Mt_Hairs_n.dds")
    print(f"wrote {OUT / 'Mt_Hairs_d.dds'} and Mt_Hairs_n.dds ({N}x{N}); alpha>0.5 on {(a > 0.5).mean():.0%}")
    # eyebrows: both ages use the same Eyebrow_CmnTex_Chara textures (identical files); convert_textures tints the
    # child's from the child ramp, so take the adult's converted ones and the brows match the hair too
    for f in ("Mt_Eyebrow_d.dds", "Mt_Eyebrow_n.dds"):
        shutil.copyfile(ADULT_TEX / f, OUT / f)
    print("copied the adult's Mt_Eyebrow_d/_n")
    # eyelashes in the hair's colour (user, 2026-11-28: "childs links eyelashes dont match his hair color"): the child's
    # lash textures are neutral grey (~0.36); their light/dark detail kept, coloured as the (adult) brows, a shade darker
    brow = load(ADULT_TEX / "Mt_Eyebrow_d.dds")
    tint = brow[..., :3][brow[..., 3] > 0.5].mean(0) * 0.85
    for k in ("01", "02", "03"):
        f = OUT / f"Mt_Eyelashes_{k}_d.dds"
        if not f.exists():
            continue
        lash = load(f)
        grey = lash[..., :3].mean(-1, keepdims=True)
        on = lash[..., 3] > 0.5
        ref = float(grey[on].mean()) if on.any() else 1.0
        lash[..., :3] = np.clip(grey / max(ref, 1e-3), 0, 2) * tint
        save_dds(lash, f)
    print(f"eyelashes tinted {tuple(round(float(x), 3) for x in tint)}")


if __name__ == "__main__":
    main()
