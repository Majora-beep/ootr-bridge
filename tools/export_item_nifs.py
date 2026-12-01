"""Write adult Link's tools (Megaton Hammer, Hookshot, Longshot, Bomb, Bombchu, Iron and Hover Boots) as rigid Skyrim SE
NIFs the bridge plugin can attach to joints of Link's OoT skeleton (mod/meshes/oot/link/bridge/linkadult_oot.nif).

Route (same as export_navi_nif.py / export_oot_skeleton_nif.py):
  1. romfs Model/*.bfres.zs and the Tex/*.bntx.zs they reference -> extracted/ (zstd with romfs/Pack/ZsDic.pack.zs)
  2. tools/bfres2dae/run.ps1 (Switch Toolbox) -> exported/<model>/<model>.dae + texture PNGs (bntx -> PNG happens there)
  3. here: DAE geometry (bind-pose model space, metres) -> unskinned BSTriShape(s) under a NiNode, Skyrim units (x70),
     BSLightingShaderProperty with diffuse (albedo x AO) and normal DDS made from the PNGs with Pillow.

Frames. Hand items keep their own model space: the remake parents an item's model root to Link's hand joint (the
Master Sword's model root sits on Weapon_R with the blade +Z, checked in game 2026-11-22), so the item's model origin
is the attach point and its axes are the joint's axes. Boots are skinned to Link's leg bones in the boot bfres: each
vertex is moved into the frame of the leg joint that carries it (Ankle_L/R or Toe_L/R or Leg_2_L/R, by the strongest
skin weight), using Link's bind pose from work/oot_skeleton.json, and written as one rigid NIF per joint. Rigid pieces
cannot bend at the ankle; the toe pieces follow Toe_*, so the boot creases where Link's own boot does.

    python -I tools/export_item_nifs.py [--no-export]      (--no-export: reuse existing DAEs)
out: mod/meshes/oot/items/*.nif, mod/textures/oot/items/*.dds, mod/SKSE/Plugins/OoTBridgeItemModels.json,
     work/items/models/*.png (previews), work/items/models/report.json
"""
from __future__ import annotations

import importlib.util
import json
import re
import subprocess
import time
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import oot_banc  # noqa: E402  (romfs path and zstd dictionaries)
import zstandard as zstd  # noqa: E402

spec = importlib.util.spec_from_file_location("linkexp", ROOT / "tools" / "export_oot_skeleton_nif.py")
LX = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LX)
pynifly, PynBufferTypes, TransformBuf = LX.pynifly, LX.PynBufferTypes, LX.TransformBuf

ROMFS = oot_banc.ROMFS
EXTRACTED = ROOT / "extracted"
EXPORTED = ROOT / "exported"
MESH_DIR = ROOT / "mod" / "meshes" / "oot" / "items"
TEX_DIR = ROOT / "mod" / "textures" / "oot" / "items"
MESH_PREFIX = "oot\\items\\"
TEX_PREFIX = "textures\\oot\\items\\"
JSON_OUT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeItemModels.json"
PREVIEW_DIR = ROOT / "work" / "items" / "models"
UNITS = LX.UNITS
SKEL = json.loads((ROOT / "work" / "oot_skeleton.json").read_text())
SKEL_BY = {j["name"]: j for j in SKEL}

# Model files (romfs Model/<file>.bfres.zs) and their actor's ModelInfo (romfs Pack/Actor/<actor>.pack.zs):
#   Item_Hammer   -> FmdbName Item_Hammer
#   Item_Hookshot -> FmdbName Item_Hookshot_Body, variation anim Weapon_Pose_Hook.fvbb
#   Item_Longshot -> FmdbName Item_Hookshot_Body, variation anim Weapon_Pose_Hook_Long.fvbb (same model, other meshes)
#   Item_Bomb     -> FmdbName Obj_Bomb
#   Item_Bombchu  -> FmdbName Item_Bombchu
#   Item_HeavyBoot / Item_HoverBoot -> Armor_Adult_HeavyBoot / Armor_Adult_HoverBoot
MODELS = {
    "hammer": "Item_Hammer.Item_Hammer",
    "hookshot": "Item_Hookshot.Item_Hookshot_Body",
    "bomb": "Obj_Bomb.Obj_Bomb",
    "bombchu": "Item_Bombchu.Item_Bombchu",
    "ironboots": "Armor_Adult_HeavyBoot.Armor_Adult_HeavyBoot",
    "hoverboots": "Armor_Adult_HoverBoot.Armor_Adult_HoverBoot",
    # child Link's tools (user, 2026-11-27: "can you also get child links gear functioning in game too")
    "slingshot": "Weapon_Range_SlingShot.Weapon_Range_SlingShot",
    "boomerang": "Item_Boomerang.Item_Boomerang",
    "dekustick": "Item_DekuStick.Item_DekuStick",
    "dekuseed": "Item_DekuSeed.Item_Shootable_DekuSeed",
    # the ocarinas in Link's hands while OoT's ocarina is out (user, 2026-11-29: "will the ocarina appear in links hands
    # in skyrim when i press the dpad button? last time it wasnt")
    "ocarina_fairy": "Item_Ocarina_Fairy.Item_Ocarina_Fairy",
    "ocarina_time": "Item_Ocarina_Time.Item_Ocarina_Time",
    # the Lens of Truth, worn as goggles while it is on (user, 2026-11-29: "when hitting up on the dpad to activate the
    # lens the model should appear on link on the skyrim side"); the remake has one per age
    "glasstruth_adult": "Armor_Adult_GlassTruth.Armor_Adult_GlassTruth",
    "glasstruth_child": "Armor_Child_GlassTruth.Armor_Child_GlassTruth",
    # the masks on d-pad up (user, 2026-12-01: "port over the mask system from oot"; src/masks.inl), child Link's armor
    **{f"mask_{k}": f"Armor_Child_Mask_{k}.Armor_Child_Mask_{k}" for k in
       ("Keaton", "Skull", "Spooky", "Bunny", "Goron", "Zora", "Gerudo", "Truth", "Amiibo0", "Amiibo1")},
}
SHADER_FILES = ["ExternalBinaryString.bfres"]


# ---------------------------------------------------------------- 1. extraction

def _dict():
    return oot_banc._dict_for("x.zs")


def decompress(src: Path, dst: Path) -> bool:
    """romfs .zs -> extracted/ (skips when the output is newer). Returns True if written."""
    if dst.exists() and dst.stat().st_mtime >= src.stat().st_mtime:
        return False
    dst.parent.mkdir(parents=True, exist_ok=True)
    data = zstd.ZstdDecompressor(dict_data=_dict()).decompress(src.read_bytes(), max_output_size=512 << 20)
    dst.write_bytes(data)
    return True


def extract_models() -> None:
    for name in SHADER_FILES:
        decompress(ROMFS / "Shader" / f"{name}.zs", EXTRACTED / "Shader" / name)
        if not (EXTRACTED / "Shader" / f"{name}.zs").exists():
            (EXTRACTED / "Shader" / f"{name}.zs").write_bytes((ROMFS / "Shader" / f"{name}.zs").read_bytes())
    if not (EXTRACTED / "Pack" / "ZsDic.pack.zs").exists():
        (EXTRACTED / "Pack").mkdir(parents=True, exist_ok=True)
        (EXTRACTED / "Pack" / "ZsDic.pack.zs").write_bytes((ROMFS / "Pack" / "ZsDic.pack.zs").read_bytes())
    for model in MODELS.values():
        if decompress(ROMFS / "Model" / f"{model}.bfres.zs", EXTRACTED / "Model" / f"{model}.bfres"):
            print("extracted", model)


def extract_textures(names: set[str]) -> int:
    n = 0
    for t in sorted(names):
        src = ROMFS / "Tex" / f"{t}.bntx.zs"
        if not src.exists():
            print("  no romfs texture", t)
            continue
        n += decompress(src, EXTRACTED / "Tex" / f"{t}.bntx")
    return n


