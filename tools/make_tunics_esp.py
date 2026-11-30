"""The Zora and Goron tunics' plugin (user, 2026-11-29: "zora tunic will let you breathe underwater ... the gorgon tunic
would do ... a high fire resist"; then "zora tunic can also give frost resist on top of underwater breathing, as well as
letting you swim in cold water without penalties for survival mode and mods that add debuffs to cold water").

Writes mod/OoTBridgeTunics.esp: a light (ESL-flagged) plugin, master Skyrim.esm, two ability spells built only from
Skyrim's own constant-effect magic effects (the racial ones):
  - SPEL OoTBridge_ZoraTunic  (local 0x800) "Zora Tunic":  AbWaterbreathing (0xAA01C, as the Argonians'),
                                                           AbResistFrost (0x24315) --frost %
  - SPEL OoTBridge_GoronTunic (local 0x801) "Goron Tunic": AbResistFire (0x24314) --fire %
OoTBridgeSkyrim.dll gives the player the worn tunic's ability while following adult Link and takes it off otherwise
(src/tunics.inl), sets the magnitudes from the INI at data load, and makes cold-water effects (Survival Mode's freezing
water check, and any listed in the INI) need "not HasSpell(OoTBridge_ZoraTunic)". The plugin carries no game data.

usage: python -I tools/make_tunics_esp.py [--frost 50] [--fire 75] [--out mod/OoTBridgeTunics.esp]
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
AB_WATERBREATHING, AB_RESIST_FROST, AB_RESIST_FIRE = 0x000AA01C, 0x00024315, 0x00024314  # Skyrim.esm MGEFs
ZORA_FORM, GORON_FORM = 0x01000800, 0x01000801  # local 0x800 / 0x801 (master Skyrim.esm is index 00)
ZORA_DESC = "Lets you breathe underwater, resists frost, and keeps freezing water from chilling you."
GORON_DESC = "A heat-resistant tunic from Goron City: fire and flames hurt you far less."


def zstr(s: str) -> bytes:
    return s.encode("cp1252") + b"\0"


def sub(sig: bytes, data: bytes) -> bytes:
    return sig + struct.pack("<H", len(data)) + data


def record(sig: bytes, flags: int, form: int, body: bytes) -> bytes:
    return sig + struct.pack("<IIIHHHH", len(body), flags, form, 0, 0, 44, 0) + body


def group(label: bytes, body: bytes) -> bytes:
    return b"GRUP" + struct.pack("<I", 24 + len(body)) + label + struct.pack("<iHHHH", 0, 0, 0, 0, 0) + body


def ability(edid: str, name: str, desc: str, effects: list[tuple[int, float]]) -> bytes:
    # SPIT: cost, flags (manual cost), type 4 = ability, charge time, cast type 0 = constant effect, delivery 0 = self,
    # cast duration, range, half-cost perk (none)
    spit = struct.pack("<IIIfIIffI", 0, 1, 4, 0.0, 0, 0, 0.0, 0.0, 0)
    body = (sub(b"EDID", zstr(edid)) + sub(b"OBND", bytes(12)) + sub(b"FULL", zstr(name)) +
            sub(b"DESC", zstr(desc)) + sub(b"SPIT", spit))
    for mgef, magnitude in effects:
        body += sub(b"EFID", struct.pack("<I", mgef)) + sub(b"EFIT", struct.pack("<fII", magnitude, 0, 0))
    return body


def build(frost: float, fire: float) -> bytes:
    zora = ability("OoTBridge_ZoraTunic", "Zora Tunic", ZORA_DESC,
                   [(AB_WATERBREATHING, 0.0), (AB_RESIST_FROST, frost)])
    goron = ability("OoTBridge_GoronTunic", "Goron Tunic", GORON_DESC, [(AB_RESIST_FIRE, fire)])
    hedr = struct.pack("<fiI", 1.71, 2, 0x802)  # version, records, next object id
    tes4 = (sub(b"HEDR", hedr) + sub(b"CNAM", zstr("OoTR Bridge")) +
            sub(b"SNAM", zstr("The Zora and Goron tunics' abilities for OoTBridgeSkyrim.dll.")) +
            sub(b"MAST", zstr("Skyrim.esm")) + sub(b"DATA", struct.pack("<Q", 0)))
    ESL = 0x200
    return record(b"TES4", ESL, 0, tes4) + group(b"SPEL", record(b"SPEL", 0, ZORA_FORM, zora) +
                                                 record(b"SPEL", 0, GORON_FORM, goron))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--frost", type=float, default=50.0, help="Zora Tunic frost resistance %% (the DLL resets it)")
    ap.add_argument("--fire", type=float, default=75.0, help="Goron Tunic fire resistance %% (the DLL resets it)")
    ap.add_argument("--out", type=Path, default=ROOT / "mod" / "OoTBridgeTunics.esp")
    a = ap.parse_args()
    out = build(a.frost, a.fire)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_bytes(out)
    print(f"wrote {a.out} ({len(out)} bytes): SPEL OoTBridge_ZoraTunic 0x800 (water breathing, frost {a.frost:g}%), "
          f"OoTBridge_GoronTunic 0x801 (fire {a.fire:g}%)")


if __name__ == "__main__":
    main()
