"""The Zelda audio overhaul (user, 2026-11-30: "can you work on a zelda based music/sound/ui sound overhaul for skyrim";
"feel free to use actual music tracks from OOT"; "try and place the tracks appropriately"). Skyrim's own menu, quest,
level-up and pickup sounds become the remake's, and its music types play Zelda music: the remake's own tracks and,
when their folders are given, the Breath of the Wild / Tears of the Kingdom soundtracks (tools/oot_music.py has the
sources, the renderer and which track plays where).

    python -I tools/make_oot_audio.py [--only ui|music] [--force-music] [--jobs N]   (--list: the mapping)
in:  <game>/romfs/Sound/Resource/Stream/<sound>.bwav  (the remake's system / UI sounds; the user's own romfs)
     <Skyrim Data>/Skyrim.esm                         (the sound descriptors overridden, copied as they are)
out: mod/sound/oot/ui/<sound>.wav   16-bit PCM, mono, the clip's own rate (48 kHz). Game-derived: stays local.
     mod/OoTBridgeAudio.esp         a light (ESL-flagged) plugin, master Skyrim.esm. It overrides Skyrim's sound
                                    descriptors (SNDR) below: each keeps all its own fields (category, output model,
                                    looping, volume) and only its sound files (ANAM) point at the remake's clip.
                                    Built from the user's own Skyrim.esm, so it stays local too.
     mod/SKSE/Plugins/OoTBridgeUISounds.txt  the clips OoTBridgeSkyrim.dll plays for the bridge's own windows
                                    (src/ui_sounds.inl: the OoT item menu, quick select, dialogue window, low hearts)
     mod/music/oot/<track>.xwm      the music (tools/oot_music.py). In the plugin: one music track (MUST) per track
                                    and condition (day / night, Skyrim's normal-fight / boss condition), and Skyrim's
                                    music types (MUSC) overridden with oot_music.MUSIC_MAP's lists, each keeping its
                                    own flags, priority and fade.

Unticking OoTBridgeAudio.esp gives Skyrim's own sounds and music back.

The mapping (descriptor -> the remake's sound) is SNDR_MAP below; a descriptor missing from Skyrim.esm (another
version) is skipped with a note. The clips are decoded with make_link_voices.read_bwav (DSP ADPCM / PCM16).
"""
from __future__ import annotations

import argparse
import importlib.util
import struct
import sys
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import esp_lib  # noqa: E402
import oot_music as M  # noqa: E402

_spec = importlib.util.spec_from_file_location("voices", ROOT / "tools" / "make_link_voices.py")
V = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(V)
_pspec = importlib.util.spec_from_file_location("ootr_paths", ROOT / "tools" / "ootr_paths.py")
P = importlib.util.module_from_spec(_pspec)
_pspec.loader.exec_module(P)

UI_OUT = ROOT / "mod" / "sound" / "oot" / "ui"
ESP_OUT = ROOT / "mod" / "OoTBridgeAudio.esp"
LIST_OUT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeUISounds.txt"
ANAM_DIR = "Data\\Sound\\oot\\ui\\"  # as Skyrim.esm writes its own paths ("Data\Sound\FX\UI\...")