STB = ROOT / "tools" / "dl-switchtoolbox" / "SwitchToolbox"


def _dae_done(dae: Path, since: float) -> bool:
    try:
        if dae.stat().st_mtime < since:
            return False
        with open(dae, "rb") as fh:
            fh.seek(max(0, dae.stat().st_size - 64))
            return b"</COLLADA>" in fh.read()
    except OSError:
        return False


def run_bfres2dae(models: list[str]) -> str:
    """BfresExport.exe (built by tools/bfres2dae/run.ps1) on the models, one process per model with a time limit:
    seen once 2026-11-26, the exporter wrote everything and then never exited."""
    exe = STB / "BfresExport.exe"
    if not exe.exists():   # run.ps1 compiles it on first use
        subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                        str(ROOT / "tools" / "bfres2dae" / "run.ps1")], capture_output=True, text=True)
    EXPORTED.mkdir(parents=True, exist_ok=True)
    log = ""
    for m in models:
        logf = EXPORTED / f"item_export_{m}.log"
        dae_path(m).unlink(missing_ok=True)
        with open(logf, "w") as fh:
            p = subprocess.Popen([str(exe), str(EXTRACTED), str(EXPORTED), f"Model/{m}.bfres"], cwd=STB,
                                 stdout=fh, stderr=subprocess.STDOUT)
            # It often writes everything and then hangs inside Switch Toolbox's DAE export, before its own "-> <dae>"
            # line: stop it once this run's DAE is complete (else each model sat out the whole time limit, 10 min
            # apiece). The textures are written before the DAE.
            start = 0.0   # the old DAE is removed first: only this run's counts (a re-export straight after the first
            for _ in range(600):   # one found the first one's file "complete" and was stopped before its textures)
                try:
                    p.wait(timeout=1)
                    break
                except subprocess.TimeoutExpired:
                    if _dae_done(dae_path(m), start):
                        time.sleep(1)
                        break
            if p.poll() is None:
                p.kill()   # this process only (its own PID)
                p.wait()
        log += logf.read_text(errors="replace") + "\n"
        print(f"bfres2dae {m}: {'ok' if dae_path(m).exists() else 'NO DAE'}")
    return log


def _stale_textures(m: str) -> bool:
    """the last export of m was missing textures that are extracted now (e.g. a build stopped between the export and
    its re-export): its DAE lacks those PNGs, so it is not up to date"""
    logf = EXPORTED / f"item_export_{m}.log"
    if not logf.exists():
        return False
    return any((EXTRACTED / "Tex" / f"{t}.bntx").exists()
               for t in re.findall(r"missing texture (\S+)", logf.read_text(errors="replace")))


def export_daes(force: bool) -> None:
    extract_models()
    todo = [m for m in MODELS.values()
            if force or not (EXPORTED / m / f"{m.split('.', 1)[1]}.dae").exists()
            or (EXPORTED / m / f"{m.split('.', 1)[1]}.dae").stat().st_mtime < (EXTRACTED / "Model" / f"{m}.bfres").stat().st_mtime
            or _stale_textures(m)]
    for attempt in range(2):
        if not todo:
            return
        log = run_bfres2dae(todo)
        missing = set(re.findall(r"missing texture (\S+)", log))
        if missing and extract_textures(missing) and attempt == 0:
            print("extracted", len(missing), "textures; exporting again")
            continue
        if "FAILED" in log:
            raise SystemExit("bfres2dae failed:\n" + log[-3000:])
        return




# ---------------------------------------------------------------- 2. DAE reading

import xml.etree.ElementTree as ET  # noqa: E402

NS = LX.NS


def dae_path(model: str) -> Path:
    return EXPORTED / model / f"{model.split('.', 1)[1]}.dae"


def dae_joints(root) -> dict:
    """Joint tree of the DAE's Armature: name -> {parent, local, world} (metres, column vectors)."""
    arm = root.find(".//c:node[@id='Armature']", NS)
    out: dict[str, dict] = {}

    def walk(node, parent):
        for ch in node.findall("c:node", NS):
            if ch.get("type") != "JOINT":
                continue
            m = np.array(ch.find("c:matrix", NS).text.split(), float).reshape(4, 4)
            name = ch.get("name")
            world = m if parent is None else out[parent]["world"] @ m
            out[name] = {"parent": parent, "local": m, "world": world}
            walk(ch, name)

    walk(arm, None)
    return out


def read_model(key: str) -> dict:
    dae = dae_path(MODELS[key])
    LX.DAE = dae
    geoms, skins = LX.read_dae()
    root = ET.parse(dae).getroot()
    imgs = {i.get("id"): i.findtext("c:init_from", namespaces=NS) for i in root.findall(".//c:library_images/c:image", NS)}
    eff = {e.get("id"): [imgs[x.text] for x in e.iter(f"{{{NS['c']}}}init_from") if x.text in imgs]
           for e in root.findall(".//c:library_effects/c:effect", NS)}
    mats = {m.get("id"): eff.get(m.find("c:instance_effect", NS).get("url")[1:], [])
            for m in root.findall(".//c:library_materials/c:material", NS)}
    for gid, g in geoms.items():
        g["part"] = g["name"].split("__")[0]
        sk = skins.get(gid)
        if sk is not None and not np.allclose(sk["bsm"], np.eye(4)):
            raise SystemExit(f"{key}/{g['name']}: bind shape matrix is not identity")
    return {"key": key, "dir": dae.parent, "geoms": geoms, "skins": skins, "mats": mats, "joints": dae_joints(root)}


def weights(sk: dict, nv: int) -> np.ndarray:
    W = np.zeros((nv, len(sk["names"])))
    k = 0
    for vi, n in enumerate(sk["vcount"]):
        for _ in range(n):
            row = sk["v"][k]
            W[vi, row[sk["joff"]]] += sk["wvals"][row[sk["woff"]]]
            k += 1
    return W


# ---------------------------------------------------------------- 3. textures

AO_STRENGTH = 0.7
SPEC_CLOTH, SPEC_METAL = 0.12, 0.55
# look="hard" (Link's tools, user 2026-11-30: "it doesnt look like it fits in skyrim ... bombs and bombchus look extremely
# flat and kinda matte"). The cloth numbers above gave the bomb ~5% specular at glossiness 15 and no reflections, and
# the gold trims (Mtl = 1 in the remake) came out as yellow clay. Hard surfaces get Skyrim's own recipe for shiny
# clutter and weapons instead: specular from the remake's roughness, a vanilla cubemap reflection through an env mask,
# and per-texel glossiness. The env mask is a Community Shaders "complex material" (R env strength, G glossiness
# scale, B metalness, A 0 = no parallax): with Extended Materials on, metal reflects in its albedo colour (gold looks
# gold); vanilla Skyrim reads only R, as a plain env mask.
SPEC_HARD, SPEC_HARD_METAL = 0.85, 1.0        # specular map at full smoothness: lacquer/plastic/wood, metal
ENV_HARD, ENV_HARD_METAL = 0.65, 0.95         # env mask at full smoothness
# Metal parts are full complex-material metal (CS blacks their albedo out and tints reflections by it). A 0.6 cap was
# tried and dropped: the user picked the full-metal hammer on ShinyDull and asked for that logic on every metal part of
# Link's tools (2026-11-30: "how you did the metal on that hammer, you should apply the same logic to all metal parts"),
# then "a blend of the two" (full metal on ShinyDull vs 0.6 on Ore_Steel): 0.8 on Ore_Steel sat midway in the previews
METAL_MAX = 0.8
METAL_MAX_BY: dict = {}   # per model key (tools/export_relics_nifs.py: the shields at 0.5, "a bit too intense" at 0.8)
# metalness capped on the coloured parts of a model (its grey steel keeps METAL_MAX): {key: {"metal": cap}}; used by
# tools/export_relics_nifs.py (the Master Sword's hilt, guard and gem, user 2026-12-01: "the non blade parts of the
# master sword are also a little dark")
METAL_LIMIT: dict = {}


