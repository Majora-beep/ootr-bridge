"""Offline twin of the plugin's OoT cloth solver (src/oot_cloth.inl), same steps and numbers, on the exported setup
(tools/export_oot_cloth.py). Checks it settles and stays bounded:
  idle  - bind pose, standing still for 3 s: how far each Ph_ bone drifts from rest, and whether it is still moving
  run   - the model runs forward at 6 m/s, then turns 180 degrees in 0.3 s and stops
Per step (fixed 1/60 s): skin the reference mesh from the body bones -> fixed particles take it -> verlet with gravity
and Havok's damping -> standard links, stretch links, local range (stay within the radius of the skinned reference
vertex), capsules/spheres on bones (per-particle masks) -> each Ph_ bone from its triangle.

    python -I tools/cloth_sim_oot.py [Adult|Child|Epona]
"""
from __future__ import annotations

import json
import math
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
STEP = 1.0 / 60.0
EXTRA_DAMPING = float(__import__("os").environ.get("CLOTH_EXTRA_DAMPING", "2.0"))  # INI ClothExtraDamping
SECONDS = float(__import__("os").environ.get("CLOTH_SECONDS", "3.0"))


class Cloth:
    def __init__(self, c, bind):
        self.c = c
        self.n = len(c["particles"])
        self.rest = np.array([p["p"] for p in c["particles"]])
        self.im = np.array([0.0 if p["fixed"] else p["im"] for p in c["particles"]])
        self.rad = np.array([p["r"] for p in c["particles"]])
        self.vert = [p["v"] for p in c["particles"]]
        self.fixed = [i for i, p in enumerate(c["particles"]) if p["fixed"]]
        self.mask = [p["mask"] for p in c["particles"]]
        self.fric = np.array([p.get("f", 0.0) for p in c["particles"]])
        self.g = np.array(c["gravity"])
        self.damp = c["damping"]
        self.x = None
        self.prev = None
        self.bind = bind

    def skin(self, world):  # world: name -> 4x4 (model->world already applied)
        out = []
        for infl in self.c["skin"]:
            p = np.zeros(3)
            for bn, w, loc in infl:
                p += w * (world[bn] @ np.append(loc, 1.0))[:3]
            out.append(p)
        return np.array(out) if out else np.zeros((0, 3))

    def step(self, world, dt):
        S = self.skin(world)
        if self.x is None:
            # start from the rest shape carried by the current skin (model rest -> world via the first fixed vertex's bone)
            self.x = np.array([S[v] for v in self.vert])
            self.prev = self.x.copy()
        # verlet
        keep = (1.0 - self.damp) ** dt if self.damp < 1 else 0.0
        keep *= math.exp(-EXTRA_DAMPING * dt)  # the plugin's ClothExtraDamping on top of Havok's
        vel = (self.x - self.prev) * keep
        self.prev = self.x.copy()
        moving = self.im > 0
        self.x[moving] += vel[moving] + self.g * dt * dt
        for i in self.fixed:
            self.x[i] = S[self.vert[i]]
            self.prev[i] = self.x[i]
        # constraints in Havok's own order for this cloth (constraintExecution; one solve iteration)
        for kind in self.c.get("order", ["ranges", "links", "stretch", "collide"]):
            if kind == "links":
                # standard links: Havok stores stiffness / (invMassA + invMassB): each end moves by k * its inverse mass
                for a, b, rest, k in self.c["links"]:
                    self._link(a, b, rest, rest, k, k)
            elif kind == "bendlinks":  # keep the distance within [min, max], same stiffness storage
                for a, b, mn, mx, kb, ks in self.c["bendlinks"]:
                    self._link(a, b, mn, mx, kb, ks)
            elif kind == "stretch":  # plain stiffness, only when longer than rest
                for a, b, rest, k in self.c["stretch"]:
                    wa, wb = self.im[a], self.im[b]
                    if wa + wb > 0:
                        self._link(a, b, -1.0, rest, 0.0, k / (wa + wb))
            elif kind == "ranges":
                for p, v, radius, k in self.c["ranges"]:
                    if self.im[p] == 0:
                        continue
                    d = self.x[p] - S[v]
                    l = np.linalg.norm(d)
                    if l > radius:
                        self.x[p] = S[v] + d * (1.0 - k * (1.0 - radius / l))
            elif kind == "collide":
                self._collide(world)

    def _collide(self, world):
        for si, sh in enumerate(self.c["shapes"]):
            if not sh["on"]:
                continue
            M = world[sh["bone"]]
            A = (M @ np.append(sh["a"], 1.0))[:3]
            B = (M @ np.append(sh["b"], 1.0))[:3]
            ab = B - A
            L2 = float(ab @ ab)
            for i in range(self.n):
                if self.im[i] == 0 or (self.mask[i] >= 0 and not (self.mask[i] >> si) & 1):
                    continue
                t = 0.0 if L2 < 1e-12 else min(1.0, max(0.0, float((self.x[i] - A) @ ab) / L2))
                q = A + ab * t
                d = self.x[i] - q
                l = np.linalg.norm(d)
                r = sh["r"] + self.rad[i]
                if 1e-9 < l < r:
                    nrm = d / l
                    self.x[i] = q + nrm * r
                    # friction: lose that share of the sliding speed along the surface
                    v = self.x[i] - self.prev[i]
                    vt = v - nrm * float(v @ nrm)
                    self.prev[i] += vt * self.fric[i]

    def _link(self, a, b, mn, mx, k_short, k_long):
        """Distance a-b kept within [mn, mx]; stiffness stored divided by (invMassA + invMassB) as Havok does."""
        wa, wb = self.im[a], self.im[b]
        if wa + wb == 0:
            return
        d = self.x[b] - self.x[a]
        l = np.linalg.norm(d)
        if l < 1e-9:
            return
        if l > mx:
            k, target = k_long, mx
        elif l < mn:
            k, target = k_short, mn
        else:
            return
        corr = d * ((l - target) / l)
        self.x[a] += corr * (k * wa)
        self.x[b] -= corr * (k * wb)

    def bones(self, inv_root):
        """Ph_ bone model-space matrices from the triangles (particles taken back to model space)."""
        out = {}
        xm = (inv_root[:3, :3] @ self.x.T).T + inv_root[:3, 3]
        for bd in self.c["bones"]:
            a, b, c3 = (xm[i] for i in bd["tri"])
            cen = (a + b + c3) / 3
            F = np.eye(4)
            F[:3, 0], F[:3, 1], F[:3, 2], F[:3, 3] = a - cen, b - cen, np.cross(a - cen, b - cen), cen
            G = F @ np.array(bd["local"])
            U, _, Vt = np.linalg.svd(G[:3, :3])
            R = U @ Vt
            if np.linalg.det(R) < 0:
                U[:, -1] *= -1
                R = U @ Vt
            M = np.eye(4)
            M[:3, :3], M[:3, 3] = R, G[:3, 3]
            out[bd["bone"]] = M
        return out


