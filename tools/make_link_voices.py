"""Convert adult Link's combat voice lines from the remake (user's own romfs) to WAV files the Skyrim plugin plays.

    python -I tools/make_link_voices.py
in:  romfs/Sound/Resource/Stream/Vo_PlAdult_<group>_NN.bwav (full clips; Player_Adult.bars only holds 0.3 s
     prefetch copies of them)
out: mod/sound/oot/link/<clip>.wav (16-bit PCM, the clip's own rate) and mod/SKSE/Plugins/OoTBridgeVoices.txt
     ("<group>=<clip>,<clip>,..." per line; the plugin picks one at random per event, never the same twice running).
     Child Link's voice (Vo_PlChild_*) goes in as the same events prefixed "child_" (2026-11-25).

BWAV (Switch, version 1): "BWAV", BOM, version, CRC32, isPrefetch u16, channels u16, then 0x4C bytes per channel:
codec u16 (0 PCM16, 1 DSP-ADPCM), pan u16, rate u32, samples u32, prefetch samples u32, 16 s16 DSP coefficients,
sample data offset u32 (from the BWAV start), prefetch offset u32, loop flag/end/start, predictor/scale u16,
history s16 x2. Multi-channel clips are averaged to mono.
"""
from __future__ import annotations

import struct
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
STREAM = (_OOTR_GAME / r"romfs\Sound\Resource\Stream")
OUT = ROOT / "mod" / "sound" / "oot" / "link"
MANIFEST = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeVoices.txt"
# plugin event -> the remake's voice groups for it
GROUPS = {
    "slash": ["SwordAttack_S", "SwordAttack_M"],
    "slash_big": ["SwordAttack_B"],
    "spin": ["RotaryCut_S", "RotaryCut_B"],
    "jump": ["JumpAttack"],
    "hurt_small": ["Damage_S"],
    "hurt": ["Damage_M"],
    "hurt_big": ["Damage_B"],
    "death": ["Death"],
    # movement (user, 2026-11-26: Link "didnt make any sounds when jumping or anything non combat related")
    "hop": ["Jump_S", "Jump_B"],          # a jump (OoT's auto jump off a ledge, or a hop)
    "sidestep": ["SideStep"],             # Z-targeted side hop
    "backflip": ["BackFlip"],             # Z-targeted back flip
    "climb": ["ClimbSt", "ClimbJump"],    # jumping up to grab a tall ledge (the mantle)
    "climb_top": ["ReachingTop"],         # pulling up over a ledge
    "fall": ["FallingScream"],            # a long drop
    "land_hard": ["LandingDamage"],       # landing from it
    # OoT's tools in Skyrim (src/item_tools.inl calls these; 2026-11-26). A group with "*" is a whole file-name glob.
    "hammer": ["Hammer"],
    "bomb_throw": ["ThrowingBom"],
    "hookshot": ["HookShot"],
    "nut_throw": ["ThrowingNuts"],
    "dins_fire": ["DinsFire_*_Charge"],
    "nayrus_love": ["NayrsLove_*_Charge"],
    # riding a Skyrim horse like Epona (src/epona_ride.inl; 2026-11-29)
    "horse_spur": ["HorseSpurs_*"],       # A: a carrot spent, "Hyah!"
    "horse_ride": ["HorseRide"],          # getting on
    "horse_getoff": ["HorseGetoff"],      # getting off
}
# The horse's own voice (the remake's SE_Horse* streams), played through the same events for both ages: the
# whole stem glob of each, written beside Link's clips.
HORSE_SE = {
    "horse_neigh": ["SE_HorseCmn_Vo_Neigh_*", "SE_Horse_Neigh_0*"],   # spurred
    "horse_excite": ["SE_HorseCmn_Vo_WaitExcite_*"],                 # a fence jump
}
# Child Link lacks some of these: his nearest own clips stand in, so a child never gets the adult voice.
CHILD_GROUPS = {
    "slash": ["SwordAttack_M"],
    "hop": ["Jump_B"],
    "sidestep": ["Jump_B"],
    "backflip": ["Jump_B"],
    "climb": ["Climb", "ClimbJump"],
    "climb_top": ["Climb"],
    "hammer": [],                         # adult-only tools: no child line
    "hookshot": [],
    "nut_throw": ["ThrowingBom"],         # no child nut throw: his bomb throw
    "dins_fire": ["DinsFire_Shoot"],
    "nayrus_love": ["NayrsLove_Charge"],
}


