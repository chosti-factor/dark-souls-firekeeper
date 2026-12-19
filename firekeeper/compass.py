"""Marker list for the Firekeeper Compass add-on, built from the game's map files.

Writes FirekeeperCompass-markers.tsv next to the add-on: one marker per line,
kind <TAB> name <TAB> map <TAB> x <TAB> y <TAB> z (world coordinates, y is up).

Run: python -m firekeeper.compass "<game folder>"
"""
from __future__ import annotations

import math
import struct
import sys
from pathlib import Path

from .formats.msb import read_parts

# Map names (DS1 map ids). Several maps share one area name.
MAP_NAMES = {
    "m10_00": "The Depths", "m10_01": "Undead Burg / Parish", "m10_02": "Firelink Shrine",
    "m11_00": "Painted World of Ariamis", "m12_00": "Darkroot", "m12_01": "Oolacile",
    "m13_00": "The Catacombs", "m13_01": "Tomb of the Giants", "m13_02": "Ash Lake / Great Hollow",
    "m14_00": "Blighttown", "m14_01": "Demon Ruins / Lost Izalith", "m15_00": "Sen's Fortress",
    "m15_01": "Anor Londo", "m16_00": "New Londo Ruins", "m17_00": "Duke's Archives",
    "m18_00": "Kiln of the First Flame", "m18_01": "Northern Undead Asylum",
}

BONFIRE_MODEL = "o0200"  # checked: the Firelink Shrine bonfire is o0200 in m10_02
WARP_INSTRUCTION = (2003, 14)  # WarpPlayer(area, block, spawn point entity)

# Warp-menu names that only make sense with their area (Better Bonfire lists them under an area heading).
GENERIC_NAMES = {"Shrine", "Courtyard", "Detour", "Blacksmith", "Entrance", "Ruins", "Foyer", "Balcony",
                 "Swamp", "Sanctuary", "Township", "Outer Wall"}
GENERIC_AREA = {("Lordvessel", "m18_00"): "Firelink Shrine"}  # the Lordvessel altar sits by Firelink


def _read_dcx(path: Path) -> bytes:
    from .formats import dcx
    data, _ = dcx.decompress(path.read_bytes())
    return data


def bonfire_names(game: Path) -> list[tuple[str, str, tuple[float, float, float]]]:
    """(name, map id, spawn position) for every bonfire in Better Bonfire's warp menu.

    Better Bonfire's common.emevd starts one copy of its warp event per bonfire with the menu text
    id, the map (area, block) and the spawn point entity id it warps to. The text comes from
    menu.msgbnd's Event text; the spawn point's position from that map's MSB (a spawn event, type 8,
    whose type data names the point)."""
    from .formats import bnd3, emevd, fmg, msb

    events = emevd.EMEVD.read(_read_dcx(game / "event" / "common.emevd.dcx"))
    warp_ids = {ev.id for ev in events.events if any((i.bank, i.id) == WARP_INSTRUCTION for i in ev.instructions)}
    texts: dict[int, str] = {}
    for f in bnd3.BND3.read(_read_dcx(game / "msg" / "ENGLISH" / "menu.msgbnd.dcx")).files:
        if "Event_text" in f.name:
            texts.update(fmg.read(f.data))
    out = []
    cache: dict[str, tuple] = {}
    for ev in events.events:
        for ins in ev.instructions:
            if (ins.bank, ins.id) != (2000, 0) or len(ins.args) < 28:
                continue
            _, event_id, text_id, area, block, _, spawn_entity = struct.unpack_from("<7i", ins.args)
            if event_id not in warp_ids or text_id not in texts:
                continue
            map_id = f"m{area:02d}_{block:02d}"
            path = game / "map" / "MapStudio" / f"{map_id}_00_00.msb"
            if not path.exists():
                continue
            if map_id not in cache:
                cache[map_id] = (msb.read_events(path), msb.read_points(path))
            map_events, points = cache[map_id]
            spawn = next((e for e in map_events if e.entity_id == spawn_entity), None)
            if spawn and spawn.type_data[0] in points:
                out.append((texts[text_id].strip(), map_id, points[spawn.type_data[0]]))
    return out


def bonfires(game: Path) -> list[tuple[str, str, str, tuple[float, float, float]]]:
    """Named bonfires: each warp-menu entry placed on the nearest bonfire object (o0200) within
    8 m of its spawn point. Bonfire objects with no warp entry nearby (decorations, unused copies)
    are left out."""
    objects: list[tuple[str, tuple[float, float, float]]] = []
    for path in sorted((game / "map" / "MapStudio").glob("m1*_00_00.msb")):
        objects += [(path.name[:6], p.position) for p in read_parts(path) if p.model == BONFIRE_MODEL]
    out = []
    for name, map_id, spawn in bonfire_names(game):
        near = min(objects, key=lambda o: math.dist(o[1], spawn), default=None)
        position = near[1] if near and math.dist(near[1], spawn) < 8.0 else spawn
        label = f"{name} ({GENERIC_AREA.get((name, map_id), MAP_NAMES.get(map_id, map_id))})" \
            if (name, map_id) in GENERIC_AREA or name in GENERIC_NAMES else name
        out.append(("bonfire", label, map_id, position))
    return out


# ---------- other marker kinds (build 3) ----------

ITEM_CATEGORIES = {0x00000000: "Weapon_name", 0x10000000: "Armor_name", 0x20000000: "Accessory_name",
                   0x40000000: "Item_name"}  # ItemLotParam lotItemCategory -> item.msgbnd FMG
