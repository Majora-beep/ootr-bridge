"""Write Epona (the remake's adult Epona, Model/Animal_Horse_Epona_Adult.bfres) as a Skyrim SE NIF, keeping her own
skeleton, for the summoned Epona (src/epona_horse.inl; user, 2026-11-29: "port epona from the oot remake into skyrim,
and make epona summonable when playing eponas song").

Input: exported/Animal_Horse_Epona_Adult.Animal_Horse_Epona_Adult/Animal_Horse_Epona_Adult.dae (+ PNGs), made by
    tools/build_assets.py (steps extract + models), or by hand:
    powershell -File tools/bfres2dae/run.ps1 Model/Animal_Horse_Epona_Adult.Animal_Horse_Epona_Adult.bfres
Same route as Navi (export_navi_nif.py) and Link: DAE geometry, skin weights, inverse binds and joint tree written with
PyNifly's low-level API; every bone node keeps her bind transform and name, so the plugin can set each node's local
transform from her sampled OoT animations (tools/bake_epona_anims.py). Axes stay OoT's (Y up, +Z forward); lengths are
Skyrim units (metres x 70). The plugin hangs the NIF on a Skyrim horse whose own body it hides.

Shapes are lit (BSLightingShaderProperty copied from Link's lit cloth shader), one per material and bone group (a
shape keeps at most MAX_BONES bones; her body has 92). Hair cards (mane, tail, fetlocks), eyelashes and the eye shadow
are alpha-tested cut-outs. Left out: Mt_Eye_Outer (the remake's glossy cornea overlay) and Mt_EyeShadow
(a red-channel shading mask for the remake's shader, not a colour: drawn as-is it painted her eyes red).

    python -I tools/export_epona_nif.py [--slim 0.9]
--slim: her width (side to side) x this, round her middle (user, 2026-11-29: "she looks a little thicker/wider than
she should" -> "go forward with making epona a bit slimmer"). Only the mesh is narrowed (positions x, normals
re-normalised); her skeleton, its bind pose and her clips stay the remake's, so every clip and the cloth setup still
fit. A leg's mesh sits a few cm inside its bone; legs swing fore and aft, which keeps that offset. 1 = her own width.
out: mod/meshes/oot/epona/epona.nif (+ epona.json: shapes, joints), mod/textures/oot/epona/*.dds
"""
from __future__ import annotations

import importlib.util
import json
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("naviexp", ROOT / "tools" / "export_navi_nif.py")
NV = importlib.util.module_from_spec(spec)
spec.loader.exec_module(NV)  # joints(), and through it Link's exporter (LX): read_dae, xform_buf, split_by_bones
LX = NV.LX
pynifly, PynBufferTypes, TransformBuf = LX.pynifly, LX.PynBufferTypes, LX.TransformBuf

NAME = "Animal_Horse_Epona_Adult"
SRC = ROOT / "exported" / f"{NAME}.{NAME}"
DAE = SRC / f"{NAME}.dae"
OUT = ROOT / "mod" / "meshes" / "oot" / "epona" / "epona.nif"
TEX_DIR = ROOT / "mod" / "textures" / "oot" / "epona"
TEX_PREFIX = "textures\\oot\\epona\\"
UNITS = LX.UNITS
MAX_BONES = 60
SLIM = 0.9  # default for --slim

