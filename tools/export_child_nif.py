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
    (cloth tiles Angin_Tile_A_* re-exported from the "Link Overhaul_Clothing Retexture" mod over the stock ones;
     the mod's own romfs/Tex textures over the stock ones too - "1998 - Young Link 3.0" ships Mt_Leather_..._Alb)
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

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SOURCES = {
    "vanilla": ROOT / "exported" / "Player_Child.Player_Child" / "Player_Child.dae",
    "1998": ROOT / "exported" / "Player_Child_1998.Player_Child" / "Player_Child.dae",
}
DAE = SOURCES["vanilla"]
# --clothing <dae>: the cloth geometries (these materials) come from another child export, e.g. the user's "Simple
# Tunic - Young Link Kokiri Tunic" Longshot mod (2026-11-29: vestless tunic on the 1998 model; built on the stock
# child, whose body and skeleton the 1998 model shares). Boots (Mt_Leather) and the shoulder belt stay the source's.
CHILD_CLOTHING = {"Mt_Cloth", "Mt_Cloth_Parts", "Mt_Cloth_Parts_AlphaMask", "Mt_Vest", "Mt_Band", "Mt_Feather"}
CLOTHING = None
# --collar source: with --clothing, the collar comes from the source model instead (user, 2026-11-29: "1998 - Young
# Link 3.0"'s collar with the Simple Tunic cap). The collar = the Mt_Cloth_Parts pieces skinned to the Ph_Collar_*
# bones; the clothing DAE's lacing at the neck opening (pieces in front of the neck with no collar weight) goes with
# it unless --keep-laces. Pieces are connected triangles, vertices welded by position.
COLLAR_FROM_SOURCE = False
KEEP_LACES = False
SKEL_OUT = ROOT / "work" / "oot_skeleton_child.json"
OUT = ROOT / "mod"
NIF_OUT = OUT / "meshes" / "oot" / "link" / "bridge" / "linkchild_oot.nif"
JOINTS_OUT = OUT / "SKSE" / "Plugins" / "OoTBridgeJointsChild.txt"
TEX_DIR = OUT / "textures" / "oot" / "link" / "child"


def parse_args() -> None:
    import argparse
    global DAE, NIF_OUT, JOINTS_OUT, TEX_DIR, CLOTHING
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--source", choices=sorted(SOURCES), default="vanilla")
    ap.add_argument("--out", type=Path, default=OUT, help="mod root (gets meshes/, SKSE/; textures read from it)")
    ap.add_argument("--clothing", type=Path, help="child DAE whose cloth geometries replace the source's")
    ap.add_argument("--collar", choices=["clothing", "source"], default="clothing",
                    help="with --clothing: whose collar to use (default: the clothing DAE's)")
    ap.add_argument("--keep-laces", action="store_true", help="with --collar source: keep the clothing's neck lacing")
    a = ap.parse_args()
    global COLLAR_FROM_SOURCE, KEEP_LACES
    CLOTHING = a.clothing
    COLLAR_FROM_SOURCE = bool(a.clothing) and a.collar == "source"
    KEEP_LACES = a.keep_laces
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


def cloth_pieces(g: dict, sk: dict) -> list[tuple[str, np.ndarray]]:
    """A cloth geometry's connected pieces as ("collar" | "laces" | "other", triangle ids)."""
    _, weld = np.unique(np.round(g["pos"], 5), axis=0, return_inverse=True)
    weld = weld.ravel()
    parent = np.arange(weld.max() + 1)

    def root(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x
    for t in weld[g["tris"]]:
        a = root(t[0])
        parent[root(t[1])] = a
        parent[root(t[2])] = a
    label = np.array([root(t) for t in weld[g["tris"][:, 0]]])
    collar_bone = np.array(["Collar" in n for n in sk["names"]])
    vw = np.zeros(len(g["pos"]))   # each vertex's weight on the collar bones
    k = 0
    for vi, n in enumerate(sk["vcount"]):
        for _ in range(n):
            row = sk["v"][k]
            if collar_bone[row[sk["joff"]]]:
                vw[vi] += sk["wvals"][row[sk["woff"]]]
            k += 1
    out = []
    for lab in np.unique(label):
        tri_ids = np.nonzero(label == lab)[0]
        vs = np.unique(g["tris"][tri_ids])
        c = g["pos"][vs].mean(axis=0)
        if vw[vs].mean() > 0.2:
            kind = "collar"
        elif 0.72 < c[1] < 0.82 and c[2] > 0.06 and abs(c[0]) < 0.04:   # front of the neck opening, child bind (m)
            kind = "laces"
        else:
            kind = "other"
        out.append((kind, tri_ids))
    return out


def collar_swap(lx) -> None:
    """Wrap lx.read_dae: the source's collar pieces replace the clothing DAE's (main() reads the source first)."""
    read = lx.read_dae
    taken: dict = {}

    def wrapped():
        geoms, skins = read()
        drop = {"collar"} if KEEP_LACES else {"collar", "laces"}
        for gid, g in list(geoms.items()):
            if g["material"] != "Mt_Cloth_Parts":
                continue
            pieces = cloth_pieces(g, skins[gid])
            if Path(lx.DAE) == DAE:      # the source: keep its collar aside
                ids = np.concatenate([t for k, t in pieces if k == "collar"] or [np.zeros(0, np.int64)])
                taken["geom"] = dict(g, name="Collar__Mt_Cloth_Parts", tris=g["tris"][np.sort(ids)])
                taken["skin"] = skins[gid]
                print(f"collar: {len(ids)} tris from the source")
            else:                         # the clothing DAE: its collar (and laces) out, the source's in
                ids = np.concatenate([t for k, t in pieces if k not in drop])
                gone = {k: sum(len(t) for kk, t in pieces if kk == k) for k in drop}
                print(f"collar: clothing {g['name']} without {gone}")
                geoms[gid] = dict(g, tris=g["tris"][np.sort(ids)])
                if taken.get("geom") is not None and len(taken["geom"]["tris"]):
                    geoms["source_collar"] = taken["geom"]
                    skins["source_collar"] = taken["skin"]
        return geoms, skins
    lx.read_dae = wrapped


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
    lx.TUNICS = {}  # young Link never wears the Goron / Zora tunics (adult Link's NIF carries them)
    if CLOTHING:
        import os
        os.environ["OOTR_CLOTHING_DAE"] = str(CLOTHING)
        lx.CLOTHING_MATERIALS, lx.CLOTHING_DROPPED = CHILD_CLOTHING, set()
        if COLLAR_FROM_SOURCE:
            collar_swap(lx)
    sys.argv = [sys.argv[0], str(NIF_OUT)]
    lx.main()


if __name__ == "__main__":
    main()
