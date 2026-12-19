"""Route data for the Firekeeper Compass: the game's navmeshes as one walkable triangle graph.

Every navmesh part of every map (MSB parts type 8, in order = the MCP rooms) is placed in world space.
Triangles link to (1) their neighbours inside a navmesh, (2) triangles of other navmeshes, also in other
maps, whose open edge lies on theirs (seams), (3) the game's gate nodes (MCG): the gate's triangles in each
room it joins link through the node's position. The add-on runs A* over this graph (FINDINGS "Minimap").

File `FirekeeperCompass-route.bin` (little-endian):
  "FKRT", version 1, map count, vertex count, triangle count, link count (uint32 each)
  map ids: 8 bytes each ("m10_01" + zeros)
  vertices: 3 floats each (world, y up)
  triangles: a, b, c (uint32 vertex indices), map index (uint16), 0 (uint16), first link (uint32)
  one more uint32: the link count (so links of t are first[t] .. first[t+1])
  links: other triangle, vertex a, vertex b (uint32 each). The portal is the edge a-b; a == b is a gate
  point the route must pass through.
"""
from __future__ import annotations

import heapq
import math
import struct
from collections import defaultdict
from pathlib import Path

from .formats import bnd3, dcx, nvm

SEAM_DISTANCE = 0.6     # metres: an open edge's ends this close to another open edge's ends = a seam
GATE_LENGTH = 40.0      # metres: longer gate links are dropped (one of 297 m in Oolacile)
# Navmesh parts left out of the route: ways the game keeps shut for part of the story, which the navmesh
# doesn't know (build 7d clip: the line went up the steps by Frampt into a wall). Temporary until the
# add-on can read when each one opens.
BLOCKED_PARTS = {
    ("m10_02", "n0018B2_0000"): "Firelink Shrine: passage north of Frampt down to the Firelink Altar",
}


def _rotate(v, rotation):
    from .compass import _rotate as rot
    return rot(v, rotation)


def _payload(path: Path) -> bytes:
    r = dcx.decompress(path.read_bytes())
    return r[0] if isinstance(r, tuple) else r


class RouteGraph:
    def __init__(self):
        self.maps: list[str] = []
        self.vertices: list[tuple] = []
        self.triangles: list[tuple] = []       # (a, b, c, map index)
        self.links: list[list] = []            # per triangle: [(other, va, vb)]
        self.parts: dict[tuple, int] = {}      # (map id, room index) -> first triangle
        self.part_size: dict[tuple, int] = {}

    def centroid(self, t: int) -> tuple:
        a, b, c, _ = self.triangles[t]
        A, B, C = self.vertices[a], self.vertices[b], self.vertices[c]
        return tuple((A[k] + B[k] + C[k]) / 3 for k in range(3))

    def _link(self, t: int, u: int, va: int, vb: int):
        if all(o != u for o, _, _ in self.links[t]):
            self.links[t].append((u, va, vb))


def build(game: Path, maps: dict) -> RouteGraph:
    """maps: {"m10_01": (msb parts, events)} as GameData has them."""
    g = RouteGraph()
    for map_id, (parts, _) in sorted(maps.items()):
        folder = game / "map" / f"{map_id}_00_00"
        bnd_path = folder / f"{map_id}_00_00.nvmbnd.dcx"
        if not bnd_path.is_file():
            continue
        mi = len(g.maps)
        g.maps.append(map_id)
        files = {f.name.split("\\")[-1][:7]: f.data for f in bnd3.BND3.read(_payload(bnd_path)).files}
        rooms = [p for p in parts if p.type == 8]
        for room, part in enumerate(rooms):
            if part.model not in files or (map_id, part.name) in BLOCKED_PARTS:
                continue
            mesh = nvm.read_nvm(files[part.model])
            v0, t0 = len(g.vertices), len(g.triangles)
            rotated = any(part.rotation)
            for v in mesh.vertices:
                w = _rotate(v, part.rotation) if rotated else v
                g.vertices.append(tuple(c + o for c, o in zip(w, part.position)))
            for (a, b, c), nbs in zip(mesh.triangles, mesh.neighbours):
                g.triangles.append((v0 + a, v0 + b, v0 + c, mi))
                corners = (v0 + a, v0 + b, v0 + c)
                g.links.append([(t0 + n, corners[k], corners[(k + 1) % 3])
                                for k, n in enumerate(nbs) if 0 <= n < len(mesh.triangles)])
            g.parts[(map_id, room)] = t0
            g.part_size[(map_id, room)] = len(mesh.triangles)
        _gates(g, folder / f"{map_id}_00_00.mcg", map_id)
    _seams(g)
    return g


