"""The remake's enemies as Skyrim NIFs on their own skeletons, for Relics of Hyrule's enemies (user, 2026-11-29: "can
you replace the custom enemies in relics of hyrule with their oot counterpart from the remake? feel free to use the
oot animations if you can").

Same route as the Business Scrub (tools/export_scrub_nif.py) and Epona: the remake's model (romfs Model/<model>.bfres)
-> Collada through Switch Toolbox -> a skinned NIF where every bone node keeps its bind transform and name, so the
plugin (src/oot_enemies.inl) hangs it on the Skyrim actor, hides the actor's own geometry and poses the bones from the
enemy's own OoT clips (tools/bake_enemy_anims.py -> SKSE\\Plugins\\OoTBridgeEnemy_<key>.bin). Axes stay OoT's (Y up,
+Z forward), lengths Skyrim units (metres x 70): the remake's own size; the plugin turns and scales the root.

Variants (Fire / Ice / Thunder / Toxic Keese, White / Black Wolfos, Relics of Hyrule's coloured Tektites and
Skulltulas): the same model with recoloured colour maps (a copy of each DDS tinted toward the variant's colour, by
luminance) and, for the elemental ones, a self-lit glow, written as <key>_<variant>.nif.

    python -I tools/export_enemy_nifs.py [--no-export] [--only <key>[,<key>]]
out: mod/meshes/oot/enemies/<key>[_<variant>].nif (+ <key>.json: joints, shapes, bounds), mod/textures/oot/enemies/*.dds
Game-derived: stays local (the .gitignore whitelist leaves mod/meshes and mod/textures out).
"""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("itemnifs", ROOT / "tools" / "export_item_nifs.py")
E = importlib.util.module_from_spec(spec)
spec.loader.exec_module(E)
spec = importlib.util.spec_from_file_location("scrubnif", ROOT / "tools" / "export_scrub_nif.py")
SC = importlib.util.module_from_spec(spec)
spec.loader.exec_module(SC)  # read_dae_tolerant (meshes without UVs), skeleton()
spec = importlib.util.spec_from_file_location("nayruexp", ROOT / "tools" / "export_nayru_nif.py")
NY = importlib.util.module_from_spec(spec)
spec.loader.exec_module(NY)  # fix_effect_shader: nifly's SE effect shader blocks
LX = E.LX
pynifly, PynBufferTypes, TransformBuf = LX.pynifly, LX.PynBufferTypes, LX.TransformBuf

MESH_DIR = ROOT / "mod" / "meshes" / "oot" / "enemies"
TEX_DIR = ROOT / "mod" / "textures" / "oot" / "enemies"
TEX_PREFIX = "textures\\oot\\enemies\\"
MAX_BONES = 60
SF1_SKINNED, SF1_MODEL_SPACE_NORMALS, SF1_OWN_EMIT = 1 << 1, 1 << 12, 1 << 22
SF2_DOUBLE_SIDED, SF2_GLOW_MAP = 1 << 4, 1 << 6
SF1_SOFT_EFFECT, SF1_ZBUFFER_TEST = 1 << 30, 1 << 31
ALPHA_ADDITIVE_FX = 1 | (6 << 1) | (0 << 5)
ALPHA_BLEND_FX = 1 | (6 << 1) | (7 << 5)

# key -> the remake's model, its animation files (romfs Model/, first one that has a clip wins: the Gibdo has no clips of
# its own and moves like the ReDead, as in OoT; the Blue Tektite shares the Red's), variants (tint = colour the maps
# lean to, amount 0..1; glow = self-lit colour and strength)
ENEMIES = {
    "keese": dict(model="Enemy_Keese.Enemy_Keese", anims=["Enemy_Keese_Animation"],
                  variants={"fire": dict(tint=(1.0, 0.35, 0.08), amount=0.4, glow=(1.0, 0.35, 0.05, 0.25)),
                            "ice": dict(tint=(0.45, 0.75, 1.0), amount=0.4, glow=(0.4, 0.75, 1.0, 0.2)),
                            "thunder": dict(tint=(1.0, 0.9, 0.3), amount=0.4, glow=(1.0, 0.9, 0.35, 0.2)),
                            "toxic": dict(tint=(0.55, 0.9, 0.25), amount=0.4, glow=(0.45, 0.9, 0.2, 0.15))}),
    "likelike": dict(model="Enemy_LikeLike.Enemy_LikeLike", anims=["Enemy_LikeLike_Animation"]),
    "lizalfos": dict(model="Enemy_Lizalfos.Enemy_Lizalfos", anims=["Enemy_Lizalfos_Animation"]),
    "dinolfos": dict(model="Enemy_Dinolfos.Enemy_Dinolfos", anims=["Enemy_Dinolfos_Animation"]),
    "dodongo": dict(model="Enemy_Dodongo.Enemy_Dodongo", anims=["Enemy_Dodongo_Animation"]),
    # their scream's eye flare (user, 2026-11-30: "make sure to add lighting effects to the attack so it looks close to
    # oot"; the remake's Enm_ReDead_Attack_EyeLights / _EyeLensFlare: a light and a lens-flare streak from each eye):
    # "flare" = the eyes in the bind pose (metres: the ReDead's mask eye holes, the Gibdo's eye meshes), the colour
    "redead": dict(model="Enemy_ReDead.Enemy_ReDead", anims=["Enemy_ReDead_Animation"],
                   flare=dict(eyes=[(0.045, 2.07, 0.21), (-0.045, 2.07, 0.21)], colour=(1.0, 0.42, 0.3))),
    "gibdo": dict(model="Enemy_Gibdo.Enemy_Gibdo", anims=["Enemy_ReDead_Animation"],
                  flare=dict(eyes=[(0.049, 2.054, 0.155), (-0.049, 2.054, 0.155)], colour=(1.0, 0.42, 0.3))),
    "skulltula": dict(model="Enemy_Skulltula.Enemy_Skulltula", anims=["Enemy_Skulltula_Animation"],
                      variants={"white": dict(tint=(0.95, 0.95, 0.9), amount=0.6)}),
    "skulltula_gold": dict(model="Enemy_Skulltula_Gold.Enemy_Skulltula_Gold", anims=["Enemy_Skulltula_Gold_Animation"],
                           variants={"white": dict(tint=(1.0, 0.97, 0.85), amount=0.45)}),
    "stalfos": dict(model="Enemy_Stalfos.Enemy_Stalfos", anims=["Enemy_Stalfos_Animation"]),
    "stalchild": dict(model="Enemy_Stalchild.Enemy_Stalchild", anims=["Enemy_Stalchild_Animation"]),
    "wolfos": dict(model="Enemy_Wolfos.Enemy_Wolfos", anims=["Enemy_Wolfos_Animation"],
                   variants={"white": dict(tint=(0.92, 0.95, 1.0), amount=0.7),
                             "black": dict(tint=(0.16, 0.15, 0.18), amount=0.6)}),
    # OoT's Bubbles are flaming skulls - Red, Blue and Green flames (user, 2026-11-30: "make sure the bubbles have their
    # fire effect too"): each colour its own NIF with a crown of flame sprites round the skull (OoTFlame, turned to the
    # camera and flickered by the plugin, out while doused); the White Bubble has none
    "bubble": dict(model="Enemy_Bubble.Enemy_Bubble", anims=["Enemy_Bubble_Animation"],
                   variants={"red": dict(flame=(1.0, 0.38, 0.08)), "blue": dict(flame=(0.25, 0.55, 1.0)),
                             "green": dict(flame=(0.35, 1.0, 0.3))}),
    "moblin": dict(model="Enemy_Moblin.Enemy_Moblin", anims=["Enemy_Moblin_Animation"]),
    "armos": dict(model="Enemy_Amos.Enemy_Amos", anims=["Enemy_Amos_Animation"]),
    "tektite": dict(model="Enemy_Tektite_Red.Enemy_Tektite_Red", anims=["Enemy_Tektite_Red_Animation"],
                    variants={"black": dict(tint=(0.12, 0.12, 0.14), amount=0.85),
                              "green": dict(tint=(0.4, 0.9, 0.3), amount=0.6),
                              "purple": dict(tint=(0.7, 0.35, 1.0), amount=0.6),
                              "white": dict(tint=(1.0, 1.0, 1.0), amount=0.85),
                              "yellow": dict(tint=(1.0, 0.85, 0.2), amount=0.6),
                              "rare": dict(tint=(1.0, 0.6, 0.9), amount=0.5, glow=(1.0, 0.6, 0.9, 0.3))}),
    "tektite_blue": dict(model="Enemy_Tektite_Blue.Enemy_Tektite_Blue", anims=["Enemy_Tektite_Red_Animation"]),
    "ironknuckle": dict(model="Enemy_IronKnuckle_Silver.Enemy_IronKnuckle_Silver",
                        anims=["Enemy_Ironknuckle_Silver_Animation"]),
    # the Poes are ghosts: a soft purple glow, a little see-through (user, 2026-11-30: "the poe should have a purple glow
    # and be somewhat transparent"); the remake draws them with its own ghost shader, which this stands in for. The
    # user's remake screenshot (2026-11-30): a nearly solid pink-purple body inside a purple haze reaching well past it,
    # cyan eyes - so alpha 0.85 (was 0.6) and "haze": camera-facing additive glows round the body's middle (the plugin
    # turns OoTHaze to the camera); radius x the model's height, colour, brightness
    # its lantern (user, 2026-11-30: "it should have a lantern in its hand"): the remake's Enemy_PoeCantera (kantera,
    # lantern), its chain of joints hung under the hand joint; the plugin keeps it hanging down. colour: its light's
    # (the remake screenshot's pink-red glow; the glow map's own mask takes the lamp's albedo)
    "poe": dict(model="Enemy_Poe.Enemy_Poe", anims=["Enemy_Poe_Animation"],
                lantern=dict(model="Enemy_PoeCantera.Enemy_PoeCantera", hand="Weapon_R", colour=(1.0, 0.45, 0.6),
                             radius=2.2, strength=1.6),
                ghost=dict(alpha=0.85, glow=(0.78, 0.36, 1.0, 0.55),
                           haze=dict(colour=(0.6, 0.25, 1.0), inner=(0.45, 1.0), outer=(1.0, 0.85)))),
    # the Big Poe holds one too, at its hand's size (its arm and hand are ~1.9x the Poe's: 1.65 / 0.81 m, 0.155 / 0.088 m)
    "poe_big": dict(model="Enemy_Poe_Big.Enemy_Poe_Big", anims=["Enemy_Poe_Big_Animation"],
                    lantern=dict(model="Enemy_PoeCantera.Enemy_PoeCantera", hand="Weapon_R", colour=(1.0, 0.45, 0.6),
                                 radius=3.6, strength=1.8, scale=1.9),
                    ghost=dict(alpha=0.85, glow=(0.78, 0.36, 1.0, 0.55),
                               haze=dict(colour=(0.6, 0.25, 1.0), inner=(0.34, 1.0), outer=(0.72, 0.85)))),
    "gohma_larva": dict(model="Enemy_Gohma_Larva.Enemy_Gohma_Larva", anims=["Enemy_Gohma_Larva_Animation"]),
}


