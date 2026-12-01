"""Builds the "OoT Remake Look" preset pack for Open Shaders (alandtse's Community Shaders fork).

    python -I tools/make_cs_preset.py                 build into <MO2 mods>/OoT Remake Look - Open Shaders
    python -I tools/make_cs_preset.py --base <dir>    use this "Default Post Processing" pack folder as the base
    python -I tools/make_cs_preset.py --out <dir>     write the MO2 mod somewhere else
    python -I tools/make_cs_preset.py --diff          print every value the pack changes, then exit
    python -I tools/make_cs_preset.py --src <dir>     check keys against this Open Shaders src/Features

The base is Open Shaders' own "Default Post Processing" pack (by Jiaye): its exposure ranges per time of day,
interior/weather/location scene files and image-space forms are calibrated for Open Shaders' pipeline, so they are
kept. On top of it the pack sets what the OoT remake's own environment files say (romfs/agl + gsys, read with
tools/byml5.py), see REMAKE below. Every key is then checked against the installed Open Shaders version's source
(the tag from its MO2 meta.ini, fetched once into work/): a build skips a whole Baseline file that names a key it
does not know, so unknown keys and features are dropped and listed. The base pack is found in the Open Shaders MO2 mod, else fetched from the
alandtse/open-shaders source (dev branch). Nothing of the base pack is stored in this repo.

In game: Community Shaders menu -> Presets -> "OoT Remake Look" -> Apply.
"""
from __future__ import annotations

import argparse
import copy
import re
import io
import json
import shutil
import sys
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BASE_PACK = "Default Post Processing"
PACK = "OoT Remake Look"
MOD_NAME = "OoT Remake Look - Open Shaders"
PRESETS_REL = Path("SKSE/Plugins/CommunityShaders/Presets")
SOURCE_TARBALL = "https://codeload.github.com/alandtse/open-shaders/tar.gz/refs/heads/dev"

# What the remake does (romfs, MainField / Hyrule Field env sets), and what each one turns into below.
#   agl/DirectionalLightParam/dir_main   sun DiffuseColor (1.30, 0.945, 0.654) x 41.3: warm sun
#   agl/SkyParam/MainField               sky DynamicColor (0.816, 0.933, 1.0) x 15.5: cool, strong sky fill
#                                        (sun:sky ~2.7:1, far softer shadows than Skyrim) -> more ambient, colourful GI
#   agl/BloomParam/MainField             Threshhold 3.0, Intensity 0.02, ExIteration 2: bloom only on real highlights,
#                                        small radius -> same threshold, less blend, smaller mips
#   agl/ColorCorrectionParam/MainField   Enable False: no grade on top of the tone curve -> neutral grade
#   gsys/ModelSceneConfigParam/Main      CreateAutoExposure False; agl/LocalExposureParam IsEnabled False
#                                        -> no local exposure, slow global adaptation (Skyrim's weathers still need some)
#   gsys/ModelSceneShadowParam/MainField cloud ProjectionShadow Density 0.85; SSAO Radius 0.2, Density 4 (tight, dark)
#   agl/OfxLensFlarePresetParam/Sun      a sun lens flare -> keep the base pack's warm flare, a little weaker
#   (no vignette, chromatic aberration or grain anywhere in the remake's env params)
REMAKE = {
    "PostProcessing": {
        "COD Bloom": {"enabled": True, "settings": {
            "BlendFactor": 0.2,
            "MipBlendFactor": [1.0, 1.0, 1.0, 0.8, 0.6, 0.4, 0.2, 0.0],
            "Threshold": 3.0,
        }},
        "Color Grading and Tone Mapping": {"settings": {
            # base: OpenDRT "Colorful" look. Softer tone curve with lifted shadows, a warmer white point, and
            # saturation + vibrance that lift Skyrim's muted greens/browns towards the remake's clean colours.
            # v1 (+1.15 vibrance only, contrast 1.4) was too close to the base to notice in game (user, 2026-12-01).
            "exposureTemperatureTint": [1.0, 72.0, 0.0, 0.0],
            "oklchSaturation": [1.12, 1.35, 0.0, 0.0],
            "ODRT1": {"tn_con": 1.3, "tn_lcon": 0.1, "tn_toe": 0.001},
        }},
        # the remake's frames sit bright (no auto exposure, authored per area): half a stop up, slower adaptation
        "Histogram Auto Exposure": {"settings": {"AdaptSpeed": 0.75, "ExposureCompensation": 0.5}},
        "Local Exposure": {"enabled": False},
        "Vignette": {"enabled": False},
        "Camera": {"enabled": False},
        "Lens Flare": {"settings": {"GhostStrength": 0.2, "HaloStrength": 0.15}},
        # Open Shaders' only gameplay-camera feature: Cinematic Camera writes Skyrim's world FOV from a simulated
        # lens. Kept off so the bridge's own camera work is never overridden (user, 2026-12-01: "the literally
        # effects that overhaul skyrims in game camera").
        "cinematic_camera": {"Enabled": False},
    },
    "LinearLighting": {
        "ambientMult": 0.5,   # Open Shaders default 0.32: much brighter sky fill, soft shadows (remake sun:sky ~2.7:1)
        "conversionSaturation": 1.05,  # default 0.92 desaturates every texture in the linear conversion
    },
    "ScreenSpaceGI": {
        "GISaturation": 1.0,  # default 0.8: colourful bounce like the remake's probe GI
        "AOPower": 1.2,       # default 1.0: tighter, darker contact shadows (remake SSAO density 4)
    },
    "CloudShadows": {
        "Opacity": 0.85,      # remake cloud projection shadow density
    },
}

