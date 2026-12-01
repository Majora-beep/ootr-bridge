"""Brain side of the OoT Bridge (protocol v2): read Link from the Longshot recomp, publish to Local\\OoTBridge_v2.

Read-only on the game. Mirrors bridge/protocol/include/ootbridge/protocol.h byte for byte (asserted below).

    python -I tools/ootbridge_reader.py                     # default: Longshot's control bridge (no admin needed)
    python -I tools/ootbridge_reader.py --link g:0x...      # old route: raw memory reads (admin; address moves)
    python -I tools/ootbridge_reader.py --selftest          # protocol round trip with no game (fake host writer)
    python -I tools/ootbridge_reader.py --bg-fps 30         # fixed 30 cap in the background (default: host's fps)
    python -I tools/ootbridge_reader.py --bg-restore        # undo background mode left by a killed reader

Background mode (BackgroundThrottle): while longshot.exe is not the foreground window, OoT's frame cap drops to the
host game's own frame rate (60 with no host; never above your cap) and frame generation goes off (at 60: about half
the CPU and under half the GPU). Your own settings come back when OoT is focused or the reader stops.
--no-bg-throttle turns it off.

The control-bridge route needs HOS_CONTROL=ootbridge in the game folder's longshot_env.txt. It subscribes to the
game's "oot" event (one per game frame: pos, facing, camera, map, age, life, loading, event) and publishes each one.
"""
from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes as wt
import importlib.util
import json
import math
import os
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent

MAGIC = 0x42544F4F
VERSION = 2
SHM_NAME = "Local\\OoTBridge_v2"

ST_READER_UP, ST_BASE_FOUND, ST_LINK_FOUND, ST_IN_EVENT, ST_LOADING, ST_ADULT = 1, 2, 4, 8, 16, 32
ST_PROMPT_EMPTY = 64
ST_CAMERA_PITCH = 128  # cameraPitch is valid
ST_ACTION = 256        # action/actionSeq/actionFlags are valid (filled once OoT's attack state is found)
ST_SWORD_HITS = 512    # hitSeq is valid: +1 each time OoT's sword hitbox goes live (the host times its hits to it)
ST_STICK_TURNED = 1024  # the reader feeds OoT the pad's left stick turned by the host's stickTurn (StickTurn)
ST_OCARINA_OUT = 2048  # OoT's ocarina is out (ItemWatch: Enum #126 = "Ocarina"); guest_status::kOcarinaOut
ST_LENS_ACTIVE = 4096  # OoT's Lens of Truth is on (ItemWatch: PlayerStatus.IsActiveGlassTruth); guest_status::kLensActive
ACT_GUARD, ACT_SWORD_OUT, ACT_SWORD_KNOWN, ACT_SWORD_LIVE = 1, 2, 4, 8  # guest_action_flags::
HOST_WANTS_PAD = 1  # host_flags::kWantsPad: the host game has the controller; hold OoT's input
HOST_FOLLOWING = 2  # host_flags::kFollowing: follow mode drives the host; the pad's Back opens the host's menu
HOST_STICK_TURN = 4  # host_flags::kStickTurn: host.stickTurn is valid; turn the left stick by it for OoT
HOST_UNLIMITED = 8  # host_flags::kUnlimited: with kFollowing, keep OoT's ammo / magic / life full (ItemWatch._unlimited)
HOST_SNEAK_WALK = 16  # host_flags::kSneakWalk: the host sneaks; feed OoT the left stick capped to a walk (StickTurn)
HOST_TALK_FOCUS = 32  # host_flags::kTalkFocus: Z focuses a friendly NPC; OoT gets only the left stick (StickTurn), not ZL
HOST_TALK_READY = 128  # host_flags::kTalkReady: a Z now would be a talk focus; hold OoT's input as LT starts to move
HOST_STICK_HOLD = 64  # host_flags::kStickHold: a beam on the Mirror Shield; OoT gets a neutral stick, its buttons stay (R up)


class BackWatch:
    """The pad's Back/View button in follow mode (user, 2026-11-25): Back opens Skyrim's menu then, and OoT is not to
    act on it - but Longshot's own Back binding stays on (user: "i dont want you to disable longshots back binding").
    OoT reads the real press first and opens its pause map (Switch Minus); measured: the game frame stops advancing
    while that map is open, and a pipe press of Minus closes it again, also while the reader holds OoT's input
    (exclusive stick). So: Back pressed while the host reports kFollowing -> once it is released, if OoT's game frame
    has stopped (the map opened), press Minus once to close it. Outside follow mode Back is left to OoT and Skyrim.
    Own connection and thread, because the main loop's OoT events stop while OoT is paused."""

    BACK = 0x0020

    class _Gamepad(ctypes.Structure):
        _fields_ = [("wButtons", ctypes.c_ushort), ("bLeftTrigger", ctypes.c_ubyte), ("bRightTrigger", ctypes.c_ubyte),
                    ("sThumbLX", ctypes.c_short), ("sThumbLY", ctypes.c_short), ("sThumbRX", ctypes.c_short),
                    ("sThumbRY", ctypes.c_short)]

    def __init__(self, blk):
        import threading

        class _State(ctypes.Structure):
            _fields_ = [("dwPacketNumber", ctypes.c_ulong), ("Gamepad", BackWatch._Gamepad)]

        self._State = _State
        self.blk = blk
        self.host_tick, self.host_seen = 0, 0.0
        self.dll = None
        for name in ("xinput1_4", "xinput1_3", "xinput9_1_0"):
            try:
                self.dll = getattr(ctypes.windll, name)
                break
            except OSError:
                continue
        if self.dll is None:
            log("back watch: no XInput DLL; OoT's map isn't closed after Back in follow mode")
            return
        threading.Thread(target=self._run, daemon=True).start()

    def _down(self) -> bool:
        st = self._State()
        for i in range(4):
            if self.dll.XInputGetState(i, ctypes.byref(st)) == 0 and st.Gamepad.wButtons & self.BACK:
                return True
        return False

    def _following(self) -> bool:
        """The host is alive (its tick moved in the last 0.5 s) and reports follow mode."""
        h = read_host(self.blk)
        if h is None or not h.tick:
            return False
        now = time.perf_counter()
        if h.tick != self.host_tick:
            self.host_tick, self.host_seen = h.tick, now
        return now - self.host_seen < 0.5 and bool(h.hostFlags & HOST_FOLLOWING)

    def _pads(self) -> list:
        st = self._State()
        return [i for i in range(4) if self.dll.XInputGetState(i, ctypes.byref(st)) == 0]

    def _run(self):
        c = None
        prev = False
        armed = False
        pads, next_pads = None, 0.0
        while True:
            try:
                if time.perf_counter() >= next_pads:  # diagnostic: does this process see the pad at all?
                    now_pads = self._pads()
                    if now_pads != pads:
                        pads = now_pads
                        log(f"back watch: XInput pads seen: {pads or 'none (a pad Steam Input or another driver hides?)'}")
                    next_pads = time.perf_counter() + 5.0
                down = self._down()
                following = self._following()  # every poll, so the host's tick is tracked
                if down and not prev:
                    armed = following
                    log(f"back watch: Back down (host following: {following})")
                if not down and prev and armed:
                    armed = False
                    if c is None:
                        spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
                        mod = importlib.util.module_from_spec(spec)
                        spec.loader.exec_module(mod)
                        c = mod.Control()
                    f0 = c.call("status").get("game", {}).get("frame")
                    time.sleep(0.12)
                    f1 = c.call("status").get("game", {}).get("frame")
                    if f0 is not None and f0 == f1:
                        c.call("press", buttons=["Minus"], frames=4)
                        log("back watch: Back in follow mode opened OoT's map; closed it (Skyrim's menu has Back)")
                    else:
                        log("back watch: Back in follow mode; OoT didn't pause, nothing to close")
                prev = down
                time.sleep(0.01)
            except Exception as e:  # EOFError when OoT restarts, etc.
                log(f"back watch: {e.__class__.__name__}: {e}; retrying")
                c = None
                armed = False
                time.sleep(1.0)


class Vec3(ctypes.Structure):
    _fields_ = [("x", ctypes.c_float), ("y", ctypes.c_float), ("z", ctypes.c_float)]


class GuestState(ctypes.Structure):
    _fields_ = [("tick", ctypes.c_uint64), ("time", ctypes.c_double), ("status", ctypes.c_uint32),
                ("readerPid", ctypes.c_uint32), ("guestBase", ctypes.c_uint64), ("linkPos", Vec3),
                ("linkFacing", ctypes.c_float), ("cameraYaw", ctypes.c_float), ("life", ctypes.c_int16),
                ("maxLife", ctypes.c_int16), ("cameraPitch", ctypes.c_float), ("action", ctypes.c_uint8),
                ("actionSeq", ctypes.c_uint8), ("actionFlags", ctypes.c_uint8), ("hitSeq", ctypes.c_uint8),
                ("reserved", ctypes.c_uint32 * 4)]


class HostState(ctypes.Structure):
    _fields_ = [("tick", ctypes.c_uint64), ("time", ctypes.c_double), ("hostPid", ctypes.c_uint32),
                ("inGame", ctypes.c_uint8), ("hostFlags", ctypes.c_uint8), ("ageRequest", ctypes.c_uint8),
                ("reserved0", ctypes.c_uint8), ("playerPos", Vec3),
                ("playerHeading", ctypes.c_float), ("stickTurn", ctypes.c_float), ("reserved", ctypes.c_uint32 * 7)]


class Block(ctypes.Structure):
    _fields_ = [("magic", ctypes.c_uint32), ("version", ctypes.c_uint32), ("guestSeq", ctypes.c_uint32),
                ("pad0", ctypes.c_uint32), ("guest", GuestState), ("hostSeq", ctypes.c_uint32),
                ("pad1", ctypes.c_uint32), ("host", HostState)]


assert ctypes.sizeof(GuestState) == 80
assert ctypes.sizeof(HostState) == 72
assert Block.guest.offset == 16 and Block.hostSeq.offset == 96 and Block.host.offset == 104
assert ctypes.sizeof(Block) == 176

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.CreateFileMappingW.restype = wt.HANDLE
k32.CreateFileMappingW.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.DWORD, wt.DWORD, wt.DWORD, wt.LPCWSTR]
k32.MapViewOfFile.restype = ctypes.c_void_p
k32.MapViewOfFile.argtypes = [wt.HANDLE, wt.DWORD, wt.DWORD, wt.DWORD, ctypes.c_size_t]
k32.GetCurrentProcess.restype = wt.HANDLE
k32.LocalFree.argtypes = [ctypes.c_void_p]
k32.OpenProcess.restype = wt.HANDLE
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ctypes.POINTER(wt.DWORD)]
k32.CloseHandle.argtypes = [wt.HANDLE]
u32 = ctypes.WinDLL("user32", use_last_error=True)
u32.GetForegroundWindow.restype = wt.HWND
u32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
INVALID_HANDLE_VALUE = wt.HANDLE(-1)
FILE_MAP_ALL_ACCESS = 0xF001F


class SECURITY_ATTRIBUTES(ctypes.Structure):
    _fields_ = [("nLength", wt.DWORD), ("lpSecurityDescriptor", ctypes.c_void_p), ("bInheritHandle", wt.BOOL)]


def current_user_sid() -> str | None:
    adv = ctypes.WinDLL("advapi32", use_last_error=True)
    adv.OpenProcessToken.argtypes = [wt.HANDLE, wt.DWORD, ctypes.POINTER(wt.HANDLE)]
    adv.GetTokenInformation.argtypes = [wt.HANDLE, ctypes.c_int, ctypes.c_void_p, wt.DWORD, ctypes.POINTER(wt.DWORD)]
    adv.ConvertSidToStringSidW.argtypes = [ctypes.c_void_p, ctypes.POINTER(wt.LPWSTR)]
    tok = wt.HANDLE()
    if not adv.OpenProcessToken(k32.GetCurrentProcess(), 0x0008, ctypes.byref(tok)):  # TOKEN_QUERY
        return None
    need = wt.DWORD()
    adv.GetTokenInformation(tok, 1, None, 0, ctypes.byref(need))  # TokenUser
    buf = ctypes.create_string_buffer(need.value)
    if not adv.GetTokenInformation(tok, 1, buf, need, ctypes.byref(need)):
        return None
    psid = ctypes.c_void_p.from_buffer(buf).value  # TOKEN_USER.User.Sid
    out = wt.LPWSTR()
    if not adv.ConvertSidToStringSidW(ctypes.c_void_p(psid), ctypes.byref(out)):
        return None
    sid = out.value
    k32.LocalFree(out)
    return sid


def open_to_user_sa():
    """Either side may run as admin (MO2 and the recomp do) while the other does not. A mapping made with an elevated
    token's default DACL admits only admins, so admit this Windows user (same SID elevated or not), SYSTEM and
    admins, and nobody else. Skyrim's plugin builds the same descriptor."""
    adv = ctypes.WinDLL("advapi32", use_last_error=True)
    sid = current_user_sid()
    if not sid:
        return None
    sd = ctypes.c_void_p()
    if not adv.ConvertStringSecurityDescriptorToSecurityDescriptorW(
            f"D:(A;;GA;;;{sid})(A;;GA;;;SY)(A;;GA;;;BA)", 1, ctypes.byref(sd), None):
        return None
    sa = SECURITY_ATTRIBUTES(ctypes.sizeof(SECURITY_ATTRIBUTES), sd, False)
    open_to_user_sa._keep = sa
    return ctypes.byref(sa)


def map_block(name: str = SHM_NAME) -> Block:
    h = k32.CreateFileMappingW(INVALID_HANDLE_VALUE, open_to_user_sa(), 0x04, 0, ctypes.sizeof(Block), name)
    if not h:
        raise OSError(f"CreateFileMappingW failed: {ctypes.get_last_error()}")
    view = k32.MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, ctypes.sizeof(Block))
    if not view:
        raise OSError(f"MapViewOfFile failed: {ctypes.get_last_error()}")
    map_block._keep = h  # the handle stays open for the life of the process
    blk = Block.from_address(view)
    if blk.magic != MAGIC:
        blk.version = VERSION
        blk.magic = MAGIC
    return blk


def write_guest(blk: Block, g: GuestState):
    # x64 stores are not reordered with other stores, so plain writes in order give the seqlock its ordering
    seq = blk.guestSeq
    blk.guestSeq = (seq + 1) & 0xFFFFFFFF
    ctypes.memmove(ctypes.addressof(blk.guest), ctypes.addressof(g), ctypes.sizeof(g))
    blk.guestSeq = (seq + 2) & 0xFFFFFFFF


def read_host(blk: Block) -> HostState | None:
    for _ in range(8):
        before = blk.hostSeq
        if before & 1:
            continue
        h = HostState.from_buffer_copy(bytes(blk.host))
        if blk.hostSeq == before:
            return h
    return None


def write_host(blk: Block, h: HostState):  # self-test only: plays the Skyrim side
    seq = blk.hostSeq
    blk.hostSeq = (seq + 1) & 0xFFFFFFFF
    ctypes.memmove(ctypes.addressof(blk.host), ctypes.addressof(h), ctypes.sizeof(h))
    blk.hostSeq = (seq + 2) & 0xFFFFFFFF


# ---- Link's live pose (protocol.h PoseBlock, mapping Local\OoTBridge_Pose_v1) ----------------------------------
POSE_MAGIC = 0x504F4F4F
POSE_VERSION = 1
POSE_SHM_NAME = "Local\\OoTBridge_Pose_v1"
MAX_JOINTS = 384
JOINT_NAME_LEN = 48


class PoseJoint(ctypes.Structure):
    _fields_ = [("rot", ctypes.c_float * 9), ("pos", ctypes.c_float * 3), ("scale", ctypes.c_float * 3)]


class PoseBlock(ctypes.Structure):
    _fields_ = [("magic", ctypes.c_uint32), ("version", ctypes.c_uint32), ("seq", ctypes.c_uint32),
                ("count", ctypes.c_uint32), ("tick", ctypes.c_uint64), ("time", ctypes.c_double),
                ("namesId", ctypes.c_uint32), ("flags", ctypes.c_uint32),
                ("names", (ctypes.c_char * JOINT_NAME_LEN) * MAX_JOINTS), ("joints", PoseJoint * MAX_JOINTS)]


assert ctypes.sizeof(PoseJoint) == 60 and PoseBlock.names.offset == 40
assert PoseBlock.joints.offset == 40 + MAX_JOINTS * JOINT_NAME_LEN
assert ctypes.sizeof(PoseBlock) == 40 + MAX_JOINTS * (JOINT_NAME_LEN + 60)


def map_pose_block(name: str = POSE_SHM_NAME) -> PoseBlock:
    size = ctypes.sizeof(PoseBlock)
    h = k32.CreateFileMappingW(INVALID_HANDLE_VALUE, open_to_user_sa(), 0x04, 0, size, name)
    if not h:
        raise OSError(f"CreateFileMappingW failed: {ctypes.get_last_error()}")
    view = k32.MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, size)
    if not view:
        raise OSError(f"MapViewOfFile failed: {ctypes.get_last_error()}")
    map_pose_block._keep = h
    blk = PoseBlock.from_address(view)
    blk.version = POSE_VERSION
    blk.magic = POSE_MAGIC
    return blk


LOG = HERE.parent / "work" / "bridge" / "reader.log"


def log(msg: str):
    print(msg, flush=True)
    LOG.parent.mkdir(parents=True, exist_ok=True)
    with LOG.open("a", encoding="utf-8") as f:
        f.write(time.strftime("[%H:%M:%S] ") + msg + "\n")


