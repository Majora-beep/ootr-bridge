"""Bake Navi's OoT animations (sampled by AnimSample.exe) into a small binary the Skyrim plugin plays on her NIF.

    cd extracted && ../tools/dl-switchtoolbox/SwitchToolbox/AnimSample.exe . ../work/navi_anims.json ".*" \
        Model/Npc_Navi_Animation.anim.bfres
    python -I tools/bake_navi_anims.py
out: mod/SKSE/Plugins/OoTBridgeNavi.bin

AnimSample's tracks are named "<bone>|EULER": [px py pz, rx ry rz, 1, sx sy sz], rotation Euler XYZ in radians
applied as Rz * Ry * Rx (as tools/blender/bake_morphs.py reads them), translation in metres, OoT axes.
File (little-endian): "NAVA", u32 version 1, u32 bones, u32 anims, bones x char[32] names, then per anim:
char[32] name, u32 frames, f32 fps, frames x bones x 12 f32 (rotation 3x3 row-major for column vectors, then
translation in metres). The "Root" track of Fly_Adult_* carries her own drifting path round her spot beside Link.
"""
from __future__ import annotations

import json
import struct
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "work" / "navi_anims.json"
NIF_JSON = ROOT / "mod" / "meshes" / "oot" / "navi" / "navi.json"
OUT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeNavi.bin"
FPS = 30.0
ANIMS = ["Wait", "Fly_Adult_L", "Fly_Adult_R", "Run", "Dash", "LockOn_St", "LockOn_Enemy_St", "LockOn_Enemy",
         "Attention_Enemy_St", "Attention_Enemy", "Dash_To_Attention_NPC",
         "Evt_Talk_1", "Evt_Talk_2", "Evt_Thinking_1"]  # Evt_*: her hints (src/navi_hints.inl, 2026-11-28)


def euler_xyz(rx: float, ry: float, rz: float) -> np.ndarray:
    cx, sx, cy, sy, cz, sz = np.cos(rx), np.sin(rx), np.cos(ry), np.sin(ry), np.cos(rz), np.sin(rz)
    Rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    Ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    Rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return Rz @ Ry @ Rx


def main() -> None:
    data = json.loads(SRC.read_text())
    bones = sorted({k.split("|")[0] for a in ANIMS for k in data[a]["bones"]})
    joints = json.loads(NIF_JSON.read_text())["joints"]
    missing = [b for b in bones if b not in joints]
    if missing:
        raise SystemExit(f"animated bones not in the NIF: {missing}")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    out = bytearray(b"NAVA" + struct.pack("<3I", 1, len(bones), len(ANIMS)))
    for b in bones:
        out += b.encode().ljust(32, b"\0")
    for name in ANIMS:
        a = data[name]
        tracks = {k.split("|")[0]: (k.split("|")[1], np.array(v, np.float64)) for k, v in a["bones"].items()}
        frames = a["frames"] + 1 if len(next(iter(tracks.values()))[1]) == a["frames"] + 1 else a["frames"]
        frames = min(len(t) for _, t in tracks.values())
        out += name.encode().ljust(32, b"\0") + struct.pack("<If", frames, FPS)
        block = np.zeros((frames, len(bones), 12), np.float32)
        for bi, b in enumerate(bones):
            kind, t = tracks[b]
            if kind != "EULER":
                raise SystemExit(f"{name}/{b}: rotation type {kind} not handled")
            for f in range(frames):
                block[f, bi, :9] = euler_xyz(*t[f, 3:6]).reshape(-1)
                block[f, bi, 9:] = t[f, :3]
        out += block.tobytes()
        root = tracks["Root"][1][:frames, :3]
        print(f"{name}: {frames} frames ({frames / FPS:.1f} s), Root moves {np.ptp(root, 0).round(3)} m")
    OUT.write_bytes(bytes(out))
    print(f"wrote {OUT} ({len(out) / 1024:.0f} KiB), {len(bones)} bones: {bones}")


if __name__ == "__main__":
    main()
