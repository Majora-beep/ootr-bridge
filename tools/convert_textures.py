"""Convert the remake's PBR textures for one Link model into Skyrim diffuse/normal DDS pairs.

usage: python -I convert_textures.py <exported model dir> <out textures dir> [<matdump.txt>]

With a MatDump.exe listing of the model's bfres (third argument; the Zora / Goron tunics, Armor_Adult_*), the materials
and their textures come from it (sampler _a0 albedo, _n0 normal, _rgh0 roughness, _ao0 AO, _mt0 metalness; alpha-tested
materials cut out), for the materials the model's .dae uses, instead of the tables below.

Per material:
  <mat>_d.dds  albedo with ambient occlusion baked in; alpha kept for cut-out materials (DXT5), else DXT1
  <mat>_n.dds  normal map with blue rebuilt from the two-channel source; alpha = specular (DXT5)
Specular is deliberately low (matte cloth, leather and skin); only metal parts get some sheen.
Writes materials.json describing each material for the Blender/NIF step.

Look "hard" (the default since 2026-12-01, approved from renders; OOTR_LINK_LOOK=cloth = the old numbers; the user asked
for the tools' material fixes on Link and his outfits): the outfit's materials (not skin, face, hair, eyes, brows, lashes, teeth, feather) get the tools' recipe
(tools/export_item_nifs.py look="hard"): specular from the remake's roughness on a steeper curve (cloth stays matte,
leather gets a sheen), and a <mat>_m.dds env mask - a Community Shaders complex material (R env, G glossiness scale,
B metalness 0.8 x the remake's Mtl, A 0) - with "env_mask" / "gloss" in materials.json for the NIF step.
"""
import os
import json
import re
import sys
from pathlib import Path
import numpy as np
from PIL import Image

src, out = Path(sys.argv[1]), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)

# Link material -> texture prefix, plus options.
MATERIALS = {
    'Mt_Angin':               dict(alb='Angin_Tile_A_Alb', ao='Mt_Angin_Player_Adult_AO', nrm='Mt_Angin_Player_Adult_Nrm', rgh='Angin_Tile_A_Rgh'),
    'Mt_Angin_Acs':           dict(prefix='Mt_Angin_Acs_Player_Adult'),
    'Mt_Angin_Acs_AlphaMask': dict(prefix='Mt_Angin_Acs_Player_Adult', cutout=True),
    'Mt_Boots':               dict(prefix='Mt_Boots_Player_Adult', mtl=True),
    'Mt_Boots_Far':           dict(prefix='Mt_Boots_Player_Adult', mtl=True),
    'Mt_Boots_Far_AlphaMask': dict(prefix='Mt_Boots_Player_Adult', mtl=True, cutout=True),
    'Mt_Boots_Metal':         dict(prefix='Mt_Boots_Player_Adult', mtl=True),
    'Mt_Eye_Inner':           dict(alb='Eye_Inner_Sclera_CmnTex_Chara_Eye_Alb', nrm='Eye_Inner_Flatten_CmnTex_Chara_Eye_Nrm'),
    'Mt_Eyebrow':             dict(prefix='Eyebrow_CmnTex_Chara', cutout=True, tint='hair'),
    'Mt_Eyelashes':           dict(prefix='Eyelash_CmnTex_Chara', cutout=True, tint='hair', shade=0.85),  # grey source; remake tints it
    'Mt_Face':                dict(prefix='Mt_Face_Player_Adult', skin=True),
    'Mt_Face_SoftEdge':       dict(prefix='Mt_Face_Player_Adult', skin=True),
    'Mt_Feather':             dict(prefix='Mt_Feather_Player_Adult', cutout=True),
    'Mt_Glove':               dict(prefix='Mt_Glove_Player_Adult', mtl=True),
    'Mt_Glove_Metal':         dict(prefix='Mt_Glove_Player_Adult', mtl=True),
    'Mt_Hairs':               dict(alb='Mt_Hairs_Player_Adult_Alb', nrm='Mt_Hairs_Player_Adult_Nrm', rgh='Mt_Hairs_Player_Adult_Rgh', cutout=True),
    'Mt_Hand':                dict(prefix='Mt_Hand_Player_Adult', skin=True),
    'Mt_Inner':               dict(prefix='Mt_Inner_Player_Adult'),
    'Mt_Leater_Upper':        dict(prefix='Mt_Leater_Upper_Player_Adult', mtl=True),
    'Mt_Leather_Upper_Metal': dict(prefix='Mt_Leater_Upper_Player_Adult', mtl=True),
    'Mt_Teeth':               dict(prefix='Teeth_CmnTex_Chara_Teeth'),
    'Mt_Vest':                dict(prefix='Mt_Vest_Player_Adult'),
}
SKIP = {'Mt_Eye_Outer', 'Mt_Eyeshadow'}   # cornea and eyeshadow overlay: handled with the head later

