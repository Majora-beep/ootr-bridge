"""The remake's own pickup models for the OoT-style drops (user, 2026-11-28: "oot style item drops depending on what
is destroyed, so i can also find stuff like ammo, hearts and magic bottles"), as Skyrim SE NIFs for src/oot_drops.inl.

From the user's own romfs, through tools/export_item_nifs.py (extract, Switch Toolbox DAE, NIF writer):
  Obj_Heart                     -> drop_heart.nif          recovery heart
  Obj_Rupee                     -> drop_rupee_{green,blue,red}.nif   (one grey model: the remake colours it in its
                                   shader, so the albedo is tinted per colour here; a little self-lit, as rupees glint)
  Obj_MagicJar_Small / _Large   -> drop_magic_small.nif / drop_magic_large.nif
  Item_Arrow_Drop_Plural        -> drop_arrows.nif         (a bundle of arrows, adult Link)
  Item_DekuSeed                 -> drop_seeds.nif          (child Link)
  Obj_DekuNut                   -> drop_nut.nif
  Item_DekuStick_Small          -> drop_stick.nif          (child Link)
  Obj_Bomb                      -> drop_bomb.nif
  Obj_Plant_Grass_A_02_fracture -> drop_grass_bits.nif     the cut bush's 20 leaf clumps, one shape each (bitNN,
                                   centred on itself), flung by src/grass_cut.inl when grass is cut
Frame: the remake's models are Y up; here turned Z up (a quarter turn about X: x, -z, y), origin at the bottom centre,
so the plugin stands them on the ground and spins them about Z. Lengths in Skyrim units (metres x 70).
Adds "drops" (name -> NIF) to the model table. Game-derived output stays local.
Also the arrow on the string (2026-11-28: "arrows still not showing when bow is drawn" - a copy of Skyrim's own ammo
NIF on Link's hand never showed): Item_Arrow_Normal -> nocked_arrow.nif, nock at the origin, tip along -Y, as
item_models.inl's UpdateNockedArrow lays it from the drawing hand to the bow hand; "nocked_arrow" in the model table.
The remake's model runs along +Z: the fletching (wide, ~0.2 m) at the bottom with the nock at z -0.078, the head's tip
at z +0.753 (measured 2026-11-28 from its radius along Z, after "knocked arrows are showing backwards": the first
export took the top for the nock).

    python -I tools/export_drop_nifs.py           (all drops and the nocked arrow)
    python -I tools/export_drop_nifs.py arrow     (only the nocked arrow)
"""
from __future__ import annotations

import importlib.util
import json
import shutil
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("eitems", ROOT / "tools" / "export_item_nifs.py")
E = importlib.util.module_from_spec(spec)
ONLY = set(sys.argv[1:])  # read before export_item_nifs is loaded (it parses argv)
sys.argv = [sys.argv[0]]
spec.loader.exec_module(E)

MODELS = {
    "heart": "Obj_Heart.Obj_Heart",
    "rupee": "Obj_Rupee.Obj_Rupee",
    "magic_small": "Obj_MagicJar_Small.Obj_MagicJar_Small",
    "magic_large": "Obj_MagicJar_Large.Obj_MagicJar_Large",
    "arrows": "Item_Arrow_Normal.Item_Arrow_Drop_Plural",
    "seeds": "Item_DekuSeed.Item_DekuSeed",
    "nut": "Obj_DekuNut.Obj_DekuNut",
    "stick": "Item_DekuStick.Item_DekuStick_Small",
    "bomb": "Obj_Bomb.Obj_Bomb",
    "arrow": "Item_Arrow_Normal.Item_Arrow_Normal",
    # the remake's grass bush (Obj_Plant_A): its cut pieces, for src/grass_cut.inl
    # (user, 2026-11-29: "cut grass with melee attacks ... uncover pickups like hearts")
    "grass_fracture": "Obj_Plant_A.Obj_Plant_Grass_A_02_fracture",
}
# OoT's rupee colours (green 1, blue 5, red 20), multiplied into the grey albedo; and their glint
RUPEES = {"green": (0.25, 0.95, 0.30), "blue": (0.25, 0.50, 1.00), "red": (1.00, 0.18, 0.16)}
RUPEE_GLOW = 0.35
TINT_DIR = ROOT / "work" / "drops"