FOG_ANIMATION = 7410            # the player's walk-through-fog animation (ForceAnimation 2003[18])
BOSS_BAR = (2003, 11)
# Firelink Altar and the Kiln connect only to each other (reached by warp); some of their parts sit at
# odd depths, which made false neighbours (Blighttown, the Catacombs...) at 80 m.
ISOLATED_PLACES = {1800, 1801}
ENTRANCE_REACH = 80.0           # metres between two areas' nearest spots to count them as neighbours           # DisplayBossHealthBar(state, entity, slot, NPC_name id)


class GameData:
    """Everything the marker kinds need, read once: map parts/events per map, texts, params."""

    def __init__(self, game: Path):
        from .formats import bnd3, fmg, param, paramdef
        from . import refdata
        self.game = game
        self.maps: dict[str, tuple[list, list]] = {}
        for path in sorted((game / "map" / "MapStudio").glob("m1*_00_00.msb")):
            from .formats import msb
            self.maps[path.name[:6]] = (msb.read_parts(path), msb.read_events(path))
        self.fmg: dict[str, dict[int, str]] = {}
        for f in bnd3.BND3.read(_read_dcx(game / "msg" / "ENGLISH" / "item.msgbnd.dcx")).files:
            key = f.name.split("\\")[-1].rstrip("_.fmg").rstrip("_")
            self.fmg.setdefault(key, {}).update(fmg.read(f.data))
        dex = paramdef.Paramdex(refdata.paramdex_dir("DS1R"))
        self.params: dict[str, tuple] = {}
        for f in bnd3.BND3.read(_read_dcx(game / "param" / "GameParam" / "GameParam.parambnd.dcx")).files:
            name = f.name.split("\\")[-1].split(".")[0]
            if name in ("NpcParam", "ItemLotParam"):
                p = param.Param.read(f.data)
                self.params[name] = (p, dex.get(p.param_type, p.row_size) if dex.available else None)

    def text(self, fmg_name: str, text_id: int) -> str:
        return (self.fmg.get(fmg_name, {}).get(text_id) or "").strip()

    def entity_parts(self):
        """entity id -> (map, part) over all maps."""
        out = {}
        for map_id, (parts, _) in self.maps.items():
            for p in parts:
                if p.entity_id > 0:
                    out.setdefault(p.entity_id, (map_id, p))
        return out


def _emevd(game: Path, map_id: str):
    from .formats import emevd
    path = game / "event" / f"{map_id}_00_00.emevd.dcx"
    return emevd.EMEVD.read(_read_dcx(path)) if path.exists() else None


def _ints(args: bytes) -> tuple:
    return struct.unpack_from(f"<{len(args) // 4}i", bytes(args))


def bosses(data: GameData) -> list:
    """Every boss health bar the map scripts can show, placed on that boss's map part."""
    parts = data.entity_parts()
    out, seen = [], set()
    for map_id in data.maps:
        e = _emevd(data.game, map_id)
        for ev in (e.events if e else []):
            for ins in ev.instructions:
                if (ins.bank, ins.id) != BOSS_BAR or len(ins.args) < 12:
                    continue
                _, entity, _, name_id = struct.unpack_from("<iihh", bytes(ins.args))
                name = data.text("NPC_name", name_id)
                if entity in parts and name and (name, entity) not in seen:
                    seen.add((name, entity))
                    m, p = parts[entity]
                    if not any(o[1] == name and math.dist(o[3], p.position) < 50 for o in out):
                        out.append(("boss", name, m, p.position))
    return out


def fog_gates(data: GameData, boss_markers: list) -> list:
    """Fog walls: object parts used by events that play the walk-through-fog animation. Their
    entities are either written in the event or passed to it by InitializeEvent."""
    out, seen = [], set()
    for map_id, (parts, _) in data.maps.items():
        e = _emevd(data.game, map_id)
        if not e:
            continue
        objects = {p.entity_id: p for p in parts if p.type == 1 and p.entity_id > 0}
        fog_events = {ev.id for ev in e.events for ins in ev.instructions
                      if (ins.bank, ins.id) == (2003, 18) and FOG_ANIMATION in _ints(ins.args)}
        candidates = set()
        for ev in e.events:
            for ins in ev.instructions:
                a = _ints(ins.args)
                if ev.id in fog_events:
                    candidates.update(a)
                if (ins.bank, ins.id) == (2000, 0) and len(a) > 2 and a[1] in fog_events:
                    candidates.update(a[2:])
        for entity in sorted(candidates & objects.keys()):
            p = objects[entity]
            if any(math.dist(p.position, q) < 3 for q in seen):
                continue  # the two sides of one gate
            seen.add(p.position)
            near = min(boss_markers, key=lambda b: math.dist(b[3], p.position), default=None)
            where = near[1] if near and math.dist(near[3], p.position) < 60 else MAP_NAMES.get(map_id, map_id)
            out.append(("boss", f"Fog gate ({where})", map_id, p.position))
    return out


def npcs(data: GameData) -> list:
    """Characters you can speak to: enemy parts with a talk script, named by their NpcParam row."""
    p, _ = data.params.get("NpcParam", (None, None))
    names = {r.id: (r.name or "").strip() for r in p.rows} if p else {}
    out = []
    for map_id, (parts, _) in data.maps.items():
        for part in parts:
            if part.type != 2 or len(part.type_ints) < 5 or part.type_ints[4] <= 0:
                continue
            name = names.get(part.type_ints[3], "")
            if not name or name.lower() in ("bonfire", "dummy") or name.startswith("["):
                continue
            if any(o[1] == name and math.dist(o[3], part.position) < 5 for o in out):
                continue
            out.append(("npc", name, map_id, part.position))
    return out


