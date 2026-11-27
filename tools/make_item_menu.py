"""Build the sprites for the Skyrim-side OoT item menu (src/item_menu.inl) from the remake's own item icons.

    python -I tools/make_item_menu.py
in:  exported/UI_Icon/*.png (tools/bfres2dae/bntxdump.ps1 of romfs UI/Tex/Icon/*.bntx.zs, decompressed with the zs
     dictionary), tools/item_menu_catalog.json
out: mod/textures/oot/items/icons.dds  - 128x128 tiles: every icon the catalogue can show, plus UI tiles
     mod/textures/oot/items/text.dds   - item names, hints and digits, white with a dark outline
     mod/SKSE/Plugins/OoTBridgeItemMenu.txt - where each sprite is: "<kind> <key>\t<x> <y> <w> <h>"
Uncompressed B8G8R8A8 with premultiplied alpha (DirectXTK SpriteBatch's default blend), like make_hud_hearts.py.
Game-derived art: stays in the local mod folder.
"""
from __future__ import annotations

import json
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
ICONS = ROOT / "exported" / "UI_Icon"
CATALOG = json.loads((ROOT / "tools" / "item_menu_catalog.json").read_text())
OUT_TEX = ROOT / "mod" / "textures" / "oot" / "items"
OUT_CFG = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeItemMenu.txt"
TILE = 128
COLS = 8
FONT = Path(r"C:\Windows\Fonts\segoeuib.ttf")
HINTS = {"title": "Items", "hint": "A  put on RT        B  close",
         "adult_only": "Adult Link can't use this", "child_only": "Young Link can't use this", "not_owned": "Not found yet",
         "rt": "RT"}


def write_dds_bgra(path: Path, rgba: np.ndarray) -> None:
    h, w = rgba.shape[:2]
    header = struct.pack(
        "<4s7I44x2I4s5I5I",
        b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8, h, w, w * 4, 0, 1,
        32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000,
        0x1000, 0, 0, 0, 0)
    px = (np.clip(rgba, 0, 1) * 255 + 0.5).astype(np.uint8)
    path.write_bytes(header + px[..., [2, 1, 0, 3]].tobytes())


def premul(im: Image.Image) -> np.ndarray:
    a = np.asarray(im.convert("RGBA")).astype(np.float32) / 255
    a[..., :3] *= a[..., 3:4]
    return a


def icon_names() -> list[str]:
    names = []
    for c in CATALOG["cells"]:
        if not c:
            continue
        names.append(c["icon"])
        if c.get("upgrade"):
            names.append(c["upgrade"]["icon"])
    names += [v[0] for v in CATALOG["bottle_icons"].values()]
    return list(dict.fromkeys(names))


