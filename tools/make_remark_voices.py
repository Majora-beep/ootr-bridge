"""Voices for the NPC remarks (src/outfit_look.inl), spoken with xVASynth's Skyrim voice models.

User, 2026-11-30: "i want it to be my custom voicelines" -> "xVASynth Skyrim voices".

  python -I tools/make_remark_voices.py export [--voices malenord,femalenord] [--missing]
      Reads mod/SKSE/Plugins/OoTBridgeRemarks/*.json and writes work/remark_voices/xvasynth_batch.csv: one row per
      remark and per Skyrim voice type that may say it (from the remark's "speaker", "speakerSex", "speakerRace"),
      game_id skyrim, voice_id sk_<voicetype>, out_path work/remark_voices/wav/<voicetype>/<remark id>.wav.
      Drag that file into xVASynth's batch mode (Skyrim models installed for those voice types; voice types without a
      model are simply skipped). With xVASynth's .lip/.fuz plugin on (lip format Skyrim) its .lip / .fuz are used too.

  python -I tools/make_remark_voices.py build [--install "<your MO2 mods folder>\\OoT Bridge"]
      Takes every clip that exists (wav/<voicetype>/<id>.fuz, or .wav + .lip; a .wav without a .lip gets one from the
      Creation Kit's LipGenerator, Tools\\LipGen), and stages in work/remark_voices/stage:
        OoTBridgeRemarks.esp             light plugin: quest OoTBridgeRemarks (0x800), per voiced remark a topic and
                                         one INFO (its text, GetIsVoiceType OR-ed for the voice types that have a clip)
        Sound\\Voice\\OoTBridgeRemarks.esp\\<VoiceType>\\OoTBridgeR_OoTRemark0001_00000802_1.wav/.lip/.fuz
        Scripts\\OoTBridgeRemarkSay.pex  (mod/scripts/source/OoTBridgeRemarkSay.psc, CK's Papyrus compiler)
        SKSE\\Plugins\\OoTBridgeRemarkVoices.json   remark id -> topic, voice types, seconds (read by the DLL)
      --install copies the staged files into the mod folder (the old voice folder replaced). Tick
      OoTBridgeRemarks.esp in the load order once.

Nothing game-derived is written into the repo: the audio, plugin and map stay in work/ and the mod folder.
"""
import argparse
import csv
import json
import shutil
import struct
import subprocess
import sys
import wave
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
from esp_lib import iter_records, subrecords, edid  # noqa: E402

REMARKS = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeRemarks"
WORK = ROOT / "work" / "remark_voices"
PSC = ROOT / "mod" / "scripts" / "source" / "OoTBridgeRemarkSay.psc"
PLUGIN = "OoTBridgeRemarks.esp"
QUEST_EDID = "OoTBridgeRemarks"
QUEST_LOCAL = 0x800
OWN = 0x01000000  # one master (Skyrim.esm): our forms are index 01 inside the file
GET_IS_VOICE_TYPE = 426

ADULT_M = ["malenord", "maleeventoned", "malecommoner", "maleyoungeager", "maleoldkindly", "maleoldgrumpy", "malebrute",
           "malecommander", "malenordcommander", "maleslycynical", "malecondescending", "maleelfhaughty", "maledarkelf",
           "malecoward", "maledrunk", "malesoldier", "maleguard", "maleorc", "malecommoneraccented",
           "maleeventonedaccented"]
ADULT_F = ["femalenord", "femaleeventoned", "femalecommoner", "femaleyoungeager", "femaleoldkindly", "femaleoldgrumpy",
           "femalecommander", "femalecondescending", "femaleelfhaughty", "femaledarkelf", "femalecoward",
           "femaleshrill", "femalesultry", "femaleorc"]
CHILD = ["malechild", "femalechild"]
GUARD = ["maleguard", "malenordcommander", "malesoldier", "malecommander", "malenord", "femalenord",
         "femalecommander"]
RACES = {"khajiit": ["malekhajiit", "femalekhajiit"], "argonian": ["maleargonian", "femaleargonian"],
         "orc": ["maleorc", "femaleorc"], "dunmer": ["maledarkelf", "femaledarkelf"],
         "darkelf": ["maledarkelf", "femaledarkelf"], "dark elf": ["maledarkelf", "femaledarkelf"],
         "altmer": ["maleelfhaughty", "femaleelfhaughty"], "highelf": ["maleelfhaughty", "femaleelfhaughty"],
         "high elf": ["maleelfhaughty", "femaleelfhaughty"], "bosmer": ["maleelfhaughty", "femaleelfhaughty"],
         "woodelf": ["maleelfhaughty", "femaleelfhaughty"], "wood elf": ["maleelfhaughty", "femaleelfhaughty"]}