def load_scanner():
    spec = importlib.util.spec_from_file_location("longshot_scan", HERE / "longshot_scan.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


KNOWN_GUEST_BASE = 0x100000000000  # Longshot v3.0.0: host = guest + this (informational in v1)
PIPE = r"\\.\pipe\ootbridge"


def pipe_lines(f):
    # Read in chunks (a pipe read returns whatever has arrived). Reading one byte at a time in Python starved the
    # camera thread and stalled the event stream for ~0.5 s every second (seen in Skyrim's log as brain stale/up).
    buf = bytearray()
    while True:
        chunk = f.read(1 << 16)
        if not chunk:
            return
        buf += chunk
        while True:
            i = buf.find(b"\n")
            if i < 0:
                break
            line = bytes(buf[:i])
            del buf[: i + 1]
            yield line.decode()


class CameraWatch:
    """OoT's camera tilt, read from guest memory through a second control-bridge connection (background thread).

    The camera block (found 2026-11-22, Longshot v3.0.0): +0x00 camera position (Vec3), +0x0C.. view-projection
    rows, +0x2C unit forward vector. Its slot can hold other data in another run, so it is found by shape: a
    position 0.5-30 m from Link and a unit vector at +0x2C whose horizontal part points from there to Link.
    Re-checked on every read; searched again when the check fails."""

    SEARCH_CENTRE = 0x1007400000
    SEARCH_SPAN = 8  # MiB on each side, nearest first
    FWD = 0x2C

    def __init__(self):
        import threading
        self.link = None          # latest Link position (set by the event loop)
        self.pitch = None         # radians, + = camera looks up
        self.block = None
        self.bad_since = 0.0
        self.lock = threading.Lock()
        threading.Thread(target=self._run, daemon=True).start()

    @staticmethod
    def _plausible(pos, fwd, link):
        fx, fy, fz = fwd
        n = math.sqrt(fx * fx + fy * fy + fz * fz)
        if not (0.97 < n < 1.03) or not (0.3 < math.dist(pos, link) < 40.0):
            return None
        return math.atan2(fy, math.hypot(fx, fz))

    @staticmethod
    def _check(pos, fwd, link):
        fx, fy, fz = fwd
        n = math.sqrt(fx * fx + fy * fy + fz * fz)
        if not (0.98 < n < 1.02):
            return None
        dx, dz = link[0] - pos[0], link[2] - pos[2]
        hd, hn = math.hypot(dx, dz), math.hypot(fx, fz)
        dist = math.dist(pos, link)
        if not (0.5 < dist < 30.0) or hd < 0.2 or hn < 0.05:
            return None
        if (fx * dx + fz * dz) / (hd * hn) < 0.98:
            return None
        return math.atan2(fy, hn)

    def _find(self, c, link):
        import base64
        import numpy as np
        mib = 1 << 20
        offsets = [0]
        for k in range(1, self.SEARCH_SPAN + 1):
            offsets += [k, -k]
        for k in offsets:
            base = self.SEARCH_CENTRE + k * mib
            r = c.call("mem_read", addr=base, size=mib, format="base64")
            if not r.get("ok"):
                continue
            f = np.frombuffer(base64.b64decode(r["data"]), dtype="<f4")
            n = len(f) - 14
            idx = np.arange(0, n, 4)  # 16-byte aligned blocks
            px, py, pz = f[idx], f[idx + 1], f[idx + 2]
            fx, fy, fz = f[idx + 11], f[idx + 12], f[idx + 13]
            with np.errstate(all="ignore"):
                norm = np.sqrt(fx * fx + fy * fy + fz * fz)
                dx, dz = link[0] - px, link[2] - pz
                hd, hn = np.hypot(dx, dz), np.hypot(fx, fz)
                dist = np.sqrt(dx * dx + (link[1] - py) ** 2 + dz * dz)
                agree = (fx * dx + fz * dz) / (hd * hn)
                ok = (np.abs(norm - 1) < 0.02) & (dist > 0.5) & (dist < 30) & (hd > 0.2) & (hn > 0.05) & (agree > 0.995)
            hits = idx[np.nonzero(ok)[0]]
            if len(hits):
                return base + int(hits[0]) * 4
        return None

    def _run(self):
        import struct
        c = None
        next_search = 0.0
        while True:
            try:
                if c is None:
                    spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
                    mod = importlib.util.module_from_spec(spec)
                    spec.loader.exec_module(mod)
                    c = mod.Control()
                    self.c = c  # the watchdog in run_control closes it if this thread stops answering
                    log("camera watch: connected to the control bridge")
                link = self.link
                if link is None:
                    time.sleep(0.2)
                    continue
                if self.block is None:
                    if time.perf_counter() < next_search:
                        time.sleep(0.2)
                        continue
                    t = time.perf_counter()
                    self.block = self._find(c, link)
                    log(f"camera block {'found at guest %#x' % self.block if self.block else 'not found'} "
                        f"({time.perf_counter() - t:.1f} s)")
                    if self.block is None:
                        next_search = time.perf_counter() + 5.0
                        continue
                r = c.call("mem_read", addr=self.block, size=0x40, format="hex")
                if not r.get("ok"):
                    raise OSError(r.get("message"))
                b = bytes.fromhex(r["data"])
                pos = struct.unpack_from("<3f", b, 0)
                fwd = struct.unpack_from("<3f", b, self.FWD)
                pitch = self._plausible(pos, fwd, self.link or link)
                if pitch is None:
                    self.bad_since = self.bad_since or time.perf_counter()
                    if time.perf_counter() - self.bad_since > 2.0:  # gone for good (area change, slot reused)
                        log(f"camera block at {self.block:#x} no longer checks out for 2 s; searching again")
                        self.block = None
                        self.pitch = None
                        self.bad_since = 0.0
                    time.sleep(0.05)
                    continue
                self.bad_since = 0.0
                self.pitch = pitch
                self.pos, self.fwd = pos, fwd  # for the host's aim camera (GuestState.reserved, see below)
                self.beat = time.perf_counter()
                time.sleep(0.015)
            except Exception as e:  # incl. EOFError when OoT restarts (it killed this thread, data froze; 2026-11-24)
                log(f"camera watch: {e.__class__.__name__}: {e}; retrying")
                self.pitch = None
                self.block = None
                c = None
                time.sleep(1.0)


class PoseStream:
    """Link's live skeleton pose, read from guest memory through its own control-bridge connection (background
    thread) and published to the pose mapping every game frame. See tools/oot_pose.py for the layout and search."""

    def __init__(self):
        import threading
        self.blk = map_pose_block()
        self.blk.count = 0
        self.addr = None
        self.tick = 0
        self.names_id = 0
        # Sword out or away, from the pose (2026-11-23; no clean byte in the player block): while the sword is out,
        # OoT holds the shield hand's fingers in one fixed grip (every joint within ~0.1 deg of work/bridge/
        # shield_grip_R.json, standing or running); sheathed they are >= 27 deg off (clenched running fists).
        self.sword_known = False
        self.sword_out = False
        # Link's age from the "oot" event (main loop): picks the skeleton (adult 327 joints / child 309, the user's
        # "1998 - Link" mod; 2026-11-25). A change drops the array and re-publishes the joint names.
        self.age = "adult"
        self._grip = None   # (joint indices, reference rotations) or False if the file is missing
        self._sword_run = 0
        threading.Thread(target=self._run, daemon=True).start()

    GRIP_FILE = HERE.parent / "work" / "bridge" / "shield_grip_R.json"
    GRIP_FILE_CHILD = HERE.parent / "work" / "bridge" / "shield_grip_R_child.json"
    GRIP_IN, GRIP_OUT = 5.0, 12.0  # degrees: below = gripping, above = not; in between keeps the last state
    GRIP_LEARN_MAX = 30.0  # a learned child grip may differ this much at most from the remake's (else: a tool pose)
    # child Link's grip as OoT really holds it, learned the first time he attacks while the check (the remake's
    # Wait_Sword_Shield f0, GRIP_FILE_CHILD) says "away": an attack means the sword is out (2026-11-28)
    GRIP_FILE_CHILD_LIVE = HERE.parent / "work" / "bridge" / "shield_grip_R_child_live.json"
    # the two-handed Biggoron Sword (2026-11-29: OoT now really equips it - bridge/hsml-equip - and his shield hand is on
    # the hilt, so the shield grip never matched: "on the skyrim side link doesnt draw the 2h weapon"): its own grip,
    # learned from the first attack with it (EquipWeapon from the item watch, pose.weapon)
    GRIP_FILE_BIGGORON_LIVE = HERE.parent / "work" / "bridge" / "shield_grip_R_biggoron_live.json"

    def _sword_check(self, P, rec):
        import json
        import numpy as np
        # one reference per skeleton: adult (live capture) / child (the remake's Player_Child Wait_Sword_Shield f0; 2026-11-28,
        # child Link had no check, so his weapon went away only on the plugin's 10 s no-swing timer: "sheathing ... delay")
        skel = getattr(P, "SKELETON_FILE", "oot_skeleton.json")
        key = ("child" if skel != "oot_skeleton.json" else
               "biggoron" if getattr(self, "weapon", "") == "Weapon_Sword_Biggoron" else "adult")
        self.grip_key = key
        grip_file = {"adult": self.GRIP_FILE, "biggoron": self.GRIP_FILE_BIGGORON_LIVE,
                     "child": self.GRIP_FILE_CHILD_LIVE if self.GRIP_FILE_CHILD_LIVE.exists() else self.GRIP_FILE_CHILD}[key]
        if getattr(self, "_grip_for", None) != key:
            self._grip_for = key
            self._grip = None
            self.sword_known = False
        if self._grip is None:
            try:
                if key == "biggoron" and not grip_file.exists():
                    # not learned yet: the adult grip's joints, no reference (learned at the first attack)
                    ref = json.loads(self.GRIP_FILE.read_text())["joints"]
                    names = [j["name"] for j in P.SKELETON]
                    self._grip = ([names.index(n) for n in ref], None)
                    log("sword check: the Biggoron Sword's grip isn't learned yet (learned at its first attack)")
                else:
                    ref = json.loads(grip_file.read_text())["joints"]
                    names = [j["name"] for j in P.SKELETON]
                    idx = [names.index(n) for n in ref]
                    self._grip = (idx, np.array([ref[n] for n in ref]))
            except (OSError, ValueError, KeyError) as e:
                log(f"sword check off: {grip_file} unusable ({e})")
                self._grip = False
        if not self._grip:
            return
        idx, ref = self._grip
        R = P.local_matrices(rec[idx].astype(np.float64), True)[:, :3, :3]
        if key == "biggoron" and getattr(self, "learn_grip", False):
            self.learn_grip = False
            if not self.sword_out:
                names = [j["name"] for j in P.SKELETON]
                self.GRIP_FILE_BIGGORON_LIVE.write_text(json.dumps({
                    "about": "adult Link's shield-hand joints (local rotation matrices) during an OoT attack with the "
                             "two-handed Biggoron Sword, live (tools/ootbridge_reader.py PoseStream._sword_check)",
                    "joints": {names[i]: R[k].tolist() for k, i in enumerate(idx)}}, indent=1))
                self._grip = (idx, R.copy())
                ref = self._grip[1]
                log(f"sword check: Biggoron Sword grip learned from an attack -> {self.GRIP_FILE_BIGGORON_LIVE.name}")
        if ref is None:
            return
        if getattr(self, "learn_grip", False):
            self.learn_grip = False
            # only a refinement of the reference grip (2026-11-28: one was "learned" at 22:03:41 right after slingshot
            # shots - the tool-holding hand, up to 28 deg off - and from then on child Link's sword never counted as
            # out: "child link also isnt drawing his weapons in skyrim after using a tool")
            # measured against the remake's own grip (Wait_Sword_Shield f0), not the last learned one: 2026-11-29 the
            # grip learned at 03:49 (OoT's live gear then not the save's) was 41 deg off once the reader's pause pulse
            # made OoT really hold the Deku Shield, and the learned file was never replaced ("when switching to young
            # link weapons wont draw")
            try:
                remake = json.loads(self.GRIP_FILE_CHILD.read_text())["joints"]
                ref0 = np.array([remake[n] for n in remake])  # the same joints in the same order as the live file
                ref0 = ref0 if len(ref0) == len(idx) else ref
            except (OSError, ValueError, KeyError):
                ref0 = ref
            t0 = np.einsum("kij,kij->k", R, ref0)
            dev0 = float(np.degrees(np.arccos(np.clip((t0 - 1.0) / 2.0, -1.0, 1.0))).max())
            if dev0 > self.GRIP_LEARN_MAX:
                log(f"sword check: attack pose not learned as child Link's grip ({dev0:.1f} deg off the reference; a "
                    f"tool in hand?)")
            elif skel != "oot_skeleton.json" and not self.sword_out:
                names = [j["name"] for j in P.SKELETON]
                self.GRIP_FILE_CHILD_LIVE.write_text(json.dumps({
                    "about": "child Link's shield-hand joints (local rotation matrices) during an OoT attack, live "
                             "(tools/ootbridge_reader.py PoseStream._sword_check)",
                    "joints": {names[i]: R[k].tolist() for k, i in enumerate(idx)}}, indent=1))
                self._grip = (idx, R.copy())
                ref = self._grip[1]
                log(f"sword check: child grip learned from an attack -> {self.GRIP_FILE_CHILD_LIVE.name}")
        t = np.einsum("kij,kij->k", R, ref)
        dev = float(np.degrees(np.arccos(np.clip((t - 1.0) / 2.0, -1.0, 1.0))).max())
        g_in, g_out = (12.0, 25.0) if key == "biggoron" else (self.GRIP_IN, self.GRIP_OUT)
        want = True if dev < g_in else False if dev > g_out else self.sword_out
        # the Biggoron Sword: both hands move on the hilt as he swings, so its grip matches only now and then - the
        # "away" between swings sheathed and redrew Skyrim's greatsword with its sounds (2026-11-29: "when swinging a 2h
        # sword ... its playing sounds as if i were holstering the 2h sword"); out for 3 s after any attack
        if key == "biggoron" and not want and time.perf_counter() - getattr(self, "last_attack", 0.0) < 3.0:
            want = True
        # young Link: an OoT sword attack (B, the attack watch's slash / spin / jump - tool swings carry kind 0) means
        # the sword is out, for 2.5 s after it (2026-11-30: "young link is still not drawing weapons when attacking" -
        # mid-swing his shield hand is 43-60 deg off the standing grip, so every slash read "away")
        # (0.8 s since 2026-11-30 later: "young link isnt sheathing weapons right away there is a slight delay" - 2.5 s
        # held the sword out well after OoT put it away; a slash is over in ~0.5 s)
        if key == "child" and not want and time.perf_counter() - getattr(self, "last_sword_attack", 0.0) < 0.8:
            want = True
        if want != self.sword_out or not self.sword_known:
            self._sword_run += 1
            if self._sword_run >= (3 if want else 6) or not self.sword_known:  # a few poses, so one odd frame can't flip it
                if want != self.sword_out or not self.sword_known:
                    log(f"sword: {'out' if want else 'away'} (shield-hand grip off by {dev:.1f} deg)")
                self.sword_out = want
                self.sword_known = True
                self._sword_run = 0
        else:
            self._sword_run = 0

    def _publish(self, P, rec):
        import numpy as np
        b = self.blk
        n = P.N
        if self.names_id == 0:  # names first (they never change for one skeleton)
            b.seq = (b.seq + 1) & 0xFFFFFFFF
            for i, j in enumerate(P.SKELETON):
                b.names[i].value = j["name"].encode()[:JOINT_NAME_LEN - 1]
            # the rest emptied: after adult -> child (327 -> 309 joints) adult names were left in slots 309+, and the
            # host, which wants an empty slot after the list, never saw child Link (adult model T-posing; 2026-11-27)
            for i in range(len(P.SKELETON), len(b.names)):
                b.names[i].value = b""
            self.names_id = 1 + (int(time.time()) & 0xFFFF)
            b.namesId = self.names_id
            b.seq = (b.seq + 1) & 0xFFFFFFFF
        # rot[r][c] = R[r][c], where column c of R is stored as floats 4c..4c+2 of the record
        out = np.empty((n, 15), dtype=np.float32)
        out[:, 0:9] = np.transpose(rec[:, [0, 1, 2, 4, 5, 6, 8, 9, 10]].reshape(n, 3, 3), (0, 2, 1)).reshape(n, 9)
        out[:, 9:12] = rec[:, 12:15]
        out[:, 12:15] = rec[:, 20:23]
        self.tick += 1
        b.seq = (b.seq + 1) & 0xFFFFFFFF  # odd: writing (x64 keeps plain stores in order)
        ctypes.memmove(ctypes.addressof(b.joints), out.ctypes.data, out.nbytes)
        b.count = n
        b.tick = self.tick
        b.time = time.perf_counter()
        b.seq = (b.seq + 1) & 0xFFFFFFFF

    def _clear(self):
        self.sword_known = False
        if self.blk.count:
            self.blk.seq = (self.blk.seq + 1) & 0xFFFFFFFF
            self.blk.count = 0
            self.blk.seq = (self.blk.seq + 1) & 0xFFFFFFFF

    def _run(self):
        import base64
        import numpy as np
        c = None
        P = None
        mods = {}         # age -> oot_pose module loaded for that skeleton
        cur_age = None
        next_search = 0.0
        bad_since = 0.0
        searches = 0
        reads, t_stat = 0, time.perf_counter()
        while True:
            try:
                age = "child" if self.age == "child" else "adult"
                if age != cur_age:
                    if age not in mods:
                        os.environ["OOT_POSE_SKELETON"] = "oot_skeleton_child.json" if age == "child" else "oot_skeleton.json"
                        spec = importlib.util.spec_from_file_location(f"oot_pose_{age}", HERE / "oot_pose.py")
                        m = importlib.util.module_from_spec(spec)
                        spec.loader.exec_module(m)
                        mods[age] = m
                    if cur_age is not None:
                        log(f"pose stream: Link is {age} now ({mods[age].N} joints); searching his pose again")
                    P = mods[age]
                    cur_age = age
                    self._clear()
                    self.addr = None
                    self.names_id = 0  # new skeleton: names go out again
                    next_search = 0.0
                if c is None:
                    c = P.control()
                if self.addr is None:
                    self._clear()
                    if time.perf_counter() < next_search:
                        time.sleep(0.2)
                        continue
                    searches += 1
                    # every third try looks much wider (the heap may have moved after an area change or restart)
                    self.addr = P.find_pose(c, span_mib=512 if searches % 3 == 0 else 64, log=log)
                    if self.addr is None:
                        next_search = time.perf_counter() + 3.0
                        continue
                    searches = 0
                r = c.call("mem_read", addr=self.addr, size=P.STRIDE * P.N, format="base64")
                if not r.get("ok"):
                    raise OSError(r.get("message"))
                rec = np.frombuffer(base64.b64decode(r["data"]), dtype="<f4").reshape(P.N, 24)
                if not P.plausible(rec.astype(np.float64)):
                    bad_since = bad_since or time.perf_counter()
                    if time.perf_counter() - bad_since > 1.0:  # area change, child Link, slot reused
                        log(f"pose array at {self.addr:#x} no longer checks out for 1 s; searching again")
                        self.addr = None
                        bad_since = 0.0
                    time.sleep(0.03)
                    continue
                bad_since = 0.0
                self._publish(P, rec)
                self._sword_check(P, rec)
                reads += 1
                now = time.perf_counter()
                if now - t_stat >= 30.0:
                    log(f"pose stream: {reads / (now - t_stat):.0f} poses/s from {self.addr:#x}")
                    reads, t_stat = 0, now
                time.sleep(0.004)
            except (OSError, ValueError, KeyError, EOFError) as e:
                log(f"pose stream: {e.__class__.__name__}: {e}; retrying")
                self._clear()
                self.addr = None
                c = None
                time.sleep(1.0)


class Treadmill:
    """Watches for Link walking off the OoTBridge Safe Field's floor (docs/WEAPONS.md, "Link's surroundings"). The
    walkable ground is the flattened terrain. It ends where Hyrule Field's boundary cliffs stood and still has the
    grotto holes cut into it (2026-11-23: Link fell at (142.8, 9.5), the field's south edge by the (163, 27) grotto).

    When Link drops below the floor (he walked off the map), he is to be moved back to the centre in one frame, by
    writing his position (self.snapper, from tools/link_teleport.py once a working method is found; needs
    HOS_CONTROL_MEM=rw). Never Longshot's scene-change teleport (user, 2026-11-23): its load screen and walk-in make
    Link play animations, which breaks the passthrough. Until the instant move exists, this only logs. A save from
    outside the safe field (e.g. Lake Hylia, part of the HyruleField map) puts Link under the floor for good: the
    reader names tools/fix_save_pos.py for it.

    Every event start or position jump is written to the log with Link's path at full rate (the last 6 s), so the
    floor's real edges can be mapped. Own connection, background thread, polls 20 times a second."""

    LOOKAHEAD = 0.5   # s
    TRACE = 6.0       # s of path kept for the fall log

    @staticmethod
    def safe_field_installed() -> bool:
        """True when a Longshot mod in <game>/mods carries the flattened Hyrule Field terrain (the Safe Field, any
        folder name). Without it Lake Hylia's real ground is back and nothing is under any floor."""
        try:
            spec = importlib.util.spec_from_file_location("ootr_paths", HERE / "ootr_paths.py")
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            mods = mod.game() / "mods"
        except (SystemExit, OSError):
            return True  # game folder unknown: assume the usual setup (the safe field is how the bridge is played)
        return any(mods.glob("*/romfs/TerrainArc/HyruleField_02.tscb"))

    def __init__(self, radius: float, floor: float, centre=None, enabled: bool = True):
        import collections
        import threading
        self.radius, self.floor = radius, floor
        self.fixed_centre = centre is not None
        self.centre = centre
        self.dest = None
        self.last = 0.0
        self.pending = None  # a teleport sent, waiting for the landing and for Link to walk again
        self.snapper = None  # instant move: snapper(control, (x, y, z)) -> bool; none found yet (link_teleport.py)
        self.trace = collections.deque()
        self.prev_event = False
        # Save under the floor (user, 2026-11-29: saved at Lake Hylia with the safe field off, then loaded with it on:
        # "link is in a loop of falling off the map"). In the remake Lake Hylia is part of the HyruleField map, its
        # ground (~135 m) lies under the flat floor (150.4 m), and the game's void-out puts Link back on the saved spot
        # every time. The reader only says so (once per load); tools/fix_save_pos.py moves the save onto the floor.
        self.rescue_wanted = False
        if enabled:
            threading.Thread(target=self._run, daemon=True).start()

    def _dump_trace(self, why: str):
        end = self.trace[-1][0]
        pts = " ".join(f"{t - end:+.1f}s({x:.1f},{y:.1f},{z:.1f}{'E' if e else ''})"
                       for t, x, y, z, e in list(self.trace)[::2])
        log(f"treadmill: {why}; path (E = event): {pts}")

    def _run(self):
        c = None
        loaded_at = None
        while True:
            try:
                if c is None:
                    spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
                    mod = importlib.util.module_from_spec(spec)
                    spec.loader.exec_module(mod)
                    c = mod.Control()
                g = (c.call("status").get("game") or {})
                now = time.perf_counter()
                m = str(g.get("map") or "")
                pos = g.get("pos")
                if not m.startswith("HyruleField") or not pos or g.get("loading"):
                    loaded_at = None
                    self.trace.clear()
                    self.rescue_wanted = False
                    time.sleep(0.25)
                    continue
                x, y, z = (float(v) for v in pos)
                ev = bool(g.get("event"))
                # the trace, and a log entry for every fall / event / jump in position
                fresh = not self.trace  # first sample since the field loaded
                jump = bool(self.trace) and math.dist(self.trace[-1][1:4], (x, y, z)) > 10.0
                self.trace.append((now, x, y, z, ev))
                while self.trace and now - self.trace[0][0] > self.TRACE:
                    self.trace.popleft()
                if (ev and not self.prev_event) or jump:
                    self._dump_trace(f"{'event started' if ev else 'Link moved'} at ({x:.1f}, {y:.1f}, {z:.1f}), "
                                     f"life {g.get('life')}" + (" (position jump)" if jump else ""))
                self.prev_event = ev
                # the game put Link under the floor (a save or restart point from outside the safe field)
                under = y < self.floor - 0.3
                # No teleport here: sent while Link was falling, Longshot's scene change hung on a black screen
                # (2026-11-29 03:28). The fix is the save itself: tools/fix_save_pos.py, with the game closed.
                if under and (fresh or jump) and not self.rescue_wanted:
                    if self.safe_field_installed():
                        self.rescue_wanted = True  # warned for this load
                        log(f"treadmill: the game put Link at ({x:.1f}, {y:.1f}, {z:.1f}), "
                            f"{self.floor - y:.1f} m under the safe field's floor: this save is from outside the safe "
                            f"field (e.g. Lake Hylia). Close OoT and run: python -I tools/fix_save_pos.py --all")
                if ev:
                    time.sleep(0.1)
                    continue
                # centre = where Link lands in the field (the teleport puts him back there)
                if loaded_at is None:
                    loaded_at = now
                if self.fixed_centre and now - loaded_at < 0.2:
                    log(f"treadmill: Link is at ({x:.1f}, {z:.1f}) in the field; circle centre "
                        f"({self.centre[0]:.1f}, {self.centre[1]:.1f}), radius {self.radius:.0f} m")
                if not self.fixed_centre and (self.centre is None or now - loaded_at < 1.5):
                    if self.centre is None or math.dist(self.centre, (x, z)) > 1.0:
                        self.centre = (x, z)
                        log(f"treadmill: centre set to Link's landing spot ({x:.1f}, {z:.1f}), "
                            f"radius {self.radius:.0f} m")
                vx = vz = 0.0
                old = [q for q in self.trace if now - q[0] >= 0.3]
                if old:
                    t0, x0, _, z0, _ = old[-1]
                    if now - t0 > 1e-3:
                        vx, vz = (x - x0) / (now - t0), (z - z0) / (now - t0)
                # after a teleport: wait for the landing, then for Link to walk on his own, before another one
                # (2026-11-23: the arrival hung on a black screen and the old loop kept asking to teleport)
                p = self.pending
                if p is not None:
                    if p["landed"] is None:
                        if math.dist(p["from"], (x, y, z)) > 10.0 or now - p["sent"] > 20.0:
                            p["landed"], p["landed_at"] = (x, y, z), now
                            off = math.dist(self.centre, (x, z))
                            log(f"treadmill: Link landed at ({x:.1f}, {y:.1f}, {z:.1f}), {off:.0f} m from the centre")
                            if off > self.radius * 0.5:
                                self.centre = (x, z)
                                log(f"treadmill: that is not where the circle is; circle moved to the landing spot")
                    elif math.dist(p["landed"], (x, y, z)) > 3.0:
                        log(f"treadmill: Link is walking again ({now - p['landed_at']:.1f} s after landing)")
                        self.pending = None
                    elif now - p["landed_at"] > 30.0 and not p.get("warned"):
                        p["warned"] = True
                        log("treadmill: Link hasn't moved for 30 s since landing (stuck arrival / black screen?); "
                            "no more teleports until he moves")
                    time.sleep(0.1)
                    continue
                # Only when Link walks off the map (user, 2026-11-23): he has left the floor and is dropping. No
                # scene-change teleport, ever: its load screen and walk-in make Link play animations that break the
                # passthrough. The fix is an instant move of his position (self.snapper); until that exists the
                # treadmill only records where the floor ends.
                off_map = y < self.floor - 0.3
                if off_map and now - self.last > 2.0:
                    self.last = now
                    if self.snapper is None:
                        log(f"treadmill: Link walked off the map at ({x:.1f}, {y:.1f}, {z:.1f}), "
                            f"{math.dist(self.centre, (x, z)):.0f} m from the centre; no instant teleport yet")
                    else:
                        ok = self.snapper(c, (self.centre[0], self.floor + 0.1, self.centre[1]))
                        log(f"treadmill: Link walked off the map at ({x:.1f}, {y:.1f}, {z:.1f}): instant move to "
                            f"the centre {'done' if ok else 'FAILED'}")
                        if ok:
                            self.pending = {"sent": now, "from": (x, y, z), "landed": None}
                time.sleep(0.05)
            except (OSError, ValueError, KeyError, EOFError) as e:
                log(f"treadmill: {e.__class__.__name__}: {e}; retrying")
                c = None
                time.sleep(2.0)


class AttackWatch:
    """OoT Link's sword attacks and shield, read from guest memory through its own control-bridge connection.

    Found 2026-11-23 from a scripted recording (tools/oot_state_probe.py, work/oot_state/session1.npz, Longshot
    v3.0.0). Offsets are from the player block: the copy of Link's position that is followed by his facing vector
    (cos f, 0, sin f) at +0x0C.
      +0x5C   u8  input/state bits: 0x02 B held (also while charging a spin), 0x04 shield up (R), 0x80 A pressed
      +0x5D   u8  swing animation: 0x10 slash, 0x20 the other slash (seen while Z-targeting), 0x08 jump attack,
                  0 during a spin attack
      +0x3190 u8  1 while the sword's hitbox is live, else 0
      +0x33E0 u8  sword collider state: 1 idle, 3/4 live (only used to recognise the block)
    An attack is reported once, when it starts: slash/jump on the rising edge of their +0x5D bit, spin when the
    hitbox goes live with no swing animation. OoT has no stab, so guest_action::kStab never comes from here."""

    SEARCH_CENTRE = 0x1007400000
    SEARCH_SPAN = 16  # MiB on each side, nearest first
    FLAGS, ANIM, HIT, COLL = 0x5C, 0x5D, 0x3190, 0x33E0
    ANIM_SLASH, ANIM_JUMP = 0x30, 0x08
    BTN_GUARD, BTN_B = 0x04, 0x02
    NAMES = ("", "slash", "stab", "spin attack", "jump attack")

    def __init__(self):
        import threading
        self.game = None   # latest game dict from the event loop (pos, facing, loading, age)
        self.block = None
        self.valid = False
        self.action = 0
        self.seq = 0
        self.hit_seq = 0   # +1 each time the sword's hitbox goes live (GuestState::hitSeq)
        self.flags = 0
        self.bad_since = 0.0
        threading.Thread(target=self._run, daemon=True).start()

    @staticmethod
    def _read(c, addr, size):
        r = c.call("mem_read", addr=addr, size=size, format="hex")
        if not r.get("ok"):
            raise OSError(r.get("message"))
        return bytes.fromhex(r["data"])

    @staticmethod
    def _matches(b, pos, facing_deg, tol):
        f = math.radians(facing_deg)
        want = (math.cos(f), 0.0, math.sin(f))
        p = struct.unpack_from("<3f", b, 0)
        v = struct.unpack_from("<3f", b, 0x0C)
        return all(abs(p[i] - pos[i]) < tol for i in range(3)) and all(abs(v[i] - want[i]) < 0.1 for i in range(3))

    def _find(self, c, pos, facing_deg):
        import base64
        import numpy as np
        mib = 1 << 20
        f = math.radians(facing_deg)
        want = (math.cos(f), math.sin(f))
        offsets = [0]
        for k in range(1, self.SEARCH_SPAN + 1):
            offsets += [k, -k]
        for k in offsets:
            base = self.SEARCH_CENTRE + k * mib
            r = c.call("mem_read", addr=base, size=mib, format="base64")
            if not r.get("ok"):
                continue
            a = np.frombuffer(base64.b64decode(r["data"]), dtype="<f4")
            with np.errstate(all="ignore"):
                m = (np.abs(a[:-6] - pos[0]) < 0.02) & (np.abs(a[1:-5] - pos[1]) < 0.02) & (np.abs(a[2:-4] - pos[2]) < 0.02)
                m &= (np.abs(a[3:-3] - want[0]) < 0.02) & (np.abs(a[4:-2]) < 0.02) & (np.abs(a[5:-1] - want[1]) < 0.02)
            for i in np.nonzero(m)[0]:
                addr = base + int(i) * 4
                try:
                    hit = self._read(c, addr + self.HIT, 1)[0]
                    coll = self._read(c, addr + self.COLL, 1)[0]
                except OSError:
                    continue
                # collider state: 1 idle, 3/4 live, 6 seen 2026-11-26 (sword away, standing), 10 after a child ->
                # adult switch (2026-11-28: 1..8 rejected the real block for good, "when switching between young and
                # adult link, attack tracking breaks"); the other position copies read 0
                if hit in (0, 1) and 1 <= coll <= 31:
                    return addr
        return None

    def _run(self):
        c = None
        next_search = 0.0
        prev_anim, prev_hit = 0, 0
        while True:
            try:
                if c is None:
                    spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
                    mod = importlib.util.module_from_spec(spec)
                    spec.loader.exec_module(mod)
                    c = mod.Control()
                game = self.game
                # both ages (2026-11-28: adult only before, so child Link's swings had no OoT timing and his shield
                # no R flag - "child link attacks arent matching skyrims", "cannot raise shield"); the block is
                # looked for again after an age switch (its old copy stops checking out)
                if not game or game.get("loading") or not game.get("pos") or game.get("age") not in ("adult", "child"):
                    self.valid = False
                    time.sleep(0.1)
                    continue
                if game.get("age") != getattr(self, "_age", None):
                    self._age = game.get("age")
                    self.block = None
                if self.block is None:
                    if time.perf_counter() < next_search:
                        time.sleep(0.2)
                        continue
                    t = time.perf_counter()
                    self.block = None
                    last = getattr(self, "_last_block", None)
                    if last:  # the block usually stays put across loads and age switches: that one first
                        try:
                            if self._matches(self._read(c, last, 0x60), game["pos"], float(game.get("facing", 0.0)), 0.05)                                     and self._read(c, last + self.HIT, 1)[0] in (0, 1):
                                self.block = last
                        except OSError:
                            pass
                    if self.block is None:
                        self.block = self._find(c, game["pos"], float(game.get("facing", 0.0)))
                    if self.block:
                        self._last_block = self.block
                    log(f"attack watch: {game.get('age')} player block "
                        f"{'found at guest %#x' % self.block if self.block else 'not found'} ({time.perf_counter() - t:.1f} s)")
                    if self.block is None:  # 1 s, not 5: right after an age switch the first tries fall in the load
                        next_search = time.perf_counter() + 1.0  # (2026-11-28: tracking came back ~12 s after a switch)
                        continue
                    prev_anim, prev_hit = 0, 0
                b = self._read(c, self.block, 0x60)
                hit = self._read(c, self.block + self.HIT, 1)[0]
                game = self.game or game
                if not self._matches(b, game["pos"], float(game.get("facing", 0.0)), 0.5) or hit not in (0, 1):
                    self.bad_since = self.bad_since or time.perf_counter()
                    if time.perf_counter() - self.bad_since > 1.0:  # gone (area change, slot reused)
                        log(f"attack watch: player block at {self.block:#x} no longer checks out; searching again")
                        self.block = None
                        self.valid = False
                        self.bad_since = 0.0
                    time.sleep(0.02)
                    continue
                self.bad_since = 0.0
                btn, anim = b[self.FLAGS], b[self.ANIM]
                # the hitbox flag is the sword's only with a swing animation, or within 1 s of the sword button (a spin:
                # held and let go, or pressed for a quick one); child Link's slingshot / boomerang raise it too, which
                # read as a spin attack on every RT press (2026-11-29: "when child link uses his gear button he
                # automatically swings his sword whenever rt is pushed or held" - the host drew his sword and hit)
                if btn & self.BTN_B:
                    self._b_last = time.perf_counter()
                b_recent = time.perf_counter() - getattr(self, "_b_last", 0.0) < 1.0
                if (hit and not prev_hit and not (anim & (self.ANIM_SLASH | self.ANIM_JUMP)) and not b_recent
                        and game.get("age") == "child"):  # (adult: the hammer lands on this hitbox)
                    if not getattr(self, "_tool_hit_logged", False):
                        self._tool_hit_logged = True
                        log("attack watch: a hitbox went live with no swing and no sword button: a tool's, not the sword")
                    hit = 0  # every frame it stays up (prev_hit stays 0, so it never counts)
                kind = 0
                if (anim & self.ANIM_JUMP) and not (prev_anim & self.ANIM_JUMP):
                    kind = 4  # guest_action::kJump
                elif (anim & self.ANIM_SLASH) and not (prev_anim & self.ANIM_SLASH):
                    kind = 1  # guest_action::kSlash
                elif hit and not prev_hit and anim == 0:
                    kind = 3  # guest_action::kSpin
                # child Link: a slash / jump without the sword button is his item's swing (slingshot, boomerang raise the
                # same bit; 2026-11-29: "he draws the sword and swings it when RT is held") - not an attack
                if kind in (1, 4) and game.get("age") == "child" and not b_recent:
                    if not getattr(self, "_tool_swing_logged", False):
                        self._tool_swing_logged = True
                        log("attack watch: a swing with no sword button as child Link: his item's, not an attack")
                    kind = 0
                if kind:
                    self.action = kind
                    self.seq = (self.seq + 1) & 0xFF
                    log(f"attack watch: OoT {self.NAMES[kind]} (seq {self.seq})")
                if hit and not prev_hit:
                    self.hit_seq = (self.hit_seq + 1) & 0xFF
                    log(f"attack watch: sword hitbox live ({self.NAMES[self.action]}, hit {self.hit_seq})")
                # guest_action_flags::kGuard, and kSwordLive while OoT's sword hitbox is live (hosts time hits to it)
                self.flags = (1 if btn & self.BTN_GUARD else 0) | (8 if hit else 0)
                # kCharge/kCharging (2026-11-29, the host's Great Spin perk): how long B has been held, quarter
                # seconds (max 7), counting while held and kept after release until the next press, so the spin that
                # starts on the release carries its charge time
                now = time.perf_counter()
                held = bool(btn & self.BTN_B)
                if held and not getattr(self, "_b_held", False):
                    self._b_since = now
                if held:
                    self._charge = now - self._b_since
                elif getattr(self, "_b_held", False):
                    log(f"attack watch: B held {self._charge:.2f} s")
                self._b_held = held
                self.flags |= (min(7, int(getattr(self, "_charge", 0.0) / 0.25)) << 4) | (0x80 if held else 0)
                prev_anim, prev_hit = anim, hit
                self.valid = True
                self.beat = time.perf_counter()
                time.sleep(0.008)
            except Exception as e:  # incl. EOFError when OoT restarts (it killed this thread, data froze; 2026-11-24)
                log(f"attack watch: {e.__class__.__name__}: {e}; retrying")
                self.valid = False
                self.block = None
                c = None
                time.sleep(1.0)


# ---- OoT item menu (bridge/protocol/include/ootbridge/items.h, docs/ITEMS.md) ---------------------------------------
ITEMS_SHM_NAME = "Local\\OoTBridge_Items_v1"
ITEMS_MAGIC, ITEMS_VERSION, MAX_ITEM_SLOTS = 0x4D455449, 1, 32  # song lock fields appended (items.h)


class ItemSlotC(ctypes.Structure):
    _fields_ = [("value", ctypes.c_char * 24), ("icon", ctypes.c_char * 40), ("name", ctypes.c_char * 40),
                ("count", ctypes.c_int32), ("owned", ctypes.c_uint8), ("usable", ctypes.c_uint8),
                ("ageBlocked", ctypes.c_uint8), ("capacity", ctypes.c_uint8)]


class ItemsBlockC(ctypes.Structure):
    _fields_ = [("magic", ctypes.c_uint32), ("version", ctypes.c_uint32), ("seq", ctypes.c_uint32),
                ("slotCount", ctypes.c_uint32), ("tick", ctypes.c_uint64), ("rtValue", ctypes.c_char * 24),
                ("adult", ctypes.c_uint8), ("columns", ctypes.c_uint8), ("valid", ctypes.c_uint8),
                ("songsLo", ctypes.c_uint8), ("songsHi", ctypes.c_uint8), ("songsValid", ctypes.c_uint8),
                ("boots", ctypes.c_uint8), ("bootsValid", ctypes.c_uint8), ("slots", ItemSlotC * MAX_ITEM_SLOTS),
                ("requestSeq", ctypes.c_uint32), ("requestValue", ctypes.c_char * 24), ("ackSeq", ctypes.c_uint32),
                ("ackResult", ctypes.c_int32), ("reserved", ctypes.c_uint32),
                ("songLock", ctypes.c_uint8), ("ootSongSeq", ctypes.c_uint8), ("ootSong", ctypes.c_uint8),
                ("songLockValid", ctypes.c_uint8), ("unlimited", ctypes.c_uint8), ("shortcutsValid", ctypes.c_uint8),
                ("equipBoot", ctypes.c_uint8), ("ocarina", ctypes.c_uint8), ("shortcut1", ctypes.c_char * 24),
                ("shortcut2", ctypes.c_char * 24),
                # appended 2026-11-29: Link's tunic (items.h)
                ("tunicsValid", ctypes.c_uint8), ("tunic", ctypes.c_uint8), ("tunicsOwned", ctypes.c_uint8),
                ("tunicPad", ctypes.c_uint8 * 5),
                # appended 2026-12-01: d-pad up's head armor, the remake's mask system (items.h)
                ("headValid", ctypes.c_uint8), ("headArmor", ctypes.c_uint8), ("headActive", ctypes.c_uint8),
                ("headPad", ctypes.c_uint8), ("masksOwned", ctypes.c_uint16), ("headPad2", ctypes.c_uint8 * 2)]


assert ctypes.sizeof(ItemSlotC) == 112 and ctypes.sizeof(ItemsBlockC) == 3752 and ItemsBlockC.requestSeq.offset == 3640
assert ItemsBlockC.songLock.offset == 3680 and ItemsBlockC.shortcut1.offset == 3688
assert ItemsBlockC.tunicsValid.offset == 3736 and ItemsBlockC.headValid.offset == 3744
# the remake's masks, items.h kMaskKinds order (Armor_Child_Mask_<kind>; Amiibo0 its Link mask, Amiibo1 Zelda's)
MASK_KINDS = ("Keaton", "Skull", "Spooky", "Bunny", "Goron", "Zora", "Gerudo", "Truth", "Amiibo0", "Amiibo1")


def map_items_block(name: str = ITEMS_SHM_NAME) -> ItemsBlockC:
    size = ctypes.sizeof(ItemsBlockC)
    h = k32.CreateFileMappingW(INVALID_HANDLE_VALUE, open_to_user_sa(), 0x04, 0, size, name)
    if not h:
        raise OSError(f"CreateFileMappingW failed: {ctypes.get_last_error()}")
    view = k32.MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, size)
    if not view:
        raise OSError(f"MapViewOfFile failed: {ctypes.get_last_error()}")
    map_items_block._keep = h
    blk = ItemsBlockC.from_address(view)
    blk.version = ITEMS_VERSION
    blk.magic = ITEMS_MAGIC
    return blk