def angle(Ra, Rb):
    c = (np.trace(Ra.T @ Rb) - 1) / 2
    return math.degrees(math.acos(max(-1.0, min(1.0, c))))


def run(age, motion):
    setup = json.loads((ROOT / "mod" / "SKSE" / "Plugins" / f"OoTBridgeCloth_{age}.json").read_text())
    if age == "Epona":  # her bind pose from her DAE (tools/export_epona_nif.py)
        import importlib.util
        spec = importlib.util.spec_from_file_location("eponanif", ROOT / "tools" / "export_epona_nif.py")
        E = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(E)
        E.NV.DAE = E.DAE
        bind = {j["name"]: np.array(j["world"]) for j in E.NV.joints()}
    else:
        skel = json.loads((ROOT / "work" / ("oot_skeleton.json" if age == "Adult" else "oot_skeleton_child.json")).read_text())
        bind = {j["name"]: np.array(j["world"]) for j in skel}
    cloths = [Cloth(c, bind) for c in setup["cloths"]]
    T = SECONDS
    peak = {}
    last = {}
    t = 0.0
    yaw = 0.0
    pos = np.zeros(3)
    while t < T:
        if motion == "run":
            if t < 1.2:
                pos = pos + np.array([0, 0, 6.0]) * STEP
            elif t < 1.5:
                yaw += math.pi * STEP / 0.3
                pos = pos + np.array([math.sin(yaw), 0, math.cos(yaw)]) * 6.0 * STEP
        root = np.eye(4)
        c, s = math.cos(yaw), math.sin(yaw)
        root[:3, :3] = [[c, 0, s], [0, 1, 0], [-s, 0, c]]
        root[:3, 3] = pos
        world = {n: root @ m for n, m in bind.items()}
        inv_root = np.linalg.inv(root)
        for cl in cloths:
            cl.step(world, STEP)
            for bn, M in cl.bones(inv_root).items():
                world[bn] = root @ M  # later pieces (skirt after belt) see this one's result
                a = angle(bind[bn][:3, :3], M[:3, :3])
                peak[bn] = max(peak.get(bn, 0.0), a)
                if t > T - 0.5:
                    last.setdefault(bn, []).append(a)
        t += STEP
    groups = {}
    for bn in peak:
        g = bn.replace("Ph_", "").split("_")[0]
        swing = max(last[bn]) - min(last[bn])
        groups.setdefault(g, []).append((peak[bn], last[bn][-1], swing))
    print(f"{age} {motion}: per group: peak / final angle from rest (deg), swing over the last 0.5 s")
    for g, v in sorted(groups.items()):
        print(f"  {g:14} peak {max(x[0] for x in v):6.1f}  final {max(x[1] for x in v):6.1f}  swing {max(x[2] for x in v):5.2f}")


if __name__ == "__main__":
    age = sys.argv[1] if len(sys.argv) > 1 else "Adult"
    run(age, "idle")
    run(age, "run")