# Keys the base pack's file may not list but the feature serialises (checked against the Open Shaders source,
# NLOHMANN_DEFINE_TYPE_* in src/Features/<Feature>.cpp). Anything else must already exist in the base file,
# because Open Shaders skips a whole Baseline file that names an unknown key.
EXTRA_KEYS = {
    "LinearLighting": {"ambientMult", "conversionSaturation"},
    "ScreenSpaceGI": {"GISaturation", "AOPower"},
}


def mo2_mods_dir() -> Path | None:
    try:
        paths = json.loads((ROOT / "ootr_paths.json").read_text(encoding="utf-8"))
    except FileNotFoundError:
        return None
    relics = paths.get("relics")
    return Path(relics).parent if relics else None


def find_base(mods: Path | None) -> Path | None:
    if not mods or not mods.is_dir():
        return None
    for mod in sorted(mods.iterdir()):
        cand = mod / PRESETS_REL / BASE_PACK
        if (cand / "Baseline" / "PostProcessing.json").is_file() and mod.name != MOD_NAME:
            return cand
    return None


def fetch_base(dest: Path) -> Path:
    """Extracts only features/Post Processing/.../Presets/Default Post Processing from the source tarball."""
    print(f"base pack not installed; fetching it from {SOURCE_TARBALL}")
    data = urllib.request.urlopen(SOURCE_TARBALL, timeout=120).read()
    marker = f"features/Post Processing/{PRESETS_REL.as_posix()}/{BASE_PACK}/"
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
        for m in tar.getmembers():
            if not m.isfile() or marker not in m.name:
                continue
            rel = Path(m.name.split(marker, 1)[1])
            if rel.is_absolute() or ".." in rel.parts:
                continue
            out = dest / rel
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(tar.extractfile(m).read())
    if not (dest / "Baseline" / "PostProcessing.json").is_file():
        sys.exit("the fetched source has no Default Post Processing pack; pass --base")
    return dest


def installed_version(mods: Path | None) -> str | None:
    """'v2.25.0' from the Open Shaders MO2 mod's meta.ini (version=2.25.0.0)."""
    if not mods or not mods.is_dir():
        return None
    for mod in sorted(mods.iterdir()):
        if mod.name.lower().startswith("open shaders") and (mod / "meta.ini").is_file():
            m = re.search(r"^version=(\d+)\.(\d+)\.(\d+)", (mod / "meta.ini").read_text(encoding="utf-8", errors="replace"),
                          re.M)
            if m:
                return "v{}.{}.{}".format(*m.groups())
    return None


def fetch_features_src(tag: str) -> Path:
    """src/Features of the given Open Shaders tag, cached under work/."""
    dest = ROOT / "work" / f"open-shaders-{tag}" / "Features"
    if dest.is_dir():
        return dest
    url = f"https://codeload.github.com/alandtse/open-shaders/tar.gz/refs/tags/{tag}"
    print(f"fetching the {tag} source from {url} to check keys against it")
    data = urllib.request.urlopen(url, timeout=300).read()
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
        for m in tar.getmembers():
            if not m.isfile() or "/src/Features/" not in m.name or not m.name.endswith((".h", ".cpp")):
                continue
            rel = Path(m.name.split("/src/Features/", 1)[1])
            if rel.is_absolute() or ".." in rel.parts:
                continue
            out = dest / rel
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(tar.extractfile(m).read())
    return dest


