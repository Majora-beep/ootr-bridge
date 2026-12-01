"""OOTR Bridge: build every game-derived asset the Skyrim plugin needs from YOUR OWN copies of the games, in one go.

Nothing game-derived ships with this repo. This script pulls what the plugin needs out of your Longshot install's romfs
(the Ocarina of Time remake) and, for the weapon icons, your Skyrim Data folder, and runs the same generators the
author's build came from. Output goes to mod/ (meshes, textures, sounds, SKSE/Plugins data), and with --install it is
copied into a Mod Organizer 2 mod folder. Folder names don't matter: --game is whichever folder holds your Longshot
install's romfs\\ (the folder names in these examples are made up).

    python tools/build_assets.py --game "D:\\Games\\OoT Remake" ^
        --skyrim-data "D:\\Steam\\steamapps\\common\\Skyrim Special Edition\\Data" ^
        --install "D:\\MO2\\mods\\OoT Bridge"
    python tools/build_assets.py                  (later runs: the paths are remembered in ootr_paths.json)
    python tools/build_assets.py --list           (the steps)
    python tools/build_assets.py --only items,ui  (some steps only; --skip works the same way)

Options: --child vanilla|1998 (child Link's model: the remake's own, default, or the "1998 - Link" Longshot mod, whose
Player_Child .bfres.zs you give with --child-1998-bfres), --plugin (also build OoTBridgeSkyrim.dll with Visual Studio),
--safe-field <dir> (also build the OoTBridge Safe Field Longshot mod into <dir>, e.g. <game>\\mods\\OoTBridge Safe
Field, and the OoTBridge Song Lock mod beside it), --force (redo exports even when outputs are newer than their sources),
--tunic-goron / --tunic-zora <Longshot mod folder> (adult Link's Goron / Zora tunic from a mod that replaces
romfs\\Model\\Armor_Adult_Goron / _Zora, e.g. the "Simple Tunic" ones, instead of the remake's own), --relics <Relics
of Hyrule mod folder> (the remake's models for its items, into an "OoTBridge Relics Models" mod beside --install),
--music-botw / --music-totk <folder> and --ffmpeg <ffmpeg.exe> (your soundtrack copies join the Zelda music).

Needs: Windows, Python 3.10+ with numpy, pillow, zstandard and oead (pip install numpy pillow zstandard oead), the .NET
Framework 4.8 compiler that ships with Windows, Longshot v3.2.0, Skyrim SE 1.7.104 (weapon icons only). Switch Toolbox
and PyNifly are downloaded from their GitHub releases on first run (tools/dl-switchtoolbox, work/pyn_all).
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
CFG = ROOT / "ootr_paths.json"
EXTRACTED = ROOT / "extracted"
EXPORTED = ROOT / "exported"
WORK = ROOT / "work"
MOD = ROOT / "mod"

STB_DIR = TOOLS / "dl-switchtoolbox"
STB = STB_DIR / "SwitchToolbox"
STB_URL = "https://github.com/KillzXGaming/Switch-Toolbox/releases/download/Final/Toolbox-Latest.zip"
PYN = WORK / "pyn_all" / "io_scene_nifly"
PYN_URL = "https://github.com/BadDogSkyrim/PyNifly/releases/download/V30.3.0/io_scene_nifly.zip"
CSC = Path(os.environ.get("WINDIR", r"C:\Windows")) / "Microsoft.NET" / "Framework64" / "v4.0.30319" / "csc.exe"

# romfs Model/<name>.bfres.zs exported to exported/<name>/ by Switch Toolbox
LINK_MODELS = ["Player_Adult.Player_Adult", "Player_Child.Player_Child", "Npc_Navi.Npc_Navi",
               "Animal_Horse_Epona_Adult.Animal_Horse_Epona_Adult",  # Epona: src/epona_horse.inl
               "Armor_Adult_Goron.Armor_Adult_Goron", "Armor_Adult_Zora.Armor_Adult_Zora"]  # tunics: src/tunics.inl
TUNICS = ("Goron", "Zora")
# Link's clips the plugin plays: the CLIPS list in tools/bake_link_anims.py (read from there, so new clips are picked
# up), sampled from every adult animation file below (each clip lives in exactly one of them).
LINK_ANIM_FILES = ["Player_Adult_01_Animation.anim.bfres", "Player_Adult_02_Animation.anim.bfres",
                   "Player_Adult_03_Animation.anim.bfres", "Player_Adult_04_Animation.anim.bfres",
                   "Player_Adult_Cba_Animation.anim.bfres",
                   "Player_Adult_02_H_Animation.anim.bfres",  # riding: Link's Horse_* set
                   "Player_Adult_Demo_Animation.anim.bfres"]  # the item get held overhead, the treasure-box opening
# young Link's own clips (bake_link_anims.py CHILD_CLIPS: his shield, slingshot, boomerang, stick, bombs)
CHILD_ANIM_FILES = ["Player_Child_01_Animation.anim.bfres", "Player_Child_02_Animation.anim.bfres",
                    "Player_Child_03_Animation.anim.bfres", "Player_Child_04_Animation.anim.bfres",
                    "Player_Child_Cba_Animation.anim.bfres",
                    "Player_Child_Demo_Animation.anim.bfres"]  # his item get held overhead
NAVI_ANIMS = "Npc_Navi_Animation.anim.bfres"
EPONA_ANIMS = "Animal_Horse_Epona_Adult_Animation.anim.bfres"
SCRUB_ANIMS = "Enemy_Scrub_Business_Animation.anim.bfres"  # the Business Scrub's clips (bake_scrub_anims.py)

# What the bridge mod installs (relative to mod/). Link's race NIFs (meshes/oot/link/adult) belong to the separate
# race mod and are not part of the bridge.
INSTALL = ["meshes/oot/items", "meshes/oot/link/bridge", "meshes/oot/navi", "meshes/oot/npc", "meshes/oot/epona",
           "textures/oot/epona", "meshes/oot/enemies", "textures/oot/enemies",
           "textures/oot/hud", "textures/oot/items", "textures/oot/link/adult", "textures/oot/link/child",
           "textures/oot/navi", "textures/oot/ui", "textures/DetailedMiniMap", "sound/oot", "music/oot", "SKSE/Plugins",
           "meshes/oot/fx", "textures/oot/fx",
           "OoTBridgeGreatSpin.esp", "OoTBridgeDoubleDefense.esp", "OoTBridgeTunics.esp", "OoTBridgeAudio.esp"]


# ------------------------------------------------------------------------------------------------ helpers

def log(msg: str) -> None:
    print(msg, flush=True)


def step_title(name: str, what: str) -> None:
    log(f"\n=== {name}: {what}")


def run(cmd: list, **kw) -> None:
    kw.setdefault("cwd", ROOT)
    r = subprocess.run([str(c) for c in cmd], **kw)
    if r.returncode != 0:
        raise SystemExit(f"FAILED ({r.returncode}): {' '.join(str(c) for c in cmd)}")


def py(script: str, *args) -> None:
    log(f"  > {script} {' '.join(str(a) for a in args)}".rstrip())
    run([sys.executable, "-I", TOOLS / script, *args])


def download(url: str, dst: Path) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    log(f"  downloading {url}")
    tmp = dst.with_suffix(dst.suffix + ".part")
    with urllib.request.urlopen(url) as r, open(tmp, "wb") as fh:
        shutil.copyfileobj(r, fh)
    tmp.replace(dst)


def newer(dst: Path, src: Path) -> bool:
    return dst.exists() and dst.stat().st_mtime >= src.stat().st_mtime


# ------------------------------------------------------------------------------------------------ config

def load_config(a: argparse.Namespace) -> dict:
    cfg = json.loads(CFG.read_text()) if CFG.exists() else {}
    for key in ("game", "skyrim_data", "install", "child", "child_1998_bfres", "safe_field", "hearts_mod",
                "tunic_goron", "tunic_zora", "music_botw", "music_totk", "ffmpeg", "relics"):
        v = getattr(a, key)
        if v is not None:
            cfg[key] = str(v)
    cfg.setdefault("child", "vanilla")
    if not cfg.get("game"):
        raise SystemExit("Give your Longshot game folder once: --game \"<folder that holds romfs\\>\"")
    if not (Path(cfg["game"]) / "romfs").is_dir():
        raise SystemExit(f"{cfg['game']} has no romfs\\ folder. --game is the Longshot game folder that holds romfs\\ "
                         "(any folder name works).")
    CFG.write_text(json.dumps(cfg, indent=1))
    os.environ["OOTR_GAME"] = cfg["game"]
    if cfg.get("skyrim_data"):
        os.environ["OOTR_SKYRIM_DATA"] = cfg["skyrim_data"]
    return cfg


def romfs(cfg: dict) -> Path:
    return Path(cfg["game"]) / "romfs"


# ------------------------------------------------------------------------------------------------ steps

def s_prereqs(cfg: dict, a) -> None:
    step_title("prereqs", "Python packages, Switch Toolbox, PyNifly, helper tools, game files")
    if sys.version_info < (3, 10):
        raise SystemExit("Python 3.10 or newer is needed")
    missing = []
    for mod, pkg in (("numpy", "numpy"), ("PIL", "pillow"), ("zstandard", "zstandard"), ("oead", "oead")):
        try:
            __import__(mod)
        except ImportError:
            missing.append(pkg)
    if missing:
        raise SystemExit(f"missing Python packages: {sys.executable} -m pip install {' '.join(missing)}")
    if not (romfs(cfg) / "Model" / "Player_Adult.Player_Adult.bfres.zs").exists():
        raise SystemExit(f"no romfs\\Model\\Player_Adult.Player_Adult.bfres.zs under {cfg['game']}: --game must be "
                         "the Longshot game folder (the one that holds romfs\\)")
    if not CSC.exists():
        raise SystemExit(f"no .NET Framework compiler at {CSC} (install .NET Framework 4.8 Developer Pack)")

    if not (STB / "Toolbox.Library.dll").exists():
        z = STB_DIR / "Toolbox-Latest.zip"
        if not z.exists():
            download(STB_URL, z)
        log("  unpacking Switch Toolbox")
        with zipfile.ZipFile(z) as zf:
            zf.extractall(STB)
    if not (PYN / "pyn" / "pynifly.py").exists():
        z = TOOLS / "dl-pynifly" / "io_scene_nifly.zip"
        if not z.exists():
            download(PYN_URL, z)
        log("  unpacking PyNifly")
        with zipfile.ZipFile(z) as zf:
            zf.extractall(PYN.parent)

    # our Switch Toolbox command-line helpers (tools/bfres2dae/*.cs), compiled against the Toolbox's own DLLs
    cfg_src = (STB / "Toolbox.exe.config").read_text(encoding="utf-8-sig")
    probe = '<runtime><assemblyBinding xmlns="urn:schemas-microsoft-com:asm.v1"><probing privatePath="Lib;Lib\\Plugins"/>' \
            '</assemblyBinding>'
    exe_cfg = cfg_src.replace("<runtime>", probe, 1)
    refs = [f"/r:{STB / d}" for d in ("Toolbox.Library.dll", "FirstPlugin.Plg.dll", "Syroot.NintenTools.NSW.Bfres.dll",
                                      "Syroot.NintenTools.NSW.Bntx.dll", "Syroot.NintenTools.Bfres.dll",
                                      "Gl_EditorFramework.dll")]
    refs += [f"/r:{p}" for p in sorted((STB / "Lib").glob("OpenTK*.dll"))]
    for name in ("BfresExport", "BntxDump", "AnimSample", "MatDump"):
        src, exe = TOOLS / "bfres2dae" / f"{name}.cs", STB / f"{name}.exe"
        if not newer(exe, src):
            log(f"  compiling {name}.exe")
            run([CSC, "/nologo", "/target:exe", "/platform:x64", f"/out:{exe}", *refs,
                 "/r:System.Windows.Forms.dll", "/r:System.Drawing.dll", src])
        exe.with_name(exe.name + ".config").write_text(exe_cfg, encoding="utf-8")
    log("  ok")


_zdict = None


def decompress(src: Path, dst: Path, force: bool = False) -> bool:
    """romfs .zs -> extracted/ with the game's zstd dictionaries (skipped when the output is newer)."""
    global _zdict
    if not force and newer(dst, src):
        return False
    import zstandard as zstd
    if _zdict is None:
        sys.path.insert(0, str(TOOLS))
        import oot_banc  # reads OOTR_GAME
        _zdict = oot_banc._dict_for("x.zs")
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(zstd.ZstdDecompressor(dict_data=_zdict).decompress(src.read_bytes(), max_output_size=1 << 30))
    return True