def _gates(g: RouteGraph, path: Path, map_id: str):
    if not path.is_file():
        return
    graph = nvm.read_mcg(path.read_bytes())
    sides = defaultdict(lambda: defaultdict(set))     # node -> room -> triangles
    for e in graph.edges:
        for node, tris in ((e.node_a, e.triangles_a), (e.node_b, e.triangles_b)):
            key = (map_id, e.room)
            if key in g.parts:
                sides[node][e.room].update(g.parts[key] + t for t in tris if t < g.part_size[key])
    for node, rooms in sides.items():
        if len(rooms) < 2 or node >= len(graph.nodes):
            continue
        p = len(g.vertices)
        g.vertices.append(graph.nodes[node].position)
        groups = list(rooms.values())
        for i, a in enumerate(groups):
            for b in groups[i + 1:]:
                for t in a:
                    for u in b:
                        P = graph.nodes[node].position
                        if math.dist(g.centroid(t), P) + math.dist(P, g.centroid(u)) > GATE_LENGTH:
                            continue
                        g._link(t, u, p, p)
                        g._link(u, t, p, p)


def _seams(g: RouteGraph):
    """Open edges of different navmeshes that lie on each other."""
    linked = [set(o for o, _, _ in ls) for ls in g.links]
    cell = defaultdict(list)
    edges = []
    for t, (a, b, c, _) in enumerate(g.triangles):
        corners = (a, b, c)
        used = {(va, vb) for _, va, vb in g.links[t]}
        for k in range(3):
            va, vb = corners[k], corners[(k + 1) % 3]
            if (va, vb) in used:
                continue
            A, B = g.vertices[va], g.vertices[vb]
            mid = tuple((A[i] + B[i]) / 2 for i in range(3))
            e = len(edges)
            edges.append((t, va, vb))
            cell[(math.floor(mid[0]), math.floor(mid[1]), math.floor(mid[2]))].append(e)
    near = SEAM_DISTANCE
    for e, (t, va, vb) in enumerate(edges):
        A, B = g.vertices[va], g.vertices[vb]
        mid = tuple((A[i] + B[i]) / 2 for i in range(3))
        cx, cy, cz = (math.floor(x) for x in mid)
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for f in cell.get((cx + dx, cy + dy, cz + dz), ()):
                        u, wa, wb = edges[f]
                        if f <= e or u == t or u in linked[t]:
                            continue
                        C, D = g.vertices[wa], g.vertices[wb]
                        if (math.dist(A, D) < near and math.dist(B, C) < near) or \
                           (math.dist(A, C) < near and math.dist(B, D) < near):
                            g._link(t, u, va, vb)
                            g._link(u, t, va, vb)
                            linked[t].add(u)
                            linked[u].add(t)


def write_route(g: RouteGraph, target: Path) -> tuple:
    out = bytearray(b"FKRT")
    nlinks = sum(len(ls) for ls in g.links)
    out += struct.pack("<5I", 1, len(g.maps), len(g.vertices), len(g.triangles), nlinks)
    for m in g.maps:
        out += m.encode("ascii").ljust(8, b"\0")
    for v in g.vertices:
        out += struct.pack("<3f", *v)
    first = 0
    for (a, b, c, mi), ls in zip(g.triangles, g.links):
        out += struct.pack("<3IHHI", a, b, c, mi, 0, first)
        first += len(ls)
    out += struct.pack("<I", first)
    for ls in g.links:
        for u, va, vb in ls:
            out += struct.pack("<3I", u, va, vb)
    target.write_bytes(bytes(out))
    return len(g.triangles), nlinks


# --- The same search the add-on runs, for tests and previews ---

def locate(g: RouteGraph, p: tuple, below: float = 3.0, above: float = 2.0) -> int:
    """The triangle under p (xz inside, floor between p.y - below and p.y + above), else the nearest
    centroid within 6 m; -1 if none."""
    best, best_d = -1, 1e9
    for t, (a, b, c, _) in enumerate(g.triangles):
        A, B, C = g.vertices[a], g.vertices[b], g.vertices[c]
        if min(A[0], B[0], C[0]) - 6 > p[0] or max(A[0], B[0], C[0]) + 6 < p[0]:
            continue
        if min(A[2], B[2], C[2]) - 6 > p[2] or max(A[2], B[2], C[2]) + 6 < p[2]:
            continue
        h = _height_in(A, B, C, p)
        if h is not None and p[1] - below <= h <= p[1] + above:
            d = abs(h - p[1])
        else:
            d = 1 + math.dist(p, g.centroid(t))
            if d > 7:
                continue
        if d < best_d:
            best, best_d = t, d
    return best