def decode_dsp(data: bytes, start: int, samples: int, coefs: list[int], hist1: int, hist2: int) -> np.ndarray:
    out = np.zeros(samples, np.int16)
    pos, i = start, 0
    while i < samples:
        header = data[pos]
        pos += 1
        pred, scale = (header >> 4) & 0xF, 1 << (header & 0xF)
        c1, c2 = coefs[pred * 2], coefs[pred * 2 + 1]
        for k in range(14):
            if i >= samples:
                break
            byte = data[pos + k // 2]
            nib = (byte >> 4) if k % 2 == 0 else (byte & 0xF)
            if nib >= 8:
                nib -= 16
            s = ((nib * scale) << 11) + 1024 + c1 * hist1 + c2 * hist2
            s >>= 11
            s = max(-32768, min(32767, s))
            out[i] = s
            hist2, hist1 = hist1, s
            i += 1
        pos += 7
    return out


def read_bwav(path: Path) -> tuple[np.ndarray, int]:
    d = path.read_bytes()
    if d[:4] != b"BWAV":
        raise ValueError(f"{path.name}: not a BWAV")
    prefetch, channels = struct.unpack_from("<HH", d, 0x0C)
    chans, rate = [], 0
    for c in range(channels):
        o = 0x10 + c * 0x4C
        codec, _pan, rate, samples, _pre = struct.unpack_from("<HHIII", d, o)
        coefs = list(struct.unpack_from("<16h", d, o + 0x10))
        start = struct.unpack_from("<I", d, o + 0x30)[0]
        _ps, h1, h2 = struct.unpack_from("<Hhh", d, o + 0x44)
        if codec == 1:
            chans.append(decode_dsp(d, start, samples, coefs, h1, h2))
        elif codec == 0:
            chans.append(np.frombuffer(d, "<i2", samples, start).copy())
        else:
            raise ValueError(f"{path.name}: codec {codec} not handled")
    mono = np.mean(np.stack(chans).astype(np.float32), axis=0) if len(chans) > 1 else chans[0].astype(np.float32)
    return np.clip(mono, -32768, 32767).astype(np.int16), rate


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    lines = []
    for who, prefix in (("PlAdult", ""), ("PlChild", "child_")):
      for event, adult_groups in GROUPS.items():
        groups = CHILD_GROUPS.get(event, adult_groups) if prefix else adult_groups
        clips = []
        for g in groups:
            if "*" in g:
                found = sorted(STREAM.glob(f"Vo_{who}_{g}.bwav"))
            else:
                found = sorted(STREAM.glob(f"Vo_{who}_{g}_[0-9][0-9].bwav"))
                found += sorted(STREAM.glob(f"Vo_{who}_{g}_[0-9][0-9]_alt.bwav"))
            for f in found:
                pcm, rate = read_bwav(f)
                peak = int(np.abs(pcm.astype(np.int32)).max())
                with wave.open(str(OUT / f"{f.stem}.wav"), "wb") as w:
                    w.setnchannels(1)
                    w.setsampwidth(2)
                    w.setframerate(rate)
                    w.writeframes(pcm.tobytes())
                clips.append(f.stem)
                print(f"{f.stem}: {len(pcm) / rate:.2f} s at {rate} Hz, peak {peak}")
        if clips:
            lines.append(f"{prefix}{event}={','.join(clips)}")
    for event, globs in HORSE_SE.items():
        clips = []
        for g in globs:
            for f in sorted(STREAM.glob(f"{g}.bwav")):
                pcm, rate = read_bwav(f)
                with wave.open(str(OUT / f"{f.stem}.wav"), "wb") as w:
                    w.setnchannels(1)
                    w.setsampwidth(2)
                    w.setframerate(rate)
                    w.writeframes(pcm.tobytes())
                clips.append(f.stem)
                print(f"{f.stem}: {len(pcm) / rate:.2f} s at {rate} Hz")
        if clips:
            lines.append(f"{event}={','.join(clips)}")
            lines.append(f"child_{event}={','.join(clips)}")
    MANIFEST.parent.mkdir(parents=True, exist_ok=True)
    MANIFEST.write_text("\n".join(lines) + "\n")
    print(f"wrote {len(lines)} events to {MANIFEST}")


if __name__ == "__main__":
    main()