def s_extract(cfg: dict, a) -> None:
    step_title("extract", "decompress the models, animations and UI textures from your romfs")
    rf = romfs(cfg)
    (EXTRACTED / "Pack").mkdir(parents=True, exist_ok=True)
    (EXTRACTED / "Tex").mkdir(parents=True, exist_ok=True)   # filled by bfres2dae() with the textures models name
    shutil.copyfile(rf / "Pack" / "ZsDic.pack.zs", EXTRACTED / "Pack" / "ZsDic.pack.zs")
    decompress(rf / "Shader" / "ExternalBinaryString.bfres.zs", EXTRACTED / "Shader" / "ExternalBinaryString.bfres")
    shutil.copyfile(rf / "Shader" / "ExternalBinaryString.bfres.zs", EXTRACTED / "Shader" / "ExternalBinaryString.bfres.zs")
    n = 0
    for m in LINK_MODELS:
        n += decompress(rf / "Model" / f"{m}.bfres.zs", EXTRACTED / "Model" / f"{m}.bfres", a.force)
    for f in [*LINK_ANIM_FILES, *CHILD_ANIM_FILES, NAVI_ANIMS, EPONA_ANIMS, SCRUB_ANIMS]:
        n += decompress(rf / "Model" / f"{f}.zs", EXTRACTED / "Model" / f, a.force)
    if cfg["child"] == "1998":
        src = Path(cfg.get("child_1998_bfres") or "")
        if not src.is_file():
            raise SystemExit("--child 1998 needs --child-1998-bfres <the mod's Player_Child .bfres.zs>")
        n += decompress(src, EXTRACTED / "Model" / "Player_Child_1998.Player_Child.bfres", a.force)
    for kind in TUNICS:  # a tunic mod's model, beside the remake's own (Armor_Adult_<Kind>_Mod)
        if cfg.get(f"tunic_{kind.lower()}"):
            src = tunic_mod_bfres(cfg, kind)
            n += decompress(src, EXTRACTED / "Model" / f"Armor_Adult_{kind}_Mod.Armor_Adult_{kind}.bfres", a.force)
    common = "Common.Product.100.Nin_Ounce_NVN2.bntx"
    n += decompress(rf / "UI" / "Layout2Archive" / f"{common}.zs", EXTRACTED / "UI" / "Layout2Archive" / common, a.force)
    for icon in sorted((rf / "UI" / "Tex" / "Icon").glob("*.bntx.zs")):
        n += decompress(icon, EXTRACTED / "UI" / "Tex" / "Icon" / icon.name[:-3], a.force)
    log(f"  {n} files decompressed")


