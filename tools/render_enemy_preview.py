"""Renders of the remake's enemies as the plugin shows them (user, 2026-11-29: "let me see renders of these enemies
too"): each exported NIF (tools/export_enemy_nifs.py) skinned on the CPU, posed from its baked clips
(SKSE\\Plugins\\OoTBridgeEnemy_<key>.bin, tools/bake_enemy_anims.py) the way src/oot_enemies.inl poses it (clip
locals, translation x 70, bind locals for bones a clip leaves alone), drawn with export_item_nifs.render (software
z-buffer, its textures). So a bad export, a bad bake or a bad bone order shows here before Skyrim does.

    python -I tools/render_enemy_preview.py [--only <key>[,<key>]] [--variants]
out: work/renders/enemies/<key>.png (idle / walk / attack / death, front three-quarter), work/renders/enemies/all.png
(every enemy in its idle pose), with --variants also work/renders/enemies/variants.png.
"""
from __future__ import annotations

import importlib.util
import json
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
ARGV = list(sys.argv[1:])
sys.argv = [sys.argv[0]]
spec = importlib.util.spec_from_file_location("ei", ROOT / "tools" / "export_item_nifs.py")
EI = importlib.util.module_from_spec(spec)
spec.loader.exec_module(EI)
pynifly = EI.pynifly
MESH_DIR = ROOT / "mod" / "meshes" / "oot" / "enemies"
PLUGINS = ROOT / "mod" / "SKSE" / "Plugins"
CFG = PLUGINS / "OoTBridgeEnemies.json"
OUT = ROOT / "work" / "renders" / "enemies"
UNITS = 70.0
TILE = 360
VIEW = EI.rot_x(12) @ EI.rot_y(-35)  # a front three-quarter view, a little from above


def mat(tb) -> np.ndarray:
    m = np.eye(4)
    m[:3, :3] = np.array([[tb.rotation[r][c] for c in range(3)] for r in range(3)]) * tb.scale
    m[:3, 3] = [tb.translation[i] for i in range(3)]
    return m


def read_bin(key: str) -> tuple[list[str], dict]:
    b = (PLUGINS / f"OoTBridgeEnemy_{key}.bin").read_bytes()
    assert b[:4] == b"OENM"
    _, nb, nc = struct.unpack_from("<3I", b, 4)
    off = 16
    bones = [b[off + 32 * i: off + 32 * i + 32].split(b"\0")[0].decode() for i in range(nb)]
    off += 32 * nb
    clips = {}
    for _ in range(nc):
        name = b[off:off + 32].split(b"\0")[0].decode()
        frames, fps, speed = struct.unpack_from("<Iff", b, off + 32)
        off += 44
        n = frames * nb * 12
        clips[name] = dict(frames=frames, fps=fps, speed=speed,
                           data=np.frombuffer(b, np.float32, n, off).reshape(frames, nb, 12))
        off += n * 4
    return bones, clips


def first_clip(spec) -> list[str]:
    alt = spec[0] if isinstance(spec, list) else spec
    return alt.split("+")


class Model:
    def __init__(self, nif: Path):
        self.f = pynifly.NifFile(str(nif))
        self.nodes = self.f.nodes
        self.bind = {n: mat(o.transform) for n, o in self.nodes.items()}
        self.parent = {n: (o.parent.name if o.parent else None) for n, o in self.nodes.items()}
        self.shapes = []
        for s in self.f.shapes:
            tex = np.asarray(Image.open(ROOT / "mod" / s.textures["Diffuse"]).convert("RGBA"), np.float32) / 255
            if s.textures.get("Glow"):  # glowing eyes: the glow map added, as the game's glow shader does
                g = Image.open(ROOT / "mod" / s.textures["Glow"]).convert("RGB").resize((tex.shape[1], tex.shape[0]))
                tex = tex.copy()
                tex[..., :3] = np.clip(tex[..., :3] + np.asarray(g, np.float32) / 255 * 0.85, 0, 1)
            mode = "opaque"
            if s.has_alpha_property:
                mode = "cutout" if s.alpha_property.properties.flags & (1 << 9) else "blend"
            glow = bool(s.shader.properties.Shader_Flags_1 & EI.SF1_OWN_EMIT)
            emis = np.array(list(s.shader.properties.Emissive_Color)[:3]) * s.shader.properties.Emissive_Mult
            weights = [(bn, mat(s.get_shape_skin_to_bone(bn)), np.array([a for a, _ in w]),
                        np.array([c for _, c in w])[:, None]) for bn, w in s.bone_weights.items()]
            self.shapes.append(dict(v=np.array(s.verts, float), n=np.array(s.normals, float) if s.normals else None,
                                    uv=np.asarray(s.uvs, float), idx=np.asarray(s.tris, int), tex=tex, mode=mode,
                                    glow=glow and mode != "opaque", emis=emis, g2s=mat(s.global_to_skin),
                                    weights=weights))

    def world(self, local: dict) -> dict:
        W: dict = {}

        def get(n):
            if n in W:
                return W[n]
            p = self.parent.get(n)
            W[n] = local[n] if p is None or p not in self.nodes else get(p) @ local[n]
            return W[n]

        for n in self.nodes:
            get(n)
        return W

    def meshes(self, W: dict) -> list:
        out = []
        for s in self.shapes:
            v, acc = s["v"], np.zeros_like(s["v"])
            nacc = np.zeros_like(v)
            for bn, s2b, idx, w in s["weights"]:
                M = W[bn] @ s2b @ s["g2s"]
                acc[idx] += w * (v[idx] @ M[:3, :3].T + M[:3, 3])
                if s["n"] is not None:
                    nacc[idx] += w * (s["n"][idx] @ M[:3, :3].T)
            nacc /= np.maximum(np.linalg.norm(nacc, axis=1, keepdims=True), 1e-9)
            tex = s["tex"]
            if s["emis"].any():  # self-lit variants: their glow added, as the game's emissive does
                tex = tex.copy()
                tex[..., :3] = np.clip(tex[..., :3] + s["emis"] * 0.5, 0, 1)
            out.append(dict(pos=acc / UNITS, nrm=nacc, uv=s["uv"], idx=s["idx"], tex=tex, mode=s["mode"],
                            glow=s["glow"]))
        return out


