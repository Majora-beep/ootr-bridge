"""The remake's own models in place of Relics of Hyrule's (user, 2026-11-29: "ive installed relics of hyrule ... i also
want you to replace all items you can in relics of hyrule with the meshes from OOT").

Relics of Hyrule (RelicsofHyruleDragonborn.esp) points its records at loose NIFs under its own meshes\\ folder. This
writes a NIF of the remake's model at each of those paths, so an MO2 mod above Relics of Hyrule ("OoTBridge Relics
Models") overrides them: the records, their stats, scripts and quests stay Relics of Hyrule's, only the look changes.
Only paths that exist in Relics of Hyrule's own folder are written (never a vanilla path such as the wine bottle its
"Message in a Bottle" uses, which would change every wine bottle in the game).

What gets replaced (RELICS below; Relics of Hyrule mesh path -> remake model):
  swords  Master Sword (sleeping / awakened / true / LttP / false), corrupt ones -> the dark Master Sword, Kokiri Sword
          (+ duplicate, reforged), Biggoron's Sword and Giant's Knife; each with the remake's sheath as Skyrim's
          scabbard ("Scb" node). Megaton Hammer, Hookshot, Longshot.
  shields Deku, Hylian, dark Hylian; the Lens of Truth and Stone of Agony shield-slot items. (The Mirror Shield of the
          Desert keeps Relics of Hyrule's mesh: it has the original OoT logo, the remake's doesn't.)
  masks   Keaton Mask, Mask of Truth, Zora Mask: every race variant, skinned to the head bone like the original.
  misc    Ocarina of Time, Fairy Ocarina, rupees (green, blue, red, yellow, purple, orange, silver, gold, rupoor), Gold
          Skulltula Token, Heart Container, Piece of Heart, Stone of Agony, the three Spiritual Stones, Magic Beans, Lens
          of Truth, Silver / Golden Scale, Goron's Bracelet, Silver / Golden Gauntlets, Iron / Hover Boots (the ground
          models of those armor pieces; worn on a Skyrim body they stay Relics of Hyrule's).
Left alone: bows (Skyrim bows are rigged for the string), arrows and bombs (projectile models), worn body armor, and
everything without an OoT counterpart (Majora's Mask, Wind Waker / Twilight Princess items, the dungeons).

Frames:
  hand items  the remake's model frame is its hand joint's (Weapon_L / Weapon_R: blade or handle +Z, grip at the
              origin, measured 2026-11-22, tools/weapon_fit_check.py); Skyrim weapon NIFs have the grip at the origin and
              the blade +Y: (x, y, z) -> (x, z, -y). Link holds them on the same joint in the bridge, so they sit there
              exactly as in OoT. The sheath goes in "Scb" as modelled (the remake models it around the sword's grip
              origin, its opening at the guard: Kokiri 0.11 m, Master 0.12 m up the blade).
  shields     the remake's shield: front +Y, up +Z (joint frame). Fitted into Relics of Hyrule's shield: front along
              its thinnest axis, on the side its mass is (the face), up +Y, centred on its box.
  masks       the remake's model space (Y up, facing +Z, Link's left +X) -> Skyrim's (Z up, facing +Y, right +X), scaled
              to the original mask's height (the remake's masks are child Link's), centred on it, skinned 100% to the
              original's head bone with its bind transforms.
  misc        laid like the original: the model's box axes matched longest-to-longest, centred on the original.
Lengths: the remake's metres x 70 (the bridge's Skyrim units per metre), except masks (fitted). So the Kokiri Sword and
the Deku Shield are child Link's size, the Biggoron's Sword and Mirror Shield adult Link's; the root's NiStringExtraData
"OoTBridgeGear" = "true-scale" tells the bridge to hold them at that size (no GearScale / ShieldScale / ChildGearScale).
Collision: where the original has Havok collision, its rigid body (layer, mass, motion) is kept and the shape becomes a
convex box around the new model; BSXFlags copied.

    python -I tools/export_relics_nifs.py [--roh <Relics of Hyrule mod folder>] [--no-export] [--only <substring>]
out: work/relics_models/meshes/<Relics of Hyrule path>.nif, work/relics_models/textures/oot/relics/*.dds,
     work/relics_models/report.json. Game-derived: stays local (the .gitignore whitelist leaves work/ out).
Deploy: copy work/relics_models/* into the MO2 mod "OoTBridge Relics Models" and put it above Relics of Hyrule.
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import shutil
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
ARGV = list(sys.argv[1:])  # export_drop_nifs.py empties sys.argv when it loads
spec = importlib.util.spec_from_file_location("eitems", ROOT / "tools" / "export_item_nifs.py")
EI = importlib.util.module_from_spec(spec)
spec.loader.exec_module(EI)
spec = importlib.util.spec_from_file_location("edrops", ROOT / "tools" / "export_drop_nifs.py")
ED = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ED)
pynifly, PynBufferTypes, TransformBuf = EI.pynifly, EI.PynBufferTypes, EI.TransformBuf
bhkConvexVerticesShapeProps = pynifly.bhkConvexVerticesShapeProps

OUT = ROOT / "work" / "relics_models"
TEX_PREFIX = "textures\\oot\\relics\\"
UNITS = EI.UNITS
HAVOK = 69.99124  # Skyrim SE: NIF units per Havok unit
CFG = ROOT / "ootr_paths.json"

# remake models (romfs Model/<file>.bfres.zs, Switch Toolbox model name)
MODELS = {
    "sword_master": "Weapon_Sword_Master.Weapon_Sword_Master",
    "sword_master_dark": "Weapon_Sword_Master_Dark.Weapon_Sword_Master_Dark",
    "sword_kokiri": "Weapon_Sword_Kokiri.Weapon_Sword_Kokiri",
    "sword_biggoron": "Weapon_Sword_Biggoron.Weapon_Sword_Biggoron",
    "sheath_master": "Weapon_Sheath_Master.Weapon_Sheath_Master",
    "sheath_master_dark": "Weapon_Sheath_Master_Dark.Weapon_Sheath_Master_Dark",
    "sheath_kokiri": "Weapon_Sheath_Kokiri.Weapon_Sheath_Kokiri",
    "sheath_biggoron": "Weapon_Sheath_Biggoron.Weapon_Sheath_Biggoron",
    "hammer": "Item_Hammer.Item_Hammer",
    "hookshot": "Item_Hookshot.Item_Hookshot_Body",
    "shield_deku": "Weapon_Shield_Deku.Weapon_Shield_Deku",
    "shield_hylian": "Weapon_Shield_Hylian.Weapon_Shield_Hylian",
    "shield_hylian_dark": "Weapon_Shield_Hylian_Dark.Weapon_Shield_Hylian_Dark",
    "mask_keaton": "Armor_Child_Mask_Keaton.Armor_Child_Mask_Keaton",
    "mask_truth": "Armor_Child_Mask_Truth.Armor_Child_Mask_Truth",
    "mask_zora": "Armor_Child_Mask_Zora.Armor_Child_Mask_Zora",
    "ocarina_time": "Item_Ocarina_Time.Item_Ocarina_Time",
    "ocarina_fairy": "Item_Ocarina_Fairy.Item_Ocarina_Fairy",
    "rupee": "Obj_Rupee.Obj_Rupee",
    "rupee_silver": "Obj_Rupee.Obj_Rupee_Silver",
    "rupee_gold": "Obj_Rupee.Obj_Rupee_Gold",
    "token_gold": "Obj_Token_Gold.Obj_Token_Gold",
    "heart_container": "Obj_Heart_Container.Obj_Heart_Container",
    "heart_piece": "Obj_Heart_Piece.Obj_Heart_Piece",
    "agony": "Item_AgonyStone.Item_AgonyStone",
    "stone_forest": "Item_Stone_Forest.Item_Stone_Forest",
    "stone_fire": "Item_Stone_Fire.Item_Stone_Fire",
    "stone_water": "Item_Stone_Water.Item_Stone_Water",
    "bean": "Item_MagicBean.Item_MagicBean",
    "lens": "Item_GlassTruth.Item_GlassTruth",
    "scale_silver": "Item_Scale_Silver.Item_Scale_Silver",
    "scale_gold": "Item_Scale_Gold.Item_Scale_Gold",
    "bow": "Weapon_Range_Bow.Weapon_Range_Bow",
    "bracelet": "Item_Gauntlet_Goron.Item_Gauntlet_Goron",
    "gauntlet_silver": "Armor_Adult_Gauntlet_Silver.Armor_Adult_Gauntlet_Silver",
    "gauntlet_gold": "Armor_Adult_Gauntlet_Gold.Armor_Adult_Gauntlet_Gold",
    "boots_iron": "Armor_Adult_HeavyBoot.Armor_Adult_HeavyBoot",
    "boots_hover": "Armor_Adult_HoverBoot.Armor_Adult_HoverBoot",
}

HOOK_PARTS = ["HookShot_Body_01", "HookShot_Hook_01"]
LONG_PARTS = ["HookShot_Body_01", "LongHook_Body_01", "LongHook_Hook_01"]
# OoT's rupee colours on the grey rupee (export_drop_nifs.py RUPEES + the ones Relics of Hyrule adds)
RUPEE_TINTS = dict(ED.RUPEES, yellow=(1.0, 0.85, 0.2), purple=(0.65, 0.3, 1.0), orange=(1.0, 0.5, 0.12),
                   black=(0.12, 0.1, 0.14))

MS = "Weapons\\hylian\\MasterSword\\"
HS = "Weapons\\hylian\\Hookshot\\"
MM = "Armor\\majorasmask\\"
RUP = "clutter\\_NoxyGame\\Rupees\\"
# kind: weapon | shield | mask | misc.  "files": paths under Relics of Hyrule's meshes\ ("*" globs one folder).
RELICS = [
    dict(model="sword_master", sheath="sheath_master", kind="weapon", glow="Blade_Mark",
         files=[MS + "MasterSword_Sleeping.nif", MS + "MasterSword_Awakened.nif", MS + "MasterSword_True.nif",
                MS + "MasterSword_LttP.nif", MS + "False\\masterswordbland.nif"]),
    dict(model="sword_master_dark", sheath="sheath_master_dark", kind="weapon",
         recolor="darklink_sword", sheath_recolor="darklink_sheath",
         files=[MS + "Mastersword_Corrupt.nif", MS + "MasterSword_CorruptDeep.nif"]),
    dict(model="sword_kokiri", sheath="sheath_kokiri", kind="weapon",
         files=["Weapons\\Oot\\KokiriSword.nif", "Weapons\\Oot\\Duplicate\\KokiriSwordDupe.nif",
                "Weapons\\Oot\\KokiriSwordReforged.nif"]),
    dict(model="sword_biggoron", sheath="sheath_biggoron", kind="weapon",
         files=["Weapons\\hylian\\Goron\\1stPersonbiggoronSword.nif", "Weapons\\hylian\\Goron\\giantsknife.nif"]),
    dict(model="hammer", kind="weapon",
         files=["Weapons\\hylian\\Megaton Hammer\\1stpersonMegatonHammer.nif",
                "Weapons\\hylian\\Megaton Hammer\\MegatonHammer - Copy.nif"]),
    dict(model="hookshot", parts=HOOK_PARTS, kind="weapon",
         files=[HS + "Hookshot.nif", HS + "HookshotNoHook.nif", HS + "HookshotDagger.nif", HS + "HookshotAxe.nif"]),
    dict(model="hookshot", parts=LONG_PARTS, kind="weapon", files=[HS + "Longshot.nif", HS + "LongshotNoHook.nif"]),
    # the Fairy Bow (user, 2026-11-29: "can you also grab the fairy bow from oot?"): rigged, see write_bow
    dict(model="bow", kind="bow", files=["Weapons\\hylian\\Bows\\FairyBow.nif", "Weapons\\hylian\\Bows\\FairyBowEnhanced.nif"]),
    dict(model="shield_deku", kind="shield", files=["Armor\\hylian\\Deku\\DekuShield.nif"]),
    dict(model="shield_hylian", kind="shield",
         files=["Armor\\hylian\\HylianShield.nif", "Armor\\hylian\\Bigger\\OoT\\HylianShield.nif"]),
    dict(model="shield_hylian_dark", kind="shield",
         files=["Armor\\hylian\\Dark shield\\DarkShieldAwake.nif", "Armor\\hylian\\Bigger\\Dark shield\\DarkShieldAwake.nif"]),
    # the Mirror Shield of the Desert stays Relics of Hyrule's own OotMShield.nif / OotMShield2.nif (user, 2026-11-29: "can
    # you use the mirror shield mesh in my mods folder, it has the og oot logo on in instead of the new one")
    dict(model="lens", kind="misc", files=["clutter\\triforce\\LensofTruthShield.nif", "clutter\\triforce\\LensofTruth.nif"]),
    dict(model="agony", kind="misc", files=["clutter\\Skulltula\\StoneofAgonyShield.nif", "clutter\\Skulltula\\StoneofAgony.nif"]),
    dict(model="mask_keaton", kind="mask", files=[MM + "keaton\\Clean\\keaton.nif", MM + "keaton\\Clean\\keatonargonian.nif",
                                                  MM + "keaton\\Clean\\keatonkhajiitorc.nif", MM + "keaton\\keaton.nif"]),
    dict(model="mask_keaton", kind="misc", files=[MM + "keaton\\Clean\\keatonground.nif", MM + "keaton\\keatonground.nif"]),
    dict(model="mask_truth", kind="mask", files=[MM + "MaskofTruth\\maskArg.nif", MM + "MaskofTruth\\maskcirclet.nif",
                                                 MM + "MaskofTruth\\maskcircletElf.nif", MM + "MaskofTruth\\maskcircletOrc.nif",
                                                 MM + "MaskofTruth\\maskkhajiit.nif"]),
    dict(model="mask_truth", kind="misc", files=[MM + "MaskofTruth\\Maskground.nif"]),
    dict(model="mask_zora", kind="mask", files=[MM + "ZoraGoron\\tribun_mask*.nif"]),
    dict(model="mask_zora", kind="misc", files=[MM + "ZoraGoron\\tribun_gnd_female.nif"]),
    dict(model="ocarina_time", kind="misc", files=["ocarinaoftime\\ocarina of time.nif"]),
    dict(model="ocarina_fairy", kind="misc", files=["ocarinaoftime\\FairyOcarina.nif"]),
    *[dict(model="rupee", tint=c, kind="misc", files=[RUP + f]) for c, f in
      (("green", "green_rupee.nif"), ("blue", "Blue_rupee.nif"), ("red", "Red_rupee.nif"), ("yellow", "Yellow_rupee.nif"),
       ("purple", "Purple_rupee.nif"), ("orange", "Orange_rupee.nif"), ("black", "Black_rupee.nif"))],
    dict(model="rupee_silver", kind="misc", files=[RUP + "Silver_rupee.nif"]),
    dict(model="rupee_gold", kind="misc", files=[RUP + "Gold_rupee.nif"]),
    dict(model="token_gold", kind="misc", files=["clutter\\Skulltula\\skulltoken.nif"]),
    dict(model="heart_container", kind="misc", files=["clutter\\Skulltula\\HeartContainer.nif"]),
    dict(model="heart_piece", kind="misc", files=["Armor\\hylian\\Rings\\Necklaces\\PieceHeartgo.nif"]),
    dict(model="stone_forest", kind="misc", files=["clutter\\rohspiritualstones\\RoHKokiriEmerald.nif"]),
    dict(model="stone_fire", kind="misc", files=["clutter\\rohspiritualstones\\RoHGoronRuby.nif"]),
    dict(model="stone_water", kind="misc", files=["clutter\\rohspiritualstones\\RoHZoraSapphire.nif"]),
    dict(model="bean", kind="misc", files=["clutter\\Hylianplants\\MagicBeans\\MagicBeans.nif"]),
    dict(model="scale_silver", kind="misc", files=["Armor\\hylian\\Amulets\\SilverScale\\dibellaamuletgo.nif"]),
    dict(model="scale_gold", kind="misc", files=["Armor\\hylian\\Amulets\\GoldenScale\\kynarethamuletgo.nif"]),
    dict(model="bracelet", kind="misc", files=["Armor\\hylian\\Bracelets\\GoronBraceletgo.nif"]),
    dict(model="gauntlet_silver", kind="misc", side="left", files=["Armor\\SilverGauntlets\\m\\gauntletsgnd.nif"]),
    dict(model="gauntlet_gold", kind="misc", side="left", files=["Armor\\GoldenGauntlets\\GoldenGauntletsgo.nif"]),
    dict(model="boots_iron", kind="misc", files=["Armor\\hylian\\Boots\\TheIronbootsg.nif",
                                                 "Armor\\hylian\\Boots\\TheIronBootsEnhancedG.nif"]),
    dict(model="boots_hover", kind="misc", files=["Armor\\hylian\\Boots\\hoverbootsgnd.nif"]),
]


# ---------------------------------------------------------------- the original NIF

def mat4(tb) -> np.ndarray:
    m = np.eye(4)
    m[:3, :3] = np.array([[tb.rotation[r][c] for c in range(3)] for r in range(3)]) * tb.scale
    m[:3, 3] = [tb.translation[i] for i in range(3)]
    return m


def read_original(path: Path) -> dict:
    """What the replacement keeps of Relics of Hyrule's NIF: root type and name, BSXFlags, collision body, the box of
    its geometry (root space; shapes in skin space for skinned ones) and, for skinned shapes, the bone setup."""
    nif = pynifly.NifFile(str(path))
    root = nif.rootNode
    info = {"root_type": root.blockname, "root_name": root.name, "bsx": None, "body": None, "material": 0,
            "skin": None}
    for ed in root.extra_data():
        if ed.blockname == "BSXFlags":
            info["bsx"] = int(ed.properties.integerData)
    coll = root.collision_object
    if coll is not None and coll.body is not None:
        info["body"] = coll.body.properties
        info["coll_flags"] = coll.flags
        try:
            info["material"] = int(coll.body.shape.properties.bhkMaterial)
        except Exception:
            pass
    pts = []
    best = None
    for s in nif.shapes:
        if s.name.lower().startswith("blood"):
            continue
        v = np.asarray(s.verts, float)
        if not len(v):
            continue
        skinned = bool(getattr(s, "has_skin_instance", False)) and s.bone_names
        if skinned:
            pts.append(v)   # skinned verts are already in the skin's (skeleton) space
            if best is None or len(v) > len(best.verts):
                best = s
        else:
            g = mat4(s.global_transform)
            pts.append(v @ g[:3, :3].T + g[:3, 3])
    if not pts:
        raise SystemExit(f"{path}: no geometry")
    allp = np.vstack(pts)
    info["lo"], info["hi"] = allp.min(0), allp.max(0)
    if best is not None:
        bones = list(best.bone_names)
        head = next((b for b in bones if "head" in b.lower()), bones[0])
        node = nif.nodes.get(head)
        info["skin"] = {"bone": head, "global_to_skin": best.global_to_skin,
                        "skin_to_bone": best.get_shape_skin_to_bone(head),
                        "bone_xform": node.transform if node is not None else None}
    return info


# ---------------------------------------------------------------- placing the remake's model

def model_parts(key: str, parts=None, side=None) -> tuple[list, dict]:
    m = EI.read_model(key)
    # older exports (e.g. Weapon_Sword_Master, 2026-11-22) list only the maps after the normal map in the DAE although
    # the colour PNG is there: take <prefix>_Alb.png next to the material's normal map
    for mat, files in m["mats"].items():
        if any(not f.endswith("_Nrm.png") for f in files if f.endswith("_Alb.png") or "_Emc" in f):
            continue
        nrm = next((f for f in files if f.endswith("_Nrm.png")), None)
        if nrm and (m["dir"] / nrm.replace("_Nrm.png", "_Alb.png")).exists():
            m["mats"][mat] = [nrm.replace("_Nrm.png", "_Alb.png")] + [f for f in files if f]
        elif not any(f and not f.endswith("_Nrm.png") for f in files):
            # a glassy inner layer with a normal map only (Heart Piece Glass_Inner): the model's own colour / glow map
            own = sorted(m["dir"].glob("*_Alb.png")) or sorted(m["dir"].glob("*_Emc.png"))
            if own:
                m["mats"][mat] = [own[0].name] + [f for f in files if f]
    out = []
    for g in m["geoms"].values():
        if parts is not None and g["part"] not in parts:
            continue
        tris = g["tris"]
        if side == "left":   # one gauntlet of the pair: Link's left is the remake's +X
            keep = (g["pos"][tris][:, :, 0] > 0).all(axis=1)
            tris = tris[keep]
            if not len(tris):
                continue
        used, inv = np.unique(tris, return_inverse=True)
        out.append(dict(part=g["part"], material=g["material"], pos=g["pos"][used].copy(), nrm=g["nrm"][used].copy(),
                        uv=g["uv"][used], tris=inv.reshape(-1, 3)))
    if not out:
        raise SystemExit(f"{key}: no meshes ({parts})")
    # the remake's clear-coat passes (e.g. the Master Sword's Grip_Coart, Mt_*_Coat) lie exactly on another mesh: in
    # Skyrim the two would z-fight (a speckled hilt), so the coat copy goes
    keep = []
    for p in out:
        twin = p["material"].endswith("_Coat") and any(
            q is not p and len(q["pos"]) == len(p["pos"]) and  # same vertices, in any order
            np.allclose(np.sort(q["pos"], axis=0), np.sort(p["pos"], axis=0), atol=1e-5) for q in out)
        if not twin:
            keep.append(p)
    return keep, m


def transformed(parts: list, R: np.ndarray, scale: float, offset=np.zeros(3)) -> list:
    out = []
    for p in parts:
        q = dict(p)
        q["pos"] = (p["pos"] @ R.T) * scale + offset
        n = p["nrm"] @ R.T
        q["nrm"] = n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
        out.append(q)
    return out


def bounds(parts: list) -> tuple[np.ndarray, np.ndarray]:
    allp = np.vstack([p["pos"] for p in parts])
    return allp.min(0), allp.max(0)


def recentre(parts: list, target_centre: np.ndarray) -> list:
    lo, hi = bounds(parts)
    d = target_centre - (lo + hi) / 2
    for p in parts:
        p["pos"] = p["pos"] + d
    return parts


# hand joint frame -> Skyrim weapon frame: (x, y, z) -> (x, z, -y)
R_WEAPON = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float)
# remake model space (Y up, facing +Z, left +X) -> Skyrim model space (Z up, facing +Y, right +X)
R_MODEL = np.array([[-1, 0, 0], [0, 0, 1], [0, 1, 0]], float)


# The Master Sword's glow (user, 2026-11-29: "add a custom glow effect to the master sword ... similar to the glow effect
# that the master sword has in botw/totk ... glow when the enchantment is active"): two shells round the blade (the
# part's vertices above the guard), pushed out along the normals - a tight core and a wide soft halo - additive and
# self-lit in BotW's cyan with a black colour map, so only the emissive shows. They hang under the node
# "MasterSwordGlow", hidden in the NIF; src/master_sword.inl shows it and fades its emissive in and out.
GLOW_SHELLS = (("core", 0.004, 1.0), ("halo", 0.016, 0.45))   # name, metres out along the normals, brightness
GLOW_ABOVE = 0.17                                               # metres up the blade: above the guard


def glow_parts(parts: list, part_name: str) -> list:
    blade = next(p for p in parts if p["part"] == part_name)
    keep = (blade["pos"][blade["tris"]][:, :, 2] > GLOW_ABOVE).all(axis=1)
    used, inv = np.unique(blade["tris"][keep], return_inverse=True)
    out = []
    for name, d, bright in GLOW_SHELLS:
        pos = blade["pos"][used] + blade["nrm"][used] * d
        out.append(dict(part=f"Glow_{name}", material="", pos=pos, nrm=blade["nrm"][used].copy(),
                        uv=np.zeros((len(used), 2)), tris=inv.reshape(-1, 3), glow=bright))
    return out


# The corrupt Master Swords in Dark Link's colours (user, 2026-11-29: "yes give it a dark look, it should look like this
# color paletter wise" - the "Master Sword Dark Link Edition": silver blade, black hilt, red grip wrap, red gem - then
# "use the scabbard color palette from this": a black scabbard with silver trim). The remake's Dark Link sword has the
# normal sword's light colour map (its darkness is Dark Link's shader), so its albedo is recoloured by hue:
#   darklink_sword:  blue-purple hilt -> black gunmetal; green grip wrap and gold / beige accents (the gem) -> red; the
#                    pale steel blade stays
#   darklink_sheath: blue body -> black; gold trim -> silver-white; brown strap -> near black
def _hsv(rgb: np.ndarray):
    mx, mn = rgb.max(-1), rgb.min(-1)
    d = mx - mn
    h = np.zeros_like(mx)
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    nz = d > 1e-6
    hr = nz & (mx == r)
    hg = nz & (mx == g) & ~hr
    hb = nz & ~hr & ~hg
    h[hr] = ((g - b)[hr] / d[hr]) % 6
    h[hg] = (b - r)[hg] / d[hg] + 2
    h[hb] = (r - g)[hb] / d[hb] + 4
    return h * 60.0, np.where(mx > 1e-6, d / np.maximum(mx, 1e-6), 0.0), mx


def recolor_rgb(rgb: np.ndarray, mode: str) -> np.ndarray:
    h, s, v = _hsv(rgb)
    out = rgb.copy()
    blue = (h >= 195) & (h <= 290) & (s > 0.2)
    green = (h >= 55) & (h < 170) & (s > 0.18)
    gold = (h >= 20) & (h < 55) & (s > 0.12)
    brown = (h < 40) & (s > 0.3) & (v < 0.5)
    black = np.array([0.075, 0.075, 0.085])  # gunmetal, a touch of blue as in the reference's hilt
    red = np.array([0.72, 0.05, 0.07])
    if mode == "darklink_sword":
        out[blue] = black + (v[blue] - v[blue].mean() if blue.any() else 0)[:, None] * 0.25
        # the gem: a warm pale grey (red above blue, ~(0.75, 0.70, 0.70)); the blade's greys are cool (blue-cyan)
        warm = ((h < 50) | (h > 330)) & (s > 0.035) & (s <= 0.12) & (v > 0.4)
        for m_ in (green, gold, warm):
            out[m_] = red[None, :] * np.clip(0.55 + v[m_] * 0.6, 0, 1.2)[:, None]
    elif mode == "darklink_sheath":
        out[blue] = black + (v[blue] - v[blue].mean() if blue.any() else 0)[:, None] * 0.2
        out[brown & ~blue] = black * 1.4
        # steel, not white (user: "the scabbard parts look white instead of a steel/silver color"): mid grey with a
        # faint cool tint, the texture's own shading kept
        steel = np.clip(0.36 + 0.34 * v[gold & ~brown], 0, 1)
        out[gold & ~brown] = np.stack([steel * 0.96, steel, steel * 1.06], -1)
    return np.clip(out, 0, 1)


def recolored(m: dict, mode: str) -> dict:
    """A copy of the model's texture folder with its colour maps recoloured; the model dict pointing at it."""
    from PIL import Image
    d = ROOT / "work" / "relics_tints" / f"{m['key']}_{mode}"
    d.mkdir(parents=True, exist_ok=True)
    for f in Path(m["dir"]).glob("*.png"):
        if f.name.endswith("_Alb.png"):
            a = np.asarray(Image.open(f).convert("RGBA"), np.float32) / 255
            a[..., :3] = recolor_rgb(a[..., :3], mode)
            Image.fromarray((a * 255 + 0.5).astype(np.uint8), "RGBA").save(d / f.name)
        else:
            shutil.copyfile(f, d / f.name)
    return dict(m, key=f"{m['key']}_{mode}", dir=d)