def tunic_mod_bfres(cfg: dict, kind: str) -> Path:
    """--tunic-<kind>: the mod folder (or its romfs) -> its Model/Armor_Adult_<Kind>.Armor_Adult_<Kind>.bfres.zs."""
    d = Path(cfg[f"tunic_{kind.lower()}"])
    for rf in (d / "romfs", d):
        f = rf / "Model" / f"Armor_Adult_{kind}.Armor_Adult_{kind}.bfres.zs"
        if f.is_file():
            return f
    raise SystemExit(f"--tunic-{kind.lower()} {d}: no romfs/Model/Armor_Adult_{kind}.Armor_Adult_{kind}.bfres.zs there")


def tunic_model(cfg: dict, kind: str) -> str:
    return f"Armor_Adult_{kind}_Mod.Armor_Adult_{kind}" if cfg.get(f"tunic_{kind.lower()}") else         f"Armor_Adult_{kind}.Armor_Adult_{kind}"


def bfres2dae(models: list[str], force: bool) -> None:
    """BfresExport.exe per model (one process each, 10 min limit), pulling in any texture it reports missing."""
    rf = Path(os.environ["OOTR_GAME"]) / "romfs"
    EXPORTED.mkdir(parents=True, exist_ok=True)
    for m in models:
        dae = EXPORTED / m / f"{m.split('.', 1)[1]}.dae"
        bfres = EXTRACTED / "Model" / f"{m}.bfres"
        if not force and newer(dae, bfres):
            log(f"  {m}: up to date")
            continue
        for attempt in range(3):
            logf = EXPORTED / f"build_{m}.log"
            with open(logf, "w") as fh:
                p = subprocess.Popen([str(STB / "BfresExport.exe"), str(EXTRACTED), str(EXPORTED), f"Model/{m}.bfres"],
                                     cwd=STB, stdout=fh, stderr=subprocess.STDOUT)
                try:
                    p.wait(timeout=600)
                except subprocess.TimeoutExpired:
                    p.kill()
                    p.wait()
            text = logf.read_text(errors="replace")
            missing = sorted(set(t.split()[0] for t in text.split("missing texture ")[1:]))
            got = sum(decompress(rf / "Tex" / f"{t}.bntx.zs", EXTRACTED / "Tex" / f"{t}.bntx")
                      for t in missing if (rf / "Tex" / f"{t}.bntx.zs").exists())
            if got and attempt < 2:
                log(f"  {m}: {got} textures pulled in, exporting again")
                continue
            break
        if "FAILED" in text or not dae.exists():
            raise SystemExit(f"bfres2dae failed for {m}; see {logf}")
        log(f"  {m}: ok")


