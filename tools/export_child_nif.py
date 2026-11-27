"""Child Link for the bridge: his skeleton list and a Skyrim NIF with OoT's own child skeleton.

Two sources, same skeleton (the joint lists are identical, so the plugin and the pose stream don't care which):
  --source vanilla (default)  the remake's stock Player_Child, from your own romfs:
      extracted/Model/Player_Child.Player_Child.bfres  (romfs Model/Player_Child.bfres.zs, zs dictionary)
      powershell -File tools/bfres2dae/run.ps1 Model/Player_Child.Player_Child.bfres
      python -I tools/convert_textures.py exported/Player_Child.Player_Child <out>/textures/oot/link/child
      python -I tools/export_child_nif.py --source vanilla --out <out>
  --source 1998  the "1998 - Link" Longshot mod (Player_Child with a different face), steps below.
--out <dir> is the mod root that gets meshes/ and SKSE/ (default: mod/). Textures are read from
<out>/textures/oot/link/child/materials.json, so convert the textures into the same root first.

1998 mod steps:

    extracted/Model/Player_Child_1998.Player_Child.bfres  (the mod's .bfres.zs, decompressed with the zs dictionary)
    powershell -File tools/bfres2dae/run.ps1 Model/Player_Child_1998.Player_Child.bfres
    (cloth tiles Angin_Tile_A_* re-exported from the "Link Overhaul_Clothing Retexture" mod over the stock ones)
    python -I tools/convert_textures.py exported/Player_Child_1998.Player_Child mod/textures/oot/link/child
    python -I tools/export_child_nif.py

out: work/oot_skeleton_child.json (joints in OoT's order = the DAE's joint tree, depth first; checked for the adult:
     identical to work/oot_skeleton.json), mod/meshes/oot/link/bridge/linkchild_oot.nif,
     mod/SKSE/Plugins/OoTBridgeJointsChild.txt (the plugin's joint order for the child model)
The NIF is written by export_oot_skeleton_nif.py's own main() with child inputs swapped in.
"""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES = {
    "vanilla": ROOT / "exported" / "Player_Child.Player_Child" / "Player_Child.dae",
    "1998": ROOT / "exported" / "Player_Child_1998.Player_Child" / "Player_Child.dae",
}
DAE = SOURCES["vanilla"]
SKEL_OUT = ROOT / "work" / "oot_skeleton_child.json"
OUT = ROOT / "mod"
NIF_OUT = OUT / "meshes" / "oot" / "link" / "bridge" / "linkchild_oot.nif"
JOINTS_OUT = OUT / "SKSE" / "Plugins" / "OoTBridgeJointsChild.txt"
TEX_DIR = OUT / "textures" / "oot" / "link" / "child"


def parse_args() -> None:
    import argparse
    global DAE, NIF_OUT, JOINTS_OUT, TEX_DIR
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--source", choices=sorted(SOURCES), default="vanilla")
    ap.add_argument("--out", type=Path, default=OUT, help="mod root (gets meshes/, SKSE/; textures read from it)")
    a = ap.parse_args()
    DAE = SOURCES[a.source]
    out = a.out.resolve()
    NIF_OUT = out / "meshes" / "oot" / "link" / "bridge" / "linkchild_oot.nif"
    JOINTS_OUT = out / "SKSE" / "Plugins" / "OoTBridgeJointsChild.txt"
    TEX_DIR = out / "textures" / "oot" / "link" / "child"
    print(f"child Link from {a.source}: {DAE.parent.name} -> {out}")


def load(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main() -> None:
    parse_args()
    NIF_OUT.parent.mkdir(parents=True, exist_ok=True)
    navi = load("navi_exp", ROOT / "tools" / "export_navi_nif.py")  # its joints() reads a DAE's joint tree
    navi.DAE = DAE
    joints = navi.joints()
    skel = [{"name": j["name"], "parent": j["parent"], "local": j["local"].tolist(), "world": j["world"].tolist()}
            for j in joints]
    SKEL_OUT.write_text(json.dumps(skel))
    JOINTS_OUT.parent.mkdir(parents=True, exist_ok=True)
    JOINTS_OUT.write_text("# child Link's model joints in OoT's order (tools/export_child_nif.py)\n" +
                          "\n".join(j["name"] for j in skel) + "\n")
    print(f"{len(skel)} joints -> {SKEL_OUT.name}, {JOINTS_OUT.name}")

    lx = load("link_exp", ROOT / "tools" / "export_oot_skeleton_nif.py")
    lx.DAE = DAE
    lx.SKEL = skel
    lx.TEX = json.loads((TEX_DIR / "materials.json").read_text())
    lx.TEX_PREFIX = "textures\\oot\\link\\child\\"
    sys.argv = [sys.argv[0], str(NIF_OUT)]
    lx.main()


if __name__ == "__main__":
    main()