def upright(parts: list) -> list:
    """Y up -> Z up (x, -z, y), origin at the bottom centre."""
    out = []
    for p in parts:
        q = dict(p)
        q["pos"] = np.stack([p["pos"][:, 0], -p["pos"][:, 2], p["pos"][:, 1]], axis=1)
        q["nrm"] = np.stack([p["nrm"][:, 0], -p["nrm"][:, 2], p["nrm"][:, 1]], axis=1)
        out.append(q)
    allp = np.vstack([q["pos"] for q in out])
    lo, hi = allp.min(0), allp.max(0)
    o = np.array([(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, lo[2]])
    for q in out:
        q["pos"] = q["pos"] - o
    return out


def tinted_rupee(m: dict, colour: str, rgb) -> dict:
    """A copy of the rupee's texture folder with the albedo tinted; the model dict pointing at it (own DDS names)."""
    d = TINT_DIR / f"rupee_{colour}"
    d.mkdir(parents=True, exist_ok=True)
    for f in Path(m["dir"]).glob("*.png"):
        shutil.copyfile(f, d / f.name)
    alb = d / "Obj_Rupee_Body_Alb.png"
    a = np.asarray(Image.open(alb).convert("RGBA"), np.float32) / 255.0
    a[..., :3] = np.clip(a[..., :3] * np.array(rgb) * 1.25, 0, 1)
    Image.fromarray((a * 255 + 0.5).astype(np.uint8), "RGBA").save(alb)
    return dict(m, key=f"rupee_{colour}", dir=d)


def grass_bits(m: dict) -> list:
    """The fracture model is one mesh of 20 loose leaf clumps: each clump (connected triangles, welded positions) its
    own shape bitNN, centred on its own middle, so grass_cut.inl can fling and tumble each one about itself."""
    parts = upright(E.hand_parts(m, None, (0.0, 0.0, 0.0)))
    out = []
    for p in parts:
        pos, tris = p["pos"], np.asarray(p["tris"])
        keys = {}
        weld = np.array([keys.setdefault(tuple(np.round(v, 4)), i) for i, v in enumerate(pos)])
        parent = list(range(len(pos)))

        def find(a: int) -> int:
            while parent[a] != a:
                parent[a] = parent[parent[a]]
                a = parent[a]
            return a

        for a, b, c in tris:
            for x, y in ((a, b), (b, c)):
                ra, rb = find(weld[x]), find(weld[y])
                if ra != rb:
                    parent[ra] = rb
        groups: dict[int, list] = {}
        for t in tris:
            groups.setdefault(find(weld[t[0]]), []).append(t)
        for g in groups.values():
            g = np.asarray(g)
            used = np.unique(g.ravel())
            remap = np.full(len(pos), -1)
            remap[used] = np.arange(len(used))
            c = pos[used].mean(0)
            out.append(dict(part=f"bit{len(out):02d}", material=p["material"], pos=pos[used] - c, nrm=p["nrm"][used],
                            uv=np.asarray(p["uv"])[used], tris=remap[g]))
    return out


def main() -> None:
    E.MODELS.clear()
    E.MODELS.update({k: v for k, v in MODELS.items() if not ONLY or k in ONLY})
    E.export_daes(False)
    models = {k: E.read_model(k) for k in E.MODELS}
    out = {}

    def write(name: str, m: dict, emit=None):
        parts = upright(E.hand_parts(m, None, (0.0, 0.0, 0.0)))
        path = E.MESH_DIR / f"drop_{name}.nif"
        chk = E.verify_nif(path, E.write_nif(path, f"OoT_drop_{name}", parts, m, emit=emit))
        out[name] = E.MESH_PREFIX + path.name
        print(f"{path.name}: {chk['verts']} verts, size {chk['size_m']} m")

    for k, m in models.items():
        if k == "arrow":
            parts = E.hand_parts(m, None, (0.0, 0.0, 0.0))
            # (x, y, z) -> (-x, nock - z, -y): the nock (lowest z) at the origin, the tip toward -Y; a rotation (det
            # +1), so the triangles keep their winding
            nock = min(float(pp["pos"][:, 2].min()) for pp in parts)
            for q in parts:
                q["pos"] = np.stack([-q["pos"][:, 0], nock - q["pos"][:, 2], -q["pos"][:, 1]], axis=1)
                q["nrm"] = np.stack([-q["nrm"][:, 0], -q["nrm"][:, 2], -q["nrm"][:, 1]], axis=1)
            path = E.MESH_DIR / "nocked_arrow.nif"
            chk = E.verify_nif(path, E.write_nif(path, "OoT_nocked_arrow", parts, m))
            out["nocked_arrow"] = E.MESH_PREFIX + path.name
            print(f"{path.name}: {chk['verts']} verts, size {chk['size_m']} m")
        elif k == "grass_fracture":
            path = E.MESH_DIR / "drop_grass_bits.nif"
            parts = grass_bits(m)
            chk = E.verify_nif(path, E.write_nif(path, "OoT_grass_bits", parts, m, two_sided=True))
            out["grass_bits"] = E.MESH_PREFIX + path.name
            print(f"{path.name}: {len(parts)} clumps, {chk['verts']} verts, size {chk['size_m']} m")
        elif k == "rupee":
            for colour, rgb in RUPEES.items():
                write(f"rupee_{colour}", tinted_rupee(m, colour, rgb), emit=(*rgb, RUPEE_GLOW))
        else:
            write(k, m)
    table = json.loads(E.JSON_OUT.read_text())
    if "nocked_arrow" in out:
        table["nocked_arrow"] = out.pop("nocked_arrow")
    if out:  # the drops (not with "arrow" only)
        table["drops"] = dict(table.get("drops", {}), **out, about="OoT pickups (tools/export_drop_nifs.py): Z up, origin at the bottom centre.")
    E.JSON_OUT.write_text(json.dumps(table, indent=1))
    print("model table updated:", E.JSON_OUT)


if __name__ == "__main__":
    main()