# Child Link (2026-11-25: the user's "1998 - Link" Longshot mod, exported/Player_Child_1998.Player_Child; cloth tiles
# from the "Link Overhaul_Clothing Retexture" mod as OoT shows them). Picked when the source folder is a child export.
CHILD_MATERIALS = {
    'Mt_Cloth':                 dict(alb='Angin_Tile_A_Alb', ao='Mt_Cloth_Player_Child_AO', nrm='Mt_Cloth_Player_Child_Nrm', rgh='Angin_Tile_A_Rgh'),
    'Mt_Cloth_Pants':           dict(alb='Angin_Tile_A_Dark_Alb', ao='Mt_Cloth_Player_Child_AO', nrm='Mt_Cloth_Player_Child_Nrm', rgh='Angin_Tile_A_Rgh'),
    'Mt_Cloth_Parts':           dict(prefix='Mt_Cloth_Parts_Player_Child'),
    'Mt_Cloth_Parts_AlphaMask': dict(prefix='Mt_Cloth_Parts_Player_Child', cutout=True),
    'Mt_Band':                  dict(prefix='Mt_Vest_Player_Child'),
    'Mt_Vest':                  dict(prefix='Mt_Vest_Player_Child'),
    'Mt_Eye_Inner':             dict(alb='Eye_Inner_Sclera_CmnTex_Chara_Eye_Alb', nrm='Eye_Inner_Flatten_CmnTex_Chara_Eye_Nrm'),
    'Mt_Eyebrow':               dict(prefix='Eyebrow_CmnTex_Chara', cutout=True, tint='hair'),
    'Mt_Eyelashes_01':          dict(prefix='Player_Child_Eyelashes_01', cutout=True),
    'Mt_Eyelashes_02':          dict(alb='Player_Child_Eyelashes_02_Alb', nrm='Player_Child_Eyelashes_01_Nrm', cutout=True),
    'Mt_Eyelashes_03':          dict(alb='Player_Child_Eyelashes_02_Alb', nrm='Player_Child_Eyelashes_01_Nrm', cutout=True),
    'Mt_Face':                  dict(prefix='Player_Child_Face', skin=True),
    'Mt_Face_Eyelid':           dict(prefix='Player_Child_Face', skin=True),
    'Mt_Skin':                  dict(prefix='Player_Child_Skin', skin=True),
    'Mt_Feather':               dict(prefix='Mt_Feather_Player_Child', cutout=True),
    'Mt_Fur_Boots':             dict(prefix='Mt_Leather_Player_Child', mtl=True),
    'Mt_Fur_Boots_AlphaMask':   dict(prefix='Mt_Leather_Player_Child', mtl=True, cutout=True),
    'Mt_Leather':               dict(prefix='Mt_Leather_Player_Child', mtl=True),
    'Mt_Metal':                 dict(prefix='Mt_Leather_Player_Child', mtl=True),
    'Mt_ShoulderBelt':          dict(prefix='Mt_Leather_Player_Child', mtl=True),
    'Mt_PantsParts':            dict(prefix='Mt_PantsParts_Player_Child'),
    'Mt_Teeth':                 dict(prefix='Teeth_Child_CmnTex_Chara_Teeth'),
    # no albedo: the remake colours child hair from the Gn0 ramp in its shader; Gn3 is the hair cards' cut-out
    # (2026-11-28: run tools/make_child_hair.py afterwards - it replaces this flat-colour Mt_Hairs with drawn strands)
    'Mt_Hairs':                 dict(alb='Player_Child_Hairs_Gn3', nrm='Player_Child_Hairs_Nrm', cutout=True, tint='ramp'),
}
CHILD = 'Player_Child' in src.name
if CHILD:
    MATERIALS = CHILD_MATERIALS
    SKIP = {'Mt_Eye_Outer', 'Mt_EyeShadow_test'}


