"""The remake's item-get fanfares as WAV files for the Skyrim plugin (user, 2026-11-27: "can we do the link discovery
animation and song, whenever finding a key item? the one where he holds it up above his head" - "key or quest item").

    python -I tools/make_item_get_sounds.py
in:  romfs/Sound/Resource/Stream/BGM_ItemGet_{Large,Medium,Small}.bwav (the user's own romfs)
out: mod/sound/oot/fanfare/itemget_{large,medium,small}.wav (16-bit PCM, mono, the stream's own rate) - played by
     src/item_get.inl (Large for quest items, Medium for keys). Game-derived: stays local (deployed to the user's install).
"""
from __future__ import annotations

import importlib.util
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("voices", ROOT / "tools" / "make_link_voices.py")
V = importlib.util.module_from_spec(spec)
spec.loader.exec_module(V)
OUT = ROOT / "mod" / "sound" / "oot" / "fanfare"


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for size in ("Large", "Medium", "Small"):
        src = V.STREAM / f"BGM_ItemGet_{size}.bwav"
        pcm, rate = V.read_bwav(src)
        pcm = np.asarray(pcm)
        peak = float(np.abs(pcm).max()) or 1.0
        pcm = np.clip(pcm * min(1.0, 30000.0 / peak), -32768, 32767).astype("<i2")  # no clipping, not louder than it was
        dst = OUT / f"itemget_{size.lower()}.wav"
        with wave.open(str(dst), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(pcm.tobytes())
        print(f"{dst.name}: {len(pcm) / rate:.2f} s at {rate} Hz")


if __name__ == "__main__":
    main()
