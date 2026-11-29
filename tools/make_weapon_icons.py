"""Icons for the OoT HUD's X button: every weapon model in the user's Skyrim (user, 2026-11-26: "master sword should not
always be the sword icon it should have a mini icon of the actual sword equipped"; chose an icon per weapon model,
rendered automatically, with one icon per weapon type for anything else).

Reads the WEAP records of Skyrim.esm, Update.esm, Dawnguard.esm, HearthFires.esm and Dragonborn.esm (model = MODL,
type = DNAM animation type), pulls each model and its diffuse textures out of the game's own BSAs, renders it flat-on
(blade +Y, edges +-X, the flat facing the camera), turned so it lies diagonally like OoT's item icons (grip bottom-left,
tip top-right), on a transparent background with a thin dark outline, and packs all of them into one sheet:
  mod/textures/oot/items/weapon_icons.dds   CELL x CELL cells
  mod/SKSE/Plugins/OoTBridgeWeaponIcons.txt  "model<TAB>x y w h" per model (lower case, as WEAP MODL, under meshes\\),
                                             "type<TAB>name<TAB>x y w h" per weapon type (fallback)
Previews in work/weapon_icons/. Game-derived: stays local (mod/, deployed to the user's own install only).
    python -I tools/make_weapon_icons.py [--limit N] [--only substring]
"""
from __future__ import annotations

import importlib.util
import struct
import sys
import tempfile
from io import BytesIO
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
import os as _os  # noqa: E402
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", Path(__file__).resolve().parent / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
_OOTR_SKYRIM_DATA = _ootr_paths.skyrim_data()  # Skyrim's Data folder
DATA = _OOTR_SKYRIM_DATA
PLUGINS = ["Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"]
# the Creation Club content installed with the game (Anniversary Edition: Goldbrand, Chrysamere, Dawnfang...)
PLUGINS += sorted(p.name for p in DATA.glob("cc*.es[lm]"))
CELL = 128
SS = 2  # supersampling
OUT_DDS = ROOT / "mod" / "textures" / "oot" / "items" / "weapon_icons.dds"
OUT_TXT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeWeaponIcons.txt"
PREVIEW = ROOT / "work" / "weapon_icons"
# DNAM animation type -> HUD fallback name; 6 (two-handed axe) is split by keyword into battleaxe / warhammer
ANIM = {0: "fists", 1: "sword", 2: "dagger", 3: "waraxe", 4: "mace", 5: "greatsword", 6: "battleaxe", 7: "bow",
        8: "staff", 9: "crossbow"}
KW_WARHAMMER = 0x06D930  # Skyrim.esm KYWD WeapTypeWarhammer
TYPE_MODEL = {  # the representative model per type (iron where there is one)
    "sword": "weapons\\iron\\longsword.nif", "dagger": "weapons\\iron\\irondagger.nif",
    "waraxe": "weapons\\iron\\waraxe.nif", "mace": "weapons\\iron\\ironmace.nif",
    "greatsword": "weapons\\iron\\ironclaymore.nif", "battleaxe": "weapons\\iron\\ironbattleaxe.nif",
    "warhammer": "weapons\\iron\\warhammer.nif", "bow": "weapons\\iron\\ironbow.nif",
    "staff": "dlc01\\weapons\\dwarven\\dwarvenstaffcrystal.nif", "crossbow": "dlc01\\weapons\\crossbow\\crossbow.nif",
}

sys.path.insert(0, str(ROOT / "tools"))
import esp_lib as L  # noqa: E402

spec = importlib.util.spec_from_file_location("bsa", ROOT / "tools" / "bsa_extract.py")
B = importlib.util.module_from_spec(spec)
spec.loader.exec_module(B)
spec = importlib.util.spec_from_file_location("eitems", ROOT / "tools" / "export_item_nifs.py")
E = importlib.util.module_from_spec(spec)
_argv, sys.argv = sys.argv, [sys.argv[0]]
spec.loader.exec_module(E)
sys.argv = _argv
pynifly = E.pynifly