def _by_prefix(table: dict, key: str):
    """table[k] for the longest k that key starts with (recoloured variants: "sword_master_corrupt" -> "sword_master")."""
    k = max((k for k in table if key.startswith(k)), key=len, default=None)
    return table[k] if k is not None else None
# Per-model looks beyond the remake's maps: where the albedo matches ("blue" / "green" dominant, or "all"), at least
# this smoothness and metalness. The bomb (user, 2026-11-30: "the base of the bomb should be more shiny and slightly
# metallic"): its navy shell; the fuse rope and gold cap keep their maps. The pickups (user, 2026-11-30: "touch up the
# appearence of pickups like hearts, rupees and magic bottles", tools/export_drop_nifs.py): rupees are gems (the
# remake gives them no roughness map; metalness tints the reflection in the rupee's colour), the heart glossy, the
# jars' green glass.
# Glass (user, 2026-11-30: "the rupees should look glass like, as they are gems after all" - the opaque ones read as
# plastic): alpha blended at this opacity, one-sided with depth write (a convex gem: no self-sorting), white glass
# reflections (no metalness) at this env strength, full specular.
# 2026-12-01: opaque after all (user, with a photo of the remake's blue rupee: "you shouldnt really be able to see through
# them" - 0.5, 0.75 and 0.9 all read see-through): a solid gem, its colour carried by tinted reflections (HARD_SHELL
# metal 0.45) and its own glow (export_drop_nifs.py RUPEE_GLOW), alpha 1 = drawn opaque.
GLASS = {"rupee_green": dict(alpha=1.0, env=1.0), "rupee_blue": dict(alpha=1.0, env=1.0),
         "rupee_red": dict(alpha=1.0, env=1.0)}
HARD_SHELL = {
    "bomb": dict(smooth=0.85, metal=0.35, where="blue"),
    "rupee_green": dict(smooth=1.0, metal=0.45, where="all"), "rupee_blue": dict(smooth=1.0, metal=0.45, where="all"),
    "rupee_red": dict(smooth=1.0, metal=0.45, where="all"),
    "heart": dict(smooth=0.85, metal=0.15, where="all"),
    "magic_small": dict(smooth=0.9, metal=0.1, where="green"), "magic_large": dict(smooth=0.9, metal=0.1, where="green"),
}
GLOSS_MIN, GLOSS_MAX = 15.0, 140.0            # Skyrim glossiness (Phong exponent) for smoothness 0 and 1
DEFAULT_CUBEMAP = "textures\\cubemaps\\ShinyBright_e.dds"
CUBEMAPS = {   # vanilla Skyrim cubemaps (Skyrim - Textures*.bsa), by model; the hammer on ShinyDull = the user's
    # option A (metal 0.8 on ShinyDull), the other steel on option B (Ore_Steel), 2026-11-30
    "hammer": "textures\\cubemaps\\ShinyDull_e.dds", "hookshot": "textures\\cubemaps\\Ore_Steel_e.dds",
    "ironboots": "textures\\cubemaps\\Ore_Steel_e.dds", "bomb": "textures\\cubemaps\\ShinyGlass_e.dds",
    "bombchu": "textures\\cubemaps\\ShinyGlass_e.dds", "ocarina_fairy": "textures\\cubemaps\\ShinyGlass_e.dds",
    "ocarina_time": "textures\\cubemaps\\ShinyGlass_e.dds",
    # pickups (tools/export_drop_nifs.py)
    "heart": "textures\\cubemaps\\ShinyGlass_e.dds", "rupee_green": "textures\\cubemaps\\ShinyGlass_e.dds",
    "rupee_blue": "textures\\cubemaps\\ShinyGlass_e.dds", "rupee_red": "textures\\cubemaps\\ShinyGlass_e.dds",
    "magic_small": "textures\\cubemaps\\ShinyGlass_e.dds", "magic_large": "textures\\cubemaps\\ShinyGlass_e.dds",
}


def _png(d: Path, name: str, size=None, gray=False):
    p = d / f"{name}.png"
    if not p.exists():
        return None
    im = Image.open(p).convert("RGBA")
    if size and im.size != size:
        im = im.resize(size, Image.LANCZOS)
    a = np.asarray(im).astype(np.float32) / 255
    return a[..., 0] if gray else a


