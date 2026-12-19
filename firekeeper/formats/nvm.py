"""The game's navigation files (DS1 / DSR), worked out from the game's own files (FINDINGS "File formats").

NVM (inside `<map>.nvmbnd.dcx`): a navmesh. Header: version 1, vertex count, vertex offset, triangle count,
triangle offset, search-tree offset, entity count, entity offset. Vertices are 3 floats in the navmesh
model's own space (place them with the MSB navmesh part). Triangles are 0x1C bytes: 3 vertex indices,
3 neighbour triangles (edge v0-v1, v1-v2, v2-v0; -1 = open edge), flags.

MCP (`<map>.mcp`): rooms, about one per navmesh. Rooms are 0x28 bytes: map id, index, neighbour count,
neighbour list offset, bounding box (min, max) in world space.

MCG (`<map>.mcg`): the game's route graph. Nodes (0x20) sit on room borders; edges (0x24) join two nodes
inside one room, each end with the list of that room's triangles at the gate, and a cost.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass, field


@dataclass
class Navmesh:
    vertices: list          # [(x, y, z)] model space
    triangles: list         # [(a, b, c)]
    neighbours: list        # [(n0, n1, n2)], -1 = open edge
    flags: list             # [int]


def read_nvm(data: bytes) -> Navmesh:
    version, nv, vo, nt, to = struct.unpack_from("<5I", data, 0)
    if version != 1:
        raise ValueError(f"unknown NVM version {version}")
    verts = [struct.unpack_from("<3f", data, vo + 12 * i) for i in range(nv)]
    tris, nbs, flags = [], [], []
    for i in range(nt):
        a, b, c, n0, n1, n2, f = struct.unpack_from("<3I3iI", data, to + 0x1C * i)
        tris.append((a, b, c))
        nbs.append((n0, n1, n2))
        flags.append(f)
    return Navmesh(verts, tris, nbs, flags)


def _map_id(raw: bytes) -> str:
    return "m%02d_%02d_%02d_%02d" % (raw[3], raw[2], raw[1], raw[0])


@dataclass
class Room:
    map_id: str
    index: int
    neighbours: list
    box_min: tuple
    box_max: tuple


def read_mcp(data: bytes) -> list[Room]:
    _, _, count, offset = struct.unpack_from("<4I", data, 0)
    rooms = []
    for i in range(count):
        o = offset + 0x28 * i
        index, n, lst = struct.unpack_from("<3I", data, o + 4)
        rooms.append(Room(_map_id(data[o:o + 4]), index,
                          list(struct.unpack_from(f"<{n}I", data, lst)),
                          struct.unpack_from("<3f", data, o + 0x10), struct.unpack_from("<3f", data, o + 0x1C)))
    return rooms


@dataclass
class GraphNode:
    position: tuple
    neighbours: list
    edges: list


@dataclass
class GraphEdge:
    node_a: int
    triangles_a: list
    node_b: int
    triangles_b: list
    room: int
    map_id: str
    cost: float


@dataclass
class Graph:
    nodes: list = field(default_factory=list)
    edges: list = field(default_factory=list)


def read_mcg(data: bytes) -> Graph:
    _, _, nn, no, ne, eo = struct.unpack_from("<6I", data, 0)
    g = Graph()
    for i in range(nn):
        n, x, y, z, nl, el = struct.unpack_from("<I3fII", data, no + 0x20 * i)
        g.nodes.append(GraphNode((x, y, z), list(struct.unpack_from(f"<{n}I", data, nl)),
                                 list(struct.unpack_from(f"<{n}I", data, el))))
    for i in range(ne):
        o = eo + 0x24 * i
        a, ca, la, b, cb, lb, room = struct.unpack_from("<7I", data, o)
        cost, = struct.unpack_from("<f", data, o + 0x20)
        g.edges.append(GraphEdge(a, list(struct.unpack_from(f"<{ca}I", data, la)), b,
                                 list(struct.unpack_from(f"<{cb}I", data, lb)), room,
                                 _map_id(data[o + 0x1C:o + 0x20]), cost))
    return g