# Skyrim.esm sound descriptor (form id, editor id for the log / a check) -> the remake's sound
SNDR_MAP: list[tuple[int, str, str]] = [
    # menus: the remake's system menu (cursor, A, B), its pause screen (+) and map screen (-)
    (0x0003C751, "UIMenuOKSD", "SE_Sys_SysMenu_DecideS00"),
    (0x0003C752, "UIMenuCancelSD", "SE_Sys_SysMenu_Cansel00"),
    (0x0003C759, "UIMenuFocus", "SE_Sys_SysMenu_Cursor00"),
    (0x0003C753, "UIMenuPrevNextSD", "SE_Sys_MinusMenu_TabMove_R00"),
    (0x00071AE2, "UIJournalTabsSD", "SE_Sys_MinusMenu_TabMove_L00"),
    (0x00077C00, "UIJournalOpen", "SE_Sys_PlusMenu_Open00"),
    (0x00077C01, "UIJournalClose", "SE_Sys_PlusMenu_Close00"),
    (0x0003F2BD, "UIMenuBladeOpenSD", "SE_Sys_MinusMenu_Open00"),
    (0x0003F2BF, "UIMenuBladeCloseSD", "SE_Sys_MinusMenu_Close00"),
    (0x0003F293, "UIInventoryOpenSD", "SE_Sys_PlusMenu_ScrollRight00"),
    (0x0003F2AB, "UIInventorySlideSD", "SE_Sys_PlusMenu_ScrollLeft00"),
    (0x0003C7B0, "UIItemGenericUpSD", "SE_Sys_PlusMenu_ItemEquip00"),
    (0x0006B460, "UIFavorite", "SE_Sys_PlusMenu_ItemEquip00"),
    (0x0006D1C6, "UIActivateFail", "SE_Sys_SysMenu_Error00"),
    (0x00057F93, "UIMenuInactiveSD", "SE_Sys_SysMenu_Error00"),
    (0x000C8C6D, "UISelectOn", "SE_Sys_SysMenu_DecideL00"),
    (0x000C8C6E, "UISelectOff", "SE_Sys_SysMenu_Cansel00"),
    (0x0006BE1F, "UIMagicSelect", "SE_Sys_SysMenu_DecideL00"),
    (0x0006BE20, "UIMagicUnselect", "SE_Sys_SysMenu_Cansel00"),
    (0x00057F92, "UIQuestActive", "SE_Sys_SysMenu_DecideL00"),
    (0x000C6D13, "UIQuestInactive", "SE_Sys_SysMenu_Cansel00"),
    (0x000B5691, "UIStartNewGame", "SE_Sys_SysMenu_DecideL00"),
    # the map: the remake's map cursor and zoom
    (0x0003DE31, "UIMapRollover", "SE_Sys_MinusMenu_ImportantCursor00"),
    # the skills sky
    (0x0006CC6F, "UISkillsFocusSD", "SE_Sys_SysMenu_Cursor00"),
    (0x000604E7, "UISkillsForwardSD", "SE_Sys_MinusMenu_MapZoomIn00"),
    (0x000604E8, "UISkillsBackwardSD", "SE_Sys_MinusMenu_MapZoomOut00"),
    (0x000643FE, "UISkillsPerkSelectASD", "SE_Sys_SysMenu_DecideL00"),
    (0x00064409, "UISkillsPerkSelectBSD", "SE_Sys_SysMenu_DecideL00"),
    (0x00106AD6, "UISkillsPerkSelect2D", "SE_Sys_SysMenu_DecideL00"),
    # progress: a skill up is a Piece of Heart, a level up a Heart Container, quests the remake's guide pop-up, a quest
    # done / a word or spell learned the chime of a song played right
    (0x0003C7CF, "UISkillIncreaseSD", "SE_Sys_PieceofHeart00"),
    (0x00057B44, "UILevelUpSD", "SE_Sys_HeartMax_Up"),
    (0x0003C7D0, "UIQuestNew", "SE_Sys_ActionGuide_Open00"),
    (0x0003C7D1, "UIQuestUpdate", "SE_Sys_ActionGuide_Open00"),
    (0x000BEE60, "UIObjectiveNew", "SE_Sys_ActionGuide_Open00"),
    (0x0003D127, "UIQuestComplete", "SE_Sys_OcarinaWindow_Success00"),
    (0x000ABEF4, "UISkillNewShoutLearned", "SE_Sys_OcarinaWindow_Success00"),
    (0x000ECF93, "UISpellLearned", "SE_Sys_OcarinaWindow_Success00"),
    (0x00068D83, "UIShoutLearnSingle", "SE_Sys_OcarinaWindow_Success00"),
    (0x00068D8A, "UIShoutLearnAll", "SE_Sys_OcarinaWindow_Success00"),
    # pickups: gold is rupees, everything else the remake's item pickup
    (0x0003E952, "ITMGoldUpSD", "SE_UI_PickUp_Rupee00"),
    (0x000899AD, "ITMCoinPouchUp", "SE_UI_PickUp_Rupee00"),
    (0x0003C7BA, "ITMGenericUpSD", "SE_UI_PickUp_Item00"),
]

