"""Put Link's outfit material look (tools/convert_textures.py look "hard") onto the built Link NIFs in place.

User, 2026-11-30/12-01: the tools' material fixes on Link and his outfits ("let me see a render of them before you
actually implement them" - approved from before/after renders). The deployed linkadult_oot.nif was built by hand with
settings the one-click build doesn't set (the "Simple Tunic" clothing DAE and the tunics' DAEs), so instead of
rebuilding it, this changes only the shaders of the shapes whose material now has an env mask: Skyrim's environment-map
shader, glossiness, cubemap and env mask (export_oot_skeleton_nif.apply_hard_look, which new builds call themselves).
Meshes, skinning and partitions stay as they are (checked: a load + save through PyNifly keeps every block).

Textures: from a look-"hard" conversion into --from (default work/linklook/textures/oot/link), only the materials with
an env mask: <mat>_n.dds (same normal, new specular) and <mat>_m.dds, and their "env_mask" / "gloss" merged into
mod/textures/oot/link/<age>[/<tunic>]/materials.json. Woven cloth baked by tools/bake_cloth_tile.py and child hair from
tools/make_child_hair.py are not touched (convert_textures.py leaves them out of the look).

    python -I tools/apply_link_look.py [--from <dir>]
"""
from __future__ import annotations

import importlib.util
import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("linkexp", ROOT / "tools" / "export_oot_skeleton_nif.py")
LX = importlib.util.module_from_spec(spec)
spec.loader.exec_module(LX)
pynifly = LX.pynifly

TEX = ROOT / "mod" / "textures" / "oot" / "link"
NIFS = [ROOT / "mod" / "meshes" / "oot" / "link" / "bridge" / "linkadult_oot.nif",
        ROOT / "mod" / "meshes" / "oot" / "link" / "bridge" / "linkchild_oot.nif"]
DIRS = ["adult", "adult/goron", "adult/zora", "child"]


def textures(src: Path) -> int:
    n = 0
    for d in DIRS:
        new = json.loads((src / d / "materials.json").read_text())["materials"]
        mj = TEX / d / "materials.json"
        cur = json.loads(mj.read_text())
        for mat, e in new.items():
            if "env_mask" not in e or mat not in cur["materials"]:
                continue
            for f in (e["normal"], e["env_mask"]):
                shutil.copy2(src / d / f, TEX / d / f)
                n += 1
            cur["materials"][mat].update(env_mask=e["env_mask"], gloss=e["gloss"])
        mj.write_text(json.dumps(cur, indent=1))
    return n


def materials_for(diffuse: str):
    """textures\\oot\\link\\adult\\goron\\Mt_X_d.dds -> (prefix, material entry)."""
    rel = diffuse.replace("\\", "/")
    parent, name = rel.rsplit("/", 1)
    mj = ROOT / "mod" / parent / "materials.json"
    if not mj.exists():
        return None, None
    mats = json.loads(mj.read_text())["materials"]
    return parent.replace("/", "\\") + "\\", mats.get(name[:-6])


def patch(nif_path: Path) -> list[str]:
    nif = pynifly.NifFile(str(nif_path))
    done = []
    for sh in nif.shapes:
        prefix, e = materials_for(sh.textures.get("Diffuse", ""))
        if e and LX.apply_hard_look(sh, e, prefix):
            done.append(f"{sh.name} (gloss {e['gloss']})")
    nif.save()
    return done


def main() -> None:
    src = Path(sys.argv[sys.argv.index("--from") + 1]) if "--from" in sys.argv else ROOT / "work" / "linklook" / "textures" / "oot" / "link"
    print(f"textures: {textures(src)} files from {src}")
    for p in NIFS:
        done = patch(p)
        print(f"{p.name}: {len(done)} shapes on the env-map shader")
        for d in done:
            print("  ", d)


if __name__ == "__main__":
    main()