def place_weapon(spec: dict, orig: dict) -> tuple[list, list, dict]:
    parts, m = model_parts(spec["model"], spec.get("parts"))
    if spec.get("recolor"):
        m = recolored(m, spec["recolor"])
    shapes = [(None, parts, m)]
    if spec.get("glow"):
        shapes.append(("MasterSwordGlow", glow_parts(parts, spec["glow"]), m))
    if spec.get("sheath"):
        sp, sm = model_parts(spec["sheath"])   # modelled around the sword's own grip: blade inside as it is
        if spec.get("sheath_recolor"):
            sm = recolored(sm, spec["sheath_recolor"])
        shapes.append(("Scb", sp, sm))
    return [(node, transformed(ps, R_WEAPON, UNITS), mm) for node, ps, mm in shapes], [], {}


def place_shield(spec: dict, orig: dict):
    parts, m = model_parts(spec["model"])
    lo, hi = orig["lo"], orig["hi"]
    ext = hi - lo
    centre = (lo + hi) / 2
    f = int(np.argmin(ext))                      # the face: Relics of Hyrule's thinnest axis
    # facing the side its mass is on (the grip sits near the origin), by the bridge's own test for Link's copy
    # (plugin.cpp ShowGear: front -Z when the main mesh's bound centre is below z -1)
    s = 1.0 if centre[f] >= -1.0 else -1.0
    u = 1 if f != 1 else 2                       # up: +Y (Skyrim's shields), or +Z if the face is along Y
    F, U = np.eye(3)[f] * s, np.eye(3)[u]
    R = np.column_stack([np.cross(F, U), F, U])  # remake X, Y (front), Z (up) -> Skyrim
    out = recentre(transformed(parts, R, UNITS), centre)
    # the bridge reads the front from the biggest piece's centre along Z: keep it 1.5 units on the front's side
    main = max(out, key=lambda p: float(np.ptp(p["pos"], axis=0).max()))
    cz = float((main["pos"][:, f].min() + main["pos"][:, f].max()) / 2)
    if s * cz < 1.5:
        for p in out:
            p["pos"][:, f] += s * (1.5 - s * cz)
    return [(None, out, m)], [], {"face_axis": "XYZ"[f], "face_sign": s}