def ui_tiles() -> dict[str, Image.Image]:
    s = 4  # supersample
    out = {}
    # slot: dark rounded square, faint warm border (the remake's item frames are dark brown with a lighter rim)
    im = Image.new("RGBA", (TILE * s, TILE * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([6 * s, 6 * s, (TILE - 6) * s, (TILE - 6) * s], radius=18 * s, fill=(28, 20, 14, 215),
                        outline=(120, 96, 64, 255), width=3 * s)
    out["slot"] = im.resize((TILE, TILE), Image.LANCZOS)
    # cursor: bright gold frame with a soft glow
    im = Image.new("RGBA", (TILE * s, TILE * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([4 * s, 4 * s, (TILE - 4) * s, (TILE - 4) * s], radius=20 * s, outline=(255, 214, 90, 255), width=7 * s)
    glow = im.filter(ImageFilter.GaussianBlur(5 * s))
    out["cursor"] = Image.alpha_composite(glow, im).resize((TILE, TILE), Image.LANCZOS)
    # equipped: warm filled background (behind the item on RT)
    im = Image.new("RGBA", (TILE * s, TILE * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([6 * s, 6 * s, (TILE - 6) * s, (TILE - 6) * s], radius=18 * s, fill=(176, 128, 40, 200))
    out["equipped"] = im.resize((TILE, TILE), Image.LANCZOS)
    # white: solid, for panels (tinted by the plugin)
    out["white"] = Image.new("RGBA", (TILE, TILE), (255, 255, 255, 255))
    return out


def text_image(text: str, size: int) -> Image.Image:
    font = ImageFont.truetype(str(FONT), size)
    x0, y0, x1, y1 = font.getbbox(text)
    pad = 6
    im = Image.new("RGBA", (x1 - x0 + 2 * pad, size + 2 * pad + 6), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.text((pad - x0, pad), text, font=font, fill=(255, 255, 255, 255), stroke_width=3, stroke_fill=(0, 0, 0, 230))
    return im


def main() -> None:
    OUT_TEX.mkdir(parents=True, exist_ok=True)
    OUT_CFG.parent.mkdir(parents=True, exist_ok=True)
    cfg = []
    tiles: list[tuple[str, str, Image.Image]] = []
    for n in icon_names():
        p = ICONS / f"{n}.png"
        if not p.exists():
            raise SystemExit(f"missing icon {p} (run bntxdump on romfs UI/Tex/Icon first)")
        im = Image.open(p).convert("RGBA")
        bb = im.getbbox() or (0, 0, *im.size)  # trim, then fit with a margin
        im = im.crop(bb)
        k = (TILE - 16) / max(im.size)
        im = im.resize((max(1, round(im.size[0] * k)), max(1, round(im.size[1] * k))), Image.LANCZOS)
        t = Image.new("RGBA", (TILE, TILE), (0, 0, 0, 0))
        t.alpha_composite(im, ((TILE - im.size[0]) // 2, (TILE - im.size[1]) // 2))
        tiles.append(("icon", n, t))
    for k, im in ui_tiles().items():
        tiles.append(("ui", k, im))
    rows = (len(tiles) + COLS - 1) // COLS
    atlas = Image.new("RGBA", (COLS * TILE, rows * TILE), (0, 0, 0, 0))
    for i, (kind, key, im) in enumerate(tiles):
        x, y = (i % COLS) * TILE, (i // COLS) * TILE
        atlas.alpha_composite(im, (x, y))
        cfg.append(f"{kind} {key}\t{x} {y} {TILE} {TILE}")
    write_dds_bgra(OUT_TEX / "icons.dds", premul(atlas))

    # text: names (cells, upgrades, bottle contents) + hints + digits, packed in rows
    labels: dict[str, Image.Image] = {}
    for c in CATALOG["cells"]:
        if c:
            labels[c["name"]] = text_image(c["name"], 34)
            if c.get("upgrade"):
                labels[c["upgrade"]["name"]] = text_image(c["upgrade"]["name"], 34)
    for _, nm in CATALOG["bottle_icons"].values():
        labels[nm] = text_image(nm, 34)
    for k, t in HINTS.items():
        labels["#" + k] = text_image(t, 44 if k == "title" else 28)
    digits = {str(d): text_image(str(d), 30) for d in range(10)}
    W = 1024
    placed = []
    x = y = rowh = 0
    for kind, items in (("label", labels), ("digit", digits)):
        for key, im in items.items():
            if x + im.size[0] > W:
                x, y, rowh = 0, y + rowh, 0
            placed.append((kind, key, x, y, im))
            x += im.size[0]
            rowh = max(rowh, im.size[1])
    H = y + rowh
    H = 1 << (H - 1).bit_length()
    text = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    for kind, key, x, y, im in placed:
        text.alpha_composite(im, (x, y))
        cfg.append(f"{kind} {key}\t{x} {y} {im.size[0]} {im.size[1]}")
    write_dds_bgra(OUT_TEX / "text.dds", premul(text))
    OUT_CFG.write_text("# OoT item menu sprites (tools/make_item_menu.py). icon/ui -> icons.dds, label/digit -> text.dds\n"
                       + "\n".join(cfg) + "\n", encoding="utf-8")
    print(f"{len(tiles)} tiles in icons.dds ({atlas.size[0]}x{atlas.size[1]}), {len(placed)} text sprites in "
          f"text.dds ({W}x{H}) -> {OUT_TEX}, {OUT_CFG}")
    atlas.save(ROOT / "work" / "items" / "icons_preview.png")
    text.save(ROOT / "work" / "items" / "text_preview.png")


if __name__ == "__main__":
    main()