def save_dds(arr: np.ndarray, path: Path, alpha: bool) -> None:
    im = Image.fromarray((np.clip(arr, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")
    w, h = im.size
    if w % 4 or h % 4:
        im = im.resize(((w + 3) // 4 * 4, (h + 3) // 4 * 4), Image.LANCZOS)
    im.save(path, pixel_format="DXT5" if alpha else "DXT1")


_TEX_CACHE: dict[tuple, dict] = {}


def material_textures(m: dict, mat: str, mode: str, look: str = "cloth") -> dict:
    """DDS pair for one material, from the PNGs bfres2dae wrote: diffuse = albedo x AO (alpha kept for cut-out and
    blended materials), normal = the remake's two-channel normal with blue rebuilt, alpha = specular (from the
    roughness and metalness maps). look="hard" (tools) also writes the env mask (see SPEC_HARD) and returns the
    shape's glossiness. Returns {diffuse, normal, alpha, metal, source[, env_mask, gloss]}."""
    files = m["mats"].get(mat, [])
    colour = next((f for f in files if not f.endswith("_Nrm.png")), None)
    nrm_f = next((f for f in files if f.endswith("_Nrm.png")), None)
    if colour is None:
        raise SystemExit(f"{m['key']}: no colour texture for {mat} ({files})")
    stem = colour[:-4]
    pre = stem.rsplit("_", 1)[0]
    key = (m["key"], stem, nrm_f, mode, look)   # materials sharing maps share one DDS pair
    if key in _TEX_CACHE:
        return _TEX_CACHE[key]
    d = m["dir"]
    alb = _png(d, stem)
    size = (alb.shape[1], alb.shape[0])
    rgb = alb[..., :3]
    ao = _png(d, f"{pre}_AO", size, gray=True) if mode != "glow" else None
    if ao is not None:
        rgb = rgb * (1 - AO_STRENGTH + AO_STRENGTH * ao)[..., None]
    has_alpha = mode in ("cutout", "blend", "glass")
    alpha = alb[..., 3] if has_alpha else np.ones(size[::-1], np.float32)
    if m["key"] in GLASS:
        alpha = np.full(size[::-1], GLASS[m["key"]]["alpha"], np.float32)
    base = f"{m['key']}_{mat.replace('Mt_', '').lower()}"
    TEX_DIR.mkdir(parents=True, exist_ok=True)
    save_dds(np.dstack([rgb, alpha]), TEX_DIR / f"{base}_d.dds", alpha=has_alpha)

    nrm = _png(d, nrm_f[:-4]) if nrm_f else None
    if nrm is None:
        nrm = np.zeros((4, 4, 4), np.float32)
        nrm[..., :2] = 0.5
    nsize = (nrm.shape[1], nrm.shape[0])
    x, y = nrm[..., 0] * 2 - 1, nrm[..., 1] * 2 - 1
    z = np.sqrt(np.clip(1 - x * x - y * y, 0, 1))
    rgh = _png(d, f"{pre}_Rgh", nsize, gray=True)
    smooth = (1 - rgh) if rgh is not None else np.full(nsize[::-1], 0.3, np.float32)
    mtl = _png(d, f"{pre}_Mtl", nsize, gray=True)
    metal = float(mtl.mean()) if mtl is not None else 0.0
    out = {"diffuse": f"{base}_d.dds", "normal": f"{base}_n.dds", "alpha": mode, "metal": metal,
           "source": [colour, nrm_f]}
    if look == "hard":
        mt = mtl if mtl is not None else np.zeros_like(smooth)
        if m["key"] in HARD_SHELL:
            sh_ = HARD_SHELL[m["key"]]
            c = np.asarray(Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8)).resize(nsize, Image.LANCZOS),
                           np.float32) / 255
            ch = {"blue": 2, "green": 1}.get(sh_["where"])
            if ch is None:
                shell = np.ones(c.shape[:2], np.float32)
            else:   # that channel dominant
                shell = np.clip((c[..., ch] - np.delete(c[..., :3], ch, axis=2).max(2) - 0.02) / 0.06, 0, 1)
            smooth = smooth + (np.maximum(smooth, sh_["smooth"]) - smooth) * shell
            mt = mt + (np.maximum(mt, sh_["metal"]) - mt) * shell
        lim = _by_prefix(METAL_LIMIT, m["key"])
        if lim:   # metalness capped where the albedo is coloured (not grey steel)
            c = np.asarray(Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8)).resize(nsize, Image.LANCZOS),
                           np.float32) / 255
            sat = c[..., :3].max(2) - c[..., :3].min(2)
            coloured = np.clip((sat - 0.08) / 0.1, 0, 1)
            mt = mt + (np.minimum(mt, lim["metal"]) - mt) * coloured
        spec = SPEC_HARD * smooth ** 1.5 * (1 - mt) + SPEC_HARD_METAL * smooth * mt
        g = GLOSS_MIN + (GLOSS_MAX - GLOSS_MIN) * smooth ** 2
        gloss = float(np.percentile(g, 90))
        env = ENV_HARD * smooth ** 2 * (1 - mt) + ENV_HARD_METAL * (0.25 + 0.75 * smooth) * mt
        if m["key"] in GLASS:
            env = np.full_like(env, GLASS[m["key"]]["env"])
            spec = np.full_like(spec, 1.0)
        gscale = np.clip(g / gloss, 8 / 255, 1)
        save_dds(np.dstack([env, gscale, (_by_prefix(METAL_MAX_BY, m["key"]) or METAL_MAX) * mt, np.zeros_like(env)]),
                 TEX_DIR / f"{base}_m.dds", alpha=True)
        out.update(env_mask=f"{base}_m.dds", gloss=round(gloss, 1))
    else:
        spec = SPEC_CLOTH * smooth ** 2
        if mtl is not None:
            spec = spec * (1 - mtl) + SPEC_METAL * smooth * mtl
    save_dds(np.dstack([(x + 1) / 2, (y + 1) / 2, (z + 1) / 2, spec]), TEX_DIR / f"{base}_n.dds", alpha=True)
    _TEX_CACHE[key] = out
    return out


def material_mode(mat: str, m: dict) -> str:
    """opaque / cutout (alpha test) / blend (alpha blend, two-sided) / glow (additive, self-lit) / glass (alpha blend,
    one-sided, depth write, env-mapped: GLASS)."""
    if m["key"] in GLASS:
        return "glass" if GLASS[m["key"]]["alpha"] < 0.999 else "opaque"
    if mat == "Mt_LensesSpecular":               # the Lens's glassy sheen: its colour map is the _Emc texture
        return "glow"
    if mat == "Mt_Lenses":                       # the Lens's glass, seen through
        return "blend"
    if mat == "Mt_Boots_TransParent":            # hover boots' wings, outer side: its colour map is the _Emc texture
        return "glow"
    if mat == "Mt_Boots_TransParent_Backside":   # inner side of the wings: albedo with ~25% alpha
        return "blend"
    if "AlphaMask" in mat:
        return "cutout"
    files = m["mats"].get(mat, [])
    colour = next((f for f in files if not f.endswith("_Nrm.png")), None)
    a = _png(m["dir"], colour[:-4]) if colour else None
    if a is not None and (a[..., 3] < 0.5).mean() > 0.001:   # e.g. the bomb's fuse fibres
        return "cutout"
    return "opaque"


# ---------------------------------------------------------------- 4. pieces

# Hand items: the remake's own data names the bone (romfs Pack/Actor/*.pack.zs, see the notes).
HAND_ITEMS = [
    # child Link (309-joint skeleton: Weapon_L / Weapon_R as the adult's). Player_Child's equipment params name
    # Weapon_L / Weapon_R for tools and the bow-type weapon (the strings are in Pack/Actor/Player_Child.pack.zs; the BYML
    # values are not decoded here): slingshot in the bow hand (Weapon_R, as the adult's bow), boomerang and Deku Stick in
    # the sword hand (Weapon_L). Model frame = joint frame, as for the adult tools.
    dict(name="slingshot", model="slingshot", parts=None, joint="Weapon_R", origin=(0.0, 0.0, 0.0), attach="joint",
         notes="Fairy Slingshot (child). Held in the bow hand like the adult's bow; model frame = joint frame."),
    dict(name="boomerang", model="boomerang", parts=None, joint="Weapon_L", origin=(0.0, 0.0, 0.0), attach="joint",
         notes="Boomerang (child). In the sword hand; also drawn spinning in flight (item_models.inl)."),
    dict(name="dekustick", model="dekustick", parts=None, joint="Weapon_L", origin=(0.0, 0.0, 0.0), attach="joint",
         notes="Deku Stick (child). Held like the sword in Weapon_L; model frame = joint frame."),
    # the ocarinas (2026-11-29): rigid on the model's Skl_Root, origin mid-body, mouthpiece +Y. FK of the remake's
    # Ocarina_Child_StartWait puts the mouthpiece 4 cm from Link's upper lip on Weapon_L (6 cm off to his right on
    # Weapon_R), the other hand on its far end; Weapon_L is also the remake's SubToolEquippedBoneName.
    dict(name="ocarina_fairy", model="ocarina_fairy", parts=None, joint="Weapon_L", origin=(0.0, 0.0, 0.0),
         attach="joint", notes="Fairy Ocarina, in Link's hands while OoT's ocarina is out. Model frame = joint frame."),
    dict(name="ocarina_time", model="ocarina_time", parts=None, joint="Weapon_L", origin=(0.0, 0.0, 0.0),
         attach="joint", notes="Ocarina of Time, in Link's hands while OoT's ocarina is out. Model frame = joint frame."),
    dict(name="dekuseed", model="dekuseed", parts=None, joint="Weapon_R", origin=(0.0, 0.0, 0.0), attach="world",
         notes="The slingshot's Deku Seed in flight (Item_Shootable_DekuSeed); placed in the world by item_models.inl."),
    # 2026-11-28: a half turn on the hand (read from the idle poses' right hand at -Z) swung the hammer "backwards" in
    # game; FK of the remake's two-handed slam (Player_Adult_02 LSword_Attack_Vertical1) brings the head (+Z, as here)
    # down onto the ground 1.9 m in front of Link, the turned one under his feet. So no turn: model frame = joint frame.
    dict(name="hammer", model="hammer", parts=None, joint="Weapon_L", origin=(0.0, 0.0, 0.0), attach="joint",
         notes="Megaton Hammer. Player_Adult EquipmentUserParam WeaponEquippedBoneName = Weapon_L and the equipped "
               "actor Weapon_Hammer is a Weapon_Lsword_Base weapon (held like the sword). Model frame = joint frame: "
               "handle +Z, grip at the origin, head at z 0.75-1.45 m, striking face -X (WeaponParam TopPosOffset "
               "(-0.45, 0, 1.05)). Other hand about 0.6 m up the handle (HandIK Player_GetUp_L_Hammer: Weapon_R "
               "target offset z 0.6). Equipped hammer has no pose anim (bind pose, scale 1)."),
    dict(name="hookshot", model="hookshot", parts=["HookShot_Body_01", "HookShot_Hook_01"], joint="Weapon_L",
         origin=(0.0, 0.0, 0.0), attach="joint",
         notes="Hookshot. HookshotParam BowEquippedBoneName = Weapon_L; ShotStartPosOfsFromEquippedBone (-0.3, 0, 0) "
               "matches the model's FirePos_HookShot (x -0.33), so model frame = joint frame and the barrel points "
               "-X. Meshes as bone-visibility anim Weapon_Pose_Hook shows them (LongHook and Tip_LongHook hidden). "
               "Chain mesh left out (inside the barrel while held)."),
    dict(name="longshot", model="hookshot", parts=["HookShot_Body_01", "LongHook_Body_01", "LongHook_Hook_01"],
         joint="Weapon_L", origin=(0.0, 0.0, 0.0), attach="joint",
         notes="Longshot: same bfres as the Hookshot (ModelInfo FmdbName Item_Hookshot_Body), not a texture variant. "
               "Bone-visibility anim Weapon_Pose_Hook_Long shows the LongHook barrel extension and claw and hides "
               "Tip_HookShot's claw. Same joint and frame as the Hookshot (ShotStartPosOfsFromEquippedBone "
               "(-0.4, 0, 0))."),
    dict(name="bomb", model="bomb", parts=None, joint="Weapon_R", origin=(0.0, 0.0307, 0.0), attach="lift",
         notes="Bomb (actor Item_Bomb, model Obj_Bomb). Lifted overhead: PlayerLifterParam Default BindBoneName = "
               "Weapon_R, both hands IK'd to LocatorContainerParam ForAdult points (+-0.197, 0.031, +-0.053) under "
               "the ball. NIF origin = midpoint of those hand points, object axes (Y up). Place it at the midpoint "
               "of Weapon_L and Weapon_R, upright in Link's facing frame (the game keeps it upright, "
               "IsChaseRotateOffset), not in the hand's rotation."),
    dict(name="bombchu", model="bombchu", parts=None, joint="Weapon_R", origin=(0.0, -0.0516, 0.1315), attach="lift",
         notes="Bombchu. Lifted like the bomb (HandIK Player_Delay_Lift_Bombchu LocatorRootBone Weapon_R); ForAdult "
               "hand points (+-0.175, -0.167, 0.092) from Skl_Root. NIF origin = midpoint of those hand points; nose "
               "+Z, up +Y. LiftPosOffset (0, 0.016, -0.066). Place at the hands' midpoint, upright, nose along Link's "
               "facing."),
]
# Head items: the remake's armor skinned to the head (the Lens of Truth: band on Head_2, its two lenses on Glass_Left /
# Glass_Right, bones of the armor's own that ride on Head_2). Written as one rigid piece in Head_2's bind frame, like the
# boot pieces; the lenses' own bones only move in the armor's animation, which the bridge doesn't play.
HEAD_ITEMS = [
    dict(name="glasstruth_adult", model="glasstruth_adult", joint="Head_2",
         notes="Lens of Truth (adult), worn while OoT's Lens is on (PlayerStatus.IsActiveGlassTruth). Rigid piece of the "
               "skinned Armor_Adult_GlassTruth, vertices moved into joint Head_2's bind frame."),
    dict(name="glasstruth_child", model="glasstruth_child", joint="Head_2",
         notes="Lens of Truth (child), as the adult's: Armor_Child_GlassTruth on Head_2."),
    *[dict(name=f"mask_{k}", model=f"mask_{k}", joint="Head_2",
           notes=f"{label} (child), worn while OoT's d-pad up has it on (PlayerStatus.EquipHeadArmor "
                 f"Armor_Child_Mask_{k}, IsActiveHeadArmor) or a Relics of Hyrule mask stands for it (src/masks.inl). "
                 f"Rigid piece of the skinned Armor_Child_Mask_{k}, vertices moved into joint Head_2's bind frame.")
      for k, label in (("Keaton", "Keaton Mask"), ("Skull", "Skull Mask"), ("Spooky", "Spooky Mask"),
                       ("Bunny", "Bunny Hood"), ("Goron", "Goron Mask"), ("Zora", "Zora Mask"), ("Gerudo", "Gerudo Mask"),
                       ("Truth", "Mask of Truth"), ("Amiibo0", "Link mask"), ("Amiibo1", "Zelda mask"))],
]


def head_parts(m: dict, joint: str) -> list:
    """Every mesh of a head-skinned armor, moved into the joint's bind frame (metres)."""
    jw = m["joints"][joint]["world"]
    ib = np.linalg.inv(jw)
    R = ib[:3, :3] / np.linalg.norm(ib[:3, :3], axis=0)
    parts = []
    for gid, g in m["geoms"].items():
        sk = m["skins"].get(gid)
        if sk is not None and joint in sk["names"]:
            err = float(np.abs(sk["inv_bind"][sk["names"].index(joint)] @ jw - np.eye(4)).max())
            if err > 1e-3:
                raise SystemExit(f"{m['key']}: inverse bind of {joint} disagrees with the joint tree ({err:.2e})")
        pos = (ib[:3, :3] @ g["pos"].T).T + ib[:3, 3]
        nrm = (R @ g["nrm"].T).T
        nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
        parts.append(dict(part=g["part"], material=g["material"], pos=pos, nrm=nrm, uv=g["uv"], tris=g["tris"]))
    return parts


BOOT_ITEMS = [
    dict(name="ironboots", model="ironboots", label="Iron Boots"),
    dict(name="hoverboots", model="hoverboots", label="Hover Boots"),
]
BOOT_PIECES = ("Leg_2", "Ankle", "Toe")    # one rigid piece per side on each of these joints
BOOT_NOTES = ("{label}, {side} {what}: rigid piece of the skinned boot, vertices moved into joint {joint}'s bind frame "
              "with the boot's own inverse bind (armor bones bind to Link's same-named bones, SameBoneModelBindParam "
              "BindType RotTrans). Wearing them hides Link's own boot materials (ArmorParam HideMaterialGroupNameList "
              "G_Boots = Mt_Boots, Mt_Boots_Far, Mt_Boots_Metal, Mt_Boots_Far_AlphaMask): hide the Link_Boots_* shapes.")


def boot_piece_of(joints: dict, j: str) -> str | None:
    """Leg joint whose rigid piece carries vertices skinned to joint j (walks up the boot's own joint tree)."""
    side = "_L" if j.endswith("_L") else "_R" if j.endswith("_R") else None
    n = j
    while n is not None:
        for p in BOOT_PIECES:
            if n in (p + "_L", p + "_R"):
                return n
        if n.startswith(("Leg_1_", "Waist", "Skl_Root")) or n == "Root":
            break
        n = joints[n]["parent"]
    return f"Leg_2{side}" if side else None


def boot_split(m: dict) -> dict:
    """{joint: [part dict]}: each triangle goes to the piece with the most skin weight on its corners; vertices are
    moved into that joint's bind frame (metres)."""
    joints = m["joints"]
    pieces = [p + s for s in ("_L", "_R") for p in BOOT_PIECES]
    pidx = {p: i for i, p in enumerate(pieces)}
    out: dict[str, list] = {p: [] for p in pieces}
    for gid, g in m["geoms"].items():
        sk = m["skins"][gid]
        nv = len(g["pos"])
        W = weights(sk, nv)
        P = np.zeros((nv, len(pieces)))
        for b, jn in enumerate(sk["names"]):
            pj = boot_piece_of(joints, jn)
            if pj is None:   # joint without a side: by which leg the vertex is on (Link's left is +X)
                for vi in np.nonzero(W[:, b])[0]:
                    P[vi, pidx["Leg_2_L" if g["pos"][vi, 0] > 0 else "Leg_2_R"]] += W[vi, b]
                continue
            P[:, pidx[pj]] += W[:, b]
        tri_piece = P[g["tris"]].sum(axis=1).argmax(axis=1)
        for pi, pj in enumerate(pieces):
            sel = g["tris"][tri_piece == pi]
            if not len(sel):
                continue
            used, inv = np.unique(sel, return_inverse=True)
            # inverse bind of the piece joint: the skin's own matrix when the shape lists it, else the joint tree's
            if pj in sk["names"]:
                ib = sk["inv_bind"][sk["names"].index(pj)]
                err = float(np.abs(ib @ joints[pj]["world"] - np.eye(4)).max())
                if err > 1e-3:
                    raise SystemExit(f"{m['key']}: inverse bind of {pj} disagrees with the joint tree ({err:.2e})")
            else:
                ib = np.linalg.inv(joints[pj]["world"])
            pos = (ib[:3, :3] @ g["pos"][used].T).T + ib[:3, 3]
            R = ib[:3, :3] / np.linalg.norm(ib[:3, :3], axis=0)
            nrm = (R @ g["nrm"][used].T).T
            nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
            out[pj].append(dict(part=g["part"], material=g["material"], pos=pos, nrm=nrm, uv=g["uv"][used],
                                tris=inv.reshape(-1, 3)))
    return out


def hand_parts(m: dict, wanted, origin) -> list:
    o = np.asarray(origin, float)
    parts = []
    for g in m["geoms"].values():
        if wanted is not None and g["part"] not in wanted:
            continue
        parts.append(dict(part=g["part"], material=g["material"], pos=g["pos"] - o, nrm=g["nrm"], uv=g["uv"],
                          tris=g["tris"]))
    if wanted is not None:
        missing = set(wanted) - {p["part"] for p in parts}
        if missing:
            raise SystemExit(f"{m['key']}: meshes not found {missing}")
    return parts


# ---------------------------------------------------------------- 5. NIF writing and checks

SF1_SPECULAR, SF1_SKINNED, SF1_MODEL_SPACE_NORMALS, SF1_OWN_EMIT = 1 << 0, 1 << 1, 1 << 12, 1 << 22
SF1_ENVIRONMENT_MAPPING = 1 << 7
SF2_ZBUFFER_WRITE, SF2_DOUBLE_SIDED = 1 << 0, 1 << 4
ALPHA_BLEND = 1 | (6 << 1) | (7 << 5)
ALPHA_ADDITIVE = 1 | (6 << 1) | (0 << 5)
_TMPL = None


def templates():
    """Shader templates from the in-game-tested Link body NIF (cloth shader, feather cut-out alpha)."""
    global _TMPL
    if _TMPL is None:
        t = pynifly.NifFile(str(LX.TEMPLATE))
        by = {s.name: s for s in t.shapes}
        _TMPL = (t, by["Link_Angin_Hood_B"], by["Link_Feather_Feather"])
    return _TMPL


def write_nif(path: Path, root_name: str, parts: list, m: dict, emit=None, two_sided=False, look="cloth") -> list:
    """emit: (r, g, b, mult) makes every shape self-lit in that colour (the bomb's red fuse flash).
    two_sided: every shape drawn from both sides (thin leaves: the grass clippings).
    look: "cloth" (Link's matte cloth shader) or "hard" (tools: env-mapped, see SPEC_HARD)."""
    _, cloth, feather = templates()
    path.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(path), root_name=root_name)
    report = []
    for i, p in enumerate(parts):
        mode = material_mode(p["material"], m)
        tex = material_textures(m, p["material"], mode, look)
        env = look == "hard" and mode in ("opaque", "cutout", "glass")
        name = f"{root_name}_{p['part']}" + (f"_{i}" if any(q["part"] == p["part"] for q in parts[:i]) else "")
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sh = nif.createShapeFromData(name, [tuple(v) for v in (p["pos"] * UNITS).tolist()],
                                     [tuple(int(x) for x in t) for t in p["tris"].tolist()],
                                     [(float(u), 1.0 - float(v)) for u, v in p["uv"]],
                                     [tuple(n) for n in p["nrm"].tolist()], props=props)
        for f, _ in type(cloth.shader.properties)._fields_:
            setattr(sh.shader.properties, f, getattr(cloth.shader.properties, f))
        q = sh.shader.properties
        q.Shader_Flags_1 = (q.Shader_Flags_1 & ~(SF1_SKINNED | SF1_MODEL_SPACE_NORMALS)) | SF1_SPECULAR
        q.Glossiness = 40.0 if tex["metal"] > 0.25 else 15.0
        if env:
            q.Shader_Type = 1                                   # environment map
            q.Shader_Flags_1 |= SF1_ENVIRONMENT_MAPPING
            q.Glossiness = tex["gloss"]
            q.Spec_Str = 1.0
            q.Env_Map_Scale = 1.0
        if mode in ("blend", "glow"):
            q.Shader_Flags_2 = (q.Shader_Flags_2 | SF2_DOUBLE_SIDED) & ~SF2_ZBUFFER_WRITE
        if mode == "glow":
            q.Shader_Flags_1 |= SF1_OWN_EMIT
            for k, v in enumerate((0.55, 0.85, 1.0, 1.0)):
                q.Emissive_Color[k] = v
            q.Emissive_Mult = 1.0
        if two_sided:
            q.Shader_Flags_2 |= SF2_DOUBLE_SIDED
        if emit is not None:
            q.Shader_Flags_1 |= SF1_OWN_EMIT
            for k, v in enumerate((*emit[:3], 1.0)):
                q.Emissive_Color[k] = v
            q.Emissive_Mult = emit[3]
        sh.shader.name = name
        sh.save_shader_attributes()
        sh.set_texture("Diffuse", TEX_PREFIX + tex["diffuse"])
        sh.set_texture("Normal", TEX_PREFIX + tex["normal"])
        if env:
            sh.set_texture("EnvMap", CUBEMAPS.get(m["key"], DEFAULT_CUBEMAP))
            sh.set_texture("EnvMask", TEX_PREFIX + tex["env_mask"])
        if mode != "opaque":
            sh.has_alpha_property = True
            if mode == "glass":
                sh.alpha_property.properties.flags = ALPHA_BLEND
                sh.alpha_property.properties.threshold = 0
            elif mode == "cutout":
                sh.alpha_property.properties.flags = feather.alpha_property.properties.flags
                sh.alpha_property.properties.threshold = feather.alpha_property.properties.threshold
            else:
                sh.alpha_property.properties.flags = ALPHA_BLEND if mode == "blend" else ALPHA_ADDITIVE
                sh.alpha_property.properties.threshold = 0
            sh.save_alpha_property()
        report.append({"shape": name, "material": p["material"], "mode": mode, "verts": int(len(p["pos"])),
                       "tris": int(len(p["tris"])), "diffuse": tex["diffuse"], "normal": tex["normal"]})
    nif.save()
    return report