def place_mask(spec: dict, orig: dict):
    parts, m = model_parts(spec["model"])
    out = transformed(parts, R_MODEL, 1.0)
    lo, hi = bounds(out)
    olo, ohi = orig["lo"], orig["hi"]
    k = (ohi[2] - olo[2]) / max(hi[2] - lo[2], 1e-6)   # fitted to the original's height
    out = recentre(transformed(out, np.eye(3), k), (olo + ohi) / 2)
    return [(None, out, m)], [], {"fit_scale_units_per_m": round(float(k), 2)}


def place_misc(spec: dict, orig: dict):
    parts, m = model_parts(spec["model"], side=spec.get("side"))
    if spec.get("tint"):
        m = ED.tinted_rupee(m, spec["tint"], RUPEE_TINTS[spec["tint"]])
    lo, hi = bounds(parts)
    olo, ohi = orig["lo"], orig["hi"]
    order_src = np.argsort(hi - lo)              # the remake model's axes, shortest first
    order_dst = np.argsort(ohi - olo)            # the original's
    R = np.zeros((3, 3))
    for a, b in zip(order_src, order_dst):
        R[b, a] = 1.0
    if np.linalg.det(R) < 0:                     # keep it a rotation: flip the shortest axis
        R[order_dst[0], order_src[0]] = -1.0
    out = recentre(transformed(parts, R, UNITS), (olo + ohi) / 2)
    return [(None, out, m)], [], {}