def sellers(data: GameData) -> set:
    """Everyone with a shop: ShopLineupParam row names start with "[<owner>]" (DSMapStudio
    names, e.g. "[Undead Merchant - Male] Humanity", "[Giant Blacksmith] ..."). Blacksmiths sell too."""
    import re
    from .formats import bnd3, param as _param
    words = set()
    for f in bnd3.BND3.read(_read_dcx(data.game / "param" / "GameParam" / "GameParam.parambnd.dcx")).files:
        if f.name.split("\\")[-1].split(".")[0] != "ShopLineupParam":
            continue
        for row in _param.Param.read(f.data).rows:
            m = re.match(r"\[([^\]]+)\]", (row.name or "").strip())
            if m and m.group(1) != "Attunement":
                words.add(m.group(1).split(" - ")[0])
    return words


def split_merchants(data: GameData, npc_markers: list) -> list:
    """NPCs whose name holds a shop owner's first word ("Andre of Astora" ~ "[Andre]", "Blacksmith Rickert"
    ~ "[Rickert of Vinheim]", "Giant" ~ "[Giant Blacksmith]") become kind "merchant"."""
    owners = sellers(data)
    generic = {"Undead", "Crestfallen", "Giant", "Knight", "Lady"}   # first words several people share

    def sells(name: str) -> bool:
        base = name.split(" - ")[0]
        return any(o in base or base in o or (o.split()[0] not in generic and o.split()[0] in base.split())
                   for o in owners)
    return [("merchant" if sells(name) else kind, name, m, pos) for kind, name, m, pos in npc_markers]


def items(data: GameData) -> list:
    """Item pickups: treasure events (type 4) on a corpse or chest part, named from their item lots."""
    lots, dfn = data.params.get("ItemLotParam", (None, None))
    if not lots or not dfn:
        return []
    out = []
    for map_id, (parts, events) in data.maps.items():
        for ev in events:
            if ev.type != 4 or not (0 <= ev.type_data[1] < len(parts)):
                continue
            names = []
            for lot_id in ev.type_data[2:7]:
                row = lots.find(lot_id) if lot_id > 0 else None
                if not row:
                    continue
                v = dfn.decode(row.data)
                for k in range(1, 9):
                    item, cat = v.get(f"lotItemId{k:02d}", 0), v.get(f"lotItemCategory{k:02d}", 0)
                    name = data.text(ITEM_CATEGORIES.get(cat & 0xF0000000, ""), item) if item > 0 else ""
                    if name and name not in names:
                        names.append(name)
            if names:
                out.append(("item", ", ".join(names[:3]), map_id, parts[ev.type_data[1]].position))
    return out


# Collision-based entrances (exact version). Collision parts (type 5): type data byte 0 is the hit filter,
# 8 on normal ground (others: kill planes, camera and enemy-only walls...). A collision without a place name
# belongs to its map's default area, whose Place_name id is the map number x 10 (m10_01 -> 1010 Undead Burg,
# m15_01 -> 1510 Anor Londo; every DSR map has one).
HIT_FILTER_GROUND = 8
FLOOR_NORMAL_Y = 0.5    # floor triangles: |normal y| >= 0.5. Two areas meet where their floors touch, or where
                        # one's walls stand on the other's (ladder shafts: Darkroot Basin -> Valley of Drakes),
                        # the latter only for two areas whose floors never touch (inside towers and the Great
                        # Hollow's trunk they made extra markers). Walls side by side or a floor against a wall
                        # don't count.
CONTACT_STEP = 1.0      # metres between sample points on the ground surfaces (and the contact grid's cell size)
CONTACT_REACH = 1.0     # two areas' ground within this distance = they meet
COARSE_CELL = 8.0       # first pass: only sample triangles in 8 m cells where two areas could meet
CLUSTER_CELL = 5.0      # contacts of one pair are grouped through 5 m cells two apart (~15 m)
MIN_CONTACTS = 3        # fewer contact points than this = a stray touch, not a way through


def map_default_place(map_id: str) -> int:
    return int(map_id[1:3] + map_id[5] + "0")


def map_links(data: GameData) -> set:
    """Pairs of maps the game loads together: connect-collision parts (type 11) name the other map in
    type data bytes 4-5 (area, block). Maps that don't link overlap in space without meeting (the Kiln
    sits where the Tomb of the Giants is; Tomb and Quelaag's Domain cross)."""
    links = set()
    for map_id, (parts, _) in data.maps.items():
        for part in parts:
            if part.type == 11 and len(part.type_raw) >= 6:
                other = f"m{part.type_raw[4]:02d}_{part.type_raw[5]:02d}"
                links.add(frozenset((map_id, other)))
    return links


def _rotate(v, rotation):
    """MSB rotation in degrees (x, y, z). Only y rotations occur on DSR collisions (180 and one -90 copy)."""
    rx, ry, rz = (math.radians(a) for a in rotation)
    x, y, z = v
    if rx:
        y, z = y * math.cos(rx) - z * math.sin(rx), y * math.sin(rx) + z * math.cos(rx)
    if rz:
        x, y = x * math.cos(rz) - y * math.sin(rz), x * math.sin(rz) + y * math.cos(rz)
    if ry:
        x, z = x * math.cos(ry) + z * math.sin(ry), -x * math.sin(ry) + z * math.cos(ry)
    return x, y, z


