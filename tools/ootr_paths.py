"""Where the games are, for every tool and the reader. Any folder name works; nothing here assumes one.

Lookup order:
  1. the environment variable (OOTR_GAME / OOTR_SKYRIM_DATA; tools/build_assets.py sets them for the tools it runs)
  2. ootr_paths.json at the repo root, which tools/build_assets.py writes the first time you give it --game / --skyrim-data
  3. otherwise a clear error saying how to set it

    game()         the Longshot game folder: the one that holds romfs\\ (the Ocarina of Time remake)
    skyrim_data()  Skyrim Special Edition's Data folder (only the weapon icons need it)
"""
from __future__ import annotations

import json
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CFG = ROOT / "ootr_paths.json"


def _config() -> dict:
    try:
        return json.loads(CFG.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def game() -> Path:
    p = os.environ.get("OOTR_GAME") or _config().get("game")
    if not p:
        raise SystemExit("Where is your Ocarina of Time remake (Longshot) game folder? Run once:\n"
                         "    python tools\\build_assets.py --game \"<the folder that holds romfs\\>\"\n"
                         "(it is saved in ootr_paths.json), or set the OOTR_GAME environment variable.")
    p = Path(p)
    if not (p / "romfs").is_dir():
        raise SystemExit(f"{p} has no romfs\\ folder: give the Longshot game folder that holds romfs\\ "
                         f"(--game, ootr_paths.json or OOTR_GAME).")
    return p


def skyrim_data() -> Path:
    p = os.environ.get("OOTR_SKYRIM_DATA") or _config().get("skyrim_data")
    if not p:
        raise SystemExit("Where is Skyrim Special Edition's Data folder? Run once:\n"
                         "    python tools\\build_assets.py --skyrim-data \"<...\\Skyrim Special Edition\\Data>\"\n"
                         "(it is saved in ootr_paths.json), or set the OOTR_SKYRIM_DATA environment variable.")
    return Path(p)
