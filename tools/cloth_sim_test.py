"""Offline copy of the Skyrim plugin's cloth spring sim (SimulateCloth), run on Link's live pose with the model
standing still. A stable sim settles; the in-game cap spun by itself while idle.

    python -I tools/cloth_sim_test.py [frames] [variant]
variant: "plugin" (as deployed), "fixed" (the candidate fix)
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("op", HERE / "oot_pose.py")
P = importlib.util.module_from_spec(spec)
spec.loader.exec_module(P)
NAMES = [j["name"] for j in P.SKELETON]
UNITS = 70.0
CLOTH_GROUPS = ("Cap", "HatFringe", "HatString", "Feather", "SkirtAdult", "Sleeve", "BackHair", "FrontHair",
                "SideHairAdult", "Earing", "Porch", "WaistBelt", "Belt")


def group(n):
    return "".join(ch for ch in n.split("_")[1] if not ch.isdigit()) if n.startswith("Ph_") else ""


def from_to(a, b):
    axis = np.cross(a, b)
    sn = np.linalg.norm(axis)
    cs = np.clip(a @ b, -1, 1)
    if sn < 1e-6:
        return np.eye(3)
    k = axis / sn
    K = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
    return np.eye(3) * cs + sn * K + (1 - cs) * np.outer(k, k)


def run(frames=600, variant="plugin", dt=1 / 60):
    c = P.control()
    rec = P.read_records(c, P.find_pose(c, log=lambda m: None))
    L = P.local_matrices(rec, transpose=True)
    L[:, :3, 3] *= UNITS
    bind = np.array([np.array(j["local"]) for j in P.SKELETON])
    bind[:, :3, 3] *= UNITS
    n = P.N
    at_rest = np.abs(L[:, :3, :3] - bind[:, :3, :3]).max(axis=(1, 2)) < 2e-4
    cloth = np.zeros(n, bool)
    tip = np.zeros((n, 3))
    for i, nm in enumerate(NAMES):
        if not nm.startswith("Ph_"):
            continue
        if variant != "plugin" and group(nm) not in CLOTH_GROUPS:
            continue
        kids = [k for k in range(i + 1, n) if P.PARENT[k] == i and np.linalg.norm(bind[k, :3, 3]) > 0.3]
        t = bind[kids[0], :3, 3] if kids else (bind[i, :3, :3].T @ bind[i, :3, 3])
        if np.linalg.norm(t) >= 0.3:
            tip[i] = t
            cloth[i] = True
    sim = cloth & at_rest
    print(f"{variant}: {sim.sum()} simulated bones: {sorted(set(group(NAMES[i]) for i in np.nonzero(sim)[0]))}")
    stiff, damp, grav = (10.0, 4.0, 0.5) if variant == "plugin" else (STIFF, DAMP, GRAV)
    pull = 1 - np.exp(-stiff * dt)
    keep = np.exp(-damp * dt)
    g = np.array([0, -9.81 * UNITS * grav * dt * dt, 0])  # OoT frame: Y up
    pt, prev = {}, {}
    worst, per = [], {}
    for f in range(frames):
        # root motion: idle, or (motion test) run forward 5 m/s for 1 s turning 180 deg in the last 0.3 s, then stop
        root = np.eye(4)
        if MOTION:
            tt = f * dt
            ang = np.pi * np.clip((tt - 0.7) / 0.3, 0, 1)
            root[:3, :3] = np.array([[np.cos(ang), 0, np.sin(ang)], [0, 1, 0], [-np.sin(ang), 0, np.cos(ang)]])
            root[2, 3] = 5.0 * UNITS * min(tt, 1.0)
        A = np.zeros((n, 4, 4))  # animated worlds
        W = np.zeros((n, 4, 4))  # final worlds
        dev = 0.0
        for i in range(n):
            pa = A[P.PARENT[i]] if P.PARENT[i] >= 0 else root
            pw = W[P.PARENT[i]] if P.PARENT[i] >= 0 else root
            a = pa @ L[i]
            A[i] = a
            local = L[i]
            if sim[i]:
                src = a if variant != "plugin" else pw @ L[i]  # independent: spring against the animated pose
                origin = src[:3, 3]
                target = src[:3, :3] @ tip[i] + origin
                rest = target - origin
                ln = np.linalg.norm(rest)
                if i not in pt:
                    pt[i] = target.copy(); prev[i] = target.copy()
                p, q = pt[i], prev[i]
                vel = (p - q) * keep
                prev[i] = p.copy()
                p = p + vel + (target - p) * pull + g
                d = p - origin
                dirn = d / np.linalg.norm(d)
                rd = rest / ln
                cs = rd @ dirn
                if variant != "plugin" and cs < np.cos(MAXANG):  # angle limit, speed dropped (as the plugin)
                    perp = dirn - rd * cs
                    dirn = rd * np.cos(MAXANG) + perp / max(np.linalg.norm(perp), 1e-9) * np.sin(MAXANG)
                    prev[i] = origin + dirn * ln
                p = origin + dirn * ln
                pt[i] = p
                Q = from_to(rest / ln, (p - origin) / ln)
                R = src[:3, :3] / np.linalg.norm(src[:3, 0])
                local = local.copy()
                local[:3, :3] = local[:3, :3] @ (R.T @ Q @ R)  # the world delta, expressed in the bone's frame
                ang = np.degrees(np.arccos(np.clip((rest / ln) @ ((p - origin) / ln), -1, 1)))
                dev = max(dev, ang)
                if f >= frames - 60:
                    per[group(NAMES[i])] = max(per.get(group(NAMES[i]), 0), ang)
            W[i] = pw @ local
        worst.append(dev)
    w = np.array(worst)
    print(f"  per-bone deviation: max {w.max():.1f} deg (frame {int(w.argmax())}), last 1 s max {w[-60:].max():.1f} deg, "
          f"last-1s swing {w[-60:].max() - w[-60:].min():.2f} deg")
    print("  last 1 s by group:", {k: round(float(v), 1) for k, v in sorted(per.items(), key=lambda t: -t[1])[:6]})


STIFF, DAMP, GRAV, MOTION, MAXANG = 20.0, 10.0, 0.25, False, np.radians(40)

if __name__ == "__main__":
    MOTION = len(sys.argv) > 3 and sys.argv[3] == "motion"
    run(int(sys.argv[1]) if len(sys.argv) > 1 else 600, sys.argv[2] if len(sys.argv) > 2 else "plugin")