class SourceKeys:
    """What a given Open Shaders build serialises: feature short names, post-processing effect names, and the keys
    in each feature's NLOHMANN_DEFINE_TYPE_* lists and custom json["key"] accesses. A slight over-approximation of
    the build's own check (Util::Settings::CollectUnknownSettingKeys against the feature's defaults)."""
    MACRO = re.compile(r"NLOHMANN_DEFINE_TYPE_[A-Z_]+\s*\(([^)]*)\)", re.S)
    QUOTED = re.compile(r'(?:\[|\{\s*)"([A-Za-z_][A-Za-z0-9_ ]*)"')

    def __init__(self, features: Path):
        self.files = {}
        for h in features.glob("*.h"):
            m = re.search(r'GetShortName\(\)[^{]*\{\s*return\s+"(\w+)"', h.read_text(encoding="utf-8", errors="replace"))
            if m:
                files = list(features.glob(h.stem + ".*"))
                if (features / h.stem).is_dir():
                    files += [p for p in (features / h.stem).rglob("*") if p.suffix in (".h", ".cpp")]
                self.files[m.group(1)] = files
        self.effects = set(re.findall(r'GetType\(\) const override \{ return "([^"]+)"', "".join(
            p.read_text(encoding="utf-8", errors="replace") for p in (features / "PostProcessing").glob("*.h"))))
        self.effects.add("cinematic_camera")
        self._keys = {}

    def keys(self, feature):
        if feature not in self._keys:
            out = set()
            for f in self.files[feature]:
                t = f.read_text(encoding="utf-8", errors="replace")
                for m in self.MACRO.finditer(t):
                    out.update(p.strip() for p in m.group(1).split(",")[1:] if re.fullmatch(r"\s*\w+\s*", p))
                out.update(self.QUOTED.findall(t))
            self._keys[feature] = out
        return self._keys[feature]

    def prune(self, feature, tree, where, dropped):
        """Removes keys this build does not know; returns False when the feature itself is missing."""
        if feature not in self.files:
            dropped.append(f"{where}: feature '{feature}' is not in this build")
            return False
        keys = self.keys(feature)

        def walk(node, path, top_pp):
            for k in list(node):
                if k.startswith("_"):
                    continue
                v = node[k]
                if top_pp:
                    if k not in self.effects:
                        dropped.append(f"{where}: effect '{k}'"); del node[k]
                    elif k != "cinematic_camera" and isinstance(v, dict) and isinstance(v.get("settings"), dict):
                        walk(v["settings"], [k, "settings"], False)
                    continue
                if k not in keys and not re.fullmatch(r"[xyzw]", k):
                    dropped.append(f"{where}: {'.'.join(path + [k])}"); del node[k]
                elif isinstance(v, dict):
                    walk(v, path + [k], False)

        walk(tree, [], feature == "PostProcessing")
        return True


def merge(base, patch, path, feature, changes):
    for k, v in patch.items():
        here = f"{path}.{k}" if path else k
        if k not in base:
            if (path.split(".")[0] if path else k) not in EXTRA_KEYS.get(feature, ()):
                sys.exit(f"{feature}: '{here}' is not in the base pack - check the key against the source")
            base[k] = copy.deepcopy(v)
            changes.append((feature, here, "(default)", v))
            continue
        if isinstance(v, dict):
            if not isinstance(base[k], dict):
                sys.exit(f"{feature}: '{here}' is not an object in the base pack")
            merge(base[k], v, here, feature, changes)
            continue
        if type(base[k]) is not type(v) or (isinstance(v, list) and len(v) != len(base[k])):
            sys.exit(f"{feature}: '{here}' has a different type/shape in the base pack ({base[k]!r} vs {v!r})")
        if base[k] != v:
            changes.append((feature, here, base[k], v))
        base[k] = copy.deepcopy(v)


