"""Bake the Business Scrub's OoT clips (sampled by AnimSample.exe) into a small binary the plugin plays on his NIF
(src/scrub_shop.inl; user, 2026-11-29: "he does a Tpose when spawned in and stays in that pose").

    cd tools/dl-switchtoolbox/SwitchToolbox && AnimSample.exe <extracted> <work>/scrub_anims.json ".*" \
        Model/Enemy_Scrub_Business_Animation.anim.bfres
    python -I tools/bake_scrub_anims.py
out: mod/SKSE/Plugins/OoTBridgeScrub.bin

Tracks as in bake_epona_anims.py ("<bone>|EULER": [px py pz, rx ry rz, 1, sx sy sz], Rz * Ry * Rx, metres, OoT axes).
"Root" is not written (the plugin places him). File (little-endian): "SCRB", u32 version 1, u32 bones, u32 anims,
bones x char[32] names, then per anim: char[32] name, u32 frames, f32 fps, frames x bones x 12 f32 (rotation 3x3
row-major for column vectors, then translation in metres; NaN translation = the bone's bind pose).
Clips: Appear (up out of the ground; Skl_Root from -1.07 m), Talk_Wait (his standing idle while you shop), Talk (a
line said), Talk_Happy (you bought something), Talk_Sad (couldn't pay), Disappear (back into the ground).
"""
from __future__ import annotations

import json
import struct
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "work" / "scrub_anims.json"
NIF_JSON = ROOT / "mod" / "meshes" / "oot" / "npc" / "scrub_business.json"
OUT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeScrub.bin"
FPS = 30.0
ANIMS = ["Appear", "Talk_Wait", "Talk", "Talk_Happy", "Talk_Sad", "Disappear"]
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
    out = bytearray(b"SCRB" + struct.pack("<3I", 1, len(bones), len(ANIMS)))
    for b in bones:
        out += b.encode().ljust(32, b"\0")
    for name in ANIMS:
        a = data[name]
        tracks = {k.split("|")[0]: (k.split("|")[1], np.array(v, np.float64)) for k, v in a["bones"].items()}
        frames = min(len(t) for _, t in tracks.values())
        out += name.encode().ljust(32, b"\0") + struct.pack("<If", frames, FPS)
        block = np.zeros((frames, len(bones), 12), np.float32)
        for bi, b in enumerate(bones):
            if b not in tracks:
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
        skl = tracks["Skl_Root"][1][:frames, 1]
        print(f"{name}: {frames} frames ({(frames - 1) / FPS:.1f} s), body height {skl.min():.2f}..{skl.max():.2f} m")
    OUT.write_bytes(bytes(out))
    print(f"wrote {OUT} ({len(out) / 1024:.0f} KiB), {len(bones)} bones")


if __name__ == "__main__":
    main()
