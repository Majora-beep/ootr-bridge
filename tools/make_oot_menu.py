"""Build the remake-style item menu and HUD art the Skyrim plugin draws (src/item_menu.inl, src/thuum_menu.inl,
src/oot_hud.inl), from the remake's own UI textures, fonts and item text.

User, 2026-11-29: "completely redesign the UI you made to resemble the oot remake even more", with screenshots of the
remake's HUD and its Items / Equipment / Collection screens. The layout below follows those screenshots and the
remake's own layouts (romfs UI/Layout2Archive/Common.blarc: PlayerStatus_00, PaItemMenu_00, PaItemMenuBtn_00).

    python -I tools/make_oot_menu.py [--preview]
in:  exported/UI_Common/*.png  (Common bntx), exported/UI_Icon/*.png (romfs UI/Tex/Icon), tools/item_menu_catalog.json
     <game>/romfs/Font2/Scalable/NinDev-NumberDeco (the remake's count digits)
     <game>/romfs/Mals/USen.Product.110.sarc.zs  (ActorMsg/PouchContent.msbt: item names and captions;
                                                  LayoutMsg/MenuOverlay_00.msbt: tab and button words)
out: mod/textures/oot/ui/menu.dds        - every menu / HUD sprite, B8G8R8A8 premultiplied (SpriteBatch's blend)
     mod/textures/oot/ui/menu_icons.dds  - the item icons at 256 px, for the info panel's big picture
     mod/SKSE/Plugins/OoTBridgeMenuUI.txt - sprite rects, the item cells and the layout numbers (see below)
     mod/SKSE/Plugins/OoTBridgeMenuText.txt - item names / captions (UTF-8, from the remake's own text)
     work/ui/menu_preview.png, work/ui/hud_preview.png (--preview): the two screens composed here, with sample data

OoTBridgeMenuUI.txt lines (tab separated after the first word):
     sprite <key>   x y w h            in menu.dds
     icon <name>    x y w h            in menu_icons.dds
     cell <i>       x y shape values   an Items-page cell: centre in menu units (below), shape 0-13 (MenuBtnBase_NN),
                                       values = RT enum values that live there ("Hookshot,Longshot"; "#potion1/2")
     L <key>        numbers...         a layout number (menu units or HUD fractions, named below)
Menu units: the remake's 3840x2160 canvas, origin at the screen centre, y down. The plugin scales them by H/2160 into
a 16:9 box centred on the screen. HUD numbers are fractions of the screen height, x measured from the left edge
(hud.*) or the right edge (hud.r.*).
Game-derived art and text: stays in the local mod folder (the .gitignore whitelist keeps it out of git).
"""
from __future__ import annotations

import importlib.util
import io
import json
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
COMMON = ROOT / "exported" / "UI_Common"
ICONS = ROOT / "exported" / "UI_Icon"
CATALOG = json.loads((TOOLS / "item_menu_catalog.json").read_text())
OUT_TEX = ROOT / "mod" / "textures" / "oot" / "ui"
OUT_CFG = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeMenuUI.txt"
OUT_TXT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeMenuText.txt"
PREVIEW = ROOT / "work" / "ui"


