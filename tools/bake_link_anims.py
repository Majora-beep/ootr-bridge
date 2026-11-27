"""Bake adult Link's ledge-climb clips for the Skyrim plugin's mantle (user, 2026-11-25: "add the mantle link does when
he jumps and grabs something"). OoT Link walks a flat field, so OoT itself never climbs: the plugin plays these clips
on Link's model when Skyrim's world has a ledge in front of him.

Source: work/link_climb_anims.json, sampled from the user's own romfs (Model/Player_Adult_0*_Animation.anim.bfres) with
tools/bfres2dae AnimSample.exe:
    AnimSample.exe X:\\OoTLinkSkyrim\\extracted work\\link_climb_anims.json "(?i)climb|grab|hang|cliff|..." Model\\Player_Adult_01_Animation.anim.bfres ...

Tracks: every bone is flagged QUATERNION, but most store Euler angles (X/Y/Z, W = 1, applied Rz*Ry*Rx as for Navi):
a track is a quaternion if any frame has W != 1, else Euler. Checked: decoded frames reproduce the bind pose for still
bones and forward kinematics give sane poses (Cliff_Hold wrists 1.82 m up under a 1.93 m ledge, HandClimb_90cm hands
at 0.95 m on a 0.9 m ledge, Cliff_Climb_Ed ends with the feet 1.93 m up).

Output (game-derived, stays local: mod/SKSE/Plugins/OoTBridgeLinkAnims.bin, deployed to the user's own install only):
  "LNKA" u32 version=1, u32 bones, u32 clips; bones x char[32] names;
  per clip: char[32] name, u32 frames, f32 fps, f32 rootMotion[3] (last frame's Root translation, metres, OoT axes),
            frames x bones x f32[8] (px py pz qx qy qz qw s) - local transforms, metres, quaternion (x y z w) of the
            column-vector rotation (the live pose stream's convention).
    python -I tools/bake_link_anims.py
"""
from __future__ import annotations

import json
import struct
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "work" / "link_climb_anims.json"
# Swimming (user, 2026-11-26: "link doesnt detect water in skyrim so he doesnt swim"): sampled the same way with the
# pattern "(?i)swim|dive|water". In these clips the actor's origin is the water surface: Root sits 1.38 m below it
# (Root translation y -1.38) and the head at 0.0-0.1 m, so the plugin keeps Root's height and puts the player on the
# surface (src/swim.inl).
SRC_SWIM = ROOT / "work" / "link_swim_anims.json"
# The hookshot pull (user, 2026-11-26: "the pull effect and animation dont feel at all like oot"): the remake has no clip
# for being pulled; it holds Link in Pose_Hook (hookshot raised, aiming), sampled with the pattern "(?i)hook".
SRC_HOOK = ROOT / "work" / "link_hook_anims.json"
SRC_AIR = ROOT / "work" / "link_air_anims.json"  # Jump: mid-air body under the hookshot pull's raised arm
# Face_Blink (face bones only): its shut frame closes Link's eyes when the Skyrim character is dead. Bones a clip has no
# track for are written at the skeleton's bind pose (the plugin only plays this one's eyelids).
SRC_FACE = ROOT / "work" / "face_anims_adult.json"
# Evt_Get: Link holding a found item up over his head (2026-11-27, played on key / quest item pickups: src/item_get.inl)
SRC_GET = ROOT / "work" / "link_get_anims.json"
# Wait_Hammer: Link standing with the Megaton Hammer (2026-11-27: OoT's own pose stream is back in plain Wait while the
# Skyrim side keeps the hammer out, so the head pointed forward; held at frame 0 over the arms: src/item_models.inl).
# Its first 30 frames, from Player_Adult_04_Animation.anim.bfres (the same sampling as the others).
SRC_HAMMER = ROOT / "work" / "link_hammer_anims.json"
SKEL = ROOT / "work" / "oot_skeleton.json"
OUT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeLinkAnims.bin"
FPS = 30.0
CLIPS = ["Stair_HandClimb_90cm", "Stair_HandClimb_90cm_Sword", "Stair_HandClimb_140cm", "Stair_HandClimb_140cm_Sword",
         "Cliff_Hold_Jump", "Cliff_Climb_Ed", "Cliff_Climb_Ed_Sword", "Swim_Wait", "Swim_Move", "Pose_Hook", "Jump", "Face_Blink", "Evt_Get",
         "Wait_Hammer"]


