"""Bake the remake's enemy clips into small binaries the plugin plays on the enemy NIFs (src/oot_enemies.inl; user,
2026-11-29: "replace the custom enemies in relics of hyrule with their oot counterpart from the remake? feel free to use
the oot animations if you can").

Which clips: every clip named in a role of mod/SKSE/Plugins/OoTBridgeEnemies.json ("A+B" sequences split, lists
expanded). They are sampled with AnimSample.exe (Switch Toolbox's own FSKA evaluator) from the enemy's animation files
(tools/export_enemy_nifs.py ENEMIES: the Gibdo takes the ReDead's, the Blue Tektite the Red's).

    python -I tools/bake_enemy_anims.py [--only <key>[,<key>]]     (after export_enemy_nifs.py)
out: mod/SKSE/Plugins/OoTBridgeEnemy_<key>.bin, work/enemy_anims/<key>.json (the samples)

Tracks as in bake_scrub_anims.py ("<bone>|EULER": [px py pz, rx ry rz, ...], Rz * Ry * Rx, metres, OoT axes). The
remake's enemy clips are in place: their "Root" never moves (the actor's position does the travelling), so "Root" is
not written and the plugin places the model. Each loop's ground speed is measured from its feet instead (FK of the
clip; the lowest bones while they are planted), so the plugin can time a walk to the Skyrim actor's real speed.
File (little-endian): "OENM", u32 version 1, u32 bones, u32 clips, bones x char[32] names, then per clip: char[32]
name, u32 frames, f32 fps, f32 speed (m/s; 0 = not a ground loop, or "measure": false for hoppers and floaters), frames x bones x 12 f32 (rotation 3x3 row-major
for column vectors, then translation in metres; NaN translation = the bone's bind pose).
"""
from __future__ import annotations

import importlib.util
import json
import struct
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
CFG = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeEnemies.json"
MESH_DIR = ROOT / "mod" / "meshes" / "oot" / "enemies"
OUT_DIR = ROOT / "mod" / "SKSE" / "Plugins"
WORK = ROOT / "work" / "enemy_anims"
EXTRACTED = ROOT / "extracted"
EXPORTED = ROOT / "exported"
STB = ROOT / "tools" / "dl-switchtoolbox" / "SwitchToolbox"
NS = {"c": "http://www.collada.org/2005/11/COLLADASchema"}
FPS = 30.0
SKIP_BONES = {"Root"}


def euler_xyz(rx: float, ry: float, rz: float) -> np.ndarray:
    cx, sx, cy, sy, cz, sz = np.cos(rx), np.sin(rx), np.cos(ry), np.sin(ry), np.cos(rz), np.sin(rz)
    Rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    Ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    Rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return Rz @ Ry @ Rx


def clips_of(roles: dict) -> list[str]:
    out: list[str] = []
    for v in roles.values():
        for alt in (v if isinstance(v, list) else [v]):
            for c in alt.split("+"):
                if c and c not in out:
                    out.append(c)
    return out


def dae_locals(model: str) -> dict[str, tuple[str | None, np.ndarray]]:
    """bone -> (parent, bind local 4x4) from the exported DAE's Armature."""
    dae = EXPORTED / model / f"{model.split('.', 1)[1]}.dae"
    arm = ET.parse(dae).getroot().find(".//c:node[@id='Armature']", NS)
    out: dict[str, tuple[str | None, np.ndarray]] = {}

    def walk(node, parent):
        for ch in node.findall("c:node", NS):
            if ch.get("type") != "JOINT":
                continue
            out[ch.get("name")] = (parent, np.array(ch.find("c:matrix", NS).text.split(), float).reshape(4, 4))
            walk(ch, ch.get("name"))

    walk(arm, None)
    return out


def ground_speed(frames: int, mats: dict[str, np.ndarray], skel: dict) -> float:
    """m/s of a loop from its planted feet: world positions by FK, the 4 lowest bones, their forward (+Z) speed in the
    frames they sit within 3 cm of their lowest point. 0 when nothing is planted (flyers, floaters)."""
    order = list(skel)  # parents first (DAE walk order)
    pos = {b: np.zeros((frames, 3)) for b in order}
    for f in range(frames):
        world: dict[str, np.ndarray] = {}
        for b in order:
            parent, bind = skel[b]
            local = mats[b][f] if b in mats else bind
            world[b] = local if parent is None else world[parent] @ local
            pos[b][f] = world[b][:3, 3]
    low = sorted(order, key=lambda b: pos[b][:, 1].mean())[:4]
    speeds = []
    for b in low:
        y, z = pos[b][:, 1], pos[b][:, 2]
        planted = y < y.min() + 0.03
        dz = np.abs(np.diff(z)) * FPS
        ok = planted[1:] & planted[:-1]
        if ok.sum() >= 3 and y.min() < 0.15:
            speeds.append(float(np.median(dz[ok])))
    if not speeds:
        return 0.0
    v = float(np.median(speeds))
    return v if 0.2 < v < 12.0 else 0.0


