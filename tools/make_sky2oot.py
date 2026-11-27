"""Skyrim skeleton -> OoT Link: per-joint rotation offsets so Link's OoT-skeleton model can play Skyrim animations
(chairs, beds, crafting, ...). The reverse of tools/blender/retarget_oot.py.

retarget_oot.py: W_sky(t) = D(t) * ROT^-1 * W_sky(bind), D = OoT's world change from its bind (in Skyrim's frame).
Reversed, for each mapped OoT joint j following Skyrim bone b:
    W_oot_j(t) = W_sky_b(t) * K_j,     K_j = W_sky_b(bind)^-1 * ROT_j * R0 * W_oot_j(bind)      (rotations)
R0 is the model root's turn (OoT x -> -x, y -> z, z -> y), ROT the rigid fit (fit_rigid.py rules: only the arms are
re-aimed at Skyrim's bones; spine, legs and head keep Link's posture; the hand stays rigid with the forearm),
recomputed here against the VANILLA character skeleton (the player's race is vanilla right now).

Writes work/sky2oot.json and the plugin's table <out txt> (one line per joint: oot|sky|9 floats row-major), and
checks the result offline by posing Link from Skyrim animations and rendering him (work/bridge/sky2oot_check.png).

    python -I tools/make_sky2oot.py [out txt]
"""
from __future__ import annotations

import importlib.util
import json
import sys
import types
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
pkg = types.ModuleType("io_scene_nifly"); pkg.__path__ = [str(ROOT / "work/pyn_all/io_scene_nifly")]
sys.modules.setdefault("io_scene_nifly", pkg)
hk = types.ModuleType("io_scene_nifly.hkx"); hk.__path__ = [str(ROOT / "work/pyn_all/io_scene_nifly/hkx")]
sys.modules.setdefault("io_scene_nifly.hkx", hk)
from io_scene_nifly.hkx import anim_skyrim as A  # noqa: E402

SKEL = json.loads((ROOT / "work" / "oot_skeleton.json").read_text())
NAMES = [j["name"] for j in SKEL]
PARENT = [j["parent"] for j in SKEL]
UNITS = 70.0
R0 = np.array([[-1.0, 0, 0], [0, 0, 1.0], [0, 1.0, 0]])
SKY_HKX = ROOT / "skyrim_ref/meshes/actors/character/character assets/skeleton.hkx"
ANIMS = ROOT / "skyrim_ref/meshes/actors/character/animations"

SIDES = (("_L", "L"), ("_R", "R"))
CORE = {"Skl_Root": "NPC Pelvis", "Waist": "NPC Pelvis", "Spine_1": "NPC Spine", "Spine_2": "NPC Spine2",
        "Neck": "NPC Neck", "Head": "NPC Head"}
PER_SIDE = {"Clavicle": "Clavicle", "Arm_1": "UpperArm", "Arm_2": "Forearm", "Wrist": "Hand",
            "Leg_1": "Thigh", "Leg_2": "Calf", "Ankle": "Foot", "Toe": "Toe0"}
for i, letter in enumerate("ABCDE"):
    for k in range(3):
        PER_SIDE[f"Finger_{letter}_{k + 1}"] = f"Finger{i}{k}"