def posed(model: Model, bones: list[str], clip: dict, t: float) -> list:
    f = int(np.clip(round(t * clip["fps"]), 0, clip["frames"] - 1))
    local = dict(model.bind)
    for bi, b in enumerate(bones):
        if b not in local:
            continue
        m = clip["data"][f, bi]
        if np.isnan(m[9]):
            continue
        L = np.eye(4)
        L[:3, :3] = m[:9].reshape(3, 3)
        L[:3, 3] = m[9:] * UNITS
        local[b] = L
    return model.meshes(model.world(local))


def background() -> np.ndarray:
    y = np.linspace(0, 1, TILE)[:, None, None]
    top, bot = np.array([0.12, 0.15, 0.20]), np.array([0.04, 0.05, 0.07])
    return np.broadcast_to(top * (1 - y) + bot * y, (TILE, TILE, 3)).astype(np.float32).copy()


def tile(meshes: list, title: str, fit=None) -> Image.Image:
    img = EI.render(meshes, VIEW, size=(TILE, TILE), fit=fit)
    base = np.array([0.20, 0.22, 0.26], np.float32)
    hit = np.abs(img - base).sum(-1) > 1e-4
    out = background()
    out[hit] = img[hit]
    im = Image.fromarray((np.clip(out, 0, 1) * 255).astype(np.uint8))
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, TILE, 18], fill=(0, 0, 0))
    d.text((6, 3), title, fill=(235, 235, 235))
    return im


def fit_of(meshes_list: list) -> tuple:
    pts = np.vstack([m["pos"] for ms in meshes_list for m in ms]) @ VIEW.T
    lo, hi = pts.min(0), pts.max(0)
    return lo, hi


def sheet(tiles: list, cols: int) -> Image.Image:
    rows = (len(tiles) + cols - 1) // cols
    im = Image.new("RGB", (cols * TILE, rows * TILE), (8, 9, 12))
    for i, t in enumerate(tiles):
        im.paste(t, ((i % cols) * TILE, (i // cols) * TILE))
    return im


def main() -> None:
    cfg = json.loads(CFG.read_text())["enemies"]
    only = ARGV[ARGV.index("--only") + 1].split(",") if "--only" in ARGV else list(cfg)
    OUT.mkdir(parents=True, exist_ok=True)
    idle_tiles, var_tiles = [], []
    for key in only:
        if not (MESH_DIR / f"{key}.nif").exists() or not (PLUGINS / f"OoTBridgeEnemy_{key}.bin").exists():
            print(f"{key}: not exported / baked yet; skipped")
            continue
        roles = cfg[key]["roles"]
        bones, clips = read_bin(key)
        model = Model(MESH_DIR / f"{key}.nif")
        shots = []
        for role, at in (("idle", 0.5), ("walk", 0.3), ("attack", 0.7), ("die", 1.0)):
            if role not in roles:
                continue
            seq = first_clip(roles[role])
            c = seq[-1] if role == "die" else seq[0]
            clip = clips[c]
            dur = (clip["frames"] - 1) / clip["fps"]
            ms = posed(model, bones, clip, dur * at)
            for m in ms:  # the plugin's lift (the Skulltula hangs below its origin)
                m["pos"] = m["pos"] + np.array([0.0, cfg[key].get("lift", 0.0), 0.0])
            shots.append((f"{key} - {role} ({c})", ms))
        fit = fit_of([m for t, m in shots if " die " not in t])  # a death may sink far (the Poe's): its own frame
        tiles = [tile(m, t, None if " die " in t else fit) for t, m in shots]
        sheet(tiles, len(tiles)).save(OUT / f"{key}.png")
        idle_tiles.append(tiles[0])
        print(f"{key}: {len(tiles)} poses -> {OUT / (key + '.png')}")
        if "--variants" in ARGV:
            info = json.loads((MESH_DIR / f"{key}.json").read_text())
            idle = clips[first_clip(roles["idle"])[0]]
            for vn in info.get("variants", []):
                vm = Model(MESH_DIR / f"{key}_{vn}.nif")
                ms = posed(vm, bones, idle, (idle["frames"] - 1) / idle["fps"] * 0.5)
                var_tiles.append(tile(ms, f"{key} / {vn}"))
    if idle_tiles and "--only" not in ARGV:
        sheet(idle_tiles, 6).save(OUT / "all.png")
        print("->", OUT / "all.png")
    if var_tiles:
        sheet(var_tiles, 6).save(OUT / "variants.png")
        print("->", OUT / "variants.png")


if __name__ == "__main__":
    main()
