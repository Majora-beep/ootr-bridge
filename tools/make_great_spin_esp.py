"""The Great Spin perk's plugin (user, 2026-11-29: "can you add a perk to the skyrim skill tree that will enable the
great spin function in skyrim from OOT").

Writes mod/OoTBridgeGreatSpin.esp: a light (ESL-flagged) plugin, no masters, holding one record - PERK
OoTBridge_GreatSpin (local form 0x800): playable, one rank, no entry points, needing One-Handed >= --skill
(GetBaseActorValue, as the vanilla skill perks do). It carries no game data. The perk does nothing by itself:
OoTBridgeSkyrim.dll checks Player.HasPerk, and at data load hangs it in the One-Handed constellation under Fighting
Stance (src/great_spin.inl), so no skill tree record is overridden and perk overhauls keep theirs.

(2026-11-29, user: "can you make the extra damage and radius from great spin do magic damage in skyrim") Also:
  MGEF OoTBridge_GreatSpinMagicEffect (0x801) - Value Modifier on Health, hostile + detrimental, no duration / area,
       resisted by Magic Resistance (AV 44), no magic skill (no XP), fire and forget, target actor, no visuals (the
       plugin draws the whirl). Layout checked against Skyrim.esm's FireDamageFFAimed / EnchAbsorbHealthFFContact.
  SPEL OoTBridge_GreatSpinMagic (0x802) - a spell (type 0), manual cost 0, fire and forget, target actor, the effect
       at magnitude 1: the plugin casts it with CastSpellImmediate and the Great Spin's magic damage as the magnitude
       override, so Magic Resistance and Spell Absorption apply as to any spell.

usage: python -I tools/make_great_spin_esp.py [--skill 30] [--out mod/OoTBridgeGreatSpin.esp]
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NAME = "Great Spin"
DESC = ("Hold the sword button until your blade glows, then let go: the spin attack becomes OoT's Great Spin, reaching "
        "much farther; its extra power is magic damage. Costs magic.")
FORM = 0x800
MGEF_FORM, SPEL_FORM = 0x801, 0x802
AV_HEALTH, AV_RESIST_MAGIC = 24, 44
GET_BASE_ACTOR_VALUE = 277
AV_ONE_HANDED = 6
OP_GREATER_EQUAL = 3 << 5


def zstr(s: str) -> bytes:
    return s.encode("cp1252") + b"\0"


def sub(sig: bytes, data: bytes) -> bytes:
    return sig + struct.pack("<H", len(data)) + data


def record(sig: bytes, flags: int, form: int, body: bytes) -> bytes:
    return sig + struct.pack("<IIIHHHH", len(body), flags, form, 0, 0, 44, 0) + body


def group(label: bytes, body: bytes) -> bytes:
    return b"GRUP" + struct.pack("<I", 24 + len(body)) + label + struct.pack("<iHHHH", 0, 0, 0, 0, 0) + body


def build(skill: float) -> bytes:
    # CTDA: op/flags, 3 pad, comparison value, function, pad, param 1 (the actor value), param 2, run on (subject),
    # reference, param 3
    ctda = struct.pack("<B3xfHHIIIIi", OP_GREATER_EQUAL, float(skill), GET_BASE_ACTOR_VALUE, 0, AV_ONE_HANDED, 0, 0, 0, -1)
    assert len(ctda) == 32
    data = struct.pack("<?BB??", False, 0, 1, True, False)  # trait, level, ranks, playable, hidden
    perk = (sub(b"EDID", zstr("OoTBridge_GreatSpin")) + sub(b"FULL", zstr(NAME)) + sub(b"DESC", zstr(DESC)) +
            sub(b"CTDA", ctda) + sub(b"DATA", data))
    # MGEF DATA (152 bytes, SSE): flags, base cost, related form, magic skill, resist AV, counter effect count + pad,
    # light, taper weight, hit shader, enchant shader, min skill, spellmaking area, casting time, taper curve, taper
    # duration, second AV weight, archetype, primary AV, projectile, explosion, cast type, delivery, second AV, casting
    # art, hit art, impact data, skill usage mult, dual cast art, dual cast scale, enchant art, hit visuals, enchant
    # visuals, equip ability, image space mod, perk, casting sound level, script AI score, script AI delay
    HOSTILE, DETRIMENTAL, NO_DURATION, NO_AREA = 0x1, 0x4, 0x200, 0x800
    NONE = 0xFFFFFFFF
    mgef_data = struct.pack("<IfIIIHH" "IfIIIIffff" "IIIIIII" "IIIfIf" "IIIIIII" "ff",
                            HOSTILE | DETRIMENTAL | NO_DURATION | NO_AREA, 0.0, 0, NONE, AV_RESIST_MAGIC, 0, 0,
                            0, 0.0, 0, 0, 0, 0, 0.0, 0.0, 0.0, 0.0,
                            0, AV_HEALTH, 0, 0, 1, 3, NONE,
                            0, 0, 0, 1.0, 0, 1.0, 0, 0, 0, 0, 0, 0, 0, 0.0, 0.0)
    assert len(mgef_data) == 152, len(mgef_data)
    mgef = (sub(b"EDID", zstr("OoTBridge_GreatSpinMagicEffect")) + sub(b"FULL", zstr("Great Spin")) +
            sub(b"DATA", mgef_data) + sub(b"DNAM", zstr("Magic damage from the Great Spin's whirl.")))
    # SPIT: cost, flags (1 = manual cost), type (0 spell), charge time, cast type (1 fire and forget), delivery
    # (3 target actor), cast duration, range, half-cost perk
    spit = struct.pack("<IIIfIIffI", 0, 1, 0, 0.0, 1, 3, 0.0, 0.0, 0)
    spel = (sub(b"EDID", zstr("OoTBridge_GreatSpinMagic")) + sub(b"OBND", bytes(12)) + sub(b"FULL", zstr("Great Spin")) +
            sub(b"DESC", zstr("")) + sub(b"SPIT", spit) + sub(b"EFID", struct.pack("<I", MGEF_FORM)) +
            sub(b"EFIT", struct.pack("<fII", 1.0, 0, 0)))
    hedr = struct.pack("<fiI", 1.71, 3, SPEL_FORM + 1)  # version, records, next object id
    tes4 = (sub(b"HEDR", hedr) + sub(b"CNAM", zstr("OoTR Bridge")) +
            sub(b"SNAM", zstr("The Great Spin perk for OoTBridgeSkyrim.dll (One-Handed tree).")))
    ESL = 0x200
    return (record(b"TES4", ESL, 0, tes4) + group(b"MGEF", record(b"MGEF", 0, MGEF_FORM, mgef)) +
            group(b"SPEL", record(b"SPEL", 0, SPEL_FORM, spel)) + group(b"PERK", record(b"PERK", 0, FORM, perk)))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--skill", type=float, default=30.0, help="One-Handed skill the perk needs")
    ap.add_argument("--out", type=Path, default=ROOT / "mod" / "OoTBridgeGreatSpin.esp")
    a = ap.parse_args()
    out = build(a.skill)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_bytes(out)
    print(f"wrote {a.out} ({len(out)} bytes): PERK OoTBridge_GreatSpin {FORM:#x} (One-Handed >= {a.skill:g}), "
          f"MGEF {MGEF_FORM:#x}, SPEL {SPEL_FORM:#x}")


if __name__ == "__main__":
    main()
