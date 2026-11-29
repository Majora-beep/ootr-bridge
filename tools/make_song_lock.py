"""OoTBridge Song Lock (Longshot mod): while the bridge follows Link, OoT's songs and Farore's Wind do nothing in OoT.

User, 2026-11-28: "an addon for ootbridge that disables stuff like songs and spells from working while in the safe
field, this is so the passthrough can use the actual oot UI for quick switching and can use the dpad function for the
actual ocarina with animations". OoT Link in the safe field plays the real ocarina (the remake's d-pad, its staff, its
animation, which the pose stream carries into Skyrim), but a warp song would take him out of the safe field, the Sun's
Song / Song of Storms / Epona's Song would act on an empty Hyrule Field, and Farore's Wind could warp him into a
dungeon. The song's effect happens in Skyrim instead (src/ocarina.inl), told by the reader.

The remake runs songs from data: Event/EventFlow/Dm_SY_Ocarina.bfevfl (entry PlayOcarinaFree: notes in -> E44 join ->
E47 melody switch (Epona's call, Talon) -> result camera -> E46 success replay -> E152/E45 -> E48 per-song effects:
EventReserveBancChange for warps, Dm_SY_Ocarina_SunSong / _EponaSong / _SariaSong, condition sensors, Pierre) and
Farore's Wind from WarpEvent.bfevfl (entry FaroreWind). This tool patches both (BFEVFL v4, read and written here):

  Dm_SY_Ocarina  E44 -> [lock?] no: E47 (as before)
                                yes: melody switch -> set SONG_INT = melody + 1 -> E66 (result camera, replay...)
                 E46 -> [lock?] no: E152 (as before)
                                yes: melody switch -> wait (the replay's length, as E191's) -> E163 LightOff
  WarpEvent      E216 -> [lock?] no: E35 (as before)   yes: E93 DisableWarp ("can't use that here")

[lock?] = EventQueryIsGameDataBool(LOCK_FLAG). The reader sets LOCK_FLAG while the host follows and reads SONG_INT
(then zeroes it) to tell the host which song OoT played. Both flags are unsaved and reset on every scene change
(ResetTypeValue 1, SaveFileIndex -1 in GameDataList), and only their own far-away scenes read them (a Dream World
scrub's sold item, the Lost Woods target counter): with the reader off, OoT plays songs as it always does.

The file is patched by appending: the event array is copied to the end with the new events after it (event indices
stay), new parameter containers reuse the file's own key dictionaries, GameDataActor gets EventTriggerSetGameDataInt
in its action list, and the relocation table is rebuilt (its encoding reproduces the original table exactly).

    python -I tools/make_song_lock.py [out mod dir]   (default mod/longshot/OoTBridge Song Lock; copy that folder into
                                                       <Longshot>/mods, or give <game>/mods/OoTBridge Song Lock)
    python -I tools/make_song_lock.py --dump <Flow>   (the romfs flow's events, e.g. Dm_SY_Ocarina; debugging)
"""
from __future__ import annotations

import collections
import struct
import sys
from pathlib import Path

import zstandard as zstd

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import oot_banc as B  # noqa: E402

LOCK_FLAG = "DreamWorld_Scrub_Dream_SoldItem03"                    # Bool: the bridge's lock is on
SONG_INT = "Lostwood_HitTargetOfDekuScrub_NumOfConsecutiveHit"      # Int: last song played under the lock, + 1
FLOW_DIR = ("Event", "EventFlow")
MELODIES = ["ZeldaLullaby", "EponaSong", "SariaSong", "SunSong", "TimeSong", "StormSong", "ForestMinuet",
            "FireBolero", "WaterSerenade", "SpiritRequiem", "ShadowNocturne", "LightPrelude", "ScarecrowSong"]

ESZ, ASZ = 0x30, 0x38  # event and actor record sizes in BFEVFL v4
ACTION, SWITCH, FORK, JOIN, SUBFLOW, TYPE5 = 0, 1, 2, 3, 4, 5