def _height_in(A, B, C, p):
    """Floor height of triangle ABC at p's xz, or None if p's xz is outside it."""
    x, z = p[0], p[2]
    d = (B[2] - C[2]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[2] - C[2])
    if abs(d) < 1e-9:
        return None
    l1 = ((B[2] - C[2]) * (x - C[0]) + (C[0] - B[0]) * (z - C[2])) / d
    l2 = ((C[2] - A[2]) * (x - C[0]) + (A[0] - C[0]) * (z - C[2])) / d
    l3 = 1 - l1 - l2
    if min(l1, l2, l3) < -1e-6:
        return None
    return l1 * A[1] + l2 * B[1] + l3 * C[1]


def search(g: RouteGraph, start: int, goal: int) -> list | None:
    """A* from triangle to triangle; [(triangle, portal a, portal b)] from start to goal, or None."""
    goal_c = g.centroid(goal)
    cost = {start: 0.0}
    came = {}
    heap = [(math.dist(g.centroid(start), goal_c), start)]
    pos = {start: g.centroid(start)}
    done = set()
    while heap:
        _, t = heapq.heappop(heap)
        if t == goal:
            path = [(t, -1, -1)]
            while t in came:
                t, va, vb = came[t]
                path.append((t, va, vb))
            path.reverse()      # entry i holds the portal from triangle i to i + 1
            return path
        if t in done:
            continue
        done.add(t)
        for u, va, vb in g.links[t]:
            A, B = g.vertices[va], g.vertices[vb]
            mid = tuple((A[k] + B[k]) / 2 for k in range(3))
            c = cost[t] + math.dist(pos[t], mid)
            if c < cost.get(u, 1e18):
                cost[u] = c
                pos[u] = mid
                came[u] = (t, va, vb)
                heapq.heappush(heap, (c + math.dist(mid, goal_c), u))
    return None


SPLIT_HEIGHT = 5.0      # metres: the smoothing restarts after the path climbs or drops this much


def smooth(g: RouteGraph, path: list, start: tuple, end: tuple) -> list:
    """String pulling (the simple funnel) in xz over the portals. Stacked floors overlap in xz, so the
    path is cut into pieces wherever it has climbed or dropped SPLIT_HEIGHT since the piece began (and at
    gate points); each piece is smoothed on its own."""
    points = [start]
    piece = [(start, start)]
    base = start[1]
    for t, va, vb in path[:-1]:
        A, B = g.vertices[va], g.vertices[vb]
        mid = tuple((A[k] + B[k]) / 2 for k in range(3))
        if va == vb or abs(mid[1] - base) > SPLIT_HEIGHT:
            piece.append((mid, mid))
            points += _funnel(piece)[1:]
            piece = [(mid, mid)]
            base = mid[1]
        else:
            piece.append((A, B))
    piece.append((end, end))
    points += _funnel(piece)[1:]
    return points


def _area(a, b, c):
    return (c[0] - a[0]) * (b[2] - a[2]) - (b[0] - a[0]) * (c[2] - a[2])


def _funnel(portals: list) -> list:
    """The simple stupid funnel (as described by Mikko Mononen) in xz. Each portal is first put in
    (left, right) order as seen walking from the previous portal's middle."""
    start, end = portals[0][0], portals[-1][0]
    ordered = [portals[0]]
    prev = start
    for A, B in portals[1:]:
        mid = tuple((A[k] + B[k]) / 2 for k in range(3))
        ordered.append((A, B) if _area(prev, mid, A) < 0 else (B, A))
        prev = mid
    points = [start]
    apex = left = right = start
    ai = li = ri = 0
    i = 1
    while i < len(ordered):
        pl, pr = ordered[i]
        if _area(apex, right, pr) <= 0:
            if apex == right or _area(apex, left, pr) > 0:
                right, ri = pr, i
            else:
                points.append(left)
                apex, ai = left, li
                left = right = apex
                li = ri = ai
                i = ai + 1
                continue
        if _area(apex, left, pl) >= 0:
            if apex == left or _area(apex, right, pl) < 0:
                left, li = pl, i
            else:
                points.append(right)
                apex, ai = right, ri
                left = right = apex
                li = ri = ai
                i = ai + 1
                continue
        i += 1
    if points[-1] != end:
        points.append(end)
    return points