def verify_nif(path: Path, expect: list) -> dict:
    """Load the NIF back with PyNifly: shapes, vertex and triangle counts, unskinned, textures on disk, bounds."""
    chk = pynifly.NifFile(str(path))
    shapes = sorted(chk.shapes, key=lambda s: s.name)
    exp = sorted(expect, key=lambda e: e["shape"])
    if len(shapes) != len(exp):
        raise SystemExit(f"{path.name}: {len(shapes)} shapes, expected {len(exp)}")
    allv = []
    for s, e in zip(shapes, exp):
        if s.name != e["shape"] or len(s.verts) != e["verts"] or len(s.tris) != e["tris"]:
            raise SystemExit(f"{path.name}: {s.name} {len(s.verts)}v/{len(s.tris)}t, expected {e}")
        if s.shader.properties.Shader_Flags_1 & SF1_SKINNED or getattr(s, "is_skinned", False):
            raise SystemExit(f"{path.name}: {s.name} is skinned")
        for slot in ("Diffuse", "Normal") + (("EnvMask",) if s.textures.get("EnvMask") else ()):
            t = s.textures[slot]
            if not (ROOT / "mod" / t).exists():
                raise SystemExit(f"{path.name}: {s.name} {slot} texture missing: {t}")
        allv.append(np.asarray(s.verts, float))
    v = np.vstack(allv)
    lo, hi = v.min(0), v.max(0)
    return {"shapes": len(shapes), "verts": int(len(v)), "tris": int(sum(e["tris"] for e in exp)),
            "bounds_units": [lo.round(2).tolist(), hi.round(2).tolist()],
            "size_m": ((hi - lo) / UNITS).round(3).tolist(), "root": chk.rootNode.name}


