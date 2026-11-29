"""The remake's ocarina sounds for the Skyrim plugin's ocarina (src/ocarina.inl): the five notes and the twelve songs as
Link plays them, from your game's Sound/Resource/Ocarina.bars. User, 2026-11-27: "start working on the songs".

    python -I tools/export_ocarina.py      -> mod/sound/oot/ocarina/<name>.wav (Ocarina_D ... Ocarina_SunSong)

BARS (TotK-style): "BARS", u32 size, u16 BOM, u16 version, u32 count, count x u32 name hash, count x (u32 AMTA offset,
u32 BWAV offset). The name is the "Ocarina_*" string inside each AMTA block. BWAV -> PCM with make_link_voices.py's
decoder (DSP-ADPCM).
"""
from __future__ import annotations

import importlib.util
import re
import struct
import sys
import tempfile
import wave
from pathlib import Path

import zstandard as zstd

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import oot_banc  # noqa: E402

spec = importlib.util.spec_from_file_location("voices", ROOT / "tools" / "make_link_voices.py")
V = importlib.util.module_from_spec(spec)
spec.loader.exec_module(V)

import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_GAME = _ootr_paths.game()  # the Longshot game folder (any name)
BARS = (_OOTR_GAME / r"romfs\Sound\Resource\Ocarina.bars.zs")
OUT = ROOT / "mod" / "sound" / "oot" / "ocarina"
# OoT's five notes (A, C-down, C-right, C-left, C-up) and the twelve songs; the other chromatic notes are left out
WANTED = {"Ocarina_D", "Ocarina_F", "Ocarina_A", "Ocarina_B", "Ocarina_HighD",
          "Ocarina_ZeldaLullaby", "Ocarina_EponaSong", "Ocarina_SariaSong", "Ocarina_SunSong", "Ocarina_TimeSong",
          "Ocarina_StormSong", "Ocarina_ForestMinuet", "Ocarina_FireBolero", "Ocarina_WaterSerenade",
          "Ocarina_SpiritRequiem", "Ocarina_ShadowNocturne", "Ocarina_LightPrelude"}


STREAM = BARS.parent / "Stream"
# The notes go out whole (7.2 s, no loop): the plugin holds a note as long as its button is held and stops it with the
# remake's own release. From the remake's SLink2 (romfs/SLink2/slink2.Product.111.bslnk, user with the 112 ocarina
# asset calls, 2026-11-29): "Ocarina_<note>" plays RuntimeAssetName Ocarina_<note> in group OcarinaPlaying on bone
# Performer_Head, Volume and Pitch left at their defaults (1.0), StopFrame 3 (a 3-frame fade when the note stops); each
# song is "Melody_<song>" -> Ocarina_<song> in the same group, also at default volume and pitch. So the files play
# unscaled and at their own rate. (Before 2026-11-29 the notes were cut to 0.75 s with a 0.12 s fade.)
UI = {"SE_Sys_UIOcarina_Open00": "ui_open", "SE_Sys_UIOcarina_Close00": "ui_close",
      "SE_Sys_OcarinaWindow_Success00": "ui_success", "SE_Sys_OcarinaWindow_Error00": "ui_error",
      "SE_Ocarina_StormSong00": "storm"}


def write_wav(path: Path, pcm, rate: int) -> None:
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())


def main() -> None:
    # The Ocarina.bars bank only holds prefetch heads; the full sounds are the Stream folder's BWAVs of the same names.
    import numpy as np
    OUT.mkdir(parents=True, exist_ok=True)
    done = []
    for name in sorted(WANTED) + sorted(UI):
        src = STREAM / f"{name}.bwav"
        if not src.exists():
            print("  missing", src.name)
            continue
        pcm, rate = V.read_bwav(src)
        out = UI.get(name, name)
        write_wav(OUT / f"{out}.wav", pcm, rate)
        done.append(out)
        print(f"  {out}: {len(pcm) / rate:.2f} s at {rate} Hz")
    print(f"-> {OUT}: {len(done)} sounds")


if __name__ == "__main__":
    main()


# ---- song data and the ocarina screen's art (same run) ----
import json  # noqa: E402