class ItemWatch:
    """Link's OoT items for the host's OoT-style item menu (user, 2026-11-25: switch OoT items from Skyrim, "as fast
    and as easily as i can in OOT"). Reads the remake's GameData tables (docs/ITEMS.md: one table of records per flag
    type, in GameDataList order, found by their type tags) through its own pipe connection, ~4 times a second, and
    publishes the grid of tools/item_menu_catalog.json to Local\\OoTBridge_Items_v1. A host request ("put X on RT")
    is checked (X in the grid, owned, usable at Link's age, the target really is the RT item Enum with 55 choices)
    and written to that one Enum (value + copy), then read back. Needs HOS_CONTROL_MEM=rw for the write.
    While the host follows, OoT's arrow count is put back after each shot: Link's arrows in Skyrim are Skyrim's (the
    host fires a Skyrim bow for OoT's, src/item_tools.inl), so OoT's quiver shouldn't run dry meanwhile."""

    TAG_BOOL, TAG_INT, TAG_ENUM = 0x84C40658, 0x84C40718, 0x84C40898
    # String64 records (264 bytes: tag, ..., default string at +0x24, value at +0x74, copy at +0xC4; 64 chars each),
    # found 2026-11-27 by their count (54 = GameDataList's String64 list) - for PlayerStatus.EquipBoot
    TAG_S64, S64_SIZE, S64_VALUE = 0x84C40C58, 264, 0x74
    SEARCH = (0x108B000000, 0x108C800000)

    BOW_VALUES = ("Bow", "FireArrow", "IceArrow", "LightArrow")
    TUNICS = ("Normal", "Goron", "Zora")  # Armor_Adult_<name>; the block's tunic index (0 Kokiri, 1 Goron, 2 Zora)

    def __init__(self, host_blk=None):
        import threading
        self.blk = map_items_block()
        self.blk.valid = 0
        self.bases = None
        self.host_blk = host_blk
        self.host_tick, self.host_seen = 0, 0.0
        self.arrows_prev = None
        self.arrow_write_failed = False
        threading.Thread(target=self._run, daemon=True).start()

    def _setup(self):
        def load(mod):
            spec = importlib.util.spec_from_file_location(mod, HERE / f"{mod}.py")
            m = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(m)
            return m
        mm3 = load("oot_enum_find").mm3
        doc = load("gamedata_names").load_list()
        idx = {}
        for typ in ("Bool", "Int", "Enum"):
            idx[typ] = {int(e["Hash"]) & 0xFFFFFFFF: i for i, e in enumerate(doc["Data"][typ])}
        self.counts = {typ: len(doc["Data"][typ]) for typ in ("Bool", "Int", "Enum")}
        enums = doc["Data"]["Enum"]
        cat = json.loads((HERE / "item_menu_catalog.json").read_text())
        self.columns = int(cat["columns"])
        self.rt_index = idx["Enum"][int(cat["rt_enum"])]
        self.rt_values = {str(v): mm3(str(v).encode()) for v in enums[self.rt_index]["RawValues"]}
        self.value_of_hash = {h: v for v, h in self.rt_values.items()}
        self.bottle_icons = cat["bottle_icons"]
        self.arrow_i = idx["Int"].get(mm3(b"PouchData.Item_Arrow_Normal.StockNum"))
        # host "add <stock> <delta>" requests (the Skyrim-side Business Scrub shop refills OoT's counts, 2026-11-26):
        # stock -> (Int StockNum index, [(Bool bag flag index, capacity)], capacity with no flag known)
        def bag(names_caps):
            return [(idx["Bool"][mm3(n.encode())], cap) for n, cap in names_caps if mm3(n.encode()) in idx["Bool"]]
        self.stocks = {
            "Bomb": ("PouchData.Item_Bomb.StockNum",
                     bag([("IsGet.Item_BombBag_Small", 20), ("IsGet.Item_BombBag_Medium", 30), ("IsGet.Item_BombBag_Large", 40)]), 0),
            "Arrow": ("PouchData.Item_Arrow_Normal.StockNum",
                      bag([("IsGet.Item_Quiver_Small", 30), ("IsGet.Item_Quiver_Medium", 40), ("IsGet.Item_Quiver_Large", 50)]), 0),
            "DekuSeed": ("PouchData.Item_DekuSeed.StockNum",
                         bag([("IsGet.Item_BulletBag_Small", 30), ("IsGet.Item_BulletBag_Medium", 40), ("IsGet.Item_BulletBag_Large", 50)]), 0),
            "DekuNut": ("PouchData.Item_DekuNut.StockNum",
                        bag([("IsGet.Item_NutBag_Small", 20), ("IsGet.Item_NutBag_Medium", 30), ("IsGet.Item_NutBag_Large", 40)]), 20),
            "DekuStick": ("PouchData.Item_DekuStick.StockNum",
                          bag([("IsGet.Item_StickBag_Small", 10), ("IsGet.Item_StickBag_Medium", 20), ("IsGet.Item_StickBag_Large", 30)]), 10),
            "Bombchu": ("PouchData.Item_Bombchu.StockNum", [], 50),
            "ScrubBusinessSeed": ("PouchData.Item_ScrubBusinessSeed.StockNum", [], 99),
        }
        self.stocks = {k: (idx["Int"].get(mm3(n.encode())), bags, cap) for k, (n, bags, cap) in self.stocks.items()}

        def bools(names, hashes=()):
            return [idx["Bool"][mm3(n.encode())] for n in names if mm3(n.encode()) in idx["Bool"]] + \
                   [idx["Bool"][h] for h in hashes if h in idx["Bool"]]
        cells = []
        for c in cat["cells"]:
            if not c:
                cells.append(None)
                continue
            cell = dict(c)
            cell["own_i"] = bools(c.get("own", []), c.get("own_hash", []))
            cell["count_i"] = idx["Int"].get(mm3(c["count"].encode())) if c.get("count") else None
            if c.get("upgrade"):
                cell["upgrade_own_i"] = bools(c["upgrade"]["own"])
            if c.get("bottle_enum"):
                be = idx["Enum"][int(c["bottle_enum"])]
                cell["bottle_i"] = be
                cell["bottle_vals"] = {mm3(str(v).encode()): str(v) for v in enums[be]["RawValues"]}
            if c["value"] not in self.rt_values and not c.get("skyrim_only"):
                raise ValueError(f"catalogue value {c['value']} is not an RT item enum value")
            cells.append(cell)
        self.cells = cells
        # learned ocarina songs (the Skyrim-side ocarina, 2026-11-27): bit order of the remake's Ocarina_00.msbt
        songs = ["ZeldaLullaby", "EponaSong", "SariaSong", "SunSong", "TimeSong", "StormSong", "ForestMinuet",
                 "FireBolero", "WaterSerenade", "SpiritRequiem", "ShadowNocturne", "LightPrelude"]
        self.song_i = [idx["Bool"].get(mm3(f"IsGet.Item_Melody_{n}".encode())) for n in songs]
        # OoT Link's boots (user, 2026-11-27: D-pad down puts the boots on in the remake, the Skyrim side never knew):
        # IsActiveBoot = the special boots are on, EquipBoot = which ("Armor_Adult_HeavyBoot" / "..._HoverBoot")
        self.boot_active_i = idx["Bool"].get(mm3(b"PlayerStatus.IsActiveBoot"))
        s64 = [int(e["Hash"]) & 0xFFFFFFFF for e in doc["Data"]["String64"]]
        h = mm3(b"PlayerStatus.EquipBoot")
        self.equip_boot_i = s64.index(h) if h in s64 else None
        self.boots_prev = None
        # Link's tunic (user, 2026-11-29: Zora / Goron tunics switched from the host's Equipment tab, "make sure child
        # link is never in a situation where these tunics are equipped"): PlayerStatus.EquipArmor names the worn one
        # (Armor_Adult_Normal = Kokiri, probed live; _Goron, _Zora), IsGet.Armor_Adult_<kind> the owned ones
        h = mm3(b"PlayerStatus.EquipArmor")
        self.equip_armor_i = s64.index(h) if h in s64 else None
        self.armor_get_i = {k: idx["Bool"].get(mm3(f"IsGet.Armor_Adult_{k}".encode())) for k in self.TUNICS[1:]}
        self.tunic_prev, self.tunic_saved = None, None
        # d-pad up's head armor, the remake's mask system (user, 2026-12-01: "port over the mask system from oot ... a
        # menu that lets me unequip the lens of truth so it will be triggered with dpad up"): PlayerStatus.EquipHeadArmor
        # names what d-pad up puts on (Armor_GlassTruth, Armor_Child_Mask_<kind>; "" nothing), IsActiveHeadArmor is set
        # while it is on. The host's "head <kind>" request writes EquipHeadArmor once it is off, as for the boots.
        h = mm3(b"PlayerStatus.EquipHeadArmor")
        self.equip_head_i = s64.index(h) if h in s64 else None
        self.head_active_i = idx["Bool"].get(mm3(b"PlayerStatus.IsActiveHeadArmor"))
        self.mask_get_i = [idx["Bool"].get(mm3(f"IsGet.Armor_Child_Mask_{k}".encode())) for k in MASK_KINDS]
        self.lens_get_i = idx["Bool"].get(mm3(b"IsGet.Armor_GlassTruth"))
        self.head_pending, self.head_prev, self.head_child_mask = None, None, None
        # the song lock (tools/make_song_lock.py, Longshot mod "OoTBridge Song Lock"): while the host follows, this
        # Bool is held on so OoT's songs only play (no warp, no Sun's Song...) and Farore's Wind is refused; OoT then
        # writes the song it heard to the Int (song + 1), which is passed to the host and zeroed
        lock = load("make_song_lock")
        self.lock_i = idx["Bool"].get(mm3(lock.LOCK_FLAG.encode()))
        self.song_int_i = idx["Int"].get(mm3(lock.SONG_INT.encode()))
        self.song_names = lock.MELODIES
        self.lock_on, self.lock_write_failed = None, False
        # unlimited resources while following (user, 2026-11-28: "link had unlimited resources while in the safe field,
        # so there is never the issue in skyrim where link cant do something because he doesnt have the actual resource
        # in OOT"): owned ammo at bag capacity, OoT's magic (PlayerStatus.MP, remake units: x10) and life at their maxima
        self.status_i = {k: idx["Int"].get(mm3(f"PlayerStatus.{k}".encode())) for k in ("MP", "MPMax", "Life", "MaxLife")}
        self.unl_cells = {"Bomb": "Bomb", "Arrow": "Bow", "DekuSeed": "SlingShot", "DekuNut": "DekuNut",
                          "DekuStick": "DekuStick", "Bombchu": "Bombchu"}
        self.unl_on, self.unl_logged, self.unl_failed = None, set(), False
        # the ledger (user, 2026-11-28: "unlimited refills should be on the oot side NOT the skyrim side"): while OoT is
        # kept full, Link's real counts of these live here; OoT using one takes it off, the host's adds (drops, the
        # scrub shop) put them on, and the grid shows them, so the Skyrim side still runs out. Arrows aren't in it
        # (Skyrim's bow shoots Skyrim's arrows); magic and life are Skyrim's magicka and health on that side.
        self.ledger_cells = {"Bomb": "Bomb", "Bombchu": "Bombchu", "DekuSeed": "SlingShot", "DekuNut": "DekuNut",
                             "DekuStick": "DekuStick"}
        self.ledger, self.ledger_seen, self.ledger_start = None, {}, 0.0
        # OoT's two item shortcut slots (Enum #65, #125; not d-pad buttons - the remake's d-pad: left the ocarina,
        # right Navi (romfs UI/CtrlGuideSetTable), down the boots) and the boots d-pad down puts on, for the host's HUD
        self.shortcut_i = [idx["Enum"].get(h) for h in (2684524599, 1810784301)]
        self.shortcut_vals = [{mm3(str(v).encode()): str(v) for v in enums[i]["RawValues"]} if i is not None else {}
                              for i in self.shortcut_i]
        self.shortcut_prev = None
        # OoT's full-screen UI (Enum #126: None, ItemMenu, ..., Ocarina, ...): "Ocarina" while d-pad left has the ocarina
        # out (probed 2026-11-28: Left -> "Ocarina" within 0.3 s, B -> "None")
        self.ui_i = idx["Enum"].get(1468875233)
        self.ui_vals = {mm3(str(v).encode()): str(v) for v in enums[self.ui_i]["RawValues"]} if self.ui_i is not None else {}
        self.ocarina_out = False
        # the Lens of Truth (d-pad up; user, 2026-11-29: "getting the lens of truth working in game"): on while this Bool
        # is set; the host reveals invisible actors and secret vampires / werewolves meanwhile (src/lens_truth.inl)
        self.lens_i = idx["Bool"].get(mm3(b"PlayerStatus.IsActiveGlassTruth"))
        self.lens_on = False
        # which ocarina Link has (d-pad left; out of the item grid since 2026-11-28)
        self.ocarina_i = [idx["Bool"].get(mm3(f"IsGet.Item_Ocarina_{k}".encode())) for k in ("Fairy", "Time")]
        # Link's sword and shield and the other age's (user, 2026-11-28: child Link couldn't draw his sword or shield;
        # probed live: child with EquipWeapon Weapon_Sword_Master / EquipShield Weapon_Shield_Mirror, the Kokiri Sword
        # and Deku Shield left in AnotherEraEquip* - Longshot's age toggle loads the other age without OoT's Door of
        # Time swap). _era_fix swaps them as OoT does.
        self.era_i = {}
        for k in ("EquipWeapon", "EquipShield", "AnotherEraEquipWeapon", "AnotherEraEquipShield"):
            hk = mm3(f"PlayerStatus.{k}".encode())
            self.era_i[k] = s64.index(hk) if hk in s64 else None
        self.era_request, self.era_done, self.era_hold_until = None, False, 0.0
        # owned swords (IsGet.<name>), for the host's "equip <sword>" requests (Biggoron Sword with a Skyrim two-hander)
        self.sword_get_i = {n: idx["Bool"].get(mm3(f"IsGet.{n}".encode()))
                            for n in ("Weapon_Sword_Kokiri", "Weapon_Sword_Master", "Weapon_Sword_Biggoron")}
        # OoT's pause request counter (2026-11-29: an RT item written here showed in OoT only after its pause menu was
        # opened and closed - OoT's menu changes Link's live item and then saves it to this record; the pause takes the
        # record back. Tested live: Sequence_GamePauseRequestCount 0 -> 1 -> 0 alone put the written item on OoT's RB)
        self.pause_req_i = idx["Int"].get(mm3(b"Sequence_GamePauseRequestCount"))
        self.is_pause_i = idx["Bool"].get(mm3(b"Sequence_IsPause"))
        # no pause pulse near an age switch (2026-11-29: the child switch hung on a black screen 9 s after a pulse; the
        # 23:33 one had none, so not proven - kept apart anyway); one asked for meanwhile waits for the window's end
        self.last_pulse, self.no_pulse_until, self.pulse_pending = 0.0, 0.0, None
        self.pause_seen = None
        log(f"item watch: {sum(1 for c in cells if c)} menu items, RT item = Enum #{self.rt_index}, "
            f"{sum(1 for i in self.song_i if i is not None)}/12 song flags, song lock flags "
            f"{'found' if self.lock_i is not None and self.song_int_i is not None else 'MISSING'}")

    def _locate(self, c):
        """Find the Bool / Int tables (first tagged record) and every Enum record's tag, by scanning for the tags."""
        import base64
        import numpy as np
        lo, hi = self.SEARCH
        first = {}
        enum_tags = []
        for a in range(lo, hi, 0x100000):
            r = c.call("mem_read", addr=a, size=0x100000, format="base64")
            if not r.get("ok"):
                continue
            q = np.frombuffer(base64.b64decode(r["data"]), "<u8")
            for tag in (self.TAG_BOOL, self.TAG_INT, self.TAG_S64):
                if tag not in first:
                    hit = np.nonzero(q == tag)[0]
                    if len(hit):
                        first[tag] = a + 8 * int(hit[0])
            enum_tags += [a + 8 * int(i) for i in np.nonzero(q == self.TAG_ENUM)[0]]
        if self.TAG_BOOL not in first or self.TAG_INT not in first or len(enum_tags) != self.counts["Enum"]:
            raise OSError(f"GameData tables not found (bool {self.TAG_BOOL in first}, int {self.TAG_INT in first}, "
                          f"enum tags {len(enum_tags)}/{self.counts['Enum']})")
        self.bases = {"Bool": first[self.TAG_BOOL], "Int": first[self.TAG_INT], "Enum": enum_tags,
                      "String64": first.get(self.TAG_S64)}
        log(f"item watch: tables at Bool {first[self.TAG_BOOL]:#x}, Int {first[self.TAG_INT]:#x}, "
            f"Enum tags {enum_tags[0]:#x}..{enum_tags[-1]:#x}; RT item tag {enum_tags[self.rt_index]:#x}")

    def _read(self, c, addr, size):
        import base64
        r = c.call("mem_read", addr=addr, size=size, format="base64")
        if not r.get("ok"):
            raise OSError(f"mem_read {addr:#x}: {r.get('message')}")
        return base64.b64decode(r["data"])

    def _snapshot(self, c):
        b = self.bases
        ints = self._read(c, b["Int"], self.counts["Int"] * 40)
        bools = self._read(c, b["Bool"], self.counts["Bool"] * 24)
        if struct.unpack_from("<Q", ints, 0)[0] != self.TAG_INT or struct.unpack_from("<Q", bools, 0)[0] != self.TAG_BOOL:
            raise OSError("GameData tables moved")
        e0, e1 = b["Enum"][0], b["Enum"][-1]
        enums = self._read(c, e0, e1 - e0 + 0x40)

        def ival(i):
            return struct.unpack_from("<i", ints, i * 40 + 0x1C)[0]

        def bval(i):
            return bools[i * 24 + 0x16] != 0

        def eval_(i):
            off = b["Enum"][i] - e0
            if struct.unpack_from("<Q", enums, off)[0] != self.TAG_ENUM:
                raise OSError("Enum table moved")
            return struct.unpack_from("<I", enums, off + 0x1C)[0]
        return ival, bval, eval_

    def _following(self) -> bool:
        """The host is alive (its tick moved in the last 0.5 s) and reports follow mode (as BackWatch)."""
        if self.host_blk is None:
            return False
        h = read_host(self.host_blk)
        if h is None or not h.tick:
            return False
        now = time.perf_counter()
        if h.tick != self.host_tick:
            self.host_tick, self.host_seen = h.tick, now
        return now - self.host_seen < 0.5 and bool(h.hostFlags & HOST_FOLLOWING)

    def _keep_arrows(self, c, ival):
        """While following: a drop of OoT's arrow count (a shot) is written back (Int record value + copy, tag checked,
        read back). Not following: just tracked, so nothing spent in OoT alone is ever restored."""
        if self.arrow_i is None:
            return
        n = ival(self.arrow_i)
        prev, self.arrows_prev = self.arrows_prev, n
        if prev is None or not (0 < prev - n <= 5) or not self._following():
            return
        rec = self.bases["Int"] + self.arrow_i * 40
        head = self._read(c, rec, 0x24)
        if struct.unpack_from("<Q", head, 0)[0] != self.TAG_INT or struct.unpack_from("<i", head, 0x1C)[0] != n:
            log("item watch: arrow count record failed its check; not written")
            return
        data = struct.pack("<i", prev).hex()
        w1 = c.call("mem_write", addr=rec + 0x1C, hex=data)
        w2 = c.call("mem_write", addr=rec + 0x20, hex=data)
        back = struct.unpack("<ii", self._read(c, rec + 0x1C, 8))
        if w1.get("ok") and w2.get("ok") and back == (prev, prev):
            self.arrows_prev = prev
            log(f"item watch: OoT arrow count {n} -> {prev} (shot while following; Skyrim's arrows are used)")
        elif not self.arrow_write_failed:
            self.arrow_write_failed = True
            log(f"item watch: couldn't put OoT's arrows back ({w1.get('message') or w2.get('message') or back})")

    def _write_record(self, c, typ: str, i: int, value: int) -> bool:
        """One GameData Bool (byte at +0x16, copy +0x17) or Int (s32 at +0x1C, copy +0x20) := value; the record's
        tag checked first, both copies read back."""
        if typ == "Bool":
            rec, tag, off, fmt = self.bases["Bool"] + i * 24, self.TAG_BOOL, 0x16, "<BB"
            data = struct.pack("<BB", value, value)
        else:
            rec, tag, off, fmt = self.bases["Int"] + i * 40, self.TAG_INT, 0x1C, "<ii"
            data = struct.pack("<i", value)
        if struct.unpack_from("<Q", self._read(c, rec, 8), 0)[0] != tag:
            return False
        if typ == "Bool":
            ok = c.call("mem_write", addr=rec + off, hex=data.hex()).get("ok")
        else:
            ok = c.call("mem_write", addr=rec + off, hex=data.hex()).get("ok") and                 c.call("mem_write", addr=rec + off + 4, hex=data.hex()).get("ok")
        return bool(ok) and struct.unpack(fmt, self._read(c, rec + off, struct.calcsize(fmt))) == (value, value)

    def _song_lock(self, c, ival, bval):
        """Hold the song lock flag on while the host follows (off otherwise; OoT resets it on every scene change, so it
        is put back), and pass on a song OoT played under the lock (host fields ootSong / ootSongSeq)."""
        blk = self.blk
        if self.lock_i is None or self.song_int_i is None:
            blk.songLockValid = 0
            return
        want = self._following()
        on = bval(self.lock_i)
        if on != want:
            if self._write_record(c, "Bool", self.lock_i, 1 if want else 0):
                on = want
            elif not self.lock_write_failed:
                self.lock_write_failed = True
                log("item watch: couldn't write the song lock flag (HOS_CONTROL_MEM=rw in longshot_env.txt?)")
        if want != self.lock_on:
            self.lock_on = want
            log(f"item watch: song lock {'on: OoT songs only play, Skyrim does their effects; Farore refused' if want else 'off: OoT songs work as usual'}"
                f"{'' if on == want else ' (flag not written)'}")
        song = ival(self.song_int_i)
        if song:
            if self._write_record(c, "Int", self.song_int_i, 0):
                if 1 <= song <= len(self.song_names):
                    blk.ootSong = song - 1
                    blk.ootSongSeq = (blk.ootSongSeq + 1) & 0xFF
                    log(f"item watch: OoT played {self.song_names[song - 1]} under the song lock -> host "
                        f"(seq {blk.ootSongSeq})")
                else:
                    log(f"item watch: song lock value {song} out of range; ignored")
            else:
                log("item watch: couldn't zero the song lock's song value; ignored")
        blk.songLock = 1 if on else 0
        blk.songLockValid = 1

    def _host_flags(self) -> int:
        h = read_host(self.host_blk) if self.host_blk is not None else None
        return h.hostFlags if h is not None else 0

    LEDGER_FILE = HERE.parent / "work" / "bridge" / "ledger.json"

    # menu cell value -> its stock ("add" request name), for the cells' bag capacity (ItemSlot.capacity)
    SLOT_STOCK = {"SlingShot": "DekuSeed", "Bow": "Arrow", "Bomb": "Bomb", "DekuNut": "DekuNut",
                  "DekuStick": "DekuStick", "Bombchu": "Bombchu"}

    def _slot_cap(self, value: str, bval) -> int:
        """The bag capacity the host's enemy drops check (oot_drops.inl): 0 = not ammo, no bag, or unknown."""
        stock = self.SLOT_STOCK.get(value)
        stocks = getattr(self, "stocks", None)
        if not stock or not stocks or stock not in stocks:
            return 0
        try:
            return max(0, min(255, self._cap(stock, bval)))
        except Exception:
            return 0

    def _cap(self, stock, bval) -> int:
        i, bags, cap = self.stocks[stock]
        return max([cap] + [bcap for bi, bcap in bags if bval(bi)])

    def _ledger_save(self, open_: bool):
        try:
            self.LEDGER_FILE.parent.mkdir(parents=True, exist_ok=True)
            self.LEDGER_FILE.write_text(json.dumps({"open": open_, "longshot_start": self.ledger_start,
                                                    "counts": self.ledger or {}}))
        except OSError as e:
            log(f"item watch: ledger not saved ({e})")

    def _ledger_open(self, c, ival):
        """Unlimited on: the ledger starts from OoT's real counts - or, when the reader restarted within the same
        Longshot run (OoT is already full then), from the ledger file it left."""
        start = time.time() - float(c.call("status").get("uptime") or 0.0)
        live = {s: ival(self.stocks[s][0]) for s in self.ledger_cells if self.stocks.get(s, (None,))[0] is not None}
        counts, src = dict(live), "OoT's counts"
        try:
            d = json.loads(self.LEDGER_FILE.read_text())
            if d.get("open") and abs(float(d.get("longshot_start", 0)) - start) < 15:
                counts.update({k: int(v) for k, v in d.get("counts", {}).items() if k in counts})
                src = "the ledger file (the reader restarted in this Longshot run)"
        except (OSError, ValueError):
            pass
        self.ledger, self.ledger_seen, self.ledger_start = counts, live, start
        self._ledger_save(True)
        log(f"item watch: ledger opened from {src}: " + ", ".join(f"{k} {v}" for k, v in counts.items()))

    def _ledger_close(self, c, bval):
        """Unlimited off: OoT's counts become Link's real ones again (the ledger written back)."""
        back = []
        for s, n in (self.ledger or {}).items():
            i = self.stocks[s][0]
            n = max(0, min(n, self._cap(s, bval)))
            if self._write_record(c, "Int", i, n):
                back.append(f"{s} {n}")
        log(f"item watch: ledger closed, OoT's counts put back: {', '.join(back) or 'none'}")
        self.ledger = None
        self._ledger_save(False)

    def _ledger_track(self, ival, bval):
        """OoT's count of each ledger stock against what we last saw / wrote: a drop = Link used some (taken off the
        ledger), a rise = he picked some up in OoT (put on)."""
        changed = False
        for s in self.ledger:
            n, seen = ival(self.stocks[s][0]), self.ledger_seen.get(s)
            if seen is not None and n != seen:
                before = self.ledger[s]
                self.ledger[s] = max(0, min(before + (n - seen), self._cap(s, bval)))
                if self.ledger[s] != before:
                    changed = True
                    log(f"item watch: ledger: OoT {'used' if n < seen else 'got'} {abs(n - seen)} {s} -> Link has "
                        f"{self.ledger[s]}")
            self.ledger_seen[s] = n
        if changed:
            self._ledger_save(True)

    def _unlimited(self, c, ival, bval, rows):
        """While the host follows and asks for it (kUnlimited): every owned ammo stock at its bag's capacity, OoT's
        magic and life at their maxima, each written only when below (Int value + copy, tag checked, read back) - in
        OoT only: the grid (the host's side) shows the ledger's real counts. Returns rows with those counts."""
        blk = self.blk
        want = self._following() and bool(self._host_flags() & HOST_UNLIMITED)
        if want != self.unl_on:
            self.unl_on = want
            log(f"item watch: unlimited resources {'on (OoT kept full; Skyrim keeps Link real counts)' if want else 'off'}")
        blk.unlimited = 1 if want else 0
        if not want:
            if self.ledger is not None:  # rows were read while OoT was still full: this once, the ledger's counts
                real = {cell: self.ledger[s] for s, cell in self.ledger_cells.items() if s in self.ledger}
                rows = [r if not r or r[0] not in real else (r[0], r[1], r[2], real[r[0]], *r[4:]) for r in rows]
                self._ledger_close(c, bval)
            return rows
        if self.ledger is None:
            self._ledger_open(c, ival)
        self._ledger_track(ival, bval)
        owned = {r[0]: r[4] for r in rows if r}
        fills = []
        for stock, cell in self.unl_cells.items():
            i, bags, cap = self.stocks.get(stock, (None, [], 0))
            if i is None or not owned.get(cell):
                continue
            cap = max([cap] + [bcap for bi, bcap in bags if bval(bi)])
            if cap > 0 and ival(i) < cap:
                fills.append((stock, i, ival(i), cap))
        st = self.status_i
        for cur, top in (("MP", "MPMax"), ("Life", "MaxLife")):
            if st[cur] is not None and st[top] is not None and 0 < ival(st[top]) and ival(st[cur]) < ival(st[top]):
                fills.append((cur, st[cur], ival(st[cur]), ival(st[top])))
        for name, i, n, top in fills:
            if self._write_record(c, "Int", i, top):
                if name == "Arrow":
                    self.arrows_prev = top  # not a "shot" for _keep_arrows
                if name in self.ledger_seen:
                    self.ledger_seen[name] = top  # our own write: not a pickup
                if name not in self.unl_logged:  # once per stock, then quietly
                    self.unl_logged.add(name)
                    log(f"item watch: unlimited: OoT {name} {n} -> {top} (further refills not logged)")
            elif not self.unl_failed:
                self.unl_failed = True
                log(f"item watch: unlimited: couldn't write OoT's {name} (HOS_CONTROL_MEM=rw?)")
        # the host sees the real counts
        real = {cell: self.ledger[s] for s, cell in self.ledger_cells.items() if s in self.ledger}
        return [r if not r or r[0] not in real else (r[0], r[1], r[2], real[r[0]], *r[4:]) for r in rows]

    def _shortcuts(self, c, eval_, bval):
        blk = self.blk
        out = self.ui_i is not None and self.ui_vals.get(eval_(self.ui_i)) == "Ocarina"
        if out != self.ocarina_out:
            self.ocarina_out = out
            log(f"item watch: OoT's ocarina {'out' if out else 'put away'}")
        lens = self.lens_i is not None and bval(self.lens_i)
        if lens != self.lens_on:
            self.lens_on = lens
            log(f"item watch: OoT's Lens of Truth {'on' if lens else 'off'}")
        fairy, time_ = (i is not None and bval(i) for i in self.ocarina_i)
        blk.ocarina = 2 if time_ else 1 if fairy else 0
        if None in self.shortcut_i:
            blk.shortcutsValid = 0
            return
        vals = [self.shortcut_vals[k].get(eval_(i), "Empty") for k, i in enumerate(self.shortcut_i)]
        # OoT paused (its own menu or quick select): the shortcut slots as they were just before it (2026-11-29: the
        # RB press that opens the Skyrim quick select also opened OoT's own, which changed slot 1 to MagicBean / BottleC
        # and put its pick on as it closed)
        paused = self.is_pause_i is not None and bval(self.is_pause_i)
        if not paused:
            self.shortcuts_unpaused = [eval_(i) for i in self.shortcut_i]
            if getattr(self, "was_paused", False):
                self.pause_ended_at = time.perf_counter()
        elif not getattr(self, "was_paused", False):
            self.shortcuts_before_pause = getattr(self, "shortcuts_unpaused", None)
        self.was_paused = paused
        boot = ""
        if self.bases.get("String64") and self.equip_boot_i is not None:
            boot = self._read_s64(c, self.equip_boot_i) or ""
        blk.equipBoot = 1 if "HeavyBoot" in boot else 2 if "HoverBoot" in boot else 0
        blk.shortcut1, blk.shortcut2 = vals[0].encode()[:23], vals[1].encode()[:23]
        blk.shortcutsValid = 1
        if vals + [boot] != self.shortcut_prev:
            self.shortcut_prev = vals + [boot]
            log(f"item watch: OoT's shortcut slots {vals[0]} / {vals[1]}; d-pad down's boots {boot or 'none'}")

    def _publish(self, c):
        ival, bval, eval_ = self._snapshot(c)
        self._keep_arrows(c, ival)
        self._song_lock(c, ival, bval)
        self._shortcuts(c, eval_, bval)
        game = c.call("status").get("game") or {}
        adult = game.get("age") != "child"
        if self.era_request:  # the age toggle is about to go out: the target age's gear first
            self._era_fix(c, self.era_request == "adult", f"switching to {self.era_request}")
            self._tunic_guard(c, self.era_request == "adult", f"switching to {self.era_request}")
            self.era_request, self.era_done = None, True
            self.era_hold_until = time.perf_counter() + 20.0  # the old age may still show until the switch loads
        elif (game.get("age") in ("adult", "child") and not game.get("loading") and not game.get("event")
              and time.perf_counter() >= self.era_hold_until):
            self._era_fix(c, adult, "the wrong age's gear")
        # after an age switch: OoT's pause state logged as it changes (the black screens: is OoT left paused?), and a
        # gear pulse that waited runs once the window is over and OoT is up
        if time.perf_counter() < self.era_hold_until and self.is_pause_i is not None and self.pause_req_i is not None:
            st = (bool(bval(self.is_pause_i)), ival(self.pause_req_i), bool(game.get("loading")), bool(game.get("event")))
            if st != self.pause_seen:
                self.pause_seen = st
                log(f"item watch: after the age switch: IsPause {st[0]}, pause requests {st[1]}, loading {st[2]}, "
                    f"event {st[3]}")
        if (self.pulse_pending and time.perf_counter() >= self.no_pulse_until and not game.get("loading")
                and not game.get("event")):
            why, self.pulse_pending = self.pulse_pending, None
            self._apply_live(c, why if why.endswith("(retried)") else why + " (retried)")
        rt = self.value_of_hash.get(eval_(self.rt_index), "")
        self.rt_now = rt
        if self.era_i.get("EquipWeapon") is not None and self.bases.get("String64"):
            self.weapon_now = self._read_s64(c, self.era_i["EquipWeapon"]) or ""
        rows = []
        for cell in self.cells:
            if cell is None:
                rows.append(None)
                continue
            value, name, icon = cell["value"], cell["name"], cell["icon"]
            owned = any(bval(i) for i in cell["own_i"])
            if cell.get("upgrade") and any(bval(i) for i in cell["upgrade_own_i"]):
                value, name, icon, owned = cell["upgrade"]["value"], cell["upgrade"]["name"], cell["upgrade"]["icon"], True
            if "bottle_i" in cell:
                content = cell["bottle_vals"].get(eval_(cell["bottle_i"]), "Empty")
                icon, name = self.bottle_icons.get(content, ["Item_Bottle", "Bottle"])
            count = ival(cell["count_i"]) if cell.get("count_i") is not None else -1
            blocked = 1 if (adult and cell["age"] == "child") else 2 if (not adult and cell["age"] == "adult") else 0
            rows.append((value, icon, name, count, owned, owned and not blocked, blocked))
        rows = self._unlimited(c, ival, bval, rows)
        # Everything that asks OoT (boots, tunics, capacities) before the write opens (2026-11-30: with them inside it the
        # block stayed odd for most of each publish - the plugin's reads failed: RT item "none" every 0.4 s, the
        # slingshot's aim camera dropping, the quick select closing on "item data gone")
        mask = 0
        for bit, i in enumerate(self.song_i):
            if i is not None and bval(i):
                mask |= 1 << bit
        boots = self._boots(c, bval)
        tunics = self._tunics(c, bval, adult, game)
        head = self._head(c, bval, adult, game)
        caps = [self._slot_cap(r[0], bval) if r is not None else 0 for r in rows[:MAX_ITEM_SLOTS]]
        blk = self.blk
        blk.seq += 1
        blk.slotCount = len(rows)
        blk.columns = self.columns
        blk.adult = 1 if adult else 0
        blk.rtValue = rt.encode()[:23]
        blk.songsLo, blk.songsHi, blk.songsValid = mask & 0xFF, (mask >> 8) & 0xFF, 1
        blk.boots, blk.bootsValid = boots
        blk.tunic, blk.tunicsOwned, blk.tunicsValid = tunics
        blk.headArmor, blk.headActive, blk.masksOwned, blk.headValid = head
        for k, r in enumerate(rows[:MAX_ITEM_SLOTS]):
            s = blk.slots[k]
            if r is None:
                s.value, s.icon, s.name, s.count, s.owned, s.usable, s.ageBlocked = b"", b"", b"", -1, 0, 0, 0
                s.capacity = 0
            else:
                s.value, s.icon, s.name = r[0].encode()[:23], r[1].encode()[:39], r[2].encode()[:39]
                s.count, s.owned, s.usable, s.ageBlocked = r[3], int(r[4]), int(r[5]), r[6]
                s.capacity = caps[k]
        blk.valid = 1
        blk.tick += 1
        blk.seq += 1
        return rows

    def _set_lens(self, c, on: bool) -> int:
        """OoT's Lens of Truth to `on` by pressing its d-pad up (a pipe press gets through while OoT's input is held):
        1 done (or already so), 0 OoT didn't take the presses, -1 no Lens flag."""
        if self.lens_i is None:
            return -1
        for _ in range(3):
            _, bval, _ = self._snapshot(c)
            if bval(self.lens_i) == on:
                log(f"item watch: OoT's Lens of Truth put back {'on' if on else 'off'} (host asked)")
                return 1
            c.call("press", buttons=["Up"], frames=4)
            time.sleep(0.35)
        _, bval, _ = self._snapshot(c)
        ok = bval(self.lens_i) == on
        log(f"item watch: OoT's Lens of Truth {'put back ' + ('on' if on else 'off') if ok else 'would not switch back'}")
        return 1 if ok else 0

    def _boots(self, c, bval) -> tuple[int, int]:
        """OoT Link's boots -> (0 his own / 1 Iron / 2 Hover, valid). Not active = his own; active = EquipBoot's pair."""
        if self.boot_active_i is None or self.equip_boot_i is None or not self.bases.get("String64"):
            return 0, 0
        active = bval(self.boot_active_i)
        if getattr(self, "boot_pending", None) and not active:
            self._write_equip_boot(c, self.boot_pending)
            self.boot_pending = None
        name = ""
        if active:
            rec = self._read(c, self.bases["String64"] + self.equip_boot_i * self.S64_SIZE, self.S64_VALUE + 64)
            if struct.unpack_from("<Q", rec, 0)[0] != self.TAG_S64:
                return 0, 0
            name = rec[self.S64_VALUE:].split(b"\0")[0].decode("ascii", "replace")
        boots = 1 if active and "HeavyBoot" in name else 2 if active and "HoverBoot" in name else 0
        if boots != self.boots_prev:
            log(f"item watch: OoT Link's boots: {['his own', 'Iron Boots', 'Hover Boots'][boots]}"
                f"{f' ({name})' if name else ''}")
            self.boots_prev = boots
        return boots, 1

    # what each age can use (OoT: the Kokiri Sword and Deku Shield are child-only, the Master / Biggoron Sword and
    # Mirror Shield adult-only, the Hylian Shield both)
    ADULT_ONLY = {"Weapon_Sword_Master", "Weapon_Sword_Biggoron", "Weapon_Sword_BrokenBiggoron", "Weapon_Shield_Mirror"}
    CHILD_ONLY = {"Weapon_Sword_Kokiri", "Weapon_Shield_Deku"}

    def _usable(self, name: str, adult: bool) -> bool:
        return not (adult and name in self.CHILD_ONLY) and not (not adult and name in self.ADULT_ONLY)

    def _read_s64(self, c, i):
        """A String64 record's value (None if its tag doesn't check out)."""
        rec = self._read(c, self.bases["String64"] + i * self.S64_SIZE, 0xC4 + 64)
        if struct.unpack_from("<Q", rec, 0)[0] != self.TAG_S64:
            return None
        return rec[self.S64_VALUE:self.S64_VALUE + 64].split(b"\0")[0].decode("ascii", "replace")

    def _tunic_guard(self, c, adult: bool, why: str) -> str | None:
        """Child Link never wears the Goron / Zora tunic (adult-only in OoT): as child a special EquipArmor is put back
        to Armor_Adult_Normal and remembered; back as adult the remembered one is put on again. -> EquipArmor now."""
        cur = self._read_s64(c, self.equip_armor_i)
        if cur is None:
            return None
        want = None
        if not adult and cur not in ("", "Armor_Adult_Normal"):
            self.tunic_saved, want = cur, "Armor_Adult_Normal"
        elif adult and self.tunic_saved and cur in ("", "Armor_Adult_Normal"):
            want, self.tunic_saved = self.tunic_saved, None
        if want:
            ok = self._write_s64(c, self.equip_armor_i, want)
            log(f"item watch: {'adult' if adult else 'child'} Link's tunic {cur} -> {want} ({why}): "
                f"{'done' if ok else 'FAILED'}")
            if ok:
                self._apply_live(c, f"tunic {want}")
                cur = want
        return cur

    def _tunics(self, c, bval, adult: bool, game: dict) -> tuple[int, int, int]:
        """-> (tunic 0 Kokiri / 1 Goron / 2 Zora, owned bits (1 Goron, 2 Zora), valid). Child: always Kokiri."""
        if self.equip_armor_i is None or not self.bases.get("String64"):
            return 0, 0, 0
        owned = sum(1 << b for b, k in enumerate(self.TUNICS[1:])
                    if self.armor_get_i.get(k) is not None and bval(self.armor_get_i[k]))
        settled = game.get("age") in ("adult", "child") and not game.get("loading") and not game.get("event")
        cur = self._tunic_guard(c, adult, "age guard") if settled else self._read_s64(c, self.equip_armor_i)
        if cur is None:
            return 0, owned, 0
        tunic = 0 if not adult else 1 if cur.endswith("_Goron") else 2 if cur.endswith("_Zora") else 0
        if (tunic, owned) != self.tunic_prev:
            log(f"item watch: Link's tunic: {['Kokiri', 'Goron', 'Zora'][tunic]} ({cur or '-'}); owned Goron "
                f"{bool(owned & 1)}, Zora {bool(owned & 2)}")
            self.tunic_prev = (tunic, owned)
        return tunic, owned, 1

    def _head_index(self, name: str) -> int:
        """EquipHeadArmor value -> the block's headArmor (0 nothing, 1 Lens of Truth, 2 + k MASK_KINDS[k])."""
        if name == "Armor_GlassTruth":
            return 1
        if name.startswith("Armor_Child_Mask_") and name[17:] in MASK_KINDS:
            return 2 + MASK_KINDS.index(name[17:])
        return 0

    def _head(self, c, bval, adult: bool, game: dict) -> tuple[int, int, int, int]:
        """d-pad up's head armor -> (headArmor, active, masks owned bits, valid). Writes a pending host choice once it is
        off; Longshot's age toggle skips OoT's own checks, so adult Link never keeps a mask there (the child's comes
        back when he is a child again)."""
        if self.equip_head_i is None or self.head_active_i is None or not self.bases.get("String64"):
            return 0, 0, 0, 0
        active = bool(bval(self.head_active_i))
        owned = sum(1 << k for k, i in enumerate(self.mask_get_i) if i is not None and bval(i))
        cur = self._read_s64(c, self.equip_head_i)
        if cur is None:
            return 0, 0, owned, 0
        settled = game.get("age") in ("adult", "child") and not game.get("loading") and not game.get("event")
        if not active and self.head_pending:
            want, self.head_pending = self.head_pending, None
            if want != cur:
                ok = self._write_s64(c, self.equip_head_i, want)
                log(f"item watch: d-pad up: {cur or 'nothing'} -> {want} (host asked): {'done' if ok else 'FAILED'}")
                if ok:
                    cur = want
        if not active and settled:
            lens_owned = self.lens_get_i is not None and bool(bval(self.lens_get_i))
            if adult and cur.startswith("Armor_Child_Mask_"):
                fix = "Armor_GlassTruth" if lens_owned else ""
                ok = self._write_s64(c, self.equip_head_i, fix)
                log(f"item watch: adult Link with {cur} on d-pad up -> {fix or 'nothing'} (masks are child Link's; it "
                    f"comes back when he is a child again): {'done' if ok else 'FAILED'}")
                if ok:
                    self.head_child_mask, cur = cur, fix
            elif not adult and self.head_child_mask and cur in ("Armor_GlassTruth", ""):
                back, self.head_child_mask = self.head_child_mask, None
                ok = self._write_s64(c, self.equip_head_i, back)
                log(f"item watch: child Link again: {back} back on d-pad up: {'done' if ok else 'FAILED'}")
                if ok:
                    cur = back
            elif not adult:
                self.head_child_mask = None  # he chose something else as a child meanwhile
        armor = self._head_index(cur)
        if (armor, active, owned) != self.head_prev:
            log(f"item watch: d-pad up: {cur or 'nothing'}{' (on)' if active else ''}; masks owned: "
                f"{', '.join(k for b, k in enumerate(MASK_KINDS) if owned & (1 << b)) or 'none'}")
            self.head_prev = (armor, active, owned)
        return armor, int(active), owned, 1

    def _write_s64(self, c, i, value: str) -> bool:
        """String64 record i := value (value at +0x74 and its copy at +0xC4, NUL-padded over the old string); tag
        checked first, both read back."""
        rec = self.bases["String64"] + i * self.S64_SIZE
        head = self._read(c, rec, 0xC4 + 64)
        if struct.unpack_from("<Q", head, 0)[0] != self.TAG_S64 or len(value) >= 64:
            return False
        cur = head[self.S64_VALUE:self.S64_VALUE + 64].split(b"\0")[0]
        data = (value.encode("ascii") + b"\0").ljust(len(cur) + 1, b"\0").hex()
        w1 = c.call("mem_write", addr=rec + self.S64_VALUE, hex=data)
        w2 = c.call("mem_write", addr=rec + 0xC4, hex=data)
        back = self._read(c, rec, 0xC4 + 64)
        return bool(w1.get("ok") and w2.get("ok") and back[self.S64_VALUE:].split(b"\0")[0] == value.encode()
                    and back[0xC4:].split(b"\0")[0] == value.encode())

    def _era_fix(self, c, adult: bool, why: str) -> None:
        """Equipped sword / shield Link can't use at this age, and the other age's one he can (or none): swapped, as
        OoT's Door of Time does."""
        if not self.bases.get("String64") or None in self.era_i.values():
            return
        for kind in ("Weapon", "Shield"):
            ci, oi = self.era_i[f"Equip{kind}"], self.era_i[f"AnotherEraEquip{kind}"]
            cur, other = self._read_s64(c, ci), self._read_s64(c, oi)
            if cur is None or other is None or self._usable(cur, adult) or not self._usable(other, adult):
                continue
            ok = self._write_s64(c, ci, other) and self._write_s64(c, oi, cur)
            log(f"item watch: {'adult' if adult else 'child'} Link's {kind.lower()}: {cur or '-'} <-> {other or '-'} "
                f"({why}): {'done' if ok else 'FAILED'}")

    def _restore_shortcuts(self, c, want: str = "") -> None:
        """OoT's two shortcut slots (Enum #65 / #125) back to what they were before the pause that just ended, when
        OoT's own quick select changed them under a Skyrim-side pick (value + copy, tag and value count checked, read
        back)."""
        before = getattr(self, "shortcuts_before_pause", None)
        if None in self.shortcut_i:
            return
        if not before:
            if not want:
                return
            before = [None, None]  # nothing to put back: only slot 1's pick below
        for k, i in enumerate(self.shortcut_i):
            tag = self.bases["Enum"][i]
            head = self._read(c, tag, 0x2C)
            if struct.unpack_from("<Q", head, 0)[0] != self.TAG_ENUM or struct.unpack_from("<I", head, 0x28)[0] != 55:
                continue
            cur = struct.unpack_from("<I", head, 0x1C)[0]
            target = before[k]
            # slot 1 is what OoT's quick select puts on RT as it closes (and on the pause pulse that follows): it gets the
            # Skyrim-side pick, not its old value (2026-11-30: put back to the jar, the pulse made OoT wear the jar on RT -
            # "i had the jar equipped in oot when it should be the slingshot")
            if k == 0 and want:
                pick = next((v for v, n in self.shortcut_vals[k].items() if n == want), None)
                if pick is not None:
                    target = pick
            if target is None or cur == target:
                continue
            before = list(before)
            before[k] = target
            data = struct.pack("<I", before[k]).hex()
            c.call("mem_write", addr=tag + 0x1C, hex=data)
            c.call("mem_write", addr=tag + 0x20, hex=data)
            back = struct.unpack("<II", self._read(c, tag + 0x1C, 8))
            names = self.shortcut_vals[k]
            log(f"item watch: OoT's shortcut slot {k + 1} {names.get(cur, hex(cur))} -> {names.get(before[k], hex(before[k]))} "
                f"({'the RT pick' if k == 0 and want else 'put back after OoT' + chr(39) + 's own quick select'}): "
                f"{'done' if back == (before[k],) * 2 else 'FAILED'}")
        self.shortcuts_before_pause = None

    def _apply_live(self, c, why: str) -> bool:
        """OoT takes its equipment records back into Link's live gear on a pause (2026-11-29, tested): the pause request
        counter goes 0 -> 1 -> 0 (0.3 s), value + copy, tag checked, each step read back. Only from 0 (a menu or pause
        already going will do it on its own)."""
        i = self.pause_req_i
        if i is None:
            return False
        if time.perf_counter() < self.no_pulse_until:
            self.pulse_pending = why
            log(f"item watch: OoT told to take its gear ({why}) after the age switch settles")
            return True
        rec = self.bases["Int"] + i * 40
        head = self._read(c, rec, 0x24)
        if struct.unpack_from("<Q", head, 0)[0] != self.TAG_INT:
            log("item watch: pause request record failed its check; OoT not told")
            return False
        if struct.unpack_from("<ii", head, 0x1C) != (0, 0):
            # paused already. 2026-11-30 ("i had the jar equipped in oot when it should be the slingshot"): OoT's own quick
            # select, closing on the same RB press, put its own pick on as its pause ended and the slingshot written here
            # never went live - the pulse is tried again once OoT's pause counter is back at 0
            if self.pulse_pending != why:
                log(f"item watch: OoT is pausing; telling it to take its gear ({why}) once that ends")
            self.pulse_pending = why
            return True
        ok = True
        for v in (1, 0):
            data = struct.pack("<i", v).hex()
            w1 = c.call("mem_write", addr=rec + 0x1C, hex=data)
            w2 = c.call("mem_write", addr=rec + 0x20, hex=data)
            back = struct.unpack("<ii", self._read(c, rec + 0x1C, 8))
            ok = ok and bool(w1.get("ok") and w2.get("ok")) and back == (v, v)
            if v == 1:
                time.sleep(0.3)
        self.last_pulse = time.perf_counter()
        if not ok:  # never leave OoT with a pause requested
            zero = struct.pack("<i", 0).hex()
            c.call("mem_write", addr=rec + 0x1C, hex=zero)
            c.call("mem_write", addr=rec + 0x20, hex=zero)
        log(f"item watch: OoT told to take its gear ({why}): {'done' if ok else 'FAILED'}")
        return ok

    def _native_equip(self, name: str) -> int:
        """OoT's own equip-by-name through the bridge's HSML code mod (bridge/hsml-equip, mods/OoTBridge Equip): the
        name goes in its request slot (shared memory Local\\OoTBridge_Equip_v1: magic 'OBEQ', version, seq, ack, result,
        frames, name[64]) and the game thread equips it within a frame or two. 1 equipped, 0 refused (not owned), -1 no
        answer, None when the mod isn't running (2026-11-29: a written EquipWeapon alone never swaps OoT's live sword)."""
        import mmap
        try:
            m = mmap.mmap(-1, 96, tagname="Local\\OoTBridge_Equip_v1")
        except OSError:
            return None
        try:
            magic, version, seq, ack, _res, frames0 = struct.unpack_from("<IIiiiI", m, 0)
            if magic != 0x4F424551 or version != 1:
                return None  # (the mapping was ours alone: the mod isn't loaded)
            m[24:88] = (name.encode("ascii") + b"\0").ljust(64, b"\0")
            seq = (seq + 1) & 0x7FFFFFFF
            m[8:12] = struct.pack("<i", seq)
            end = time.perf_counter() + 1.5
            while time.perf_counter() < end:
                ack, res, frames = struct.unpack_from("<iiI", m, 12)
                if ack == seq:
                    return res
                time.sleep(0.02)
            frames = struct.unpack_from("<I", m, 20)[0]
            log(f"item watch: OoT's equip mod didn't answer for {name} (its frame hook ran {frames - frames0} times)")
            return -1
        finally:
            m.close()

    def _equip_sword(self, c, name: str) -> int:
        """Host's "equip <sword>" (user, 2026-11-28: "Link should use biggoron sword animations when 2 handed weapons are
        equipped" - OoT picks its sword animations from PlayerStatus.EquipWeapon): EquipWeapon := name, if Link owns it
        and his age can use it. 1 done (read back), 0 refused, -1 write failed."""
        i = self.era_i.get("EquipWeapon")
        # the host sends the short name ("Biggoron": requestValue holds 23 characters, and "equip
        # Weapon_Sword_Biggoron" arrived cut short - 2026-11-29); a full or cut-off full name is matched by prefix
        if name not in self.sword_get_i:
            hits = [n for n in self.sword_get_i if n == f"Weapon_Sword_{name}" or (len(name) > 13 and n.startswith(name))]
            name = hits[0] if len(hits) == 1 else name
        if i is None or not self.bases.get("String64") or name not in self.sword_get_i:
            log(f"item watch: host asked to equip {name!r} - not a sword the reader knows (or no EquipWeapon record)")
            return 0
        gi = self.sword_get_i[name]
        if gi is not None:
            rec = self._read(c, self.bases["Bool"] + gi * 24, 24)
            if struct.unpack_from("<Q", rec, 0)[0] != self.TAG_BOOL or not rec[0x16]:
                log(f"item watch: host asked for {name} - Link doesn't have it")
                return 0
        adult = (c.call("status").get("game") or {}).get("age") != "child"
        if not self._usable(name, adult):
            return 0
        cur = self._read_s64(c, i)
        if cur == name:
            return 1
        native = self._native_equip(name)
        if native is not None:
            log(f"item watch: OoT equips {name} itself (equip mod): "
                f"{'done' if native == 1 else 'refused' if native == 0 else 'no answer'}")
            if native == 1:
                return 3  # (3: OoT itself holds it now - the host then leaves the sword's moves to OoT)
        ok = self._write_s64(c, i, name)
        log(f"item watch: OoT's EquipWeapon {cur} -> {name} (host): {'done' if ok else 'FAILED'}")
        if ok:
            self._apply_live(c, name)
        return 1 if ok else -1

    def request_era(self, target: str) -> None:
        """Main loop, before it sends an age toggle: put the target age's sword and shield on first."""
        self.era_done = False
        self.era_request = target
        self.no_pulse_until = time.perf_counter() + 25.0

    def _write_equip_boot(self, c, value: str) -> None:
        """PlayerStatus.EquipBoot (String64: value at +0x74, copy at +0xC4, 64 bytes each, NUL-terminated) := value;
        tag checked, both written, read back."""
        rec = self.bases["String64"] + self.equip_boot_i * self.S64_SIZE
        head = self._read(c, rec, self.S64_VALUE + 64)
        if struct.unpack_from("<Q", head, 0)[0] != self.TAG_S64:
            log("item watch: EquipBoot record failed its check; not written")
            return
        cur = head[self.S64_VALUE:].split(b"\0")[0].decode("ascii", "replace")
        if cur == value:
            return
        data = (value.encode("ascii") + b"\0").ljust(len(cur) + 1, b"\0").hex()
        w1 = c.call("mem_write", addr=rec + self.S64_VALUE, hex=data)
        w2 = c.call("mem_write", addr=rec + 0xC4, hex=data)
        back = self._read(c, rec, 0xC4 + 64)
        ok = (w1.get("ok") and w2.get("ok") and back[self.S64_VALUE:].split(b"\0")[0] == value.encode()
              and back[0xC4:].split(b"\0")[0] == value.encode())
        log(f"item watch: OoT's EquipBoot {cur} -> {value}: {'done' if ok else 'FAILED'}")
        if ok:
            self._apply_live(c, value)

    def _add_count(self, c, req: str) -> tuple[int, int]:
        """"add <stock> <delta>": the Int StockNum += delta, clamped to 0..the bag's capacity (the largest bag owned),
        value + copy written, tag checked, read back. -> (ackResult, new count)."""
        try:
            _, stock, delta = req.split()
            delta = int(delta)
        except ValueError:
            log(f"item watch: bad count request {req!r}")
            return 0, 0
        if stock not in self.stocks or self.stocks[stock][0] is None:
            log(f"item watch: count request for unknown stock {stock!r}")
            return 0, 0
        i, bags, cap = self.stocks[stock]
        for bi, bcap in bags:  # the largest bag owned (the flags of smaller ones stay set)
            rec = self._read(c, self.bases["Bool"] + bi * 24, 24)
            if struct.unpack_from("<Q", rec, 0)[0] == self.TAG_BOOL and rec[0x16]:
                cap = max(cap, bcap)
        if self.ledger is not None and stock in self.ledger:  # unlimited: OoT is full; Link's real count is here
            if cap <= 0:
                log(f"item watch: {stock}: no bag owned; refused")
                return 0, self.ledger[stock]
            cur = self.ledger[stock]
            self.ledger[stock] = max(0, min(cap, cur + delta))
            self._ledger_save(True)
            log(f"item watch: host added {delta:+d} {stock} to the ledger: {cur} -> {self.ledger[stock]} (cap {cap})")
            return 1, self.ledger[stock]
        rec = self.bases["Int"] + i * 40
        head = self._read(c, rec, 0x24)
        if struct.unpack_from("<Q", head, 0)[0] != self.TAG_INT:
            log("item watch: count record failed its check; not written")
            return -1, 0
        cur = struct.unpack_from("<i", head, 0x1C)[0]
        if cap <= 0:
            log(f"item watch: {stock}: no bag owned; refused")
            return 0, cur
        new = max(0, min(cap, cur + delta))
        data = struct.pack("<i", new).hex()
        w1 = c.call("mem_write", addr=rec + 0x1C, hex=data)
        w2 = c.call("mem_write", addr=rec + 0x20, hex=data)
        back = struct.unpack("<ii", self._read(c, rec + 0x1C, 8))
        ok = w1.get("ok") and w2.get("ok") and back == (new, new)
        log(f"item watch: host added {delta:+d} {stock}: {cur} -> {new} (cap {cap}){'' if ok else ' - write failed'}")
        if stock == "Arrow":
            self.arrows_prev = new  # not a "shot" for _keep_arrows
        return (1 if ok else -1), new

    def _handle_request(self, c, rows):
        blk = self.blk
        seq = blk.requestSeq
        if seq == blk.ackSeq:
            return
        want = bytes(blk.requestValue).split(b"\0")[0].decode("ascii", "replace")
        if want.startswith("add "):
            result, new = self._add_count(c, want)
            blk.reserved = new & 0xFFFFFFFF
            blk.ackResult = result
            blk.ackSeq = seq
            return
        if want.startswith("equip "):
            blk.reserved = 0
            blk.ackResult = self._equip_sword(c, want[6:].strip())
            blk.ackSeq = seq
            return
        if want.startswith("lens "):
            # OoT's Lens switched by a d-pad up that reached OoT while a host menu or window was up (user, 2026-11-29:
            # "make sure the lens of truth wont activate in the middle of something like the menus or a dialogue window"):
            # pressed again until it reads the wanted state
            blk.reserved = 0
            blk.ackResult = self._set_lens(c, want[5:].strip() == "on")
            blk.ackSeq = seq
            return
        if want.startswith("tunic "):
            # the host's Equipment tab (2026-11-29): PlayerStatus.EquipArmor := Armor_Adult_<Normal|Goron|Zora>, then
            # a pause pulse so OoT Link changes too. Refused for child Link and for tunics not found yet.
            name = want[6:].strip()
            adult = bool(self.blk.adult)
            owned = name == "Normal" or (name in self.TUNICS[1:]  # from this round's publish
                                         and bool(self.blk.tunicsOwned & (1 << (self.TUNICS.index(name) - 1))))
            ok = False
            if self.equip_armor_i is not None and owned and adult and self.bases.get("String64"):
                cur = self._read_s64(c, self.equip_armor_i)
                ok = cur == f"Armor_Adult_{name}" or self._write_s64(c, self.equip_armor_i, f"Armor_Adult_{name}")
                if ok and cur != f"Armor_Adult_{name}":
                    self._apply_live(c, f"tunic {name}")
                log(f"item watch: host asked for the {name} tunic: {cur} -> Armor_Adult_{name}: "
                    f"{'done' if ok else 'FAILED'}")
            else:
                log(f"item watch: host asked for the {name!r} tunic -> refused (child {not adult}, owned {owned})")
            blk.reserved = 0
            blk.ackResult = 1 if ok else 0
            blk.ackSeq = seq
            return
        if want.startswith("head "):
            # what OoT's d-pad up puts on (user, 2026-12-01: the mask system, "a menu that lets me unequip the lens of
            # truth so it will be triggered with dpad up"): PlayerStatus.EquipHeadArmor, written by _head once d-pad up's
            # armor is off. "GlassTruth" = the Lens; "Mask_<kind>" = a mask, child Link only (as in OoT), owned.
            kind = want[5:].strip()
            _, bval, _ = self._snapshot(c)
            adult = bool(self.blk.adult)
            if kind == "GlassTruth":
                value, owned, ok_age = "Armor_GlassTruth", self.lens_get_i is not None and bool(bval(self.lens_get_i)), True
            elif kind.startswith("Mask_") and kind[5:] in MASK_KINDS:
                i = self.mask_get_i[MASK_KINDS.index(kind[5:])]
                value, owned, ok_age = f"Armor_Child_{kind}", i is not None and bool(bval(i)), not adult
            else:
                value, owned, ok_age = "", False, False
            ok = bool(value) and owned and ok_age and self.equip_head_i is not None
            if ok:
                self.head_pending = value
                self.head_child_mask = None  # an explicit choice wins over the age switch's put-back
                log(f"item watch: host asked for {value} on d-pad up (EquipHeadArmor, once d-pad up's armor is off)")
            else:
                log(f"item watch: host asked for {kind!r} on d-pad up -> refused (owned {owned}, age ok {ok_age})")
            blk.reserved = 0
            blk.ackResult = 1 if ok else 0
            blk.ackSeq = seq
            return
        if want.startswith("boot "):
            # the boots OoT's d-pad down puts on (user, 2026-11-29: "they should only be equipabble from the back menu
            # and whatever boots you swapped to should show up on the dpad"): PlayerStatus.EquipBoot only, not RT;
            # written by _boots once the special boots are off (as for RT boots before)
            name = want[5:].strip()
            owned = name in ("HeavyBoot", "HoverBoot") and any(r and r[0] == name and r[5] for r in rows)
            if owned and self.equip_boot_i is not None:
                self.boot_pending = "Armor_Adult_" + name
                log(f"item watch: host asked for {name} on d-pad down (EquipBoot, once the boots are off)")
            else:
                log(f"item watch: host asked for {name!r} on d-pad down -> refused (not owned / not usable now)")
            blk.reserved = 0
            blk.ackResult = 1 if owned and self.equip_boot_i is not None else 0
            blk.ackSeq = seq
            return
        # "Empty" is allowed too: the Dusklight host's menu clears OoT's RT when the player picks an item only TP can
        # use at Link's age (the boomerang as adult, 2026-11-26), so OoT doesn't fire something else on RT meanwhile
        ok = want == "Empty" or any(r and r[0] == want and r[5] for r in rows)
        result = 0
        if ok and want in self.rt_values and getattr(self, "was_paused", False):
            if getattr(self, "rt_wait_seq", None) != seq:
                self.rt_wait_seq, self.rt_wait_since = seq, time.perf_counter()
                log(f"item watch: {want} on RT waits for OoT's pause to end (its own menu or quick select is up)")
            if time.perf_counter() - self.rt_wait_since < 2.5:  # (the host gives up waiting at 3 s)
                return  # not answered yet: asked again on the next round
        if ok and want in self.rt_values:
            # slot 1 always gets the pick (OoT puts it on RT on a pause); slot 2 goes back as it was only after a pause of
            # OoT's own that just ended (its quick select)
            if time.perf_counter() - getattr(self, "pause_ended_at", 0.0) >= 6.0:
                self.shortcuts_before_pause = None
            self._restore_shortcuts(c, want)
        if ok and want in self.rt_values:
            tag = self.bases["Enum"][self.rt_index]
            head = self._read(c, tag, 0x2C)
            if struct.unpack_from("<Q", head, 0)[0] == self.TAG_ENUM and \
                    struct.unpack_from("<I", head, 0x28)[0] == len(self.rt_values):
                data = struct.pack("<I", self.rt_values[want]).hex()
                w1 = c.call("mem_write", addr=tag + 0x1C, hex=data)
                w2 = c.call("mem_write", addr=tag + 0x20, hex=data)
                if not (w1.get("ok") and w2.get("ok")):
                    result = -1
                    log(f"item watch: writing {want} to RT failed: {w1.get('message') or w2.get('message')} "
                        f"(HOS_CONTROL_MEM=rw in longshot_env.txt?)")
                else:
                    back = self._read(c, tag + 0x1C, 8)
                    result = 1 if struct.unpack("<II", back) == (self.rt_values[want],) * 2 else -1
                    log(f"item watch: host asked for {want} on RT -> {'done' if result == 1 else 'read-back differs'}")
                    if result == 1:
                        self._apply_live(c, f"{want} on RT")
                    if result == 1 and want in ("HeavyBoot", "HoverBoot"):
                        # OoT puts on the boots its EquipBoot names, not the RT item: our menu putting Iron Boots on RT
                        # left EquipBoot at Hover Boots, so RT put Hover Boots on (2026-11-28). Written when the
                        # special boots are off (_boots).
                        self.boot_pending = "Armor_Adult_" + want
            else:
                log("item watch: RT item record failed its check; not written")
        else:
            log(f"item watch: host asked for {want!r} on RT -> refused (not in the grid, not owned or not usable now)")
        blk.ackResult = result
        blk.ackSeq = seq

    def _run(self):
        c = None
        while True:
            try:
                if not hasattr(self, "cells"):
                    self._setup()
                if c is None:
                    spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
                    mod = importlib.util.module_from_spec(spec)
                    spec.loader.exec_module(mod)
                    c = mod.Control()
                if self.bases is None:
                    self._locate(c)
                rows = self._publish(c)
                self._handle_request(c, rows)
                self.beat = time.perf_counter()
                time.sleep(0.25 if self.blk.requestSeq == self.blk.ackSeq else 0.02)
            except Exception as e:  # EOFError when OoT restarts, tables moved, etc.
                log(f"item watch: {e.__class__.__name__}: {e}; retrying")
                self.blk.valid = 0
                self.bases = None
                c = None
                time.sleep(2.0)