# ---------------------------------------------------------------- 6. previews (numpy z-buffer, read from the NIFs)

def nif_meshes(path: Path, xform=np.eye(4)) -> list:
    out = []
    for s in pynifly.NifFile(str(path)).shapes:
        p = np.asarray(s.verts, float) / UNITS
        n = np.asarray(s.normals, float) if s.normals else np.zeros_like(p)
        p = (xform[:3, :3] @ p.T).T + xform[:3, 3]
        R = xform[:3, :3] / np.linalg.norm(xform[:3, :3], axis=0)
        n = (R @ n.T).T
        tex = np.asarray(Image.open(ROOT / "mod" / s.textures["Diffuse"]).convert("RGBA"), np.float32) / 255
        mode = "opaque"
        if s.has_alpha_property:
            mode = "cutout" if s.alpha_property.properties.flags & (1 << 9) else "blend"   # bit 9: alpha test
        out.append(dict(pos=p, nrm=n, uv=np.asarray(s.uvs, float), idx=np.asarray(s.tris, int), tex=tex,
                        mode=mode, glow=bool(s.shader.properties.Shader_Flags_1 & SF1_OWN_EMIT)))
    return out


def render(meshes: list, view: np.ndarray, size=(420, 420), fit=None, axes_len=0.0) -> np.ndarray:
    """view: 3x3 rotation, camera looks down -Z of the rotated frame, screen x = rotated +X, up = rotated +Y."""
    Wd, Hd = size
    allp = np.vstack([m["pos"] for m in meshes]) @ view.T
    lo, hi = (allp.min(0), allp.max(0)) if fit is None else fit
    if axes_len:
        ax = np.vstack([np.zeros(3), np.eye(3) * axes_len]) @ view.T
        lo, hi = np.minimum(lo, ax.min(0)), np.maximum(hi, ax.max(0))
    scale = 0.9 * min(Wd / max(hi[0] - lo[0], 1e-6), Hd / max(hi[1] - lo[1], 1e-6))
    cx, cy = (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2
    img = np.zeros((Hd, Wd, 3), np.float32) + np.array([0.20, 0.22, 0.26], np.float32)
    zbuf = np.full((Hd, Wd), -np.inf, np.float32)
    light = np.array([0.4, 0.6, 0.7])
    light /= np.linalg.norm(light)
    order = sorted(meshes, key=lambda m: m["mode"] in ("blend",) or m["glow"])
    for m in order:
        p = m["pos"] @ view.T
        n = m["nrm"] @ view.T
        sx = Wd / 2 + (p[:, 0] - cx) * scale
        sy = Hd / 2 - (p[:, 1] - cy) * scale
        sz = p[:, 2]
        shade = 0.4 + 0.6 * np.abs(n @ light)
        th, tw = m["tex"].shape[:2]
        for t in m["idx"]:
            x, y = sx[t], sy[t]
            x0, x1 = int(max(np.floor(x.min()), 0)), int(min(np.ceil(x.max()), Wd - 1))
            y0, y1 = int(max(np.floor(y.min()), 0)), int(min(np.ceil(y.max()), Hd - 1))
            if x0 > x1 or y0 > y1:
                continue
            den = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2])
            if abs(den) < 1e-12:
                continue
            gy, gx = np.mgrid[y0:y1 + 1, x0:x1 + 1]
            px, py = gx + 0.5, gy + 0.5
            w0 = ((y[1] - y[2]) * (px - x[2]) + (x[2] - x[1]) * (py - y[2])) / den
            w1 = ((y[2] - y[0]) * (px - x[2]) + (x[0] - x[2]) * (py - y[2])) / den
            w2 = 1 - w0 - w1
            inside = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
            if not inside.any():
                continue
            z = w0 * sz[t[0]] + w1 * sz[t[1]] + w2 * sz[t[2]]
            vis = inside & (z > zbuf[gy, gx])
            if not vis.any():
                continue
            u = w0 * m["uv"][t[0], 0] + w1 * m["uv"][t[1], 0] + w2 * m["uv"][t[2], 0]
            v = w0 * m["uv"][t[0], 1] + w1 * m["uv"][t[1], 1] + w2 * m["uv"][t[2], 1]
            c = m["tex"][(np.mod(v, 1.0) * th).astype(int) % th, (np.mod(u, 1.0) * tw).astype(int) % tw]
            if m["mode"] == "cutout":
                vis &= c[..., 3] > 0.5
            yy, xx = gy[vis], gx[vis]
            if m["glow"] or m["mode"] == "blend":
                a = 0.6 if m["glow"] else c[..., 3][vis][:, None]
                img[yy, xx] = img[yy, xx] * (1 - a) + c[..., :3][vis] * a
                continue
            s = w0 * shade[t[0]] + w1 * shade[t[1]] + w2 * shade[t[2]]
            zbuf[yy, xx] = z[vis]
            img[yy, xx] = c[..., :3][vis] * s[vis][:, None]
    if axes_len:   # joint axes at the origin: X red, Y green, Z blue
        o = np.zeros(3) @ view.T
        for k, col in enumerate(((1, 0.2, 0.2), (0.2, 1, 0.2), (0.3, 0.5, 1))):
            e = np.eye(3)[k] * axes_len @ view.T
            for t in np.linspace(0, 1, 200):
                q = o + (e - o) * t
                X, Y = int(Wd / 2 + (q[0] - cx) * scale), int(Hd / 2 - (q[1] - cy) * scale)
                if 1 <= X < Wd - 1 and 1 <= Y < Hd - 1:
                    img[Y - 1:Y + 2, X - 1:X + 2] = col
    return img