# the bridge's own windows (src/ui_sounds.inl) -> the remake's sound. Key = the name the DLL asks for.
BRIDGE_SOUNDS: dict[str, str] = {
    "MenuOpen": "SE_Sys_PlusMenu_Open00",            # the item menu (hold Back)
    "MenuClose": "SE_Sys_PlusMenu_Close00",
    "MenuCursor": "SE_Sys_SysMenu_Cursor00",
    "MenuTabLeft": "SE_Sys_PlusMenu_ScrollLeft00",   # LB / RB: the tab before / after
    "MenuTabRight": "SE_Sys_PlusMenu_ScrollRight00",
    "MenuEquip": "SE_Sys_PlusMenu_ItemEquip00",      # an item put on RT
    "MenuError": "SE_Sys_SysMenu_Error00",           # refused (age, not found yet)
    "BootsIron": "SE_UI_EquipmentMenu_Decide_HeavyBoots",
    "BootsHover": "SE_UI_EquipmentMenu_Decide_HoverBoots",
    "Tunic": "SE_UI_EquipmentMenu_Decide_Armor",
    "QuickOpen": "SE_Sys_ShortCut_Open00",           # the RB quick select
    "QuickClose": "SE_Sys_ShortCut_Close00",
    "TextNext": "SE_Sys_MessagePass00",              # the dialogue window: a new line
    "TextEnd": "SE_Sys_MessageEnd00",                # ...and closed
    "HeartAlert": "SE_Sys_HeartAlert",               # low hearts, as OoT beeps
}


def write_wav(name: str) -> tuple[float, int]:
    src = V.STREAM / f"{name}.bwav"
    pcm, rate = V.read_bwav(src)
    # the remake mixes its system sounds quiet (peaks around -18 dBFS) and turns them up in its own mixer; Skyrim plays
    # a file as it is, so each clip is brought to the same peak (-2 dBFS), near Skyrim's own UI sounds
    peak = float(np.abs(pcm.astype(np.float32)).max()) or 1.0
    pcm = np.clip(pcm.astype(np.float32) * (26000.0 / peak), -32768, 32767).astype("<i2")
    with wave.open(str(UI_OUT / f"{name}.wav"), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())
    return len(pcm) / rate, rate


def sub(sig: bytes, data: bytes) -> bytes:
    return sig + struct.pack("<H", len(data)) + data


def record(sig: bytes, flags: int, form: int, body: bytes) -> bytes:
    return sig + struct.pack("<IIIHHHH", len(body), flags, form, 0, 0, 44, 0) + body


def group(label: bytes, body: bytes) -> bytes:
    return b"GRUP" + struct.pack("<I", 24 + len(body)) + label + struct.pack("<iHHHH", 0, 0, 0, 0, 0) + body


def sndr_overrides(esm: bytes) -> tuple[list[bytes], list[str]]:
    want = {f: (e, s) for f, e, s in SNDR_MAP}
    out, notes = [], []
    seen = set()
    for sig, flags, fid, _h, body in esp_lib.iter_records(esm, {b"SNDR"}):
        if fid not in want:
            continue
        edid, snd = want[fid]
        subs = esp_lib.subrecords(body)
        if esp_lib.edid(subs) != edid:
            notes.append(f"{fid:08X}: Skyrim.esm calls it {esp_lib.edid(subs)!r}, not {edid!r}; overridden anyway")
        path = (ANAM_DIR + snd + ".wav").encode("cp1252") + b"\0"
        new, placed = [], False
        for k, v in subs:
            if k == b"ANAM":
                if not placed:
                    new.append([b"ANAM", path])
                    placed = True
                continue
            new.append([k, v])
        if not placed:
            notes.append(f"{edid}: no sound files to replace; skipped")
            continue
        out.append(record(b"SNDR", flags & ~0x40000, fid, esp_lib.pack_subs(new)))  # written uncompressed
        seen.add(fid)
    for f, e, _s in SNDR_MAP:
        if f not in seen and not any(e in n for n in notes):
            notes.append(f"{f:08X} {e}: not in this Skyrim.esm; skipped")
    return out, notes