def s_models(cfg: dict, a) -> None:
    step_title("models", "Link (adult, child), Navi and Epona -> Collada + PNG textures (Switch Toolbox)")
    models = list(LINK_MODELS)
    if cfg["child"] == "1998":
        models.append("Player_Child_1998.Player_Child")
    models += [tunic_model(cfg, k) for k in TUNICS if cfg.get(f"tunic_{k.lower()}")]
    bfres2dae(models, a.force)
    for kind in TUNICS:  # a tunic mod's own textures (its romfs/Tex) over the stock PNGs the export pulled in
        if not cfg.get(f"tunic_{kind.lower()}"):
            continue
        out = EXPORTED / tunic_model(cfg, kind)
        for zs in sorted((tunic_mod_bfres(cfg, kind).parent.parent / "Tex").glob("*.bntx.zs")):
            bntx = EXTRACTED / f"Tex_tunic_{kind}" / zs.name[:-3]
            decompress(zs, bntx, True)
            run([STB / "BntxDump.exe", bntx, out], cwd=STB, stdout=subprocess.DEVNULL)
            log(f"  {zs.name[:-8]}: the {kind} tunic mod's own texture")
    if cfg["child"] == "1998":
        # the mod's own textures (romfs/Tex beside its romfs/Model; "1998 - Young Link 3.0" ships its leather albedo
        # there) replace the stock PNGs the export pulled from your romfs
        mod_tex = Path(cfg["child_1998_bfres"]).resolve().parent.parent / "Tex"
        out = EXPORTED / "Player_Child_1998.Player_Child"
        for zs in sorted(mod_tex.glob("*.bntx.zs")):
            bntx = EXTRACTED / "Tex_child_1998" / zs.name[:-3]
            decompress(zs, bntx, True)
            run([STB / "BntxDump.exe", bntx, out], cwd=STB, stdout=subprocess.DEVNULL)
            log(f"  {zs.name[:-8]}: the 1998 mod's own texture")


def s_ui(cfg: dict, a) -> None:
    step_title("ui", "the remake's HUD and item icon textures -> PNG")
    common = EXTRACTED / "UI" / "Layout2Archive" / "Common.Product.100.Nin_Ounce_NVN2.bntx"
    out = EXPORTED / "UI_Common"
    if a.force or not newer(out / ".done", common):
        run([STB / "BntxDump.exe", common, out], cwd=STB, stdout=subprocess.DEVNULL)
        (out / ".done").write_text("")
    icons = EXPORTED / "UI_Icon"
    for b in sorted((EXTRACTED / "UI" / "Tex" / "Icon").glob("*.bntx")):
        stamp = icons / f".{b.stem}.done"
        if a.force or not newer(stamp, b):
            run([STB / "BntxDump.exe", b, icons], cwd=STB, stdout=subprocess.DEVNULL)
            stamp.write_text("")
    log(f"  {len(list(out.glob('*.png')))} HUD textures, {len(list(icons.glob('*.png')))} item icons")


# Clips the plugin only holds a pose from: keep their first N frames (the shipped OoTBridgeLinkAnims.bin does too).
CLIP_FRAMES = {"Wait_Hammer": 30,  # the hammer hold uses frame 0
               "Wait": 2}  # young Link's standing legs under his aim (CHILD_CLIPS; frame 0 only)


def link_clips(name: str = "CLIPS") -> list[str]:
    """A clip list from tools/bake_link_anims.py (CLIPS: adult, CHILD_CLIPS: young Link's own)."""
    import ast
    tree = ast.parse((TOOLS / "bake_link_anims.py").read_text(encoding="utf-8"))
    ns: dict = {"__builtins__": {}}
    found = False
    for node in tree.body:
        # list literals, maybe with comprehensions (*[f"..." for ...]) and earlier lists (*DAMAGE_CLIPS), and "+=" on
        # them (LIFT_CLIPS += [...]): evaluated in order with no builtins; assignments that need more (paths, calls)
        # are skipped
        if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
            target, aug = node.targets[0].id, False
        elif isinstance(node, ast.AugAssign) and isinstance(node.op, ast.Add) and isinstance(node.target, ast.Name):
            target, aug = node.target.id, True
        else:
            continue
        try:
            value = eval(compile(ast.Expression(node.value), "bake_link_anims.py", "eval"), ns)
            ns[target] = ns[target] + value if aug else value
        except Exception:
            continue
        found = found or target == name
    if not found:
        raise SystemExit(f"no {name} list in tools/bake_link_anims.py")
    return ns[name]


