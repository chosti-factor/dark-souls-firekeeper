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


def entrances(data: GameData) -> list:
    """Area entrances, APPROXIMATE: collision parts carry the area-name id but their shapes are in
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
    return bonfires(game) + boss + fog_gates(data, boss) + npcs(data) + items(data) + entrances(data)


def write_markers(game: Path, target: Path) -> int:
    markers = all_markers(game)
    lines = [f"{kind}\t{name}\t{map_id}\t{x:.2f}\t{y:.2f}\t{z:.2f}" for kind, name, map_id, (x, y, z) in markers]
    target.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(markers)


if __name__ == "__main__":
    import collections
    game_dir = Path(sys.argv[1])
    out = game_dir / "FirekeeperCompass-markers.tsv"
    count = write_markers(game_dir, out)
    kinds = collections.Counter(line.split("\t")[0] for line in out.read_text(encoding="utf-8").splitlines())
    print(f"Wrote {count} markers: " + ", ".join(f"{k} {n}" for k, n in kinds.items()))
