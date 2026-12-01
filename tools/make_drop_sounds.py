"""The remake's pickup sounds for the OoT-style drops (user, 2026-11-28: "oot style item drops depending on what is
destroyed, so i can also find stuff like ammo, hearts and magic bottles"), as WAV files for src/oot_drops.inl.

    python -I tools/make_drop_sounds.py
in:  romfs/Sound/Resource/Stream/<sound>.bwav (the full clips; the user's own romfs), found through the banks
     romfs/Sound/Resource/<bank>.bars.zs (zstd with romfs/Pack/ZsDic.pack.zs), whose own BWAVs are often prefetch only
out: mod/sound/oot/drops/<sound>.wav (16-bit PCM mono, the clip's own rate). Game-derived: stays local.

BARS (v1.2, little endian): "BARS", u32 size, u16 BOM, u16 version, u32 count, count x u32 name CRC, count x
(u32 AMTA offset, u32 BWAV offset). Each AMTA block (u32 size at +8) holds its sound's name; the BWAV at the paired
offset is decoded by make_link_voices.read_bwav (DSP ADPCM / PCM16).
"""
from __future__ import annotations

import importlib.util
import re
import struct
import sys
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import oot_banc  # noqa: E402
import zstandard as zstd  # noqa: E402

spec = importlib.util.spec_from_file_location("voices", ROOT / "tools" / "make_link_voices.py")
V = importlib.util.module_from_spec(spec)
spec.loader.exec_module(V)

RES = oot_banc.ROMFS / "Sound" / "Resource"
OUT = ROOT / "mod" / "sound" / "oot" / "drops"
# bank -> the sounds taken from it
WANTED = {
    "UI_Static.Product.111": ["SE_UI_PickUp_Rupee00", "SE_UI_PickUp_Item00", "SE_Sys_HeartRecover00", "SE_Sys_MagicRecover00"],
    "DropItem": ["SE_Obj_DropStart00", "SE_Obj_DropItem_Vanish00"],
    "Obj_Rupee_Green": ["SE_Obj_Rupee_Appear00", "SE_Obj_Rupee_Land00"],
    # the grass bush cut (Vanish) and brushed (Shake), for src/grass_cut.inl (2026-11-29)
    "Obj_Plant_Grass_A_01": ["SE_Obj_PlandGrass_Vanish00", "SE_Obj_PlandGrass_Vanish01", "SE_Obj_PlandGrass_Vanish02",
                             "SE_Obj_PlandGrass_Shake01", "SE_Obj_PlandGrass_Shake02"],
}
# the tools' own sounds (user, 2026-11-29: "stuff like arrows and the hammer have no audio cues at all") ->
# mod/sound/oot/items, played by item_tools.inl ToolSound
TOOLS_OUT = ROOT / "mod" / "sound" / "oot" / "items"
TOOLS = {
    "Weapon_Range_Bow": ["SE_Weapon_Range_Bow_Draw00", "SE_Weapon_Range_Bow_Release00", "SE_Weapon_FireArrow_Shoot00",
                         "SE_Weapon_IceArrow_Shoot00", "SE_Weapon_LightArrow_Shoot00"],
    "Weapon_Hammer": ["SE_Weapon_Hammer_AttackSwing00", "SE_Weapon_Hammer_AttackSideSwing00"],
    # the bomb's blast (src/bomb_fx.inl via item_tools.inl Explode, 2026-11-30: "a custom explosion, similar to the one in oot")
    "Item_Bomb": ["SE_Item_Bomb_Explosion00", "SE_Item_Bomb_Explosion01"],
    "Item_DekuNut": ["SE_Item_DekuNut_Explosion00"],
    "Item_Bombchu": ["SE_Item_BombChu_Blink00"],   # the bombchu's blink (item_tools.inl, 2026-12-01)   # the nut's burst (bomb_fx.inl via item_tools.inl)
    "Player_Adult": ["SE_Player_Adult_Hammer_GroundHit_Stone00", "SE_Player_Adult_Hammer_GroundHit_Soil00",
                     "SE_Player_Adult_WallHit"],  # rolling into a wall (src/hit_react.inl, 2026-12-01)
    "Player_Child": ["SE_Player_Child_WallHit"],
    # the shield deflect's clang (src/shield_deflect.inl): blades, claws / fists, arrows sent back; adult and child
    "Player": [f"SE_ReactionHit_Guard_Shield{s}_{k}" for s in ("Hylian", "Deku")
               for k in ("EnemySword00", "EnemySword01", "BodySoft00", "BulletWood00")] +
              # magic caught on the Mirror Shield (src/mirror_shield.inl): the remake's guard sounds per element
              [f"SE_ReactionHit_Guard_ShieldHylian_{k}00" for k in ("Fire", "Ice", "Thunder", "Beam")],
    # the Mirror Shield (src/mirror_shield.inl, 2026-11-29): a spell bounced back, the charge levels per element
    # (fire / ice; shock and plain magic use the ice set's lighter tone), a lost charge, the released beam
    "Weapon_Shield_Mirror": ["SE_Weapon_Shield_Mirror_BeamReflected00", "SE_Weapon_Shield_Mirror_ChargeFailure_00"] +
                            [f"SE_Weapon_Shield_Mirror_Charge{e}_Level{n}_Start00" for e in ("Fire", "Ice") for n in (1, 2, 3)],
    "Twinrova_Bullet_FireBeam": ["SE_MirrorShield_Bullet_FireChargeBeam_BeamTop00"],
    "Weapon_Range_SlingShot": ["SE_Weapon_Range_SlingShot_Charge_00", "SE_Weapon_Range_SlingShot_Release_00"],
    "Weapon_DekuStick": ["SE_DekuStick_AttackWoosh_00", "SE_DekuStick_AttackWoosh_01"],
    # the sword's hits (src/hit_fx.inl, 2026-12-01): a hit, the killing blow, a hit that does nothing, a wall struck
    "ReactionHit": ["SE_ReactionHit_HitSword00", "SE_ReactionHit_HitSwordCritical", "SE_ReactionHit_Mukou_Metal00",
                    "SE_ReactionHit_HitObj_Stone00", "SE_ReactionHit_HitObj_Stone01", "SE_ReactionHit_HitObj_Stone02"],
}