def euler_xyz(rx: float, ry: float, rz: float) -> np.ndarray:
    cx, sx, cy, sy, cz, sz = np.cos(rx), np.sin(rx), np.cos(ry), np.sin(ry), np.cos(rz), np.sin(rz)
    Rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    Ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    Rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return Rz @ Ry @ Rx


def mat_to_quat(R: np.ndarray) -> np.ndarray:
    """Column-vector rotation matrix -> (x, y, z, w), w >= 0."""
    t = np.trace(R)
    if t > 0:
        s = np.sqrt(t + 1.0) * 2
        q = [(R[2, 1] - R[1, 2]) / s, (R[0, 2] - R[2, 0]) / s, (R[1, 0] - R[0, 1]) / s, 0.25 * s]
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        s = np.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2
        q = [0.25 * s, (R[0, 1] + R[1, 0]) / s, (R[0, 2] + R[2, 0]) / s, (R[2, 1] - R[1, 2]) / s]
    elif R[1, 1] > R[2, 2]:
        s = np.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2
        q = [(R[0, 1] + R[1, 0]) / s, 0.25 * s, (R[1, 2] + R[2, 1]) / s, (R[0, 2] - R[2, 0]) / s]
    else:
        s = np.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2
        q = [(R[0, 2] + R[2, 0]) / s, (R[1, 2] + R[2, 1]) / s, 0.25 * s, (R[1, 0] - R[0, 1]) / s]
    q = np.array(q)
    q /= np.linalg.norm(q)
    return -q if q[3] < 0 else q


def main() -> None:
    data = json.loads(SRC.read_text())
    for extra in (SRC_SWIM, SRC_HOOK, SRC_AIR, SRC_FACE, SRC_GET, SRC_HAMMER):
        if extra.exists():
            data.update(json.loads(extra.read_text()))
    skel_names = {j["name"] for j in json.loads(SKEL.read_text())}
    bones = sorted({k.split("|")[0] for c in CLIPS for k in data[c]["bones"]})
    skel = {j["name"]: np.array(j["local"], np.float64).reshape(4, 4) for j in json.loads(SKEL.read_text())}
    missing = [b for b in bones if b not in skel_names]
    if missing:
        raise SystemExit(f"animated bones not in Link's skeleton: {missing}")
    if max(len(b) for b in bones) >= 32:
        raise SystemExit("bone name too long for char[32]")
    out = bytearray(b"LNKA" + struct.pack("<3I", 1, len(bones), len(CLIPS)))
    for b in bones:
        out += b.encode().ljust(32, b"\0")
    for name in CLIPS:
        tracks = {k.split("|")[0]: np.array(v, np.float64) for k, v in data[name]["bones"].items()}
        frames = min(len(t) for t in tracks.values())
        block = np.zeros((frames, len(bones), 8), np.float32)
        for bi, b in enumerate(bones):
            t = tracks.get(b)
            if t is None:
                if not name.startswith("Face_"):
                    raise SystemExit(f"{name}: no track for {b}")
                L = skel[b]
                q = mat_to_quat(L[:3, :3] / np.linalg.norm(L[:3, 0]))
                block[:, bi, :3] = L[:3, 3]
                block[:, bi, 3:7] = q
                block[:, bi, 7] = np.linalg.norm(L[:3, 0])
                continue
            is_quat = bool((t[:, 6] != 1.0).any())
            for f in range(frames):
                fr = t[f]
                if is_quat:
                    q = fr[3:7] / np.linalg.norm(fr[3:7])
                    q = -q if q[3] < 0 else q
                else:
                    q = mat_to_quat(euler_xyz(*fr[3:6]))
                block[f, bi, :3] = fr[:3]
                block[f, bi, 3:7] = q
                block[f, bi, 7] = float(np.mean(fr[7:10]))
        # keep each bone's quaternions on one hemisphere frame to frame (clean interpolation)
        for bi in range(len(bones)):
            for f in range(1, frames):
                if np.dot(block[f, bi, 3:7], block[f - 1, bi, 3:7]) < 0:
                    block[f, bi, 3:7] *= -1
        root = block[-1, bones.index("Root"), :3]
        out += name.encode().ljust(32, b"\0") + struct.pack("<If3f", frames, FPS, *root.tolist())
        out += block.tobytes()
        print(f"{name}: {frames} frames, root motion {np.round(root, 3).tolist()} m")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(bytes(out))
    print(f"{len(bones)} bones, {len(CLIPS)} clips -> {OUT} ({len(out) / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