def _module(name: str):
    spec = importlib.util.spec_from_file_location(name, TOOLS / f"{name}.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


# ------------------------------------------------------------------------------------------------ the layout
# Items page cells: (x, y, shape, values). Centres from the remake's PaItemMenu_00 (N_Item_00 + Pa_ItemIcon_NN, y
# flipped), checked against the user's Items screenshot; the hammer and the three arrow bars from the screenshot (their
# layout spots are moved by the cell part's ItemPattern animation). Shapes by eye from the same screenshot, among the
# 14 the cell part uses (PaItemMenuBtn_00: MenuBtnBase_00..13).
# The remake's Lens of Truth and boots live on the d-pad (up / down), not here; the trade-item and amiibo cells hold
# Skyrim's health and magicka potions (2026-11-27, user: "add skyrim health and magicka potions to that menu").
CELLS = [
    (-1582, -488, 5, "DekuStick"),
    (-1262, -562, 4, "SlingShot"),
    (-1232, -168, 6, "Boomerang"),
    (-1582, -94, 7, "MagicBean"),
    (-1578, 278, 8, "Bomb"),
    (-1226, 278, 8, "Bombchu"),
    (-1578, 606, 9, "DekuNut"),
    (-1270, 606, 9, "ScrubBusinessSeed"),
    (-684, -534, 2, "Bow"),
    (-686, -183, 3, "FireArrow"),
    (-686, 8, 3, "IceArrow"),
    (-686, 195, 3, "LightArrow"),
    (-124, -470, 0, "Hammer"),
    (-126, 102, 1, "Hookshot,Longshot"),
    (-938, 566, 10, "DinFire"),
    (-630, 566, 10, "FaroreWind"),
    (-322, 566, 10, "NayruLove"),
    (-16, 562, 13, "#potion1"),
    (-1580, 902, 11, "BottleA"),
    (-1266, 902, 11, "BottleB"),
    (-948, 902, 11, "BottleC"),
    (-630, 902, 11, "BottleD"),
    (-314, 902, 11, "BottleE"),
    (-12, 898, 12, "#potion2"),
]
SHAPE_SCALE = 1.5
SHAPE_BOX: dict[int, tuple[float, float]] = {}  # each shape's filled box in menu units (measured in sprites())
# the icon's square as a share of its cell's longer side (the remake's icons nearly fill their cells)
ICON_FILL = {3: 0.7, 7: 0.98, 9: 0.92}  # the cell textures (467 px) are drawn 1.5x on the 4K canvas (700 units)

LAYOUT = {
    # menu, 4K units, centre origin, y down
    "bg.items": (-1981, -1109, 3.01),      # Items panel background (MenuBgA_00 crop, half res): left, top, units/texel
    "bg.left": (-1920, -1080, 326, 1080),  # the left panel's rectangle (the Thu'um page's plain wood)
    "bg.info": (262, -1080, 1920, 1080),   # the info panel (MenuOpenBg_00)
    "header": (-1125, 1.5),                # MenuHeader_00: top, units per texel (full width; wider screens stretch)
    "tabs": (-1016, 462, 74),              # tab row: centre y, spacing, text px
    "tab.sel": (453, 136),                 # the selected tab's box (MenuHeaderSelect_00)
    "shoulder": (296, 64),                 # LB / RB glyph: distance out from the outer tab, height
    "hearts": (-1835, -1028, 70, 63, 51),  # first heart centre x y, size, column step, row step
    "magic": (-1853, -927, 21, 307),       # left, centre y, height, width per 100 magicka (max 2x)
    "rupee": (1515, -1004, 92, 92),        # icon centre x y, icon size, digit height
    "arrow": (-1865, 119, 150),            # the page arrow at the left edge
    "info.icon": (1101, -198, 860),        # big picture: centre x y, size
    "info.name": (1101, 376, 104),  # name: centre x, centre y, text px
    "info.deco": (1101, 473, 1208),        # the line under the name: centre x y, width
    "info.caption": (1101, 545, 62, 86, 1120),  # first line centre y, text px, line step, wrap width
    "info.note": (1101, 900, 66),          # "Adult Link can't use this" etc.
    "hints": (1841, 1010, 70, 70),         # bottom right: right end x, centre y, text px, glyph size
    "count": (64, 0.30, 0.33),             # cell counts: digit height, right / bottom inset as a share of the cell
    "thuum.grid": (-1650, -560, 330, 300, 6),  # Thu'um page: first cell x y, column / row step, columns
    # HUD, fractions of the screen height (x from the left edge unless hud.r.*)
    "hud.hearts": (0.0947, 0.0515, 0.041, 0.89, 0.69),   # first heart centre x y, size, column / row step (x size)
    "hud.magic": (0.081, 0.0336, 0.014, 0.178),         # left, centre below the last heart row, height, width/100 mp
    "hud.dpad": (0.134, 0.135, 0.06, 0.057),             # centre x, centre below the magic bar, up/down, left/right
    "hud.dpad.size": (0.088, 0.068, 0.036),              # equip slot height, side icon size, centre icon size
    "hud.r.rt": (0.132, 0.100, 0.148),                   # RT box: centre from the right, y, size
    "hud.r.x": (0.272, 0.100, 0.115),                    # X box (the sword): centre from the right, y, size
    "hud.tag": (0.022, 0.092),                           # button tag under a box: height, gap below the box centre
    "hud.count": (0.036,),                               # RT count digit height
    "hud.action": (0.865, 0.052, 0.031),                 # A prompt: centre y, bar height, text px
    "hud.rupee": (0.216, 0.97, 0.05, 0.04, 2.0),          # icon centre x y, icon size, digit height, seconds held (then a fade)
                                                         # (x 0.06 until 2026-11-29: moved right of Detailed MiniMap,
                                                         # which the user wanted in that corner: mod_compat.inl)
    "hud.rb": (0.021, 0.013, 0.012),                     # the RB tag above the RT box: height, gap over the box,
                                                         # page dot size
    # the RB quick select (the remake's ShortCut_01 / PaShortCutSlideList_00 / PaItemBtn_00), menu units
    "qs.row": (-66, 380, 480, 440),                      # row centre y, item box, step, cursor size
    "qs.text": (376, 80),                                # name: centre y, text px
    "qs.arrows": (260, 150),                             # arrows beside the cursor: distance, size
    "qs.title": (-600, 80),                              # "Quick Select" over the row: y, text px
    "qs.hint": (602, 66),                                # button hints under it: y, text px
    # the stamina wheel (BotW / TotK / Skyward Sword style, 2026-11-29): beside Link on screen
    "hud.wheel": (0.052, 0.15, -0.02, 120, 100, 200),    # diameter, right of Link's head, down, segments,
                                                         # stamina per inner wheel, per outer ring
    # the Skyward Sword gauge (StaminaWheelStyle=1, 2026-11-30): lower than BotW's - by Link's waist - and, from the
    # user's in-game shot (2026-12-01), on his right as far out as BotW's ("the same distance as the botw one")
    "hud.sswheel": (0.06, 0.15, 0.0, 120),              # disc diameter, right of Link's waist (- = left), down,
                                                         # segments (all shares of the screen height)
    # enemy health (src/enemy_bars.inl, 2026-11-30)
    "hud.float": (0.075, 0.042, 0.17, 0.035),            # floating bar: width near, width far, height (x width),
                                                         # rise over the head (share of the actor's height)
    "hud.boss": (0.938, 0.03, 0.95, 0.042),              # boss bar, bottom centre: bar centre y, height, width, name px
}


# ------------------------------------------------------------------------------------------------ image helpers
def load(name: str, root: Path = COMMON) -> Image.Image:
    return Image.open(root / f"{name}.png").convert("RGBA")


def arr(im: Image.Image) -> np.ndarray:
    return np.asarray(im.convert("RGBA")).astype(np.float32) / 255


def img(a: np.ndarray) -> Image.Image:
    return Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")


def tint(im: Image.Image, rgb, alpha: float = 1.0, mul: bool = False) -> Image.Image:
    """White-mask art the game tints: colour set (or multiplied) to rgb, alpha scaled."""
    a = arr(im)
    if mul:
        a[..., :3] *= np.asarray(rgb, np.float32)
    else:
        a[..., :3] = np.asarray(rgb, np.float32)
    a[..., 3] *= alpha
    return img(a)


def over(*layers: Image.Image) -> Image.Image:
    out = Image.new("RGBA", layers[0].size, (0, 0, 0, 0))
    for l in layers:
        out.alpha_composite(l if l.size == out.size else l.resize(out.size, Image.LANCZOS))
    return out


def half(im: Image.Image, k: float = 0.5) -> Image.Image:
    return im.resize((max(1, round(im.size[0] * k)), max(1, round(im.size[1] * k))), Image.LANCZOS)


def write_dds(path: Path, im: Image.Image) -> None:
    a = arr(im)
    a[..., :3] *= a[..., 3:4]  # premultiplied alpha
    h, w = a.shape[:2]
    header = struct.pack(
        "<4s7I44x2I4s5I5I",
        b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8, h, w, w * 4, 0, 1,
        32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000,
        0x1000, 0, 0, 0, 0)
    px = (np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8)
    path.write_bytes(header + px[..., [2, 1, 0, 3]].tobytes())


class Atlas:
    """Shelf packer: tallest first, rows of `width`."""

    def __init__(self, width: int):
        self.width = width
        self.items: dict[str, Image.Image] = {}

    def add(self, key: str, im: Image.Image) -> None:
        self.items[key] = im

    def pack(self) -> tuple[Image.Image, dict[str, tuple[int, int, int, int]]]:
        order = sorted(self.items.items(), key=lambda kv: -kv[1].size[1])
        rects, x, y, rowh, pad = {}, 0, 0, 0, 2
        for k, im in order:
            w, h = im.size
            if x + w > self.width:
                x, y, rowh = 0, y + rowh + pad, 0
            rects[k] = (x, y, w, h)
            x += w + pad
            rowh = max(rowh, h)
        height = (y + rowh + 3) // 4 * 4  # uncompressed: any height (a power of two doubled it past 4096)
        sheet = Image.new("RGBA", (self.width, height), (0, 0, 0, 0))
        for k, (x, y, w, h) in rects.items():
            sheet.alpha_composite(self.items[k], (x, y))
        return sheet, rects


# ------------------------------------------------------------------------------------------------ fonts
_fonts: dict = {}


def font(name: str, px: int) -> ImageFont.FreeTypeFont:
    key = (name, px)
    if key not in _fonts:
        if name not in _fonts:
            _fonts[name] = _module("make_dialogue_ui").decrypt_font(name)
        _fonts[key] = ImageFont.truetype(io.BytesIO(_fonts[name]), px)
    return _fonts[key]


def outlined_text(text: str, f: ImageFont.FreeTypeFont, stroke: int, fill=(255, 255, 255, 255),
                  stroke_fill=(0, 0, 0, 255)) -> Image.Image:
    x0, y0, x1, y1 = f.getbbox(text, stroke_width=stroke)
    im = Image.new("RGBA", (x1 - x0 + 4, y1 - y0 + 4), (0, 0, 0, 0))
    ImageDraw.Draw(im).text((2 - x0, 2 - y0), text, font=f, fill=fill, stroke_width=stroke, stroke_fill=stroke_fill)
    return im


def glyph_round(letter: str, d: int = 96) -> Image.Image:
    """The remake's button glyph: a white disc with the letter cut in dark."""
    s = 4
    im = Image.new("RGBA", (d * s, d * s), (0, 0, 0, 0))
    dr = ImageDraw.Draw(im)
    dr.ellipse([2 * s, 2 * s, (d - 2) * s, (d - 2) * s], fill=(250, 250, 250, 255))
    f = font("ClarimoUDPE-DemiBold", int(d * 0.62 * s))
    x0, y0, x1, y1 = f.getbbox(letter)
    dr.text(((d * s - (x1 - x0)) / 2 - x0, (d * s - (y1 - y0)) / 2 - y0), letter, font=f, fill=(40, 34, 30, 255))
    return half(im, 1 / s)


XBOX_FACE = {"A": (110, 190, 60), "B": (230, 70, 55), "X": (60, 130, 235), "Y": (240, 200, 50)}


def xbox_glyph(key: str, d: int = 112) -> Image.Image:
    """Xbox controller buttons for the ocarina staff (user, 2026-11-29: it "should show the xbox controller buttons
    pressed"): face buttons = a dark disc with the letter in its Xbox colour; LB / RB / LS / RS = a dark pill / disc
    with white letters; UP / DOWN / LEFT / RIGHT = a d-pad with that arm lit. Drawn (no game art)."""
    s = 4
    n = d * s
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    dr = ImageDraw.Draw(im)
    dark, rim, white = (28, 28, 30, 245), (205, 205, 210, 255), (245, 245, 245, 255)
    f = font("ClarimoUDPE-DemiBold", int(n * 0.52))

    def centred(text, fill, fnt=f):
        x0, y0, x1, y1 = fnt.getbbox(text)
        dr.text(((n - (x1 - x0)) / 2 - x0, (n - (y1 - y0)) / 2 - y0), text, font=fnt, fill=fill)

    if key in XBOX_FACE:
        dr.ellipse([3 * s, 3 * s, n - 3 * s, n - 3 * s], fill=dark, outline=rim, width=3 * s)
        centred(key, XBOX_FACE[key] + (255,))
    elif key in ("LB", "RB"):
        top, bot = n * 0.22, n * 0.78
        dr.rounded_rectangle([3 * s, top, n - 3 * s, bot], radius=(bot - top) * 0.45, fill=dark, outline=rim, width=3 * s)
        centred(key, white, font("ClarimoUDPE-DemiBold", int(n * 0.36)))
    elif key in ("LS", "RS"):
        dr.ellipse([3 * s, 3 * s, n - 3 * s, n - 3 * s], fill=dark, outline=rim, width=3 * s)
        dr.ellipse([n * 0.2, n * 0.2, n * 0.8, n * 0.8], outline=(120, 120, 125, 255), width=2 * s)
        centred(key, white, font("ClarimoUDPE-DemiBold", int(n * 0.34)))
    else:  # a d-pad: the cross, the pressed arm white, the others grey
        dr.ellipse([3 * s, 3 * s, n - 3 * s, n - 3 * s], fill=dark, outline=rim, width=3 * s)
        a, w = n * 0.36, n * 0.13  # arm length from the centre, half its width
        c = n / 2
        arms = {"UP": (c - w, c - a, c + w, c), "DOWN": (c - w, c, c + w, c + a),
                "LEFT": (c - a, c - w, c, c + w), "RIGHT": (c, c - w, c + a, c + w)}
        for k, box in arms.items():
            dr.rectangle(box, fill=white if k == key else (95, 95, 100, 255))
    return half(im, 1 / s)


def glyph_pill(label: str, h: int = 80) -> Image.Image:
    """LB / RB / RT: a small white rounded box with dark letters (the remake's shoulder-button glyphs)."""
    s = 4
    f = font("ClarimoUDPE-DemiBold", int(h * 0.55 * s))
    x0, y0, x1, y1 = f.getbbox(label)
    w = max(h, int((x1 - x0) / s + h * 0.55))
    im = Image.new("RGBA", (w * s, h * s), (0, 0, 0, 0))
    dr = ImageDraw.Draw(im)
    dr.rounded_rectangle([2 * s, 2 * s, (w - 2) * s, (h - 2) * s], radius=h * 0.22 * s, fill=(250, 250, 250, 255))
    dr.text(((w * s - (x1 - x0)) / 2 - x0, (h * s - (y1 - y0)) / 2 - y0), label, font=f, fill=(40, 34, 30, 255))
    return half(im, 1 / s)


# ------------------------------------------------------------------------------------------------ sprites
CELL_DARK = (0.07, 0.058, 0.045)       # an idle cell: near-black brown
CELL_RIM = (0.36, 0.29, 0.20)          # its thin rim (MenuBtnLine_NN)
GOLD_BASE = (0.62, 0.47, 0.15)         # the cell of the item on RT (the remake's "equipped" gold)
GOLD_RIM = (0.93, 0.76, 0.33)


def sprites() -> Atlas:
    at = Atlas(2048)
    for n in [*range(14), 16]:  # the item cells' 14 shapes, and 16 (the remake's equipment shield) for the boots
        base, line, equip = load(f"MenuBtnBase_{n:02}"), load(f"MenuBtnLine_{n:02}"), load(f"MenuBtnEquip_{n:02}")
        at.add(f"cell {n}", half(over(tint(base, CELL_DARK, 0.93), tint(line, CELL_RIM, 0.8))))
        at.add(f"equip {n}", half(over(tint(base, GOLD_BASE), tint(equip, GOLD_RIM), tint(line, (0.45, 0.33, 0.1), 0.7))))
        glow, cl = load(f"MenuBtnCursorGlow_{n:02}"), load(f"MenuBtnCursorLine_{n:02}")
        # the cursor textures are filled masks (the game cuts its line in a shader): the white ring is the cursor
        # mask minus the cell shape (placed in the cursor's larger canvas, a little shrunk for a bolder line)
        inner = Image.new("RGBA", cl.size, (0, 0, 0, 0))
        solid = base.getchannel("A").point(lambda v: 255 if v > 24 else 0)  # the shape's alpha is soft inside
        b2 = Image.merge("RGBA", (solid, solid, solid, solid)).resize((base.size[0] - 14, base.size[1] - 14), Image.LANCZOS)
        inner.alpha_composite(b2, ((cl.size[0] - b2.size[0]) // 2, (cl.size[1] - b2.size[1]) // 2))
        ring = arr(cl)
        ring[..., 3] = np.clip(ring[..., 3] - arr(inner)[..., 3], 0, 1)
        ring[..., :3] = 1.0
        g = arr(glow)
        g[..., 3] = np.clip(g[..., 3] - arr(inner)[..., 3], 0, 1) * 0.6
        g[..., :3] = 1.0
        at.add(f"cursor {n}", half(over(img(g), img(ring))))
        bb = base.getchannel("A").point(lambda v: 255 if v > 40 else 0).getbbox()
        SHAPE_BOX[n] = ((bb[2] - bb[0]) * SHAPE_SCALE, (bb[3] - bb[1]) * SHAPE_SCALE)
        at.add(f"inner {n}", half(tint(Image.merge("RGBA", [base.getchannel("A").point(lambda v: 255 if v > 24 else 0)] * 4),
                                       (0, 0, 0), 0.6)))  # the cursor darkens the cell under it
    bg = load("MenuBgA_00")
    at.add("bg items", half(bg.crop((4600, 0, 6133, bg.size[1]))))
    at.add("bg plain", half(load("SystemBg_05"), 1 / 3))
    at.add("bg info", half(load("MenuOpenBg_00"), 0.25))
    at.add("header", half(load("MenuHeader_00")))
    at.add("tab sel", tint(load("MenuHeaderSelect_00"), (0.16, 0.11, 0.07), 0.9))
    line = load("ChallengeMenuLine_00")
    deco = Image.new("RGBA", (line.size[0] * 2 - 60, line.size[1]), (0, 0, 0, 0))
    deco.alpha_composite(line.transpose(Image.FLIP_LEFT_RIGHT), (0, 0))
    deco.alpha_composite(line, (line.size[0] - 60, 0))
    at.add("deco", tint(half(deco), (0.85, 0.8, 0.7), 0.85))
    at.add("arrow", over(tint(load("MenuArrowSh_00"), (0, 0, 0), 0.5), tint(load("MenuArrow_00"), (0.92, 0.86, 0.72))))
    at.add("rupee", load("Nt_RupeeIconNew_00"))
    at.add("white", Image.new("RGBA", (8, 8), (255, 255, 255, 255)))
    for k in "ABXY":
        at.add(f"btn {k}", glyph_round(k))
    for k in ("LB", "RB", "RT", "LT"):
        at.add(f"btn {k}", glyph_pill(k))
    for k in ("A", "B", "X", "Y", "LB", "RB", "LS", "RS", "UP", "DOWN", "LEFT", "RIGHT"):
        at.add(f"xbox {k}", xbox_glyph(k))
    # HUD
    at.add("hud equip", over(tint(load("SelectEquipBase_00"), (0.05, 0.045, 0.04), 0.9),
                             tint(load("SelectEquipBase_01"), (0.82, 0.8, 0.74))))
    at.add("hud equip glow", tint(load("SelectEquipBaseGlow_00"), (1.0, 0.86, 0.45)))
    at.add("hud item", over(tint(load("SelectItemBase_00"), (0.04, 0.035, 0.03), 0.92),
                            tint(load("SelectItemBase_01"), (0.85, 0.82, 0.74))))
    at.add("hud item glow", tint(load("SelectItemBaseGlow_00"), (1.0, 0.9, 0.6)))
    at.add("mp base", tint(load("MpGaugeBase_00"), (0.05, 0.05, 0.04), 0.85))
    at.add("mp frame", tint(load("MpGaugeBaseFrame_00"), (0.9, 0.88, 0.8)))
    at.add("mp fill", half(load("MpGaugeCenter_00")))
    # the action prompt's bar: black fading out at both ends (as the remake's NextActionWin)
    xs = np.linspace(-1, 1, 512)
    fade = np.clip((1 - np.abs(xs)) * 2.2, 0, 1) ** 1.3
    ys = np.linspace(-1, 1, 64)
    vf = np.clip((1 - np.abs(ys)) * 3.0, 0, 1)
    bar = np.zeros((64, 512, 4), np.float32)
    bar[..., 3] = 0.72 * fade[None, :] * vf[:, None]
    at.add("action bar", img(bar))
    at.add("navi", over(tint(load("HUDNaviIconSh_00"), (0.55, 0.8, 1.0), 0.6), load("HUDNaviIcon_Body_00")))
    at.add("num base", tint(load("NumBaseSide_00"), (0.0, 0.0, 0.0), 0.6))
    # the RB quick select (src/menu_ui.inl, 2026-11-29): the remake's ShortCut cursor and its page dots
    at.add("qs cursor", over(tint(load("ShortCutCursorGlow_00"), (1, 1, 1), 0.55), tint(load("ShortCutCursorLine_00"), (1, 1, 1))))
    # the Lens of Truth (src/oot_hud.inl, 2026-11-29): the remake's vignette made whole (its texture is one corner),
    # the wispy Truth ring (the ripple out of Link when the Lens comes on), the Sheikah eye over what the Lens shows
    corner = load("Vignetting_00").resize((512, 288), Image.LANCZOS)
    vig = Image.new("RGBA", (1024, 576), (0, 0, 0, 0))
    vig.alpha_composite(corner, (0, 0))
    vig.alpha_composite(corner.transpose(Image.FLIP_LEFT_RIGHT), (512, 0))
    vig.alpha_composite(corner.transpose(Image.FLIP_TOP_BOTTOM), (0, 288))
    vig.alpha_composite(corner.transpose(Image.ROTATE_180), (512, 288))
    at.add("lens vignette", vig)
    at.add("lens ring", half(load("MessageWindowRimTruth_00"), 256 / 475))
    mark = over(tint(load("MessageWindowTruthMarkEff_00"), (1, 1, 1), 0.7), load("MessageWindowTruthMark_00"))
    at.add("lens mark", mark.resize((256, 236), Image.LANCZOS))
    at.add("mp glow", load("MpGaugeGlow_00"))
    # enemy health (src/enemy_bars.inl, 2026-11-30: "oot style enemy healthbars to replace the skyrim ones as well as
    # zelda style floating health bars"): the remake's segmented magic gauge recoloured red, a grey copy of it the
    # plugin tints for the lost-health trail, its Navi enemy-info nameplate smear and corner ornament (bosses)
    mp = arr(load("MpGaugeCenter_00"))
    red = mp.copy()
    red[..., 0] = np.clip(mp[..., 1] * 1.15, 0, 1)
    red[..., 1] = mp[..., 0] * 0.75
    red[..., 2] = mp[..., 2] * 0.45
    at.add("enemy fill", half(img(red)))
    grey = mp.copy()
    grey[..., :3] = np.clip(mp[..., :3].max(axis=2, keepdims=True) * 1.2, 0, 1)
    at.add("enemy trail", half(img(grey)))
    at.add("enemy title", tint(load("EnemyInfoTitleBase"), (0.0, 0.0, 0.0), 0.62))
    at.add("enemy deco", half(tint(load("EnemyInfoDeco_00"), (0.93, 0.83, 0.55))))
    # the floating bar over an enemy's head (BotW / TotK): a dark pill with a pale rim, and a white inner pill the
    # plugin tints red (cut to the health left) - the same size, drawn on top of each other
    fs, fw, fh = 4, 256, 40
    yy, xx = np.mgrid[0:fh * fs, 0:fw * fs].astype(np.float32) / fs

    def pill(inset):  # signed distance (px) to a pill inset from the sprite's edge
        r = fh / 2 - inset
        qx = np.maximum(np.abs(xx - fw / 2) - (fw / 2 - inset - r), 0)
        return np.hypot(qx, yy - fh / 2) - r

    outer = pill(1.5)
    edge = np.clip(0.5 - outer, 0, 1)
    rim = np.clip(1 - np.abs(outer + 2.2) / 1.6, 0, 1)
    fb = np.zeros((fh * fs, fw * fs, 4), np.float32)
    fb[..., :3] = 0.05 + 0.88 * rim[..., None] * np.asarray((1.0, 0.97, 0.88), np.float32)
    fb[..., 3] = edge * np.maximum(0.82, rim)
    at.add("float base", half(img(fb), 1 / fs))
    inner = np.clip(0.5 - pill(5.0), 0, 1)
    shade = 1.0 - 0.28 * np.clip((yy - fh * 0.3) / (fh * 0.5), 0, 1) + 0.12 * np.clip(1 - yy / (fh * 0.38), 0, 1)
    ff = np.zeros_like(fb)
    ff[..., :3] = np.clip(shade, 0, 1)[..., None]
    ff[..., 3] = inner
    at.add("float fill", half(img(ff), 1 / fs))
    # the boss bar (user, 2026-11-30: bosses get "a full oot style healthbar on screen"): the same pill, drawn wide at
    # the bottom of the screen, with a thick gold rim lit from above (the remake's gold trim) round the dark inside
    gold = np.asarray((0.96, 0.8, 0.42), np.float32)
    band = np.clip(1 - np.abs(outer + 2.3) / 2.1, 0, 1)  # ~0.5 .. 4.4 px in from the edge
    lit = (0.72 + 0.4 * np.clip(1 - yy / (fh * 0.55), 0, 1))[..., None]
    bb = np.zeros_like(fb)
    bb[..., :3] = 0.05 * (1 - band[..., None]) + band[..., None] * np.clip(gold * lit, 0, 1)
    bb[..., 3] = edge * np.maximum(0.86, band)
    at.add("boss base", half(img(bb), 1 / fs))
    # the Map tab (src/map_ui.inl, 2026-11-30): the remake's map pieces - its cloud wisps round the edges, the compass
    # rose bottom left, the parchment scroll name banner, the marker icons and the facing arrow
    for k, n in enumerate((30, 32, 34)):  # the cloud's shape is in its brightness: white, that as the alpha
        cl = arr(load(f"MapTexWorldCloud_{n}"))
        cl[..., 3] = cl[..., :3].max(axis=2) * cl[..., 3]
        cl[..., :3] = (0.97, 0.95, 0.9)
        at.add(f"map cloud {k}", half(img(cl)))
    at.add("map deco", half(load("MapTexWorldDeco_00"), 0.35))
    # the map's cloud frame (the remake's map sits in soft clouds all round the screen): white puffs whose edge is
    # layered noise, thick at the corners, drawn full screen
    VW, VH = 1024, 576
    rng = np.random.default_rng(11)
    noise = np.zeros((VH, VW), np.float32)
    for octave, amp in ((6, 0.55), (14, 0.3), (32, 0.15)):
        g = rng.random((octave * VH // VW + 2, octave + 2)).astype(np.float32)
        noise += amp * np.asarray(Image.fromarray(g, "F").resize((VW, VH), Image.BICUBIC))
    yy, xx = np.mgrid[0:VH, 0:VW].astype(np.float32)
    dist = np.minimum(np.minimum(xx, VW - 1 - xx), np.minimum(yy, VH - 1 - yy)) / VH  # to the nearest edge, in heights
    corner = np.hypot(np.minimum(xx, VW - 1 - xx) / VH, np.minimum(yy, VH - 1 - yy) / VH)
    reach = 0.085 + 0.09 * noise + 0.04 * np.clip(0.35 - corner, 0, 1)
    alpha = np.clip((reach - dist) / 0.045, 0, 1)
    vig = np.zeros((VH, VW, 4), np.float32)
    shade = np.clip(0.86 + 0.14 * noise + 0.6 * (reach - dist), 0.8, 1.0)
    vig[..., 0], vig[..., 1], vig[..., 2] = shade * 0.98, shade * 0.96, shade * 0.9
    vig[..., 3] = alpha
    at.add("map clouds", img(vig))
    at.add("map banner", over(tint(load("MapLocationNameBgFill_00"), (0.9, 0.8, 0.56)),
                              tint(load("MapLocationNameBgOutline_00"), (0.24, 0.17, 0.08))))
    at.add("map door", over(tint(load("MapIconDoorSh_01"), (0, 0, 0), 0.6), load("MapIconDoor_01")))
    at.add("map sign", over(tint(load("MapIconSignSh_00"), (0, 0, 0), 0.6), load("MapIconSign_00")))
    at.add("map arrow", over(tint(load("MapIconPlayerSh_00"), (0, 0, 0), 0.6), load("MapIconPlayer_00")))  # facing
    # 2026-12-01 (user: "the custom map ... functions nothing like an oot or skyrim map, i should also be able to do
    # stuff like place waypoints"): quest targets as the remake's gold chevrons, the player's waypoint as its archery
    # target, and the map cursor: a white ring with a soft glow and a centre dot, as the remake's menu cursors
    at.add("map quest", over(tint(load("MapIconArrowSh_00"), (0, 0, 0), 0.6), load("MapIconArrow_00")))
    at.add("map pin", over(tint(load("MapIconMiniGameTargetSh_00"), (0, 0, 0), 0.6), load("MapIconMiniGameTarget_00")))
    cs = 128
    yy, xx = np.mgrid[0:cs, 0:cs].astype(np.float32)
    rr = np.hypot(xx - (cs - 1) / 2, yy - (cs - 1) / 2) / (cs / 2)
    ring = np.clip(1 - np.abs(rr - 0.62) / 0.07, 0, 1)
    glow = np.clip(1 - np.abs(rr - 0.62) / 0.3, 0, 1) ** 2 * 0.45
    dot = np.clip((0.1 - rr) / 0.03, 0, 1)
    cur = np.ones((cs, cs, 4), np.float32)
    cur[..., 3] = np.clip(np.maximum(np.maximum(ring, glow), dot), 0, 1)
    edge = np.clip(1 - np.abs(rr - 0.62) / 0.11, 0, 1) - ring  # a thin dark rim so it reads on the pale parchment
    cur[..., :3] = (1 - 0.75 * np.clip(edge, 0, 1))[..., None]
    cur[..., 3] = np.maximum(cur[..., 3], np.clip(edge, 0, 1) * 0.8)
    at.add("map cursor", img(cur))
    at.add("page on", load("SortPage_On"))
    at.add("page off", load("SortPage_Off"))
    # the d-pad mark between the side icons: four dots round a centre, as the remake's control glyph
    s, d = 4, 64
    im = Image.new("RGBA", (d * s, d * s), (0, 0, 0, 0))
    dr = ImageDraw.Draw(im)
    for cx, cy in ((32, 12), (12, 32), (52, 32), (32, 52)):
        r = 9
        dr.ellipse([(cx - r) * s, (cy - r) * s, (cx + r) * s, (cy + r) * s], fill=(245, 245, 240, 255),
                   outline=(40, 40, 40, 200), width=2 * s)
    # the remake's own d-pad mark: U+E049 of its button glyph font (External, the one PaGuideCross_00 uses), white with a
    # soft dark shadow (user, 2026-11-29: "why not just copy the one from oot like you did for the menus?")
    g = font("External", 112 * s).getmask("")
    gm = Image.frombytes("L", g.size, bytes(g))
    gl = Image.new("RGBA", (128 * s, 128 * s), (0, 0, 0, 0))
    off = ((128 * s - gm.size[0]) // 2, (128 * s - gm.size[1]) // 2)
    shadow = Image.new("RGBA", gl.size, (0, 0, 0, 0))
    shadow.paste((0, 0, 0, 150), off, gm)
    gl.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(3 * s)))
    face = Image.new("RGBA", gl.size, (0, 0, 0, 0))
    face.paste((250, 250, 250, 255), off, gm)
    gl.alpha_composite(face)
    at.add("dpad", half(gl, 1 / s))
    # the HUD's d-pad (user, 2026-11-29: "make the dpad section look more like a dpad"): a cross with rounded arm ends,
    # dark with a light rim and a bevel, a dimple in the middle; the items sit on its arms (src/oot_hud.inl)
    s2, n = 4, 320
    N = n * s2
    yy, xx = np.mgrid[0:N, 0:N].astype(np.float32) / N - 0.5  # -0.5..0.5
    arm, rad = 0.17, 0.06  # arm half-width, corner radius (shares of the sprite)

    def rbox(hx, hy):  # signed distance to a rounded box of half sizes hx, hy
        qx, qy = np.abs(xx) - (hx - rad), np.abs(yy) - (hy - rad)
        return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - rad

    dist = np.minimum(rbox(arm, 0.49), rbox(0.49, arm))
    px1 = 1.0 / N
    inside = np.clip(-dist / (1.5 * px1) + 0.5, 0, 1)
    rim = np.clip(1 - np.abs(dist + 0.012) / 0.008, 0, 1)
    shade = 0.10 + 0.07 * np.clip(-(xx + yy) * 1.4, -1, 1)  # light from the top left
    dimple = np.clip(1 - np.hypot(xx, yy) / 0.09, 0, 1)
    cross = np.zeros((N, N, 4), np.float32)
    cross[..., :3] = (shade - 0.05 * dimple)[..., None]
    cross[..., :3] = cross[..., :3] * (1 - rim[..., None]) + 0.78 * rim[..., None]
    cross[..., 3] = inside * 0.82
    at.add("dpad cross", half(img(cross), 1 / s2))
    yy, xx = np.mgrid[0:128, 0:128].astype(np.float32) / 127 - 0.5
    blob = np.zeros((128, 128, 4), np.float32)
    blob[..., :3] = 1.0
    blob[..., 3] = np.exp(-(xx * xx + yy * yy) / (2 * 0.17 ** 2)) * np.clip(1 - np.hypot(xx, yy) / 0.5, 0, 1)
    at.add("dpad glow", img(blob))  # a soft round glow behind a lit d-pad arm
    for k, im2 in wheel_sprites().items():
        at.add(k, im2)
    for k, im2 in sswheel_sprites().items():  # the Skyward Sword style (StaminaWheelStyle=1)
        at.add(k, im2)
    # count digits: the remake's NinDev-NumberDeco, white with a dark rim (tinted green when full)
    f = font("NinDev-NumberDeco", 96)
    for ch in "0123456789/,":
        at.add(f"digit {ch}", outlined_text(ch, f, 6, stroke_fill=(20, 16, 12, 255)))
    return at


WHEEL_SEGMENTS = 120
WHEEL = {"inner": (0.44, 1.0), "outer": (1.07, 1.27)}  # radii as shares of the inner wheel's outer radius


def wheel_sprites(size: int = 320) -> dict[str, Image.Image]:
    """The stamina wheel, drawn (the remake has none; this is the BotW / TotK / Skyward Sword wheel's look): a dark
    backing ring and one 3-degree segment at 12 o'clock that the plugin turns and repeats round the circle (tinted
    green, red when exhausted), for the inner wheel and the thin outer ring (stamina past the first wheel). The canvas
    is the outer ring's square, centred, so every sprite turns about the same centre."""
    ss = 2
    n = size * ss
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32)
    c = (n - 1) / 2
    rmax = WHEEL["outer"][1] * 1.04
    r = np.hypot(xx - c, yy - c) / (n / 2) * rmax  # in inner-wheel radii
    ang = np.degrees(np.arctan2(xx - c, -(yy - c)))  # 0 at 12 o'clock, clockwise
    px = rmax / (n / 2)  # one pixel in radii, for soft edges

    def band(r0, r1):
        return np.clip((r - r0) / px + 0.5, 0, 1) * np.clip((r1 - r) / px + 0.5, 0, 1)

    out = {}
    half_seg = 360 / WHEEL_SEGMENTS / 2 + 1.0  # past half a segment: neighbours overlap, no seams
    wedge = np.clip((half_seg - np.abs(ang)) / np.degrees(px / 0.8) + 0.5, 0, 1)
    for key, (r0, r1) in WHEEL.items():
        a = np.zeros((n, n, 4), np.float32)
        a[..., :3] = 0.0
        a[..., 3] = band(r0 - 0.035, r1 + 0.035) * 0.5  # backing: a little wider than the fill, dark
        out[f"wheel bg {key}"] = half(img(a), 1 / ss)
        f = np.zeros((n, n, 4), np.float32)
        t = np.clip((r - r0) / max(1e-3, r1 - r0), 0, 1)
        shade = 0.82 + 0.18 * np.sin(t * np.pi)  # lighter mid-band, darker edges
        f[..., 0] = f[..., 1] = f[..., 2] = shade
        f[..., 3] = band(r0, r1) * wedge
        out[f"wheel seg {key}"] = half(img(f), 1 / ss)
    return out


SSWHEEL_RMAX = 1.46  # the Skyward Sword gauge's canvas half-width, in disc radii (rim + the pointer tab)
SSWHEEL_TAB = 38.0   # the pointer tab's angle, degrees clockwise from 12 o'clock
SSWHEEL_SLICES = 8   # the lime's slices


def sswheel_sprites(size: int = 320) -> dict[str, Image.Image]:
    """The Skyward Sword stamina gauge, drawn from the user's reference shots (2026-11-30): a filled lime-slice disc
    (not a ring) that empties like a pie - rounded citrus slices parted by slightly darker green dividers, a darker
    rind at the edge - in a thick gold rim lit from the top left, with a little pointer tab at about 1 o'clock.
    Sprites (one centred square each, so they all turn about one centre): the lime face (greyscale, the plugin tints
    it lime / red), one dark 3-degree wedge at 12 o'clock the plugin turns and repeats over the used-up part of the
    disc, and the frame (rim, tab, gloss) over it all."""
    ss = 2
    n = size * ss
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32)
    c = (n - 1) / 2
    R = SSWHEEL_RMAX
    dx, dy = (xx - c) / (n / 2) * R, (yy - c) / (n / 2) * R  # disc radii, y down
    r = np.hypot(dx, dy)
    ang = np.degrees(np.arctan2(dx, -dy)) % 360  # 0 at 12 o'clock, clockwise
    px = R / (n / 2)

    def inside(d):  # soft coverage of a signed distance (negative inside), in disc radii
        return np.clip(0.5 - d / px, 0, 1)

    def smin(a, b, k):  # rounded union of two distances
        h = np.clip(0.5 + 0.5 * (b - a) / k, 0, 1)
        return b * (1 - h) + a * h - k * h * (1 - h)

    out = {}
    disc = inside(r - 1.0)
    # the slices: membranes on the slice lines (one at 12 o'clock, where the gauge starts), wider toward the heart
    step = 360 / SSWHEEL_SLICES
    off = np.radians(np.abs((ang + step / 2) % step - step / 2))  # angle to the nearest slice line
    to_line = r * np.sin(off)
    gap = 0.022 + 0.016 * np.clip(1 - r, 0, 1)
    # how far inside a slice (>0): off the membranes, out of the heart, inside the rind; the corners rounded
    sl = smin(smin(to_line - gap, r - 0.15, 0.045), 0.9 - r, 0.045)
    slice_cov = np.clip(sl / px + 0.5, 0, 1)
    depth = np.clip(sl / 0.07, 0, 1)  # 0 at a slice's edge .. 1 well inside
    juice = 0.86 + 0.14 * depth - 0.06 * np.clip((r - 0.5) / 0.4, 0, 1)
    rind = np.clip((r - 0.93) / 0.03, 0, 1)
    # the dividers and the heart: a slightly darker green, not white (user, 2026-11-30: "they should be a slightly
    # darker shade of green like in skyward sword")
    face_v = juice * slice_cov + 0.66 * (1 - slice_cov)
    face_v = face_v * (1 - rind) + 0.55 * rind
    face = np.zeros((n, n, 4), np.float32)
    face[..., :3] = face_v[..., None]
    face[..., 3] = disc
    out["sswheel face"] = half(img(face), 1 / ss)
    # the used-up part: a dark wedge, a little past half a segment each side (neighbours overlap, no seams)
    half_seg = 360 / WHEEL_SEGMENTS / 2 + 1.0
    sa = np.degrees(np.arctan2(dx, -dy))
    wedge = np.clip((half_seg - np.abs(sa)) / np.degrees(px / 0.6) + 0.5, 0, 1)
    # near the centre the wedges narrow to nothing: a minimum width there, or the heart shows through as a halo
    wedge = np.maximum(wedge, inside(np.abs(dx) - 0.03) * inside(dy - 0.03))
    shade = 0.75 + 0.25 * np.clip(r, 0, 1)  # a touch lighter out toward the rim: a hollow, not a hole
    empty = np.zeros_like(face)
    empty[..., :3] = (np.asarray((0.035, 0.07, 0.03), np.float32) * shade[..., None] / 0.75)
    empty[..., 3] = inside(r - 1.005) * wedge
    out["sswheel empty"] = half(img(empty), 1 / ss)
    # the frame: the gold rim (1.0 .. 1.17) and the pointer tab, a dark brown outline round both, lit from the top left
    th = np.radians(SSWHEEL_TAB)
    ux, uy = np.sin(th), -np.cos(th)  # the tab's outward axis
    along = dx * ux + dy * uy          # out along it
    side = np.abs(-dx * uy + dy * ux)  # across it
    tab_len, tab_base = 1.40, 0.2      # apex radius, half-width where it leaves the rim
    tab_d = np.maximum(side - tab_base * np.clip((tab_len - along) / (tab_len - 1.0), 0, 1), along - tab_len)
    tab_d = np.maximum(tab_d, 0.98 - along)  # starts at the rim
    ring_d = np.maximum(r - 1.17, 1.0 - r)
    gold_d = np.minimum(ring_d, tab_d)
    gold_cov = inside(gold_d)
    edge_cov = inside(gold_d - 0.035)  # the outline: the gold shape grown a little
    light = np.clip((-dx - dy) / np.maximum(r, 1e-3) * 0.7071, -1, 1)  # facing the top left
    bevel = np.clip(1 - np.abs(r - 1.085) / 0.085, 0, 1)  # round across the rim: brightest mid-band
    g = np.asarray((0.95, 0.78, 0.38), np.float32)
    gl = (0.62 + 0.28 * bevel + 0.22 * light)[..., None]
    col = np.clip(g * gl + 0.18 * (bevel * np.clip(light, 0, 1))[..., None], 0, 1)
    brown = np.asarray((0.28, 0.16, 0.05), np.float32)
    fr = np.zeros((n, n, 4), np.float32)
    fr[..., :3] = brown * (1 - gold_cov[..., None]) + col * gold_cov[..., None]
    fr[..., 3] = np.maximum(edge_cov, gold_cov)
    # gloss: a soft white sheen over the top left of the disc
    gloss = np.clip(1 - np.hypot((dx + 0.18) * 0.9, (dy + 0.18) * 1.1) / 0.85, 0, 1) ** 1.5
    gloss *= inside(r - 0.97) * 0.2
    a0 = fr[..., 3]
    a = a0 + gloss * (1 - a0)
    fr[..., :3] = (fr[..., :3] * a0[..., None] + (gloss * (1 - a0))[..., None]) / np.maximum(a, 1e-4)[..., None]
    fr[..., 3] = a
    out["sswheel frame"] = half(img(fr), 1 / ss)
    return out


def magic_icon(key: str, size: int) -> Image.Image:
    """The Thu'um page's icons, drawn: a shout = waves out of a mouth line, a power = a radiant star (no remake art)."""
    import math
    s = 4
    im = Image.new("RGBA", (size * s, size * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    c, r = size * s / 2, size * s * 0.42
    if key == "#shout":
        x0 = c - r * 0.55
        d.polygon([(x0 - r * 0.2, c - r * 0.25), (x0 + r * 0.15, c), (x0 - r * 0.2, c + r * 0.25)], fill=(236, 224, 196, 255))
        for k, rr in enumerate((0.45, 0.8, 1.15)):
            rad = r * rr
            d.arc([x0 - rad, c - rad, x0 + rad, c + rad], start=-42, end=42, fill=(150, 205, 255, 255 - 45 * k),
                  width=int(r * 0.13))
    else:
        pts = [(c + r * (0.95 if i % 2 == 0 else 0.38) * math.cos(math.pi * i / 8 - math.pi / 2),
                c + r * (0.95 if i % 2 == 0 else 0.38) * math.sin(math.pi * i / 8 - math.pi / 2)) for i in range(16)]
        d.polygon(pts, fill=(255, 232, 150, 255))
        d.ellipse([c - r * 0.2, c - r * 0.2, c + r * 0.2, c + r * 0.2], fill=(255, 255, 255, 255))
    glow = im.filter(ImageFilter.GaussianBlur(size * s * 0.03))
    return half(over(glow, im), 1 / s)


def icon_names() -> list[str]:
    names = []
    for c in CATALOG["cells"]:
        if c:
            names.append(c["icon"])
            if c.get("upgrade"):
                names.append(c["upgrade"]["icon"])
    names += [v[0] for v in CATALOG["bottle_icons"].values()]
    names += CATALOG.get("hud_icons", [])
    names += ["Weapon_Sword_Kokiri", "Weapon_Sword_Master"]
    # the Equipment tab's tunics (src/menu_ui.inl DrawEquipment; 2026-11-29)
    names += [n for n in ("Armor_Adult_Normal", "Armor_Adult_Goron", "Armor_Adult_Zora") if (ICONS / f"{n}.png").exists()]
    # the Equipment tab's d-pad up row and the HUD's d-pad up: the Lens and the remake's masks (2026-12-01, src/masks.inl)
    names += [n for n in ["Armor_GlassTruth"] + [f"Armor_Child_Mask_{k}" for k in (
        "Keaton", "Skull", "Spooky", "Bunny", "Goron", "Zora", "Gerudo", "Truth", "Amiibo0", "Amiibo1")]
        if (ICONS / f"{n}.png").exists()]
    names += [f"{n}_PouchIcon" for n in names if (ICONS / f"{n}_PouchIcon.png").exists()]  # the menu's own poses
    return list(dict.fromkeys(names))


def big_icons(tile: int = 256) -> Atlas:
    at = Atlas(2048)
    for n in icon_names():
        im = load(n, ICONS)
        im = im.crop(im.getbbox() or (0, 0, *im.size))
        k = (tile - 8) / max(im.size)
        im = im.resize((max(1, round(im.size[0] * k)), max(1, round(im.size[1] * k))), Image.LANCZOS)
        t = Image.new("RGBA", (tile, tile), (0, 0, 0, 0))
        t.alpha_composite(im, ((tile - im.size[0]) // 2, (tile - im.size[1]) // 2))
        at.add(n, t)
    for k in ("#shout", "#power"):
        at.add(k, magic_icon(k, tile))
    return at


# ------------------------------------------------------------------------------------------------ text
def remake_text() -> tuple[dict[str, str], dict[str, str]]:
    import oead
    import zstandard as zstd
    sys.path.insert(0, str(TOOLS))
    import oot_banc
    shop = _module("export_scrub_shop")
    raw = shop.MALS.read_bytes()
    try:
        raw = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for(shop.MALS.name)).decompress(raw, max_output_size=256 << 20)
    except Exception:
        raw = zstd.ZstdDecompressor().decompress(raw, max_output_size=256 << 20)
    sarc = oead.Sarc(raw)
    pouch = shop.msbt(bytes(sarc.get_file("ActorMsg/PouchContent.msbt").data))
    ui = shop.msbt(bytes(sarc.get_file("LayoutMsg/MenuOverlay_00.msbt").data))
    plus = shop.msbt(bytes(sarc.get_file("LayoutMsg/PlusMenu_00.msbt").data))
    ui.update({k: plus[k] for k in ("ChildOnly", "AdultOnly") if k in plus})
    return pouch, ui


SKYRIM_TEXT = {
    "#potion1": ("Health Potions", "Skyrim's restore-health potions you carry. Use them with RT: the one that best "
                                   "covers what you have lost is drunk first."),
    "#potion2": ("Magicka Potions", "Skyrim's restore-magicka potions you carry. Use them with RT: the one that best "
                                    "covers what you have lost is drunk first."),
}


def write_text() -> dict[str, tuple[str, str]]:
    try:
        pouch, ui = remake_text()
    except Exception as e:  # no game text: catalogue names only
        print(f"  (no remake text: {e})")
        pouch, ui = {}, {}
    out: dict[str, tuple[str, str]] = {}
    cat_names = {}
    for c in CATALOG["cells"]:
        if c:
            cat_names[c["icon"]] = c["name"]
            if c.get("upgrade"):
                cat_names[c["upgrade"]["icon"]] = c["upgrade"]["name"]
    for icon, nm in CATALOG["bottle_icons"].values():
        cat_names[icon] = nm
    for icon in icon_names():
        if icon.endswith("_PouchIcon"):
            continue
        name = pouch.get(f"{icon}_Name") or cat_names.get(icon, icon)
        cap = pouch.get(f"{icon}_Caption", "")
        out[icon] = (name, cap)
    out.update(SKYRIM_TEXT)
    words = {"tab.items": ui.get("ItemMenu", "Items"), "tab.thuum": "Thu'um", "select": ui.get("Guide_SetItem", "Select"),
             "back": ui.get("Guide_Back", "Back"), "child_only": ui.get("ChildOnly", "Child Only"),
             "adult_only": ui.get("AdultOnly", "Adult Only"), "not_owned": "Not found yet",
             "no_potions": "You have none of these", "shout": "Shout", "power": "Power",
             "words": "Words of Power learned: {0} of 3", "thuum_none": "No shouts or powers learned yet"}
    lines = ["# Item menu text (tools/make_oot_menu.py): name/caption keyed by icon, ui words. UTF-8, tab separated."]
    for k, (n, c) in out.items():
        lines.append(f"name {k}\t{n}")
        if c:
            lines.append(f"caption {k}\t{c}")
    for k, v in words.items():
        lines.append(f"ui {k}\t{v}")
    OUT_TXT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return out


# ------------------------------------------------------------------------------------------------ preview
def preview(sheet: Image.Image, rects: dict, iconsheet: Image.Image, irects: dict, text: dict) -> None:
    """The two screens at 1920x1080, composed as the plugin draws them, with data like the user's screenshots."""
    W, H = 1920, 1080
    k = H / 2160
    cx, cy = W / 2, H / 2
    spr = lambda key: sheet.crop((rects[key][0], rects[key][1], rects[key][0] + rects[key][2], rects[key][1] + rects[key][3]))
    ico = lambda key: iconsheet.crop((irects[key][0], irects[key][1], irects[key][0] + irects[key][2], irects[key][1] + irects[key][3]))
    tf = lambda px: ImageFont.truetype(io.BytesIO(_module("make_dialogue_ui").decrypt_font("ClarimoUDPE-DemiBold")), int(px))

    def put(canvas, im, x, y, w, h, alpha=1.0):  # top-left x y, size
        im = im.resize((max(1, int(w)), max(1, int(h))), Image.LANCZOS)
        if alpha < 1:
            im = tint(im, (1, 1, 1), alpha, mul=True)
        canvas.alpha_composite(im, (int(x), int(y)))

    def putc(canvas, im, x, y, w, h, alpha=1.0):
        put(canvas, im, x - w / 2, y - h / 2, w, h, alpha)

    def mx(x):
        return cx + x * k

    def my(y):
        return cy + y * k

    def text_c(canvas, s, x, y, px, fill=(255, 255, 255, 255), anchor="mm"):
        ImageDraw.Draw(canvas).text((x, y), s, font=tf(px), fill=fill, anchor=anchor)

    def digits(canvas, s, right, bottom, h, green=False):
        ims = [spr(f"digit {c}") for c in s]
        sc = h / ims[0].size[1]
        x = right - sum(i.size[0] * sc * 0.8 for i in ims)
        for i in ims:
            j = tint(i, (0.45, 0.95, 0.35), mul=True) if green else i
            put(canvas, j, x, bottom - h, i.size[0] * sc, h)
            x += i.size[0] * sc * 0.8

    hearts = Image.open(ROOT / "mod" / "textures" / "oot" / "hud" / "hearts.preview.png").convert("RGBA")
    heart = lambda q: hearts.crop((q * 96, 0, q * 96 + 96, 96))

    # ---- menu
    m = Image.new("RGBA", (W, H), (12, 10, 8, 255))
    L = LAYOUT
    x0, y0, u = L["bg.items"]
    bi = spr("bg items")
    put(m, bi, mx(x0), my(y0), bi.size[0] * u * k, bi.size[1] * u * k)
    l, t, r, b = L["bg.info"]
    put(m, spr("bg info"), mx(l), my(t), (r - l) * k, (b - t) * k)
    state = {"DekuStick": ("Item_DekuStick", 10, True), "SlingShot": ("Weapon_Range_SlingShot", 20, False),
             "Boomerang": ("Item_Boomerang", -1, False), "MagicBean": ("Item_MagicBean", 0, False),
             "Bomb": ("Item_Bomb", 17, False), "Bombchu": ("Item_Bombchu", 50, True), "DekuNut": ("Item_DekuNut", 29, False),
             "ScrubBusinessSeed": ("Item_ScrubBusinessSeed", 1, False), "Bow": ("Weapon_Range_Bow", 40, True),
             "IceArrow": ("Item_Arrow_Ice", -1, False), "LightArrow": ("Item_Arrow_Light", -1, False),
             "Hammer": ("Item_Hammer", -1, False), "Hookshot,Longshot": ("Item_Longshot", -1, False),
             "DinFire": ("Item_DinFire", -1, False), "FaroreWind": ("Item_FaroreWind", -1, False),
             "NayruLove": ("Item_NayruLove", -1, False), "#potion1": ("Item_Bottle_RedPotion", 3, False),
             "#potion2": ("Item_Bottle_GreenPotion", 2, False), "BottleA": ("Item_Bottle_GreenPotion", -1, False),
             "BottleB": ("Item_Bottle_Fairy", -1, False), "BottleC": ("Item_Bottle_RedPotion", -1, False)}
    cur = 13
    cnt_h, cnt_r, cnt_b = L["count"]
    for i, (x, y, shape, vals) in enumerate(CELLS):
        st = state.get(vals)
        size = 467 * SHAPE_SCALE * k / 2 * 2  # cell sprites are half res: 234 px = 700 units
        key = "equip" if vals == "Bow" else "cell"
        putc(m, spr(f"{key} {shape}"), mx(x), my(y), size, size)
        if i == cur:
            putc(m, spr(f"inner {shape}"), mx(x), my(y), size, size)
        if st:
            bw, bh = SHAPE_BOX[shape]
            sz = max(bw, bh) * ICON_FILL.get(shape, 0.9) * k
            ic = f"{st[0]}_PouchIcon" if f"{st[0]}_PouchIcon" in irects else st[0]
            grey = vals in ("DekuStick", "SlingShot", "Boomerang", "MagicBean")  # child items, adult Link
            putc(m, tint(ico(ic), (0.4, 0.4, 0.4), 0.6, mul=True) if grey else ico(ic), mx(x), my(y), sz, sz)
            if st[1] >= 0:
                bw, bh = SHAPE_BOX[shape]
                digits(m, str(st[1]), mx(x) + bw * k * 0.5 + 6, my(y) + bh * k * 0.5 + 6, cnt_h * k, green=st[2])
        if i == cur:
            cs = 600 * SHAPE_SCALE * k
            putc(m, spr(f"cursor {shape}"), mx(x), my(y), cs, cs)
    # info panel
    ix, iy, isz = L["info.icon"]
    putc(m, ico("Item_Longshot"), mx(ix), my(iy), isz * k, isz * k)
    nx, ny, npx = L["info.name"]
    name, cap = text["Item_Longshot"]
    text_c(m, name, mx(nx), my(ny), npx * k)
    dx, dy, dw = L["info.deco"]
    dsp = spr("deco")
    putc(m, dsp, mx(dx), my(dy), dw * k, dw * k * dsp.size[1] / dsp.size[0])
    cyy, cpx, cstep, cwrap = L["info.caption"][1:] if False else (L["info.caption"][1], L["info.caption"][2],
                                                                    L["info.caption"][3], L["info.caption"][4])
    f = tf(cpx * k)
    words, lines, line = cap.split(), [], ""
    for w_ in words:
        t2 = (line + " " + w_).strip()
        if f.getlength(t2) <= cwrap * k or not line:
            line = t2
        else:
            lines.append(line)
            line = w_
    lines.append(line)
    for j, ln in enumerate(lines):
        text_c(m, ln, mx(dx), my(cyy + j * cstep), cpx * k, fill=(236, 230, 218, 255))
    # header
    ht, hu = L["header"]
    hd = spr("header")
    put(m, hd, 0, my(ht), W, hd.size[1] * 2 * hu * k)
    ty, tsp, tpx = L["tabs"]
    sw, sh = L["tab.sel"]
    for j, (lbl, sel) in enumerate(((text and "Items", True), ("Thu'um", False))):
        tx = mx((j - 0.5) * tsp)
        if sel:
            put(m, spr("tab sel"), tx - sw * k / 2, my(-1080), sw * k, sh * k)
        text_c(m, lbl, tx, my(ty), tpx * k, fill=(255, 255, 255, 255) if sel else (225, 215, 195, 255))
    so, sgh = L["shoulder"]
    for j, key in ((-1, "btn LB"), (1, "btn RB")):
        g = spr(key)
        putc(m, g, mx(j * (0.5 * tsp + so)), my(ty), sgh * k * g.size[0] / g.size[1], sgh * k)
    hx, hy, hs, hst, hrow = L["hearts"]
    for j in range(13):
        putc(m, heart(4 if j < 12 else 2), mx(hx + (j % 10) * hst), my(hy + (j // 10) * hrow), hs * k, hs * k)
    mlx, mcy, mh, mw = L["magic"]
    put(m, spr("mp base"), mx(mlx), my(mcy) - mh * k / 2, mw * 2 * k, mh * k)
    put(m, spr("mp fill"), mx(mlx), my(mcy) - mh * k / 2, mw * 2 * k, mh * k)
    put(m, spr("mp frame"), mx(mlx), my(mcy) - mh * k / 2, mw * 2 * k, mh * k)
    rx, ry, rs, rdh = L["rupee"]
    putc(m, spr("rupee"), mx(rx), my(ry), rs * k, rs * k)
    digits(m, "33", mx(rx) + rs * k * 0.6 + 2 * rdh * 0.8 * k * 0.7, my(ry) + rdh * k / 2, rdh * k)
    ax, ay, asz = L["arrow"]
    putc(m, spr("arrow"), mx(ax), my(ay), asz * k, asz * k)
    hx2, hy2, hpx, hg = L["hints"]
    x = mx(hx2)
    for word, btn in (("Back", "btn B"), ("Select", "btn A")):
        putc(m, spr(btn), x - hg * k / 2, my(hy2), hg * k, hg * k)
        x -= hg * k + 10
        text_c(m, word, x, my(hy2), hpx * k, anchor="rm")
        x -= tf(hpx * k).getlength(word) + 40
    PREVIEW.mkdir(parents=True, exist_ok=True)
    m.convert("RGB").save(PREVIEW / "menu_preview.png")

    # ---- HUD over a plain sky
    hd_ = Image.new("RGBA", (W, H), (205, 180, 120, 255))
    hx, hy, hs, hst, hrow = L["hud.hearts"]
    for j in range(13):
        putc(hd_, heart(4), hx * H + (j % 10) * hs * hst * H, hy * H + (j // 10) * hs * hrow * H, hs * H, hs * H)
    rows = 2
    last = hy + (rows - 1) * hs * hrow
    ml, mo, mh, mw = L["hud.magic"]
    mcy = (last + mo) * H
    for key in ("mp base", "mp fill", "mp frame"):
        put(hd_, spr(key), ml * H, mcy - mh * H / 2, mw * 2 * H, mh * H)
    dx_, dyo, arm, side = L["hud.dpad"]
    eh, isz2, csz = L["hud.dpad.size"]
    dcx, dcy = dx_ * H, mcy + dyo * H
    eq = spr("hud equip")
    ew = eh * eq.size[0] / eq.size[1]
    putc(hd_, eq, dcx, dcy - arm * H, ew * H, eh * H)
    putc(hd_, ico("Armor_GlassTruth") if "Armor_GlassTruth" in irects else eq, dcx, dcy - arm * H, ew * H * 0.7, ew * H * 0.7)
    putc(hd_, eq.transpose(Image.FLIP_TOP_BOTTOM), dcx, dcy + arm * H, ew * H, eh * H)
    putc(hd_, ico("Armor_Adult_HoverBoot"), dcx, dcy + arm * H, ew * H * 0.7, ew * H * 0.7)
    putc(hd_, ico("Item_Ocarina_Time"), dcx - side * H, dcy, isz2 * H, isz2 * H)
    putc(hd_, spr("navi"), dcx + side * H, dcy, isz2 * H, isz2 * H, 0.6)
    putc(hd_, spr("dpad"), dcx, dcy, csz * H, csz * H)
    for key, icon, n, lab in (("hud.r.rt", "Weapon_Range_Bow", "40", "btn RT"), ("hud.r.x", "Weapon_Sword_Master", "", "btn X")):
        rx_, ry_, rsz = L[key]
        bx, by = W - rx_ * H, ry_ * H
        it = spr("hud item")
        putc(hd_, it, bx, by, rsz * H, rsz * H)
        putc(hd_, ico(icon), bx, by, rsz * H * 0.66, rsz * H * 0.66)
        if n:
            digits(hd_, n, bx + rsz * H * 0.36, by + rsz * H * 0.36, L["hud.count"][0] * H, green=True)
        th, tg = L["hud.tag"]
        g = spr(lab)
        putc(hd_, g, bx, by + tg * H * (rsz / 0.148), th * H * g.size[0] / g.size[1], th * H)
    ay_, ah, apx = L["hud.action"]
    ab = spr("action bar")
    putc(hd_, ab, W / 2, ay_ * H, ah * H * ab.size[0] / ab.size[1], ah * H)
    text_c(hd_, "Talk", W / 2 - 0.02 * H, ay_ * H, apx * H)
    putc(hd_, spr("btn A"), W / 2 + 0.045 * H, ay_ * H, apx * H * 1.1, apx * H * 1.1)
    # the stamina wheel: 170 of 250 stamina (inner wheel full, outer ring 70 of its 150), beside a stand-in for Link
    lx, ly = W * 0.5, H * 0.55
    ImageDraw.Draw(hd_).rounded_rectangle([lx - 40, ly - 150, lx + 40, ly + 150], radius=30, fill=(60, 110, 60, 255))
    wd, wox, woy, segs, per_in, per_out = L["hud.wheel"]
    wcx, wcy = lx + wox * H, ly - 150 + woy * H + 40
    canvas = wd * H * WHEEL["outer"][1] * 1.04  # the sprites' square spans the outer ring
    putc(hd_, spr("wheel bg inner"), wcx, wcy, canvas, canvas)
    putc(hd_, spr("wheel bg outer"), wcx, wcy, canvas, canvas)
    seg_in, seg_out = spr("wheel seg inner"), spr("wheel seg outer")
    green = (0.36, 0.86, 0.32)
    for ring, frac in (("inner", 1.0), ("outer", 70 / per_out)):
        sg = seg_in if ring == "inner" else seg_out
        for i in range(int(segs * frac)):
            rot = tint(sg, green, mul=True).resize((int(canvas), int(canvas)), Image.LANCZOS).rotate(-360 * (i + 0.5) / segs,
                                                                                                     Image.BICUBIC)
            hd_.alpha_composite(rot, (int(wcx - canvas / 2), int(wcy - canvas / 2)))
    # the Skyward Sword gauge (StaminaWheelStyle=1): 30% left, by a second stand-in's waist, drained from the right
    lx2 = W * 0.3
    ImageDraw.Draw(hd_).rounded_rectangle([lx2 - 40, ly - 150, lx2 + 40, ly + 150], radius=30, fill=(60, 110, 60, 255))
    sd, sox, soy, ssegs = L["hud.sswheel"]
    scv = sd * H * SSWHEEL_RMAX
    scx, scy = lx2 + sox * H, ly + soy * H  # the stand-in's middle is its waist
    sz = (int(scv), int(scv))
    hd_.alpha_composite(tint(spr("sswheel face"), (0.6, 0.92, 0.2), mul=True).resize(sz, Image.LANCZOS),
                        (int(scx - scv / 2), int(scy - scv / 2)))
    emp = spr("sswheel empty").resize(sz, Image.LANCZOS)
    for i in range(int(ssegs * 0.7)):
        hd_.alpha_composite(emp.rotate(-360 * (i + 0.5) / ssegs, Image.BICUBIC), (int(scx - scv / 2), int(scy - scv / 2)))
    hd_.alpha_composite(spr("sswheel frame").resize(sz, Image.LANCZOS), (int(scx - scv / 2), int(scy - scv / 2)))
    hd_.convert("RGB").save(PREVIEW / "hud_preview.png")
    print(f"previews -> {PREVIEW}")


# ------------------------------------------------------------------------------------------------ main
def main() -> None:
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--preview", action="store_true")
    a = ap.parse_args()
    OUT_TEX.mkdir(parents=True, exist_ok=True)
    sheet, rects = sprites().pack()
    write_dds(OUT_TEX / "menu.dds", sheet)
    isheet, irects = big_icons().pack()
    write_dds(OUT_TEX / "menu_icons.dds", isheet)
    text = write_text()
    cfg = ["# Remake-style item menu and HUD (tools/make_oot_menu.py): sprites in menu.dds, icons in menu_icons.dds,",
           "# Items-page cells (menu units: 3840x2160 canvas, centre origin, y down), layout numbers."]
    cfg += [f"sprite {k}\t{x} {y} {w} {h}" for k, (x, y, w, h) in rects.items()]
    cfg += [f"icon {k}\t{x} {y} {w} {h}" for k, (x, y, w, h) in irects.items()]
    cfg += [f"cell {i}\t{x} {y} {s} {v}" for i, (x, y, s, v) in enumerate(CELLS)]
    cfg += [f"L {k}\t{' '.join(str(v) for v in vals)}" for k, vals in LAYOUT.items()]
    cfg.append(f"L shape.scale\t{SHAPE_SCALE}")
    cfg += [f"L shape.{n}\t{w:.0f} {h:.0f} {ICON_FILL.get(n, 0.9)}" for n, (w, h) in sorted(SHAPE_BOX.items())]
    OUT_CFG.write_text("\n".join(cfg) + "\n", encoding="utf-8")
    print(f"menu.dds {sheet.size[0]}x{sheet.size[1]} ({len(rects)} sprites), menu_icons.dds {isheet.size[0]}x"
          f"{isheet.size[1]} ({len(irects)} icons), {len(text)} item texts -> {OUT_TEX}, {OUT_CFG.name}, {OUT_TXT.name}")
    if a.preview:
        preview(sheet, rects, isheet, irects, text)


if __name__ == "__main__":
    main()
