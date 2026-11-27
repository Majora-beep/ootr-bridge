"""Read OoT Link's live skeleton pose from the Longshot recomp through its control bridge (read-only).

Found 2026-11-22 (Longshot v3.0.0): Link's local pose is an array of 96-byte records, one per joint, in the
order of the model's skeleton (work/oot_skeleton.json, 327 joints, from exported/Player_Adult):
    floats 0-2, 4-6, 8-10   rotation, three padded columns (read the stored rows transposed)
    floats 12-14            local translation (metres, relative to the parent joint)
    floats 20-22            scale
This run it started at guest 0x105153F460. Like the camera block, the address can differ between runs, so
find_pose() looks for it by shape (see below).

    python -I tools/oot_pose.py check [addr]     # compose the pose, compare bone lengths with the exported skeleton
    python -I tools/oot_pose.py find [nocache]   # find the live array (cached in work/bridge/pose_addr.txt)
"""
from __future__ import annotations

import importlib.util
import json
import os
import struct
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
# Which skeleton (2026-11-25: child Link too). The reader loads one copy of this module per age, setting
# OOT_POSE_SKELETON before each: oot_skeleton.json (adult) or oot_skeleton_child.json (tools/export_child_nif.py).
SKELETON_FILE = os.environ.get("OOT_POSE_SKELETON", "oot_skeleton.json")
SKELETON = json.loads((HERE.parent / "work" / SKELETON_FILE).read_text())
N = len(SKELETON)
PARENT = np.array([j["parent"] for j in SKELETON])
BIND_WORLD = np.array([np.array(j["world"]) for j in SKELETON])  # 4x4, column vectors (Collada)
STRIDE = 96