def skyrim_data() -> Path:
    paths = json.loads((ROOT / "ootr_paths.json").read_text(encoding="utf-8"))
    return Path(paths["skyrim_data"])


def load_remarks() -> list[dict]:
    """Every remark of the remark files, a later file's id replacing an earlier one (as the DLL loads them)."""
    out: dict[str, dict] = {}
    for path in sorted(REMARKS.glob("*.json")):
        lines = [ln for ln in path.read_text(encoding="utf-8").splitlines() if not ln.lstrip().startswith("//")]
        data = json.loads("\n".join(lines))
        for i, r in enumerate(data.get("remarks", [])):
            r.setdefault("id", f"{path.name}#{i + 1}")
            out[r["id"]] = r
    return list(out.values())


def voices_for(r: dict) -> list[str]:
    sp = r.get("speaker")
    if sp == "child":
        base = CHILD
    elif sp == "guard":
        base = GUARD
    elif sp == "adult":
        base = ADULT_M + ADULT_F
    else:
        base = ADULT_M + ADULT_F + CHILD
    races = r.get("speakerRace", [])
    if isinstance(races, str):
        races = [races]
    mapped = [v for x in races for v in RACES.get(x.lower().removesuffix("race"), [])]
    if mapped:
        base = mapped
    sex = r.get("speakerSex")
    if sex == "male":
        base = [v for v in base if v.startswith("male")]
    elif sex == "female":
        base = [v for v in base if v.startswith("female")]
    return list(dict.fromkeys(base))


def ext(base: Path, suffix: str) -> Path:
    """base + suffix (remark ids hold dots, so Path.with_suffix would cut them)."""
    return base.parent / (base.name + suffix)


def safe(name: str) -> str:
    return "".join(c if c.isalnum() or c in "._-" else "_" for c in name)


def cmd_export(a) -> None:
    only = {v.strip().lower() for v in a.voices.split(",")} if a.voices else None
    rows, per_voice = [], {}
    for r in load_remarks():
        for vt in voices_for(r):
            if only and vt not in only:
                continue
            out = WORK / "wav" / vt / f"{safe(r['id'])}.wav"
            if a.missing and (out.exists() or ext(out.parent / out.stem, ".fuz").exists()):
                continue
            rows.append({"game_id": "skyrim", "voice_id": f"sk_{vt}", "text": r["text"], "vocoder": "",
                         "out_path": str(out), "pacing": "1"})
            per_voice[vt] = per_voice.get(vt, 0) + 1
            out.parent.mkdir(parents=True, exist_ok=True)
    WORK.mkdir(parents=True, exist_ok=True)
    dst = WORK / "xvasynth_batch.csv"
    with open(dst, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=["game_id", "voice_id", "text", "vocoder", "out_path", "pacing"])
        w.writeheader()
        w.writerows(rows)
    print(f"wrote {dst}: {len(rows)} lines for {len(per_voice)} voice types")
    for vt, n in sorted(per_voice.items()):
        print(f"  sk_{vt:24s} {n:3d} lines")


def voice_type_ids(data_dir: Path) -> dict[str, int]:
    """Skyrim.esm's VTYP editor IDs (lower case) -> form IDs; the voice folders are named after them."""
    out = {}
    raw = (data_dir / "Skyrim.esm").read_bytes()
    for sig, fl, fid, h, body in iter_records(raw, {b"VTYP"}):
        out[edid(subrecords(body)).lower()] = (fid, edid(subrecords(body)))
    return out


def zstr(s: str) -> bytes:
    return s.encode("cp1252") + b"\0"


def sub(sig: bytes, data: bytes) -> bytes:
    return sig + struct.pack("<H", len(data)) + data


def record(sig: bytes, form: int, body: bytes, flags: int = 0) -> bytes:
    return sig + struct.pack("<IIIHHHH", len(body), flags, form, 0, 0, 44, 0) + body


def group(label: bytes, body: bytes, gtype: int = 0) -> bytes:
    return b"GRUP" + struct.pack("<I", 24 + len(body)) + label + struct.pack("<iHHHH", gtype, 0, 0, 0, 0) + body


def ctda_voice(vtype_form: int, last: bool) -> bytes:
    flags = 0x00 if last else 0x01  # == , OR with the next one
    return struct.pack("<B3sfHHIIIIi", flags, b"\0" * 3, 1.0, GET_IS_VOICE_TYPE, 0, vtype_form, 0, 0, 0, -1)