def armor_materials(matdump: Path, dae: Path) -> dict:
    """MatDump listing -> {material: {alb, nrm, rgh, ao, mtl_tex, cutout, mtl}} for the materials the .dae uses."""
    used = set(re.findall(r'material="(Mt_\w+)"', dae.read_text(errors="replace"))) if dae.exists() else None
    mats, cur = {}, None
    keys = {'_a0': 'alb', '_n0': 'nrm', '_rgh0': 'rgh', '_ao0': 'ao', '_mt0': 'mtl_tex'}
    for line in matdump.read_text(encoding='utf-8', errors='replace').splitlines():
        m = re.match(r'== (\S+)', line)
        if m:
            cur = mats.setdefault(m.group(1), {})
            continue
        m = re.match(r'\s+tex\[\d+\] (\S+)\s+sampler (\S+)', line)
        if m and cur is not None and m.group(2) in keys:
            cur[keys[m.group(2)]] = m.group(1)
        if cur is not None and 'ns_enable_alpha = True' in line:
            cur['cutout'] = True
    out = {}
    for k, o in mats.items():
        if 'alb' not in o or (used is not None and k not in used):
            continue
        o['mtl'] = 'mtl_tex' in o
        out[k] = o
    return out


if len(sys.argv) > 3:
    MATERIALS = armor_materials(Path(sys.argv[3]), src / f"{src.name.split('.', 1)[-1]}.dae")
    SKIP = set()
    print(f"materials from {sys.argv[3]}: {', '.join(sorted(MATERIALS))}")
AO_STRENGTH = 0.7
SPEC_CLOTH = 0.12    # max specular for non-metal surfaces (low = matte)
SPEC_METAL = 0.55
LOOK = os.environ.get("OOTR_LINK_LOOK", "strong")   # "strong" approved 2026-12-01; "hard" / "cloth" = the earlier looks
# look "hard" (see the module notes): the tools' numbers, with a steeper dielectric curve (smooth ** 2.5) so Link's
# rough cloth (smoothness ~0.25-0.4) stays matte while leather and fittings (0.5-0.6) pick up a sheen
SPEC_HARD, SPEC_HARD_METAL = 0.85, 1.0
ENV_HARD, ENV_HARD_METAL = 0.45, 0.95
GLOSS_MIN, GLOSS_MAX = 15.0, 140.0
METAL_MAX = 0.8
NOT_HARD = ('Eye', 'Eyebrow', 'Eyelash', 'Hairs', 'Teeth', 'Feather')   # material name parts kept as they are
# look "strong" (the default since the user's OK, 2026-12-01: "yes render stronger but dont apply until i OK it",
# then "Yes, apply it"): the same, pushed - surfaces read
# a quarter of the way smoother than the remake's roughness says, a gentler dielectric curve, stronger reflections
# env for leather and cloth kept at the deployed look's 0.45 x smooth^2.5 (0.8 x smooth^1.6 washed the leather's colour out:
# user, 2026-12-01 "the leather on adult links outfit is loosing its color a little bit"); its highlight stays stronger
STRONG = dict(smooth_lift=0.25, dielectric_pow=1.6, env=0.45, env_pow=2.5, env_metal=1.0) if LOOK == 'strong' else None
# woven cloth that tools/bake_cloth_tile.py bakes afterwards (the tile on UV1): matte, and its textures are not ours
TILE_BAKED = {('adult', 'Mt_Angin'), ('child', 'Mt_Cloth'), ('child', 'Mt_Cloth_Pants')}


def load(name, size=None, gray=False):
    p = src / f'{name}.png'
    if not p.exists():
        return None
    im = Image.open(p).convert('RGBA')
    if size and im.size != size:
        im = im.resize(size, Image.LANCZOS)
    a = np.asarray(im).astype(np.float32) / 255
    return a[..., 0] if gray else a