SINGLE_TRACK = 0x6ED7E048  # MUST CNAM: single track
SILENT_SPACER = 0x000C7027  # Skyrim.esm _MUSExploreSILENT30TypeSpacer
FIRST_FORM = 0x800  # light plugin: new forms from 0x800 (master Skyrim.esm is index 00, ours 01)


def ctda(op: int, value: float, func: int = 18, or_next: bool = False) -> bytes:
    """A condition: op 0 ==, 1 !=, 2 >, 3 >=, 4 <, 5 <=; function 18 = GetCurrentTime; run on the subject."""
    return struct.pack("<B3xfHHIIIIi", (op << 5) | (1 if or_next else 0), value, func, 0, 0, 0, 0, 0, -1)


def music_records(esm: bytes, ready: dict[str, str]) -> tuple[list[bytes], list[bytes], list[str]]:
    """(MUSC overrides, new MUST tracks, notes) for the tracks built."""
    musc, combat_cond = {}, {}
    for sig, flags, fid, _h, body in esp_lib.iter_records(esm, {b"MUSC", b"MUST"}):
        subs = esp_lib.subrecords(body)
        if sig == b"MUSC":
            musc[esp_lib.edid(subs)] = (fid, flags, subs)
        elif fid in (0x00034186, 0x0003418B):  # MUSCombat01 (an ordinary fight), MUSCombatBoss01 (boss / dragon)
            combat_cond["normal" if fid == 0x00034186 else "boss"] = [v for k, v in subs if k == b"CTDA"]
    conds = {
        "day": [ctda(3, 6.0), ctda(4, 19.0)],
        "night": [ctda(3, 19.0, or_next=True), ctda(4, 6.0)],
        **combat_cond,
    }
    tracks, form_of, notes = [], {}, []

    def track_form(name: str, cond: str | None) -> int:
        key = (name, cond)
        if key in form_of:
            return form_of[key]
        form = 0x01000000 | (FIRST_FORM + len(tracks))
        edid = f"OoTBridge_{name}" + (f"_{cond}" if cond else "")
        body = (sub(b"EDID", edid.encode() + b"\0") + sub(b"CNAM", struct.pack("<I", SINGLE_TRACK)) +
                sub(b"ANAM", (M.ANAM_DIR + name + ".wav").encode() + b"\0"))
        if cond:
            cs = conds.get(cond)
            if not cs:
                raise SystemExit(f"condition {cond!r}: not found in Skyrim.esm")
            body += sub(b"CITC", struct.pack("<I", len(cs))) + b"".join(sub(b"CTDA", c) for c in cs)
        tracks.append(record(b"MUST", 0, form, body))
        form_of[key] = form
        return form

    overrides = []
    for edid, entries in M.MUSIC_MAP.items():
        if edid not in musc:
            notes.append(f"{edid}: not in this Skyrim.esm; skipped")
            continue
        fid, flags, subs = musc[edid]
        forms, real = [], 0
        for e in entries:
            if e == M.SIL:
                forms.append(SILENT_SPACER)
                continue
            name, _, cond = e.partition("@")
            if name not in ready:
                continue
            forms.append(track_form(name, cond or None))
            real += 1
        if not real:
            notes.append(f"{edid}: none of its tracks built; Skyrim's own music kept")
            continue
        new = [[k, v] for k, v in subs if k != b"TNAM"] + [[b"TNAM", struct.pack(f"<{len(forms)}I", *forms)]]
        overrides.append(record(b"MUSC", flags & ~0x40000, fid, esp_lib.pack_subs(new)))
    return overrides, tracks, notes