def rot_y(deg):
    a = np.radians(deg)
    return np.array([[np.cos(a), 0, np.sin(a)], [0, 1, 0], [-np.sin(a), 0, np.cos(a)]])


def rot_x(deg):
    a = np.radians(deg)
    return np.array([[1, 0, 0], [0, np.cos(a), -np.sin(a)], [0, np.sin(a), np.cos(a)]])


def label(img: np.ndarray, text: str) -> Image.Image:
    from PIL import ImageDraw
    im = Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8))
    ImageDraw.Draw(im).text((6, 4), text, fill=(255, 255, 255))
    return im


def preview_piece(path: Path, out: Path, title: str) -> None:
    """Four views of one NIF in its joint frame, joint axes drawn at the origin (attach point)."""
    meshes = nif_meshes(path)
    ext = np.abs(np.vstack([m["pos"] for m in meshes])).max()
    views = [("front +Z", np.eye(3)), ("side +X", rot_y(-90)), ("top +Y", rot_x(90)), ("3/4", rot_x(20) @ rot_y(-35))]
    tiles = [label(render(meshes, v, axes_len=0.5 * ext), f"{title} - {n}") for n, v in views]
    sheet = Image.new("RGB", (sum(t.width for t in tiles), tiles[0].height))
    x = 0
    for t in tiles:
        sheet.paste(t, (x, 0))
        x += t.width
    sheet.save(out)