def anim_files(key: str) -> list[str]:
    return [f"{a}.anim.bfres" for a in ENEMIES[key]["anims"]]


def extract_anims(keys: list[str]) -> None:
    for k in keys:
        for f in anim_files(k):
            if E.decompress(E.ROMFS / "Model" / f"{f}.zs", E.EXTRACTED / "Model" / f):
                print("extracted", f)


def export_one(model: str, force: bool) -> str:
    """BfresExport.exe on one model, pulling in the textures it reports missing and exporting again. The exporter
    sometimes writes everything and then never exits (2026-11-26, and the Dodongo 2026-11-29): it is stopped once its
    DAE exists and its log has been still for 20 s (else after 10 min)."""
    import subprocess
    import time
    import re
    dae = E.dae_path(model)
    bfres = E.EXTRACTED / "Model" / f"{model}.bfres"
    if not force and dae.exists() and dae.stat().st_mtime >= bfres.stat().st_mtime and \
            any(dae.parent.glob("*_Alb*.png")):
        return f"{model}: up to date"
    exe = E.STB / "BfresExport.exe"
    logf = E.EXPORTED / f"enemy_export_{model}.log"
    for attempt in range(3):
        with open(logf, "w") as fh:
            p = subprocess.Popen([str(exe), str(E.EXTRACTED), str(E.EXPORTED), f"Model/{model}.bfres"], cwd=E.STB,
                                 stdout=fh, stderr=subprocess.STDOUT)
            t0, last, size = time.time(), time.time(), -1
            while p.poll() is None:
                time.sleep(1)
                s = logf.stat().st_size
                if s != size:
                    size, last = s, time.time()
                if (dae.exists() and time.time() - last > 20) or time.time() - t0 > 600:
                    p.kill()  # this exporter process only (its own PID)
                    p.wait()
                    break
        text = logf.read_text(errors="replace")
        missing = set(re.findall(r"missing texture (\S+)", text))
        if missing and E.extract_textures(missing) and attempt < 2:
            continue
        break
    return f"{model}: {'ok' if dae.exists() else 'NO DAE'} ({len(missing)} textures were missing)"


def export_daes(models: list[str], force: bool, jobs: int = 4) -> None:
    from concurrent.futures import ThreadPoolExecutor
    E.extract_models()
    if not (E.STB / "BfresExport.exe").exists():
        E.run_bfres2dae([])  # compiles it
    with ThreadPoolExecutor(jobs) as ex:
        for line in ex.map(lambda m: export_one(m, force), models):
            print(line)


_HAIR_DONE: set[str] = set()


def hair_colour(m: dict, mat: str, diffuse: str) -> None:
    """The remake's fur cards (Mt_Hair) carry only a white strand mask; their colour comes from the model's
    *_HairColor_*_Alb map in its shader. Without that shader the Wolfos came out snow white (render 2026-11-29), so
    the strands are tinted with the HairColor map's mean colour (alpha kept)."""
    if "Hair" not in mat or "Color" in mat or diffuse in _HAIR_DONE:
        return
    src = next(iter(Path(m["dir"]).glob("*_HairColor_*_Alb*.png")), None)
    if src is None:
        return
    _HAIR_DONE.add(diffuse)
    colour = np.asarray(Image.open(src).convert("RGB"), np.float32).reshape(-1, 3).mean(0) / 255
    im = np.asarray(Image.open(TEX_DIR / diffuse).convert("RGBA")).astype(np.float32) / 255
    lum = im[..., :3].mean(-1, keepdims=True)
    rgb = np.clip(lum / max(float(np.percentile(lum, 95)), 0.05), 0, 1.1) * colour
    E.save_dds(np.dstack([np.clip(rgb, 0, 1), im[..., 3]]), TEX_DIR / diffuse, alpha=True)
    print(f"  {mat}: strands tinted with {src.name} ({np.round(colour, 2).tolist()})")