def build_esp(sndrs: list[bytes], muscs: list[bytes] = (), musts: list[bytes] = ()) -> bytes:
    count = len(sndrs) + len(muscs) + len(musts)
    hedr = struct.pack("<fiI", 1.71, count, FIRST_FORM + len(musts))  # version, records, next object id
    tes4 = (sub(b"HEDR", hedr) + sub(b"CNAM", b"OoTR Bridge\0") +
            sub(b"SNAM", b"The Zelda audio overhaul: the remake's UI sounds and Zelda music in Skyrim.\0") +
            sub(b"MAST", b"Skyrim.esm\0") + sub(b"DATA", struct.pack("<Q", 0)))
    ESL = 0x200
    out = record(b"TES4", ESL, 0, tes4)
    for label, recs in ((b"MUSC", muscs), (b"MUST", musts), (b"SNDR", sndrs)):  # Skyrim's group order
        if recs:
            out += group(label, b"".join(recs))
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true", help="print the mapping and stop")
    ap.add_argument("--only", choices=["ui", "music"], help="build only the UI clips or only the music (the plugin "
                    "always gets both: the music already built)")
    ap.add_argument("--force-music", action="store_true", help="rebuild every music track")
    ap.add_argument("--track", action="append", help="build only this music track (repeatable)")
    ap.add_argument("--jobs", type=int, default=0, help="music tracks built at once (default: CPUs - 1)")
    ap.add_argument("--out", type=Path, default=ESP_OUT)
    a = ap.parse_args()
    cfg = P._config()
    if a.list:
        for f, e, s in SNDR_MAP:
            print(f"{f:08X} {e:28s} -> {s}")
        for k, s in BRIDGE_SOUNDS.items():
            print(f"(bridge) {k:19s} -> {s}")
        ok, _notes = M.available(cfg)
        for edid, entries in M.MUSIC_MAP.items():
            print(f"{edid}: " + ", ".join(e if e == M.SIL or e.split("@")[0] in ok else f"({e}: no source)"
                                          for e in entries))
        return

    if a.only != "music":
        UI_OUT.mkdir(parents=True, exist_ok=True)
        clips = sorted({s for _f, _e, s in SNDR_MAP} | set(BRIDGE_SOUNDS.values()))
        missing = [c for c in clips if not (V.STREAM / f"{c}.bwav").is_file()]
        if missing:
            raise SystemExit(f"not in {V.STREAM}: {', '.join(missing)}")
        for c in clips:
            secs, rate = write_wav(c)
            print(f"{c}.wav: {secs:.2f} s at {rate} Hz")
        LIST_OUT.parent.mkdir(parents=True, exist_ok=True)
        LIST_OUT.write_text("# the bridge's own UI sounds (tools/make_oot_audio.py): name=clip under Sound\\oot\\ui\n" +
                            "".join(f"{k}={v}\n" for k, v in BRIDGE_SOUNDS.items()))
        print(f"wrote {LIST_OUT} ({len(BRIDGE_SOUNDS)} sounds for src/ui_sounds.inl)")

    if a.only != "ui":
        ready, notes = M.build_all(cfg, set(a.track) if a.track else None, a.jobs, a.force_music)
    else:
        ready, notes = M.build_all(cfg, only=set(), jobs=1)  # nothing built: what is there already
    for n in notes:
        print("note:", n)

    esm = (P.skyrim_data() / "Skyrim.esm").read_bytes()
    sndrs, snotes = sndr_overrides(esm)
    muscs, musts, mnotes = music_records(esm, ready)
    for n in snotes + mnotes:
        print("note:", n)
    data = build_esp(sndrs, muscs, musts)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_bytes(data)
    print(f"wrote {a.out} ({len(data)} bytes): {len(sndrs)} UI sounds, {len(muscs)} music types on {len(ready)} Zelda "
          f"tracks ({len(musts)} track records)")


if __name__ == "__main__":
    main()
