"""Build the Business Scrub shop data the Skyrim plugin uses (src/scrub_shop.inl): the remake's own lines for the
wandering Business Scrub (the one the Business Scrub seed calls) from your game's text, and the goods with prices.
User, 2026-11-26: "it would be my only way of refilling item counts in game, so i would like to implement it, the only
thing is i think it would cause issues on the OOT side, as it would bring me into the business menu".

    python -I tools/export_scrub_shop.py      -> mod/SKSE/Plugins/OoTBridgeScrubShop.json

Lines: romfs Mals/USen.Product.110.sarc.zs, EventFlowMsg/Enemy_Event.msbt (Enemy_Scrub_Business_*; UTF-8 MSBT, control
tags 0x0E + group/type/size; {SimpleShop_Price} is filled in by the plugin). Prices: the remake keeps them in its AI
logic, not a table, so these are the 1998 game's (edit the JSON to taste); "stock" is OoT's count to raise (the reader
clamps it to Link's bag; itemmenu::RequestAddCount names: Bomb, Bombchu, Arrow, DekuSeed, DekuNut, DekuStick),
"count" how many a bundle holds.
"""
from __future__ import annotations

import json
import struct
import sys
from pathlib import Path

import oead
import zstandard as zstd

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import oot_banc  # noqa: E402

import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
MALS = (_OOTR_GAME / r"romfs\Mals\USen.Product.110.sarc.zs")
OUT = HERE.parent / "mod" / "SKSE" / "Plugins" / "OoTBridgeScrubShop.json"

GOODS = [
    # id, line label, name shown, OoT stock (Int flag), bundle, price
    ("nuts", "DekuNuts_01", "Deku Nuts x5", "DekuNut", 5, 15),
    ("sticks", "DekuStick_01", "Deku Sticks x5", "DekuStick", 5, 25),
    ("seeds", "DekuSeed_01", "Deku Seeds x30", "DekuSeed", 30, 30),
    ("bombs", "Bomb_02", "Bombs x10", "Bomb", 10, 50),
    ("arrows", "Arrow_02", "Arrows x30", "Arrow", 30, 60),
    ("bombchus", "Bombchu_01", "Bombchus x10", "Bombchu", 10, 100),
    ("red", "RedPotion_01", "Red Potion", "", 0, 40),       # Skyrim: health full, on the spot (no bottle needed)
    ("green", "GreenPotion_01", "Green Potion", "", 0, 40),  # Skyrim: magicka full
]
LINES = {
    "arrive_first": "Seed_02", "arrive": "Seed_02_02", "arrive_alt": "Seed_02_01",
    "anything_else": "Greeting_11", "anything_else_alt": "Greeting_12",
    "short": "Common_003", "full": "Common_004", "thanks": "Common_005", "partial": "Common_007",
    "health_waste": "Common_023", "magic_waste": "Common_024",
    "bye_bought": "Common_002", "bye_none": "Common_019",
}


def msbt(data: bytes) -> dict[str, str]:
    secs, o = {}, 0x20
    while o + 16 <= len(data):
        tag = data[o:o + 4]
        size = struct.unpack("<I", data[o + 4:o + 8])[0]
        secs[tag] = data[o + 16:o + 16 + size]
        o = (o + 16 + size + 15) & ~15
    labels = {}
    L = secs[b"LBL1"]
    for i in range(struct.unpack("<I", L[:4])[0]):
        cnt, off = struct.unpack("<II", L[4 + i * 8:12 + i * 8])
        q = off
        for _ in range(cnt):
            ln = L[q]
            name = L[q + 1:q + 1 + ln].decode()
            labels[struct.unpack("<I", L[q + 1 + ln:q + 5 + ln])[0]] = name
            q += 5 + ln
    T = secs[b"TXT2"]
    n = struct.unpack("<I", T[:4])[0]
    offs = list(struct.unpack(f"<{n}I", T[4:4 + 4 * n])) + [len(T)]
    out = {}
    for i in range(n):
        s, b, j = T[offs[i]:offs[i + 1]], bytearray(), 0
        while j < len(s):
            c = s[j]
            if c == 0x0E:
                g, t, sz = struct.unpack("<HHH", s[j + 1:j + 7])
                arg = s[j + 7:j + 7 + sz]
                if g == 2:  # a variable: {name}
                    b += b"{" + arg[2:].split(b"\xff")[0] + b"}"
                elif g == 0 and t == 4 or g == 5:  # page break / pause
                    b += b" "
                j += 7 + sz
                continue
            if c == 0x0F:
                j += 5
                continue
            if c == 0:
                break
            b.append(c)
            j += 1
        out[labels.get(i, str(i))] = b.decode("utf-8", "replace").replace("\n", " ").replace("  ", " ").strip()
    return out


def main():
    raw = MALS.read_bytes()
    try:
        raw = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for(MALS.name)).decompress(raw, max_output_size=256 << 20)
    except Exception:
        raw = zstd.ZstdDecompressor().decompress(raw, max_output_size=256 << 20)
    text = msbt(bytes(oead.Sarc(raw).get_file("EventFlowMsg/Enemy_Event.msbt").data))
    pre = "Enemy_Scrub_Business_"
    lines = {k: text.get(pre + v, "") for k, v in LINES.items()}
    goods = [{"id": g, "name": nm, "line": text.get(pre + lab, ""), "stock": st, "count": n, "price": pr}
             for g, lab, nm, st, n, pr in GOODS]
    missing = [k for k, v in lines.items() if not v] + [g["id"] for g in goods if not g["line"]]
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps({"speaker": "Business Scrub", "lines": lines, "goods": goods}, indent=1, ensure_ascii=False),
                   encoding="utf-8")
    print(f"-> {OUT}: {len(goods)} goods, {sum(1 for v in lines.values() if v)}/{len(lines)} lines; missing: {missing}")
    print("arrive:", lines["arrive"])
    print("nuts:", goods[0]["line"])


if __name__ == "__main__":
    main()