def control():
    spec = importlib.util.spec_from_file_location("longshot_control", HERE / "longshot_control.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.Control()


def read_records(c, addr: int) -> np.ndarray:
    r = c.call("mem_read", addr=addr, size=STRIDE * N, format="hex")
    if not r.get("ok"):
        raise OSError(r.get("message"))
    return np.frombuffer(bytes.fromhex(r["data"]), dtype="<f4").reshape(N, 24).astype(np.float64)


def local_matrices(rec: np.ndarray, transpose: bool) -> np.ndarray:
    """4x4 local matrices (column-vector convention). transpose picks how the stored rows are read."""
    M = np.tile(np.eye(4), (len(rec), 1, 1))
    R = rec[:, [0, 1, 2, 4, 5, 6, 8, 9, 10]].reshape(-1, 3, 3)
    if transpose:
        R = np.transpose(R, (0, 2, 1))
    S = rec[:, 20:23]
    M[:, :3, :3] = R * S[:, None, :]
    M[:, :3, 3] = rec[:, 12:15]
    return M


def compose(local: np.ndarray) -> np.ndarray:
    world = np.zeros_like(local)
    for i in range(len(local)):
        p = PARENT[i]
        world[i] = local[i] if p < 0 else world[p] @ local[i]
    return world


def check(addr: int):
    c = control()
    rec = read_records(c, addr)
    bind_len = np.array([np.linalg.norm(BIND_WORLD[i, :3, 3] - BIND_WORLD[PARENT[i], :3, 3]) if PARENT[i] >= 0 else 0
                         for i in range(N)])
    for transpose in (False, True):
        W = compose(local_matrices(rec, transpose))
        T = W[:, :3, 3]
        lens = np.array([np.linalg.norm(T[i] - T[PARENT[i]]) if PARENT[i] >= 0 else 0 for i in range(N)])
        err = np.abs(lens - bind_len)
        head = [j for j in range(N) if SKELETON[j]["name"] == "Head"]
        print(f"rows read {'transposed' if transpose else 'as stored'}: height {T[:, 1].min():.3f}..{T[:, 1].max():.3f} m; "
              f"bone length error median {np.median(err):.4f} m, 95% {np.percentile(err, 95):.4f} m; "
              f"head at {np.round(T[head[0]], 3) if head else '?'}")


BIND_LEN = np.array([np.linalg.norm(BIND_WORLD[i, :3, 3] - BIND_WORLD[PARENT[i], :3, 3]) if PARENT[i] >= 0 else 0.0
                     for i in range(N)])
BIND_LOCAL_R = np.array([np.array(j["local"])[:3, :3] for j in SKELETON])
# The longest bones make a cheap first test. Not the joints hanging off the root (Skl_Root, Weapon_Root): their offset
# is the animation's root motion (the pelvis bobs), so its length is not the bind length.
_DEPTH = np.zeros(N, dtype=int)
for _i in range(N):
    _DEPTH[_i] = 0 if PARENT[_i] < 0 else _DEPTH[PARENT[_i]] + 1
QUICK = [int(j) for j in np.argsort(-BIND_LEN) if _DEPTH[j] >= 3 and not SKELETON[j]["name"].startswith("Ph_")][:8]
ADDR_CACHE = HERE.parent / "work" / "bridge" / ("pose_addr.txt" if SKELETON_FILE == "oot_skeleton.json"
                                                else f"pose_addr_{Path(SKELETON_FILE).stem}.txt")


USED = [0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 20, 21, 22]


def plausible(rec: np.ndarray) -> bool:
    """rec: (N, 24) floats. Bone lengths match the skeleton, scales near 1, rotations orthonormal."""
    tl = np.linalg.norm(rec[:, 12:15], axis=1)
    # only the fields a pose uses (rotation 0-2/4-6/8-10, translation 12-14, scale 20-22): after an age switch the
    # remake leaves NaN in the padding (columns 17-19; seen 2026-11-26), and the array was rejected for it - Link's pose
    # was never found again after switching ages
    if not np.isfinite(rec[:, USED]).all() or np.median(np.abs(tl - BIND_LEN)) > 0.005:
        return False
    if np.percentile(np.abs(rec[:, 20:23] - 1), 90) > 0.2:
        return False
    R = rec[:, [0, 1, 2, 4, 5, 6, 8, 9, 10]].reshape(-1, 3, 3)
    err = np.abs(R @ np.transpose(R, (0, 2, 1)) - np.eye(3)).max(axis=(1, 2))
    return bool(np.percentile(err, 90) < 0.02)


def bind_distance(rec: np.ndarray) -> float:
    """How far the pose's rotations are from the bind pose (0 for a static bind copy)."""
    R = np.transpose(rec[:, [0, 1, 2, 4, 5, 6, 8, 9, 10]].reshape(-1, 3, 3), (0, 2, 1))
    return float(np.abs(R - BIND_LOCAL_R).mean())


def _candidates(f: np.ndarray) -> list[int]:
    """Float offsets (multiples of 4 = 16-byte aligned) in f where a plausible pose array starts."""
    out = []
    for r in range(6):  # a 96-byte record holds 6 16-byte steps
        m = (len(f) - 4 * r) // 24
        if m < N:
            continue
        rows = f[4 * r:4 * r + 24 * m].reshape(m, 24)
        with np.errstate(all="ignore"):
            tn = np.linalg.norm(rows[:, 12:15].astype(np.float64), axis=1)
        ok = np.ones(m - N + 1, dtype=bool)
        for j in QUICK:
            ok &= np.abs(tn[j:j + m - N + 1] - BIND_LEN[j]) < 0.01
        for k in np.nonzero(ok)[0]:
            rec = rows[k:k + N].astype(np.float64)
            if plausible(rec):
                out.append(4 * r + 24 * int(k))
    return out


def find_pose(c, centre: int = 0x1051500000, span_mib: int = 64, log=print) -> int | None:
    """Find Link's live local-pose array by shape: N consecutive 96-byte records that rebuild the skeleton's bone
    lengths. Several copies can match (static bind poses); the live one differs from the bind pose and moves."""
    import base64
    import time
    hint = None
    try:
        hint = int(ADDR_CACHE.read_text().strip(), 0)
    except (OSError, ValueError):
        pass
    if hint and check_live(c, hint):
        return hint
    mib = 1 << 20
    step = mib - STRIDE * N - 64  # chunks overlap by one array, so none is cut in two
    order = [0]
    for k in range(1, int(span_mib * mib / step) + 1):
        order += [k, -k]
    t0 = time.perf_counter()
    found = []
    for k in order:
        base = centre + k * step
        r = c.call("mem_read", addr=base, size=mib, format="base64")
        if not r.get("ok"):
            continue
        f = np.frombuffer(base64.b64decode(r["data"]), dtype="<f4")
        for off in _candidates(f):
            a = base + off * 4
            if a not in found:
                found.append(a)
        live = [a for a in found if check_live(c, a)]
        if live:
            a = live[0]
            ADDR_CACHE.parent.mkdir(parents=True, exist_ok=True)
            ADDR_CACHE.write_text(hex(a))
            log(f"pose array at guest {a:#x} ({time.perf_counter() - t0:.1f} s, {len(found)} shape matches)")
            return a
    log(f"pose array not found ({time.perf_counter() - t0:.1f} s, {len(found)} static shape matches)")
    return None


def check_live(c, addr: int) -> bool:
    """Plausible, not the bind pose, and changing (Link's idle breathes) within a quarter second."""
    import time
    try:
        a = read_records(c, addr)
        if not plausible(a) or bind_distance(a) < 1e-4:
            return False
        for _ in range(8):
            time.sleep(0.04)
            b = read_records(c, addr)
            if not plausible(b):
                return False
            if np.abs(a[:, USED] - b[:, USED]).max() > 1e-6:  # not the NaN padding (NaN never compares)
                return True
    except OSError:
        return False
    return False


if __name__ == "__main__":
    if len(sys.argv) >= 2 and sys.argv[1] == "check":
        check(int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x105153F460)
    elif len(sys.argv) >= 2 and sys.argv[1] == "find":
        c = control()
        if len(sys.argv) > 2 and sys.argv[2] == "nocache":
            ADDR_CACHE.unlink(missing_ok=True)
        a = find_pose(c)
        print("pose array at", hex(a) if a else None)
    else:
        print(__doc__)
