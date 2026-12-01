"""The flying parts of the remake's Hookshot / Longshot for the Skyrim plugin (user, 2026-11-26: "the hookshot doesnt
show a chain"). From the same model as tools/export_item_nifs.py (Item_Hookshot_Body, the user's own romfs), in the
held model's frame (= joint Weapon_L, barrel along -X), Link's NIF units (metres x 70):
  hookshot_fired.nif / longshot_fired.nif  the held body without its claw (the claw is flying)
  hookshot_tip.nif / longshot_tip.nif      the claw alone, origin at its back end, pointing -X
  hook_chain.nif                           CHAIN_LINKS copies of the HookShot_Chain segment end to end, from the
                                           origin along -X (the game stretches one segment by its ChainScale bone;
                                           repeated copies keep the links' size at any length)
The barrel's muzzle (where the chain starts) is FIRE_POS in the held frame. Adds "hook_parts" to the model table.
    python -I tools/export_hook_parts.py
Game-derived output stays local (mod/, deployed to the user's own install only)."""
from __future__ import annotations

import importlib.util
import json
import sys

import numpy as np

spec = importlib.util.spec_from_file_location("eitems", __file__.replace("export_hook_parts.py", "export_item_nifs.py"))
E = importlib.util.module_from_spec(spec)
sys.argv = [sys.argv[0]]
spec.loader.exec_module(E)

CHAIN_LINKS = 20
# User, 2026-11-26: "hookshot chain is way to thick": the segment is a 0.23 m tube (the game thins it by its bones);
# drawn at this share of its width (2026-11-28: "make the chain a little thinner": 0.35 -> 0.25)
CHAIN_THICKNESS = 0.25
FIRE_POS = {"hookshot": -0.335, "longshot": -0.496}   # metres along -X: the front of the barrel, where the claw sits
SEG_FRONT, SEG_BACK = -0.189, -0.26                    # HookShot_Chain's extent along X (one link)


def part(m, name, origin=(0.0, 0.0, 0.0)):
    ps = E.hand_parts(m, [name], origin)
    return ps


def chain_strip(m):
    seg = E.hand_parts(m, ["HookShot_Chain"], (SEG_FRONT, 0.0, 0.0))[0]
    seg["pos"] = seg["pos"] * np.array([1.0, CHAIN_THICKNESS, CHAIN_THICKNESS])
    step = SEG_FRONT - SEG_BACK
    pos, nrm, uv, tris = [], [], [], []
    for k in range(CHAIN_LINKS):
        off = len(pos) and sum(len(p) for p in pos)
        pos.append(seg["pos"] + np.array([-step * k, 0.0, 0.0]))
        nrm.append(seg["nrm"])
        uv.append(seg["uv"])
        tris.append(seg["tris"] + off)
    return [dict(part="HookShot_Chain", material=seg["material"], pos=np.vstack(pos), nrm=np.vstack(nrm),
                 uv=np.vstack(uv), tris=np.vstack(tris))], step * CHAIN_LINKS


def main():
    m = E.read_model("hookshot")
    out = {}
    jobs = [
        ("hookshot_fired", part(m, "HookShot_Body_01")),
        ("longshot_fired", part(m, "HookShot_Body_01") + part(m, "LongHook_Body_01")),
        ("hookshot_tip", part(m, "HookShot_Hook_01", (FIRE_POS["hookshot"], 0.0, 0.0))),
        ("longshot_tip", part(m, "LongHook_Hook_01", (FIRE_POS["longshot"], 0.0, 0.0))),
    ]
    strip, strip_len = chain_strip(m)
    jobs.append(("hook_chain", strip))
    for name, parts in jobs:
        path = E.MESH_DIR / f"{name}.nif"
        shapes = E.write_nif(path, f"OoT_{name}", parts, m, look="hard")
        chk = E.verify_nif(path, shapes)
        out[name] = E.MESH_PREFIX + path.name
        print(f"{path.name}: {chk['verts']} verts, size {chk['size_m']} m")
    table = json.loads(E.JSON_OUT.read_text())
    table["hook_parts"] = {
        "about": "Hookshot/Longshot flight parts (tools/export_hook_parts.py): held frame = Weapon_L, barrel -X. "
                 "fire_pos_m: muzzle along X; chain_length_m: one hook_chain.nif strip, from its origin along -X.",
        "hookshot_fired": out["hookshot_fired"], "longshot_fired": out["longshot_fired"],
        "hookshot_tip": out["hookshot_tip"], "longshot_tip": out["longshot_tip"], "chain": out["hook_chain"],
        "fire_pos_m": FIRE_POS, "chain_length_m": round(strip_len, 4),
    }
    E.JSON_OUT.write_text(json.dumps(table, indent=1))
    print("model table updated:", E.JSON_OUT)


if __name__ == "__main__":
    main()
