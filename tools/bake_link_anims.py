"""Bake adult Link's ledge-climb clips for the Skyrim plugin's mantle (user, 2026-11-25: "add the mantle link does when
he jumps and grabs something"). OoT Link walks a flat field, so OoT itself never climbs: the plugin plays these clips
on Link's model when Skyrim's world has a ledge in front of him.

Source: work/link_climb_anims.json, sampled from the user's own romfs (Model/Player_Adult_0*_Animation.anim.bfres) with
tools/bfres2dae AnimSample.exe:
    AnimSample.exe extracted work\\link_climb_anims.json "(?i)climb|grab|hang|cliff|..." Model\\Player_Adult_01_Animation.anim.bfres ...

Tracks: every bone is flagged QUATERNION, but most store Euler angles (X/Y/Z, W = 1, applied Rz*Ry*Rx as for Navi):
a track is a quaternion if any frame has W != 1, else Euler. Checked: decoded frames reproduce the bind pose for still
bones and forward kinematics give sane poses (Cliff_Hold wrists 1.82 m up under a 1.93 m ledge, HandClimb_90cm hands
at 0.95 m on a 0.9 m ledge, Cliff_Climb_Ed ends with the feet 1.93 m up).

Output (game-derived, stays local: mod/SKSE/Plugins/OoTBridgeLinkAnims.bin, deployed to the user's own install only):
  "LNKA" u32 version=1, u32 bones, u32 clips; bones x char[32] names (scale -1 = no track in that clip);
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
# 2026-11-28 ("port over the animation link does when hes being pulled"): the pull plays the remake's own hookshot
# clips from the same file - Wall_Hit_Hook (flying in, hanging, dropping) and Cliff_Climb_Ed_Hook (onto a ledge).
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
# The Biggoron Sword's two-handed set (2026-11-29: OoT doesn't take a changed PlayerStatus.EquipWeapon until a reload,
# so with a Skyrim two-hander in hand the plugin plays these over adult Link's OoT swings): three LSword slashes, a wide
# one for the spin, the jump attack's landing and Pose_LSword (held). From Player_Adult_02 / 01_Animation.
SRC_LSWORD = ROOT / "work" / "link_lsword_anims.json"
# The hookshot flight (2026-11-29: "link only ever plays the forward animation when being moved by the hookshot ... like
# the one in oot"): the remake's own pull set lives in Player_Adult_02_H_Animation (not the *_Hook clips above) -
# Hook_Move at five angles (D90 D45 level U45 U90, blended by the pull's slope), Hook_Move_Ed landing on his feet at
# those angles, Hook_Move_Cliff_Ed_U90 pulled up onto a ledge from below (the wall lift's end). Sampled with
#     AnimSample.exe extracted work\link_hookmove_anims.json "^Hook_.*$" Model\Player_Adult_02_H_Animation.anim.bfres
SRC_HOOKMOVE = ROOT / "work" / "link_hookmove_anims.json"
# Doors and chests (2026-11-29, user: "you could use links own door opening animation from oot" - with Animated
# Interactions installed): the remake's door push (Player_Adult_01: DoorPushOpenL at the door / 45 cm back) and its
# treasure chest opening (Player_Adult_Demo), played on Link's model when follow's A opens a Skyrim door or chest
# (src/animated_interactions.inl). Sampled with
#     AnimSample.exe extracted work\link_door_anims.json "^(DoorPushOpen[LR]_(0|45)cm_F_Ang0_Foot[LR]|Demo_Front_OpenTreasureBox_Adult)$" Model\Player_Adult_01_Animation.anim.bfres Model\Player_Adult_Demo_Animation.anim.bfres
SRC_DOOR = ROOT / "work" / "link_door_anims.json"
# Hit reactions (2026-11-30, user: "add hit reacts for link like in oot, the reaction should be different based on the
# type of damage"; src/hit_react.inl): the remake's damage set from Player_Adult_01_Animation - the small / medium
# knockbacks from each side, the launches and the get-ups of the knockdown, burning, the electric shock, the hard
# landing, hit while swimming. Sampled with
#     AnimSample.exe extracted work\link_damage_anims.json "^(Damage_(S|M)_(F|B|L|R)|Damage_L_(F|B)_Random_A|Damage_L_(L|R)|Damage_Down_(F|B|L|R)_StandUp|Damage_Down_Half_StandUp|Damage_Electric(_St)?|Damage_Burning|Damage_Land(_Stand)?|Damage_Swim|Damage_Though|Damage_Press|Knockback(_B)?)$" Model\Player_Adult_01_Animation.anim.bfres Model\Player_Adult_02_Animation.anim.bfres
SRC_DAMAGE = ROOT / "work" / "link_damage_anims.json"
# Young Link's own damage set (2026-12-01, "add the react for when link gets hit underwater, and any other relevant hit
# reacts"): written as "Child_<name>" with his own offsets (his launch lifts Root 0.60 m, not 0.92). Sampled with
#     AnimSample.exe extracted work\link_child_damage_anims.json "^(Damage_(S|M)_(F|B|L|R)|Damage_L_(F|B)_Random_A|Damage_L_(L|R)|Damage_Down_(F|B|L|R)_StandUp|Damage_Down_Half_StandUp|Damage_Electric(_St)?|Damage_Burning|Damage_Land(_Stand)?|Damage_Swim|Damage_Underwater|Damage_Though|Guard_Hit(_L|_R)?|Guard_Crouch_Hit_(F|B|L|R))$" Model\Player_Child_01_Animation.anim.bfres Model\Player_Child_02_Animation.anim.bfres
# (the adult set was re-sampled with Damage_Underwater|Guard_Hit(_L|_R)? added to its pattern the same day)
SRC_CHILD_DAMAGE = ROOT / "work" / "link_child_damage_anims.json"
# Deaths (2026-12-01, "add deaths but make sure they work properly in skyrim"; src/hit_react.inl): the remake's own
# for both ages, from Player_Adult_01 / Player_Child_01_Animation. Sampled with
#     AnimSample.exe extracted work\link_death_anims.json "^(Die_(L|R|Air|Land|Swim|Underwater|Heavy_Underwater|Lava|Run_FootL|Run_FootR))$" Model\Player_Adult_01_Animation.anim.bfres
#     AnimSample.exe extracted work\link_child_death_anims.json "^(Die_(L|R|Air|Land|Swim|Underwater|Lava|Run_FootL|Run_FootR))$" Model\Player_Child_01_Animation.anim.bfres
# Not baked: Die_Lava (sinks 3.5 m through the floor), Die_Swim (its root rises 0.91 m: no fit with Skyrim's water).
# The bonk (2026-12-01, "the roll into wall isnt working"): Wall_Hit - knocked onto his backside, dazed, up again
# (1.8 s) - from Player_Adult_04 / Player_Child_04_Animation, sampled with the pattern "^(Wall_Hit|Wall_Hit_Sword_Shield)$"
# into work\link_wallhit_anims.json / work\link_child_wallhit_anims.json.
SRC_WALLHIT = ROOT / "work" / "link_wallhit_anims.json"
SRC_CHILD_WALLHIT = ROOT / "work" / "link_child_wallhit_anims.json"
SRC_DEATH = ROOT / "work" / "link_death_anims.json"
SRC_CHILD_DEATH = ROOT / "work" / "link_child_death_anims.json"
DEATH_CLIPS = ["Die_L", "Die_R", "Die_Air", "Die_Land", "Die_Underwater", "Die_Run_FootL", "Die_Run_FootR"]
DAMAGE_CLIPS = [*[f"Damage_{k}_{s}" for k in ("S", "M") for s in ("F", "B", "L", "R")],
                "Damage_L_F_Random_A", "Damage_L_B_Random_A", "Damage_L_L", "Damage_L_R",
                *[f"Damage_Down_{s}_StandUp" for s in ("F", "B", "L", "R")], "Damage_Down_Half_StandUp",
                "Damage_Though", "Damage_Burning", "Damage_Electric_St", "Damage_Electric", "Damage_Land", "Damage_Land_Stand",
                "Damage_Swim", "Damage_Underwater", "Guard_Hit"]
# Lifting and throwing (2026-12-01, user: "pickup and throw objects from oot when holding the interact button ... link
# holds it over his head and then he can throw it"; src/lift_throw.inl): the remake's pot (Pod), box and rock sets -
# reaching down (Lift_Ready_*), lifting overhead (Lift_Up_*), carrying standing / running (Pose_*, Pose_*_Run), the throw
# (Lift_Throw_*) and setting it down (Lift_Put_Box / Lift_Put_Stand_Box). Sampled with
#     AnimSample.exe extracted work\link_lift_anims.json "^(Lift_(Ready|Up|Throw)_(Pod|Box|Rock)|Lift_Put_(Stand_)?Box|Pose_(Pod|Box|Rock)(_Run)?)$" Model\Player_Adult_02_Animation.anim.bfres Model\Player_Adult_03_Animation.anim.bfres
# and the same pattern from Player_Child_02 / 03 into work\link_child_lift_anims.json (merged into the child clips).
SRC_LIFT = ROOT / "work" / "link_lift_anims.json"
SRC_CHILD_LIFT = ROOT / "work" / "link_child_lift_anims.json"
LIFT_CLIPS = [f"Lift_{s}_{k}" for s in ("Ready", "Up", "Throw") for k in ("Pod", "Box", "Rock")]
LIFT_CLIPS += ["Lift_Put_Box", "Lift_Put_Stand_Box"]
LIFT_CLIPS += [f"Pose_{k}{r}" for k in ("Pod", "Box", "Rock") for r in ("", "_Run")]
SKEL = ROOT / "work" / "oot_skeleton.json"
# Child Link's own clips (2026-11-28: "child link cannot raise shield" - his crouch behind the shield), sampled from
# Player_Child_0*_Animation.anim.bfres the same way: written as "Child_<name>", bones he has no track for at the child
# skeleton's bind; the plugin plays "Child_" clips with their own bone offsets (adult clips get scaled on him).
SRC_CHILD = ROOT / "work" / "link_child_anims.json"
SKEL_CHILD = ROOT / "work" / "oot_skeleton_child.json"
CHILD_CLIPS = ["Guard_Crouch", "Boomerang_Charge_ShieldGuard",
               # the slingshot (2026-11-28: "child links slingshot has no animations"): raise, aim, shoot, reload
               "Sling_Attack_Charge_St", "Sling_Attack_Charge", "Sling_Attack_Shoot", "Sling_Attack_Load",
               # standing behind the shield (2026-11-28: "still doing that crouch/duck thing instead of holding up his shield")
               "LockOn_Wait_ShieldGuard",
               # the Deku Stick held one-handed like the sword (2026-11-28: the remake's upright two-hand stick hold read as "the bow animation")
               "Pose_Sword",
               # the boomerang held back by his head while aiming (2026-11-29; the ShieldGuard one read as a bow draw)
               "Boomerang_Charge",
               # the throw and catch, and the Deku Nut thrown at his feet (2026-11-29: "the actual throw animation is still
               # shoot a bow", "deku nuts dont have there own animation when playing as child link")
               "Boomerang_Throw", "Boomerang_Catch", "DekuNut_Throw",
               # (2026-11-29) the Deku Stick's overhead slam on RT (stored as "Child_DekuStick_Attack_Vertical", 31
               # characters); bombs lifted, thrown and set down; the bombchu held and set down; the boomerang held
               "DekuStick_Attack_Vertical1_AdvanceZero", "Lift_Up_Bomb", "Lift_Throw_Bomb", "Lift_Put_Bomb",
               "Pose_BombChu", "Lift_Put_BombChu", "Pose_Boomerang",
               # young Link holding a found item up (2026-11-29: "the animation when link finds something new isnt
               # playing correctly" - child Link had no item-get pose)
               "Evt_Get",
               # the real item get: Link raising the found item over his head and holding it there (2026-11-29: the
               # remake's Evt_Get keeps his hands at his waist - "link doesnt hold the item above his head")
               "Demo_Get_Child", "Demo_Get_Child_Loop",
               # his standing legs under the boomerang / slingshot aim (2026-11-29: "young link is doing a crouch before he
               # throws his boomerang or shoots his slingshot"; frame 0 only, from Player_Child_04_Animation.anim.bfres)
               "Wait",
               # lifting and throwing (SRC_CHILD_LIFT, 2026-12-01)
               *LIFT_CLIPS]
OUT = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeLinkAnims.bin"
FPS = 30.0
CLIPS = ["Stair_HandClimb_90cm", "Stair_HandClimb_90cm_Sword", "Stair_HandClimb_140cm", "Stair_HandClimb_140cm_Sword",
         "Cliff_Hold_Jump", "Cliff_Climb_Ed", "Cliff_Climb_Ed_Sword", "Swim_Wait", "Swim_Move", "Pose_Hook", "Jump", "Face_Blink", "Evt_Get", "Wall_Hit_Hook", "Cliff_Climb_Ed_Hook",
         "Wait_Hammer",
         # the Biggoron Sword (SRC_LSWORD); the Horizontal ones are stored cut to 31 characters
         "LSword_Attack_Horizontal1_From_L", "LSword_Attack_Horizontal2_From_R", "LSword_Attack_Vertical1_From_L",
         "LSword_Attack_Horizontal6_From_R", "LSword_Attack_Jump_Land", "Pose_LSword",
         # adult Link raising a found item over his head and holding it (SRC_GET; Player_Adult_Demo_Animation)
         "Demo_Get_Adult", "Demo_Get_Adult_Loop",
         # riding (2026-11-29: "links riding animation doesnt fit the horse"): the remake's rider set from
         # Player_Adult_02_H_Animation, the same lengths as Epona's gaits so they keep in step (src/rider_pose.inl)
         "Horse_Wait", "Horse_Move_Gear_1", "Horse_Move_Gear_2", "Horse_Move_Gear_3", "Horse_Move_Gear_Top",
         "Horse_Move_Back", "Horse_Wait_Curve_L_Loop", "Horse_Wait_Curve_R_Loop", "Horse_Jump_Gear_Top",
         "Horse_Free_Fall_Ed",
         # mounted combat (2026-11-29: "a mounted combat system like the one in oot" - OoT on Epona is the bow only):
         # holding the bow riding, the draw, the aim, the shot, the reload, and being hit on horseback
         "Pose_Horse_Bow", "Pose_Horse_Bow_Gear_3", "Pose_Horse_Bow_Gear_Top", "Horse_Bow_Attack_Charge_St",
         "Horse_Bow_Attack_Charge", "Horse_Bow_Attack_Shoot", "Horse_Bow_Attack_Load", "Horse_Damage",
         # the hookshot flight (SRC_HOOKMOVE)
         "Hook_Move_D90", "Hook_Move_D45", "Hook_Move", "Hook_Move_U45", "Hook_Move_U90",
         "Hook_Move_Ed_D90", "Hook_Move_Ed_D45", "Hook_Move_Ed", "Hook_Move_Ed_U45", "Hook_Move_Ed_U90",
         "Hook_Move_Cliff_Ed_U90",
         # the remake's wall climb, on Skyrim walls climbed with the FreeClimb mod (2026-11-29: "take the climbing
         # animation that link uses in oot and make it compatible with this mod"; src/freeclimb_pose.inl). From
         # SRC (sampled with the mantle clips): hanging, moving slow / fast in eight directions, hops, the catch, the top
         "Wall_Climb_Wait", "Wall_Climb_Ready", "Wall_Climb_Up_Ed",
         *[f"Wall_Climb_Move_{s}_{d}" for s in ("Slow", "Fast") for d in ("U", "UR", "R", "DR", "D", "DL", "L", "UL")],
         "Wall_Climb_Jump_U_FootL", "Wall_Climb_Jump_U_FootR", "Wall_Climb_Jump_L", "Wall_Climb_Jump_R",
         "Wall_Climb_Jump_UL", "Wall_Climb_Jump_UR",
         # doors and chests (SRC_DOOR)
         "DoorPushOpenL_0cm_F_Ang0_FootL", "DoorPushOpenL_45cm_F_Ang0_FootL", "Demo_Front_OpenTreasureBox_Adult",
         # hit reactions (SRC_DAMAGE, DAMAGE_CLIPS); the suffix is the side the hit comes from, each launch lands in
         # the get-up of the same letter; Knockback: a blocked power attack shoves him back behind the shield
         *DAMAGE_CLIPS, "Knockback",
         # deaths (SRC_DEATH); Die_Heavy_Underwater: on the bottom in the Iron Boots (adult only)
         *DEATH_CLIPS, "Die_Heavy_Underwater",
         # rolling into a wall (SRC_WALLHIT)
         "Wall_Hit",
         # lifting and throwing (SRC_LIFT)
         *LIFT_CLIPS]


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
    for extra in (SRC_SWIM, SRC_HOOK, SRC_AIR, SRC_FACE, SRC_GET, SRC_HAMMER, SRC_LSWORD, SRC_HOOKMOVE, SRC_DOOR, SRC_DAMAGE, SRC_DEATH, SRC_WALLHIT, SRC_LIFT):
        if extra.exists():
            data.update(json.loads(extra.read_text()))
    clips = list(CLIPS)
    if SRC_CHILD.exists():
        child_data = json.loads(SRC_CHILD.read_text())
        if SRC_CHILD_LIFT.exists():
            child_data.update(json.loads(SRC_CHILD_LIFT.read_text()))
        for c in CHILD_CLIPS:
            data["Child_" + c] = child_data[c]
            clips.append("Child_" + c)
    if SRC_CHILD_DAMAGE.exists():  # young Link's own damage set (src/hit_react.inl prefers it on him)
        child_damage = json.loads(SRC_CHILD_DAMAGE.read_text())
        for c in DAMAGE_CLIPS:
            data["Child_" + c] = child_damage[c]
            clips.append("Child_" + c)
    if SRC_CHILD_WALLHIT.exists():  # young Link's own bonk
        data["Child_Wall_Hit"] = json.loads(SRC_CHILD_WALLHIT.read_text())["Wall_Hit"]
        clips.append("Child_Wall_Hit")
    if SRC_CHILD_DEATH.exists():  # young Link's own deaths
        child_death = json.loads(SRC_CHILD_DEATH.read_text())
        for c in DEATH_CLIPS:
            data["Child_" + c] = child_death[c]
            clips.append("Child_" + c)
    skel_names = {j["name"] for j in json.loads(SKEL.read_text())} | {j["name"] for j in json.loads(SKEL_CHILD.read_text())}
    bones = sorted({k.split("|")[0] for c in clips for k in data[c]["bones"]})
    skel = {j["name"]: np.array(j["local"], np.float64).reshape(4, 4) for j in json.loads(SKEL.read_text())}
    skel_child = {j["name"]: np.array(j["local"], np.float64).reshape(4, 4) for j in json.loads(SKEL_CHILD.read_text())}
    missing = [b for b in bones if b not in skel_names]
    if missing:
        raise SystemExit(f"animated bones not in Link's skeleton: {missing}")
    if max(len(b) for b in bones) >= 32:
        raise SystemExit("bone name too long for char[32]")
    # clip names are char[32] too (31 + NUL). 2026-11-28: "Child_Boomerang_Charge_ShieldGuard" (34) was written whole
    # and shifted the rest of the file - the plugin refused all of it ("cut short": no climbs, swim, hammer hold...).
    # Longer names are cut to 31; the plugin's lookup compares the first 31 characters.
    def clip_key(n: str) -> bytes:
        b = n.encode()
        if len(b) > 31:
            print(f"warning: clip name {n!r} is {len(b)} bytes; stored as {b[:31].decode()!r}")
        return b[:31]
    keys = [clip_key(c) for c in clips]
    if len(set(keys)) != len(keys):
        raise SystemExit("two clip names are the same in their first 31 bytes")
    out = bytearray(b"LNKA" + struct.pack("<3I", 1, len(bones), len(clips)))
    for b in bones:
        out += b.encode().ljust(32, b"\0")
    for name in clips:
        tracks = {k.split("|")[0]: np.array(v, np.float64) for k, v in data[name]["bones"].items()}
        frames = min(len(t) for t in tracks.values())
        block = np.zeros((frames, len(bones), 8), np.float32)
        for bi, b in enumerate(bones):
            t = tracks.get(b)
            if t is None:
                # a bone this clip has no track for (face bones, the other age's bones): its bind pose
                L = skel_child[b] if (name.startswith("Child_") or b not in skel) and b in skel_child else skel[b]
                q = mat_to_quat(L[:3, :3] / np.linalg.norm(L[:3, 0]))
                block[:, bi, :3] = L[:3, 3]
                block[:, bi, 3:7] = q
                block[:, bi, 7] = -1.0  # untracked: the plugin leaves the bone alone (bind kept for reference)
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
        out += clip_key(name).ljust(32, b"\0") + struct.pack("<If3f", frames, FPS, *root.tolist())
        out += block.tobytes()
        print(f"{name}: {frames} frames, root motion {np.round(root, 3).tolist()} m")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(bytes(out))
    print(f"{len(bones)} bones, {len(clips)} clips -> {OUT} ({len(out) / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