# OoT's notes: A = D4 (A button), v = F4 (C-down), > = A4 (C-right), < = B4 (C-left), ^ = D5 (C-up)
SONGS = [  # bit, id, notes, sound, effect, default warp map marker (warps only); order = Ocarina_00.msbt titles
    (0, "ZeldaLullaby", "<^><^>", "Ocarina_ZeldaLullaby", "calm", ""),
    (1, "EponaSong", "^<>^<>", "Ocarina_EponaSong", "horse", ""),
    (2, "SariaSong", "v><v><", "Ocarina_SariaSong", "clairvoyance", ""),
    (3, "SunSong", ">v^>v^", "Ocarina_SunSong", "sun", ""),
    (4, "TimeSong", ">Av>Av", "Ocarina_TimeSong", "age", ""),
    (5, "StormSong", "Av^Av^", "Ocarina_StormSong", "storm", ""),
    (6, "ForestMinuet", "A^<><>", "Ocarina_ForestMinuet", "warp", "Falkreath"),
    (7, "FireBolero", "vAvA>v>v", "Ocarina_FireBolero", "warp", "Kynesgrove"),
    (8, "WaterSerenade", "Av>><", "Ocarina_WaterSerenade", "warp", "Ilinalta's Deep"),
    (9, "SpiritRequiem", "AvA>vA", "Ocarina_SpiritRequiem", "warp", "Markarth"),
    (10, "ShadowNocturne", "<>>A<>v", "Ocarina_ShadowNocturne", "warp", "Riften"),
    (11, "LightPrelude", "^>^><^", "Ocarina_LightPrelude", "warp", "Whiterun"),
]
COMMON = ROOT / "exported" / "UI_Common"
MALS = (_OOTR_GAME / r"romfs\Mals\USen.Product.110.sarc.zs")
DATA_OUT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeOcarina.json"
UI_OUT = ROOT / "mod" / "textures" / "oot" / "hud" / "ocarina.dds"


def song_texts() -> dict:
    import oead
    spec2 = importlib.util.spec_from_file_location("scrubshop", ROOT / "tools" / "export_scrub_shop.py")
    S = importlib.util.module_from_spec(spec2)
    spec2.loader.exec_module(S)
    raw = MALS.read_bytes()
    try:
        raw = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for(MALS.name)).decompress(raw, max_output_size=256 << 20)
    except Exception:
        raw = zstd.ZstdDecompressor().decompress(raw, max_output_size=256 << 20)
    return S.msbt(bytes(oead.Sarc(raw).get_file("LayoutMsg/Ocarina_00.msbt").data))


def replay_seconds(sound: str, warp: bool) -> float:
    """When the song's effect comes, in seconds into its recording (the plugin waits this long after the replay starts;
    "replay" in the JSON). In OoT the effect follows the replay: the time where the recording's level last stands above
    10% of its peak (the reverb tail left out). A warp song's recording runs on into the warp music (17-21 s): there the
    warp starts with that music, where the level jumps most (the next 0.75 s against the last 0.5 s, 2.5-8 s in)."""
    import numpy as np
    src = STREAM / f"{sound}.bwav"
    if not src.exists():
        return 0.0
    pcm, rate = V.read_bwav(src)
    a = pcm.astype(np.float32)
    hop = int(0.05 * rate)
    env = np.sqrt(np.array([np.mean(a[i:i + hop] ** 2) for i in range(0, len(a) - hop, hop)]) + 1e-6)
    if not warp:
        last = np.nonzero(env >= 0.1 * env.max())[0]
        return round(float((last[-1] + 1) * hop / rate), 2) if len(last) else round(len(a) / rate, 2)
    best, at = 0.0, 4.0
    for k in range(int(2.5 / 0.05), min(len(env) - 15, int(8.0 / 0.05))):
        jump = env[k:k + 15].mean() / (env[k - 10:k].mean() + 1.0)
        if jump > best:
            best, at = jump, k * 0.05
    return round(float(at), 2)