class _Bytes:
    def __init__(self, name: str, data: bytes):
        self.name, self._d = name, data

    def read_bytes(self) -> bytes:
        return self._d


def bars_entries(d: bytes) -> dict[str, bytes]:
    if d[:4] != b"BARS":
        raise ValueError("not a BARS")
    count = struct.unpack_from("<I", d, 12)[0]
    table = 16 + 4 * count
    pairs = [struct.unpack_from("<II", d, table + 8 * i) for i in range(count)]
    starts = sorted(b for _, b in pairs) + [len(d)]
    out = {}
    for amta, bwav in pairs:
        size = struct.unpack_from("<I", d, amta + 8)[0]
        names = re.findall(rb"[A-Za-z][A-Za-z0-9_]{3,80}", d[amta:amta + size])
        names = [n.decode() for n in names if n not in (b"AMTA",)]
        if not names:
            continue
        end = starts[starts.index(bwav) + 1]
        out[names[0]] = d[bwav:end]
    return out


def main() -> None:
    dec = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for("x.zs"))
    OUT.mkdir(parents=True, exist_ok=True)
    TOOLS_OUT.mkdir(parents=True, exist_ok=True)
    jobs = [(b, s_, OUT) for b, s_ in WANTED.items()] + [(b, s_, TOOLS_OUT) for b, s_ in TOOLS.items()]
    for bank, sounds, out_dir in jobs:
        d = dec.decompress((RES / f"{bank}.bars.zs").read_bytes(), max_output_size=256 << 20)
        entries = bars_entries(d)
        for s in sounds:
            if s not in entries:
                print(f"{bank}: no {s}")
                continue
            # a bank's BWAV is often only the prefetch (its first `pre` samples); the full clip is Stream/<name>.bwav
            stream = V.STREAM / f"{s}.bwav"
            pcm, rate = V.read_bwav(stream) if stream.exists() else V.read_bwav(_Bytes(s, entries[s]))
            peak = float(np.abs(pcm.astype(np.float32)).max()) or 1.0
            pcm = np.clip(pcm.astype(np.float32) * min(1.0, 30000.0 / peak), -32768, 32767).astype("<i2")
            dst = out_dir / f"{s}.wav"
            with wave.open(str(dst), "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(rate)
                w.writeframes(pcm.tobytes())
            print(f"{dst.name}: {len(pcm) / rate:.2f} s at {rate} Hz")


if __name__ == "__main__":
    main()