def ground_surfaces(data: GameData) -> list:
    """[(place id, map id, [(a, b, c, is_floor)])] in world space, ground-filter collisions only."""
    from .formats import hkx
    out = []
    for map_id, (parts, _) in data.maps.items():
        folder = data.game / "map" / f"{map_id}_00_00"
        if not folder.is_dir():
            continue
        collisions = hkx.map_collisions(folder)
        for part in parts:
            if part.type != 5 or not part.type_raw or part.type_raw[0] != HIT_FILTER_GROUND:
                continue
            place = part.place_name() or map_default_place(map_id)
            if not data.text("Place_name", place) or part.model not in collisions:
                continue
            rotated = any(part.rotation)
            tris = []
            for vertices, triangles in collisions[part.model]:
                world = [tuple(c + o for c, o in zip(_rotate(v, part.rotation) if rotated else v, part.position))
                         for v in vertices]
                for i, j, k in triangles:
                    a, b, c = world[i], world[j], world[k]
                    u = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
                    w = (c[0] - a[0], c[1] - a[1], c[2] - a[2])
                    nx, ny, nz = u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]
                    length = math.sqrt(nx * nx + ny * ny + nz * nz)
                    if length:
                        tris.append((a, b, c, abs(ny) >= FLOOR_NORMAL_Y * length))
            if tris:
                out.append((place, map_id, tris))
    return out


def _cells(lo, hi, size):
    return [(x, y, z) for x in range(math.floor(lo[0] / size), math.floor(hi[0] / size) + 1)
            for y in range(math.floor(lo[1] / size), math.floor(hi[1] / size) + 1)
            for z in range(math.floor(lo[2] / size), math.floor(hi[2] / size) + 1)]


def entrances(data: GameData) -> list:
    """Area entrances from the collision shapes, or the approximate method if they can't be read."""
    try:
        found = collision_entrances(data)
    except (OSError, ValueError, KeyError, IndexError, struct.error):
        found = []
    return merge_entrance_pairs(found or approximate_entrances(data))


ENTRANCE_PAIR_REACH = 10.0   # metres: "A (from B)" and "B (from A)" this close are one crossing


def merge_entrance_pairs(markers: list) -> list:
    """Each crossing is found from both sides ("Sen's Fortress (from Undead Parish)" and "Undead Parish
    (from Sen's Fortress)", 1 m apart): the compass showed both icons side by side (user, build 5a test:
    "only one is necessary"). Pairs within ENTRANCE_PAIR_REACH become one marker "A / B" (names sorted)
    halfway between; a side without a partner keeps its name."""
    import re
    parsed = []
    for m in markers:
        hit = re.fullmatch(r"(.*) \(from (.*)\)", m[1])
        parsed.append((hit.group(1), hit.group(2)) if hit else None)
    used = set()
    out = []
    for i, m in enumerate(markers):
        if i in used:
            continue
        partner = None
        if parsed[i]:
            dst, src = parsed[i]
            near = [j for j in range(len(markers)) if j not in used and j != i and parsed[j] == (src, dst)
                    and math.dist(markers[j][3], m[3]) <= ENTRANCE_PAIR_REACH]
            partner = min(near, key=lambda j: math.dist(markers[j][3], m[3])) if near else None
        if partner is None:
            out.append(m)
            continue
        used.add(partner)
        other = markers[partner]
        mid = tuple((a + b) / 2 for a, b in zip(m[3], other[3]))
        out.append((m[0], " / ".join(sorted(parsed[i])), m[2], mid))
    return out


