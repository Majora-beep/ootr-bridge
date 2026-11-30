"""Skyrim's world map drawn in the OoT remake's style, for the bridge menu's Map tab (src/menu_ui.inl).

User, 2026-11-30: "can you resdesign skyrims map in OOT style and add it to a menu tab in our custom back menu?"
The remake's world map (exported/UI_Common/MapTexWorldAll_00) is a hand-inked tapestry on ochre parchment: hatched ink
mountains, round ink trees, pale winding roads, dark teal water with wave strokes, olive land. This draws Skyrim
(Tamriel worldspace) the same way from the user's own Skyrim.esm:
  - land / water: every exterior cell's LAND heights (VHGT) against its water height (CELL XCLW, else the world's)
  - ground: each quadrant's base texture (LAND BTXT -> LTEX editor id: snow, tundra, forest, marsh, rock, volcanic...)
  - roads: the road textures painted on as layers (LAND ATXT + VTXT opacities)
  - places: map markers (REFR of the MapMarker static with XMRK: name, type) - cities and towns drawn on the map; all of
    them listed for the plugin, which shows the ones the player has found

    python -I tools/make_skyrim_map.py [--extract] [--preview]
in:  <Skyrim Data>/Skyrim.esm (tools/ootr_paths.py skyrim_data()), exported/UI_Common/MapTexWorldAll_00.png (parchment)
out: mod/textures/oot/ui/skyrim_map.dds       the map, B8G8R8A8 premultiplied
     mod/SKSE/Plugins/OoTBridgeMap.txt        the map's world rectangle and the map markers (form id, type, x, y, name)
     work/map/cache.npz                       the extracted data (--extract redoes it)
     work/map/skyrim_map_preview.png          (--preview)
Game-derived (built from the user's own files): stays out of git.
"""
from __future__ import annotations

import importlib.util
import json
import math
import struct
import sys
import zlib
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))
import esp_lib as L  # noqa: E402

WORK = ROOT / "work" / "map"
OUT_DIR = ROOT / "mod" / "textures" / "oot" / "ui"   # map_<name>.dds
OUT_CFG = ROOT / "mod" / "SKSE" / "Plugins" / "OoTBridgeMap.txt"
REMAKE_MAP = ROOT / "exported" / "UI_Common" / "MapTexWorldAll_00.png"
TAMRIEL = 0x3C
MAPMARKER = 0x10
CELL_UNITS = 4096.0
PX_PER_CELL = 32  # one LAND vertex step per pixel (33 vertices, the last shared with the next cell)