def build_esp(voiced: list[dict]) -> bytes:
    quest = OWN | QUEST_LOCAL
    qbody = (sub(b"EDID", zstr(QUEST_EDID)) + sub(b"DNAM", struct.pack("<HBBII", 0x0011, 50, 0xFF, 0, 0)) +
             sub(b"NEXT", b"") + sub(b"ANAM", struct.pack("<I", 0)))
    dials = b""
    for v in voiced:
        topic, info = OWN | v["topic"], OWN | v["info"]
        dbody = (sub(b"EDID", zstr(v["topicEdid"])) + sub(b"PNAM", struct.pack("<f", 50.0)) +
                 sub(b"QNAM", struct.pack("<I", quest)) + sub(b"DATA", struct.pack("<BBH", 0, 0, 0)) +
                 sub(b"SNAM", b"CUST") + sub(b"TIFC", struct.pack("<I", 1)))
        trdt = struct.pack("<IIIB3sIB3s", 0, 50, 0, 1, b"\0" * 3, 0, 1, b"\0" * 3)
        ibody = (sub(b"ENAM", struct.pack("<HH", 0, 0)) + sub(b"TPIC", struct.pack("<I", topic)) +
                 sub(b"PNAM", struct.pack("<I", 0)) + sub(b"CNAM", b"\0") + sub(b"TRDT", trdt) +
                 sub(b"NAM1", zstr(v["text"])) + sub(b"NAM2", b"\0") + sub(b"NAM3", b"\0"))
        forms = v["voiceForms"]
        for i, f in enumerate(forms):
            ibody += sub(b"CTDA", ctda_voice(f, i == len(forms) - 1))
        dials += record(b"DIAL", topic, dbody) + group(struct.pack("<I", topic), record(b"INFO", info, ibody), 7)
    nrec = 1 + 2 * len(voiced)
    next_id = max([QUEST_LOCAL] + [v["info"] for v in voiced]) + 1
    tes4 = (sub(b"HEDR", struct.pack("<fiI", 1.71, nrec, next_id)) + sub(b"CNAM", zstr("OoTR Bridge")) +
            sub(b"SNAM", zstr("Voiced NPC remarks on OoT Link for OoTBridgeSkyrim.dll (xVASynth Skyrim voices).")) +
            sub(b"MAST", zstr("Skyrim.esm")) + sub(b"DATA", struct.pack("<Q", 0)))
    return (record(b"TES4", 0, tes4, flags=0x200) + group(b"QUST", record(b"QUST", quest, qbody)) +
            group(b"DIAL", dials))


def wav_seconds(p: Path) -> float | None:
    try:
        with wave.open(str(p), "rb") as w:
            return w.getnframes() / float(w.getframerate())
    except Exception:
        return None


def compile_script(data_dir: Path, out_dir: Path) -> bool:
    """OoTBridgeRemarkSay.psc -> .pex with the Creation Kit's compiler; Skyrim's own script sources (needed as imports)
    are unpacked once from Data/Scripts.zip into work/remark_voices/papyrus."""
    compiler = data_dir.parent / "Papyrus Compiler" / "PapyrusCompiler.exe"
    src_zip = data_dir / "Scripts.zip"
    if not compiler.exists() or not src_zip.exists():
        print(f"  ! Papyrus compiler or Data/Scripts.zip not found (Creation Kit): OoTBridgeRemarkSay.pex not built")
        return False
    vanilla = WORK / "papyrus" / "Source" / "Scripts"
    if not (vanilla / "ObjectReference.psc").exists():
        with zipfile.ZipFile(src_zip) as z:
            for n in z.namelist():
                if n.startswith("Source/Scripts/") and n.lower().endswith((".psc", ".flg")):
                    dst = WORK / "papyrus" / n
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    dst.write_bytes(z.read(n))
    out_dir.mkdir(parents=True, exist_ok=True)
    cmd = [str(compiler), str(PSC), "-f=TESV_Papyrus_Flags.flg", f"-i={PSC.parent};{vanilla}", f"-o={out_dir}"]
    res = subprocess.run(cmd, capture_output=True, text=True)
    ok = res.returncode == 0 and (out_dir / "OoTBridgeRemarkSay.pex").exists()
    print(f"  Papyrus: OoTBridgeRemarkSay.pex {'built' if ok else 'FAILED'}")
    if not ok:
        print(res.stdout[-2000:], res.stderr[-2000:])
    return ok