def collision_entrances(data: GameData) -> list:
    """Where the collisions of two different areas meet (within CONTACT_REACH; see FLOOR_NORMAL_Y), in the
    same map or in two maps the game loads together. One marker per stretch of contact (~15 m), on the side of the area
    being entered, named "<Area> (from <Other area>)"."""
    surfaces = ground_surfaces(data)
    links = map_links(data)
    names = {place: data.text("Place_name", place) for place, _, _ in surfaces}

    def meet(a, b):   # a, b = (place, map)
        return names[a[0]] != names[b[0]] and (a[1] == b[1] or frozenset((a[1], b[1])) in links)

    def touch(sa, sb):   # samples (point, is_floor, triangle bottom y, triangle top y)
        if math.dist(sa[0], sb[0]) > CONTACT_REACH or sa[1] != sb[1]:
            return False
        return sa[1] or abs(sa[3] - sb[2]) <= CONTACT_REACH or abs(sb[3] - sa[2]) <= CONTACT_REACH

    # Pass 1: coarse cells where two areas that can meet both have ground.
    coarse: dict = {}
    for place, map_id, tris in surfaces:
        for a, b, c, _ in tris:
            lo = [min(a[k], b[k], c[k]) - CONTACT_REACH for k in range(3)]
            hi = [max(a[k], b[k], c[k]) + CONTACT_REACH for k in range(3)]
            for cell in _cells(lo, hi, COARSE_CELL):
                coarse.setdefault(cell, set()).add((place, map_id))
    hot = {cell for cell, keys in coarse.items()
           if len(keys) > 1 and any(meet(x, y) for x in keys for y in keys)}
    # Pass 2: sample those triangles every CONTACT_STEP metres into a fine grid.
    fine: dict = {}
    for place, map_id, tris in surfaces:
        key = (place, map_id)
        for a, b, c, floor in tris:
            lo = [min(a[k], b[k], c[k]) - CONTACT_REACH for k in range(3)]
            hi = [max(a[k], b[k], c[k]) + CONTACT_REACH for k in range(3)]
            if not any(cell in hot for cell in _cells(lo, hi, COARSE_CELL)):
                continue
            bottom, top = lo[1] + CONTACT_REACH, hi[1] - CONTACT_REACH
            n = max(1, math.ceil(max(math.dist(a, b), math.dist(b, c), math.dist(a, c)) / CONTACT_STEP))
            for i in range(n + 1):
                for j in range(n + 1 - i):
                    p = tuple(a[k] + (b[k] - a[k]) * i / n + (c[k] - a[k]) * j / n for k in range(3))
                    cell = tuple(math.floor(v / CONTACT_STEP) for v in p)
                    fine.setdefault(cell, {}).setdefault((key, floor), (p, floor, bottom, top))
    # Contacts: points of two areas that can meet, within CONTACT_REACH.
    reach = math.ceil(CONTACT_REACH / CONTACT_STEP)
    offsets = [(dx, dy, dz) for dx in range(-reach, reach + 1) for dy in range(-reach, reach + 1)
               for dz in range(-reach, reach + 1)]
    contacts: dict = {}   # (from name, to name, by floor) -> {point on the 'to' side: map}
    for cell, here in fine.items():
        for dx, dy, dz in offsets:
            there = fine.get((cell[0] + dx, cell[1] + dy, cell[2] + dz))
            if not there:
                continue
            for (a, _), sa in here.items():
                for (b, _), sb in there.items():
                    if meet(a, b) and touch(sa, sb):
                        contacts.setdefault((names[a[0]], names[b[0]], sa[1]), {})[sb[0]] = b[1]
    out = []
    for (src, dst, floor), points in sorted(contacts.items()):
        if not floor and (src, dst, True) in contacts:
            continue
        for group in _clusters(list(points)):
            if len(group) < MIN_CONTACTS:
                continue
            centre = [sum(p[k] for p in group) / len(group) for k in range(3)]
            spot = min(group, key=lambda p: math.dist(p, centre))
            out.append(("entrance", f"{dst} (from {src})", points[spot], spot))
    return out


def _clusters(points: list) -> list:
    """Group points whose CLUSTER_CELL cells are within two cells of each other (~15 m)."""
    cells: dict = {}
    for p in points:
        cells.setdefault(tuple(math.floor(v / CLUSTER_CELL) for v in p), []).append(p)
    seen, groups = set(), []
    for start in cells:
        if start in seen:
            continue
        seen.add(start)
        stack, group = [start], []
        while stack:
            cell = stack.pop()
            group += cells[cell]
            for dx in range(-2, 3):
                for dy in range(-2, 3):
                    for dz in range(-2, 3):
                        nxt = (cell[0] + dx, cell[1] + dy, cell[2] + dz)
                        if nxt in cells and nxt not in seen:
                            seen.add(nxt)
                            stack.append(nxt)
        groups.append(group)
    return groups


def approximate_entrances(data: GameData) -> list:
    """Fallback when the collision files can't be read. Area entrances, APPROXIMATE: collision parts carry the area-name id but their shapes are in
    separate Havok files, so each area is located by the parts standing on its collisions (objects,
    enemies, spawn points, dummies). For each pair of neighbouring areas, the entrance is put on the spot
    inside the area that is closest to the other area, within ENTRANCE_REACH (80 m; 40 m found only 16)."""
    spots: dict[int, list] = {}
    for map_id, (parts, _) in data.maps.items():
        for part in parts:
            if part.type in (1, 2, 4, 9, 10) and len(part.type_ints) > 7 and 0 <= part.type_ints[7] < len(parts):
                place = parts[part.type_ints[7]].place_name()
                if place:
                    spots.setdefault(place, []).append((map_id, part.position))
    out = []
    names = {k: data.text("Place_name", k) for k in spots}
    for a, pa in spots.items():
        for b, pb in spots.items():
            if a == b or not names[a] or not names[b] or names[a] == names[b]:
                continue
            if (a in ISOLATED_PLACES or b in ISOLATED_PLACES) and {a, b} != ISOLATED_PLACES:
                continue
            best = min(((math.dist(x[1], y[1]), y) for x in pa for y in pb), default=None, key=lambda t: t[0])
            if best and best[0] < ENTRANCE_REACH:
                map_id, pos = best[1]
                if not any(o[1].startswith(names[b] + " ") and math.dist(o[3], pos) < 15 for o in out):
                    out.append(("entrance", f"{names[b]} (from {names[a]})", map_id, pos))
    return out


def all_markers(game: Path) -> list:
    data = GameData(game)
    boss = bosses(data)
    return bonfires(game) + boss + fog_gates(data, boss) + split_merchants(data, npcs(data)) + items(data) + entrances(data)


def write_markers(game: Path, target: Path) -> int:
    markers = all_markers(game)
    lines = [f"{kind}\t{name}\t{map_id}\t{x:.2f}\t{y:.2f}\t{z:.2f}" for kind, name, map_id, (x, y, z) in markers]
    target.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(markers)


AREA_CELL = 4.0   # metres; the area map is a grid of AREA_CELL x AREA_CELL columns


