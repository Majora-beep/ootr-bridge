"""Offline check of where Skyrim weapon/shield models sit on Link's OoT joints (the plugin's placement maths).

Frames (measured 2026-11-22):
- Skyrim weapon NIFs: grip at the origin, blade +Y, edges +-X (iron sword, dagger, war axe).
- OoT's Master Sword (exported Weapon_Sword_Master): blade +Z, edges +-X, grip at the origin  -> on joint Weapon_R.
  Skyrim -> OoT joint: X->X, Y->Z, Z->-Y.
- Skyrim shield ground model (iron shield.nif): face +Z (domed front), up +Y, centred near the origin.
- OoT's Hylian Shield (Weapon_Shield_Hylian): front +Y, up +Z, centre (0.143, 0.06, 0) m from joint Weapon_L.
  Skyrim -> OoT joint: X->-X, Y->Z, Z->Y; centre moved to (10.0, 4.2, 0) units.
- OoT's sheath (Weapon_Sheath_Master) runs along +Z from its opening near the origin: the sheathed weapon sits on
  joint Pod_A with the hand's rotation (grip at the opening, blade inside).

    python -I tools/weapon_fit_check.py
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "work/pyn_all/io_scene_nifly"))
from pyn import pynifly  # noqa: E402

spec = importlib.util.spec_from_file_location("op", ROOT / "tools/oot_pose.py")
P = importlib.util.module_from_spec(spec)
spec.loader.exec_module(P)
NAMES = [j["name"] for j in P.SKELETON]
UNITS = 70.0
WEAPON_ROT = np.array([[1.0, 0, 0], [0, 0, -1.0], [0, 1.0, 0]])    # columns: Skyrim X, Y, Z in the OoT joint frame
SHIELD_ROT = np.array([[-1.0, 0, 0], [0, 0, 1.0], [0, 1.0, 0]])
SHIELD_POS = np.array([10.0, 4.2, 0.0])


def back_mounts():
    """Sheathed weapon and shield on Link's back, as (rotation, position) in joint Spine_2's frame (Skyrim units).
    Designed in OoT model space at bind (Link faces +Z, his right is -X): hilt above the right shoulder, blade down to
    the left hip, flat against the back; shield flat on the back, front facing out (-Z), up +Y."""
    j = NAMES.index("Spine_2")
    Rs, ts = P.BIND_WORLD[j][:3, :3], P.BIND_WORLD[j][:3, 3] * UNITS
    d = np.array([0.45, -0.85, 0.0]); d /= np.linalg.norm(d)          # blade direction
    wz = np.array([0.0, 0.0, -1.0]); wx = np.cross(d, wz)              # weapon flat faces out from the back
    sword_w = np.column_stack([wx, d, wz])
    hilt = np.array([-0.13, 1.36, -0.19]) * UNITS
    sh_w = np.column_stack([np.cross([0, 1.0, 0], [0, 0, -1.0]), [0, 1.0, 0], [0, 0, -1.0]])
    sh_c = np.array([0.02, 1.12, -0.24]) * UNITS
    return (Rs.T @ sword_w, Rs.T @ (hilt - ts)), (Rs.T @ sh_w, Rs.T @ (sh_c - ts))


def nif_points(path, skip=("Blood", "Scb")):
    f = pynifly.NifFile(str(path))
    pts = []
    for s in f.shapes:
        if any(k.lower() in s.name.lower() for k in skip):
            continue
        t = s.transform
        R = np.array([list(r) for r in t.rotation]) * t.scale
        pts.append(np.array(s.verts) @ R.T + np.array(list(t.translation)))
    return np.concatenate(pts)


def main():
    try:
        c = P.control()
        rec = P.read_records(c, P.find_pose(c, log=lambda m: None))
        L = P.local_matrices(rec, transpose=True)
        src = "live OoT pose"
    except Exception:
        L = np.array([np.array(j["local"]) for j in P.SKELETON])
        src = "bind pose"
    L[:, :3, 3] *= UNITS
    W = P.compose(L)
    # Link's mesh, skinned (same as verify_oot_nif)
    nif = pynifly.NifFile(str(ROOT / "mod/meshes/oot/link/bridge/linkadult_oot.nif"))

    def mat(tb):
        m = np.eye(4); m[:3, :3] = np.array([list(r) for r in tb.rotation]) * tb.scale; m[:3, 3] = list(tb.translation)
        return m

    Wn = {n: W[i] for i, n in enumerate(NAMES)}
    link = []
    for s in nif.shapes:
        v = np.array(s.verts); acc = np.zeros_like(v); g2s = mat(s.global_to_skin)
        for bn, w in s.bone_weights.items():
            M = Wn[bn] @ mat(s.get_shape_skin_to_bone(bn)) @ g2s
            idx = np.array([a for a, _ in w]); ww = np.array([b for _, b in w])[:, None]
            acc[idx] += ww * (v[idx] @ M[:3, :3].T + M[:3, 3])
        link.append(acc)
    link = np.concatenate(link)
    sword = nif_points(ROOT / "skyrim_ref/meshes/weapons/iron/longsword.nif")
    shield = nif_points(ROOT / "skyrim_ref/meshes/armor/iron/shield.nif")
    shield_c = shield.mean(0)

    def place(pts, joint, R, pos=np.zeros(3), centre=np.zeros(3)):
        J = W[NAMES.index(joint)]
        local = (pts - centre) @ R.T + pos
        return local @ J[:3, :3].T + J[:3, 3]

    (bsR, bsT), (bhR, bhT) = back_mounts()
    print("sheathed sword on Spine_2: rot", np.round(bsR, 4).tolist(), "pos", np.round(bsT, 2).tolist())
    print("shield on back on Spine_2: rot", np.round(bhR, 4).tolist(), "pos", np.round(bhT, 2).tolist())
    parts = [(link, (0, 0, 120)), (place(sword, "Weapon_R", WEAPON_ROT), (200, 0, 0)),
             (place(shield, "Weapon_L", SHIELD_ROT, SHIELD_POS, shield_c), (0, 140, 0)),
             (place(sword, "Spine_2", bsR, bsT), (220, 120, 0)),
             (place(shield, "Spine_2", bhR, bhT, shield_c), (150, 0, 150))]
    from PIL import Image, ImageDraw
    H, Wd = 700, 1500
    img = Image.new("RGB", (Wd, H), "white")
    arr = np.array(img)
    for k, (ax, flip, x0) in enumerate((((0, 1), -1, 250), ((2, 1), 1, 730), ((0, 1), 1, 1210))):  # front, side, back
        for pts, col in parts:
            px = (x0 + flip * pts[:, ax[0]] * 3.2).astype(int)
            py = (H - 40 - pts[:, ax[1]] * 3.2).astype(int)
            ok = (px >= 0) & (px < Wd) & (py >= 0) & (py < H)
            arr[py[ok], px[ok]] = col
    img = Image.fromarray(arr)
    d = ImageDraw.Draw(img)
    d.text((10, 8), f"{src}: front, side, back; red = sword in hand, green = shield, orange = sheathed sword, purple = shield on back",
           fill=(0, 0, 0))
    out = ROOT / "work/bridge/weapon_fit_check.png"
    img.save(out)
    print("render:", out, "|", src)


if __name__ == "__main__":
    main()