def sample_clips(clips: list[str], files: list[str], tag: str) -> dict[str, dict]:
    """Sample the named clips from these animation files (the first file that has a clip wins)."""
    tmp = WORK / "build"
    tmp.mkdir(parents=True, exist_ok=True)
    rx = "^(" + "|".join(clips) + ")$"
    found: dict[str, dict] = {}
    for f in files:
        out = tmp / f"anims_{f.split('.')[0]}.json"
        run([STB / "AnimSample.exe", EXTRACTED, out, rx, f"Model/{f}"], cwd=STB, stdout=subprocess.DEVNULL)
        for c, v in json.loads(out.read_text()).items():
            if c in CLIP_FRAMES:
                n = CLIP_FRAMES[c]
                v = {**v, "frames": n, "bones": {b: t[:n] for b, t in v["bones"].items()}}
            found.setdefault(c, v)
    lost = [c for c in clips if c not in found]
    if lost:
        raise SystemExit(f"clips not found in {tag}'s animation files: {lost}")
    return found


def merge_json(p: Path, found: dict) -> None:
    """bake_link_anims.py reads these work files; clips already there are kept unless sampled again."""
    have = json.loads(p.read_text()) if p.exists() else {}
    have.update(found)
    p.write_text(json.dumps(have))


def s_anims(cfg: dict, a) -> None:
    step_title("anims", "sample Link's, Navi's and Epona's clips the plugin plays (AnimSample)")
    clips = link_clips()
    merge_json(WORK / "link_climb_anims.json", sample_clips(clips, LINK_ANIM_FILES, "adult Link"))
    child = link_clips("CHILD_CLIPS")
    merge_json(WORK / "link_child_anims.json", sample_clips(child, CHILD_ANIM_FILES, "young Link"))
    run([STB / "AnimSample.exe", EXTRACTED, WORK / "navi_anims.json", ".*", f"Model/{NAVI_ANIMS}"], cwd=STB,
        stdout=subprocess.DEVNULL)
    run([STB / "AnimSample.exe", EXTRACTED, WORK / "epona_anims.json", ".*", f"Model/{EPONA_ANIMS}"], cwd=STB,
        stdout=subprocess.DEVNULL)
    run([STB / "AnimSample.exe", EXTRACTED, WORK / "scrub_anims.json", ".*", f"Model/{SCRUB_ANIMS}"], cwd=STB,
        stdout=subprocess.DEVNULL)
    log(f"  {len(clips)} adult Link clips, {len(child)} of young Link's, Navi's and Epona's sets")


def s_skeleton(cfg: dict, a) -> None:
    step_title("skeleton", "work/oot_skeleton.json (adult Link's joint tree; the reader's pose stream uses it too)")
    import xml.etree.ElementTree as ET
    import numpy as np
    ns = {"c": "http://www.collada.org/2005/11/COLLADASchema"}
    dae = EXPORTED / "Player_Adult.Player_Adult" / "Player_Adult.dae"
    arm = ET.parse(dae).getroot().find(".//c:node[@id='Armature']", ns)
    out = []

    def walk(node, parent):
        for ch in node.findall("c:node", ns):
            if ch.get("type") != "JOINT":
                continue
            m = np.array(ch.find("c:matrix", ns).text.split(), float).reshape(4, 4)
            out.append({"name": ch.get("name"), "parent": parent, "local": m})
            walk(ch, len(out) - 1)

    walk(arm, -1)
    for j in out:
        j["world"] = j["local"] if j["parent"] < 0 else out[j["parent"]]["world"] @ j["local"]
    skel = [{"name": j["name"], "parent": j["parent"], "local": j["local"].tolist(), "world": j["world"].tolist()}
            for j in out]
    (WORK / "oot_skeleton.json").write_text(json.dumps(skel))
    log(f"  {len(skel)} joints")


def s_link(cfg: dict, a) -> None:
    step_title("link", f"Link's bridge models: adult + child ({cfg['child']}), textures")
    py("convert_textures.py", EXPORTED / "Player_Adult.Player_Adult", MOD / "textures" / "oot" / "link" / "adult")
    # the Goron and Zora tunics (src/tunics.inl): their textures as their materials sample them (MatDump), then baked
    # into adult Link's NIF beside the Kokiri tunic (export_oot_skeleton_nif.py TUNICS)
    for kind in TUNICS:
        m = tunic_model(cfg, kind)
        dump = EXPORTED / m / "matdump.txt"
        with open(dump, "w", encoding="utf-8") as fh:
            run([STB / "MatDump.exe", EXTRACTED, f"Model/{m}.bfres"], cwd=STB, stdout=fh, stderr=subprocess.STDOUT)
        py("convert_textures.py", EXPORTED / m, MOD / "textures" / "oot" / "link" / "adult" / kind.lower(), dump)
        os.environ[f"OOTR_TUNIC_{kind.upper()}_DAE"] = str(EXPORTED / m / f"Armor_Adult_{kind}.dae")
    py("export_oot_skeleton_nif.py")
    child_src = "Player_Child_1998.Player_Child" if cfg["child"] == "1998" else "Player_Child.Player_Child"
    py("convert_textures.py", EXPORTED / child_src, MOD / "textures" / "oot" / "link" / "child")
    py("export_child_nif.py", "--source", cfg["child"])
    py("make_child_hair.py")  # the adult's real hair strands on the child's hair cards (after convert_textures.py)
    py("bake_link_anims.py")


def s_epona(cfg: dict, a) -> None:
    step_title("epona", "Epona's model, animations and cloth (Epona's Song calls her)")
    py("export_epona_nif.py")
    py("bake_epona_anims.py")
    py("export_oot_cloth.py", "--epona")  # her mane, tail and saddle flaps (OoTBridgeCloth_Epona.json)