def weapons() -> dict:
    """model (lower case) -> (anim type, warhammer?, first EDID)"""
    out = {}
    for esm in PLUGINS:
        p = DATA / esm
        if not p.exists():
            continue
        data = p.read_bytes()
        for _t, _fl, _fid, _h, body in L.iter_records(data, {b"WEAP"}):
            subs = L.subrecords(body)
            d = dict(subs)
            m = d.get(b"MODL", b"").rstrip(b"\0").decode("cp1252").lower().replace("/", "\\")
            if not m or m in out:
                continue
            dn = d.get(b"DNAM", b"")
            kw = d.get(b"KWDA", b"")
            kws = set(struct.unpack(f"<{len(kw) // 4}I", kw)) if kw else set()
            out[m] = (dn[0] if dn else 1, KW_WARHAMMER in kws, L.edid(subs))
    return out


class Archives:
    def __init__(self):
        self.index = {}
        for bsa in sorted(DATA.glob("Skyrim - *.bsa")) + sorted(DATA.glob("Update.bsa")) + sorted(DATA.glob("cc*.bsa")):
            if bsa.name.startswith("Skyrim - ") and "Meshes" not in bsa.name and "Textures" not in bsa.name:
                continue
            f, entries, comp, embed = B.read_bsa(bsa)
            for e in entries:
                self.index.setdefault((e[0] + "\\" + e[3]).lower(), (f, e, comp, embed))
        print(f"archives: {len(self.index)} files indexed")

    def get(self, path: str) -> bytes | None:
        loose = DATA / path
        if loose.exists():
            return loose.read_bytes()
        hit = self.index.get(path.lower())
        return B.extract(*hit) if hit else None


_TEX = {}


def texture(arc: Archives, path: str) -> np.ndarray:
    key = path.lower().replace("/", "\\")
    if not key.startswith("textures\\"):
        key = "textures\\" + key
    if key not in _TEX:
        raw = arc.get(key)
        img = None
        if raw:
            try:
                img = np.asarray(Image.open(BytesIO(raw)).convert("RGBA"), np.float32) / 255
            except Exception as ex:  # an unsupported DDS format: flat grey
                print(f"  texture {key}: {ex}")
        _TEX[key] = img if img is not None else np.full((4, 4, 4), 0.6, np.float32)
    return _TEX[key]


SKIP_SHAPE = ("scb", "scabbard", "sheath", "quiver", "arrow", "blood")  # blood: hidden splatter overlays


def meshes(arc: Archives, model: str, tmp: Path) -> list:
    raw = arc.get("meshes\\" + model)
    if not raw:
        return []
    f = tmp / "w.nif"
    f.write_bytes(raw)
    out = []
    nif = pynifly.NifFile(str(f))
    for s in nif.shapes:
        name = (s.name or "").lower()
        if any(k in name for k in SKIP_SHAPE):
            continue
        par = s.parent
        skip = False
        while par is not None:  # anything under the scabbard node
            if any(k in (par.name or "").lower() for k in SKIP_SHAPE):
                skip = True
                break
            par = getattr(par, "parent", None)
        if skip or not s.verts or not s.tris:
            continue
        p = np.asarray(s.verts, float)
        xf = s.transform
        try:
            R = np.asarray(xf.rotation, float).reshape(3, 3)
            p = (R @ p.T).T * float(xf.scale) + np.asarray(xf.translation, float)
        except Exception:
            pass
        n = np.asarray(s.normals, float) if s.normals else np.zeros_like(p)
        diff = s.textures.get("Diffuse", "") if s.textures else ""
        tex = texture(arc, diff) if diff else np.full((4, 4, 4), 0.6, np.float32)
        mode = "opaque"
        if s.has_alpha_property:
            mode = "cutout" if s.alpha_property.properties.flags & (1 << 9) else "blend"
        uv = np.asarray(s.uvs, float) if s.uvs else np.zeros((len(p), 2))
        out.append(dict(pos=p, nrm=n, uv=uv, idx=np.asarray(s.tris, int), tex=tex, mode=mode, glow=False))
    return out


def view_matrix(ms: list) -> np.ndarray:
    """Look at the weapon's flat (its thinnest axis toward the camera), long axis turned to the diagonal."""
    allp = np.vstack([m["pos"] for m in ms])
    ext = allp.max(0) - allp.min(0)
    long_ax = int(np.argmax(ext))
    thin = int(np.argmin(ext))
    third = 3 - long_ax - thin
    base = np.zeros((3, 3))
    base[0, third] = 1.0   # screen x
    base[1, long_ax] = 1.0  # screen up = the weapon's length
    base[2, thin] = 1.0    # toward the camera
    if np.linalg.det(base) < 0:
        base[0] *= -1
    a = np.radians(-45.0)  # long axis to the upper right
    rz = np.array([[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]])
    return rz @ base