# Glowing eyes (user, 2026-11-29: "make sure all the enemies that would have glowing eyes in oot have glowing eyes in
# skyrim"). Which parts glow is the remake's own data: materials with ns_enable_emission and an emission map
# (MatDump: _ec0 / _ec1 colour maps "*_Emc", _em0 masks "*_Emm"). Only eye materials are lit here (Keese, Lizalfos,
# Dinolfos, Dodongo, Gibdo, Skulltulas, Stalfos, Stalchild, Wolfos, Bubble, Moblin, Armos, Gohma larva, Poes,
# Tektites; the ReDead and Iron Knuckle have none). A colour map is the glow itself (the Stalfos' orange ember, the
# Bubble's blue, plus the shared Enemy_Eye_Light highlight); a mask takes its colour from a shader value the export
# can't read, so the eye's own albedo under it (or EYE_COLOUR where that is grey). Written as a Skyrim glow map
# (<key>_<mat>_g.dds; BSLightingShaderProperty Glow shader, SLSF2 glow map, own emit x GLOW_MULT).
EYE_COLOUR = {"keese": (1.0, 0.8, 0.3), "poe": (0.45, 0.95, 1.0), "poe_big": (0.45, 0.95, 1.0)}  # Poes: cyan (screenshot)
GLOW_MULT = 1.2
_EMIT: dict[str, dict] = {}


def emission_maps(model: str, d: Path) -> dict[str, list[str]]:
    """material -> its emission texture names (MatDump; it crashes on a few models: then by file name)."""
    if model in _EMIT:
        return _EMIT[model]
    import re
    import subprocess
    out: dict[str, list[str]] = {}
    try:
        txt = subprocess.run([str(E.STB / "MatDump.exe"), str(E.EXTRACTED), f"Model/{model}.bfres"], cwd=E.STB,
                             capture_output=True, text=True, timeout=120).stdout
    except Exception:
        txt = ""
    cur, on = None, {}
    for line in txt.splitlines():
        mm = re.match(r"== (\S+)", line)
        if mm:
            cur = mm.group(1)
            out[cur] = []
            continue
        t = re.match(r"\s+tex\[\d+\] (\S+)\s+sampler (_e\w*)", line)
        if cur and t:
            out[cur].append(t.group(1))
        if cur and "ns_enable_emission = True" in line:
            on[cur] = True
    out = {k: v for k, v in out.items() if on.get(k) and v}
    for p in d.glob("Mt_*_Em[cm]*.png"):  # what MatDump missed (crashed): a material's own Mt_<name>_..._Emc / _Emm
        mat = "Mt_" + p.stem.split("_")[1]
        if not any(mat == k for k in out):
            out.setdefault(mat, []).append(p.stem)
    _EMIT[model] = out
    return out


_GLOWS: dict[tuple[str, str], np.ndarray] = {}  # (key, material) -> its glow image (for eye_light)
# Parts besides the eyes that glow in the remake (user, 2026-11-30: "what about the visual effects of the other
# creatures?"): the same emission maps on these materials. Left out: the "Fake_Specular" / "Refract" maps (reflections,
# not light), the Iron Knuckle's axe and the Gohma larva's crystal (sphere environment maps), the Keese's body / wings
# (a whole-texture colour map: the Fire / Ice ... variants glow instead) and the Poes' (their ghost material).
BODY_GLOW = {
    "dodongo": {"Mt_Crystal", "Mt_Body", "Mt_Rock"},
    "armos": {"Mt_Body_Active"},
    "tektite": {"Mt_Crystal", "Mt_Lens"}, "tektite_blue": {"Mt_Crystal", "Mt_Lens"},
    "moblin": {"Mt_Lens"},
    "bubble": {"Mt_Body"},
    "wolfos": {"Mt_Weak"},
    "dinolfos": {"Mt_Armor", "Mt_Body", "Mt_Spike"},
    "gohma_larva": {"Mt_Body"},
    "poe": {"Mt_Light"}, "poe_big": {"Mt_Light"},  # their lantern's lamp
}
SOLID = {"Mt_Metal", "Mt_Light"}  # the Poe's lantern: a solid thing, not part of the ghost

# Skyrim's look for the creatures (user, 2026-11-30: "apply the fix the other chat did to links gear to make these
# creatures look they fit in skyrim a bit more"): export_item_nifs.py's look="hard" - specular and glossiness from the
# remake's own roughness map, Skyrim's environment-map shader with a vanilla cubemap through an env mask that is a
# Community Shaders complex material (R env, G glossiness scale, B metalness x the remake's Mtl), so armour, blades and
# the Gold Skulltula's shell shine and reflect in their own colour while rough hide and bone stay matte (their maps
# say so). Opaque and cut-out shapes only: the glowing eyes keep Skyrim's glow shader, the Poes' ghost stays blended.
ENEMY_CUBEMAP = "textures\cubemaps\ShinyDull_e.dds"
ENEMY_CUBEMAPS = {"ironknuckle": "textures\cubemaps\Ore_Steel_e.dds", "stalfos": "textures\cubemaps\Ore_Steel_e.dds",
                  "moblin": "textures\cubemaps\Ore_Steel_e.dds", "dinolfos": "textures\cubemaps\Ore_Steel_e.dds",
                  "lizalfos": "textures\cubemaps\Ore_Steel_e.dds", "skulltula_gold": "textures\cubemaps\ShinyGlass_e.dds",
                  "armos": "textures\cubemaps\ShinyDull_e.dds"}
SF1_ENV_MAP = 1 << 7


def eye_glow(key: str, m: dict, mat: str, diffuse: str, save: bool = True) -> str | None:
    if "eye" not in mat.lower() and mat not in BODY_GLOW.get(key, ()):
        return None
    d = Path(m["dir"])
    maps = emission_maps(ENEMIES[key]["model"], d).get(mat) or []
    if not maps:
        return None
    alb = np.asarray(Image.open(TEX_DIR / diffuse).convert("RGB")).astype(np.float32) / 255
    h, w = alb.shape[:2]
    if h * w < 64 * 64:  # a 1x1 flat eye colour: glow at the mask's size
        h = w = 256
        alb = np.broadcast_to(alb.reshape(-1, 3).mean(0), (h, w, 3)).copy()
    glow = np.zeros((h, w, 3), np.float32)

    def load(name):
        p = next(iter(sorted(d.glob(f"{name}*.png"))), None)
        if p is None:
            return None
        return np.asarray(Image.open(p).convert("RGBA").resize((w, h), Image.BILINEAR)).astype(np.float32) / 255

    for name in maps:
        if "Specular" in name or "Refract" in name:  # reflections, not light
            continue
        im = load(name)
        if im is None:
            continue
        if name.endswith("_Emm") or "_Emm" in name:
            mask = im[..., :3].mean(-1, keepdims=True)
            colour = alb
            sat = float(np.ptp(alb.reshape(-1, 3).mean(0)))
            lamp = ENEMIES[key].get("lantern") if mat in SOLID else None
            if lamp:  # the lantern's lamp: its light's colour
                colour = np.broadcast_to(np.array(lamp["colour"], np.float32), alb.shape)
            elif key in EYE_COLOUR or sat < 0.08:  # a grey eye texture: OoT's glow colour instead
                colour = np.broadcast_to(np.array(EYE_COLOUR.get(key, (1.0, 0.85, 0.4)), np.float32), alb.shape)
            glow += mask * colour
        else:
            glow += im[..., :3]
    glow = np.clip(glow, 0, 1)
    if glow.max() < 0.05:
        return None
    name = f"{key}_{mat.replace('Mt_', '').lower()}_g.dds"
    _GLOWS[(key, mat)] = glow
    if save:
        E.save_dds(np.dstack([glow, np.ones((h, w), np.float32)]), TEX_DIR / name, alpha=False)
    return name