class BackgroundThrottle:
    """Lighter OoT while it runs in the background as the passthrough brain (Longshot options, set live).

    Measured 2026-11-25 (Longshot v3.0.0, RTX 5070 Ti, Skyrim closed, user's settings cap 144 + 3x built-in FG):
      user's settings   101 frames/s  CPU 358% of a core  GPU 82% 91 W
      cap 60, FG off     60 frames/s  CPU 185%            GPU 34% 70 W
      cap 30, FG off     30 frames/s  CPU 117%            GPU 24% 65 W
    Game time stays real time at every cap (the "oot" event's t), so only the bridge's update rate changes.
    Reflex off made no difference, so it is left alone.

    Frame cap: by default the smallest Longshot cap at or above the host game's own frame rate (its HostState.tick
    advances once per host frame), so the host gets a new Link pose and step every frame it draws; 60 while no host
    is running. Never above the user's own cap. Frame generation always goes off: generated frames are only shown,
    they never reach the bridge. The reader's pose stream itself tops out near 105 poses/s (reader.log), so a host
    above that sees repeats whatever OoT runs at.

    Uses the reader's own subscription pipe (Longshot limits its clients). The user's values are re-read each time
    OoT goes to the background and saved to SAVED before anything is changed, so a reader that dies with OoT
    throttled is undone by the next reader (or by --bg-restore). Longshot writes option_set to longshot_options.ini."""

    SAVED = HERE.parent / "work" / "bridge" / "oot_options_saved.json"
    CAP_FPS = {-1: 30, 0: 60, 1: 90, 2: 120, 3: 144, 4: 165, 5: 240, 6: 10**6}  # frame_rate_cap value -> fps (6 = off)
    FPS_CAP = {v: k for k, v in CAP_FPS.items()}
    SETTLE = 0.5       # s a focus change must last before acting (alt-tab flicker)
    RATE_WINDOW = 2.0  # s over which the host's frame rate is measured

    def __init__(self, fps: int | None = None, enabled: bool = True):
        self.enabled = enabled
        self.fixed_cap = self.FPS_CAP[fps] if fps else None  # None = follow the host's frame rate
        self.f = None
        self.throttled = False
        self.user = {}      # the user's own values while throttled
        self.applied = {}   # what background mode set
        self.want_bg = None
        self.since = 0.0
        self.next_check = 0.0
        self.pending_get = False
        self._pid_name = {}
        self.host_fps = None          # measured host frame rate, None = no host ticking
        self.rate_known = False       # one measuring window done (don't pick a cap before that)
        self._rate_t0 = 0.0
        self._rate_tick0 = 0
        self._cap_votes = (None, 0)   # (cap, consecutive windows that wanted it)

    # --- host frame rate ---
    def note_host(self, tick: int, now: float):
        """Call once per OoT frame with the host's latest tick (0 = none)."""
        if not self._rate_t0:
            self._rate_t0, self._rate_tick0 = now, tick
            return
        dt = now - self._rate_t0
        if dt < self.RATE_WINDOW:
            return
        ok = tick and self._rate_tick0 and tick >= self._rate_tick0
        rate = (tick - self._rate_tick0) / dt if ok else 0.0
        self._rate_t0, self._rate_tick0 = now, tick
        self.host_fps = rate if rate > 5.0 else None
        self.rate_known = True
        if self.throttled:
            want = self._cap_for(self.user.get("frame_rate_cap", 6))
            cap, n = self._cap_votes
            self._cap_votes = (want, n + 1 if want == cap else 1)
            if want != self.applied.get("frame_rate_cap") and self._cap_votes[1] >= 2 and self.f is not None:
                self.applied["frame_rate_cap"] = want
                self._save()
                self._set({"frame_rate_cap": want}, "bg_set")
                log(f"background mode: host now {self._host_text()} -> OoT cap {self.CAP_FPS[want]}")

    def _host_text(self) -> str:
        return f"{self.host_fps:.0f} fps" if self.host_fps else "not running"

    def _cap_for(self, user_cap: int) -> int:
        if self.fixed_cap is not None:
            want = self.fixed_cap
        elif self.host_fps:
            want = min((v for v, fps in self.CAP_FPS.items() if fps >= self.host_fps * 0.95), default=6)
        else:
            want = 0  # 60
        return min(want, user_cap)  # cap values grow with the fps

    # --- focus ---
    def _foreground_is_oot(self) -> bool:
        hwnd = u32.GetForegroundWindow()
        if not hwnd:
            return False
        pid = wt.DWORD()
        u32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        name = self._pid_name.get(pid.value)
        if name is None:
            if len(self._pid_name) > 64:  # PIDs get reused; keep the cache small
                self._pid_name.clear()
            name = ""
            h = k32.OpenProcess(0x1000, False, pid.value)  # PROCESS_QUERY_LIMITED_INFORMATION
            if h:
                buf = ctypes.create_unicode_buffer(1024)
                n = wt.DWORD(len(buf))
                if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(n)):
                    name = Path(buf.value).name.lower()
                k32.CloseHandle(h)
            self._pid_name[pid.value] = name
        return name == "longshot.exe"

    # --- pipe ---
    def attach(self, f):
        """New connection: ask for the current options; the reply decides what the user's values are."""
        self.f = f
        self.throttled = False
        self.want_bg = None
        self.pending_get = False
        if self.enabled or self.SAVED.exists():
            self._send({"id": "bg_get", "cmd": "option_get"})
            self.pending_get = True

    def _send(self, req: dict):
        self.f.write((json.dumps(req) + "\n").encode())

    def _set(self, values: dict, rid: str):
        for k, v in values.items():
            self._send({"id": rid, "cmd": "option_set", "name": k, "value": v})

    def _save(self):
        self.SAVED.parent.mkdir(parents=True, exist_ok=True)
        self.SAVED.write_text(json.dumps({"user": self.user, "applied": self.applied}))

    def on_reply(self, msg: dict):
        rid = msg.get("id")
        if rid == "bg_get":
            self.pending_get = False
            cur = {o["key"]: o["value"] for o in msg.get("options", [])}
            if self.SAVED.exists():
                try:
                    saved = json.loads(self.SAVED.read_text())
                    user, applied = saved["user"], saved["applied"]
                except (OSError, ValueError, KeyError, TypeError):
                    user, applied = None, None
                if applied and all(cur.get(k) == v for k, v in applied.items()):
                    self.throttled, self.user, self.applied = True, user, applied
                    self._cap_votes = (None, 0)
                    log(f"OoT is still in background mode from an earlier reader; your settings are saved: {user}")
                else:
                    self.SAVED.unlink(missing_ok=True)  # the user changed settings since: theirs win
            elif self.want_bg and self.enabled:
                user = {k: cur[k] for k in ("frame_rate_cap", "frame_generation") if k in cur}
                applied = {"frame_rate_cap": self._cap_for(user.get("frame_rate_cap", 6)), "frame_generation": 0}
                if user != applied:
                    self.user, self.applied = user, applied
                    self._cap_votes = (None, 0)
                    self._save()
                    self._set(applied, "bg_set")
                    self.throttled = True
                    log(f"OoT in the background: background mode on, cap {self.CAP_FPS[applied['frame_rate_cap']]} "
                        f"(host {self._host_text()}), frame generation off (your settings {user})")
        elif rid in ("bg_set", "bg_restore") and not msg.get("ok"):
            log(f"background mode: option_set refused: {msg.get('message')}")

    def restore(self, why: str):
        if not self.SAVED.exists():
            self.throttled = False
            return
        try:
            user = json.loads(self.SAVED.read_text())["user"]
        except (OSError, ValueError, KeyError, TypeError):
            user = self.user
        if user:
            self._set(user, "bg_restore")
        self.SAVED.unlink(missing_ok=True)
        self.throttled = False
        log(f"background mode off ({why}): your settings back {user}")

    def poll(self, now: float):
        """Call from the event loop (once per game frame); checks focus 4x a second."""
        if self.f is None or now < self.next_check:
            return
        self.next_check = now + 0.25
        bg = self.enabled and not self._foreground_is_oot()
        if bg != self.want_bg:
            self.want_bg, self.since = bg, now
            return
        if now - self.since < self.SETTLE or self.pending_get:
            return
        if bg and not self.throttled and (self.rate_known or self.fixed_cap is not None):
            self._send({"id": "bg_get", "cmd": "option_get"})  # re-read: the user may have changed settings
            self.pending_get = True
        elif not bg and (self.throttled or self.SAVED.exists()):
            self.restore("OoT focused" if self.enabled else "disabled")