# material -> albedo, normal (PNG names in SRC, without .png), cut-out, tint for a greyscale/missing albedo
MATERIALS = {
    "Mt_Body":       dict(alb="Mt_Body_Animal_Horse_Epona_Adult_Alb", nrm="Mt_Body_Animal_Horse_Epona_Adult_Nrm",
                          ao="Mt_Body_Animal_Horse_Epona_Adult_AO"),
    "Mt_DetailHair": dict(alb="Mt_Hair_Animal_Horse_Epona_Adult_Alb", nrm="Mt_Hair_Animal_Horse_Epona_Adult_Nrm",
                          cutout=True),
    "Mt_Hair":       dict(alb="Mt_Hair_Animal_Horse_Epona_Adult_Alb", nrm="Mt_Hair_Animal_Horse_Epona_Adult_Nrm",
                          cutout=True),
    "Mt_LegHair":    dict(alb="Mt_LegHair_Animal_Horse_Epona_Adult_Alb", nrm="Mt_Hair_Animal_Horse_Epona_Adult_Nrm",
                          cutout=True),
    "Mt_Hooves":     dict(alb="Horse_Hooves_CmnTex_Chara_Horse_Hooves_Alb",
                          nrm="Horse_Hooves_CmnTex_Chara_Horse_Hooves_Nrm", ao="Horse_Hooves_CmnTex_Chara_Horse_Hooves_AO"),
    "Mt_Saddle":     dict(alb="Horse_Saddle_CmnTex_Chara_Horse_Saddle_Alb",
                          nrm="Horse_Saddle_CmnTex_Chara_Horse_Saddle_Nrm", ao="Horse_Saddle_CmnTex_Chara_Horse_Saddle_AO"),
    "Mt_Teeth":      dict(alb="Horse_Teeth_CmnTex_Chara_Horse_Teeth_Alb", nrm="Horse_Teeth_CmnTex_Chara_Horse_Teeth_Nrm"),
    "Mt_Eye_Inner":  dict(alb="Eye_Inner_Iris_CmnTex_Chara_Eye_Alb", nrm="Eye_Inner_Flatten_CmnTex_Chara_Eye_Nrm",
                          tint=(0.16, 0.09, 0.05)),  # a horse's eye: dark brown all over
    "Mt_Eyelash":    dict(alb="Eyelash_CmnTex_Chara_Alb", nrm="Eyelash_CmnTex_Chara_Nrm", cutout=True,
                          tint=(0.12, 0.08, 0.06)),
}
HAIR_FALLBACK = (0.93, 0.89, 0.80)  # her white-blond mane, when the hair albedo is missing


def load(name: str | None) -> np.ndarray | None:
    p = SRC / f"{name}.png" if name else None
    if not p or not p.exists():
        return None
    return np.asarray(Image.open(p).convert("RGBA")).astype(np.float32) / 255