def s_navi(cfg: dict, a) -> None:
    step_title("navi", "Navi's model and flight animations")
    py("export_navi_nif.py")
    py("bake_navi_anims.py")


def s_items(cfg: dict, a) -> None:
    step_title("items", "Link's tools (hammer, hookshot, bombs, boots, slingshot, ...), the Business Scrub, the enemies")
    py("export_item_nifs.py")
    py("export_hook_parts.py")
    py("export_sling_nif.py")   # the slingshot skinned to its band bones (after export_item_nifs.py)
    py("export_drop_nifs.py")   # OoT pickups for broken things, and the arrow on the string
    py("export_scrub_nif.py")
    py("bake_scrub_anims.py")   # his clips, on the skinned NIF (after export_scrub_nif.py)
    # the remake's enemies for Relics of Hyrule's (src/oot_enemies.inl): models, then the clips OoTBridgeEnemies.json names
    # the Bubble's flames (and the lit Deku Stick's): the remake's looping flame, 12 slices (export_enemy_nifs.FIRE_TEX)
    fire_png = WORK / "bubblefx" / "png"
    fire_png.mkdir(parents=True, exist_ok=True)
    for t in ("Fire_DekuStick_Loop_01_Fia",):
        bntx = EXTRACTED / "Tex" / f"{t}.bntx"
        if decompress(romfs(cfg) / "Tex" / f"{t}.bntx.zs", bntx, a.force) or not (fire_png / f"{t}_Slice_0_.png").exists():
            run([STB / "BntxDump.exe", bntx, fire_png], cwd=STB, stdout=subprocess.DEVNULL)
    py("export_enemy_nifs.py")
    py("bake_enemy_anims.py")   # after export_enemy_nifs.py (reads its <key>.json)
    # Nayru's Love crystal: the remake's iridescent noise texture on an octahedron (tools/export_nayru_nif.py)
    nayru = "Noise_Perlin_Nayru_00_Fc.bntx"
    bntx = EXTRACTED / "Tex" / nayru
    png = WORK / "nayru" / "png"
    if decompress(romfs(cfg) / "Tex" / f"{nayru}.zs", bntx, a.force) or not (png / "Noise_Perlin_Nayru_00_Fc.png").exists():
        run([STB / "BntxDump.exe", bntx, png], cwd=STB, stdout=subprocess.DEVNULL)
    py("export_nayru_nif.py")
    # the Great Spin: the remake's spin attack streaks / wisps / blade glow on a whirl band and the blade
    # (tools/export_great_spin_nif.py), and the perk's own plugin (tools/make_great_spin_esp.py, no game data)
    gs_png = WORK / "greatspin" / "png"
    gs_png.mkdir(parents=True, exist_ok=True)
    for t in ("Glow_Shape_Attack_00_Fi", "Noise_Web_00_Fi", "Glow_Square_Blur_00_Fi"):
        bntx = EXTRACTED / "Tex" / f"{t}.bntx"
        if decompress(romfs(cfg) / "Tex" / f"{t}.bntx.zs", bntx, a.force) or not (gs_png / f"{t}.png").exists():
            run([STB / "BntxDump.exe", bntx, gs_png], cwd=STB, stdout=subprocess.DEVNULL)
    py("export_great_spin_nif.py")
    # the bomb's blast and fuse glow: the remake's explosion flipbooks (Wpn_Explosion_Base_00's textures), flash, ring
    # and glow (tools/export_bomb_fx.py; the plugin's bomb_fx.inl plays them with point lights)
    fx_png = WORK / "bombfx" / "png"
    fx_png.mkdir(parents=True, exist_ok=True)
    for t in ("Explosion_Thick_SingleShot_00_Fca", "Explosion_Billowy_SingleShot_01_Fca", "Flare_Radial_Impact_00_Fi",
              "Flare_Ramp_01_Ring_FiL", "Glow_Square_Blur_00_Fi", "Flare_Star_DekuNutStun_00_Fi",
              "Noise_Streak_DekuNut_Ray_00_Fi"):
        bntx = EXTRACTED / "Tex" / f"{t}.bntx"
        have = (fx_png / f"{t}.png").exists() or (fx_png / f"{t}_Slice_0_.png").exists()
        if decompress(romfs(cfg) / "Tex" / f"{t}.bntx.zs", bntx, a.force) or not have:
            run([STB / "BntxDump.exe", bntx, fx_png], cwd=STB, stdout=subprocess.DEVNULL)
    py("export_bomb_fx.py")
    # the sword's hit effects: the remake's RctHit_* sparks, flares, ring and smoke (tools/export_hit_fx.py; the
    # plugin's hit_fx.inl plays them where the blade lands)
    hit_png = WORK / "hitfx" / "png"
    hit_png.mkdir(parents=True, exist_ok=True)
    for t in ("Spark_Line_01_Fi", "Spark_Chip_01_Fi", "Flare_Radial_03_Fi", "Flare_Radial_00_Fi", "Flare_Burst_00_Fi",
              "Noise_Abstract_12_Fi", "Glow_Sphere_02_Fi", "Flare_Radial_04_Fi", "Flare_Lens_00_Fi", "Glow_Sphere_00_Fi",
              "Smoke_Thin_00_Fca", "Flare_Radial_Impact_00_Fi", "Liquid_Specular_00_Fi"):
        bntx = EXTRACTED / "Tex" / f"{t}.bntx"
        have = (hit_png / f"{t}.png").exists() or (hit_png / f"{t}_Slice_0_.png").exists()
        if decompress(romfs(cfg) / "Tex" / f"{t}.bntx.zs", bntx, a.force) or not have:
            run([STB / "BntxDump.exe", bntx, hit_png], cwd=STB, stdout=subprocess.DEVNULL)
    py("export_hit_fx.py")
    py("export_stick_fire.py")   # the lit Deku Stick's flame (the Bubble's fire atlas, from export_enemy_nifs.py above)
    py("make_great_spin_esp.py")
    py("make_double_defense_esp.py")  # the Double Defense perk's plugin (Light Armor tree, no game data)
    py("make_tunics_esp.py")  # the Zora / Goron tunics' abilities (no game data)