def _paths():
    spec = importlib.util.spec_from_file_location("ootr_paths", TOOLS / "ootr_paths.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


# ------------------------------------------------------------------------------------------------ extraction
# The worldspaces with a map of their own (user, 2026-11-30: "dont forget solestheim and the other DLC areas it should
# also swap to those maps when it needs to"): name, plugin, WRLD editor id, cells shown (None: every cell with land).
# Worldspaces that borrow their parent's map (the walled cities: WRLD PNAM "use map data") use the parent's.
# view: cells (x0, x1, y0, y1), or "markers" (round its map markers: Solstheim's worldspace also holds the stretch of
# Skyrim's coast seen from the island), or None (its real land); water False: none drawn (the Soul Cairn's void);
# tint: a colour cast over the land
WORLDS = [
    ("tamriel", "Skyrim.esm", "Tamriel", {"view": (-50, 58, -34, 47)}),
    ("blackreach", "Skyrim.esm", "Blackreach", {"view": (-7, 7, -8, 12)}),  # the cavern's whole grid
    ("forgottenvale", "Dawnguard.esm", "DLC01FalmerValley", {}),
    ("soulcairn", "Dawnguard.esm", "DLC01SoulCairn", {"view": (-18, 30, -19, 14), "water": False, "tint": (0.78, 0.72, 0.9)}),
    ("solstheim", "Dragonborn.esm", "DLC2SolstheimWorld", {"view": "markers"}),
]
MASTER_FILES = ["Skyrim.esm", "Update.esm", "Dawnguard.esm", "Dragonborn.esm"]


def masters_of(data) -> list[str]:
    hs = struct.unpack_from("<I", data, 4)[0]
    return [v[:-1].decode("cp1252") for s, v in L.subrecords(bytes(data[24:24 + hs])) if s == b"MAST"]


def resolver(plugin: str, masters: list[str]):
    """fid in this plugin -> (defining plugin, local id)."""
    def res(fid: int) -> tuple[str, int]:
        idx = fid >> 24
        return (masters[idx] if idx < len(masters) else plugin, fid & 0xFFFFFF)
    return res


_global: dict = {}


def global_tables(data_dir: Path) -> tuple[dict, set]:
    """Every land texture's editor id and every road chunk static, across the masters, keyed (plugin, local id)."""
    if _global:
        return _global["ltex"], _global["roads"]
    ltex, roads = {}, set()
    for f in MASTER_FILES:
        p = data_dir / f
        if not p.exists():
            continue
        data = memoryview(p.read_bytes())
        res = resolver(f, masters_of(data))
        for sig, flags, fid, head, body in L.iter_records(data, {b"LTEX", b"STAT"}):
            e = L.edid(L.subrecords(body))
            if sig == b"LTEX":
                ltex[res(fid)] = e
            elif "roadchunk" in e.lower():
                roads.add(res(fid))
    _global.update(ltex=ltex, roads=roads)
    return ltex, roads


def extract_world(name: str, plugin: str, world_edid: str) -> bool:
    data_dir = _paths().skyrim_data()
    path = data_dir / plugin
    if not path.exists():
        print(f"{name}: {plugin} not found, skipped")
        return False
    ltex, road_stats = global_tables(data_dir)
    print(f"{name}: reading {path.name} for {world_edid} ...")
    data = memoryview(path.read_bytes())
    res = resolver(plugin, masters_of(data))
    cells: dict[tuple[int, int], dict] = {}
    markers, road_pts = [], []
    world, target, world_water, cell = None, None, -14000.0, None
    tex_names: list[str] = [""]  # index 0 = no texture
    tex_index: dict = {}

    def tex_id(fid: int) -> int:
        key = res(fid)
        if key not in tex_index:
            tex_index[key] = len(tex_names)
            tex_names.append(ltex.get(key, ""))
        return tex_index[key]

    for sig, flags, fid, head, body in L.iter_records(data, {b"WRLD", b"CELL", b"LAND", b"REFR"}):
        if sig == b"WRLD":
            subs = L.subrecords(body)
            world = fid
            if L.edid(subs) == world_edid:
                target = fid
                for s, v in subs:
                    if s == b"DNAM" and len(v) >= 8:
                        world_water = struct.unpack_from("<f", v, 4)[0]
            continue
        if target is None or world != target:
            continue
        if sig == b"CELL":
            cell = None
            subs = L.subrecords(body)
            xy = next((v for s, v in subs if s == b"XCLC"), None)
            if xy is None:
                continue  # the persistent cell
            x, y = struct.unpack_from("<ii", xy, 0)
            water = next((struct.unpack_from("<f", v, 0)[0] for s, v in subs if s == b"XCLW"), None)
            cell = (x, y)
            cells.setdefault(cell, {})["water"] = water
        elif sig == b"LAND" and cell is not None:
            c = cells.setdefault(cell, {})
            base = [0, 0, 0, 0]
            roads = np.zeros((4, 17, 17), np.float32)
            pending = None
            for s, v in L.subrecords(body):
                if s == b"VHGT":
                    off = struct.unpack_from("<f", v, 0)[0]
                    d = np.frombuffer(v[4:4 + 1089], np.int8).astype(np.float32).reshape(33, 33)
                    rows = off + np.cumsum(d[:, 0])
                    hh = rows[:, None] + np.concatenate([np.zeros((33, 1)), np.cumsum(d[:, 1:], axis=1)], axis=1)
                    c["h"] = (hh * 8.0).astype(np.float32)
                elif s == b"BTXT":
                    tex, quad = struct.unpack_from("<IB", v, 0)
                    base[quad & 3] = tex_id(tex)
                elif s == b"ATXT":
                    tex, quad = struct.unpack_from("<IB", v, 0)
                    pending = (tex, quad & 3)
                elif s == b"VTXT" and pending:
                    tex, quad = pending
                    if any(k in ltex.get(res(tex), "").lower() for k in ("road", "path", "cobble")):
                        for k in range(len(v) // 8):
                            pos, _, op = struct.unpack_from("<HHf", v, k * 8)
                            if pos < 289:
                                roads[quad, pos // 17, pos % 17] = max(roads[quad, pos // 17, pos % 17], op)
                    pending = None
            c["base"] = base
            c["roads"] = roads
        elif sig == b"REFR":
            b = bytes(body)
            if b[:4] == b"NAME":
                base_ref = res(struct.unpack_from("<I", b, 6)[0])
            elif b"XMRK" in b:  # a map marker with an editor id: NAME is not the first field
                nm = next((v for s2, v in L.subrecords(b) if s2 == b"NAME"), None)
                if nm is None:
                    continue
                base_ref = res(struct.unpack_from("<I", nm, 0)[0])
            else:
                continue
            if base_ref in road_stats:
                for s2, v2 in L.subrecords(b):
                    if s2 == b"DATA" and len(v2) >= 8:
                        road_pts.append(struct.unpack_from("<ff", v2, 0))
                continue
            if base_ref != ("Skyrim.esm", MAPMARKER) or b"XMRK" not in b:
                continue
            kind, pos = 0, None
            for s, v in L.subrecords(b):
                if s == b"TNAM" and v:
                    kind = v[0]
                elif s == b"DATA" and len(v) >= 12:
                    pos = struct.unpack_from("<fff", v, 0)
            if pos:
                owner, local = res(fid)
                markers.append((owner, local, kind, pos[0], pos[1]))
    land = [k for k in cells if "h" in cells[k]]
    if not land:
        print(f"{name}: no land found for {world_edid}")
        return False
    x0, x1 = min(k[0] for k in land), max(k[0] for k in land)
    y0, y1 = min(k[1] for k in land), max(k[1] for k in land)
    W, H = (x1 - x0 + 1) * PX_PER_CELL, (y1 - y0 + 1) * PX_PER_CELL
    height = np.full((H, W), np.nan, np.float32)
    water = np.full((H, W), world_water, np.float32)
    base = np.zeros((H, W), np.uint16)
    roads = np.zeros((H, W), np.float32)
    for (cx, cy) in land:
        c = cells[(cx, cy)]
        px, py = (cx - x0) * PX_PER_CELL, (y1 - cy) * PX_PER_CELL
        height[py:py + 32, px:px + 32] = c["h"][32:0:-1, :32]
        if c.get("water") is not None and abs(c["water"]) < 1e7:
            water[py:py + 32, px:px + 32] = c["water"]
        for q in range(4):  # quadrants: 0 bottom-left, 1 bottom-right, 2 top-left, 3 top-right
            qx, qy = (q & 1) * 16, (16 if q < 2 else 0)
            base[py + qy:py + qy + 16, px + qx:px + qx + 16] = c["base"][q]
            r = c["roads"][q][::-1, :]
            roads[py + qy:py + qy + 16, px + qx:px + qx + 16] = np.maximum(
                roads[py + qy:py + qy + 16, px + qx:px + qx + 16], r[:16, :16])
    WORK.mkdir(parents=True, exist_ok=True)
    np.savez_compressed(WORK / f"{name}.npz", height=height, water=water, base=base, roads=roads,
                        grid=np.array([x0, x1, y0, y1]), world_water=np.array([world_water]),
                        tex_names=np.array(json.dumps(tex_names)), markers=np.array(json.dumps(markers)),
                        road_pts=np.array(road_pts, np.float32).reshape(-1, 2),
                        world=np.array(json.dumps(list(res(target)))))
    print(f"{name}: {len(land)} cells x {x0}..{x1} y {y0}..{y1}, {len(markers)} map markers, {len(road_pts)} road "
          f"chunks -> {name}.npz")
    return True


# ------------------------------------------------------------------------------------------------ rendering
# the remake's tapestry palette (sampled by eye from MapTexWorldAll_00), 0-1
PAL = {
    "field": (0.60, 0.62, 0.30), "forest": (0.38, 0.43, 0.22), "fall": (0.62, 0.52, 0.24), "tundra": (0.72, 0.64, 0.36),
    "reach": (0.66, 0.50, 0.30), "rock": (0.62, 0.52, 0.38), "snow": (0.83, 0.79, 0.63), "marsh": (0.50, 0.53, 0.36),
    "beach": (0.83, 0.75, 0.52), "volcanic": (0.58, 0.48, 0.38), "dirt": (0.66, 0.58, 0.36),
}
WATER, WATER_DEEP, INK = (0.24, 0.37, 0.34), (0.17, 0.28, 0.27), (0.17, 0.13, 0.08)
# Tamriel's view (WORLDS): Skyrim from Markarth to past Riften, the Jerall range to the northern islands; the
# out-of-bounds lands beyond fade into the parchment (the WRLD's MNAM bounds are the map camera's, not the land's)
CITY, TOWN = 3, 2  # map marker types (TNAM) as Skyrim.esm stores them: Whiterun, Solitude... are 3; Riverwood... 2


def rgb(c, k: float = 1.0, add: float = 0.0) -> tuple:
    return tuple(int(255 * min(1.0, max(0.0, v * k + add))) for v in c)


def biome_of(name: str) -> str:
    n = name.lower()
    for key, b in (("grasssnow", "tundra"), ("snow", "snow"), ("pineforest", "forest"), ("fallforest", "fall"),
                   ("volcanic", "volcanic"), ("marsh", "marsh"), ("rivermud", "marsh"), ("riverbed", "marsh"),
                   ("riverbottom", "marsh"), ("coastbeach", "beach"), ("coast", "marsh"), ("reach", "reach"),
                   ("tundra", "tundra"), ("rock", "rock"), ("fieldgrass", "field")):
        if key in n:
            return b
    return "dirt"


def poisson(mask: np.ndarray, spacing: float, rng, limit: int = 20000, weight=None) -> list:
    """Points over mask at least `spacing` apart (dart throwing on a grid); with weight, heavier points first."""
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        return []
    order = rng.permutation(len(xs))
    if weight is not None:
        w = weight[ys[order], xs[order]] * (0.6 + 0.4 * rng.random(len(order)))
        order = order[np.argsort(-w, kind="stable")]
    cell = spacing / math.sqrt(2)
    grid: dict = {}
    out = []
    s2 = spacing * spacing
    for i in order:
        x, y = xs[i] + rng.random(), ys[i] + rng.random()
        gx, gy = int(x / cell), int(y / cell)
        ok = True
        for dx in (-2, -1, 0, 1, 2):
            for dy in (-2, -1, 0, 1, 2):
                q = grid.get((gx + dx, gy + dy))
                if q and (q[0] - x) ** 2 + (q[1] - y) ** 2 < s2:
                    ok = False
                    break
            if not ok:
                break
        if ok:
            grid[(gx, gy)] = (x, y)
            out.append((x, y))
            if len(out) >= limit:
                break
    return out


def _box(a: np.ndarray, k: int, axis: int) -> np.ndarray:
    """A box blur of width 2k+1 along an axis (edges held), by running sums."""
    pad = [(0, 0)] * a.ndim
    pad[axis] = (k + 1, k)
    c = np.cumsum(np.pad(a, pad, mode="edge"), axis=axis, dtype=np.float64)
    hi = np.take(c, range(2 * k + 1, c.shape[axis]), axis=axis)
    lo = np.take(c, range(0, c.shape[axis] - 2 * k - 1), axis=axis)
    return ((hi - lo) / (2 * k + 1)).astype(np.float32)


def blur(a: np.ndarray, r: float) -> np.ndarray:
    """About a Gaussian of radius r: three box passes each way (numpy only)."""
    k = max(1, int(round(r * 0.8)))
    out = a.astype(np.float32)
    for _ in range(3):
        out = _box(_box(out, k, 0), k, 1)
    return out


def smooth_noise(W: int, H: int, step: int, rng) -> np.ndarray:
    n = blur(rng.random((H // step + 2, W // step + 2)).astype(np.float32), 2.5)
    n = (n - n.min()) / max(1e-6, n.max() - n.min())
    return np.asarray(Image.fromarray(n, "F").resize((W, H), Image.BILINEAR))


def parchment(W: int, H: int) -> np.ndarray:
    """The remake map's own parchment: its empty top margin, mirrored and tiled, with a slow colour drift."""
    src = np.asarray(Image.open(REMAKE_MAP).convert("RGB")).astype(np.float32) / 255
    band = src[0:240, 0:2000]  # plain parchment only (the margin further right holds a drawn cloud ring)
    tile = np.concatenate([band, band[::-1]], axis=0)
    paper = np.tile(tile, (H // tile.shape[0] + 1, W // tile.shape[1] + 1, 1))[:H, :W]
    drift = smooth_noise(W, H, 48, np.random.default_rng(7))
    return paper * (0.92 + 0.16 * drift[..., None])


def draw_mountain(d, x: float, y: float, w: float, snow: bool, col, rng) -> None:
    """An inked peak as the remake draws them: a lit left face, a hatched shaded right face, a snow cap high up."""
    h = w * (0.62 + 0.18 * rng.random())
    tip = (x + w * (rng.random() - 0.5) * 0.15, y - h)
    left, right, mid = (x - w / 2, y), (x + w / 2, y), (x + w * 0.08, y)
    d.polygon([left, tip, mid], fill=rgb(col, 1.12, 0.04))
    d.polygon([mid, tip, right], fill=rgb(col, 0.72))
    ink = rgb(INK)
    for k in range(1, 10):  # the remake's dense hatching down the shaded face
        t = k / 10
        a = (tip[0] + (right[0] - tip[0]) * t, tip[1] + (right[1] - tip[1]) * t)
        ln = 0.10 + 0.12 * t
        d.line([a, (a[0] - w * ln, a[1] + h * ln * 0.9)], fill=ink, width=1)
    for k in range(1, 4):  # a few strokes on the lit face
        t = 0.3 + k * 0.17
        a = (tip[0] + (left[0] - tip[0]) * t, tip[1] + (left[1] - tip[1]) * t)
        d.line([a, (a[0] + w * 0.07, a[1] + h * 0.05)], fill=ink, width=1)
    if snow:
        cap = 0.34
        p1 = (tip[0] + (left[0] - tip[0]) * cap, tip[1] + (left[1] - tip[1]) * cap)
        p2 = (tip[0] + (right[0] - tip[0]) * cap, tip[1] + (right[1] - tip[1]) * cap)
        zig = [(p1[0] + (p2[0] - p1[0]) * u, p1[1] + (p2[1] - p1[1]) * u + (4 if i % 2 else -1))
               for i, u in enumerate(np.linspace(0, 1, 6))]
        d.polygon([tip, p1, *zig[1:-1], p2], fill=(238, 234, 220))
    d.line([left, tip, right], fill=ink, width=2)


def draw_tree(d, x: float, y: float, r: float, kind: str) -> None:
    ink = rgb(INK)
    if kind == "pine":
        d.line([(x, y + r * 1.1), (x, y + r * 0.5)], fill=ink, width=2)
        for k in range(3):
            yy, ww = y + r * 0.6 - k * r * 0.62, r * (1.0 - k * 0.22)
            d.polygon([(x - ww, yy), (x, yy - r * 0.95), (x + ww, yy)], fill=rgb((0.30, 0.36, 0.20)), outline=ink)
    else:
        col = PAL["fall"] if kind == "fall" else PAL["forest"]
        d.line([(x, y + r * 1.25), (x, y + r * 0.4)], fill=ink, width=2)
        d.ellipse([x - r, y - r, x + r, y + r * 0.8], fill=rgb(col), outline=ink, width=2)
        d.ellipse([x - r * 0.55, y - r * 0.7, x - r * 0.05, y - r * 0.2], fill=rgb(col, 1.25))


def draw_town(d, x: float, y: float, size: float, city: bool, rng) -> None:
    """A little inked town as the remake draws Kakariko and the market: red-roofed houses, a wall ring and a keep
    for a city."""
    ink = rgb(INK)
    if city:
        d.ellipse([x - size, y - size * 0.55, x + size, y + size * 0.55], fill=(205, 190, 140), outline=ink, width=3)
    for _ in range(7 if city else 4):
        ang, rr = rng.random() * math.tau, rng.random() * size * (0.55 if city else 0.45)
        hx, hy = x + math.cos(ang) * rr, y + math.sin(ang) * rr * 0.5
        hw = size * (0.28 if city else 0.32) * (0.8 + 0.4 * rng.random())
        d.rectangle([hx - hw / 2, hy - hw * 0.35, hx + hw / 2, hy + hw * 0.3], fill=(226, 214, 180), outline=ink, width=2)
        roof = (170, 70, 50) if rng.random() < 0.75 else (110, 90, 70)
        d.polygon([(hx - hw * 0.62, hy - hw * 0.3), (hx, hy - hw * 0.95), (hx + hw * 0.62, hy - hw * 0.3)], fill=roof,
                  outline=ink)
    if city:
        d.rectangle([x - size * 0.12, y - size * 0.75, x + size * 0.12, y - size * 0.1], fill=(214, 204, 170), outline=ink,
                    width=2)
        d.polygon([(x - size * 0.18, y - size * 0.72), (x, y - size * 1.05), (x + size * 0.18, y - size * 0.72)],
                  fill=(120, 95, 75), outline=ink)


def render(name: str, opts: dict, preview: bool) -> list[str]:
    c = np.load(WORK / f"{name}.npz")
    h, wl, base, roads = c["height"], c["water"], c["base"], c["roads"]
    gx0, gx1, gy0, gy1 = (int(v) for v in c["grid"])
    view = opts.get("view")
    if view == "markers":
        mk = json.loads(str(c["markers"]))
        if mk:
            xs, ys = [m[3] / CELL_UNITS for m in mk], [m[4] / CELL_UNITS for m in mk]
            view = (int(min(xs)) - 4, int(max(xs)) + 4, int(min(ys)) - 4, int(max(ys)) + 4)
        else:
            view = None
    # crop to the view (image columns from the west, rows from the north)
    if view is None:  # frame the world's real land: cells above their water that aren't flat filler, plus a margin
        hh = np.nan_to_num(c["height"], nan=-1e9)
        ww = np.where(np.abs(c["water"]) > 1e7, float(c["world_water"][0]), c["water"])
        ncy, ncx = hh.shape[0] // PX_PER_CELL, hh.shape[1] // PX_PER_CELL
        hc = hh[:ncy * PX_PER_CELL, :ncx * PX_PER_CELL].reshape(ncy, PX_PER_CELL, ncx, PX_PER_CELL)
        wc = ww[:ncy * PX_PER_CELL, :ncx * PX_PER_CELL].reshape(ncy, PX_PER_CELL, ncx, PX_PER_CELL)
        real = ((hc > wc + 16).mean(axis=(1, 3)) > 0.05) & (hc.std(axis=(1, 3)) > 8)
        rows, cols = np.nonzero(real)
        if len(rows):
            view = (gx0 + int(cols.min()) - 2, gx0 + int(cols.max()) + 2, gy1 - int(rows.max()) - 2, gy1 - int(rows.min()) + 2)
        else:
            view = (gx0, gx1, gy0, gy1)
    x0, x1, y0, y1 = max(gx0, view[0]), min(gx1, view[1]), max(gy0, view[2]), min(gy1, view[3])
    cs = slice((gy1 - y1) * PX_PER_CELL, (gy1 - y0 + 1) * PX_PER_CELL)
    cc = slice((x0 - gx0) * PX_PER_CELL, (x1 - gx0 + 1) * PX_PER_CELL)
    h, wl, base, roads = h[cs, cc], wl[cs, cc], base[cs, cc], roads[cs, cc]
    markers = json.loads(str(c["markers"]))  # (plugin, local id, type, x, y)
    tex_names = json.loads(str(c["tex_names"]))
    world_plugin, world_local = json.loads(str(c["world"]))
    Hh, Ww = h.shape
    rng = np.random.default_rng(1)
    h = np.nan_to_num(h, nan=-20000.0)
    # a cell's XCLW of FLT_MAX (or garbage) means "the world's water": Tamriel's default sea level
    wl = np.where(np.abs(wl) > 1e7, float(c["world_water"][0]), wl)
    water = (h < wl - 8.0) if opts.get("water", True) else np.zeros(h.shape, bool)
    depth = np.clip((wl - h) / 4000.0, 0, 1) * water
    # ground colour by biome (no base texture: by height, snow high and rock below it)
    biome = np.full(h.shape, "dirt", object)
    for tid in np.unique(base):
        biome[base == tid] = biome_of(tex_names[int(tid)]) if tid else "dirt"
    biome[(base == 0) & (h > 9000)] = "snow"
    biome[(base == 0) & (h > 6000) & (h <= 9000)] = "rock"
    # break the 16 px texture quadrants' edges: sample the biomes through a slow warp, then soften
    wn1, wn2 = smooth_noise(Ww, Hh, 24, rng), smooth_noise(Ww, Hh, 24, rng)
    yy0, xx0 = np.mgrid[0:Hh, 0:Ww]
    wy_ = np.clip((yy0 + (wn1 - 0.5) * 40).astype(np.int32), 0, Hh - 1)
    wx_ = np.clip((xx0 + (wn2 - 0.5) * 40).astype(np.int32), 0, Ww - 1)
    biome = biome[wy_, wx_]
    col = np.zeros(h.shape + (3,), np.float32)
    for k, v in PAL.items():
        col[biome == k] = v
    col = blur(col, 6.0)
    gy, gx = np.gradient(blur(h, 2.0))
    shade = np.clip(1.0 + (-gx - gy) / 420.0, 0.82, 1.12)  # light from the north-west, soft (painted, not a relief)
    col *= shade[..., None]
    if opts.get("tint"):
        col *= np.array(opts["tint"], np.float32)
    wcol = np.array(WATER) * (1 - depth[..., None]) + np.array(WATER_DEEP) * depth[..., None]
    col = np.where(water[..., None], wcol, col)
    # the land fades into the parchment towards the grid's edge (the remake's land sits on the tapestry)
    yy, xx = np.mgrid[0:Hh, 0:Ww]
    edge = np.minimum.reduce([xx, Ww - 1 - xx, yy, Hh - 1 - yy]).astype(np.float32)
    noise = smooth_noise(Ww, Hh, 8, rng)
    landmask = np.clip((edge - 60 - 120 * noise) / 80.0, 0, 1)
    paper = parchment(Ww, Hh)
    halo = np.clip((edge - 20 - 120 * noise) / 60.0, 0, 1) * (1 - landmask)  # a brownish wash round the land
    paper = paper * (1 - 0.22 * halo[..., None])
    img = paper * (1 - landmask[..., None]) + col * landmask[..., None]
    img = img * (0.86 + 0.14 * paper.mean(axis=2, keepdims=True) / max(1e-3, float(paper.mean())))  # paper grain
    arr = (np.clip(img, 0, 1) * 255).astype(np.uint8)
    ink = np.array(rgb(INK), np.float32)
    # shores: an ink line along the water's edge
    wm = Image.fromarray((water * 255).astype(np.uint8))
    shore = (np.asarray(wm.filter(ImageFilter.MaxFilter(3))).astype(np.int16) -
             np.asarray(wm.filter(ImageFilter.MinFilter(3))).astype(np.int16)) > 0
    shore &= landmask > 0.5
    arr[shore] = (ink * 0.9 + arr[shore] * 0.1).astype(np.uint8)
    # hatching on the shaded slopes, the remake's ink texture instead of a smooth relief
    hatch = (((xx + yy) % 7) < 1).astype(np.float32)
    dark = np.clip((1.0 - shade) / 0.12, 0, 1) * (landmask > 0.5) * ~water
    arr = (arr * (1 - 0.16 * (hatch * dark)[..., None])).astype(np.uint8)
    # roads: Skyrim's road chunks joined to their neighbours, a pale path with inked edges as the remake's
    rp = c["road_pts"] if "road_pts" in c.files else np.zeros((0, 2), np.float32)
    rimg = Image.new("L", (Ww, Hh), 0)
    rd = ImageDraw.Draw(rimg)
    if len(rp):
        pts = np.stack([(rp[:, 0] / CELL_UNITS - x0) * PX_PER_CELL, (y1 + 1 - rp[:, 1] / CELL_UNITS) * PX_PER_CELL], 1)
        key = (rp // 3072).astype(np.int64)
        buckets: dict = {}
        for i, (kx, ky) in enumerate(key):
            buckets.setdefault((int(kx), int(ky)), []).append(i)
        for i, (kx, ky) in enumerate(key):
            near = []
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    for j in buckets.get((int(kx) + dx, int(ky) + dy), ()):
                        if j > i:
                            dd = float(np.hypot(*(rp[i] - rp[j])))
                            if dd < 3000.0:
                                near.append((dd, j))
            for _, j in sorted(near)[:2]:
                rd.line([tuple(pts[i]), tuple(pts[j])], fill=255, width=3)
    rmask = np.asarray(rimg) > 0
    outer = np.asarray(rimg.filter(ImageFilter.MaxFilter(5))) > 0
    inner = rmask
    arr[outer & ~water] = (ink * 0.8 + arr[outer & ~water] * 0.2).astype(np.uint8)
    arr[inner & ~water] = (226, 206, 150)
    canvas = Image.fromarray(arr, "RGB")
    d = ImageDraw.Draw(canvas)
    gs = float(np.clip((x1 - x0 + 1) / 100.0, 0.45, 1.0))  # glyph scale: a small world shown whole gets smaller glyphs
    for (x, y) in poisson(water & (landmask > 0.8), 26 * gs, rng, 9000):  # wave strokes on open water
        w = 6 + 5 * rng.random()
        d.arc([x - w, y - w * 0.45, x + w, y + w * 0.45], 200, 340, fill=(40, 62, 58), width=1)
    forest = ((biome == "forest") | (biome == "fall")) & ~water & ~inner & (landmask > 0.8)
    for (x, y) in poisson(forest, 15 * gs, rng, 16000):  # pines in the pine forest, round trees in the autumn woods
        draw_tree(d, x, y, (6 + 2 * rng.random()) * max(gs, 0.6), "pine" if biome[int(y), int(x)] == "forest" else "fall")
    # mountains: drawn where the land rises to a summit (local maxima of the smoothed heights), the higher the
    # bigger, never over the woods - ranges, not wallpaper
    hs = blur(h, 5.0)
    lo_, hi_ = float(np.percentile(hs, 5)), float(np.percentile(hs, 99.5))
    h16 = Image.fromarray(np.clip((hs - lo_) / (hi_ - lo_) * 65535, 0, 65535).astype(np.uint16).astype(np.int32), "I")
    hmax = np.asarray(h16.filter(ImageFilter.MaxFilter(23)))
    summit = (np.asarray(h16) >= hmax - 400) & (h > 2500) & ~water & (landmask > 0.6) & ~forest
    peaks = sorted(poisson(summit, 58 * gs, rng, 2400, weight=h), key=lambda p: p[1])  # back to front
    for (x, y) in peaks:
        hv = float(h[int(y), int(x)])
        w = float(np.clip(48 + (hv - 2500) / 170.0, 48, 112)) * gs
        b = biome[int(y), int(x)]
        draw_mountain(d, x, y + w * 0.3, w, hv > 8500 or b == "snow", PAL["rock"], rng)  # one inked brown, as the remake
    for owner, local, kind, wx, wy in markers:  # towns and cities
        if kind in (CITY, TOWN):
            px, py = (wx / CELL_UNITS - x0) * PX_PER_CELL, (y1 + 1 - wy / CELL_UNITS) * PX_PER_CELL
            draw_town(d, px, py, 46 if kind == CITY else 28, kind == CITY, np.random.default_rng(local))
    final_w = min(2560, Ww)  # small worlds keep one pixel per land vertex
    final_h = int(round(Hh * final_w / Ww))
    out = canvas.resize((final_w, final_h), Image.LANCZOS)
    a = np.asarray(out.convert("RGBA"))
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    tex = OUT_DIR / f"map_{name}.dds"
    hdr = struct.pack("<4s7I44x2I4s5I5I", b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8, final_h, final_w, final_w * 4, 0, 1,
                      32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000, 0x1000, 0, 0, 0, 0)
    tex.write_bytes(hdr + a[..., [2, 1, 0, 3]].tobytes())  # opaque: premultiplied as it is
    wx0, wx1, wy0, wy1 = x0 * CELL_UNITS, (x1 + 1) * CELL_UNITS, y0 * CELL_UNITS, (y1 + 1) * CELL_UNITS
    lines = [f"map\t{name} {world_plugin} {world_local:06X} map_{name}.dds {wx0:.0f} {wx1:.0f} {wy0:.0f} {wy1:.0f} "
             f"{final_w} {final_h}"]
    lines += [f"marker\t{name} {owner} {local:06X} {kind} {wx:.0f} {wy:.0f}" for owner, local, kind, wx, wy in markers]
    print(f"{name}: map_{name}.dds {final_w}x{final_h}, {len(markers)} markers")
    if preview:
        out.save(WORK / f"{name}_preview.png")
    return lines


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--extract", action="store_true", help="read the plugins again")
    ap.add_argument("--preview", action="store_true")
    ap.add_argument("--only", default="", help="comma list of world names (default: all)")
    a = ap.parse_args()
    only = {x for x in a.only.split(",") if x}
    lines = ["# Maps for the bridge menu's Map tab (tools/make_skyrim_map.py).",
             "# map: name, plugin, worldspace local id, texture, world x0 x1 y0 y1 of the image, image w h",
             "# marker: map, plugin, map marker reference local id, type (TNAM), world x y (names come from the game)"]
    for name, plugin, edid, view in WORLDS:
        if only and name not in only:
            continue
        if (a.extract or not (WORK / f"{name}.npz").exists()) and not extract_world(name, plugin, edid):
            continue
        lines += render(name, view, a.preview)  # view = the world's options
    OUT_CFG.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"-> {OUT_CFG}")