PLACE = {"weapon": place_weapon, "shield": place_shield, "mask": place_mask, "misc": place_misc}


# ---------------------------------------------------------------- the Fairy Bow (rigged)
# Skyrim bows are skinned to the vanilla bow rig, which the draw animation (the NIF's behaviour graph, e.g.
# Weapons\Iron\IronBow.hkx) bends: Bow_MidBone (grip) -> Bow_LoBone1 / 2 and Bow_UpBone1 / 2 (the limbs) ->
# Bow_StringBone1 / 2 at the tips. The string is two straight segments: its ends ride the outer limb bones, its middle
# is weighted half and half to the two string bones (Relics of Hyrule's FairyBow.nif, read 2026-11-29), and the draw
# pulls that middle back. The remake's bow (Weapon_Range_Bow) is rigged the same way: Skl_Root (grip), Bow_1 / Bow_2 per
# limb (_L down, _R up), String_1 at the tips and String_2 at the string's middle (z 0). So its own skin weights carry
# over bone for bone:
#   Skl_Root -> Bow_MidBone, Bow_1_L / Bow_2_L -> Bow_LoBone1 / 2, Bow_1_R / Bow_2_R -> Bow_UpBone1 / 2,
#   String_1_L / _R (tips) -> Bow_LoBone2 / Bow_UpBone2, String_2_L / _R (middle) -> Bow_StringBone1 / 2.
# The NIF keeps Relics of Hyrule's rig exactly - bone tree and local transforms, skin-to-bone binds, global-to-skin -
# and its root extra data (behaviour graph, inventory marker, BSX flags, Prn "WeaponBow"); only the mesh is the
# remake's, at its real size: model space (Y up, string +X, limbs +-Z, grip at the origin) -> Skyrim's bow frame
# (limbs +-Y, string -X), which is plugin.cpp's kBowMount turned back, so on Link's hand it sits exactly as in OoT
# ("OoTBridgeGear" = "true-scale").
BOW_BONES = {"Skl_Root": "Bow_MidBone", "Bow_1_L": "Bow_LoBone1", "Bow_2_L": "Bow_LoBone2", "Bow_1_R": "Bow_UpBone1",
             "Bow_2_R": "Bow_UpBone2", "String_1_L": "Bow_LoBone2", "String_1_R": "Bow_UpBone2",
             "String_2_L": "Bow_StringBone1", "String_2_R": "Bow_StringBone2"}