def save_dds(arr, path, alpha):
    im = Image.fromarray((np.clip(arr, 0, 1) * 255 + 0.5).astype(np.uint8), 'RGBA')
    w, h = im.size
    if w % 4 or h % 4:
        im = im.resize(((w + 3) // 4 * 4, (h + 3) // 4 * 4), Image.LANCZOS)
    im.save(path, pixel_format='DXT5' if alpha else 'DXT1')


IRIS_SCALE = 0.55    # the remake shrinks the iris in its shader; at 1.0 it fills the whole eye opening
IRIS_RADIUS = 0.34 * IRIS_SCALE

def place_iris(img, size):
    """Resample a square iris image onto the eye's UV square, centred, spanning +-IRIS_RADIUS."""
    h, w = size[1], size[0]
    v, u = np.mgrid[0:h, 0:w]
    iu = ((u + 0.5) / w - 0.5) / (2 * IRIS_RADIUS) + 0.5
    iv = ((v + 0.5) / h - 0.5) / (2 * IRIS_RADIUS) + 0.5
    ih, iw = img.shape[:2]
    x = np.clip((iu * iw).astype(int), 0, iw - 1); y = np.clip((iv * ih).astype(int), 0, ih - 1)
    out = img[y, x]
    inside = ((iu >= 0) & (iu <= 1) & (iv >= 0) & (iv <= 1))[..., None]
    return out * inside, inside[..., 0]


def eye_textures():
    """Sclera + iris composited through the remake's soft iris mask; iris normal placed the same way."""
    sclera = load('Eye_Inner_Sclera_CmnTex_Chara_Eye_Alb')
    size = (sclera.shape[1], sclera.shape[0])
    mask_full = load('Eye_Inner_Mask_CmnTex_Chara_Eye_Gn3')
    # shrink the mask by the same factor around the centre: sample it as a square spanning +-0.5/IRIS_SCALE
    h, w = size[1], size[0]
    v, u = np.mgrid[0:h, 0:w]
    mu = ((u + 0.5) / w - 0.5) / IRIS_SCALE + 0.5; mv = ((v + 0.5) / h - 0.5) / IRIS_SCALE + 0.5
    mh, mw = mask_full.shape[:2]
    inside_m = (mu >= 0) & (mu <= 1) & (mv >= 0) & (mv <= 1)
    mask = mask_full[np.clip((mv * mh).astype(int), 0, mh - 1), np.clip((mu * mw).astype(int), 0, mw - 1), 0] * inside_m
    iris, _ = place_iris(load('Eye_Inner_Iris_CmnTex_Chara_Eye_Alb'), size)
    rgb = sclera[..., :3] * (1 - mask[..., None]) + iris[..., :3] * mask[..., None]
    d = np.dstack([rgb, np.ones(size[::-1], np.float32)])
    nrm_iris, inside = place_iris(load('Eye_Inner_Iris_CmnTex_Chara_Eye_Nrm'), size)
    flat = np.zeros_like(nrm_iris); flat[..., :2] = 0.5
    nrm = np.where(inside[..., None], nrm_iris, flat)
    nrm = nrm * mask[..., None] + flat * (1 - mask[..., None])
    return d, nrm


def hair_tint():
    """Average colour of the hair albedo where it's opaque, used to tint the greyscale eyebrows."""
    if CHILD:  # the golden middle of child Link's hair ramp (Gn0: pale tip -> golden -> orange root)
        ramp = load('Player_Child_Hairs_Gn0')
        w = ramp.shape[1]
        return ramp[:, int(w * 0.45):int(w * 0.85), :3].reshape(-1, 3).mean(0)
    hair = load('Mt_Hairs_Player_Adult_Alb')
    a = hair[..., 3] > 0.5
    return hair[..., :3][a].mean(0)


report = {}
for mat, o in MATERIALS.items():
    pre = o.get('prefix')
    alb_n = o.get('alb') or f'{pre}_Alb'
    alb = load(alb_n)
    if alb is None:
        print('no albedo for', mat, alb_n); continue
    size = (alb.shape[1], alb.shape[0])
    ao = load(o.get('ao') or f'{pre}_AO', size, gray=True) if (o.get('ao') or pre) else None
    rgb = alb[..., :3]
    eye_nrm = None
    if mat == 'Mt_Eye_Inner':
        d_eye, eye_nrm = eye_textures(); rgb = d_eye[..., :3]; size = (rgb.shape[1], rgb.shape[0]); ao = None
    if o.get('tint') == 'ramp':  # cut-out mask only: hair colour with a little light/dark from the mask's own edge
        cut = alb[..., 3]
        alb = alb.copy()
        alb[..., 3] = cut
        rgb = np.broadcast_to(hair_tint() * 0.85, alb[..., :3].shape).copy()
    if o.get('tint') == 'hair':
        grey = rgb.mean(-1, keepdims=True)
        rgb = np.clip(grey / max(float(grey[alb[..., 3] > 0.5].mean()), 1e-3), 0, 2) * hair_tint() * 0.9 * o.get('shade', 1.0)
    if ao is not None:
        rgb = rgb * (1 - AO_STRENGTH + AO_STRENGTH * ao)[..., None]
    alpha = alb[..., 3] if o.get('cutout') else np.ones(size[::-1], np.float32)
    d = np.dstack([rgb, alpha])
    save_dds(d, out / f'{mat}_d.dds', alpha=bool(o.get('cutout')))

    nrm_n = o.get('nrm') or f'{pre}_Nrm'
    nrm = eye_nrm if eye_nrm is not None else load(nrm_n)
    if nrm is None:
        nrm = np.zeros((4, 4, 4), np.float32); nrm[..., :2] = 0.5
    nsize = (nrm.shape[1], nrm.shape[0])
    x = nrm[..., 0] * 2 - 1
    y = nrm[..., 1] * 2 - 1
    z = np.sqrt(np.clip(1 - x * x - y * y, 0, 1))
    rgh = load(o.get('rgh') or f'{pre}_Rgh', nsize, gray=True) if (o.get('rgh') or pre) else None
    smooth = (1 - rgh) if rgh is not None else np.full(nsize[::-1], 0.3, np.float32)
    mtl = None
    if o.get('mtl'):
        mtl = load(o.get('mtl_tex') or f'{pre}_Mtl', nsize, gray=True)
    hard = (LOOK in ('hard', 'strong') and not o.get('skin') and not any(k in mat for k in NOT_HARD)
            and (out.name, mat) not in TILE_BAKED)
    extra = {}
    if hard:
        mt = mtl if mtl is not None else np.zeros_like(smooth)
        dpow, env_d, env_m = 2.5, ENV_HARD, ENV_HARD_METAL
        if STRONG:
            smooth = smooth + (1 - smooth) * STRONG['smooth_lift']
            dpow, env_d, env_m = STRONG['dielectric_pow'], STRONG['env'], STRONG['env_metal']
        spec = SPEC_HARD * smooth ** dpow * (1 - mt) + SPEC_HARD_METAL * smooth * mt
        g = GLOSS_MIN + (GLOSS_MAX - GLOSS_MIN) * smooth ** 2
        gloss = float(np.percentile(g, 90))
        epow = STRONG['env_pow'] if STRONG else dpow
        env = env_d * smooth ** epow * (1 - mt) + env_m * (0.25 + 0.75 * smooth) * mt
        gscale = np.clip(g / gloss, 8 / 255, 1)
        save_dds(np.dstack([env, gscale, METAL_MAX * mt, np.zeros_like(env)]), out / f'{mat}_m.dds', alpha=True)
        extra = dict(env_mask=f'{mat}_m.dds', gloss=round(gloss, 1))
    else:
        spec = SPEC_CLOTH * smooth ** 2
        if mtl is not None:
            spec = spec * (1 - mtl) + SPEC_METAL * smooth * mtl
    n = np.dstack([(x + 1) / 2, (y + 1) / 2, (z + 1) / 2, spec])
    save_dds(n, out / f'{mat}_n.dds', alpha=True)
    report[mat] = dict(diffuse=f'{mat}_d.dds', normal=f'{mat}_n.dds', cutout=bool(o.get('cutout')),
                       skin=bool(o.get('skin')), metal=bool(o.get('mtl')), **extra)
    print(f'{mat}: {size[0]}x{size[1]} diffuse, {nsize[0]}x{nsize[1]} normal')

json.dump({'materials': report, 'skip': sorted(SKIP)}, open(out / 'materials.json', 'w'), indent=1)
