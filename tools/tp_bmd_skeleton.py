"""Read a Twilight Princess model archive (Yaz0 RARC) and dump each BMD/BDL's skeleton: joint names, parents
(from INF1's hierarchy) and bind transforms (JNT1 scale / rotation / translation), as JSON.

Used for the Dusklight adapter's retargeting (docs/DUSKLIGHT_PLAN.md "TP Link's own model"): OoT Link's pose is
mapped onto TP Link's skeleton by joint name.

    python -I tools/tp_bmd_skeleton.py <archive.arc> [--list] [--out skeleton.json] [--model al.bmd]
"""
from __future__ import annotations

import json
import math
import struct
import sys
from pathlib import Path


def yaz0(data: bytes) -> bytes:
    if data[:4] != b"Yaz0":
        return data
    size = struct.unpack_from(">I", data, 4)[0]
    out = bytearray()
    src = 16
    while len(out) < size:
        code = data[src]
        src += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if code & (0x80 >> bit):
                out.append(data[src])
                src += 1
            else:
                b1, b2 = data[src], data[src + 1]
                src += 2
                dist = ((b1 & 0x0F) << 8 | b2) + 1
                n = b1 >> 4
                if n == 0:
                    n = data[src] + 0x12
                    src += 1
                else:
                    n += 2
                start = len(out) - dist
                for k in range(n):
                    out.append(out[start + k])
    return bytes(out)


def rarc_files(data: bytes) -> dict[str, bytes]:
    """name -> bytes for every file in a RARC (flat; directories ignored)."""
    assert data[:4] == b"RARC", "not a RARC archive"
    data_off = struct.unpack_from(">I", data, 0x0C)[0] + 0x20
    info = 0x20
    num_nodes, node_off, num_entries, entry_off, _str_size, str_off = struct.unpack_from(">IIIIII", data, info)
    node_off += info
    entry_off += info
    str_off += info
    files = {}
    for i in range(num_entries):
        e = entry_off + i * 0x14
        _fid, _hash, ftype, name_off, d_off, d_size = struct.unpack_from(">HHHHII", data, e)
        name = data[str_off + name_off:data.index(b"\0", str_off + name_off)].decode("ascii", "replace")
        if ftype & 0x0200 or name in (".", ".."):  # directory
            continue
        files[name] = data[data_off + d_off:data_off + d_off + d_size]
    return files


def sections(bmd: bytes) -> dict[str, int]:
    out = {}
    off = 0x20
    count = struct.unpack_from(">I", bmd, 0x0C)[0]
    for _ in range(count):
        tag = bmd[off:off + 4].decode("ascii")
        size = struct.unpack_from(">I", bmd, off + 4)[0]
        out[tag] = off
        off += size
    return out


def name_table(buf: bytes, off: int) -> list[str]:
    n = struct.unpack_from(">H", buf, off)[0]
    names = []
    for i in range(n):
        _h, so = struct.unpack_from(">HH", buf, off + 4 + i * 4)
        end = buf.index(b"\0", off + so)
        names.append(buf[off + so:end].decode("shift_jis", "replace"))
    return names


def skeleton(bmd: bytes) -> list[dict]:
    sec = sections(bmd)
    j = sec["JNT1"]
    count = struct.unpack_from(">H", bmd, j + 8)[0]
    data_off, remap_off, names_off = struct.unpack_from(">III", bmd, j + 0x0C)
    names = name_table(bmd, j + names_off)
    joints = []
    for i in range(count):
        idx = struct.unpack_from(">H", bmd, j + remap_off + i * 2)[0]
        e = j + data_off + idx * 0x40
        sx, sy, sz = struct.unpack_from(">fff", bmd, e + 4)
        rx, ry, rz = struct.unpack_from(">hhh", bmd, e + 0x10)
        tx, ty, tz = struct.unpack_from(">fff", bmd, e + 0x18)
        joints.append({"name": names[i], "parent": -1, "scale": [sx, sy, sz],
                       "rot_deg": [r * 180.0 / 32768.0 for r in (rx, ry, rz)], "pos": [tx, ty, tz]})
    # INF1 hierarchy: 0x01 open child level, 0x02 close, 0x10 joint, 0x11 material, 0x12 shape, 0x00 end
    inf = sec["INF1"]
    hier_off = struct.unpack_from(">I", bmd, inf + 0x14)[0]
    p = inf + hier_off
    stack, last = [-1], -1
    while True:
        typ, val = struct.unpack_from(">HH", bmd, p)
        p += 4
        if typ == 0x00:
            break
        if typ == 0x01:
            stack.append(last)
        elif typ == 0x02:
            stack.pop()
        elif typ == 0x10:
            joints[val]["parent"] = stack[-1]
            last = val
    return joints


def world(joints: list[dict]) -> list[list[list[float]]]:
    """Bind world matrices (3x4, column vectors), J3D order: R = Rz * Ry * Rx (J3DGetTransformMtx)."""
    out = []
    for jt in joints:
        rx, ry, rz = (math.radians(a) for a in jt["rot_deg"])
        cx, sx, cy, sy, cz, sz = math.cos(rx), math.sin(rx), math.cos(ry), math.sin(ry), math.cos(rz), math.sin(rz)
        r = [[cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz],
             [cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz],
             [-sy, sx * cy, cx * cy]]
        s = jt["scale"]
        loc = [[r[i][0] * s[0], r[i][1] * s[1], r[i][2] * s[2], jt["pos"][i]] for i in range(3)]
        if jt["parent"] < 0:
            out.append(loc)
            continue
        pw = out[jt["parent"]]
        m = [[sum(pw[i][k] * loc[k][c] for k in range(3)) + (pw[i][3] if c == 3 else 0.0) for c in range(4)]
             for i in range(3)]
        out.append(m)
    return out


def main() -> None:
    arc = Path(sys.argv[1])
    files = rarc_files(yaz0(arc.read_bytes()))
    models = {n: b for n, b in files.items() if n.lower().endswith((".bmd", ".bdl"))}
    if "--list" in sys.argv:
        for n in sorted(files):
            print(f"{n:28s} {len(files[n]):9d}")
        return
    want = next((sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--model"), None)
    result = {}
    for n, b in sorted(models.items()):
        if want and n != want:
            continue
        joints = skeleton(b)
        w = world(joints)
        for jt, m in zip(joints, w):
            jt["world"] = m
        result[n] = joints
        print(f"{n}: {len(joints)} joints")
        for i, jt in enumerate(joints):
            print(f"  {i:3d} {jt['name']:18s} parent {jt['parent']:3d}  pos {[round(v, 1) for v in jt['pos']]}  "
                  f"rot {[round(v, 1) for v in jt['rot_deg']]}  world {[round(jt["world"][k][3], 1) for k in range(3)]}"
                  if "--quiet" not in sys.argv else "", end="\n" if "--quiet" not in sys.argv else "")
    out = next((sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--out"), None)
    if out:
        Path(out).write_text(json.dumps(result, indent=1))
        print("wrote", out)


if __name__ == "__main__":
    main()