def render_icon(ms: list) -> Image.Image:
    size = CELL * SS
    v = view_matrix(ms)
    img = E.render(ms, v, size=(size, size))
    # E.render paints a background: rebuild alpha from where it drew (background colour is exact)
    bg = np.array([0.20, 0.22, 0.26], np.float32)
    alpha = (np.abs(img - bg).max(axis=2) > 1e-4).astype(np.float32)
    rgb = np.clip(np.power(np.clip(img, 0, 1), 0.75) * 1.2, 0, 1)  # brighter: icons, not a lit scene
    # thin dark outline (OoT's icons): alpha dilated by 2 px under the drawing
    a8 = Image.fromarray((alpha * 255).astype(np.uint8))
    from PIL import ImageFilter
    halo = np.asarray(a8.filter(ImageFilter.MaxFilter(5)), np.float32) / 255
    out = np.zeros((size, size, 4), np.float32)
    out[..., :3] = rgb * alpha[..., None] + np.array([0.08, 0.06, 0.04]) * (halo - alpha).clip(0, 1)[..., None]
    out[..., 3] = np.maximum(alpha, halo * 0.9)
    im = Image.fromarray((out * 255).astype(np.uint8), "RGBA")
    return im.resize((CELL, CELL), Image.LANCZOS)


def main():
    limit = int(sys.argv[sys.argv.index("--limit") + 1]) if "--limit" in sys.argv else None
    only = sys.argv[sys.argv.index("--only") + 1].lower() if "--only" in sys.argv else None
    weaps = weapons()
    print(f"{len(weaps)} weapon models")
    arc = Archives()
    PREVIEW.mkdir(parents=True, exist_ok=True)
    icons, failed = {}, []
    todo = [m for m in sorted(weaps) if (only is None or only in m)][:limit]
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        for i, m in enumerate(todo):
            try:
                ms = meshes(arc, m, tmp)
                if not ms:
                    failed.append((m, "no meshes"))
                    continue
                icons[m] = render_icon(ms)
                if i % 20 == 0:
                    print(f"  {i + 1}/{len(todo)} {m}")
            except Exception as ex:
                failed.append((m, f"{ex.__class__.__name__}: {ex}"))
    # type fallbacks: the representative model's icon, else the first model of that type
    types = {}
    for m, (anim, hammer, _e) in weaps.items():
        name = "warhammer" if anim == 6 and hammer else ANIM.get(anim, "sword")
        types.setdefault(name, []).append(m)
    type_icon = {}
    for name, ms in types.items():
        pick = TYPE_MODEL.get(name)
        if pick not in icons:
            pick = next((m for m in sorted(ms) if m in icons and "1stperson" not in m), None)
        if pick:
            type_icon[name] = pick
    # sheet
    keys = sorted(icons)
    cols = int(np.ceil(np.sqrt(len(keys))))
    side = 1 << int(np.ceil(np.log2(max(cols * CELL, CELL))))
    cols = side // CELL
    sheet = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    rects = {}
    for k, m in enumerate(keys):
        x, y = (k % cols) * CELL, (k // cols) * CELL
        sheet.paste(icons[m], (x, y))
        rects[m] = (x, y, CELL, CELL)
    OUT_DDS.parent.mkdir(parents=True, exist_ok=True)
    E.save_dds(np.asarray(sheet, np.float32) / 255, OUT_DDS, True)
    lines = [f"{m}\t{x} {y} {w} {h}" for m, (x, y, w, h) in rects.items()]
    lines += [f"type\t{n}\t{' '.join(map(str, rects[m]))}" for n, m in sorted(type_icon.items())]
    OUT_TXT.parent.mkdir(parents=True, exist_ok=True)
    OUT_TXT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    sheet.save(PREVIEW / "sheet.png")
    print(f"{len(icons)} icons, {side}x{side} sheet -> {OUT_DDS}; index {OUT_TXT}")
    print("type icons:", {n: m for n, m in sorted(type_icon.items())})
    if failed:
        print(f"{len(failed)} failed:", failed[:20])


if __name__ == "__main__":
    main()
