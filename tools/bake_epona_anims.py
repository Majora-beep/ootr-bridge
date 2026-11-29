"""Bake Epona's OoT animations (sampled by AnimSample.exe) into a small binary the Skyrim plugin plays on her NIF.

    cd extracted && ../tools/dl-switchtoolbox/SwitchToolbox/AnimSample.exe . ../work/epona_anims.json ".*" \
        Model/Animal_Horse_Epona_Adult_Animation.anim.bfres
    python -I tools/bake_epona_anims.py
out: mod/SKSE/Plugins/OoTBridgeEpona.bin (read by src/epona_horse.inl)

Tracks as in bake_navi_anims.py ("<bone>|EULER": [px py pz, rx ry rz, 1, sx sy sz], Rz * Ry * Rx, metres, OoT axes).
The "Root" bone carries her root motion (forward along +Z, turning about Y): it is not written as a bone (the Skyrim
horse she rides on moves her); instead each clip records its own speed (m/s forward) and turn rate (rad/s), which the
plugin uses to pick the gait matching the horse's real speed and to time it so her hooves don't slide.
File (little-endian): "EPNA", u32 version 1, u32 bones, u32 anims, bones x char[32] names, then per anim:
char[32] name, u32 frames, f32 fps, f32 speed, f32 turn, frames x bones x 12 f32 (rotation 3x3 row-major for column
vectors, then translation in metres).
"""
from __future__ import annotations

import json
import struct
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "work" / "epona_anims.json"
NIF_JSON = ROOT / "mod" / "meshes" / "oot" / "epona" / "epona.json"
OUT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeEpona.bin"
FPS = 30.0
# what the plugin plays (src/epona_horse.inl): arrival, idles, the five gaits, backing up, turning on the spot, jump,
# fall, swim. CLIP_FRAMES trims long idles (the bin stays a few MB).
ANIMS = ["Appear", "Wait", "Wait_Shake", "Like", "Move_Back", "Move_Gear_1", "Move_Gear_2", "Move_Gear_3",
         "Move_Gear_Top", "Wait_Curve_L_Loop", "Wait_Curve_R_Loop", "Jump_Gear_Top", "Free_Fall", "Move_Swim"]
CLIP_FRAMES = {"Wait": 260}
SKIP_BONES = {"Root"}


def euler_xyz(rx: float, ry: float, rz: float) -> np.ndarray:
    cx, sx, cy, sy, cz, sz = np.cos(rx), np.sin(rx), np.cos(ry), np.sin(ry), np.cos(rz), np.sin(rz)
    Rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    Ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    Rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return Rz @ Ry @ Rx


def main() -> None:
    data = json.loads(SRC.read_text())
    lost = [a for a in ANIMS if a not in data]
    if lost:
        raise SystemExit(f"clips not in {SRC.name}: {lost}")
    joints = json.loads(NIF_JSON.read_text())["joints"]
    bones = sorted({k.split("|")[0] for a in ANIMS for k in data[a]["bones"]} - SKIP_BONES)
    missing = [b for b in bones if b not in joints]
    if missing:
        raise SystemExit(f"animated bones not in the NIF: {missing}")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    out = bytearray(b"EPNA" + struct.pack("<3I", 1, len(bones), len(ANIMS)))
    for b in bones:
        out += b.encode().ljust(32, b"\0")
    for name in ANIMS:
        a = data[name]
        tracks = {k.split("|")[0]: (k.split("|")[1], np.array(v, np.float64)) for k, v in a["bones"].items()}
        frames = min(len(t) for _, t in tracks.values())
        frames = min(frames, CLIP_FRAMES.get(name, frames))
        root = tracks["Root"][1][:frames] if "Root" in tracks else np.zeros((frames, 6))
        dur = max(frames - 1, 1) / FPS
        speed = float(root[-1, 2] - root[0, 2]) / dur
        turn = float(root[-1, 4] - root[0, 4]) / dur
        out += name.encode().ljust(32, b"\0") + struct.pack("<Ifff", frames, FPS, speed, turn)
        block = np.zeros((frames, len(bones), 12), np.float32)
        for bi, b in enumerate(bones):
            if b not in tracks:  # a bone this clip leaves alone: its bind pose (the plugin's model keeps it)
                block[:, bi, :9] = np.eye(3).reshape(-1)
                block[:, bi, 9:] = np.nan
                continue
            kind, t = tracks[b]
            if kind != "EULER":
                raise SystemExit(f"{name}/{b}: rotation type {kind} not handled")
            for f in range(frames):
                block[f, bi, :9] = euler_xyz(*t[f, 3:6]).reshape(-1)
                block[f, bi, 9:] = t[f, :3]
        out += block.tobytes()
        print(f"{name}: {frames} frames ({dur:.1f} s), speed {speed:.2f} m/s, turn {np.degrees(turn):.0f} deg/s")
    OUT.write_bytes(bytes(out))
    print(f"wrote {OUT} ({len(out) / 1024 / 1024:.1f} MiB), {len(bones)} bones")


if __name__ == "__main__":
    main()
