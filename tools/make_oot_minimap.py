"""Build a remake-style frame and icon set for Detailed MiniMap (the user's Skyrim minimap mod), from the remake's own
minimap art. The bridge picks them in DetailedMiniMap_User.ini (src/mod_compat.inl: FrameStyle=OoT, IconStyle=OoT).

User, 2026-11-29: "the minimap mod i have is in the wrong location, can you place it where it would be on the screen in
oot, could you also work on making the minimap more oot like".

    python -I tools/make_oot_minimap.py [--dmm "<MO2>\\mods\\DetailedMiniMap ..."] [--preview]
in:  exported/UI_Common/*.png  (the Common bntx: MiniMapFlame_00 = the remake's minimap frame, MapIcon*_00 = its map
     icons, Nt_RupeeIconNew_00 = the HUD rupee)
     Detailed MiniMap's own Vanilla icons (found next to the Relics mod in ootr_paths.json, or --dmm) for the kinds the
     remake has no icon for, so the set never falls back to Detailed MiniMap's round Default badges
out: mod/textures/DetailedMiniMap/frames/OoT/square.dds, round.dds   512 px, B8G8R8A8 straight alpha (as the mod's own)
     mod/textures/DetailedMiniMap/icons/OoT/<kind>.dds                 128 px, same format
     work/ui/minimap_preview.png (--preview)

Detailed MiniMap's frames share one template: an opaque band 14..50 px in from the edge of a 512 px texture, then a
soft inner shadow to ~90 px. The remake's frame (MiniMapFlame_00, 368 px) is a thin white sketched border with a dark
grainy vignette inside; only the border is kept (border_only(): the user dropped the specks, then the vignette). The
border goes where the map's edge falls in the texture (FRAME_OUTER below, measured in game: the mod draws the frame
1.25x the map).
The round frame is the same picture bent onto a circle (each ring of the circle samples the square's matching edge
distance), for MinimapRound=1.

Game-derived art: stays in the local mod folder (the .gitignore whitelist keeps mod/textures/DetailedMiniMap out).
"""
from __future__ import annotations

import argparse
import glob
import json
import struct
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
COMMON = ROOT / "exported" / "UI_Common"
OUT = ROOT / "mod" / "textures" / "DetailedMiniMap"
PREVIEW = ROOT / "work" / "ui" / "minimap_preview.png"

FRAME = 512
# Where the remake frame's outer white edge goes in the 512 texture. Measured in game (user's screenshot, 2026-11-29):
# Detailed MiniMap draws the frame texture 1.25x the map (330 px around a 264 px map at 1080p), so the map's edge is
# MAP_EDGE px in from the texture's edge (its own frames' band ends there too). The remake's border sits just outside
# its map (552 frame around a 530 map: 11/552 out), so its outer edge goes at MAP_EDGE - that share of the picture.
MAP_EDGE = FRAME * (1 - 1 / 1.25) / 2
FRAME_OUTER = round((MAP_EDGE - FRAME * 11 / 552) / (1 - 2 * 11 / 552))
ICON = 128
ICON_FILL = 0.86      # remake icons are cropped to their art and fill this share of the 128 px icon
POINTER_FILL = 0.40   # Link's arrow: about the size of Detailed MiniMap's own pointer

# Detailed MiniMap icon kind -> the remake's map icon (and its drop-shadow texture, drawn under it)
REMAKE_ICONS = {
    "pointer": ("MapIconPlayer_02", "MapIconPlayerSh_00"),        # Link's gold arrow
    "player": None,  # blank: Detailed MiniMap draws it under the turning pointer; one arrow is Link (2026-11-29: both
                     # as the arrow showed two, pointing opposite ways)
    "chest": ("MapIconTreasure_00", "MapIconTreasureSh_00"),
    "container": ("MapIconShopTreasure_00", "MapIconShopTreasureSh_00"),
    "door": ("MapIconDoor_01", "MapIconDoorSh_01"),               # the remake's entrance diamond
    "enemy": ("MapIconBoss_01", "MapIconBossSh_00"),
    "body": ("MapIconCollectSkullSign_00", None),  # its only shadow texture carries the "collected" tick
    "potion": ("MapIconShopMedicine_00", "MapIconShopMedicineSh_00"),
    "fish": ("MapIconMiniGameFishing_00", "MapIconMiniGameFishingSh_00"),
    "flora": ("MapIconMagicBean_00", "MapIconMagicBeanSh_00"),
    "critter": ("MapIconMiniGameFrog_00", "MapIconMiniGameFrogSh_00"),
    "quest": ("MapIconArrow_00", "MapIconArrowSh_00"),
    "destination": ("MapIconDoor_02", "MapIconDoorSh_02"),
    "loot": ("Nt_RupeeIconNew_00", None),
}
# (no person icon: the remake's carpenter heads all carry the "rescued" tick)
# every kind Detailed MiniMap draws (its Default folder); those not above come from its Vanilla icons
KINDS = ["animalpart", "armor", "body", "chest", "clutter", "container", "creature", "crimsonnirnroot", "critter",
         "destination", "door", "enemy", "fish", "flora", "follower", "food", "guard", "loot", "nirnroot", "npc", "ore",
         "player", "pointer", "potion", "quest", "weapon"]