def save_dds(arr: np.ndarray, path: Path, alpha: bool) -> None:
    im = Image.fromarray((np.clip(arr, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")
    im.save(path, pixel_format="DXT5" if alpha else "DXT1")


def textures() -> dict:
    """<mat>_d.dds (albedo x AO, alpha = cut-out) and <mat>_n.dds (blue rebuilt; alpha = a little specular)."""
    TEX_DIR.mkdir(parents=True, exist_ok=True)
    out = {}
    for mat, o in MATERIALS.items():
        alb = load(o.get("alb"))
        if alb is None:
            print(f"  {mat}: no albedo ({o.get('alb')}), flat colour")
            alb = np.ones((8, 8, 4), np.float32)
            alb[..., :3] = HAIR_FALLBACK if "Hair" in mat else (0.5, 0.5, 0.5)
        rgb = alb[..., :3]
        if o.get("tint"):
            grey = rgb.mean(-1, keepdims=True)
            rgb = np.clip(grey / max(float(grey.max()), 1e-3), 0, 1) * np.array(o["tint"], np.float32)
        ao = load(o.get("ao"))
        if ao is not None:
            a = np.asarray(Image.fromarray((ao[..., 0] * 255).astype(np.uint8)).resize(
                (rgb.shape[1], rgb.shape[0]), Image.BILINEAR)).astype(np.float32) / 255
            rgb = rgb * (0.35 + 0.65 * a[..., None])
        cut = bool(o.get("cutout"))
        save_dds(np.dstack([rgb, alb[..., 3] if cut else np.ones(rgb.shape[:2], np.float32)]), TEX_DIR / f"{mat}_d.dds",
                 cut)
        nrm = load(o.get("nrm"))
        if nrm is None:
            nrm = np.zeros((8, 8, 4), np.float32)
            nrm[..., :2] = 0.5
        n = nrm.copy()
        xy = nrm[..., :2] * 2 - 1
        n[..., 2] = (np.sqrt(np.clip(1 - (xy ** 2).sum(-1), 0, 1)) + 1) / 2  # two-channel source: rebuild blue
        n[..., 3] = 0.25 if mat in ("Mt_Saddle", "Mt_Hooves", "Mt_Eye_Inner") else 0.08
        save_dds(n, TEX_DIR / f"{mat}_n.dds", True)
        out[mat] = dict(diffuse=f"{mat}_d.dds", normal=f"{mat}_n.dds", cutout=cut)
    return out


def main() -> None:
    import sys
    slim = float(sys.argv[sys.argv.index("--slim") + 1]) if "--slim" in sys.argv else SLIM
    OUT.parent.mkdir(parents=True, exist_ok=True)
    tex = textures()
    LX.DAE = DAE
    NV.DAE = DAE
    geoms, skins = LX.read_dae()
    for g in geoms.values():  # narrower side to side (OoT x), the whole model about her middle
        g["pos"] = g["pos"] * np.array([slim, 1.0, 1.0])
        n = g["nrm"] * np.array([1.0 / slim, 1.0, 1.0])  # normals: inverse-transpose of the squeeze
        g["nrm"] = n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    print(f"width x{slim:.2f}")
    skel = NV.joints()
    names = [j["name"] for j in skel]
    index = {n: i for i, n in enumerate(names)}

    tmpl = pynifly.NifFile(str(LX.TEMPLATE))
    by_name = {s.name: s for s in tmpl.shapes}
    lit_tmpl = by_name["Link_Angin_Hood_B"]
    alpha_tmpl = next((s for s in tmpl.shapes if s.has_alpha_property), None)

    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(OUT))
    for j in skel:
        nif.add_node(j["name"], LX.xform_buf(j["local"]), names[j["parent"]] if j["parent"] >= 0 else None)

    report = []
    for gid, g in geoms.items():
        mat = g["material"]
        if mat not in tex:
            print("skip", g["name"], mat)
            continue
        sk = skins[gid]
        nv = len(g["pos"])
        W = np.zeros((nv, len(sk["names"])))
        k = 0
        for vi, n in enumerate(sk["vcount"]):
            for _ in range(n):
                row = sk["v"][k]
                W[vi, row[sk["joff"]]] += sk["wvals"][row[sk["woff"]]]
                k += 1
        order = np.argsort(-W, axis=1)
        keep = np.zeros_like(W, bool)
        np.put_along_axis(keep, order[:, :4], True, axis=1)
        W = np.where(keep, W, 0.0)
        W /= np.maximum(W.sum(axis=1, keepdims=True), 1e-9)
        groups = LX.split_by_bones(g["tris"], W, MAX_BONES)
        for gi, tri_ids in enumerate(groups):
            tris_all = g["tris"][tri_ids]
            vids = np.unique(tris_all)
            remap = np.full(nv, -1, np.int64)
            remap[vids] = np.arange(len(vids))
            tris = remap[tris_all]
            Wg = W[vids]
            used = [b for b in range(len(sk["names"])) if (Wg[:, b] > 0).any()]
            shape_name = f"Epona_{mat[3:]}" + (f"_{gi}" if len(groups) > 1 else "")
            props = pynifly.NiShapeBuf()
            props.bufType = PynBufferTypes.BSTriShapeBufType
            sh = nif.createShapeFromData(shape_name, [tuple(v) for v in (g["pos"][vids] * UNITS).tolist()],
                                         [tuple(t) for t in tris.tolist()],
                                         [(u, 1.0 - v) for u, v in g["uv"][vids]],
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
            for f, _ in type(lit_tmpl.shader.properties)._fields_:
                setattr(sh.shader.properties, f, getattr(lit_tmpl.shader.properties, f))
            p = sh.shader.properties
            p.Shader_Flags_1 &= ~(NV.SF1_MODEL_SPACE_NORMALS | NV.SF1_OWN_EMIT)
            if tex[mat]["cutout"]:
                p.Shader_Flags_2 |= NV.SF2_DOUBLE_SIDED
            for i in range(3):
                p.Emissive_Color[i] = 0.0
            p.Emissive_Mult = 0.0
            p.Glossiness = 40.0 if mat in ("Mt_Saddle", "Mt_Eye_Inner") else 12.0
            sh.shader.name = shape_name
            sh.save_shader_attributes()
            sh.set_texture("Diffuse", TEX_PREFIX + tex[mat]["diffuse"])
            sh.set_texture("Normal", TEX_PREFIX + tex[mat]["normal"])
            if tex[mat]["cutout"]:
                sh.has_alpha_property = True
                if alpha_tmpl is not None:
                    sh.alpha_property.properties.flags = alpha_tmpl.alpha_property.properties.flags
                else:
                    sh.alpha_property.properties.flags = 1 << 9  # alpha test on
                sh.alpha_property.properties.threshold = 128
                sh.save_alpha_property()
            report.append({"name": shape_name, "verts": len(vids), "tris": len(tris), "bones": len(used)})
            print(f"{shape_name}: {len(vids)} verts, {len(tris)} tris, {len(used)} bones")
    nif.save()
    pts = np.vstack([g["pos"] for g in geoms.values()])
    OUT.with_suffix(".json").write_text(json.dumps({
        "shapes": report, "joints": names, "slim": slim,
        "bounds_m": [pts.min(0).round(3).tolist(), pts.max(0).round(3).tolist()],
        "saddle_m": skel[index["Saddle_Root"]]["world"][:3, 3].round(3).tolist() if "Saddle_Root" in index else None,
    }, indent=1))
    print("wrote", OUT)


if __name__ == "__main__":
    main()