def eye_light(key: str, m: dict, skel: list) -> None:
    """Where the glowing eyes are, for the plugin's light there (user, 2026-11-30: "all glowing eyes should be a light
    source"): the vertices of the eye materials whose glow map is lit (sampled at their UVs), their centre in the bind
    pose expressed in the frame of the joint most of them are skinned to (metres), and the glow's mean colour (brightest
    channel 1). One light for both eyes. out: mod/SKSE/Plugins/OoTBridgeEnemyEyes_<key>.json
    {"bone": joint, "offset": [x, y, z], "colour": [r, g, b], "eyes": n} - or the file removed when nothing glows."""
    world = {j["name"]: np.asarray(j["world"]) for j in skel}
    pts, cols, wts = [], [], {}
    for gid, g in m["geoms"].items():
        glow = _GLOWS.get((key, g["material"]))
        sk = m["skins"].get(gid)
        if glow is None or sk is None or not any(t in g["material"].lower() for t in ("eye", "lens")):
            continue  # the eyes only (a Dodongo's glowing crystals are not where its eyes are)
        h, w = glow.shape[:2]
        uv = np.asarray(g["uv"], np.float64)
        px = np.clip((uv[:, 0] % 1.0) * (w - 1), 0, w - 1).astype(int)
        py = np.clip((1.0 - (uv[:, 1] % 1.0)) * (h - 1), 0, h - 1).astype(int)  # the NIF's flipped v
        c = glow[py, px]
        lum = c.max(axis=1)
        if lum.max() < 0.05:
            continue
        sel = lum > 0.35 * lum.max()
        pts.append(np.asarray(g["pos"])[sel])
        cols.append(c[sel])
        W = E.weights(sk, len(g["pos"]))[sel].sum(axis=0)
        for b, name in enumerate(sk["names"]):
            wts[name] = wts.get(name, 0.0) + float(W[b])
    dst = ROOT / "mod" / "SKSE" / "Plugins" / f"OoTBridgeEnemyEyes_{key}.json"
    extra = [x for x in (lantern_light(key, m, skel),) if x]
    if not pts or not wts:
        if extra:
            dst.write_text(json.dumps({"bone": "", "offset": [0, 0, 0], "colour": [0, 0, 0], "eyes": 0, "extra": extra}))
        else:
            dst.unlink(missing_ok=True)
        print(f"  {key}: no glowing eyes")
        return
    p = np.vstack(pts).mean(axis=0)
    col = np.vstack(cols).mean(axis=0)
    col = col / max(float(col.max()), 1e-3)
    bone = max(wts, key=wts.get)
    names = [j["name"] for j in skel]
    while "eye" in bone.lower() and skel[names.index(bone)]["parent"] >= 0:  # not on an eyeball: on what holds it
        bone = names[skel[names.index(bone)]["parent"]]
    inv = np.linalg.inv(world[bone])
    loc = inv[:3, :3] @ p + inv[:3, 3]
    dst.write_text(json.dumps({"bone": bone, "offset": [round(float(x), 4) for x in loc],
                               "colour": [round(float(x), 3) for x in col], "eyes": int(sum(len(x) for x in pts)),
                               "extra": extra}))
    print(f"  {key}: eye light on {bone} {np.round(loc, 3).tolist()} colour {np.round(col, 2).tolist()} -> {dst.name}")


PILE_KEYS = {"stalchild", "stalfos"}  # OoTBridgeEnemies.json die_opts "pile": they fall apart into a heap of bones


def pile_axes(key: str, m: dict, skel: list) -> None:
    """Each bone piece's long axis, centre and half length in its joint's bind frame (metres): the vertices skinned
    mostly to that joint, principal axis by PCA. The plugin lays every piece of the heap with that axis flat and its
    centre on its spot (a random flat turn stood the Stalfos' sword on end, half in the ground: render 2026-11-29).
    out: mod/SKSE/Plugins/OoTBridgeEnemyAxes_<key>.json {joint: [ax, ay, az, cx, cy, cz, half]}"""
    world = {j["name"]: np.asarray(j["world"]) for j in skel}
    pts: dict[str, list] = {}
    for gid, g in m["geoms"].items():
        sk = m["skins"].get(gid)
        if sk is None:
            continue
        W = E.weights(sk, len(g["pos"]))
        best = W.argmax(axis=1)
        for b, name in enumerate(sk["names"]):
            sel = g["pos"][best == b]
            if len(sel):
                pts.setdefault(name, []).append(sel)
    out = {}
    for name, chunks in pts.items():
        if name not in world:
            continue
        v = np.vstack(chunks)
        inv = np.linalg.inv(world[name])
        loc = v @ inv[:3, :3].T + inv[:3, 3]
        c = loc.mean(0)
        if len(loc) >= 3:
            _, _, vt = np.linalg.svd(loc - c, full_matrices=False)
            ax = vt[0]
        else:
            ax = np.array([1.0, 0.0, 0.0])
        half = float(np.abs((loc - c) @ ax).max())
        out[name] = [round(float(x), 5) for x in (*ax, *c, half)]
    dst = ROOT / "mod" / "SKSE" / "Plugins" / f"OoTBridgeEnemyAxes_{key}.json"
    dst.write_text(json.dumps(out))
    print(f"  {key}: bone-pile axes for {len(out)} joints -> {dst.name}")


def haze_texture() -> str:
    """A soft round glow with wisps: white, the alpha a radial falloff broken up by smooth noise (the plugin's and the
    shader's colour tints it). Generated, not the remake's."""
    name = "ghost_haze_d.dds"
    dst = TEX_DIR / name
    if dst.exists():
        return name
    n = 256
    y, x = np.mgrid[0:n, 0:n] / (n - 1) * 2 - 1
    r = np.sqrt(x * x + y * y)
    rng = np.random.default_rng(7)
    noise = np.zeros((n, n))
    for octave, amp in ((8, 0.5), (16, 0.3), (32, 0.2)):
        g = rng.random((octave, octave))
        noise += amp * np.asarray(Image.fromarray((g * 255).astype(np.uint8)).resize((n, n), Image.BICUBIC)) / 255
    fall = np.clip(1 - r, 0, 1) ** 1.8
    a = np.clip(fall * (0.65 + 0.7 * noise), 0, 1)
    a[r >= 1] = 0
    E.save_dds(np.dstack([np.ones((n, n)), np.ones((n, n)), np.ones((n, n)), a]), dst, alpha=True)
    return name