def build(base: Path, out_mod: Path, diff_only: bool, src: SourceKeys | None = None):
    changes = []
    baseline = {}
    for feature, patch in REMAKE.items():
        bf = base / "Baseline" / f"{feature}.json"
        tree = json.loads(bf.read_text(encoding="utf-8")) if bf.is_file() else {}
        merge(tree, patch, "", feature, changes)
        baseline[feature] = tree

    if diff_only:
        for feature, key, old, new in changes:
            print(f"{feature:16} {key:60} {json.dumps(old)} -> {json.dumps(new)}")
        return

    pack = out_mod / PRESETS_REL / PACK
    if pack.exists():
        shutil.rmtree(pack)
    pack.mkdir(parents=True)

    prefix = f"{BASE_PACK}_"
    for f in sorted(base.rglob("*")):
        if not f.is_file():
            continue
        rel = f.relative_to(base)
        if rel.parts[0] == "Baseline" and rel.stem in baseline:
            continue
        if rel.name == f"{BASE_PACK}.json" or rel.suffix.lower() in (".jpg", ".png"):
            continue  # manifest is rewritten; the base pack's cover art is not ours
        name = rel.name[len(prefix):] if rel.name.startswith(prefix) else rel.name
        dst = pack / rel.parent / (f"{PACK}_{name}" if rel.name.startswith(prefix) else name)
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(f, dst)

    for feature, tree in baseline.items():
        (pack / "Baseline" / f"{feature}.json").write_text(json.dumps(tree, indent=4) + "\n", encoding="utf-8")

    manifest = json.loads((base / f"{BASE_PACK}.json").read_text(encoding="utf-8"))
    manifest.pop("cover", None)
    # the base pack (dev branch) says csVersion 2.0.0; Open Shaders 2.25.0 reports 1.9.0 and shows "a major version
    # behind" for it. An empty csVersion means no version check.
    manifest.pop("csVersion", None)
    manifest.update({
        "name": PACK,
        "author": "OoT Bridge (built on Default Post Processing by Jiaye)",
        "version": "1.0.0",
        "description": "Lighting and tone mapping after the Ocarina of Time remake's own environment settings: warm sun "
                       "with a strong cool sky fill, soft shadows, bloom only on real highlights, a neutral OpenDRT "
                       "grade, no local exposure, vignette or lens grime. Built on Open Shaders' Default Post "
                       "Processing pack (its exposure per time of day, weathers and interiors are kept).",
        "tags": ["Zelda", "Ocarina of Time", "Stylized", "Bright", "Vanilla Weathers"],
    })
    manifest.setdefault("disableAtBoot", {})["ScreenSpaceGI"] = False
    (pack / f"{PACK}.json").write_text(json.dumps(manifest, indent=4) + "\n", encoding="utf-8")

    dropped = []
    if src is not None:
        missing = set()
        for f in sorted(pack.rglob("*.json")):
            rel = f.relative_to(pack)
            if rel.parts[0] == "Forms" or f.name == f"{PACK}.json":
                continue
            tree = json.loads(f.read_text(encoding="utf-8"))
            feature = tree.get("_feature") or rel.stem.split("_")[-1]
            if not src.prune(feature, tree, rel.as_posix(), dropped):
                missing.add(feature)
                f.unlink()
                continue
            f.write_text(json.dumps(tree, indent=4) + "\n", encoding="utf-8")
        for key in ("disableAtBoot",):
            for feature in missing & set(manifest.get(key, {})):
                del manifest[key][feature]
        manifest["requiredFeatures"] = [x for x in manifest.get("requiredFeatures", []) if x not in missing]
        (pack / f"{PACK}.json").write_text(json.dumps(manifest, indent=4) + "\n", encoding="utf-8")

    n = sum(1 for _ in pack.rglob("*.json"))
    print(f"wrote {pack} ({n} json files, {len(changes)} changed values)")
    for feature, key, old, new in changes:
        print(f"  {feature:16} {key:55} {json.dumps(old)} -> {json.dumps(new)}")
    if dropped:
        print(f"dropped {len(dropped)} things the installed Open Shaders does not have:")
        for d in dropped:
            print("  " + d)
    lost = [c for c in changes if any(d.startswith(f"Baseline/{c[0]}.json: ") and d.endswith(c[1].split(".")[-1])
                                      for d in dropped)]
    for feature, key, _, _ in lost:
        print(f"WARNING: {feature} {key} was dropped - that change does not apply in this build")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", type=Path, help=f"the '{BASE_PACK}' pack folder to build on")
    ap.add_argument("--out", type=Path, help="MO2 mod folder to write")
    ap.add_argument("--diff", action="store_true", help="print the changed values only")
    ap.add_argument("--src", type=Path, help="Open Shaders src/Features to check keys against "
                                             "(default: the installed version's source, fetched)")
    ap.add_argument("--no-check", action="store_true", help="keep keys the installed build may not know")
    a = ap.parse_args()

    mods = mo2_mods_dir()
    base = a.base or find_base(mods)
    if base is None:
        base = fetch_base(ROOT / "work" / "open-shaders-base" / BASE_PACK)
    out = a.out or ((mods / MOD_NAME) if mods else ROOT / "work" / MOD_NAME)
    src = None
    if not a.no_check:
        features = a.src
        if features is None:
            tag = installed_version(mods)
            features = fetch_features_src(tag) if tag else None
            if features is None:
                print("Open Shaders not found in MO2; keys are not checked against a build")
        if features is not None:
            src = SourceKeys(features)
            print(f"checking keys against {features}")
    print(f"base: {base}")
    build(base, out, a.diff, src)


if __name__ == "__main__":
    main()