def bg_restore_now(pipe: str = PIPE) -> str:
    """Put the user's saved OoT settings back over a fresh connection (reader exit, console closed)."""
    p = BackgroundThrottle.SAVED
    try:
        saved = json.loads(p.read_text())["user"]
    except (OSError, ValueError, KeyError, TypeError):
        return "nothing to restore"
    with open(pipe, "r+b", buffering=0) as f:
        for k, v in saved.items():
            f.write((json.dumps({"id": "r", "cmd": "option_set", "name": k, "value": v}) + "\n").encode())
        f.write(b'{"id":"done","cmd":"status"}\n')
        for line in pipe_lines(f):  # replies come in order; "done" means every set before it was applied
            if json.loads(line).get("id") == "done":
                break
    p.unlink(missing_ok=True)
    return f"restored {saved}"


class StickTurn:
    """The host keeps its own camera (2026-11-26, Dusklight: copying OoT's swinging chase camera whipped TP's view
    left and right). The host publishes stickTurn = its camera's look yaw minus OoT's camera look yaw (mapped into host
    angles, OoT's angle sense), with host flag kStickTurn while follow drives. This thread reads the pad's left stick
    through XInput, turns it by that angle and feeds it to OoT as an exclusive stick (OoT ignores the real stick
    meanwhile), so pushing up walks Link away from the host's camera whatever OoT's camera does. Buttons stay OoT's own.
    Stick angle sense (as tools/autopilot.py steers): stick (x, y) = (sin p, cos p) moves Link toward world angle
    camera - p, so the stick turns by -stickTurn. Own connection and thread; ~100 Hz."""

    DEADZONE = 7849 / 32767.0  # XInput's left-stick deadzone
    SNEAK_WALK = 0.4           # stick cap while the host sneaks (kSneakWalk): Link walks, never runs
    RENEW = 0.08               # resend an unchanged stick this often (it lasts FRAMES game frames)
    FRAMES = 12
    # Pipelined (2026-12-01: during a talk focus OoT's shield flicked up for one frame every ~0.43 s - each 12-frame
    # stick was sent only after the last one's reply, and in that gap OoT read the real pad: ZL). Now QDEPTH sticks of
    # QFRAMES frames are always queued, a new one sent as each finishes, so the exclusive hold never runs dry.
    QFRAMES = 4
    QDEPTH = 2
    PREHOLD_LT = 6 / 255.0     # the trigger counts as moving from here (Longshot's ZL needs it further down)
    PREHOLD_WAIT = 0.35        # seconds a trigger pre-hold waits for the host's kTalkFocus
    _ready = False
    _prehold_since = 0.0
    _prehold_blocked = False

    def __init__(self, blk, back: "BackWatch"):
        import threading
        self.blk = blk
        self.dll = back.dll
        self._State = back._State
        self.active = False
        self.host_tick, self.host_seen = 0, 0.0
        if self.dll is None:
            log("stick turn: no XInput DLL; OoT keeps reading the stick itself (host camera must follow OoT's)")
            return
        threading.Thread(target=self._run, daemon=True).start()

    def _turn(self):
        """(stickTurn, stick cap) while the host is alive and asks for either, else None. Sneaking (kSneakWalk,
        2026-11-29: Skyrim's sneak had Link's run cycle sliding at half pace) caps the stick to a walk, unturned unless
        kStickTurn is also set."""
        h = read_host(self.blk)
        if h is None or not h.tick:
            return None
        now = time.perf_counter()
        if h.tick != self.host_tick:
            self.host_tick, self.host_seen = h.tick, now
        if now - self.host_seen > 0.5:
            return None
        turn = (h.hostFlags & HOST_STICK_TURN) != 0
        sneak = (h.hostFlags & HOST_SNEAK_WALK) != 0
        # talk focus (2026-12-01: Z on a friendly NPC "without bringing up my shield"): the exclusive stick holds OoT's
        # input as the menu hold does (kWantsPad), so ZL never reaches OoT and its shield stays down; the stick still walks
        talk = (h.hostFlags & HOST_TALK_FOCUS) != 0
        if talk != getattr(self, "_talk", False):
            self._talk = talk
            log("stick turn: talk focus " + ("on - OoT's buttons held, left stick passed on" if talk else "off"))
        # stick hold (2026-12-01: "when redirecting the beam link should do the correct animation and should be stuck in
        # place"): a neutral exclusive stick while OoT's own buttons pass, so R keeps OoT's guard pose and Link stays put
        hold = (h.hostFlags & HOST_STICK_HOLD) != 0
        if hold != getattr(self, "_hold", False):
            self._hold = hold
            log("stick turn: stick hold " + ("on - Link holds the beam on his shield, stick neutral, buttons passed on"
                                             if hold else "off"))
        # talk-ready (2026-12-01: "link attempts to draw his shield once as soon as pressed" - OoT saw ZL before the host
        # had decided on a talk focus): while the host says a Z now would be one, the trigger is watched here (~500 Hz)
        # and the hold starts as it begins to move, before OoT counts it as ZL; the host's kTalkFocus then follows. If it
        # doesn't within PREHOLD_WAIT (an enemy after all...), the hold lets go and OoT gets ZL until the trigger is up.
        self._ready = (h.hostFlags & HOST_TALK_READY) != 0
        lt = self._lt()
        if lt < self.PREHOLD_LT:
            self._prehold_blocked = False
        if talk:
            self._prehold_since = 0.0
        elif self._prehold_since:
            if lt < self.PREHOLD_LT:
                self._prehold_since = 0.0
            elif now - self._prehold_since > self.PREHOLD_WAIT:
                log("stick turn: trigger pre-hold let go (no talk focus followed)")
                self._prehold_since = 0.0
                self._prehold_blocked = True
        elif self._ready and lt >= self.PREHOLD_LT and not self._prehold_blocked:
            self._prehold_since = now
            log(f"stick turn: trigger moving ({lt:.2f}) with a talk focus ready - OoT's input held before it sees ZL")
        if self._prehold_since and not talk:
            talk = True
        if not turn and not sneak and not talk and not hold:
            return None
        if hold:
            return 0.0, 0.0
        return (float(h.stickTurn) if turn else 0.0), (self.SNEAK_WALK if sneak else 1.0)

    def _lt(self):
        st = self._State()
        for i in range(4):
            if self.dll.XInputGetState(i, ctypes.byref(st)) == 0:
                return st.Gamepad.bLeftTrigger / 255.0
        return 0.0

    def _stick(self):
        st = self._State()
        for i in range(4):
            if self.dll.XInputGetState(i, ctypes.byref(st)) == 0:
                x, y = st.Gamepad.sThumbLX / 32767.0, st.Gamepad.sThumbLY / 32767.0
                m = math.hypot(x, y)
                if m < self.DEADZONE:
                    return 0.0, 0.0
                k = min(1.0, (m - self.DEADZONE) / (1.0 - self.DEADZONE)) / m
                return x * k, y * k
        return 0.0, 0.0

    def _send(self, c, x, y):
        c.f.write((json.dumps({"id": "st", "cmd": "stick", "stick": "L", "x": x, "y": y, "frames": self.QFRAMES,
                               "exclusive": True}) + "\n").encode())
        self._inflight += 1

    def _await_one(self, c):
        """Wait for the oldest queued stick to finish; note any frame the queue ran dry (its finish frames should be
        QFRAMES apart while it stays full)."""
        while True:
            msg = json.loads(c._read_line())
            if msg.get("id") != "st":
                continue
            self._inflight = max(0, self._inflight - 1)
            if not msg.get("ok", True):
                self._refused += 1
                if self._refused <= 5:
                    log(f"stick turn: Longshot refused a queued stick: {str(msg)[:160]}")
            fr = msg.get("frame")
            if isinstance(fr, int):
                if self._last_frame is not None and self._full:
                    gap = fr - self._last_frame - self.QFRAMES
                    if gap > 0:
                        self._gaps += 1
                        self._gap_frames += gap
                self._last_frame = fr
            return

    def _drain(self, c):
        while self._inflight > 0:
            self._await_one(c)
        self._last_frame = None
        self._full = False

    def _run(self):
        c = None
        last, last_at = None, 0.0
        self._inflight, self._refused, self._last_frame, self._full = 0, 0, None, False
        self._gaps, self._gap_frames, self._gap_log = 0, 0, time.perf_counter()
        while True:
            try:
                want = self._turn()
                if want is None:
                    if self.active and c is not None:
                        self._drain(c)
                        # hand the stick back: a neutral, non-exclusive stick for one frame, then OoT reads the pad
                        c.call("stick", stick="L", x=0, y=0, frames=1, exclusive=False)
                        log("stick turn: off (OoT reads the stick itself)")
                    self.active = False
                    last = None
                    if self._ready and c is None:  # connect ahead, so a trigger pre-hold goes out at once
                        spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
                        mod = importlib.util.module_from_spec(spec)
                        spec.loader.exec_module(mod)
                        c = mod.Control()
                    time.sleep(0.002 if self._ready else 0.05)
                    continue
                if c is None:
                    spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
                    mod = importlib.util.module_from_spec(spec)
                    spec.loader.exec_module(mod)
                    c = mod.Control()
                turn, cap = want
                x, y = self._stick()
                m = math.hypot(x, y)
                if m > cap:
                    x, y = x * cap / m, y * cap / m
                cd, sd = math.cos(turn), math.sin(turn)
                tx, ty = round(x * cd - y * sd, 3), round(y * cd + x * sd, 3)
                now = time.perf_counter()
                # keep the queue full; the oldest finishing paces the loop (no sleep needed)
                while self._inflight < self.QDEPTH:
                    self._send(c, tx, ty)
                last, last_at = (tx, ty), now
                self._await_one(c)
                self._full = self._inflight >= self.QDEPTH - 1
                if now - self._gap_log > 5.0:
                    self._gap_log = now
                    if self._gaps:
                        log(f"stick turn: the queue ran dry {self._gaps} times ({self._gap_frames} frames of the real "
                            f"pad reached OoT) in the last 5 s")
                    elif getattr(self, "_talk", False):
                        log("stick turn: queue held for the last 5 s (no frame of the real pad reached OoT)")
                    self._gaps, self._gap_frames = 0, 0
                if not self.active or cap != getattr(self, "_cap", cap):
                    log(f"stick turn: on (left stick turned {math.degrees(turn):.0f} deg for OoT, host camera free"
                        + (f", capped to {cap:.2f}: sneaking" if 0.0 < cap < 1.0 else "")
                        + (", held neutral: beam on the shield" if cap == 0.0 else "") + ")")
                self._cap = cap
                self.active = True
            except Exception as e:  # incl. EOFError when OoT restarts
                log(f"stick turn: {e.__class__.__name__}: {e}; retrying")
                self.active = False
                self._inflight, self._last_frame, self._full = 0, None, False
                c = None
                time.sleep(1.0)