def write_bow(src: Path, out: Path) -> dict:
    rig = pynifly.NifFile(str(src))
    rshape = next(s for s in rig.shapes if s.bone_names)
    bones = list(rshape.bone_names)
    m = EI.read_model("bow")
    _, cloth, feather = EI.templates()
    out.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(out), root_type=rig.rootNode.blockname, root_name=rig.rootNode.name)
    for ed in rig.rootNode.extra_data():   # its behaviour graph, inventory marker, BSX flags and Prn
        p = ed.properties
        if ed.blockname == "BSBehaviorGraphExtraData":
            pynifly.BSBehaviorGraphExtraData.New(nif, name=ed.name, behavior_graph_file=ed.behavior_graph_file,
                                                 controls_base_skeleton=bool(p.controlsBaseSkeleton), parent=nif.rootNode)
        elif ed.blockname == "BSInvMarker":
            pynifly.BSInvMarker.New(nif, name=ed.name, rotation=(p.rot0, p.rot1, p.rot2), zoom=p.zoom, parent=nif.rootNode)
        elif ed.blockname == "BSXFlags":
            pynifly.BSXFlags.New(nif, name=ed.name, flags=p.integerData, parent=nif.rootNode)
        elif ed.blockname == "NiStringExtraData":
            pynifly.NiStringExtraData.New(nif, name=ed.name, string_value=ed.string_data, parent=nif.rootNode)
    pynifly.NiStringExtraData.New(nif, name="OoTBridgeGear", string_value="true-scale", parent=nif.rootNode)
    report, allp = [], []
    for gid, g in m["geoms"].items():
        sk = m["skins"].get(gid)
        nv = len(g["pos"])
        Wsrc = EI.weights(sk, nv) if sk is not None else np.zeros((nv, 0))
        Wsky = np.zeros((nv, len(bones)))
        for j, jn in enumerate(sk["names"] if sk is not None else []):
            target = BOW_BONES.get(jn, "Bow_MidBone")
            Wsky[:, bones.index(target)] += Wsrc[:, j]
        Wsky[Wsky.sum(1) <= 1e-6, bones.index("Bow_MidBone")] = 1.0
        Wsky /= Wsky.sum(1, keepdims=True)
        pos = (g["pos"] @ R_MODEL.T) * UNITS
        nrm = g["nrm"] @ R_MODEL.T
        mode = EI.material_mode(g["material"], m)
        tex = EI.material_textures(m, g["material"], mode)
        name = f"bow_{g['part']}"
        props = pynifly.NiShapeBuf()
        props.bufType = PynBufferTypes.BSTriShapeBufType
        sh = nif.createShapeFromData(name, [tuple(v) for v in pos.tolist()],
                                     [tuple(int(x) for x in t) for t in g["tris"].tolist()],
                                     [(float(u), 1.0 - float(v)) for u, v in g["uv"]],
                                     [tuple(n) for n in nrm.tolist()], props=props)
        for f, _ in type(cloth.shader.properties)._fields_:
            setattr(sh.shader.properties, f, getattr(cloth.shader.properties, f))
        q = sh.shader.properties
        q.Shader_Flags_1 = (q.Shader_Flags_1 & ~EI.SF1_MODEL_SPACE_NORMALS) | EI.SF1_SPECULAR | EI.SF1_SKINNED
        q.Glossiness = 40.0 if tex["metal"] > 0.25 else 15.0
        sh.shader.name = name
        sh.save_shader_attributes()
        sh.set_texture("Diffuse", TEX_PREFIX + tex["diffuse"])
        sh.set_texture("Normal", TEX_PREFIX + tex["normal"])
        if mode == "cutout":
            sh.has_alpha_property = True
            sh.alpha_property.properties.flags = feather.alpha_property.properties.flags
            sh.alpha_property.properties.threshold = feather.alpha_property.properties.threshold
            sh.save_alpha_property()
        sh.skin()
        sh.set_global_to_skin(rshape.global_to_skin)
        for b in bones:   # parents first: the rig's order is root-down
            node = rig.nodes[b]
            parent = node.parent.name if node.parent is not None and node.parent.name in bones else None
            sh.add_bone(b, node.transform, parent)
        for b in bones:
            sh.set_skin_to_bone_xform(b, rshape.get_shape_skin_to_bone(b))
        for bi, b in enumerate(bones):
            vw = [(vi, float(Wsky[vi, bi])) for vi in np.nonzero(Wsky[:, bi] > 0.005)[0]]
            if vw:
                sh.setShapeWeights(b, vw)
        allp.append(pos)
        report.append({"shape": name, "verts": nv, "tris": int(len(g["tris"])),
                       "weights": {b: int((Wsky[:, i] > 0.005).sum()) for i, b in enumerate(bones)}})
    nif.save()
    chk = pynifly.NifFile(str(out))
    v = np.vstack(allp)
    return {"model": MODELS["bow"], "kind": "bow", "shapes": len(chk.shapes),
            "bones": list(next(s for s in chk.shapes).bone_names), "pieces": report,
            "bounds": [v.min(0).round(1).tolist(), v.max(0).round(1).tolist()],
            "extra": [e.blockname for e in chk.rootNode.extra_data()]}