def add_haze(nif, key: str, m: dict, skel: list, haze: dict) -> None:
    """The ghost's haze: two camera-facing planes (unlit effect shaders, soft against what is behind) on node
    OoTHaze, under the joint nearest the body's middle (it follows the body's sway); the plugin turns OoTHaze to the
    camera and hides it when the Poe dies. The outer one tints what is behind toward the haze colour (alpha blend, its
    opacity the second number: the screenshot's purple veil over the sky), the inner one adds light round the body."""
    pts = np.vstack([g["pos"] for gid, g in m["geoms"].items() if not str(gid).startswith("lantern_")])  # the body
    centre = np.median(pts, axis=0)
    height = float(pts[:, 1].max() - pts[:, 1].min())
    body = [j for j in skel if not j["name"].startswith("Ph_")] or skel  # a body joint, not a cloth-physics one
    j = min(body, key=lambda j: np.linalg.norm(np.asarray(j["world"])[:3, 3] - centre))
    at = np.eye(4)
    at[:3, 3] = (np.linalg.inv(np.asarray(j["world"])) @ np.r_[centre, 1.0])[:3]
    at[:3, :3] = np.linalg.inv(np.asarray(j["world"])[:3, :3])  # level in the model's frame (the plugin turns it)
    node = nif.add_node("OoTHaze", LX.xform_buf(at), j["name"])
    tex = haze_texture()
    for name, (rad, bright), soft in (("Ghost_HazeOut", haze["outer"], 25.0), ("Ghost_HazeIn", haze["inner"], 10.0)):
        r = rad * height * E.UNITS
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sp = nif.createShapeFromData(f"{key}_{name}", [(-r, -r, 0), (r, -r, 0), (r, r, 0), (-r, r, 0)], [(0, 1, 2), (0, 2, 3)],
                                     [(0, 1), (1, 1), (1, 0), (0, 0)], [(0, 0, 1)] * 4, props=props, parent=node)
        q = sp.shader.properties
        q.bufType = PynBufferTypes.BSEffectShaderPropertyBufType
        q.extraDataCount = 0
        q.controllerID = 0xFFFFFFFF
        q.Shader_Type = 0
        q.Shader_Flags_1 = SF1_ZBUFFER_TEST | SF1_SOFT_EFFECT
        q.Shader_Flags_2 = SF2_DOUBLE_SIDED  # no z-buffer write
        q.UV_Offset_U, q.UV_Offset_V, q.UV_Scale_U, q.UV_Scale_V = 0.0, 0.0, 1.0, 1.0
        q.textureClampMode = 0
        outer = name == "Ghost_HazeOut"
        for i, c in enumerate((*haze["colour"], bright if outer else 1.0)):
            q.baseColor[i] = c
        q.baseColorScale = 1.0 if outer else bright
        q.falloffStartAngle, q.falloffStopAngle, q.falloffStartOpacity, q.falloffStopOpacity = 1.0, 0.0, 1.0, 1.0
        q.softFalloffDepth = soft
        q.LightingInfluence = 0
        q.EnvMapMinLOD = 0
        sp.shader.name = sp.name
        sp.set_texture("Diffuse", TEX_PREFIX + tex)
        sp.save_shader_attributes()
        sp.has_alpha_property = True
        sp.alpha_property.properties.flags = ALPHA_BLEND_FX if outer else ALPHA_ADDITIVE_FX
        sp.alpha_property.properties.threshold = 0
        sp.save_alpha_property()
    print(f"  {key}: haze on {j['name']}, radius {haze['outer'][0] * height:.2f} m")


def attach_lantern(key: str, m: dict, skel: list) -> None:
    """The Poe's lantern merged into its model: the lantern's joints (Cantera_1..4, below its Root / Skl_Root) under the
    hand joint, its meshes skinned to them, in the Poe's bind space; its textures copied beside the Poe's (the material
    reader looks there) and its lamp's emission map added to the Poe's."""
    import shutil
    spec = ENEMIES[key]["lantern"]
    model = spec["model"]
    E.MODELS["_lantern"] = model
    E.extract_models()
    if not E.dae_path(model).exists():
        print(" ", export_one(model, False))
    orig = LX.read_dae
    LX.read_dae = SC.read_dae_tolerant
    try:
        lm = E.read_model("_lantern")
    finally:
        LX.read_dae = orig
    lskel = SC.skeleton(lm)
    names = [j["name"] for j in skel]
    hand = names.index(spec["hand"])
    H = np.asarray(skel[hand]["world"])
    k = float(spec.get("scale", 1.0))  # the lantern's size (the Big Poe's is bigger)

    def scaled(mtx):
        mtx = np.array(mtx, float)
        mtx[:3, 3] *= k
        return mtx
    keep = [j for j in lskel if j["name"] not in ("Root", "Skl_Root")]
    lnames = [j["name"] for j in lskel]
    for j in keep:
        parent = lnames[j["parent"]] if j["parent"] >= 0 else None
        pidx = hand if parent in (None, "Root", "Skl_Root") else names.index(parent)
        local = scaled(j["local"] if parent not in (None, "Root", "Skl_Root") else j["world"])
        skel.append({"name": j["name"], "parent": pidx, "local": local, "world": H @ scaled(j["world"])})
        names.append(j["name"])
    R = H[:3, :3]
    for gid, g in lm["geoms"].items():
        g = dict(g)
        pos = np.asarray(g["pos"], float)
        g["pos"] = (pos * k) @ R.T + H[:3, 3]
        g["nrm"] = np.asarray(g["nrm"], float) @ R.T
        m["geoms"][f"lantern_{gid}"] = g
        if gid in lm["skins"]:
            m["skins"][f"lantern_{gid}"] = lm["skins"][gid]
    m["mats"].update(lm["mats"])
    for f in Path(lm["dir"]).glob("*.png"):
        dst = Path(m["dir"]) / f.name
        if not dst.exists():
            shutil.copy2(f, dst)
    emit = emission_maps(ENEMIES[key]["model"], Path(m["dir"]))
    emit.update(emission_maps(model, Path(lm["dir"])))
    print(f"  {key}: lantern ({len(lm['geoms'])} meshes, joints {[j['name'] for j in keep]}) on {spec['hand']}")


def lantern_light(key: str, m: dict, skel: list) -> dict | None:
    """The lantern's light: the lit vertices of its lamp, their centre in the lamp joint's frame."""
    spec = ENEMIES[key].get("lantern")
    if not spec:
        return None
    world = {j["name"]: np.asarray(j["world"]) for j in skel}
    for gid, g in m["geoms"].items():
        if not gid.startswith("lantern_") or g["material"] != "Mt_Light":
            continue
        sk = m["skins"].get(gid)
        p = np.asarray(g["pos"]).mean(axis=0)
        W = E.weights(sk, len(g["pos"])).sum(axis=0)
        bone = sk["names"][int(W.argmax())]
        inv = np.linalg.inv(world[bone])
        loc = inv[:3, :3] @ p + inv[:3, 3]
        return {"bone": bone, "offset": [round(float(x), 4) for x in loc], "colour": list(spec["colour"]),
                "radius": spec.get("radius", 2.0), "strength": spec.get("strength", 1.5)}
    return None


def flare_textures() -> tuple[str, str]:
    """A soft round glow and a thin horizontal streak (generated: white, alpha shaped; the shader's colour tints)."""
    n = 256
    y, x = np.mgrid[0:n, 0:n] / (n - 1) * 2 - 1
    out = []
    for name, a in (("flare_glow_d.dds", np.clip(1 - np.sqrt(x * x + y * y), 0, 1) ** 2.2),
                    ("flare_streak_d.dds", np.exp(-(y / 0.05) ** 2) * np.clip(1 - np.abs(x), 0, 1) ** 1.5
                     + 0.6 * np.clip(1 - np.sqrt(x * x + (y * 3) ** 2), 0, 1) ** 3)):
        dst = TEX_DIR / name
        if not dst.exists():
            a = np.clip(a, 0, 1)
            E.save_dds(np.dstack([np.ones((n, n)), np.ones((n, n)), np.ones((n, n)), a]), dst, alpha=True)
        out.append(name)
    return out[0], out[1]