def s_cloth(cfg: dict, a) -> None:
    step_title("cloth", "the remake's cloth setup for hat, skirt, hair (Havok Cloth)")
    py("export_oot_cloth.py")


def s_sounds(cfg: dict, a) -> None:
    step_title("sounds", "Link's voice, item-get fanfares, the ocarina, Navi's voice, the UI sounds and music")
    py("make_link_voices.py")
    py("make_navi_sounds.py")  # her hint voice (src/navi_hints.inl)
    py("make_item_get_sounds.py")
    py("make_drop_sounds.py")
    py("make_oot_audio.py")  # UI sounds + Zelda music: OoTBridgeAudio.esp, sound/oot/ui, music/oot (oot_music.py)
    py("export_ocarina.py", "--data")  # notes and songs, plus the song list (OoTBridgeOcarina.json) and hud/ocarina.dds


def hearts_mod_dir(cfg: dict, a) -> Path:
    """A Longshot heart mod (--hearts-mod "<mod folder name>"): its Common bntx dumped to PNGs, for the HUD hearts.
    Done in the sprites step so `--only sprites` gets the mod's hearts too; another mod name dumps again."""
    name = "Common.Product.100.Nin_Ounce_NVN2.bntx"
    src = Path(cfg["game"]) / "mods" / cfg["hearts_mod"] / "romfs" / "UI" / "Layout2Archive" / f"{name}.zs"
    if not src.is_file():
        raise SystemExit(f"--hearts-mod: {src} not found (give the mod's folder name under <game>\\mods)")
    bntx = EXTRACTED / "hearts_mod" / name
    hearts = EXPORTED / "UI_Common_hearts"
    stamp = hearts / ".done"
    fresh = decompress(src, bntx, a.force)
    if fresh or a.force or not stamp.exists() or stamp.read_text() != cfg["hearts_mod"]:
        shutil.rmtree(hearts, ignore_errors=True)
        run([STB / "BntxDump.exe", bntx, hearts], cwd=STB, stdout=subprocess.DEVNULL)
        stamp.write_text(cfg["hearts_mod"])
    log(f"  hearts from the Longshot mod \"{cfg['hearts_mod']}\"")
    return hearts


def s_sprites(cfg: dict, a) -> None:
    step_title("sprites", "HUD, hearts, compass, item menu, dialogue window, lock-on arrow, scrub shop text")
    if cfg.get("hearts_mod"):
        py("make_hud_hearts.py", "--src", str(hearts_mod_dir(cfg, a)))
    else:
        py("make_hud_hearts.py")
    py("make_horse_hud.py")  # Epona's carrot gauge (src/epona_ride.inl)
    py("make_item_menu.py")
    py("make_oot_hud.py")
    py("make_oot_menu.py")  # the remake-style item menu and HUD (src/item_menu.inl, src/oot_hud.inl)
    py("make_navi_icon.py")  # Navi's HUD icon (src/navi_hints.inl)
    py("make_navi_balloon.py")  # her comment balloon (src/navi_comments.inl)
    py("make_oot_compass.py")
    py("make_oot_minimap.py")  # Detailed MiniMap's OoT frame and icons (src/mod_compat.inl)
    py("make_dialogue_ui.py")
    py("make_lockon_arrow.py")
    py("export_scrub_shop.py")


def s_weapons(cfg: dict, a) -> None:
    step_title("weapons", "Skyrim weapon icons for the OoT HUD and the Map tab's maps (from your Skyrim Data folder)")
    if not cfg.get("skyrim_data"):
        log("  skipped: give --skyrim-data \"<Skyrim Special Edition\\Data>\" to build them")
        return
    py("make_weapon_icons.py")
    # the Map tab's maps (src/map_ui.inl): Tamriel, Blackreach, the Forgotten Vale, the Soul Cairn and Solstheim, drawn
    # in the remake's style from your own Skyrim.esm / Dawnguard.esm / Dragonborn.esm (a few minutes the first time)
    py("make_skyrim_map.py")


def s_plugin(cfg: dict, a) -> None:
    step_title("plugin", "OoTBridgeSkyrim.dll (Visual Studio, CMake, vcpkg)")
    run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
         ROOT / "bridge" / "skyrim-adapter" / "build.ps1"])
    dll = ROOT / "bridge" / "skyrim-adapter" / "build" / "Release" / "OoTBridgeSkyrim.dll"
    shutil.copyfile(dll, MOD / "SKSE" / "Plugins" / "OoTBridgeSkyrim.dll")


def s_safe_field(cfg: dict, a) -> None:
    out = cfg.get("safe_field")
    step_title("safe_field", f"OoTBridge Safe Field (Longshot mod) -> {out}")
    if not out:
        log("  skipped: give --safe-field \"<game>\\mods\\OoTBridge Safe Field\" to build it")
        return
    for age in ([], ["--child"]):
        py("make_safe_field.py", out, *age)
        py("strip_field_logic.py", out, *age)
        py("strip_field_areas.py", out, *age)
        py("make_safe_startpos.py", out, *age)
        py("restore_field_entrance.py", out, "--all", *age)
    py("make_flat_terrain.py", "150.4", out)  # the visible ground, flat at the height Link stood
    py("make_flat_collision.py", "150.4", out)
    py("make_safe_volumes.py", out)
    py("make_safe_bounds.py", out)
    py("make_safe_autoplacement.py", out)  # no Stalchildren / Guay flocks from the scene's auto-placement manager
    # OoT's songs and Farore's Wind only play while the bridge follows (their effects happen in Skyrim)
    py("make_song_lock.py", str(Path(out).parent / "OoTBridge Song Lock"))