def run_control(blk: Block, treadmill: dict | None = None, throttle: BackgroundThrottle | None = None):
    """Publish one GuestState per game frame from Longshot's control bridge. Reconnects when the game restarts."""
    import json
    import math
    import os

    t0 = time.perf_counter()
    pid = os.getpid()
    waiting_logged = False
    cam = CameraWatch()
    atk = AttackWatch()
    pose = PoseStream()
    tm = Treadmill(**(treadmill or {}))
    stick = StickTurn(blk, BackWatch(blk))
    items = ItemWatch(blk)
    while True:
        try:
            f = open(PIPE, "r+b", buffering=0)
        except OSError:
            if not waiting_logged:
                log(f"waiting for the game's control bridge {PIPE} (HOS_CONTROL=ootbridge in longshot_env.txt)")
                waiting_logged = True
            write_guest(blk, GuestState(tick=0, time=time.perf_counter() - t0, status=0, readerPid=pid))
            time.sleep(1.0)
            continue
        waiting_logged = False
        log(f"connected to {PIPE}")
        f.write(b'{"id":"sub","cmd":"subscribe","events":["oot"],"every":1}\n')
        if throttle:
            throttle.attach(f)
        hold_state = {"holding": False, "renew_at": 0.0, "last_host_tick": 0, "host_seen": 0.0}
        # Age switch asked by the host (HostState.ageRequest +1, a Skyrim hotkey; 2026-11-25). Longshot's control "age"
        # command TOGGLES Link's age (any argument is ignored) and loads the other age's map; it allows one switch per
        # 8 s and may refuse ("accepted": false). Back-to-back toggles while a switch was loading left the game on a
        # black screen (2026-11-25 03:45), so: one toggle per request, only in play with no load/event, >= 12 s apart,
        # and never retried; refusals are only logged.
        age_state = {"seen": None, "pending": False, "last_sent": 0.0}
        last_log = 0.0
        last_map = None
        try:
            for line in pipe_lines(f):
                msg = json.loads(line)
                if msg.get("id") == "sub":
                    log(f"subscribed: {line[:200]}")
                    continue
                if msg.get("id") == "hold":
                    # the hold finished (or was released): renew right away while still wanted
                    hold_state["renew_at"] = 0.0
                    continue
                if msg.get("id") == "release":
                    continue
                if msg.get("id") == "age":
                    log(f"age switch: {line[:200]}")
                    continue
                if throttle and str(msg.get("id", "")).startswith("bg_"):
                    throttle.on_reply(msg)
                    continue
                if msg.get("event") != "oot":
                    continue
                game = msg.get("game") or {}
                pos = game.get("pos")
                status = ST_READER_UP | ST_BASE_FOUND
                g = GuestState(tick=int(msg.get("frame", 0)), time=time.perf_counter() - t0, readerPid=pid,
                               guestBase=KNOWN_GUEST_BASE)
                if pos and len(pos) == 3 and not game.get("loading"):
                    g.linkPos = Vec3(*pos)
                    g.linkFacing = math.radians(float(game.get("facing", 0.0)))
                    status |= ST_LINK_FOUND
                g.cameraYaw = math.radians(float(game.get("camera", 0.0)))
                g.life = int(game.get("life", -1))
                g.maxLife = int(game.get("max_life", -1))
                if game.get("event"):
                    status |= ST_IN_EVENT
                if game.get("loading"):
                    status |= ST_LOADING
                if game.get("age") == "adult":
                    status |= ST_ADULT
                if game.get("prompt") == "Empty":
                    status |= ST_PROMPT_EMPTY
                if pos and len(pos) == 3:
                    cam.link = pos
                # A watcher thread that stopped updating publishes nothing rather than frozen values.
                pitch = cam.pitch if time.perf_counter() - getattr(cam, "beat", 0.0) < 0.5 else None
                # Watchdog (2026-11-27: a whole session ran with no camera data and not one camera log line - the
                # watcher was stuck on its own control-bridge connection): no camera beat for 10 s while Link is
                # known -> close that connection, so the stuck call fails and the watcher reconnects and searches.
                now_w = time.perf_counter()
                if (cam.link is not None and now_w - max(getattr(cam, "beat", 0.0), getattr(cam, "kicked", 0.0)) > 10.0
                        and now_w - getattr(cam, "kicked", 0.0) > 15.0 and not game.get("loading")):
                    cam.kicked = now_w
                    stuck = getattr(cam, "c", None)
                    log(f"camera watch: no camera data for 10 s ({'searching' if cam.block is None else 'block at %#x' % cam.block}); "
                        f"reconnecting")
                    try:
                        if stuck is not None:
                            stuck.f.close()
                    except Exception as e:  # noqa: BLE001
                        log(f"camera watch: closing its connection failed ({e})")
                # GuestState.reserved[0..3] (2026-11-27, the host's OoT bow camera: user "can we get oot bow camera and
                # UI into skyrim when the bow is drawn"): OoT's camera position minus Link's (guest metres, x y z) and
                # the camera's forward yaw (radians, atan2(x, z) like linkFacing), as float bits; NaN = not known.
                cam_vals = [float("nan")] * 4
                if pitch is not None and not game.get("loading"):
                    g.cameraPitch = pitch
                    status |= ST_CAMERA_PITCH
                    cp, cf = getattr(cam, "pos", None), getattr(cam, "fwd", None)
                    if cp is not None and cf is not None and pos and len(pos) == 3:
                        cam_vals = [cp[0] - pos[0], cp[1] - pos[1], cp[2] - pos[2], math.atan2(cf[0], cf[2])]
                for k, v in enumerate(cam_vals):
                    g.reserved[k] = struct.unpack("<I", struct.pack("<f", v))[0]
                atk.game = game
                if game.get("age") in ("adult", "child"):
                    pose.age = game["age"]
                if items is not None:  # OoT's sword picks the grip the sword check compares with (the Biggoron's own)
                    pose.weapon = getattr(items, "weapon_now", "")
                if atk.valid and time.perf_counter() - getattr(atk, "beat", 0.0) < 0.5 and not game.get("loading"):
                    g.action, g.actionSeq, g.actionFlags, g.hitSeq = atk.action, atk.seq, atk.flags, atk.hit_seq
                    status |= ST_ACTION | ST_SWORD_HITS
                    if atk.seq != getattr(pose, "_atk_seen", atk.seq) and not pose.sword_out and (
                            game.get("age") == "child" or (getattr(pose, "grip_key", "") == "biggoron" and items is not None
                                                           and getattr(items, "rt_now", "") not in ("Hammer",))):
                        pose.learn_grip = True  # OoT swung: the sword is out, whatever the grip check said (relearned
                                                # each time the check is wrong; 2026-11-29)
                    if atk.seq != getattr(pose, "_atk_seen", atk.seq):
                        pose.last_attack = time.perf_counter()
                        if atk.action:  # a sword attack (kind 0: a tool's swing, filtered by the attack watch)
                            pose.last_sword_attack = pose.last_attack
                    pose._atk_seen = atk.seq
                if pose.sword_known and not game.get("loading"):
                    g.actionFlags |= ACT_SWORD_KNOWN | (ACT_SWORD_OUT if pose.sword_out else 0)
                    status |= ST_ACTION
                if stick.active:
                    status |= ST_STICK_TURNED
                if getattr(items, "ocarina_out", False) and getattr(items, "beat", 0.0) > time.perf_counter() - 2.0:
                    status |= ST_OCARINA_OUT
                if getattr(items, "lens_on", False) and getattr(items, "beat", 0.0) > time.perf_counter() - 2.0:
                    status |= ST_LENS_ACTIVE
                g.status = status
                write_guest(blk, g)

                h = read_host(blk)
                host_fresh = h is not None and h.tick != 0 and h.tick != hold_state["last_host_tick"]
                if h is not None and h.tick != hold_state["last_host_tick"]:
                    hold_state["last_host_tick"] = h.tick
                    hold_state["host_seen"] = time.perf_counter()
                host_alive = time.perf_counter() - hold_state["host_seen"] < 0.5
                want = bool(h and (h.hostFlags & HOST_WANTS_PAD)) and host_alive
                now_t = time.perf_counter()
                if want and (not hold_state["holding"] or now_t >= hold_state["renew_at"]):
                    # 300 frames (~5 s), renewed when OoT reports it finished; dies on its own
                    # within 5 s if this reader stops
                    f.write(b'{"id":"hold","cmd":"stick","stick":"L","x":0,"y":0,"frames":300,"exclusive":true}\n')
                    if not hold_state["holding"]:
                        log("host game has the controller: holding OoT's input")
                    hold_state["holding"] = True
                    hold_state["renew_at"] = now_t + 6.0  # normally renewed by the hold's reply; this is a fallback
                elif not want and hold_state["holding"]:
                    f.write(b'{"id":"release","cmd":"release","all":true}\n')
                    hold_state["holding"] = False
                    log("host game gave the controller back: OoT's input released")
                if h is not None and host_alive:
                    if age_state["seen"] is None:
                        age_state["seen"] = h.ageRequest  # whatever the host had before this reader started
                    elif h.ageRequest != age_state["seen"]:
                        age_state["seen"] = h.ageRequest
                        age_state["pending"] = True
                        log(f"age switch: asked by the host (Link is {game.get('age')})")
                if age_state["pending"]:
                    settled = (msg.get("event") == "oot" and not game.get("loading") and not game.get("event")
                               and game.get("age") in ("adult", "child"))
                    if settled and now_t - age_state["last_sent"] >= 12.0:
                        target = "child" if game.get("age") == "adult" else "adult"
                        # the target age's sword and shield first (item watch, ~0.25 s; sent anyway after 1.5 s)
                        if items is not None and age_state.get("era") is None:
                            items.request_era(target)
                            age_state["era"], age_state["era_at"] = "asked", now_t
                        recent_pulse = items is not None and time.perf_counter() - items.last_pulse < 3.0
                        if not recent_pulse and (items is None or items.era_done or now_t - age_state.get("era_at", 0.0) > 1.5):
                            f.write(b'{"id":"age","cmd":"age"}\n')
                            age_state["pending"] = False
                            age_state["last_sent"] = now_t
                            age_state["era"] = None
                            log(f"age switch: sent (Link {game.get('age')} -> {target})")
                del host_fresh
                if throttle:
                    throttle.note_host(h.tick if h is not None else 0, now_t)
                    throttle.poll(now_t)
                if game.get("map") != last_map:
                    last_map = game.get("map")
                    log(f"map {last_map} age={game.get('age')} loading={game.get('loading')}")
                now = time.perf_counter()
                if now - last_log >= 1.0:
                    last_log = now
                    h = read_host(blk)
                    hs = (f"host tick {h.tick} inGame={h.inGame} player=({h.playerPos.x:.1f}, {h.playerPos.y:.1f}, "
                          f"{h.playerPos.z:.1f})") if h and h.tick else "host absent"
                    log(f"guest frame {g.tick} status {status:#x} link=({g.linkPos.x:.2f}, {g.linkPos.y:.2f}, "
                        f"{g.linkPos.z:.2f}) facing={game.get('facing')} camera={game.get('camera')} pitch="
                        f"{'%.1f' % math.degrees(cam.pitch) if cam.pitch is not None else '-'} event={game.get('event')} "
                        f"attacks={'%d (last %s%s)' % (atk.seq, AttackWatch.NAMES[atk.action] or '-', ', shield up' if atk.flags & 1 else '') if atk.valid else 'off'} | {hs}")
        except (OSError, ValueError) as e:
            log(f"control bridge lost ({e.__class__.__name__}: {e}); reconnecting")
        finally:
            if throttle:
                throttle.f = None
            try:
                f.close()
            except OSError:
                pass
        write_guest(blk, GuestState(tick=0, time=time.perf_counter() - t0, status=0, readerPid=pid))
        time.sleep(1.0)