# ---------------------------------------------------------------- writing

def convex_box(lo: np.ndarray, hi: np.ndarray):
    lo, hi = lo / HAVOK, hi / HAVOK
    verts = [(x, y, z) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]
    planes = []
    for ax in range(3):
        for sgn, val in ((-1.0, lo[ax]), (1.0, hi[ax])):
            n = [0.0, 0.0, 0.0]
            n[ax] = sgn
            planes.append((n[0], n[1], n[2], -sgn * val))
    return verts, planes


def write(path: Path, orig: dict, shapes: list) -> list:
    _, cloth, feather = EI.templates()
    path.parent.mkdir(parents=True, exist_ok=True)
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(path), root_type=orig["root_type"], root_name=orig["root_name"])
    if orig["bsx"] is not None:
        nif.add_block("BSX", _bsx(orig["bsx"]), nif.rootNode)
    # marks the remake's true size (metres x 70) for the bridge: Link holds it at scale 1 on his joint, whatever
    # GearScale / ShieldScale / ChildGearScale say for Skyrim's own gear (plugin.cpp MakeGearCopy)
    pynifly.NiStringExtraData.New(nif, name="OoTBridgeGear", string_value="true-scale", parent=nif.rootNode)
    nodes = {}
    report = []
    allpts = []
    skin = orig["skin"]
    for node_name, parts, m in shapes:
        parent = None
        if node_name:
            if node_name not in nodes:
                buf = pynifly.NiNodeBuf()
                if node_name == "MasterSwordGlow":
                    buf.flags |= 1   # hidden (app culled) until the bridge shows it
                nodes[node_name] = nif.add_block(node_name, buf, nif.rootNode)
            parent = nodes[node_name]
        for i, p in enumerate(parts):
            if p.get("glow"):
                mode, tex = "glow", glow_texture()
                name = f"MasterSword{p['part']}"
            else:
                mode = EI.material_mode(p["material"], m)
                tex = EI.material_textures(m, p["material"], mode)
                name = f"{m['key']}_{p['part']}_{i}"
            props = pynifly.NiShapeBuf()
            props.bufType = PynBufferTypes.BSTriShapeBufType
            sh = nif.createShapeFromData(name, [tuple(v) for v in p["pos"].tolist()],
                                         [tuple(int(x) for x in t) for t in p["tris"].tolist()],
                                         [(float(u), 1.0 - float(v)) for u, v in p["uv"]],
                                         [tuple(n) for n in p["nrm"].tolist()], props=props, parent=parent)
            for f, _ in type(cloth.shader.properties)._fields_:
                setattr(sh.shader.properties, f, getattr(cloth.shader.properties, f))
            q = sh.shader.properties
            q.Shader_Flags_1 = (q.Shader_Flags_1 & ~(EI.SF1_SKINNED | EI.SF1_MODEL_SPACE_NORMALS)) | EI.SF1_SPECULAR
            if skin is not None:
                q.Shader_Flags_1 |= EI.SF1_SKINNED
            q.Glossiness = 40.0 if tex["metal"] > 0.25 else 15.0
            if mode in ("blend", "glow"):
                q.Shader_Flags_2 = (q.Shader_Flags_2 | EI.SF2_DOUBLE_SIDED) & ~EI.SF2_ZBUFFER_WRITE
            if mode == "glow":
                q.Shader_Flags_1 |= EI.SF1_OWN_EMIT
                for k, v in enumerate((0.55, 0.85, 1.0, 1.0)):
                    q.Emissive_Color[k] = v
                q.Emissive_Mult = 1.0
                if p.get("glow"):   # BotW's blade cyan; brightness per shell (the bridge scales it with the fade)
                    for k, v in enumerate((0.35, 0.85, 1.0, 1.0)):
                        q.Emissive_Color[k] = v
                    q.Emissive_Mult = float(p["glow"])
                    q.Shader_Flags_1 &= ~EI.SF1_SPECULAR
            sh.shader.name = name
            sh.save_shader_attributes()
            sh.set_texture("Diffuse", TEX_PREFIX + tex["diffuse"])
            sh.set_texture("Normal", TEX_PREFIX + tex["normal"])
            if mode != "opaque":
                sh.has_alpha_property = True
                if mode == "cutout":
                    sh.alpha_property.properties.flags = feather.alpha_property.properties.flags
                    sh.alpha_property.properties.threshold = feather.alpha_property.properties.threshold
                else:
                    sh.alpha_property.properties.flags = EI.ALPHA_BLEND if mode == "blend" else EI.ALPHA_ADDITIVE
                    sh.alpha_property.properties.threshold = 0
                sh.save_alpha_property()
            if skin is not None:   # all on the original's head bone, with its bind
                sh.skin()
                sh.set_global_to_skin(skin["global_to_skin"])
                sh.add_bone(skin["bone"], skin["bone_xform"])
                if skin["skin_to_bone"] is not None:
                    sh.set_skin_to_bone_xform(skin["bone"], skin["skin_to_bone"])
                sh.setShapeWeights(skin["bone"], [(vi, 1.0) for vi in range(len(p["pos"]))])
            allpts.append(p["pos"])
            report.append({"shape": name, "node": node_name, "verts": int(len(p["pos"])), "tris": int(len(p["tris"])),
                           "mode": mode, "diffuse": tex["diffuse"]})
    if orig["body"] is not None and skin is None:
        allp = np.vstack(allpts)
        coll = nif.rootNode.add_collision(None, flags=orig.get("coll_flags", 129),
                                          collision_type=PynBufferTypes.bhkCollisionObjectBufType)
        body = type(orig["body"])()
        for f, _ in type(orig["body"])._fields_:
            setattr(body, f, getattr(orig["body"], f))
        body.bufType = PynBufferTypes.bhkRigidBodyBufType
        for k in range(4):
            body.translation[k] = 0.0
            body.rotation[k] = 0.0 if k < 3 else 1.0
        b = coll.add_body(body)
        verts, planes = convex_box(allp.min(0), allp.max(0))
        cv = bhkConvexVerticesShapeProps()
        cv.bhkMaterial = orig["material"]
        cv.bhkRadius = 0.01
        nif.add_shape(cv, parent=b, vertices=verts, normals=planes)
    nif.save()
    return report