def s_relics(cfg: dict, a) -> None:
    """Relics of Hyrule (optional, --relics <its mod folder>): the remake's models at its mesh paths and the procedural
    Phantom Sword, into work/relics_models; with --install, copied into an "OoTBridge Relics Models" mod beside it
    (put it above Relics of Hyrule in MO2)."""
    step_title("relics", "Relics of Hyrule's items with the remake's models (optional)")
    if not cfg.get("relics"):
        log("  skipped: give --relics \"<MO2>\\mods\\Relics of Hyrule SE\" if you use Relics of Hyrule")
        return
    py("export_relics_nifs.py", "--roh", cfg["relics"])
    py("make_hylian_swords.py", "--roh", cfg["relics"], "--only", "phantom")
    if cfg.get("install"):
        src, dst = WORK / "relics_models", Path(cfg["install"]).parent / "OoTBridge Relics Models"
        n = 0
        for f in src.rglob("*"):
            if f.is_file() and f.suffix.lower() in (".nif", ".dds"):
                t = dst / f.relative_to(src)
                t.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(f, t)
                n += 1
        log(f"  {n} files -> {dst} (put it above Relics of Hyrule)")


def s_install(cfg: dict, a) -> None:
    dst = cfg.get("install")
    step_title("install", f"copy the bridge mod -> {dst}")
    if not dst:
        log("  skipped: give --install \"<MO2>\\mods\\OoT Bridge\" to copy it there")
        return
    dst = Path(dst)
    n = 0
    for rel in INSTALL:
        src = MOD / rel
        if not src.exists():
            continue
        for f in ([src] if src.is_file() else src.rglob("*")):
            if f.is_file() and ".before-" not in f.name:
                t = dst / f.relative_to(MOD)
                t.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(f, t)
                n += 1
    log(f"  {n} files")


STEPS = [("prereqs", s_prereqs), ("extract", s_extract), ("models", s_models), ("ui", s_ui), ("anims", s_anims),
         ("skeleton", s_skeleton), ("link", s_link), ("navi", s_navi), ("epona", s_epona),
         ("items", s_items), ("cloth", s_cloth),
         ("sounds", s_sounds), ("sprites", s_sprites), ("weapons", s_weapons), ("plugin", s_plugin),
         ("safe_field", s_safe_field), ("relics", s_relics), ("install", s_install)]
OPTIONAL = {"plugin"}   # only with --plugin (or --only plugin)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", help="the Longshot game folder (holds romfs\\)")
    ap.add_argument("--skyrim-data", dest="skyrim_data", help="Skyrim Special Edition\\Data (weapon icons)")
    ap.add_argument("--install", help="copy the result into this MO2 mod folder")
    ap.add_argument("--child", choices=["vanilla", "1998"])
    ap.add_argument("--child-1998-bfres", dest="child_1998_bfres")
    ap.add_argument("--hearts-mod", dest="hearts_mod",
                    help="take the HUD hearts from this Longshot mod (its folder name under <game>\\mods)")
    ap.add_argument("--safe-field", dest="safe_field", help="build the Longshot safe-field mod into this folder")
    ap.add_argument("--tunic-goron", dest="tunic_goron", help="a Longshot mod folder replacing Armor_Adult_Goron")
    ap.add_argument("--tunic-zora", dest="tunic_zora", help="a Longshot mod folder replacing Armor_Adult_Zora")
    ap.add_argument("--music-botw", dest="music_botw",
                    help="a folder of Breath of the Wild soundtrack files: its tracks join the Zelda music")
    ap.add_argument("--music-totk", dest="music_totk",
                    help="a folder of Tears of the Kingdom soundtrack files: its tracks join the Zelda music")
    ap.add_argument("--ffmpeg", help="ffmpeg.exe, to decode those soundtrack files (.m4a / .opus / .mp3)")
    ap.add_argument("--relics", help="the Relics of Hyrule mod folder: the remake's models for its items")
    ap.add_argument("--plugin", action="store_true", help="also build OoTBridgeSkyrim.dll")
    ap.add_argument("--only", default="", help="comma list of steps to run")
    ap.add_argument("--skip", default="", help="comma list of steps to leave out")
    ap.add_argument("--force", action="store_true", help="redo exports even when up to date")
    ap.add_argument("--list", action="store_true", help="list the steps")
    a = ap.parse_args()
    if a.list:
        for name, fn in STEPS:
            print(f"{name:11s} {(fn.__doc__ or '').strip()}")
        return
    names = [n for n, _ in STEPS]
    only = [s for s in a.only.split(",") if s]
    skip = {s for s in a.skip.split(",") if s}
    for s in [*only, *skip]:
        if s not in names:
            raise SystemExit(f"unknown step {s!r}; steps: {', '.join(names)}")
    cfg = load_config(a)
    t0 = time.time()
    for name, fn in STEPS:
        if (only and name not in only) or name in skip:
            continue
        if name in OPTIONAL and not a.plugin and name not in only:
            continue
        t1 = time.time()
        fn(cfg, a)
        log(f"  ({name}: {(time.time() - t1) / 60:.1f} min)")
    log(f"\nDone in {(time.time() - t0) / 60:.0f} min. Output: {MOD}")


if __name__ == "__main__":
    main()