class Evfl:
    """One BFEVFL v4 file with one flowchart, read in place; changes are appended (see the module doc)."""

    def __init__(self, raw: bytes, name: str = "?"):
        self.name = name
        self.b = bytearray(raw)
        self.relt = len(raw)  # (the real value follows; reads below it go to self.b)
        if raw[:8] != b"BFEVFL\0\0" or self.u16(8) != 0x0400:
            raise ValueError(f"{name}: not a BFEVFL v4 file ({raw[:10]!r})")
        self.relt = self.u32(0x18)
        if self.b[self.relt:self.relt + 4] != b"RELT" or self.u32(0x1C) != len(raw):
            raise ValueError(f"{name}: unexpected header (RELT at {self.relt:#x}, size {self.u32(0x1C):#x})")
        if self.u16(0x20) != 1:
            raise ValueError(f"{name}: {self.u16(0x20)} flowcharts (1 expected)")
        self.slots = self._relt_slots()
        self.fc = self.u64(self.u64(0x28))
        if self.b[self.fc:self.fc + 4] != b"EVFL":
            raise ValueError(f"{name}: no EVFL at {self.fc:#x}")
        self.tail = bytearray()  # appended data, placed at self.relt (the old table goes; a new one follows)
        self.strings: dict[str, int] = {}
        self._read_flowchart()

    # -- raw access by file offset (old part or the appended tail) --
    def _buf(self, o):
        return (self.b, o) if o < self.relt else (self.tail, o - self.relt)

    def u8(self, o):
        buf, k = self._buf(o)
        return buf[k]

    def u16(self, o):
        buf, k = self._buf(o)
        return struct.unpack_from("<H", buf, k)[0]

    def u32(self, o):
        buf, k = self._buf(o)
        return struct.unpack_from("<I", buf, k)[0]

    def s32(self, o):
        buf, k = self._buf(o)
        return struct.unpack_from("<i", buf, k)[0]

    def u64(self, o):
        buf, k = self._buf(o)
        return struct.unpack_from("<Q", buf, k)[0]

    def f32(self, o):
        buf, k = self._buf(o)
        return struct.unpack_from("<f", buf, k)[0]

    def put(self, o, fmt, v):
        buf, k = self._buf(o)
        struct.pack_into(fmt, buf, k, v)

    def put_ptr(self, o, target):
        """A pointer slot := target (a file offset); the slot is relocated by the game's loader."""
        self.put(o, "<Q", target)
        self.slots.add(o)

    def string(self, o):
        if not o:
            return None
        n = self.u16(o)
        buf, k = self._buf(o + 2)
        return bytes(buf[k:k + n]).decode("utf-8", "replace")

    # -- relocation table: (u32 offset, u32 mask) entries, bit j = the 8-byte slot at offset + 8 j is a pointer --
    def _relt_slots(self):
        r = self.relt
        hdr = struct.unpack_from("<IIIIQIIII", self.b, r)  # RELT, self, sections, 0, ptr, base, size, first, count
        # section size = where the data ends (the table starts there, or after alignment padding)
        if hdr[2] != 1 or hdr[5] != 0 or not r - 8 < hdr[6] <= r or hdr[1] != r:
            raise ValueError(f"{self.name}: unexpected relocation section")
        self.data_end = hdr[6]
        slots = set()
        for k in range(hdr[8]):
            off, mask = struct.unpack_from("<II", self.b, r + 0x28 + 8 * k)
            for j in range(32):
                if mask >> j & 1:
                    slots.add(off + 8 * j)
        return slots

    @staticmethod
    def encode_relt(slots):
        s, out, i = sorted(slots), [], 0
        while i < len(s):
            base, mask = s[i], 0
            while i < len(s) and s[i] - base < 32 * 8 and (s[i] - base) % 8 == 0:
                mask |= 1 << ((s[i] - base) // 8)
                i += 1
            out.append((base, mask))
        return out

    # -- flowchart --
    def _read_flowchart(self):
        fc = self.fc
        self.n_actors, self.n_actions, self.n_queries = self.u16(fc + 0x10), self.u16(fc + 0x12), self.u16(fc + 0x14)
        self.n_events, self.n_eps = self.u16(fc + 0x16), self.u16(fc + 0x18)
        self.actors_off, self.events_off = self.u64(fc + 0x28), self.u64(fc + 0x30)
        self.ep_dict, self.eps_off = self.u64(fc + 0x38), self.u64(fc + 0x40)
        moved = self.events_off > self.ep_dict  # a file this tool wrote: the events went to the end
        if not moved and self.events_off - self.actors_off != self.n_actors * ASZ:
            raise ValueError(f"{self.name}: actor records are not {ASZ:#x} bytes")
        self.actors = []
        for i in range(self.n_actors):
            a = self.actors_off + ASZ * i
            acts = [self.string(self.u64(self.u64(a + 0x18) + 8 * k)) for k in range(self.u16(a + 0x30))]
            qs = [self.string(self.u64(self.u64(a + 0x20) + 8 * k)) for k in range(self.u16(a + 0x32))]
            self.actors.append({"off": a, "name": self.string(self.u64(a)), "sub": self.string(self.u64(a + 8)),
                                "actions": acts, "queries": qs})

    def dic(self, p):
        if not p:
            return []
        if bytes(self.u8(p + k) for k in range(4)) != b"DIC ":
            raise ValueError(f"{self.name}: no DIC at {p:#x}")
        return [self.string(self.u64(p + 8 + 0x10 * (i + 1) + 8)) for i in range(self.u32(p + 4))]

    def entry_points(self):
        names = self.dic(self.ep_dict)
        return {names[i]: self.u16(self.eps_off + 0x20 * i + 0x1C) for i in range(self.n_eps)}

    def container(self, p):
        if not p:
            return None
        t, n, d, data = self.u8(p), self.u16(p + 2), self.u64(p + 8), p + 0x10
        if t == 1:
            names = self.dic(d)
            return {names[i]: self.container(self.u64(data + 8 * i)) for i in range(n)}
        if t == 0:
            return ("arg", self.string(self.u64(data)))
        if t == 2:
            return self.s32(data)
        if t == 3:
            return bool(self.u32(data))
        if t == 4:
            return round(self.f32(data), 4)
        if t in (5, 6):
            return self.string(self.u64(data))
        if t == 7:
            return [self.s32(data + 4 * i) for i in range(n)]
        if t == 10:
            return [self.string(self.u64(data + 8 * i)) for i in range(n)]
        return f"<type {t}>"

    def ev_off(self, i):
        return self.events_off + ESZ * i

    def event(self, i):
        e = self.ev_off(i)
        t = self.u8(e + 8)
        d = {"i": i, "off": e, "type": t, "name": self.string(self.u64(e))}
        if t in (ACTION, SWITCH):
            a = self.actors[self.u16(e + 0xC)]
            d["actor"] = a["name"] + (f"/{a['sub']}" if a["sub"] else "")
            d["call"] = (a["actions"] if t == ACTION else a["queries"])[self.u16(e + 0xE)]
            d["params"] = self.container(self.u64(e + 0x10))
        if t in (ACTION, SUBFLOW, JOIN):
            d["next"] = self.u16(e + 0xA)
        if t == SWITCH or t == TYPE5:
            pc = self.u64(e + 0x18)
            d["cases"] = [(self.u32(pc + 8 * k), self.u16(pc + 8 * k + 4)) for k in range(self.u16(e + 0xA))]
        if t == FORK:
            pf = self.u64(e + 0x10)
            d["forks"] = [self.u16(pf + 2 * k) for k in range(self.u16(e + 0xA))]
            d["join"] = self.u16(e + 0xC)
        if t == SUBFLOW:
            d["sub"] = f"{self.string(self.u64(e + 0x18)) or ''}<{self.string(self.u64(e + 0x20))}>"
        return d

    def succ(self, i, calls=True):
        """Events that can run after event i; with calls, also a same-file subflow's entry event."""
        d = self.event(i)
        out = [d["next"]] if d.get("next", 0xFFFF) != 0xFFFF else []
        out += [c[1] for c in d.get("cases", [])] + d.get("forks", []) + ([d["join"]] if "join" in d else [])
        if calls and d["type"] == SUBFLOW and d["sub"].startswith("<"):
            out.append(self.entry_points()[d["sub"][1:-1]])
        return out

    def describe(self, i):
        d = self.event(i)
        kind = {ACTION: "ACTION", SWITCH: "SWITCH", FORK: "FORK", JOIN: "JOIN", SUBFLOW: "SUBFLOW"}.get(d["type"],
                                                                                                     f"TYPE{d['type']}")
        s = f"E{i} {kind} {d['name']}"
        if "call" in d:
            s += f": {d['actor']}.{d['call']} {d['params'] if d['params'] is not None else ''}"
        if "sub" in d:
            s += f": {d['sub']}"
        if "cases" in d:
            s += f" cases={d['cases']}"
        if "forks" in d:
            s += f" forks={d['forks']} join={d['join']}"
        if "next" in d:
            s += f" -> {d['next'] if d['next'] != 0xFFFF else 'END'}"
        return s

    def find_actor(self, name):
        for k, a in enumerate(self.actors):
            if a["name"] == name and not a["sub"]:
                return k
        raise KeyError(f"{self.name}: no actor {name}")

    def find_event(self, pred):
        for i in range(self.n_events):
            if pred(self.event(i)):
                return i
        raise KeyError(f"{self.name}: no such event")

    # -- appending --
    def alloc(self, size, align=8):
        while (self.relt + len(self.tail)) % align:
            self.tail.append(0)
        off = self.relt + len(self.tail)
        self.tail += bytes(size)
        return off

    def clone(self, src, size):
        """Copy size bytes from src to the tail, with the same relocated slots."""
        off = self.alloc(size)
        for k in range(size):
            self.put(off + k, "B", self.u8(src + k))
        for s in [s for s in self.slots if src <= s < src + size]:
            self.slots.add(off + s - src)
        return off

    def add_string(self, s):
        if s in self.strings:
            return self.strings[s]
        data = s.encode("utf-8")
        off = self.alloc(2 + len(data) + 1, align=2)
        self.put(off, "<H", len(data))
        for k, c in enumerate(data):
            self.put(off + 2 + k, "B", c)
        self.strings[s] = off
        return off

    def move_events(self, extra):
        """The event array to the tail with room for `extra` more; returns the index of the first new event."""
        old, n = self.events_off, self.n_events
        new = self.clone(old, ESZ * n)
        self.alloc(ESZ * extra)  # contiguous: clone() and this alloc are both 8-aligned and adjacent
        self.events_off = new
        self.put(self.fc + 0x30, "<Q", new)
        self.n_events = n + extra
        self.put(self.fc + 0x16, "<H", self.n_events)
        return n

    def add_action_to_actor(self, actor, action_name):
        """Actor's action list := old + [action_name] (a new pointer array); returns the new action's index."""
        a = self.actors[actor]
        off, n = a["off"], len(a["actions"])
        arr = self.alloc(8 * (n + 1))
        old = self.u64(off + 0x18)
        for k in range(n):
            self.put_ptr(arr + 8 * k, self.u64(old + 8 * k))
        self.put_ptr(arr + 8 * n, self.add_string(action_name))
        self.put(off + 0x18, "<Q", arr)
        self.put(off + 0x30, "<H", n + 1)
        self.n_actions += 1
        self.put(self.fc + 0x12, "<H", self.n_actions)
        a["actions"].append(action_name)
        return n

    def build(self) -> bytes:
        data_end = self.relt + len(self.tail) if self.tail else self.data_end
        relt = self.alloc(0)
        entries = self.encode_relt(self.slots)
        head = bytearray(0x28)
        head[0:4] = b"RELT"
        struct.pack_into("<IIIQIIII", head, 4, relt, 1, 0, 0, 0, data_end, 0, len(entries))
        body = b"".join(struct.pack("<II", o, m) for o, m in entries)
        out = bytearray(self.b[:self.relt]) + self.tail + head + body
        struct.pack_into("<I", out, 0x18, relt)
        struct.pack_into("<I", out, 0x1C, len(out))
        return bytes(out)


# ---- reading and writing the romfs files ----
def flow_path(name, root=B.ROMFS):
    return root.joinpath(*FLOW_DIR, f"{name}.bfevfl.zs")


def zs_dict():
    return B.dictionaries()["zs.zsdic"]


def load_flow(name) -> Evfl:
    raw = zstd.ZstdDecompressor(dict_data=zs_dict()).decompress(flow_path(name).read_bytes(), max_output_size=64 << 20)
    return Evfl(raw, name)


def save_flow(raw: bytes, name, out_mod: Path) -> Path:
    p = flow_path(name, out_mod / "romfs")
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(zstd.ZstdCompressor(level=19, dict_data=zs_dict()).compress(raw))
    return p


# ---- the patches ----
class Patch:
    """Helpers for making new events by cloning the flow's own ones of the same shape."""

    def __init__(self, f: Evfl, n_new: int):
        self.f = f
        self.first = f.move_events(n_new)
        self.next_free = self.first
        self.end = self.first + n_new

    def new_event(self, template, name):
        """A copy of event `template` (record, relocated slots, and its case array if a switch) as a new event."""
        f = self.f
        if self.next_free >= self.end:
            raise RuntimeError("more new events than reserved")
        i, self.next_free = self.next_free, self.next_free + 1
        src, dst = f.ev_off(template), f.ev_off(i)
        for k in range(ESZ):
            f.put(dst + k, "B", f.u8(src + k))
        for s in [s for s in f.slots if src <= s < src + ESZ]:
            f.slots.add(dst + s - src)
        f.put_ptr(dst, f.add_string(name))
        if f.u8(src + 8) == SWITCH:  # its own case array, same length as the template's
            pc, n = f.u64(src + 0x18), f.u16(src + 0xA)
            f.put_ptr(dst + 0x18, f.clone(pc, 8 * n))
        return i

    def set_cases(self, i, targets: dict[int, int]):
        """Switch event i: case values := targets' keys (in order), events := its values; the case count stays."""
        f, e = self.f, self.f.ev_off(i)
        pc, n = f.u64(e + 0x18), f.u16(e + 0xA)
        if len(targets) != n:
            raise ValueError(f"E{i}: {len(targets)} cases for an array of {n}")
        for k, (value, target) in enumerate(targets.items()):
            f.put(pc + 8 * k, "<I", value)
            f.put(pc + 8 * k + 4, "<H", target)

    def set_next(self, i, target):
        self.f.put(self.f.ev_off(i) + 0xA, "<H", target)

    def set_call(self, i, actor, index):
        e = self.f.ev_off(i)
        self.f.put(e + 0xC, "<H", actor)
        self.f.put(e + 0xE, "<H", index)

    def set_params(self, i, p):
        self.f.put_ptr(self.f.ev_off(i) + 0x10, p)

    def string_item_like(self, item, text):
        """A copy of a string parameter item, holding `text`."""
        f = self.f
        if f.u8(item) != 5:
            raise ValueError(f"{item:#x} is not a string item")
        new = f.clone(item, 0x18)
        f.put_ptr(new + 0x10, f.add_string(text))
        return new

    def int_item_like(self, item, value):
        f = self.f
        if f.u8(item) != 2:
            raise ValueError(f"{item:#x} is not an int item")
        new = f.clone(item, 0x18)
        f.put(new + 0x10, "<i", value)
        return new

    def root_like(self, root, replace: dict[str, int]):
        """A copy of a parameter container (same key dictionary), with some items swapped for new ones."""
        f = self.f
        if f.u8(root) != 1:
            raise ValueError(f"{root:#x} is not a container")
        n = f.u16(root + 2)
        keys = f.dic(f.u64(root + 8))
        new = f.clone(root, 0x10 + 8 * n)
        for key, item in replace.items():
            f.put_ptr(new + 0x10 + 8 * keys.index(key), item)
        return new


def flag_params(p: Patch, template_switch):
    """{GameDataName: LOCK_FLAG, Index: -1} from an EventQueryIsGameDataBool switch's own parameters."""
    f = p.f
    root = f.u64(f.ev_off(template_switch) + 0x10)
    keys = f.dic(f.u64(root + 8))
    name_item = f.u64(root + 0x10 + 8 * keys.index("GameDataName"))
    return p.root_like(root, {"GameDataName": p.string_item_like(name_item, LOCK_FLAG)})


def patch_ocarina(f: Evfl):
    E = {name: f.event(i) for name, i in (("E44", 44), ("E46", 46), ("E47", 47), ("E152", 152))}
    # the expected shape (Longshot v3.2.0 romfs); anything else -> refuse rather than guess
    checks = [
        (E["E44"]["type"] == JOIN and E["E44"]["next"] == 47, "E44 join -> E47"),
        (E["E47"].get("call") == "EventQueryMelodyTypeForNormal", "E47 melody switch"),
        (E["E46"]["type"] == SUBFLOW and E["E46"]["next"] == 152 and E["E46"]["sub"] == "<PlayAuto>",
         "E46 PlayAuto -> E152"),
        (E["E152"].get("call") == "EventQueryMelodyTypeForNormal", "E152 melody switch"),
        (f.event(66).get("call") == "EventQueryPlayerIsChild", "E66 result camera switch"),
        (f.event(163)["type"] == SUBFLOW and f.event(163)["sub"] == "<LightOff>", "E163 LightOff"),
        (f.event(180).get("call") == "EventQueryIsGameDataBool", "E180 GameData switch"),
        (f.event(208).get("call") == "EventTriggerSetGameDataBool", "E208 GameData action"),
        (f.event(48).get("call") == "EventQueryMelodyTypeForNormal" and len(f.event(48)["cases"]) == 13,
         "E48 13-way melody switch"),
    ]
    waits = {}  # E191's replay waits: melody -> wait event (same frames used here)
    for value, target in f.event(191)["cases"]:
        d = f.event(target)
        if d.get("call") == "EventWait":
            waits[value] = target
    checks.append((set(range(6)) <= set(waits), f"E191 waits for melodies 0-5 ({sorted(waits)})"))
    w80 = f.event(243)
    checks.append((w80.get("call") == "EventWait" and w80["params"].get("Frames") == 80, "E243 wait 80"))
    w250 = f.event(194)
    checks.append((w250.get("call") == "EventWait" and w250["params"].get("Frames") == 250, "E194 wait 250"))
    bad = [what for ok, what in checks if not ok]
    if bad:
        raise SystemExit(f"Dm_SY_Ocarina isn't the flow this was made for (Longshot v3.2.0): {', '.join(bad)}")

    game_data = f.find_actor("GameDataActor")
    set_int = f.add_action_to_actor(game_data, "EventTriggerSetGameDataInt")
    p = Patch(f, 2 + 2 + 13 + 13)
    lock = flag_params(p, 180)

    # E44 -> S0: locked -> melody -> SONG_INT := melody + 1 -> E66 (OoT's own result camera and success replay)
    s0 = p.new_event(180, "OoTBridgeSongLock_Start")
    p.set_params(s0, lock)
    m0 = p.new_event(48, "OoTBridgeSongLock_Melody")
    root208 = f.u64(f.ev_off(208) + 0x10)
    keys208 = f.dic(f.u64(root208 + 8))
    int_item = f.u64(root208 + 0x10 + 8 * keys208.index("Index"))  # an int item (-1) to copy
    name_item = f.u64(root208 + 0x10 + 8 * keys208.index("GameDataName"))
    song_name = p.string_item_like(name_item, SONG_INT)
    sets = {}
    for k in range(13):
        a = p.new_event(208, f"OoTBridgeSongLock_Tell{k:02d}")
        p.set_call(a, game_data, set_int)
        p.set_params(a, p.root_like(root208, {"GameDataName": song_name, "Value": p.int_item_like(int_item, k + 1)}))
        p.set_next(a, 66)
        sets[k] = a
    p.set_cases(m0, sets)
    p.set_cases(s0, {0: 47, 1: m0})
    p.set_next(44, s0)

    # E46 -> S1: locked -> melody -> wait the replay out -> E163 LightOff (no effect, no sensor, no Pierre)
    s1 = p.new_event(180, "OoTBridgeSongLock_End")
    p.set_params(s1, lock)
    m1 = p.new_event(48, "OoTBridgeSongLock_Wait")
    frames = {k: waits[k] for k in range(6)}
    frames.update({k: 194 for k in range(6, 12)})  # warp songs: 250 frames
    frames[12] = 243  # Scarecrow's Song: 80
    ends = {}
    for k in range(13):
        w = p.new_event(frames[k], f"OoTBridgeSongLock_Wait{k:02d}")
        p.set_next(w, 163)
        ends[k] = w
    p.set_cases(m1, ends)
    p.set_cases(s1, {0: 152, 1: m1})
    p.set_next(46, s1)
    if p.next_free != p.end:
        raise RuntimeError("unused new events")
    return {"start": s0, "end": s1, "tell": sets, "wait": ends}


def patch_warp(f: Evfl):
    e216, e35, e93 = f.event(216), f.event(35), f.event(93)
    ok = (e216["type"] == ACTION and e216["next"] == 35 and e35.get("call") == "EventQueryHasFaroreWindPoint"
          and e93["type"] == SUBFLOW and e93["sub"] == "<DisableWarp>")
    gd = f.find_event(lambda d: d.get("call") == "EventQueryIsGameDataBool" and len(d.get("cases", [])) == 2)
    if not ok:
        raise SystemExit("WarpEvent isn't the flow this was made for (Longshot v3.2.0): E216 -> E35 / E93 DisableWarp")
    p = Patch(f, 1)
    s = p.new_event(gd, "OoTBridgeSongLock_Farore")
    p.set_params(s, flag_params(p, gd))
    p.set_cases(s, {0: 35, 1: 93})
    p.set_next(216, s)
    return {"lock": s}


# ---- checks on the written files ----
def reachable(f: Evfl, roots, stop=()):
    seen, todo = set(), list(roots)
    while todo:
        x = todo.pop()
        if x in seen or x in stop or x >= f.n_events:
            continue
        seen.add(x)
        todo += f.succ(x)
    return seen


def verify(orig: Evfl, new: Evfl, new_events: dict, effects: set[int], locked_roots, name):
    """Old events read back the same (but for the rewired ones), the new ones parse, and no effect event can be
    reached on the locked branches."""
    changed = set()
    for i in range(orig.n_events):
        a, b = orig.event(i), new.event(i)
        a.pop("off"), b.pop("off")
        if a != b:
            changed.add(i)
    for i in range(orig.n_events, new.n_events):
        new.event(i)
    if orig.entry_points() != new.entry_points():
        raise SystemExit(f"{name}: entry points changed")
    bad = reachable(new, locked_roots) & effects
    if bad:
        raise SystemExit(f"{name}: effect events still reachable when locked: {sorted(bad)}")
    return changed


def main():
    args = sys.argv[1:]
    if args[:1] == ["--dump"]:
        f = load_flow(args[1])
        print(f"{f.name}: {f.n_actors} actors, {f.n_events} events, entry points {f.entry_points()}")
        for i in range(f.n_events):
            print(f.describe(i))
        return
    out_mod = Path(args[0]) if args else HERE.parent / "mod" / "longshot" / "OoTBridge Song Lock"

    # the reader/writer round trip: an unpatched file must come back byte for byte
    for name in ("Dm_SY_Ocarina", "WarpEvent"):
        raw0 = zstd.ZstdDecompressor(dict_data=zs_dict()).decompress(flow_path(name).read_bytes(),
                                                                     max_output_size=64 << 20)
        if Evfl(raw0, name).build() != raw0:
            raise SystemExit(f"{name}: rebuilding the unpatched file doesn't give it back; not writing")

    # Dm_SY_Ocarina
    f = load_flow("Dm_SY_Ocarina")
    orig = load_flow("Dm_SY_Ocarina")
    # what a song does, by event: the dispatch switches, the warps, Epona / Talon / Saria / Sun subflows, the condition
    # sensors (Sun's Song, Song of Storms) and Pierre
    effects = {45, 48, 52, 53, 54, 55, 56, 57, 58, 69, 70, 72, 85, 125, 126, 127, 150, 151, 152, 172, 174, 191}
    info = patch_ocarina(f)
    raw = f.build()
    g = Evfl(raw, "Dm_SY_Ocarina (patched)")
    changed = verify(orig, g, info, effects, [], "Dm_SY_Ocarina")
    if changed != {44, 46}:
        raise SystemExit(f"Dm_SY_Ocarina: unexpected events changed: {sorted(changed)}")
    # walk the locked path: from S0 take only case 1 at S0/S1, everything else as the flow goes
    s0, s1 = info["start"], info["end"]
    seen, todo = set(), [s0]
    while todo:
        x = todo.pop()
        if x in seen:
            continue
        seen.add(x)
        if x in (s0, s1):
            todo.append(dict(g.event(x)["cases"])[1])
        else:
            todo += g.succ(x)
    hit = seen & effects
    if hit:
        raise SystemExit(f"Dm_SY_Ocarina: locked path still reaches {sorted(hit)}")
    if s1 not in seen:
        raise SystemExit("Dm_SY_Ocarina: the locked path never reaches the end switch")
    p1 = save_flow(raw, "Dm_SY_Ocarina", out_mod)
    print(f"Dm_SY_Ocarina: {orig.n_events} -> {g.n_events} events, {len(orig.slots)} -> {len(g.slots)} pointers, "
          f"{len(orig.b)} -> {len(raw)} bytes; locked path: {len(seen)} events, no effect reachable")
    for i in (44, 46, s0, info["tell"][3], s1, info["wait"][6]):
        print("  " + g.describe(i)[:230])
    print(f"  -> {p1}")

    # WarpEvent (Farore's Wind)
    w = load_flow("WarpEvent")
    worig = load_flow("WarpEvent")
    winfo = patch_warp(w)
    wraw = w.build()
    wg = Evfl(wraw, "WarpEvent (patched)")
    changed = verify(worig, wg, winfo, set(), [], "WarpEvent")
    if changed != {216}:
        raise SystemExit(f"WarpEvent: unexpected events changed: {sorted(changed)}")
    locked = reachable(wg, [dict(wg.event(winfo["lock"])["cases"])[1]])
    farore = {i for i in range(worig.n_events)
              if worig.event(i).get("call") in ("EventReserveBancChangeForFaroreWind", "EventSetFaroreWindPoint",
                                                "EventPlayerUseFaroreWind")}
    if locked & farore:
        raise SystemExit(f"WarpEvent: locked branch reaches {sorted(locked & farore)}")
    p2 = save_flow(wraw, "WarpEvent", out_mod)
    print(f"WarpEvent: {worig.n_events} -> {wg.n_events} events; locked branch: {len(locked)} events, no warp, "
          f"no warp point")
    for i in (216, winfo["lock"]):
        print("  " + wg.describe(i)[:230])
    print(f"  -> {p2}")

    (out_mod / "README.txt").write_text(
        "OoTBridge Song Lock - built by OoT Link x Skyrim's tools/make_song_lock.py from your own romfs.\n"
        "While the bridge's reader follows Link (it sets the GameData flag " + LOCK_FLAG + "),\n"
        "songs played on OoT's ocarina only play: no warp, no Sun's Song / Storms / Epona / Saria / Pierre; the reader\n"
        "tells Skyrim which song it was (" + SONG_INT + " = song + 1) and Skyrim does the effect.\n"
        "Farore's Wind is refused (\"can't use that here\"). With the reader off, OoT plays songs as usual.\n"
        "Longshot reads mods at start: restart Longshot after installing or updating this folder.\n")
    print(f"Song lock mod written to {out_mod}")


if __name__ == "__main__":
    main()