def glow_texture() -> dict:
    """Black colour map (an additive shape then shows only its emissive) and a flat normal map, for the glow shells."""
    d = OUT / "textures" / "oot" / "relics"
    d.mkdir(parents=True, exist_ok=True)
    if not (d / "mastersword_glow_d.dds").exists():
        black = np.zeros((4, 4, 4), np.float32)
        black[..., 3] = 1.0
        EI.save_dds(black, d / "mastersword_glow_d.dds", alpha=False)
        flat = np.zeros((4, 4, 4), np.float32)
        flat[..., :3] = (0.5, 0.5, 1.0)
        EI.save_dds(flat, d / "mastersword_glow_n.dds", alpha=True)
    return {"diffuse": "mastersword_glow_d.dds", "normal": "mastersword_glow_n.dds", "metal": 0.0}


def _bsx(flags: int):
    buf = pynifly.BSXFlagsBuf()
    buf.integerData = flags
    return buf


def check(path: Path, report: list) -> dict:
    chk = pynifly.NifFile(str(path))
    shapes = {s.name: s for s in chk.shapes}
    for r in report:
        s = shapes.get(r["shape"])
        if s is None or len(s.verts) != r["verts"] or len(s.tris) != r["tris"]:
            raise SystemExit(f"{path}: {r['shape']} did not read back as written")
    v = np.vstack([np.asarray(s.verts, float) for s in chk.shapes])
    return {"shapes": len(shapes), "bounds": [v.min(0).round(1).tolist(), v.max(0).round(1).tolist()],
            "collision": chk.rootNode.collision_object is not None, "root": chk.rootNode.name}


