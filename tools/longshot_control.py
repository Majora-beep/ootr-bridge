"""Client for Longshot's built-in control bridge (\\\\.\\pipe\\longshot-control-<name>, JSON requests).

Enable it in the game folder's longshot_env.txt:  HOS_CONTROL=ootbridge  and  HOS_CONTROL_MEM=ro  (or rw).
The pipe admits only this Windows user; no network.

    python -I tools/longshot_control.py status
    python -I tools/longshot_control.py raw '{"cmd":"status"}'
    python -I tools/longshot_control.py bgtest 10        # status once a second for 10 s: is the game advancing?
    python -I tools/longshot_control.py read 0x100743bd2c 12

Seen in longshot.exe v3.0.0 (no docs/control.md shipped): cmds status, press, stick, sequence, release, saves,
teleport, age, shot, wait, option_get, option_set, subscribe, unsubscribe, quit, relaunch, mem_read, mem_read_many,
mem_write, symbols. Replies carry "id", "ok", "frame".
"""
from __future__ import annotations

import json
import struct
import sys
import time

PIPE = r"\\.\pipe\ootbridge"  # HOS_CONTROL=<name> serves \\.\pipe\<name> (seen: "listening on ootbridge")


class Control:
    def __init__(self, pipe: str = PIPE):
        self.f = open(pipe, "r+b", buffering=0)
        self.next_id = 1
        self._buf = bytearray()

    def call(self, cmd: str, **args) -> dict:
        rid = self.next_id
        self.next_id += 1
        req = {"id": rid, "cmd": cmd, **args}
        self.f.write((json.dumps(req) + "\n").encode())
        return self._read_reply(rid)

    def raw(self, text: str) -> str:
        self.f.write((text.strip() + "\n").encode())
        return self._read_line()

    def _read_line(self) -> str:
        # Read in chunks (a pipe read returns whatever has arrived); one byte at a time starved other threads.
        while True:
            i = self._buf.find(b"\n")
            if i >= 0:
                line = bytes(self._buf[:i])
                del self._buf[: i + 1]
                return line.decode()
            chunk = self.f.read(1 << 16)
            if not chunk:
                raise EOFError("pipe closed")
            self._buf += chunk

    def _read_reply(self, rid: int) -> dict:
        while True:
            msg = json.loads(self._read_line())
            if msg.get("id") == rid:
                return msg
            # events from subscriptions arrive interleaved; ignore here


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    c = Control()
    what = sys.argv[1]
    if what == "status":
        print(json.dumps(c.call("status"), indent=1))
    elif what == "raw":
        print(c.raw(sys.argv[2]))
    elif what == "read":
        addr = int(sys.argv[2], 0)
        size = int(sys.argv[3], 0) if len(sys.argv) > 3 else 12
        r = c.call("mem_read", addr=addr, size=size, format="hex")
        print(json.dumps(r))
        if r.get("ok") and size % 4 == 0:
            data = bytes.fromhex(r["data"])
            print("floats:", [round(x, 3) for x in struct.unpack(f"<{size // 4}f", data)])
    elif what == "bgtest":
        secs = int(sys.argv[2]) if len(sys.argv) > 2 else 10
        last = None
        for _ in range(secs):
            s = c.call("status")
            frame = s.get("frame")
            step = None if last is None or frame is None else frame - last
            last = frame
            print(f"{time.strftime('%H:%M:%S')} frame={frame} (+{step}) fps={s.get('fps')} state={s.get('state')} "
                  f"stalled={s.get('stalled')} window={s.get('window')}", flush=True)
            time.sleep(1.0)
    elif what == "streamtest":
        # how fast do "oot" events arrive, and how long does a status round trip take?
        c.f.write(b'{"id":"s","cmd":"subscribe","events":["oot"],"every":1}\n')
        t0 = time.perf_counter()
        n = 0
        while time.perf_counter() - t0 < 3:
            m = json.loads(c._read_line())
            n += 1
            if n <= 3 or m.get("id"):
                print(json.dumps(m)[:400])
        print("messages in 3 s:", n)
        c.f.write(b'{"id":"u","cmd":"unsubscribe","events":["oot"]}\n')
        while json.loads(c._read_line()).get("id") != "u":
            pass
        lat = []
        for _ in range(30):
            t = time.perf_counter()
            c.call("status")
            lat.append((time.perf_counter() - t) * 1000)
        lat.sort()
        print(f"status round trip ms: min {lat[0]:.2f} median {lat[15]:.2f} max {lat[-1]:.2f}")
    else:
        print(json.dumps(c.call(what), indent=1))


if __name__ == "__main__":
    main()