def load(name: str) -> np.ndarray:
    return np.asarray(Image.open(COMMON / f"{name}.png").convert("RGBA"), np.float32) / 255.0


def mip_chain(rgba: np.ndarray) -> list[np.ndarray]:
    """Every mip level down to 1x1, halved with alpha weighting (no dark fringes round the border)."""
    levels = [rgba]
    while max(levels[-1].shape[:2]) > 1:
        a = levels[-1]
        h, w = max(1, a.shape[0] // 2), max(1, a.shape[1] // 2)
        pm = np.concatenate([a[..., :3] * a[..., 3:4], a[..., 3:4]], -1)
        pm = pm[:h * 2, :w * 2].reshape(h, a.shape[0] // h, w, a.shape[1] // w, 4).mean((1, 3))
        rgb = pm[..., :3] / np.maximum(pm[..., 3:4], 1e-6)
        levels.append(np.concatenate([np.where(pm[..., 3:4] > 0, rgb, 0), pm[..., 3:4]], -1))
    return levels


def dds_bgra(rgba: np.ndarray) -> bytes:
    """Uncompressed B8G8R8A8, straight alpha, with the full mip chain: byte for byte the header of Detailed MiniMap's
    own frames and icons (flags 0x2100F, caps COMPLEX | TEXTURE | MIPMAP). 2026-11-29: written without mips at first,
    the mod showed its default frame and icons instead (user: "the new minimap stuff didnt apply")."""
    h, w = rgba.shape[:2]
    levels = mip_chain(rgba)
    header = struct.pack(
        "<4s7I44x2I4s5I5I",
        b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8 | 0x20000, h, w, w * 4, 0, len(levels),
        32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000,
        0x401008, 0, 0, 0, 0)
    body = b"".join((np.clip(lv, 0, 1) * 255 + 0.5).astype(np.uint8)[..., [2, 1, 0, 3]].tobytes() for lv in levels)
    return header + body


def save(path: Path, rgba: np.ndarray) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(dds_bgra(rgba))


def over(dst: np.ndarray, src: np.ndarray) -> np.ndarray:
    a = src[..., 3:4]
    out_a = a + dst[..., 3:4] * (1 - a)
    rgb = (src[..., :3] * a + dst[..., :3] * dst[..., 3:4] * (1 - a)) / np.maximum(out_a, 1e-6)
    return np.concatenate([rgb, out_a], -1)


# ------------------------------------------------------------------------------------------------ the frames
def border_only(src: Image.Image) -> Image.Image:
    """Only the remake frame's white sketched border. User, 2026-11-29: "drop the specs" (its fade's white specks read
    as TV static over the map), then "also remove the vignetting" (the dark fade inside). The border is the only
    near-opaque part of the texture (alpha >= ~0.7 .. 0.97 ramps it in); everything inside it goes transparent."""
    alpha = np.asarray(src, np.float32)[..., 3] / 255.0
    border = np.clip((alpha - 0.70) / 0.27, 0, 1)
    out = np.ones(alpha.shape + (4,), np.float32)
    out[..., 3] = border * alpha
    return Image.fromarray((np.clip(out, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")


def square_frame() -> np.ndarray:
    src = border_only(Image.open(COMMON / "MiniMapFlame_00.png").convert("RGBA"))
    inner = FRAME - 2 * FRAME_OUTER
    pic = np.asarray(src.resize((inner, inner), Image.LANCZOS), np.float32) / 255.0
    out = np.zeros((FRAME, FRAME, 4), np.float32)
    out[FRAME_OUTER:FRAME_OUTER + inner, FRAME_OUTER:FRAME_OUTER + inner] = pic
    return out


def round_frame(square: np.ndarray) -> np.ndarray:
    """The square frame bent onto a circle: a pixel at radius r and angle t samples the square where the square's
    Chebyshev radius is r along t, so the white sketched edge follows the circle."""
    c = (FRAME - 1) / 2
    y, x = np.mgrid[0:FRAME, 0:FRAME].astype(np.float32)
    dx, dy = x - c, y - c
    r = np.hypot(dx, dy)
    k = r / np.maximum(np.maximum(np.abs(dx), np.abs(dy)), 1e-6)
    sx = np.clip(c + dx * k, 0, FRAME - 1).round().astype(int)
    sy = np.clip(c + dy * k, 0, FRAME - 1).round().astype(int)
    out = square[sy, sx].copy()
    out[r > c + 0.5, 3] = 0
    return out


# ------------------------------------------------------------------------------------------------ the icons
def fit(rgba: np.ndarray, fill: float) -> np.ndarray:
    """Crop to the art, scale it to `fill` of a 128 px square, centred on its own centre."""
    im = Image.fromarray((np.clip(rgba, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")
    bb = im.getbbox()
    if bb:
        im = im.crop(bb)
    s = ICON * fill / max(im.size)
    im = im.resize((max(1, round(im.size[0] * s)), max(1, round(im.size[1] * s))), Image.LANCZOS)
    out = Image.new("RGBA", (ICON, ICON))
    out.paste(im, ((ICON - im.size[0]) // 2, (ICON - im.size[1]) // 2))
    return np.asarray(out, np.float32) / 255.0


def remake_icon(name: str, shadow: str | None, fill: float) -> np.ndarray:
    art = load(name)
    if shadow and (COMMON / f"{shadow}.png").exists():
        sh = load(shadow)
        if sh.shape == art.shape:  # the shadow textures share the icon's canvas: composite before cropping
            sh = sh.copy()
            sh[..., :3] = 0
            sh[..., 3] *= 0.6
            art = over(sh, art)
    return fit(art, fill)


def find_dmm(arg: str | None) -> Path | None:
    if arg:
        return Path(arg)
    try:
        cfg = json.loads((ROOT / "ootr_paths.json").read_text())
    except (OSError, ValueError):
        return None
    for key in ("relics", "skyrim_data"):
        if cfg.get(key):
            base = Path(cfg[key]).parent
            hits = sorted(glob.glob(str(base / "DetailedMiniMap*")))
            if hits:
                return Path(hits[-1])
            if (Path(cfg[key]) / "Textures" / "DetailedMiniMap").exists():
                return Path(cfg[key])
    return None


def vanilla_icon(dmm: Path | None, kind: str) -> np.ndarray | None:
    if not dmm:
        return None
    for style in ("Vanilla", "Default"):
        p = dmm / "Textures" / "DetailedMiniMap" / "icons" / style / f"{kind}.dds"
        if p.exists():
            return np.asarray(Image.open(p).convert("RGBA"), np.float32) / 255.0
    return None


def preview(frame: np.ndarray, icons: dict[str, np.ndarray]) -> None:
    W = 1100
    sheet = Image.new("RGBA", (W, 560), (70, 96, 60, 255))
    sheet.alpha_composite(Image.fromarray((frame * 255).astype(np.uint8)), (20, 24))
    for i, (k, a) in enumerate(sorted(icons.items())):
        im = Image.fromarray((a * 255).astype(np.uint8)).resize((72, 72), Image.LANCZOS)
        sheet.alpha_composite(im, (560 + (i % 6) * 88, 24 + (i // 6) * 88))
    PREVIEW.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(PREVIEW)
    print(f"  preview: {PREVIEW}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--dmm", help="the Detailed MiniMap mod folder (for its Vanilla icons)")
    ap.add_argument("--preview", action="store_true")
    a = ap.parse_args()

    sq = square_frame()
    save(OUT / "frames" / "OoT" / "square.dds", sq)
    save(OUT / "frames" / "OoT" / "round.dds", round_frame(sq))

    dmm = find_dmm(a.dmm)
    icons: dict[str, np.ndarray] = {}
    missing = []
    for kind in KINDS:
        if kind in REMAKE_ICONS and REMAKE_ICONS[kind] is None:
            icon = np.zeros((ICON, ICON, 4), np.float32)
        elif kind in REMAKE_ICONS:
            name, shadow = REMAKE_ICONS[kind]
            icon = remake_icon(name, shadow, POINTER_FILL if kind == "pointer" else ICON_FILL)
        else:
            icon = vanilla_icon(dmm, kind)
            if icon is None:
                missing.append(kind)
                continue
        icons[kind] = icon
        save(OUT / "icons" / "OoT" / f"{kind}.dds", icon)
    print(f"  Detailed MiniMap OoT frame + {len(icons)} icons ({sum(bool(REMAKE_ICONS.get(k)) for k in icons)} from the "
          f"remake) -> {OUT}")
    if missing:
        print(f"  no Detailed MiniMap folder found for {', '.join(missing)}: those use its Default icons "
              f"(--dmm \"<MO2>\\mods\\DetailedMiniMap ...\")")
    if a.preview:
        preview(sq, icons)


if __name__ == "__main__":
    main()