def write_areas(data: GameData, target: Path, surfaces: list | None = None) -> int:
    """Area map for the stats panel: for every 4 m column (x, z) that an area's floor crosses, the
    floor's lowest and highest y. The add-on picks the column entry whose floor is nearest under the
    player. Ground collisions only; unnamed ground takes its map's default name."""
    cells = {}
    for place, _, tris in surfaces if surfaces is not None else ground_surfaces(data):
        for a, b, c, is_floor in tris:
            if not is_floor:
                continue
            xs, ys, zs = (a[0], b[0], c[0]), (a[1], b[1], c[1]), (a[2], b[2], c[2])
            for ix in range(math.floor(min(xs) / AREA_CELL), math.floor(max(xs) / AREA_CELL) + 1):
                for iz in range(math.floor(min(zs) / AREA_CELL), math.floor(max(zs) / AREA_CELL) + 1):
                    lo, hi = cells.get((ix, iz, place), (1e9, -1e9))
                    cells[(ix, iz, place)] = (min(lo, min(ys)), max(hi, max(ys)))
    names = {}
    lines = []
    for (ix, iz, place), (lo, hi) in sorted(cells.items()):
        name = names.setdefault(place, data.text("Place_name", place))
        lines.append(f"{ix}\t{iz}\t{lo:.1f}\t{hi:.1f}\t{name}")
    target.write_text(f"# cell {AREA_CELL}\n" + "\n".join(lines) + "\n", encoding="utf-8")
    return len(lines)


MINIMAP_CELL = 1.0     # metres per minimap cell
MINIMAP_CHUNK = 32     # cells per chunk side
MINIMAP_MERGE = 1.0    # floors of one map closer than this in one cell are one floor (slopes, doubled faces)


def minimap_floors(surfaces: list) -> tuple:
    """({(ix, iz): [(height, map index)]} sorted by height, map ids), from ground_surfaces(). A floor triangle gives a
    height to every cell whose centre it covers (barycentric y); one too small to cover a centre gives its
    centroid's cell the mean height, so thin walkways don't vanish."""
    maps = sorted({map_id for _, map_id, _ in surfaces})
    index = {m: i for i, m in enumerate(maps)}
    cells: dict = {}
    c = MINIMAP_CELL
    for _, map_id, tris in surfaces:
        mi = index[map_id]
        for a, b, t, is_floor in tris:
            if not is_floor:
                continue
            ax, az, bx, bz, tx, tz = a[0], a[2], b[0], b[2], t[0], t[2]
            den = (bz - tz) * (ax - tx) + (tx - bx) * (az - tz)
            if abs(den) < 1e-9:
                continue
            hit = False
            for ix in range(math.floor(min(ax, bx, tx) / c), math.floor(max(ax, bx, tx) / c) + 1):
                px = (ix + 0.5) * c
                for iz in range(math.floor(min(az, bz, tz) / c), math.floor(max(az, bz, tz) / c) + 1):
                    pz = (iz + 0.5) * c
                    l1 = ((bz - tz) * (px - tx) + (tx - bx) * (pz - tz)) / den
                    l2 = ((tz - az) * (px - tx) + (ax - tx) * (pz - tz)) / den
                    l3 = 1.0 - l1 - l2
                    if l1 >= -1e-6 and l2 >= -1e-6 and l3 >= -1e-6:
                        cells.setdefault((ix, iz), []).append((l1 * a[1] + l2 * b[1] + l3 * t[1], mi))
                        hit = True
            if not hit:
                key = (math.floor((ax + bx + tx) / 3 / c), math.floor((az + bz + tz) / 3 / c))
                cells.setdefault(key, []).append(((a[1] + b[1] + t[1]) / 3, mi))
    for key, floors in cells.items():
        floors.sort()
        merged: list = []
        for h, mi in floors:
            same = [k for k in range(len(merged)) if merged[k][1] == mi and h - merged[k][0] < MINIMAP_MERGE]
            if same:
                merged[same[-1]] = (h, mi)   # keep the higher end of a slope
            else:
                merged.append((h, mi))
        cells[key] = merged[:255]
    return cells, maps