def q2m(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def from_to(a, b):
    a = a / np.linalg.norm(a); b = b / np.linalg.norm(b)
    v = np.cross(a, b); s = np.linalg.norm(v); c = float(np.clip(a @ b, -1, 1))
    if s < 1e-8:
        return np.eye(3)
    k = v / s
    K = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
    return np.eye(3) * c + s * K + (1 - c) * np.outer(k, k)


def ortho(m):
    u, _, vt = np.linalg.svd(m[:3, :3])
    return u @ vt


class SkySkeleton:
    def __init__(self):
        self.sk = A.load_skyrim_skeleton(str(SKY_HKX))
        self.names = list(self.sk.bones)
        self.parent = list(self.sk.parents)
        self.ref = [self._local(p.translation, p.rotation) for p in self.sk.reference_pose]

    @staticmethod
    def _local(t, q):
        m = np.eye(4); m[:3, :3] = q2m(q); m[:3, 3] = t[:3]
        return m

    def find(self, short):  # "NPC L UpperArm" -> "NPC L UpperArm [LUar]"
        for n in self.names:
            if n.split(" [")[0].lower() == short.lower():
                return n
        return None

    def worlds(self, locals_):
        W = [None] * len(self.names)
        for i in range(len(self.names)):
            p = self.parent[i]
            W[i] = locals_[i] if p < 0 else W[p] @ locals_[i]
        return W

    def pose(self, anim_path, frame):
        an = A.load_skyrim_animation(str(anim_path))
        loc = [m.copy() for m in self.ref]
        idx = an.track_to_bone_indices or list(range(len(an.tracks)))
        for ti, bi in enumerate(idx):
            tr = an.tracks[ti]
            f = min(frame, len(tr.rotations) - 1)
            loc[bi] = self._local(tr.translations[f], tr.rotations[f])
        return self.worlds(loc)


def build():
    sky = SkySkeleton()
    Wb = sky.worlds(sky.ref)
    sb = {n: Wb[i] for i, n in enumerate(sky.names)}
    oot_w = np.array([np.array(j["world"]) for j in SKEL])
    L = {n: R0 @ (oot_w[i, :3, 3] * UNITS) for i, n in enumerate(NAMES)}
    mapping = {}
    for o, s in CORE.items():
        mapping[o] = sky.find(s)
    for o, s in PER_SIDE.items():
        for os_, ss in SIDES:
            mapping[o + os_] = sky.find(f"NPC {ss} {s}")
    mapping = {o: s for o, s in mapping.items() if s and o in NAMES}
    S = {o: sb[s][:3, 3] for o, s in mapping.items()}
    # rigid fit (fit_rigid.py rules)
    ROT = {o: np.eye(3) for o in mapping}
    for os_, _ in SIDES:
        arm = ["Clavicle" + os_, "Arm_1" + os_, "Arm_2" + os_, "Wrist" + os_]
        for a, b in zip(arm, arm[1:]):
            ROT[a] = from_to(L[b] - L[a], S[b] - S[a])
        ROT["Wrist" + os_] = ROT["Arm_2" + os_]
        for o in mapping:
            if o.startswith("Finger_") and o.endswith(os_):
                ROT[o] = ROT["Wrist" + os_]
    table = []
    for o, s in mapping.items():
        j = NAMES.index(o)
        K = sb[s][:3, :3].T @ ROT[o] @ R0 @ ortho(oot_w[j])
        table.append({"oot": o, "sky": s, "K": K.tolist()})
    pelvis_dz = float(L["Skl_Root"][2] - sb[mapping["Skl_Root"]][2, 3])
    return sky, table, pelvis_dz


def apply(sky, table, sky_world, pelvis_dz, oot_local=None):
    """The plugin's runtime step, in Skyrim actor space with the model root = R0 at the origin, scale 1."""
    loc = np.array([np.array(j["local"]) for j in SKEL]) if oot_local is None else oot_local.copy()
    loc[:, :3, 3] *= UNITS if oot_local is None else 1
    root = np.eye(4); root[:3, :3] = R0
    K = {t["oot"]: (sky.names.index(t["sky"]), np.array(t["K"])) for t in table}
    pel = sky.names.index(next(t["sky"] for t in table if t["oot"] == "Skl_Root"))
    W = np.zeros((len(SKEL), 4, 4))
    for i, n in enumerate(NAMES):
        pw = W[PARENT[i]] if PARENT[i] >= 0 else root
        w = pw @ loc[i]
        if n in K:
            b, k = K[n]
            w = w.copy()
            w[:3, :3] = sky_world[b][:3, :3] @ k * np.linalg.norm(w[:3, 0])
            if n == "Skl_Root":
                w[:3, 3] = sky_world[pel][:3, 3] + np.array([0, 0, pelvis_dz])
        W[i] = w
    return W


def render(panels, out):
    sys.path.insert(0, str(ROOT / "work/pyn_all/io_scene_nifly"))
    from pyn import pynifly
    from PIL import Image, ImageDraw
    nif = pynifly.NifFile(str(ROOT / "mod/meshes/oot/link/bridge/linkadult_oot.nif"))

    def mat(tb):
        m = np.eye(4); m[:3, :3] = np.array([list(r) for r in tb.rotation]) * tb.scale; m[:3, 3] = list(tb.translation)
        return m

    shapes = []
    for s in nif.shapes:
        v = np.array(s.verts); g2s = mat(s.global_to_skin)
        bw = [(bn, mat(s.get_shape_skin_to_bone(bn)), np.array([a for a, _ in w]), np.array([b for _, b in w])[:, None])
              for bn, w in s.bone_weights.items()]
        shapes.append((v, g2s, bw))
    H = 640
    img = Image.new("RGB", (len(panels) * 330, H), "white")
    d = ImageDraw.Draw(img)
    for k, (title, W, sky_pts, view) in enumerate(panels):
        Wn = {n: W[i] for i, n in enumerate(NAMES)}
        pts = []
        for v, g2s, bw in shapes:
            acc = np.zeros_like(v)
            for bn, s2b, idx, w in bw:
                M = Wn[bn] @ s2b @ g2s
                acc[idx] += w * (v[idx] @ M[:3, :3].T + M[:3, 3])
            pts.append(acc)
        pts = np.concatenate(pts)
        ax = (0, 2) if view == "front" else (1, 2)
        sc = 4.0
        x0 = k * 330 + 165
        arr = np.array(img)
        for p_, col in ((sky_pts, (220, 60, 60)), (pts, (0, 0, 120))):
            if p_ is None:
                continue
            px = (x0 + (p_[:, ax[0]] if view == "front" else -p_[:, ax[0]]) * sc).astype(int)
            py = (H - 30 - p_[:, ax[1]] * sc).astype(int)
            ok = (px >= 0) & (px < img.width) & (py >= 0) & (py < H)
            arr[py[ok], px[ok]] = col
        img = Image.fromarray(arr); d = ImageDraw.Draw(img)
        d.text((k * 330 + 8, 6), title, fill=(200, 0, 0))
        d.line([(k * 330, H - 30), (k * 330 + 320, H - 30)], fill=(150, 150, 150))
    img.save(out)


def main():
    out_txt = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "mod/SKSE/Plugins/OoTBridgeSky2OoT.txt"
    sky, table, pelvis_dz = build()
    (ROOT / "work" / "sky2oot.json").write_text(json.dumps({"pelvis_dz": pelvis_dz, "joints": table}, indent=1))
    out_txt.parent.mkdir(parents=True, exist_ok=True)
    with open(out_txt, "w", newline="\n") as f:
        f.write(f"# OoT Bridge: Skyrim bone -> OoT joint rotation offsets (tools/make_sky2oot.py). pelvis_dz {pelvis_dz:.3f}\n")
        f.write(f"pelvis_dz|{pelvis_dz:.4f}\n")
        for t in table:
            f.write(f"{t['oot']}|{t['sky']}|" + " ".join(f"{x:.7f}" for row in t["K"] for x in row) + "\n")
    joints_txt = out_txt.with_name("OoTBridgeJoints.txt")
    joints_txt.write_text("# OoT Bridge: the OoT model's joints in skeleton order (parents first)\n" + "\n".join(NAMES) + "\n",
                          newline="\n")
    print(f"{len(table)} joints mapped; pelvis_dz {pelvis_dz:.2f} units -> {out_txt}; {len(NAMES)} joints -> {joints_txt}")

    # check 1: Skyrim bind pose gives Link's fit pose (bind with re-aimed arms)
    bindW = sky.worlds(sky.ref)
    # check 2/3: a chair idle and the standing idle
    chair = sky.pose(ANIMS / "male/chair_idlebasevar1.hkx", 0)
    idle = sky.pose(ANIMS / "mt_idle.hkx", 0) if (ANIMS / "mt_idle.hkx").exists() else bindW
    panels = []
    for title, sw, dz, view in (("skyrim bind", bindW, pelvis_dz, "front"), ("standing idle", idle, pelvis_dz, "front"),
                                ("chair idle (side)", chair, 0.0, "side"), ("chair idle (front)", chair, 0.0, "front")):
        W = apply(sky, table, sw, dz)
        feet = min(W[NAMES.index(n)][2, 3] for n in ("Toe_L", "Toe_R", "Ankle_L", "Ankle_R"))
        sky_pts = np.array([m[:3, 3] for m in sw])
        print(f"{title}: Link pelvis z {W[NAMES.index('Skl_Root')][2, 3]:.1f}, lowest foot joint z {feet:.1f}, "
              f"Skyrim pelvis z {sw[sky.names.index(sky.find('NPC Pelvis'))][2, 3]:.1f}")
        panels.append((title, W, sky_pts, view))
    out = ROOT / "work" / "bridge" / "sky2oot_check.png"
    render(panels, out)
    print("render:", out)


if __name__ == "__main__":
    main()