def add_flare(nif, key: str, skel: list, spec: dict) -> None:
    """The scream's eye flare: node OoTFlare under the head between the eyes (level in the model's frame), a glow disc
    and one streak per eye, all additive, a little toward the camera so the face doesn't hide them. Hidden by the
    plugin until the shout; it turns the node to the camera, swells and fades it, and lights a point light there."""
    eyes = np.asarray(spec["eyes"], float)
    centre = eyes.mean(axis=0)
    head = next(j for j in skel if j["name"] == "Head")
    Hw = np.asarray(head["world"])
    at = np.eye(4)
    at[:3, :3] = np.linalg.inv(Hw[:3, :3])
    at[:3, 3] = (np.linalg.inv(Hw) @ np.r_[centre, 1.0])[:3]
    node = nif.add_node("OoTFlare", LX.xform_buf(at), "Head")
    glow, streak = flare_textures()
    U, toward = E.UNITS, 0.1 * E.UNITS
    planes = [("Flare_Glow", glow, 0.0, 0.2, 0.2, 1.4)]
    for i, e in enumerate(eyes):
        planes.append((f"Flare_Streak{i}", streak, float(e[0] - centre[0]), 0.55, 0.05, 2.0))
    for name, tex, dx, w, h, bright in planes:
        x0, x1, hw, hh = (dx - w) * U, (dx + w) * U, h * U, h * U
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sp = nif.createShapeFromData(f"{key}_{name}", [(x0, -hh, toward), (x1, -hh, toward), (x1, hh, toward), (x0, hh, toward)],
                                     [(0, 1, 2), (0, 2, 3)], [(0, 1), (1, 1), (1, 0), (0, 0)], [(0, 0, 1)] * 4,
                                     props=props, parent=node)
        q = sp.shader.properties
        q.bufType = PynBufferTypes.BSEffectShaderPropertyBufType
        q.extraDataCount = 0
        q.controllerID = 0xFFFFFFFF
        q.Shader_Type = 0
        q.Shader_Flags_1 = SF1_ZBUFFER_TEST
        q.Shader_Flags_2 = SF2_DOUBLE_SIDED
        q.UV_Offset_U, q.UV_Offset_V, q.UV_Scale_U, q.UV_Scale_V = 0.0, 0.0, 1.0, 1.0
        q.textureClampMode = 0
        for i, c in enumerate((*spec["colour"], 1.0)):
            q.baseColor[i] = c
        q.baseColorScale = bright
        q.falloffStartAngle, q.falloffStopAngle, q.falloffStartOpacity, q.falloffStopOpacity = 1.0, 0.0, 1.0, 1.0
        q.softFalloffDepth = 0.0
        q.LightingInfluence = 0
        q.EnvMapMinLOD = 0
        sp.shader.name = sp.name
        sp.set_texture("Diffuse", TEX_PREFIX + tex)
        sp.save_shader_attributes()
        sp.has_alpha_property = True
        sp.alpha_property.properties.flags = ALPHA_ADDITIVE_FX
        sp.alpha_property.properties.threshold = 0
        sp.save_alpha_property()
    print(f"  {key}: scream flare on Head ({len(eyes)} eyes)")


def flame_texture() -> str:
    """A flame: tongues rising from a round base, ragged by stretched noise; white, the shader's colour tints it."""
    name = "flame_tongues_d.dds"
    dst = TEX_DIR / name
    if dst.exists():
        return name
    n = 256
    v, u = np.mgrid[0:n, 0:n] / (n - 1)  # v: 0 top .. 1 bottom
    x = u * 2 - 1
    h = 1.0 - v  # 0 bottom .. 1 top
    rng = np.random.default_rng(11)
    noise = np.zeros((n, n))
    for ox, oy, amp in ((5, 3, 0.5), (10, 6, 0.3), (20, 12, 0.2)):
        g = rng.random((oy, ox))
        noise += amp * np.asarray(Image.fromarray((g * 255).astype(np.uint8)).resize((n, n), Image.BICUBIC)) / 255
    # tongues: the edge pushed in and out by the noise, more so higher up; ragged tips; a hotter core low down
    width = 0.62 * np.clip(1 - h, 0, 1) ** 0.55 * np.clip(h * 5, 0, 1) ** 0.4 + 0.02
    wob = x + (noise - 0.5) * 0.5 * h
    body = np.clip(1 - np.abs(wob) / np.maximum(width * (0.75 + 0.6 * noise), 1e-3), 0, 1) ** 0.8
    top = np.clip((noise * 1.25 + 0.55 - h * 1.15) * 2.0, 0, 1)
    a = np.clip(body * top * 1.3, 0, 1)
    core = np.clip(1 - np.abs(x) / np.maximum(width * 0.45, 1e-3), 0, 1) * np.clip(1 - h * 1.6, 0, 1)
    rgb = np.clip(0.55 + 0.45 * core, 0, 1)
    E.save_dds(np.dstack([rgb, rgb, rgb, a]), dst, alpha=True)
    return name


FIRE_TEX = "Fire_DekuStick_Loop_01_Fia"  # the remake's looping flame: 12 frames, R heat, G the flame's cooler body
FIRE_FRAMES, FIRE_CELL = 12, (128, 256)
# the Bubble's flame colours: white-hot core -> its colour -> its dark edge (by heat)
FIRE_RAMPS = {"red": ((1.0, 0.96, 0.7), (1.0, 0.5, 0.1), (0.75, 0.12, 0.03)),
              "blue": ((0.9, 0.97, 1.0), (0.3, 0.62, 1.0), (0.08, 0.2, 0.75)),
              "green": ((0.92, 1.0, 0.85), (0.4, 1.0, 0.3), (0.08, 0.5, 0.1))}
# the sprites of its fire aura (user's reference, 2026-11-30: the Red Bubble inside a fireball, flames rising high above
# it, licking in front, its face showing): name, base point (x, y m from the skull's middle, y up), width, height,
# toward the camera (m), brightness, phase (of the 12-frame loop)
FIRE_SPRITES = (  # (user, 2026-11-30: "still not completely covering them" - the jaw and wings were out: the Bubble
                  # spans 1.1 m across its wings, its jaw ~0.4 m under the skull's middle; then "the flames make it
                  # hard to see the bubble": dimmer, the front ones faint)
                ("Puff0", 0.0, -0.52, 1.0, 1.45, -0.16, 0.85, 0.0),    # behind it all
                ("Puff1", -0.36, -0.42, 0.6, 1.0, -0.12, 0.75, 0.35),  # behind the wings
                ("Puff2", 0.36, -0.42, 0.6, 1.0, -0.12, 0.75, 0.7),
                ("Puff3", 0.0, 0.05, 0.55, 0.85, -0.08, 0.8, 0.18),    # rising off the top
                ("Puff4", 0.0, -0.52, 0.6, 0.7, 0.2, 0.16, 0.52),      # in front, faint: over the jaw and the wings
                ("Puff5", -0.32, -0.42, 0.45, 0.7, 0.18, 0.18, 0.85),  # (the Bubble shows through)
                ("Puff6", 0.32, -0.42, 0.45, 0.7, 0.18, 0.18, 0.6))


def fire_atlas(variant: str) -> str:
    """The remake's looping flame coloured for this Bubble, its 12 frames in a 4 x 3 atlas (white, additive)."""
    name = f"bubble_fire_{variant}_d.dds"
    dst = TEX_DIR / name
    src = ROOT / "work" / "bubblefx" / "png"
    cw, ch = FIRE_CELL
    atlas = np.zeros((3 * ch, 4 * cw, 4), np.float32)
    core, mid, edge = (np.array(c, np.float32) for c in FIRE_RAMPS[variant])
    for f in range(FIRE_FRAMES):
        im = np.asarray(Image.open(src / f"{FIRE_TEX}_Slice_{f}_.png").convert("RGBA").resize((cw, ch), Image.LANCZOS),
                        np.float32) / 255
        heat, body = im[..., 0], im[..., 1]
        xx = np.linspace(-1, 1, cw)[None, :]
        yy = np.linspace(0, 1, ch)[:, None]
        edge_fade = np.clip((1 - np.abs(xx)) / 0.18, 0, 1) * np.clip(yy / 0.08, 0, 1)  # the remake's frames run off
        heat, body = heat * edge_fade, body * edge_fade                              # their sides and top
        h = np.clip(heat, 0, 1)[..., None]
        col = np.where(h > 0.6, mid + (core - mid) * ((h - 0.6) / 0.4) ** 2, edge + (mid - edge) * (h / 0.6))  # white only at the hottest
        a = np.clip(heat * 0.9 + body * 0.22, 0, 1)
        r, c = divmod(f, 4)
        atlas[r * ch:(r + 1) * ch, c * cw:(c + 1) * cw] = np.dstack([col, a])
    E.save_dds(atlas, dst, alpha=True)
    return name