def write_data() -> None:
    t = song_texts()
    songs = [{"bit": b, "id": i, "notes": n, "sound": snd, "effect": eff, "warp": dest,
              "title": t.get(f"Title_{b:02d}", i), "caption": t.get(f"Caption_{b:02d}", ""), "emblem": b,
              "replay": replay_seconds(snd, eff == "warp")}
             for b, i, n, snd, eff, dest in SONGS]
    print("  effect after the replay: " + ", ".join(f"{s['id']} {s['replay']:.2f} s" for s in songs))
    DATA_OUT.write_text(json.dumps({"songs": songs}, indent=1, ensure_ascii=False), encoding="utf-8")
    print(f"-> {DATA_OUT}: {len(songs)} songs; e.g. {songs[3]['title']}: {songs[3]['caption']}")


def write_ui() -> None:
    """Atlas (the plugin's rects must match): parchment (0,0,1024,436); song frame (0,440,160,160); 13 emblems 107 px
    from (160,440), 7 a row; note head (0,660,48,48); A glyph (48,660,93,93); C arrow (141,660,96,96, points down);
    success ring (237,660,171,171); white (408,660,8,8)."""
    import numpy as np
    from PIL import Image

    def load(n, size=None):
        im = Image.open(COMMON / f"{n}.png").convert("RGBA")
        if size and im.size != size:
            im = im.resize(size, Image.LANCZOS)
        return np.asarray(im).astype(np.float32) / 255

    def tint(img, rgb, alpha=1.0, mul=False):
        o = img.copy()
        o[..., :3] = o[..., :3] * np.asarray(rgb, np.float32) if mul else np.asarray(rgb, np.float32)
        o[..., 3] *= alpha
        return o

    def over(dst, src):
        a = src[..., 3:4]
        out = dst.copy()
        out[..., :3] = src[..., :3] * a + dst[..., :3] * dst[..., 3:4] * (1 - a)
        out[..., 3:4] = a + dst[..., 3:4] * (1 - a)
        out[..., :3] = np.where(out[..., 3:4] > 1e-6, out[..., :3] / np.maximum(out[..., 3:4], 1e-6), 0)
        return out

    W, H = 1024, 840
    atlas = np.zeros((H, W, 4), np.float32)

    def put(img, x, y):
        h, w = img.shape[:2]
        atlas[y:y + h, x:x + w] = img

    put(load("OcarinaBgLarge_01", (1024, 436)), 0, 0)
    frame = np.zeros((160, 160, 4), np.float32)
    for layer in (tint(load("OcarinaMelodyBase_00"), (0.05, 0.065, 0.11), 0.9, mul=True),
                  tint(load("OcarinaMelodyDeco_00"), (1, 1, 1), 0.5), tint(load("OcarinaMelodyBgOutline_00"), (1, 0.9, 0.6))):
        frame = over(frame, layer)
    put(frame, 0, 440)
    for k in range(13):
        put(load(f"OcarinaMelodyIcon_{k:02d}"), 160 + (k % 7) * 107, 440 + (k // 7) * 107)
    put(load("OcarinaInputNoteBase"), 0, 660)
    put(load("OcarinaButtonA_00"), 48, 660)
    put(load("Nt_ArrowS_01"), 141, 660)
    put(load("OcarinaSuccessEff_00"), 237, 660)
    atlas[660:668, 408:416] = 1.0
    pm = atlas.copy()
    pm[..., :3] *= pm[..., 3:4]
    px = (np.clip(pm, 0, 1) * 255 + 0.5).astype(np.uint8)
    header = struct.pack("<4s7I44x2I4s5I5I", b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8, H, W, W * 4, 0, 1,
                         32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000, 0x1000, 0, 0, 0, 0)
    UI_OUT.parent.mkdir(parents=True, exist_ok=True)
    UI_OUT.write_bytes(header + px[..., [2, 1, 0, 3]].tobytes())
    prev = Image.new("RGBA", (W, H), (40, 60, 90, 255))
    prev.alpha_composite(Image.fromarray((np.clip(atlas, 0, 1) * 255).astype(np.uint8)))
    prev.convert("RGB").save(ROOT / "exported" / "ocarina_atlas_preview.png")
    print(f"-> {UI_OUT}")


if __name__ == "__main__" and "--data" in sys.argv:
    write_data()
    write_ui()
