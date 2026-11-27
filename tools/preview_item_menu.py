"""Offline preview of the Skyrim-side OoT item menu: the layout of src/item_menu.inl Draw() redone with PIL, on the
same sprites (mod/textures/oot/items, OoTBridgeItemMenu.txt), with live item data from OoT (the reader's ItemWatch
code, run here against a private test mapping). Writes work/items/menu_preview.png.

    python -I tools/preview_item_menu.py [--cursor N] [--width 2560 --height 1440]
"""
from __future__ import annotations

import argparse
import importlib.util
import time
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent


def sprites():
    rects = {}
    for line in (ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeItemMenu.txt").read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#") or "\t" not in line:
            continue
        key, nums = line.split("\t", 1)
        x, y, w, h = map(int, nums.split())
        rects[key] = (x, y, x + w, y + h)
    return rects, Image.open(ROOT / "work" / "items" / "icons_preview.png").convert("RGBA"), \
        Image.open(ROOT / "work" / "items" / "text_preview.png").convert("RGBA")


def live_items():
    spec = importlib.util.spec_from_file_location("r", ROOT / "tools" / "ootbridge_reader.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    m.log = lambda s: None
    blk = m.map_items_block("Local\\OoTBridge_Items_preview")
    m.map_items_block = lambda name=None: blk
    m.ItemWatch()
    t = time.time()
    while not blk.valid and time.time() - t < 60:
        time.sleep(0.3)
    time.sleep(0.5)
    slots = []
    for k in range(blk.slotCount):
        s = blk.slots[k]
        slots.append(dict(value=s.value.decode(), icon=s.icon.decode(), name=s.name.decode(), count=s.count,
                          owned=s.owned, usable=s.usable))
    return slots, blk.rtValue.decode(), blk.columns


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--cursor", type=int, default=-1)
    ap.add_argument("--width", type=int, default=2560)
    ap.add_argument("--height", type=int, default=1440)
    a = ap.parse_args()
    rects, icons, text = sprites()
    slots, rt, cols = live_items()
    W, H = a.width, a.height
    img = Image.new("RGBA", (W, H), (70, 90, 110, 255))  # stand-in for the game

    def put(sheet, key, x, y, w, h, tint=(1, 1, 1, 1)):
        r = rects.get(key)
        if not r:
            return
        spr = sheet.crop(r).resize((max(1, int(w)), max(1, int(h))), Image.LANCZOS)
        if tint != (1, 1, 1, 1):
            px = spr.load()
            for yy in range(spr.size[1]):
                for xx in range(spr.size[0]):
                    p = px[xx, yy]
                    px[xx, yy] = (int(p[0] * tint[0]), int(p[1] * tint[1]), int(p[2] * tint[2]), int(p[3] * tint[3]))
        img.alpha_composite(spr, (int(x), int(y)))

    def label(key, x, y, k, tint=(1, 1, 1, 1)):
        r = rects.get(key)
        if not r:
            return 0
        w, h = (r[2] - r[0]) * k, (r[3] - r[1]) * k
        put(text, key, x, y, w, h, tint)
        return w

    count = len(slots)
    rows = (count + cols - 1) // cols
    cell = H * 0.1
    gap = cell * 0.1
    gridW, gridH = cols * cell + (cols - 1) * gap, rows * cell + (rows - 1) * gap
    k = H / 1440.0
    padX, top, bottom = cell * 0.5, cell * 0.9, cell * 1.1
    panelW, panelH = gridW + 2 * padX, gridH + top + bottom
    px, py = (W - panelW) * 0.5, (H - panelH) * 0.45
    put(icons, "ui white", px - 3, py - 3, panelW + 6, panelH + 6, (0.55, 0.43, 0.27, 0.9))
    put(icons, "ui white", px, py, panelW, panelH, (0.06, 0.045, 0.03, 0.88))
    label("label #title", px + padX, py + top * 0.18, k * 1.2)
    gx, gy = px + padX, py + top
    cur = a.cursor if a.cursor >= 0 else next((i for i, s in enumerate(slots) if s["value"] == rt), 0)
    for i, s in enumerate(slots):
        x, y = gx + (i % cols) * (cell + gap), gy + (i // cols) * (cell + gap)
        on_rt = s["value"] and s["value"] == rt
        put(icons, "ui equipped" if on_rt else "ui slot", x, y, cell, cell)
        if s["value"] and s["owned"]:
            put(icons, "icon " + s["icon"], x + cell * 0.06, y + cell * 0.06, cell * 0.88, cell * 0.88,
                (1, 1, 1, 1) if s["usable"] else (0.45, 0.45, 0.45, 0.55))
            if s["count"] >= 0:
                digits = str(s["count"])
                ww = sum((rects["digit " + ch][2] - rects["digit " + ch][0]) * k * 1.05 * 0.72 for ch in digits)
                xx = x + cell * 0.96 - ww
                for ch in digits:
                    r = rects["digit " + ch]
                    dw, dh = (r[2] - r[0]) * k * 1.05, (r[3] - r[1]) * k * 1.05
                    put(text, "digit " + ch, xx - dw * 0.14, y + cell - dh, dw, dh)
                    xx += dw * 0.72
        if on_rt:
            label("label #rt", x + cell * 0.02, y - cell * 0.02, k * 0.9, (1, 0.85, 0.35, 1))
        if i == cur:
            put(icons, "ui cursor", x - cell * 0.06, y - cell * 0.06, cell * 1.12, cell * 1.12)
    s = slots[cur]
    ty = gy + gridH + bottom * 0.12
    if s["value"] and s["owned"]:
        label("label " + s["name"], gx, ty, k * 1.05, (1, 1, 1, 1) if s["usable"] else (0.6, 0.6, 0.6, 1))
    label("label #hint", gx, ty + bottom * 0.45, k * 0.95, (0.85, 0.8, 0.7, 0.9))
    out = ROOT / "work" / "items" / "menu_preview.png"
    img.convert("RGB").save(out)
    print(out, "RT", rt, "cursor", cur)


if __name__ == "__main__":
    main()
