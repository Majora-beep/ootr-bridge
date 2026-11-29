"""The Double Defense perk's plugin (user, 2026-11-29: "can you add a high level perk that is the same as the Double
Defense upgrade in oot? it would add a gold trim around the hearts just like in oot as well").

Writes mod/OoTBridgeDoubleDefense.esp: a light (ESL-flagged) plugin, master Skyrim.esm (only for three keywords), one
record - PERK OoTBridge_DoubleDefense (local form 0x800): playable, one rank, needing Light Armor >= --skill
(GetBaseActorValue, as the vanilla skill perks do). OoT's Double Defense (the Great Fairy's gift) halves the damage Link
takes; the perk does the same with two entry points, built like Skyrim's own:
  - Mod Incoming Damage, multiply by 0.5, no conditions (ghostHalfDamagePerk 0xD205B is the same entry): weapons,
    arrows, bashes, claws and bites;
  - Mod Incoming Spell Magnitude, multiply by 0.5 when the spell has MagicDamageFire / Frost / Shock (the Spell tab of
    Block's Elemental Protection 0x58F69, without its "while blocking" tab): destruction spells, dragon breath.
OoTBridgeSkyrim.dll hangs the perk in the Light Armor constellation at data load (src/double_defense.inl; no skill tree
record is overridden), sets both factors from DoubleDefenseFactor in the INI, and draws the gold-rimmed hearts while the
player has it. The plugin carries no game data.

usage: python -I tools/make_double_defense_esp.py [--skill 90] [--out mod/OoTBridgeDoubleDefense.esp]
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NAME = "Double Defense"
DESC = ("The Great Fairy's blessing: you take half damage from weapons, creatures and elemental magic, and your hearts "
        "gain a golden rim.")
FORM = 0x01000800                    # local 0x800 (master Skyrim.esm is index 00)
GET_BASE_ACTOR_VALUE = 277
EPMAGIC_SPELL_HAS_KEYWORD = 560
AV_LIGHT_ARMOR = 12
OP_GREATER_EQUAL = 3 << 5
OP_EQUAL_OR = 0x01
KW_FIRE, KW_FROST, KW_SHOCK = 0x1CEAD, 0x1CEAE, 0x1CEAF   # Skyrim.esm MagicDamageFire / Frost / Shock
EP_MOD_INCOMING_DAMAGE = 0x24
EP_MOD_INCOMING_SPELL_MAGNITUDE = 0x29
FN_MULTIPLY = 3


def zstr(s: str) -> bytes:
    return s.encode("cp1252") + b"\0"


def sub(sig: bytes, data: bytes) -> bytes:
    return sig + struct.pack("<H", len(data)) + data


def record(sig: bytes, flags: int, form: int, body: bytes) -> bytes:
    return sig + struct.pack("<IIIHHHH", len(body), flags, form, 0, 0, 44, 0) + body


def group(label: bytes, body: bytes) -> bytes:
    return b"GRUP" + struct.pack("<I", 24 + len(body)) + label + struct.pack("<iHHHH", 0, 0, 0, 0, 0) + body


def ctda(op: int, value: float, function: int, param1: int) -> bytes:
    # op/flags, 3 pad, comparison value, function, pad, param 1, param 2, run on (subject), reference, param 3
    c = struct.pack("<B3xfHHIIIIi", op, float(value), function, 0, param1, 0, 0, 0, -1)
    assert len(c) == 32
    return c


def entry(entry_point: int, tabs: int, conditions: bytes, factor: float) -> bytes:
    return (sub(b"PRKE", struct.pack("<BBB", 2, 0, 0)) +            # entry point, rank 0, priority 0
            sub(b"DATA", struct.pack("<BBB", entry_point, FN_MULTIPLY, tabs)) + conditions +
            sub(b"EPFT", b"\x01") + sub(b"EPFD", struct.pack("<f", factor)) + sub(b"PRKF", b""))


def build(skill: float, factor: float) -> bytes:
    data = struct.pack("<?BB??", False, 0, 1, True, False)  # trait, level, ranks, playable, hidden
    spell_tab = sub(b"PRKC", b"\x01") + b"".join(
        sub(b"CTDA", ctda(OP_EQUAL_OR, 1.0, EPMAGIC_SPELL_HAS_KEYWORD, kw)) for kw in (KW_FIRE, KW_FROST, KW_SHOCK))
    perk = (sub(b"EDID", zstr("OoTBridge_DoubleDefense")) + sub(b"FULL", zstr(NAME)) + sub(b"DESC", zstr(DESC)) +
            sub(b"CTDA", ctda(OP_GREATER_EQUAL, skill, GET_BASE_ACTOR_VALUE, AV_LIGHT_ARMOR)) + sub(b"DATA", data) +
            entry(EP_MOD_INCOMING_DAMAGE, 3, b"", factor) +
            entry(EP_MOD_INCOMING_SPELL_MAGNITUDE, 2, spell_tab, factor))
    hedr = struct.pack("<fiI", 1.71, 1, 0x801)  # version, records, next object id
    tes4 = (sub(b"HEDR", hedr) + sub(b"CNAM", zstr("OoTR Bridge")) +
            sub(b"SNAM", zstr("The Double Defense perk for OoTBridgeSkyrim.dll (Light Armor tree).")) +
            sub(b"MAST", zstr("Skyrim.esm")) + sub(b"DATA", struct.pack("<Q", 0)))
    ESL = 0x200
    return record(b"TES4", ESL, 0, tes4) + group(b"PERK", record(b"PERK", 0, FORM, perk))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--skill", type=float, default=90.0, help="Light Armor skill the perk needs")
    ap.add_argument("--factor", type=float, default=0.5, help="damage taken x this (the DLL resets it from the INI)")
    ap.add_argument("--out", type=Path, default=ROOT / "mod" / "OoTBridgeDoubleDefense.esp")
    a = ap.parse_args()
    out = build(a.skill, a.factor)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_bytes(out)
    print(f"wrote {a.out} ({len(out)} bytes): PERK OoTBridge_DoubleDefense 0x800, Light Armor >= {a.skill:g}, "
          f"damage x{a.factor:g}")


if __name__ == "__main__":
    main()