def selftest():
    blk = map_block(SHM_NAME + "_selftest")  # never the live bridge: a running reader and Skyrim use that
    for i in range(1, 121):
        h = HostState(tick=i, time=i / 60, hostPid=1, inGame=1, playerPos=Vec3(i, 2 * i, 3 * i), playerHeading=0.5)
        write_host(blk, h)
        g = GuestState(tick=i * 10, time=i / 60, status=ST_READER_UP, readerPid=2, linkPos=Vec3(-i, 0, i))
        write_guest(blk, g)
        got = read_host(blk)
        assert got and got.tick == i and abs(got.playerPos.y - 2 * i) < 1e-6, "host round trip"
        assert blk.guest.tick == i * 10 and blk.guestSeq % 2 == 0, "guest round trip"
    raw = bytes(blk)
    assert struct.unpack_from("<II", raw, 0) == (MAGIC, VERSION)
    assert struct.unpack_from("<Q", raw, 16)[0] == 1200  # guest.tick at offset 16
    assert struct.unpack_from("<Q", raw, 104)[0] == 120  # host.tick at offset 104
    print("selftest ok: layout 176 bytes, seqlocks even, 120 round trips")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--link", help="address of Link's position Vec3: host 0x... or guest g:0x...")
    ap.add_argument("--hz", type=float, default=60.0)
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--no-treadmill", action="store_true", help="don't watch for Link walking off the map")
    ap.add_argument("--treadmill-radius", type=float, default=50.0, help=argparse.SUPPRESS)  # unused since 2026-11-23
    ap.add_argument("--treadmill-centre", type=float, nargs=2, metavar=("X", "Z"), default=[110.7, 90.6],
                    help="where Link is put back when he walks off the map (default: the field's spawn)")
    ap.add_argument("--floor", type=float, default=150.4, help="height of the safe field's floor (m)")
    ap.add_argument("--bg-fps", type=int, choices=sorted(BackgroundThrottle.FPS_CAP)[:-1], default=None,
                    help="fixed OoT frame cap while it is in the background (default: match the host game's frame "
                         "rate, 60 with no host; frame generation goes off either way)")
    ap.add_argument("--bg-restore", action="store_true",
                    help="put back OoT settings saved by background mode, then exit (if a reader was killed)")
    ap.add_argument("--no-bg-throttle", action="store_true",
                    help="leave OoT's settings alone when it is in the background")
    args = ap.parse_args()
    if args.selftest:
        selftest()
        return
    if args.bg_restore:
        print(bg_restore_now())
        return
    # The item menu reads the remake's GameData list from the game folder (any name: tools/ootr_paths.py). Check it
    # here, where the message is seen; the item thread would otherwise fail quietly.
    spec = importlib.util.spec_from_file_location("ootr_paths", HERE / "ootr_paths.py")
    paths = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(paths)
    paths.game()

    # One reader at a time: two would both stream the pose and run the treadmill, and Longshot's control bridge
    # refuses connections past its limit (seen 2026-11-22: two readers running, a third client was cut off).
    k32.CreateMutexW.argtypes = [ctypes.c_void_p, wt.BOOL, wt.LPCWSTR]
    k32.CreateMutexW.restype = wt.HANDLE
    mutex = k32.CreateMutexW(None, False, "Local\\OoTBridgeReader")
    if mutex and ctypes.get_last_error() == 183:  # ERROR_ALREADY_EXISTS
        print("Another OoT Bridge reader is already running; close that window first (only one may run).")
        log("second reader refused: another one is already running")
        return
    main._mutex = mutex
    blk = map_block()
    if not args.link:
        throttle = BackgroundThrottle(args.bg_fps, enabled=not args.no_bg_throttle)

        def on_console(event):  # window closed / logoff / shutdown: Windows kills us ~5 s later
            if event in (2, 5, 6):
                try:
                    log(f"console closing: background mode {bg_restore_now()}")
                except Exception as e:  # noqa: BLE001 - nothing else can be done here
                    log(f"console closing: could not restore OoT's settings ({e})")
            return False
        handler = ctypes.WINFUNCTYPE(wt.BOOL, wt.DWORD)(on_console)
        k32.SetConsoleCtrlHandler(handler, True)
        main._console_handler = handler  # keep the callback alive
        if throttle.enabled:
            cap_text = f"{args.bg_fps} fps" if args.bg_fps else "the host game's frame rate (60 with no host)"
            log(f"background mode: while unfocused OoT runs at {cap_text}, frame generation off")
        try:
            run_control(blk, {"radius": args.treadmill_radius, "floor": args.floor, "enabled": not args.no_treadmill,
                              "centre": tuple(args.treadmill_centre) if args.treadmill_centre else None}, throttle)
        except KeyboardInterrupt:
            try:
                log(f"reader stopped: background mode {bg_restore_now()}")
            except OSError as e:
                log(f"reader stopped: could not restore OoT's settings ({e}); the next reader will")
        return
    scan = load_scanner()
    sc = scan.Scanner()
    t0 = time.perf_counter()
    tick = 0
    last_log = 0.0
    link_addr = None
    while True:
        status = 0
        if sc.proc is None:
            msg = sc.cmd_attach()
            if sc.proc is None:
                time.sleep(1.0)
                continue
            log(msg)
            log(sc.cmd_base())
            if args.link:
                link_addr = sc.parse_addr(args.link) if (args.link.startswith("g:") is False or sc.guest_base) else None
        status |= ST_READER_UP
        if sc.guest_base is not None:
            status |= ST_BASE_FOUND
        g = GuestState(tick=tick, time=time.perf_counter() - t0, readerPid=__import__("os").getpid(),
                       guestBase=sc.guest_base or 0)
        if link_addr is not None:
            v = sc.proc.read(link_addr, 12)
            if v is None:
                log("Link address unreadable (game closed or scene changed?)")
                sc.proc = None
                continue
            x, y, z = struct.unpack("<fff", v)
            g.linkPos = Vec3(x, y, z)
            status |= ST_LINK_FOUND
        g.status = status
        write_guest(blk, g)
        tick += 1
        now = time.perf_counter()
        if now - last_log >= 1.0:
            last_log = now
            h = read_host(blk)
            hs = (f"host tick {h.tick} inGame={h.inGame} player=({h.playerPos.x:.1f}, {h.playerPos.y:.1f}, "
                  f"{h.playerPos.z:.1f})") if h and h.tick else "host absent"
            log(f"guest tick {tick} status {status:#x} link=({g.linkPos.x:.2f}, {g.linkPos.y:.2f}, "
                f"{g.linkPos.z:.2f}) | {hs}")
        time.sleep(1.0 / args.hz)


if __name__ == "__main__":
    main()