# ---------------------------------------------------------------- main

def relics_folder(arg: str | None) -> Path:
    cfg = json.loads(CFG.read_text(encoding="utf-8")) if CFG.exists() else {}
    p = arg or cfg.get("relics")
    if not p:
        raise SystemExit("Where is Relics of Hyrule installed? Give --roh \"<its mod folder, the one with meshes\\>\" "
                         "once (it is saved in ootr_paths.json as \"relics\").")
    p = Path(p)
    if not (p / "meshes").is_dir():
        raise SystemExit(f"{p} has no meshes\\ folder")
    if arg and cfg.get("relics") != str(p):
        cfg["relics"] = str(p)
        CFG.write_text(json.dumps(cfg, indent=1), encoding="utf-8")
    return p


def expand(roh: Path, rel: str) -> list[str]:
    if "*" not in rel:
        return [rel] if (roh / "meshes" / rel).exists() else []
    folder, pat = rel.rsplit("\\", 1)
    return sorted(f"{folder}\\{f.name}" for f in (roh / "meshes" / folder).glob(pat))


# The Mirror Shield of the Desert stays Relics of Hyrule's mesh (its original OoT logo), but its mirror plate is polished
# (user, 2026-11-29: "i feel like the metal part in the center should be shinier"): a copy of its NIF where the "Face"
# shape reflects Skyrim's chrome cubemap (was shinyglass) at 1.6x the strength, with a tighter, stronger highlight, a
# brighter environment mask (the engravings keep their contrast) and a lighter, silvery colour map. Its frame and grip
# are left as they are.
MIRROR_SHIELDS = ["Armor\\OotmShield\\OotMShield.nif", "Armor\\OotmShield\\OotMShield2.nif"]
MIRROR_TEX = "textures\\oot\\relics\\mirrorshield\\"


def _read_tex(roh: Path, path: str) -> np.ndarray:
    from PIL import Image
    p = roh / path.replace("\\", "/")
    if not p.exists():   # Relics of Hyrule's folders differ in case from the NIF's paths
        low = path.replace("\\", "/").lower()
        p = next((f for f in roh.rglob("*.dds") if str(f.relative_to(roh)).replace("\\", "/").lower() == low), p)
    return np.asarray(Image.open(p).convert("RGBA"), np.float32) / 255


def shiny_mirror(roh: Path, rel: str) -> dict:
    nif = pynifly.NifFile(str(roh / "meshes" / rel))
    face = next(s for s in nif.shapes if s.name == "Face")
    tex = dict(face.textures)
    d = OUT / MIRROR_TEX.replace("\\", "/")
    d.mkdir(parents=True, exist_ok=True)
    stem = Path(tex["Diffuse"].replace("\\", "/")).stem.lower()
    col = _read_tex(roh, tex["Diffuse"])
    col[..., :3] = np.clip(col[..., :3] * 1.12 + 0.04, 0, 1)         # a touch lighter: steel, not dark grey
    EI.save_dds(col, d / f"{stem}.dds", alpha=False)
    em = _read_tex(roh, tex["EnvMask"])
    em[..., :3] = np.clip(em[..., :3] * 1.3 + 0.12, 0, 1)            # the plate reflects more; engravings less
    EI.save_dds(em, d / f"{stem}_em.dds", alpha=False)
    q = face.shader.properties
    q.Glossiness = 300.0
    q.Spec_Str = 2.5
    q.Env_Map_Scale = 1.6
    face.save_shader_attributes()
    face.set_texture("Diffuse", MIRROR_TEX + f"{stem}.dds")
    face.set_texture("EnvMap", "textures\\cubemaps\\chrome_e.dds")
    face.set_texture("EnvMask", MIRROR_TEX + f"{stem}_em.dds")
    out = OUT / "meshes" / rel
    out.parent.mkdir(parents=True, exist_ok=True)
    nif.filepath = str(out)
    nif.save()
    chk = pynifly.NifFile(str(out))
    f2 = next(s for s in chk.shapes if s.name == "Face")
    return {"kind": "shiny", "shapes": len(chk.shapes), "face_envmap": f2.textures.get("EnvMap"),
            "face_env_scale": round(float(f2.shader.properties.Env_Map_Scale), 2),
            "face_gloss": round(float(f2.shader.properties.Glossiness), 1)}


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--roh")
    ap.add_argument("--no-export", action="store_true")
    ap.add_argument("--only")
    a = ap.parse_args(ARGV)
    roh = relics_folder(a.roh)
    EI.MODELS = dict(MODELS)
    EI.TEX_DIR = OUT / "textures" / "oot" / "relics"
    ED.TINT_DIR = ROOT / "work" / "relics_tints"
    if not a.no_export:
        EI.export_daes(False)
    report, missing = {}, []
    for spec in RELICS:
        files = [f for rel in spec["files"] for f in expand(roh, rel)]
        missing += [rel for rel in spec["files"] if not expand(roh, rel)]
        for rel in files:
            if a.only and a.only.lower() not in rel.lower():
                continue
            if spec["kind"] == "bow":
                report[rel] = write_bow(roh / "meshes" / rel, OUT / "meshes" / rel)
                print(f"bow    {rel}  <- {spec['model']}  {report[rel]['bounds']}")
                continue
            orig = read_original(roh / "meshes" / rel)
            shapes, _, notes = PLACE[spec["kind"]](spec, orig)
            out = OUT / "meshes" / rel
            rep = write(out, orig, shapes)
            report[rel] = {"model": MODELS[spec["model"]], "kind": spec["kind"], **notes, **check(out, rep),
                           "original_bounds": [orig["lo"].round(1).tolist(), orig["hi"].round(1).tolist()]}
            print(f"{spec['kind']:6s} {rel}  <- {spec['model']}  {report[rel]['bounds']}")
    if not a.only or "mshield" in a.only.lower() or "mirror" in a.only.lower():
        for rel in MIRROR_SHIELDS:
            if (roh / "meshes" / rel).exists():
                report[rel] = shiny_mirror(roh, rel)
                print(f"shiny  {rel}  (Relics of Hyrule's own mesh, mirror plate polished)")
    (OUT / "report.json").write_text(json.dumps({"written": report, "not_in_relics": missing}, indent=1))
    print(f"{len(report)} NIFs -> {OUT / 'meshes'}; not in this Relics of Hyrule: {missing or 'none'}")


if __name__ == "__main__":
    main()
