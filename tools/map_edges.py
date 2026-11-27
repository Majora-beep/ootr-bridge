"""Map where the OoTBridge Safe Field actually voids Link out: drive outward from the spawn in 8 directions.

2026-11-23: in a clean session (no memory experiments) the autopilot walked through every earlier "interior" fall
spot without falling; those came from my memory writes. The "south edge" was the old water-map pit (fixed). The
west edge (around x -300 .. -340) is real. This runs Link from the spawn toward a point REACH metres away in each
direction (autopilot.goto), records where an event (void-out) starts, waits for the respawn, and goes back to the
spawn. After the first void-out it narrows down Link's life address (autopilot lifefind) and refills it.

    python -I tools/map_edges.py [reach_m]          (default 600)
Output: work/bridge/edges.json
"""
from __future__ import annotations

import importlib.util
import json
import math
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("ap", HERE / "autopilot.py")
AP = importlib.util.module_from_spec(spec)
spec.loader.exec_module(AP)
SPAWN = (110.7, 90.6)


def main():
    reach = float(sys.argv[1]) if len(sys.argv) > 1 else 600.0
    c = AP.LC.Control()
    results = []
    life_found = (AP.WORK / "life_addr.txt").exists()
    for k in range(8):
        ang = math.radians(45 * k)
        tx, tz = SPAWN[0] + reach * math.sin(ang), SPAWN[1] + reach * math.cos(ang)
        AP.goto(c, *SPAWN, timeout=300)
        res, tr = AP.goto(c, tx, tz, timeout=330)
        last = tr[-1]
        row = {"direction_deg": 45 * k, "target": [round(tx, 1), round(tz, 1)], "result": res,
               "at": [last[1], last[2], last[3]], "dist_from_spawn": round(math.hypot(last[1] - SPAWN[0],
                                                                                    last[3] - SPAWN[1]), 1),
               "path_tail": [t[1:4] for t in tr[-6:]]}
        results.append(row)
        print(f"{45 * k:3d} deg: {res} at ({last[1]:.1f}, {last[2]:.1f}, {last[3]:.1f}), "
              f"{row['dist_from_spawn']} m from the spawn", flush=True)
        if res == "event":
            time.sleep(10)          # let the respawn finish
            if not life_found:
                AP.lifefind(c)
                life_found = (AP.WORK / "life_addr.txt").exists()
            if life_found:
                AP.refill(c)
        (AP.WORK / "edges.json").write_text(json.dumps(results, indent=1))
    AP.goto(c, *SPAWN, timeout=300)


if __name__ == "__main__":
    main()