def add_flame(nif, key: str, skel: list, colour, variant: str = "red") -> None:
    """The Bubble's fire aura as the remake / the reference shows it: node OoTFlame under Head at the skull (turned to
    the camera by the plugin), flame sprites Puff0.. (FIRE_SPRITES) each with the 12 frames of the remake's looping flame
    as child quads Puff<i>_<f> (the plugin shows one frame per sprite, each at its own phase): behind and round the
    whole Bubble reaching well above it, fainter ones in front over its jaw, wings and face."""
    head = next(j for j in skel if j["name"] == "Head")
    Hw = np.asarray(head["world"])
    centre = np.array([0.0, 0.4, 0.07])
    at = np.eye(4)
    at[:3, :3] = np.linalg.inv(Hw[:3, :3])
    at[:3, 3] = (np.linalg.inv(Hw) @ np.r_[centre, 1.0])[:3]
    node = nif.add_node("OoTFlame", LX.xform_buf(at), "Head")
    tex = fire_atlas(variant)
    U = E.UNITS
    e = 0.5 / 512.0
    for name, bx, by, w, h, toward, bright, phase in FIRE_SPRITES:
        sn = nif.add_node(name, LX.xform_buf(np.eye(4)), "OoTFlame")
        x0, x1, y0, y1, z = (bx - w / 2) * U, (bx + w / 2) * U, by * U, (by + h) * U, toward * U
        for f in range(FIRE_FRAMES):
            r, c = divmod(f, 4)
            u0, u1 = c / 4 + e, (c + 1) / 4 - e
            v0, v1 = r / 3 + e, (r + 1) / 3 - e  # v0 the frame's top
            props = pynifly.NiShapeBuf()
            props.bufType = PynBufferTypes.BSTriShapeBufType
            sp = nif.createShapeFromData(f"{name}_{f:02d}", [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)],
                                         [(0, 1, 2), (0, 2, 3)], [(u0, v1), (u1, v1), (u1, v0), (u0, v0)],
                                         [(0, 0, 1)] * 4, props=props, parent=sn)
            q = sp.shader.properties
            q.bufType = PynBufferTypes.BSEffectShaderPropertyBufType
            q.extraDataCount = 0
            q.controllerID = 0xFFFFFFFF
            q.Shader_Type = 0
            q.Shader_Flags_1 = SF1_ZBUFFER_TEST | SF1_SOFT_EFFECT
            q.Shader_Flags_2 = SF2_DOUBLE_SIDED
            q.UV_Offset_U, q.UV_Offset_V, q.UV_Scale_U, q.UV_Scale_V = 0.0, 0.0, 1.0, 1.0
            q.textureClampMode = 0
            for i in range(3):
                q.baseColor[i] = 1.0
            q.baseColor[3] = 1.0
            q.baseColorScale = bright
            q.falloffStartAngle, q.falloffStopAngle, q.falloffStartOpacity, q.falloffStopOpacity = 1.0, 0.0, 1.0, 1.0
            q.softFalloffDepth = 6.0
            q.LightingInfluence = 0
            q.EnvMapMinLOD = 0
            sp.shader.name = sp.name
            sp.set_texture("Diffuse", TEX_PREFIX + tex)
            sp.save_shader_attributes()
            sp.has_alpha_property = True
            sp.alpha_property.properties.flags = ALPHA_ADDITIVE_FX
            sp.alpha_property.properties.threshold = 0
            sp.save_alpha_property()
    print(f"  {key}: fire aura ({variant}, {len(FIRE_SPRITES)} sprites x {FIRE_FRAMES} frames of {FIRE_TEX})")


def tinted(src: Path, dst: Path, tint, amount: float) -> None:
    """A copy of a colour DDS leaning toward `tint` by luminance (keeps the shading and the alpha)."""
    im = np.asarray(Image.open(src).convert("RGBA")).astype(np.float32) / 255
    rgb, a = im[..., :3], im[..., 3:]
    lum = (rgb * np.array([0.299, 0.587, 0.114], np.float32)).sum(-1, keepdims=True)
    target = np.clip(lum / max(float(lum.mean()), 0.05) * 0.5, 0, 1.4) * np.array(tint, np.float32)
    out = np.clip(rgb * (1 - amount) + target * amount, 0, 1)
    E.save_dds(np.dstack([out, a[..., 0]]), dst, alpha=bool((a < 0.99).any()))


