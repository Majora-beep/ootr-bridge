"""Navi's voice for her hints in Skyrim (user, 2026-11-28: "pressing right on the dpad has navi give you a hint in
skyrim"), as WAV files for src/navi_hints.inl.

    python -I tools/make_navi_sounds.py [--lang USen]
in:  romfs/Sound/Resource/NV_<lang>_Custom_Navi.bars.zs (her voice bank) and Npc_Navi.bars.zs (her wing sounds), the
     full clips from romfs/Sound/Resource/Stream/<sound>.bwav when the bank's own BWAV is only the prefetch
out: mod/sound/oot/navi/<Group><NN>.wav - the bank's names without the "NV_<lang>_Custom_Navi_" prefix (Attention00,
     TalkToLink02, Think01, ...) - and SE_Navi_*.wav. Game-derived: stays local.

A hint names its voice by group ("voice": "Think" in a hint file -> one of Think00..Think02 at random); the plugin
looks for <Group>00..<Group>09.
"""
from __future__ import annotations

import argparse
import importlib.util
import sys
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import oot_banc  # noqa: E402
import zstandard as zstd  # noqa: E402

_spec = importlib.util.spec_from_file_location("drops", ROOT / "tools" / "make_drop_sounds.py")
D = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(D)
V = D.V  # make_link_voices: read_bwav, STREAM

RES = oot_banc.ROMFS / "Sound" / "Resource"
OUT = ROOT / "mod" / "sound" / "oot" / "navi"
# her voice groups the hints use (the bank has more: Angry, Sad, Happy, ...; add them here to use them in a hint)
GROUPS = ["Attention", "TalkToLink", "TalkPositive", "Think", "Notice", "Discover", "Greeting", "QuestionS",
          "EncourageS", "SurpriseS", "Happy", "Ease", "TalkEnd"]
WINGS = ["SE_Navi_FlyApproach", "SE_Navi_FlyReturn", "SE_Navi_Emote00"]


def write_wav(dst: Path, pcm: np.ndarray, rate: int) -> None:
    peak = float(np.abs(pcm.astype(np.float32)).max()) or 1.0
    pcm = np.clip(pcm.astype(np.float32) * min(1.0, 30000.0 / peak), -32768, 32767).astype("<i2")
    with wave.open(str(dst), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())


def clip(name: str, entries: dict[str, bytes]):
    stream = V.STREAM / f"{name}.bwav"
    return V.read_bwav(stream) if stream.exists() else V.read_bwav(D._Bytes(name, entries[name]))


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--lang", default="USen", help="voice bank language (USen, EUde, EUfr, JPja, ...)")
    a = ap.parse_args()
    dec = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for("x.zs"))
    OUT.mkdir(parents=True, exist_ok=True)
    prefix = f"NV_{a.lang}_Custom_Navi_"
    voice = D.bars_entries(dec.decompress((RES / f"NV_{a.lang}_Custom_Navi.bars.zs").read_bytes(),
                                          max_output_size=256 << 20))
    n = 0
    for full in sorted(voice):
        short = full[len(prefix):] if full.startswith(prefix) else full
        if not any(short[:len(g)] == g and short[len(g):].isdigit() for g in GROUPS):
            continue
        pcm, rate = clip(full, voice)
        write_wav(OUT / f"{short}.wav", pcm, rate)
        n += 1
        print(f"{short}.wav: {len(pcm) / rate:.2f} s at {rate} Hz")
    wings = D.bars_entries(dec.decompress((RES / "Npc_Navi.bars.zs").read_bytes(), max_output_size=256 << 20))
    for name in WINGS:
        if name not in wings:
            print(f"Npc_Navi: no {name}")
            continue
        pcm, rate = clip(name, wings)
        write_wav(OUT / f"{name}.wav", pcm, rate)
        n += 1
        print(f"{name}.wav: {len(pcm) / rate:.2f} s at {rate} Hz")
    print(f"{n} files -> {OUT}")


if __name__ == "__main__":
    main()
