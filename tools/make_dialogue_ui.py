"""Build the OoT-style dialogue window the Skyrim plugin draws over Skyrim's dialogue menu (src/dialogue_ui.inl),
from the remake's own message-window art and fonts. User, 2026-11-26: "swap skyrims ui to be something similar to oot,
stuff like dialogue windows".

    python tools/make_dialogue_ui.py
in:  exported/UI_Common/ (tools/bfres2dae/bntxdump.ps1 of UI/Layout2Archive/Common.Product.100.Nin_Ounce_NVN2.bntx)
     <romfs>/Font2/Scalable/*.bfotf.zs (zstd, then the Switch font XOR: word 0 ^ 0x7F9A0218 is the key, word 1 ^ key is
     the size, the font follows XORed with the key word by word, big endian)
out: mod/textures/oot/ui/dialogue.dds          - the window pieces, 1600x672 B8G8R8A8, premultiplied alpha
     mod/textures/oot/ui/dialogue_text.spritefont - Cetra Display Pro Medium, 64 px (the remake's emphasis face)
     mod/textures/oot/ui/dialogue_name.spritefont - Cetra Display Pro Medium, 56 px
     mod/textures/oot/ui/dialogue_body.spritefont - Cetra Display Pro Regular, 64 px (the remake's text face: lines, captions)

Atlas layout (the plugin's kRects must match):
     window    (   0,   0, 1467, 400)  shadow + dark base + white deco rim
     button    (   0, 400,  533, 133)  choice, idle
     buttonSel ( 533, 400,  533, 133)  choice, selected (gold rim)
     glow      (1066, 400,  533, 133)  selected glow, drawn pulsing on top
     nameTag   (   0, 533,  220,  80)
     arrow     ( 220, 533,  128, 128)  "next" arrow (points down)

The art is white masks the game tints by layout; the tints here are picked by eye: the window a dark blue-black at 85%,
its rim and the text white, like the remake's talk window.
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

import numpy as np
import zstandard as zstd
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import oot_banc  # noqa: E402  (zstd dictionaries)

SRC = ROOT / "exported" / "UI_Common"
import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
FONTS = (_OOTR_GAME / r"romfs\Font2\Scalable")
OUT = ROOT / "mod" / "textures" / "oot" / "ui"
ATLAS_W, ATLAS_H = 1600, 672


def load(name: str) -> np.ndarray:
    return np.asarray(Image.open(SRC / f"{name}.png").convert("RGBA")).astype(np.float32) / 255


def tint(img: np.ndarray, rgb, alpha=1.0) -> np.ndarray:
    out = img.copy()
    out[..., 0], out[..., 1], out[..., 2] = rgb
    out[..., 3] *= alpha
    return out


def tint_mul(img: np.ndarray, rgb, alpha=1.0) -> np.ndarray:
    out = img.copy()
    out[..., :3] *= np.asarray(rgb, np.float32)
    out[..., 3] *= alpha
    return out


def over(dst: np.ndarray, src: np.ndarray) -> np.ndarray:
    a = src[..., 3:4]
    out = dst.copy()
    out[..., :3] = src[..., :3] * a + dst[..., :3] * dst[..., 3:4] * (1 - a)
    out[..., 3:4] = a + dst[..., 3:4] * (1 - a)
    out[..., :3] = np.where(out[..., 3:4] > 1e-6, out[..., :3] / np.maximum(out[..., 3:4], 1e-6), 0)
    return out


def layers(*imgs: np.ndarray) -> np.ndarray:
    t = np.zeros_like(imgs[0])
    for i in imgs:
        t = over(t, i)
    return t


def dds_bgra(w: int, h: int, rgba_premul: np.ndarray) -> bytes:
    header = struct.pack(
        "<4s7I44x2I4s5I5I",
        b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8, h, w, w * 4, 0, 1,
        32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000,
        0x1000, 0, 0, 0, 0)
    px = (np.clip(rgba_premul, 0, 1) * 255 + 0.5).astype(np.uint8)
    return header + px[..., [2, 1, 0, 3]].tobytes()


def premul(rgba: np.ndarray) -> np.ndarray:
    out = rgba.copy()
    out[..., :3] *= out[..., 3:4]
    return out


def build_atlas() -> None:
    atlas = np.zeros((ATLAS_H, ATLAS_W, 4), np.float32)

    def put(img: np.ndarray, x: int, y: int) -> None:
        h, w = img.shape[:2]
        atlas[y:y + h, x:x + w] = img

    dark = (0.035, 0.045, 0.075)
    # 2026-11-29, against the user's screenshot of the remake's talk window ("i need them to be exactly like that"):
    # a see-through neutral black (the world shows through), the scrollwork a dim grey, not white
    window = layers(tint(load("MessageWindowCommonBaseSh_00"), (0, 0, 0), 0.5),
                    tint_mul(load("MessageWindowCommonBase_00"), (0.022, 0.021, 0.019), 0.64),
                    tint(load("MessageWindowCommonDeco_00"), (0.38, 0.37, 0.34), 0.9))
    put(window, 0, 0)
    base = tint_mul(load("MessageBtnBase_00"), dark, 0.88)
    sh = tint(load("MessageBtnBaseSh_00"), (0, 0, 0), 0.5)
    put(layers(sh, base, tint(load("MessageBtnLine_00"), (0.85, 0.85, 0.85), 0.7)), 0, 400)
    put(layers(sh, tint_mul(load("MessageBtnBase_00"), (0.09, 0.08, 0.05), 0.92),
               tint(load("MessageBtnLineSelect_00"), (1.0, 0.86, 0.42), 1.0)), 533, 400)
    put(tint(load("MessageBtnBaseDecideGlow_00"), (1.0, 0.85, 0.45), 0.8), 1066, 400)
    name = load("MessageNameTextBg_03")
    # the name tag: the remake's soft greyish tan, no bright rim; the "next" arrow white
    put(layers(tint_mul(name, (0.44, 0.41, 0.37), 0.88), tint(load("MessageNameTextBg_01"), (0.55, 0.52, 0.47), 0.5)), 0, 533)
    put(layers(tint(load("AbtnArrowSh_00"), (0, 0, 0), 0.6), tint_mul(load("AbtnArrow_00"), (0.97, 0.97, 0.95))), 220, 533)
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "dialogue.dds").write_bytes(dds_bgra(ATLAS_W, ATLAS_H, premul(atlas)))
    preview = Image.new("RGBA", (ATLAS_W, ATLAS_H), (70, 110, 70, 255))
    preview.alpha_composite(Image.fromarray((np.clip(atlas, 0, 1) * 255).astype(np.uint8)))
    preview.convert("RGB").save(ROOT / "exported" / "dialogue_atlas_preview.png")
    print("dialogue.dds", ATLAS_W, ATLAS_H)


def decrypt_font(name: str) -> bytes:
    p = next(FONTS.glob(name + ".*"))
    data = p.read_bytes()
    try:
        raw = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for(p.name)).decompress(data, max_output_size=64 << 20)
    except Exception:
        raw = zstd.ZstdDecompressor().decompress(data, max_output_size=64 << 20)
    key = struct.unpack(">I", raw[0:4])[0] ^ 0x7F9A0218
    size = struct.unpack(">I", raw[4:8])[0] ^ key
    n = len(raw) // 4
    words = np.frombuffer(raw[:n * 4], dtype=">u4")[2:] ^ np.uint32(key)
    out = words.astype(">u4").tobytes()[:size]
    assert out[:4] in (b"OTTO", b"\0\1\0\0"), f"{name}: not a font after decrypting ({out[:4]!r})"
    return out


# ASCII, Latin-1 and the typographic marks Skyrim's strings use (Windows-1252's 0x80-0x9F block in Unicode).
CHARS = sorted(set(range(32, 127)) | set(range(160, 256)) |
               {0x2018, 0x2019, 0x201C, 0x201D, 0x2013, 0x2014, 0x2026, 0x2022, 0x20AC, 0x0152, 0x0153, 0x0160, 0x0161,
                0x0178, 0x017D, 0x017E, 0x2122})


def make_spritefont(font_name: str, px: int, out: Path) -> None:
    font_bytes = decrypt_font(font_name)
    import io
    font = ImageFont.truetype(io.BytesIO(font_bytes), px)
    ascent, descent = font.getmetrics()
    pad = 2
    glyphs = []
    cells = []
    for c in CHARS:
        ch = chr(c)
        if font.getmask(ch).getbbox() is None and c != 32 and c != 160:
            if font.getlength(ch) == 0:
                continue
        l, t, r, b = font.getbbox(ch, anchor="ls")  # relative to the baseline origin
        adv = font.getlength(ch)
        if r <= l or b <= t:  # a space
            cells.append((c, None, 0, 0, adv))
            continue
        w, h = r - l + 2 * pad, b - t + 2 * pad
        img = Image.new("L", (w, h), 0)
        ImageDraw.Draw(img).text((pad - l, pad - t), ch, font=font, fill=255, anchor="ls")
        cells.append((c, img, l - pad, t - pad, adv))
    # pack in rows
    tex_w = 1024
    x = y = rowh = 0
    placed = []
    for c, img, ox, oy, adv in cells:
        if img is None:
            placed.append((c, (0, 0, 0, 0), ox, oy, adv))
            continue
        if x + img.width > tex_w:
            x, y, rowh = 0, y + rowh + 1, 0
        placed.append((c, (x, y, x + img.width, y + img.height), ox, oy, adv, img))
        x += img.width + 1
        rowh = max(rowh, img.height)
    tex_h = y + rowh + 1
    tex_h = (tex_h + 3) // 4 * 4
    alpha = np.zeros((tex_h, tex_w), np.uint8)
    blob = bytearray(b"DXTKfont")
    blob += struct.pack("<I", len(placed))
    for item in placed:
        c, rect, ox, oy, adv = item[:5]
        if len(item) == 6:
            img = item[5]
            alpha[rect[1]:rect[3], rect[0]:rect[2]] = np.asarray(img)
        width = rect[2] - rect[0]
        # SpriteFont: x += XOffset; draw at (x, y + YOffset); x += width + XAdvance. YOffset from the line top.
        x_off = float(ox)
        y_off = float(oy + ascent)
        x_adv = float(adv - width - ox)
        blob += struct.pack("<I4i3f", c, *rect, x_off, y_off, x_adv)
    line = float(ascent + descent)
    blob += struct.pack("<fI", line, ord("?"))
    # premultiplied white: RGBA all = coverage (DXGI_FORMAT_R8G8B8A8_UNORM = 28)
    rgba = np.repeat(alpha[..., None], 4, axis=2)
    blob += struct.pack("<5I", tex_w, tex_h, 28, tex_w * 4, tex_h)
    blob += rgba.tobytes()
    out.write_bytes(bytes(blob))
    print(out.name, len(placed), "glyphs", tex_w, "x", tex_h, "line", line)


def main() -> None:
    build_atlas()
    # the remake's own text faces (romfs Font2 Font.bfarc: "Normal" = Cetra Display Pro Regular, "NormalBgWhite" = its
    # Medium; Clarimo is only its Japanese fallback) - 2026-11-29, found matching the user's screenshot of the talk window
    make_spritefont("CetraDisplayPro-Medium", 64, OUT / "dialogue_text.spritefont")
    make_spritefont("CetraDisplayPro-Medium", 56, OUT / "dialogue_name.spritefont")
    # the remake's talk window sets its lines and name tags in the regular weight (2026-11-29 screenshot)
    make_spritefont("CetraDisplayPro-Regular", 64, OUT / "dialogue_body.spritefont")


if __name__ == "__main__":
    main()