def write(key: str, m: dict, skel: list, out: Path, variant: str | None, var: dict | None) -> list:
    names = [j["name"] for j in skel]
    index = {n: i for i, n in enumerate(names)}
    _, cloth, feather = E.templates()
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(out), root_name=f"OoTEnemy_{key}")
    for j in skel:
        nif.add_node(j["name"], LX.xform_buf(j["local"]), names[j["parent"]] if j["parent"] >= 0 else None)
    report = []
    for gid, g in m["geoms"].items():
        sk = m["skins"].get(gid)
        if sk is None:
            print("  skip (not skinned)", g["name"])
            continue
        mat = g["material"]
        if not m["mats"].get(mat):
            print("  skip (no textures)", g["name"], mat)
            continue
        ghost = ENEMIES[key].get("ghost") if mat not in SOLID else None
        try:
            mode = E.material_mode(mat, m)
            hard = mode in ("opaque", "cutout") and not (ghost and mat not in SOLID)
            tex = E.material_textures(m, mat, mode, "hard" if hard else "cloth")
            if ghost:
                mode = "blend"  # see-through (the texture's own cut-outs keep their alpha)
        except SystemExit as e:
            print("  skip", g["name"], e)
            continue
        diffuse = tex["diffuse"]
        hair_colour(m, mat, diffuse)
        glowmap = eye_glow(key, m, mat, diffuse)
        if var and var.get("tint"):
            vd = diffuse.replace("_d.dds", f"_{variant}_d.dds")
            tinted(TEX_DIR / diffuse, TEX_DIR / vd, var["tint"], var.get("amount", 0.5))
            diffuse = vd
        W = E.weights(sk, len(g["pos"]))
        order = np.argsort(-W, axis=1)
        keep = np.zeros_like(W, bool)
        np.put_along_axis(keep, order[:, :4], True, axis=1)
        W = np.where(keep, W, 0.0)
        W /= np.maximum(W.sum(axis=1, keepdims=True), 1e-9)
        for b in sk["names"]:
            if b not in index:
                raise SystemExit(f"{key}/{g['name']}: skin bone {b} not in the skeleton")
        groups = LX.split_by_bones(g["tris"], W, MAX_BONES)
        for gi, tri_ids in enumerate(groups):
            tris_all = g["tris"][tri_ids]
            vids = np.unique(tris_all)
            remap = np.full(len(g["pos"]), -1, np.int64)
            remap[vids] = np.arange(len(vids))
            tris = remap[tris_all]
            Wg = W[vids]
            used = [b for b in range(len(sk["names"])) if (Wg[:, b] > 0).any()]
            shape_name = f"{key}_{g['part']}" + (f"_{gi}" if len(groups) > 1 else "")
            props = pynifly.NiShapeBuf()
            props.bufType = PynBufferTypes.BSTriShapeBufType
            sh = nif.createShapeFromData(shape_name, [tuple(v) for v in (g["pos"][vids] * E.UNITS).tolist()],
                                         [tuple(int(x) for x in t) for t in tris.tolist()],
                                         [(float(u), 1.0 - float(v)) for u, v in g["uv"][vids]],
                                         [tuple(n) for n in g["nrm"][vids].tolist()], props=props)
            sh.skin()
            sh.set_global_to_skin(TransformBuf())
            for b in used:
                jn = sk["names"][b]
                jp = skel[index[jn]]["parent"]
                sh.add_bone(jn, LX.xform_buf(skel[index[jn]]["local"]), names[jp] if jp >= 0 else None)
            for b in used:
                jn = sk["names"][b]
                sh.set_skin_to_bone_xform(jn, LX.xform_buf(np.linalg.inv(skel[index[jn]]["world"])))
                sh.setShapeWeights(jn, [(vi, float(Wg[vi, b])) for vi in np.nonzero(Wg[:, b])[0]])
            sh.set_partitions([pynifly.SkyPartition(part_id=32, flags=0, namedict=nif.dict)], [0] * len(tris))
            for f, _ in type(cloth.shader.properties)._fields_:
                setattr(sh.shader.properties, f, getattr(cloth.shader.properties, f))
            q = sh.shader.properties
            q.Shader_Flags_1 = (q.Shader_Flags_1 | SF1_SKINNED) & ~(SF1_MODEL_SPACE_NORMALS | SF1_OWN_EMIT)
            glow = (var or {}).get("glow") or (ghost or {}).get("glow")
            if mode == "glow":
                glow = (1.0, 1.0, 1.0, 1.0)
            for k in range(3):
                q.Emissive_Color[k] = glow[k] if glow else 0.0
            q.Emissive_Mult = glow[3] if glow else 0.0
            if glow:
                q.Shader_Flags_1 |= SF1_OWN_EMIT
            q.Glossiness = 30.0 if tex.get("metal", 0.0) > 0.3 else 15.0
            env = hard and not glowmap and "env_mask" in tex  # Skyrim's shiny-object recipe (see ENEMY_CUBEMAP)
            if env:
                q.Shader_Type = 1  # environment map
                q.Shader_Flags_1 |= SF1_ENV_MAP | E.SF1_SPECULAR
                q.Glossiness = tex["gloss"]
                q.Spec_Str = 1.0
                q.Env_Map_Scale = 1.0
            if mode in ("cutout", "blend", "glow"):
                q.Shader_Flags_2 |= SF2_DOUBLE_SIDED
            if ghost:
                q.Alpha = ghost["alpha"]
            if glowmap:  # the remake's glowing eyes: Skyrim's glow shader, lit where the glow map is
                q.Shader_Type = 2  # Glow_Shader
                q.Shader_Flags_2 |= SF2_GLOW_MAP
                q.Shader_Flags_1 |= SF1_OWN_EMIT
                for k in range(3):
                    q.Emissive_Color[k] = 1.0
                q.Emissive_Mult = GLOW_MULT
            sh.shader.name = shape_name
            sh.save_shader_attributes()
            sh.set_texture("Diffuse", TEX_PREFIX + diffuse)
            sh.set_texture("Normal", TEX_PREFIX + tex["normal"])
            if glowmap:
                sh.set_texture("Glow", TEX_PREFIX + glowmap)
            if env:
                sh.set_texture("EnvMap", ENEMY_CUBEMAPS.get(key, ENEMY_CUBEMAP))
                sh.set_texture("EnvMask", TEX_PREFIX + tex["env_mask"])
            if mode != "opaque":
                sh.has_alpha_property = True
                sh.alpha_property.properties.flags = feather.alpha_property.properties.flags if mode == "cutout" \
                    else (E.ALPHA_ADDITIVE if mode == "glow" else E.ALPHA_BLEND)
                sh.alpha_property.properties.threshold = feather.alpha_property.properties.threshold \
                    if mode == "cutout" else 0
                sh.save_alpha_property()
            report.append({"name": shape_name, "material": mat, "mode": mode, "glow": glowmap, "verts": int(len(vids)),
                           "tris": int(len(tris)), "bones": len(used)})
    if ENEMIES[key].get("ghost", {}).get("haze"):
        add_haze(nif, key, m, skel, ENEMIES[key]["ghost"]["haze"])
    if ENEMIES[key].get("flare"):
        add_flare(nif, key, skel, ENEMIES[key]["flare"])
    if (var or {}).get("flame"):
        add_flame(nif, key, skel, var["flame"], variant)
    nif.save()
    if ENEMIES[key].get("ghost", {}).get("haze") or ENEMIES[key].get("flare") or (var or {}).get("flame"):
        NY.fix_effect_shader(out)
    return report


def main() -> None:
    only = sys.argv[sys.argv.index("--only") + 1].split(",") if "--only" in sys.argv else list(ENEMIES)
    for k in only:
        if k not in ENEMIES:
            raise SystemExit(f"unknown enemy {k!r}; known: {', '.join(ENEMIES)}")
    E.TEX_DIR, E.TEX_PREFIX = TEX_DIR, TEX_PREFIX
    E.MODELS = {k: ENEMIES[k]["model"] for k in only}
    extract_anims(only)
    if "--no-export" not in sys.argv:
        export_daes(list(E.MODELS.values()), force="--force" in sys.argv)
    MESH_DIR.mkdir(parents=True, exist_ok=True)
    TEX_DIR.mkdir(parents=True, exist_ok=True)
    SC.LX, SC._READ_DAE = LX, LX.read_dae  # its tolerant reader on this module's DAE path, not its own copy's
    for k in only:
        orig = LX.read_dae
        LX.read_dae = SC.read_dae_tolerant
        try:
            m = E.read_model(k)
        finally:
            LX.read_dae = orig
        skel = SC.skeleton(m)
        if ENEMIES[k].get("lantern"):
            attach_lantern(k, m, skel)
        if "--eyes-only" in sys.argv:  # just the eye lights: no NIFs or textures written
            for gid, g in m["geoms"].items():
                mat = g["material"]
                if m["mats"].get(mat) and m["skins"].get(gid) is not None:
                    try:
                        tex = E.material_textures(m, mat, E.material_mode(mat, m))
                    except SystemExit:
                        continue
                    eye_glow(k, m, mat, tex["diffuse"], save=False)
            eye_light(k, m, skel)
            continue
        report = write(k, m, skel, MESH_DIR / f"{k}.nif", None, None)
        eye_light(k, m, skel)
        if k in PILE_KEYS:
            pile_axes(k, m, skel)
        variants = ENEMIES[k].get("variants", {})
        for vn, v in variants.items():
            write(k, m, skel, MESH_DIR / f"{k}_{vn}.nif", vn, v)
        pts = np.vstack([g["pos"] for g in m["geoms"].values()])
        (MESH_DIR / f"{k}.json").write_text(json.dumps({
            "model": ENEMIES[k]["model"], "anims": anim_files(k), "variants": list(variants),
            "shapes": report, "joints": [j["name"] for j in skel],
            "parents": [j["parent"] for j in skel],
            "bounds_m": [pts.min(0).round(3).tolist(), pts.max(0).round(3).tolist()],
        }, indent=1))
        lo, hi = pts.min(0), pts.max(0)
        print(f"{k}: {len(report)} shapes, {len(skel)} joints, {len(variants)} variants, "
              f"box {np.round(lo, 2).tolist()} .. {np.round(hi, 2).tolist()} m")


if __name__ == "__main__":
    main()
