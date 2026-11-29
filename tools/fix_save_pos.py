"""Move a save's Link back onto the OoTBridge Safe Field's floor (run with OoT / Longshot closed).

User, 2026-11-29: saved at Lake Hylia with the safe field off, loaded it with the safe field on -> "link is in a loop of
falling off the map". In the remake Lake Hylia is part of the HyruleField map; its ground (~131-135 m) lies under the
safe field's flat floor (150.4 m), and the game's void-out puts Link back on the saved spot every time. Longshot's
scene-change teleport can't fix it in game (sent while Link falls, it hung on a black screen, 2026-11-29 03:28).

Saves: <game>/user/save/<account>/slot_NN/progress.sav (on this setup user/save links to the launcher's
LongshotLauncher-data/user/save). user/save-work is only Longshot's working copy, rebuilt from user/save at every game
start (2026-11-29: an edit there was gone on the next boot), so it is never touched. Backups go to
work/save_backups/ in this repo, outside the save folders.

The save is the TotK-family GameData save: header (u32 magic
0x01020304, u32 version, u32 end of the hash table), then (u32 hash, u32 value) pairs grouped by type, each group
opened by a (0, type index) marker; Vector3 / String values are offsets into the data after the table.
  PlayerStatus.SavePos (murmur3 0xc884818d, Vector3)  where Link appears on load
  0x1d6189da (String)                                 the saved scene, e.g. HyruleField_Adult
Two more unnamed Vector3 flags (0x960ad56a, 0x8773f02d) hold the same position; every Vector3 equal to SavePos is
moved, nothing else.

    python -I tools/fix_save_pos.py                 # list the slots, change nothing
    python -I tools/fix_save_pos.py --slot 2        # fix slot 2 (only if it is in Hyrule Field under the floor)
    python -I tools/fix_save_pos.py --all           # fix every such slot
"""
from __future__ import annotations

import argparse
import importlib.util
import shutil
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
SAVEPOS = 0xC884818D
SCENE = 0x1D6189DA
FLOOR = 150.4
SPAWN = (110.7, 150.9, 90.6)  # the safe spawn (make_safe_startpos.py: every Hyrule Field start point, 0.5 m up)
BACKUPS = HERE.parent / "work" / "save_backups"


def longshot_running() -> bool:
    import subprocess
    out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq longshot.exe", "/NH"], capture_output=True, text=True)
    return "longshot.exe" in out.stdout.lower()


def game_dir() -> Path:
    spec = importlib.util.spec_from_file_location("ootr_paths", HERE / "ootr_paths.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.game()


def parse(b: bytes):
    if struct.unpack_from("<I", b, 0)[0] != 0x01020304:
        raise ValueError("not a progress.sav (magic)")
    end = struct.unpack_from("<I", b, 8)[0]
    typ, entries = None, []
    for i in range(0x20, end, 8):
        h, v = struct.unpack_from("<2I", b, i)
        if h == 0:
            typ = v
            continue
        entries.append((typ, h, v))
    return entries


def read_str(b: bytes, off: int) -> str:
    for start in (off, off + 4):  # some String flags carry a length/flag word first
        s = b[start:start + 64].split(b"\0", 1)[0]
        if s and all(32 <= c < 127 for c in s):
            return s.decode()
    return ""


def inspect(path: Path):
    b = path.read_bytes()
    ent = parse(b)
    pos_off = next((v for t, h, v in ent if h == SAVEPOS), None)
    scene_off = next((v for t, h, v in ent if h == SCENE), None)
    if pos_off is None:
        return b, ent, None, None, ""
    vec_type = next(t for t, h, v in ent if h == SAVEPOS)
    pos = struct.unpack_from("<3f", b, pos_off)
    scene = read_str(b, scene_off) if scene_off is not None else ""
    return b, ent, vec_type, pos, scene


def needs_fix(pos, scene) -> bool:
    return pos is not None and scene.startswith("HyruleField") and pos[1] < FLOOR - 0.3


def fix(path: Path) -> None:
    b, ent, vec_type, pos, scene = inspect(path)
    if not needs_fix(pos, scene):
        print(f"{path.parent.name}: nothing to do ({scene or '?'}, SavePos {pos})")
        return
    out = bytearray(b)
    moved = []
    for t, h, v in ent:
        if t == vec_type and struct.unpack_from("<3f", b, v) == pos:
            struct.pack_into("<3f", out, v, *SPAWN)
            moved.append(hex(h))
    backup = BACKUPS / path.parent.name / f"progress.sav.before-safepos-{time.strftime('%Y%m%d-%H%M%S')}"
    backup.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(path, backup)
    path.write_bytes(bytes(out))
    _, _, _, check, _ = inspect(path)
    print(f"{path.parent.name}: {scene} SavePos ({pos[0]:.1f}, {pos[1]:.1f}, {pos[2]:.1f}) -> "
          f"({check[0]:.1f}, {check[1]:.1f}, {check[2]:.1f}); {len(moved)} Vector3 flags moved {moved}; "
          f"backup {backup}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--slot", type=int, action="append", help="slot number to fix (repeatable)")
    ap.add_argument("--all", action="store_true", help="fix every slot saved in Hyrule Field under the floor")
    a = ap.parse_args()
    root = (game_dir() / "user" / "save").resolve()
    slots = sorted(root.glob("*/slot_*/progress.sav"))
    if (a.all or a.slot) and longshot_running():
        sys.exit("OoT (Longshot) is running: close it first. It copies these saves into save-work at start and "
                 "writes a slot back whenever you save, so an edit made now could be lost or overwritten.")
    if not slots:
        sys.exit(f"no saves under {root}")
    for p in slots:
        n = int(p.parent.name.split("_")[1])
        if a.all or (a.slot and n in a.slot):
            fix(p)
        else:
            _, _, _, pos, scene = inspect(p)
            flag = "  <- under the safe field's floor" if needs_fix(pos, scene) else ""
            shown = f"({pos[0]:.1f}, {pos[1]:.1f}, {pos[2]:.1f})" if pos else "?"
            print(f"{p.parent.name}: {scene or '?'} SavePos {shown}{flag}")


if __name__ == "__main__":
    main()