def write_minimap(data: GameData, target: Path, surfaces: list | None = None) -> tuple:
    """Binary floor map for the add-on's minimap, little-endian:
    "FKMM", u32 version 1, f32 cell size (m), u32 chunk side (cells);
    u32 map count, then 8-byte map ids ("m10_01", zero padded);
    u32 link count, then u16 pairs of map indices that the game loads together (connect collisions);
    u32 chunk count, then per chunk: i32 chunk x, i32 chunk z, u32 floor count, u8 floors per cell
    (side*side, cell index = z*side + x), then the floors in cell order: i16 height in decimetres, u8 map, u8 0.
    Returns (cells, floors)."""
    cells, maps = minimap_floors(surfaces if surfaces is not None else ground_surfaces(data))
    index = {m: i for i, m in enumerate(maps)}
    links = sorted(tuple(sorted(index[m] for m in pair)) for pair in map_links(data)
                   if len(pair) == 2 and all(m in index for m in pair))
    side = MINIMAP_CHUNK
    chunks: dict = {}
    for (ix, iz), floors in cells.items():
        chunks.setdefault((ix // side, iz // side), {})[(ix % side, iz % side)] = floors
    out = bytearray(b"FKMM" + struct.pack("<IfI", 1, MINIMAP_CELL, side))
    out += struct.pack("<I", len(maps))
    for m in maps:
        out += m.encode("ascii")[:8].ljust(8, b"\0")
    out += struct.pack("<I", len(links))
    for a, b in links:
        out += struct.pack("<HH", a, b)
    out += struct.pack("<I", len(chunks))
    total = 0
    for (cx, cz), chunk in sorted(chunks.items()):
        counts = bytearray(side * side)
        body = bytearray()
        for lz in range(side):
            for lx in range(side):
                floors = chunk.get((lx, lz), ())
                counts[lz * side + lx] = len(floors)
                for h, mi in floors:
                    body += struct.pack("<hBB", max(-32768, min(32767, round(h * 10))), mi, 0)
        n = len(body) // 4
        total += n
        out += struct.pack("<iiI", cx, cz, n) + counts + body
    target.write_bytes(bytes(out))
    return len(cells), total


def read_minimap(path: Path) -> dict:
    """The file write_minimap writes, back as {"cell", "maps", "links", "cells": {(ix, iz): [(height, map id)]}}."""
    raw = path.read_bytes()
    if raw[:4] != b"FKMM":
        raise ValueError("not a minimap file")
    _, cell, side = struct.unpack_from("<IfI", raw, 4)
    pos = 16
    (nmaps,) = struct.unpack_from("<I", raw, pos); pos += 4
    maps = [raw[pos + 8 * i:pos + 8 * i + 8].rstrip(b"\0").decode("ascii") for i in range(nmaps)]
    pos += 8 * nmaps
    (nlinks,) = struct.unpack_from("<I", raw, pos); pos += 4
    links = [struct.unpack_from("<HH", raw, pos + 4 * i) for i in range(nlinks)]
    pos += 4 * nlinks
    (nchunks,) = struct.unpack_from("<I", raw, pos); pos += 4
    cells = {}
    for _ in range(nchunks):
        cx, cz, n = struct.unpack_from("<iiI", raw, pos); pos += 12
        counts = raw[pos:pos + side * side]; pos += side * side
        for k, count in enumerate(counts):
            if count:
                floors = []
                for _ in range(count):
                    h, mi, _ = struct.unpack_from("<hBB", raw, pos); pos += 4
                    floors.append((h / 10, maps[mi]))
                cells[(cx * side + k % side, cz * side + k // side)] = floors
    return {"cell": cell, "maps": maps, "links": links, "cells": cells}


def _pct(rate: float, what: str) -> str:
    """A multiplier as players read it: 1.5 -> "+50% what", 0.5 -> "-50% what", 3 -> "x3 what"."""
    if rate >= 2:
        return f"x{rate:g} {what}"
    return f"{(rate - 1) * 100:+.0f}% {what}"


_ELEMENTS = (("physics", "physical"), ("magic", "magic"), ("fire", "fire"), ("thunder", "lightning"))


def describe_effect(f: dict) -> list[str]:
    """What a SpEffectParam row does, in short phrases from its stat fields (field names from Paramdex;
    defaults: rates 1, flat values 0). Fields with no clear meaning for players are left out."""
    out: list[str] = []

    def rate(key: str, what: str):
        v = f.get(key, 1.0)
        if isinstance(v, (int, float)) and abs(v - 1.0) > 1e-4 and v > 0:
            out.append(_pct(v, what))

    def per_element(suffix: str, what: str, flat: bool = False):
        vals = {name: f.get(key + suffix, 0 if flat else 1.0) for key, name in _ELEMENTS}
        base = 0 if flat else 1.0
        changed = {n: v for n, v in vals.items() if isinstance(v, (int, float)) and abs(v - base) > 1e-4}
        if not changed:
            return
        same = len(changed) == 4 and len(set(changed.values())) == 1
        groups = [("", next(iter(changed.values())))] if same else [(n + " ", v) for n, v in changed.items()]
        if not same:  # equal values share one phrase: "+25 magic, fire and lightning defence"
            by: dict = {}
            for n, v in changed.items():
                by.setdefault(v, []).append(n)
            groups = [((", ".join(ns[:-1]) + " and " + ns[-1] if len(ns) > 1 else ns[0]) + " ", v) for v, ns in by.items()]
        for name, v in groups:
            label = f"{name}{what}" if name or what != "defence" else "all defence"
            out.append(f"{v:+g} {label}" if flat else _pct(v, label))

    rate("maxHpRate", "max HP")
    rate("maxStaminaRate", "max stamina")
    rate("equipWeightChangeRate", "equip load")
    per_element("AttackPowerRate", "damage")
    per_element("AttackRate", "damage")
    per_element("Diffence", "defence", flat=True)
    per_element("DiffenceRate", "defence")
    cuts = {k: f.get(k + "DamageCutRate", 1.0) for k in ("slash", "blow", "thrust", "neutral", "magic", "fire", "thunder")}
    changed = {k: v for k, v in cuts.items() if isinstance(v, (int, float)) and abs(v - 1.0) > 1e-4}
    if changed:
        if len(set(changed.values())) == 1 and len(changed) >= 4:
            out.append(_pct(next(iter(changed.values())), "damage taken"))
        else:
            names = {"slash": "slash", "blow": "strike", "thrust": "thrust", "neutral": "physical",
                     "magic": "magic", "fire": "fire", "thunder": "lightning"}
            out += [_pct(v, names[k] + " damage taken") for k, v in changed.items()]
    v = f.get("staminaRecoverChangeSpeed", 0)
    if v:
        out.append(f"{v:+g} stamina regen")
    v = f.get("changeSuperArmorPoint", 0)
    if v:
        out.append(f"{v:+g} poise")
    for key, what in (("registPoizonChangeRate", "poison resistance"), ("registIllnessChangeRate", "toxic resistance"),
                      ("registBloodChangeRate", "bleed resistance"), ("registCurseChangeRate", "curse resistance")):
        rate(key, what)
    rate("soulRate", "souls")
    rate("fallDamageRate", "fall damage")
    v = f.get("changeHpPoint", 0)
    if v and v < 0:
        every = f.get("motionInterval", 0) or 1
        out.append(f"+{-v:g} HP every {every:g} s")
    v = f.get("conditionHp", -1.0)
    if out and isinstance(v, (int, float)) and 0 < v < 100:
        out[-1] += f" (HP under {v:g}%)"
    return out


def write_effects(data: GameData, target: Path) -> int:
    """Every SpEffectParam row for the character panel: id, icon (-1 = none), name, shown (1 = an effect
    players know: it has an icon, or a ring or item gives it) and what it does. "What it does" comes from
    the stat fields (describe_effect); for a ring or item without such fields, the game's own short
    description. The add-on recognises effect ids in memory with the full list."""
    from .formats import param as _param
    from . import refdata
    from .formats import bnd3, paramdef
    dex = paramdef.Paramdex(refdata.paramdex_dir("DS1R"))
    rows, given = {}, {}  # given: effect id -> (item kind, item id) of the ring or item that gives it
    for f in bnd3.BND3.read(_read_dcx(data.game / "param" / "GameParam" / "GameParam.parambnd.dcx")).files:
        pname = f.name.split("\\")[-1].split(".")[0]
        if pname not in ("SpEffectParam", "EquipParamAccessory", "EquipParamGoods"):
            continue
        p = _param.Param.read(f.data)
        dfn = dex.get(p.param_type, p.row_size)
        if pname == "SpEffectParam":
            rows = {row.id: (row, dfn.decode(row.data)) for row in p.rows}
            continue
        kind = "Accessory" if pname == "EquipParamAccessory" else "Goods"
        for row in p.rows:
            ref = dfn.decode(row.data).get("refId", -1)
            if isinstance(ref, int) and ref > 0 and (ref not in given or kind == "Accessory"):
                given[ref] = (kind, row.id)
    lines = []
    for rid, (row, fields) in rows.items():
        icon = fields["iconId"]
        name = (row.name or "").strip()
        for prefix in ("[Spell] ", "[Item] ", "[Miracle] ", "[Pyromancy] "):
            name = name.removeprefix(prefix)
        what = describe_effect(fields)
        src = given.get(rid)
        if src:
            name = data.text(f"{src[0]}_name", src[1]) or name
            game_text = data.text(f"{src[0]}_description", src[1])
            # The game's text when the fields miss the point: a trade-off ("..., but halves HP") or a
            # condition the fields don't carry (Leo Ring: counter attacks only).
            if game_text and (not what or " but " in game_text or "counter" in game_text.lower()):
                what = [game_text]
        shown = 1 if (icon >= 0 or (src and src[0] == "Accessory")) else 0
        clean = lambda s: s.replace("\t", " ").replace("\n", " ")
        lines.append(f"{rid}\t{icon}\t{clean(name)}\t{shown}\t{clean(', '.join(what))}")
    target.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(lines)


def write_equipment(data: GameData, target: Path) -> int:
    """Weights for the stats panel's equip load: w = weapon (per infusion row; +levels share it),
    p = armour, r = ring. Names from item.msgbnd."""
    from .formats import param as _param, bnd3, paramdef
    from . import refdata
    dex = paramdef.Paramdex(refdata.paramdex_dir("DS1R"))
    kinds = {"EquipParamWeapon": ("w", "Weapon_name"), "EquipParamProtector": ("p", "Armor_name"),
             "EquipParamAccessory": ("r", "Accessory_name")}
    lines = []
    for f in bnd3.BND3.read(_read_dcx(data.game / "param" / "GameParam" / "GameParam.parambnd.dcx")).files:
        name = f.name.split("\\")[-1].split(".")[0]
        if name not in kinds:
            continue
        kind, fmg_name = kinds[name]
        p = _param.Param.read(f.data)
        dfn = dex.get(p.param_type, p.row_size)
        for row in p.rows:
            weight = dfn.decode(row.data)["weight"]
            lines.append(f"{kind}\t{row.id}\t{weight:.2f}\t{data.text(fmg_name, row.id)}")
    target.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(lines)


if __name__ == "__main__":
    import collections
    game_dir = Path(sys.argv[1])
    out = game_dir / "FirekeeperCompass-markers.tsv"
    count = write_markers(game_dir, out)
    kinds = collections.Counter(line.split("\t")[0] for line in out.read_text(encoding="utf-8").splitlines())
    print(f"Wrote {count} markers: " + ", ".join(f"{k} {n}" for k, n in kinds.items()))
    data = GameData(game_dir)
    surfaces = ground_surfaces(data)
    cells, floors = write_minimap(data, game_dir / "FirekeeperCompass-minimap.bin", surfaces)
    print(f"Wrote the minimap: {cells} cells, {floors} floors")
    from . import route
    tris, links = route.write_route(route.build(game_dir, data.maps), game_dir / "FirekeeperCompass-route.bin")
    print(f"Wrote the route graph: {tris} navmesh triangles, {links} links")
    print(f"Wrote {write_areas(data, game_dir / 'FirekeeperCompass-areas.tsv', surfaces)} area cells, "
          f"{write_effects(data, game_dir / 'FirekeeperCompass-effects.tsv')} effects, "
          f"{write_equipment(data, game_dir / 'FirekeeperCompass-equipment.tsv')} equipment weights")
