"""Check Navi's hint files before going in game: JSON syntax (comments allowed, as the plugin reads them), keys, voices,
and - with --skyrim-data - that every "Plugin.esm|0x......" names a real location / quest / cell / worldspace.

    python -I tools/check_navi_hints.py [folder] [--skyrim-data "<Skyrim Special Edition>\\Data"]
folder: default mod/SKSE/Plugins/OoTBridgeNaviHints. --plugin-dir <dir> (repeatable): more folders to look for plugins
in (a mod's own folder under MO2, e.g. Relics of Hyrule's). A file's top-level "requires" (a plugin or a list; the file
is skipped in game without it) is looked for there too. Exit code 1 when something is wrong.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KNOWN = {"id", "disable", "location", "cell", "worldspace", "keyword", "interior", "quest", "age", "time", "combat",
         "minLevel", "maxLevel", "priority", "alert", "voice", "text", "comment", "_comment"}
COMMENT_KEYS = {"event", "chance", "cooldown", "idleSeconds", "targetKeyword", "targetRace", "targetHostile", "weather"}
EVENTS = {"enterlocation", "combat", "lockon", "kill", "lowhealth", "night", "dawn", "weather", "levelup", "idle", "swim"}
REF_KIND = {"location": b"LCTN", "cell": b"CELL", "worldspace": b"WRLD", "quest": b"QUST"}


def strip_comments(text: str) -> str:
    out, i, n, in_str = [], 0, len(text), False
    while i < n:
        c = text[i]
        if in_str:
            out.append(c)
            if c == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
                continue
            if c == '"':
                in_str = False
            i += 1
        elif c == '"':
            in_str = True
            out.append(c)
            i += 1
        elif text.startswith("//", i):
            while i < n and text[i] != "\n":
                i += 1
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            out.append("\n" * text.count("\n", i, j if j >= 0 else n))
            i = n if j < 0 else j + 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def strings_of(v) -> list[str]:
    if isinstance(v, str):
        return [v]
    if isinstance(v, list):
        return [e for e in v if isinstance(e, str)]
    return []


def plugin_records(dirs: list[Path], plugin: str, cache: dict) -> dict[int, bytes]:
    """local form ID -> record type, for the records the plugin defines itself (its own master index)."""
    if plugin.lower() in cache:
        return cache[plugin.lower()]
    path = next((d / plugin for d in dirs if (d / plugin).exists()), dirs[0] / plugin)
    recs: dict[int, bytes] = {}
    if path.exists():
        d = path.read_bytes()
        hsize = struct.unpack_from("<I", d, 4)[0]
        masters = len(re.findall(rb"MAST..", d[24:24 + hsize]))

        def walk(off, end):
            while off < end:
                t = d[off:off + 4]
                size = struct.unpack_from("<I", d, off + 4)[0]
                if t == b"GRUP":
                    walk(off + 24, off + size)
                    off += size
                    continue
                fid = struct.unpack_from("<I", d, off + 12)[0]
                if fid >> 24 == masters and t in REF_KIND.values():
                    recs[fid & 0xFFFFFF] = t
                off += 24 + size

        walk(24 + hsize, len(d))
    cache[plugin.lower()] = recs
    return recs


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("folder", nargs="?", default=str(ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeNaviHints"))
    ap.add_argument("--skyrim-data", dest="data", default=os.environ.get("OOTR_SKYRIM_DATA"))
    ap.add_argument("--plugin-dir", action="append", default=[])
    a = ap.parse_args()
    folder = Path(a.folder)
    voices = ROOT / "mod" / "sound" / "oot" / "navi"
    groups = {re.sub(r"\d+$", "", p.stem) for p in voices.glob("*.wav")} if voices.exists() else set()
    data = ([Path(a.data)] if a.data else []) + [Path(p) for p in a.plugin_dir]
    cache: dict = {}
    problems = total = 0
    ids: dict[str, str] = {}

    def bad(msg: str) -> None:
        nonlocal problems
        problems += 1
        print("  " + msg)

    for f in sorted(folder.glob("*.json"), key=lambda p: p.name.lower()):
        print(f.name)
        try:
            doc = json.loads(strip_comments(f.read_text(encoding="utf-8")))
        except json.JSONDecodeError as e:
            bad(f"JSON error line {e.lineno}: {e.msg}")
            continue
        if isinstance(doc, dict) and "requires" in doc:
            for plugin in strings_of(doc["requires"]):
                if data and not any((d / plugin).exists() for d in data):
                    print(f"  note: requires {plugin}, not in the plugin folders (the file is skipped without it)")
        hints = doc if isinstance(doc, list) else doc.get("hints") if isinstance(doc, dict) else None
        comments = doc.get("comments") if isinstance(doc, dict) else None
        if not isinstance(hints, list) and not isinstance(comments, list):
            if not (isinstance(doc, dict) and "questLog" in doc):
                bad('expected {"hints": [ ... ]} or {"comments": [ ... ]}')
            continue
        entries = [(h, False) for h in (hints or [])] + [(c, True) for c in (comments or [])]
        for i, (h, is_comment) in enumerate(entries):
            hid = h.get("id", f"#{i + 1}")
            for k in h:
                if k not in KNOWN and not (is_comment and k in COMMENT_KEYS):
                    bad(f"{hid}: unknown key {k!r}")
            if h.get("disable"):
                continue
            if is_comment:
                ev = str(h.get("event", ""))
                if ev.lower() not in EVENTS:
                    bad(f"{hid}: event {ev!r} is not one of {', '.join(sorted(EVENTS))}")
                if h.get("weather") not in (None, "rain", "snow", "cloudy", "clear"):
                    bad(f"{hid}: weather must be rain, snow, cloudy or clear")
                if ev.lower() == "enterlocation" and not any(k in h for k in ("location", "keyword", "cell", "worldspace")):
                    print(f"  note: {hid}: an enterLocation comment with no place fires in every new location")
            total += 1
            if hid in ids and ids[hid] == f.name:
                bad(f"{hid}: id used twice in this file")
            ids[hid] = f.name
            texts = strings_of(h.get("text"))
            if not texts:
                bad(f"{hid}: no text")
            for t in texts:
                if len(t) > 290:
                    print(f"  note: {hid}: a line of {len(t)} letters takes 3+ pages")
            v = h.get("voice", "SE_Navi_Emote00" if is_comment else "Attention")
            if groups and v.lower() != "none" and re.sub(r"\d+$", "", v) not in groups:
                bad(f"{hid}: no voice {v!r} in mod/sound/oot/navi (have: {', '.join(sorted(groups))})")
            if h.get("age") not in (None, "child", "adult"):
                bad(f"{hid}: age must be child or adult")
            if h.get("time") not in (None, "day", "night"):
                bad(f"{hid}: time must be day or night")
            refs = [(k, s) for k in ("location", "cell", "worldspace") for s in strings_of(h.get(k))]
            q = h.get("quest")
            for e in (q if isinstance(q, list) else [q] if q is not None else []):
                refs.append(("quest", e if isinstance(e, str) else e.get("id", "") if isinstance(e, dict) else ""))
            for kind, s in refs:
                if "|" not in s:
                    continue
                plugin, _, num = (x.strip() for x in s.partition("|"))
                try:
                    local = int(num, 16) & 0xFFFFFF
                except ValueError:
                    bad(f"{hid}: {kind} {s!r}: no hex form ID after the |")
                    continue
                if data:
                    recs = plugin_records(data, plugin, cache)
                    if not recs:
                        print(f"  note: {hid}: {plugin} not in the Data folder (the hint never shows without it)")
                    elif recs.get(local) != REF_KIND[kind]:
                        bad(f"{hid}: {kind} {s} is {recs.get(local, b'nothing').decode()} in {plugin}, not "
                            f"{REF_KIND[kind].decode()}")
    print(f"{total} hints, {problems} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