def bake(key: str, roles: dict, measure: bool = True) -> None:
    info = json.loads((MESH_DIR / f"{key}.json").read_text())
    want = clips_of(roles)
    WORK.mkdir(parents=True, exist_ok=True)
    data: dict = {}
    rx = "^(" + "|".join(want) + ")$"
    for f in info["anims"]:
        out = WORK / f"{key}_{f.split('.')[0]}.json"
        subprocess.run([str(STB / "AnimSample.exe"), str(EXTRACTED), str(out), rx, f"Model/{f}"], cwd=STB,
                       stdout=subprocess.DEVNULL, check=True)
        for c, v in json.loads(out.read_text()).items():
            data.setdefault(c, v)
    lost = [c for c in want if c not in data]
    if lost:
        raise SystemExit(f"{key}: clips not in {info['anims']}: {lost}")
    joints = info["joints"]
    bones = sorted({k.split("|")[0] for c in want for k in data[c]["bones"]} - SKIP_BONES)
    bones = [b for b in bones if b in joints]
    skel = dae_locals(info["model"])
    loops = {roles.get(r) for r in ("idle", "walk", "run", "combat_idle") if isinstance(roles.get(r), str)}
    out = bytearray(b"OENM" + struct.pack("<3I", 1, len(bones), len(want)))
    walk_v = 0.0
    for b in bones:
        out += b.encode()[:31].ljust(32, b"\0")
    for name in want:
        a = data[name]
        tracks = {k.split("|")[0]: (k.split("|")[1], np.array(v, np.float64)) for k, v in a["bones"].items()}
        frames = min(len(t) for _, t in tracks.values())
        mats: dict[str, np.ndarray] = {}
        for b, (kind, t) in tracks.items():
            if kind != "EULER":
                raise SystemExit(f"{key}/{name}/{b}: rotation type {kind} not handled")
            m = np.zeros((frames, 4, 4))
            for f in range(frames):
                m[f, :3, :3] = euler_xyz(*t[f, 3:6])
                m[f, :3, 3] = t[f, :3]
                m[f, 3, 3] = 1
            mats[b] = m
        speed = ground_speed(frames, mats, skel) if measure and name in loops and \
            name in (roles.get("walk"), roles.get("run")) else 0.0
        if name == roles.get("walk") and speed:
            walk_v = speed
        if name == roles.get("run") and name != roles.get("walk") and walk_v and speed < walk_v:
            speed = walk_v * 1.75  # a run measured slower than the walk: the planted-foot pick missed it
        block = np.zeros((frames, len(bones), 12), np.float32)
        for bi, b in enumerate(bones):
            if b not in mats:
                block[:, bi, :9] = np.eye(3).reshape(-1)
                block[:, bi, 9:] = np.nan
                continue
            block[:, bi, :9] = mats[b][:, :3, :3].reshape(frames, 9)
            block[:, bi, 9:] = mats[b][:, :3, 3]
        out += name.encode()[:31].ljust(32, b"\0") + struct.pack("<Iff", frames, FPS, speed)
        out += block.tobytes()
        print(f"  {name}: {frames} frames ({(frames - 1) / FPS:.1f} s)" + (f", ground {speed:.2f} m/s" if speed else ""))
    dst = OUT_DIR / f"OoTBridgeEnemy_{key}.bin"
    dst.write_bytes(bytes(out))
    print(f"{key}: {len(want)} clips, {len(bones)} bones -> {dst.name} ({len(out) / 1024:.0f} KiB)")


def main() -> None:
    cfg = json.loads(CFG.read_text())
    only = sys.argv[sys.argv.index("--only") + 1].split(",") if "--only" in sys.argv else list(cfg["enemies"])
    for k in only:
        if k not in cfg["enemies"]:
            raise SystemExit(f"{k}: not in {CFG.name}")
        if not (MESH_DIR / f"{k}.json").exists():
            print(f"{k}: no {k}.json (run export_enemy_nifs.py first); skipped")
            continue
        bake(k, cfg["enemies"][k]["roles"], cfg["enemies"][k].get("measure", True))


if __name__ == "__main__":
    main()