def preview_on_link(pieces: list, out: Path) -> None:
    """Joint-attached pieces placed on adult Link's bind pose (work/oot_skeleton.json world matrices), Link drawn in
    grey from the bridge NIF's source DAE. Checks scale, hand and foot placement in one picture."""
    link_dae = EXPORTED / "Player_Adult.Player_Adult" / "Player_Adult.dae"
    meshes = []
    if link_dae.exists():
        LX.DAE = link_dae
        geoms, _ = LX.read_dae()
        grey = np.full((2, 2, 4), 0.62, np.float32)
        for g in geoms.values():
            if any(k in g["material"] for k in ("Eye", "Eyelash", "Eyebrow", "Teeth", "Hairs", "Boots")):
                continue
            meshes.append(dict(pos=g["pos"], nrm=g["nrm"], uv=np.zeros((len(g["pos"]), 2)), idx=g["tris"], tex=grey,
                               mode="opaque", glow=False))
    for p in pieces:
        meshes += nif_meshes(p["path"], np.array(SKEL_BY[p["joint"]]["world"]))
    views = [("front", np.eye(3)), ("side", rot_y(-90)), ("3/4", rot_x(15) @ rot_y(-40))]
    tiles = [label(render(meshes, v, size=(460, 560)), f"{out.stem} - {n}") for n, v in views]
    sheet = Image.new("RGB", (sum(t.width for t in tiles), tiles[0].height))
    x = 0
    for t in tiles:
        sheet.paste(t, (x, 0))
        x += t.width
    sheet.save(out)


# ---------------------------------------------------------------- main

def main() -> None:
    if "--no-export" not in sys.argv:
        export_daes(force="--force" in sys.argv)
    MESH_DIR.mkdir(parents=True, exist_ok=True)
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
    models = {k: read_model(k) for k in MODELS}
    items: dict[str, list] = {}
    report: dict[str, dict] = {}
    placed = []

    for it in HAND_ITEMS:
        m = models[it["model"]]
        parts = hand_parts(m, it["parts"], it["origin"])
        path = MESH_DIR / f"{it['name']}.nif"
        shapes = write_nif(path, f"OoT_{it['name']}", parts, m, look="hard")
        chk = verify_nif(path, shapes)
        report[it["name"]] = {"nif": str(path.relative_to(ROOT)), "joint": it["joint"], "check": chk, "shapes": shapes}
        items[it["name"]] = [{"nif": MESH_PREFIX + path.name, "joint": it["joint"], "attach": it["attach"],
                              "origin_in_model_m": list(it["origin"]), "size_m": chk["size_m"], "notes": it["notes"]}]
        if it.get("local_rotate"):
            items[it["name"]][0]["local_rotate"] = it["local_rotate"]
        # 2026-11-26: a half turn about X (from a forward-kinematics reading of Wait_Hammer) made the hammer
        # upside down in game (user photo: head on the ground, pommel above the hands): the model frame is the joint
        # frame as the notes say, no "local_rotate"
        print(f"{path.name}: {chk['verts']} verts, {chk['tris']} tris, size {chk['size_m']} m, joint {it['joint']}")
        if it["name"] == "bomb":
            # OoT's bomb flashes red, faster and faster, as the fuse runs down: a self-lit red copy the bridge
            # swaps in on the flashes (item_models.inl)
            fpath = MESH_DIR / "bomb_flash.nif"
            fchk = verify_nif(fpath, write_nif(fpath, "OoT_bomb_flash", parts, m, emit=(1.0, 0.12, 0.04, 1.6), look="hard"))
            items["bomb"][0]["flash_nif"] = MESH_PREFIX + fpath.name
            print(f"{fpath.name}: {fchk['verts']} verts (red flash copy)")
        if it["attach"] == "joint":
            placed.append({"path": path, "joint": it["joint"], "name": it["name"]})

    for it in HEAD_ITEMS:
        m = models[it["model"]]
        path = MESH_DIR / f"{it['name']}.nif"
        shapes = write_nif(path, f"OoT_{it['name']}", head_parts(m, it["joint"]), m, look="hard")
        chk = verify_nif(path, shapes)
        report[it["name"]] = {"nif": str(path.relative_to(ROOT)), "joint": it["joint"], "check": chk, "shapes": shapes}
        items[it["name"]] = [{"nif": MESH_PREFIX + path.name, "joint": it["joint"], "attach": "joint",
                              "size_m": chk["size_m"], "notes": it["notes"]}]
        if it["name"].endswith("_adult"):
            placed.append({"path": path, "joint": it["joint"], "name": it["name"]})
        print(f"{path.name}: {chk['verts']} verts, {chk['tris']} tris, size {chk['size_m']} m, joint {it['joint']}")

    side_name = {"_L": "left", "_R": "right"}
    what = {"Leg_2": "shaft (shin)", "Ankle": "foot", "Toe": "toe"}
    for it in BOOT_ITEMS:
        m = models[it["model"]]
        split = boot_split(m)
        items[it["name"]] = []
        for joint, parts in split.items():
            if not parts:
                continue
            base, side = joint.rsplit("_", 1)
            fname = f"{it['name']}_{base.lower().replace('_2', '')}_{side.lower()}.nif"
            path = MESH_DIR / fname
            shapes = write_nif(path, f"OoT_{it['name']}_{joint}", parts, m, look="hard")
            chk = verify_nif(path, shapes)
            report[path.stem] = {"nif": str(path.relative_to(ROOT)), "joint": joint, "check": chk, "shapes": shapes}
            items[it["name"]].append({
                "nif": MESH_PREFIX + fname, "joint": joint, "attach": "joint", "size_m": chk["size_m"],
                "hide_link_materials": ["Mt_Boots", "Mt_Boots_Far", "Mt_Boots_Metal", "Mt_Boots_Far_AlphaMask"],
                "notes": BOOT_NOTES.format(label=it["label"], side=side_name["_" + side], what=what[base], joint=joint)})
            placed.append({"path": path, "joint": joint, "name": path.stem})
            print(f"{fname}: {chk['verts']} verts, {chk['tris']} tris, size {chk['size_m']} m, joint {joint}")

    JSON_OUT.parent.mkdir(parents=True, exist_ok=True)
    JSON_OUT.write_text(json.dumps({
        "about": "OoT tool models for the bridge (tools/export_item_nifs.py). Each piece: NIF under meshes\\, the OoT "
                 "joint of linkadult_oot.nif it attaches to, origin = attach point, axes = that joint's frame, "
                 "lengths in Skyrim units (metres x 70). attach 'joint': parent the NIF to the joint with an identity "
                 "local transform. attach 'lift': see notes (held overhead between both hands).",
        "units_per_metre": UNITS, "items": items}, indent=1))
    print("wrote", JSON_OUT)

    if "--no-preview" not in sys.argv:
        for name, r in report.items():
            preview_piece(ROOT / r["nif"], PREVIEW_DIR / f"{name}.png", f"{name} on {r['joint']}")
        preview_on_link([p for p in placed if p["name"] in ("hammer", "hookshot")]
                        + [p for p in placed if p["name"].startswith("ironboots")], PREVIEW_DIR / "on_link_a.png")
        preview_on_link([p for p in placed if p["name"] == "glasstruth_adult"], PREVIEW_DIR / "on_link_lens.png")
        preview_on_link([p for p in placed if p["name"] == "longshot"]
                        + [p for p in placed if p["name"].startswith("hoverboots")], PREVIEW_DIR / "on_link_b.png")
        print("previews in", PREVIEW_DIR)
    (PREVIEW_DIR / "report.json").write_text(json.dumps(report, indent=1))
    # drop DDS files of ours that this run no longer writes (other files in the folder, e.g. the menu icons, stay)
    written = {n for t in _TEX_CACHE.values() for n in (t["diffuse"], t["normal"], t.get("env_mask")) if n}
    for f in TEX_DIR.glob("*.dds"):
        if f.name.startswith(tuple(f"{k}_" for k in MODELS)) and f.name not in written and "chain" not in f.name:  # chain: export_hook_parts.py
            f.unlink()
            print("removed stale", f.name)


if __name__ == "__main__":
    main()