def make_lip(wav: Path, text: str, lip: Path, data_dir: Path) -> bool:
    gen = data_dir.parent / "Tools" / "LipGen" / "LipGenerator" / "LipGenerator.exe"
    if not gen.exists():
        return False
    res = subprocess.run([str(gen), str(wav), text, f"-OutputFileName:{lip}"], cwd=gen.parent, capture_output=True,
                         text=True)
    if not lip.exists():
        alt = wav.parent / (wav.stem + ".lip")  # some versions write next to the wav
        if alt.exists():
            alt.replace(lip)
    if not lip.exists():
        print(f"  ! LipGenerator made no .lip for {wav.name}: {res.stdout.strip()[-300:]} {res.stderr.strip()[-300:]}")
    return lip.exists()


def cmd_build(a) -> None:
    data_dir = skyrim_data()
    vtypes = voice_type_ids(data_dir)
    stage = WORK / "stage"
    if stage.exists():
        shutil.rmtree(stage)
    voice_root = stage / "Sound" / "Voice" / PLUGIN
    voiced, k, lips_made = [], 0, 0
    for r in sorted(load_remarks(), key=lambda r: r["id"]):
        have = []
        for vt in voices_for(r):
            base = WORK / "wav" / vt / safe(r["id"])
            if ext(base, ".fuz").exists() or ext(base, ".wav").exists():
                if vt not in vtypes:
                    print(f"  ! {vt}: not a Skyrim.esm voice type, skipped")
                    continue
                have.append((vt, base))
        if not have:
            continue
        k += 1
        topic_local, info_local = QUEST_LOCAL + 2 * k - 1, QUEST_LOCAL + 2 * k
        topic_edid = f"OoTRemark{k:04d}"
        stem = f"{QUEST_EDID[:10]}_{topic_edid[:15]}_{info_local:08X}_1"
        secs = []
        for vt, base in have:
            folder = voice_root / vtypes[vt][1]
            folder.mkdir(parents=True, exist_ok=True)
            if ext(base, ".fuz").exists():
                shutil.copy2(ext(base, ".fuz"), folder / f"{stem}.fuz")
            else:
                shutil.copy2(ext(base, ".wav"), folder / f"{stem}.wav")
                secs.append(wav_seconds(ext(base, ".wav")))
                if ext(base, ".lip").exists():
                    shutil.copy2(ext(base, ".lip"), folder / f"{stem}.lip")
                elif make_lip(folder / f"{stem}.wav", r["text"], folder / f"{stem}.lip", data_dir):
                    lips_made += 1
        voiced.append({"id": r["id"], "text": r["text"], "topic": topic_local, "info": info_local,
                       "topicEdid": topic_edid, "voices": [vt for vt, _ in have],
                       "voiceForms": [vtypes[vt][0] for vt, _ in have],
                       "seconds": max([s for s in secs if s] or [0.0])})
    if not voiced:
        print(f"no clips under {WORK / 'wav'}: run export, generate them in xVASynth, then build again")
        return
    (stage / PLUGIN).write_bytes(build_esp(voiced))
    compile_script(data_dir, stage / "Scripts")
    plugins = stage / "SKSE" / "Plugins"
    plugins.mkdir(parents=True, exist_ok=True)
    (plugins / "OoTBridgeRemarkVoices.json").write_text(json.dumps({
        "plugin": PLUGIN, "quest": f"0x{QUEST_LOCAL:X}",
        "remarks": {v["id"]: {"topic": f"0x{v['topic']:X}", "voices": v["voices"], "seconds": round(v["seconds"], 2)}
                    for v in voiced}}, indent=1), encoding="utf-8")
    clips = sum(len(v["voices"]) for v in voiced)
    print(f"staged {stage}: {len(voiced)} voiced remarks, {clips} clips ({lips_made} .lip made by LipGenerator)")
    if a.install:
        dst = Path(a.install)
        old = dst / "Sound" / "Voice" / PLUGIN
        if old.exists():
            shutil.rmtree(old)
        shutil.copytree(stage, dst, dirs_exist_ok=True)
        print(f"installed into {dst} (tick {PLUGIN} in the load order once)")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    e = sp.add_parser("export", help="write the xVASynth batch file")
    e.add_argument("--voices", help="only these voice types, comma separated (e.g. malenord,femalenord)")
    e.add_argument("--missing", action="store_true", help="only lines that have no clip yet")
    b = sp.add_parser("build", help="turn the generated clips into the plugin, voice files and map")
    b.add_argument("--install", help="mod folder to copy the result into")
    a = ap.parse_args()
    {"export": cmd_export, "build": cmd_build}[a.cmd](a)


if __name__ == "__main__":
    main()
