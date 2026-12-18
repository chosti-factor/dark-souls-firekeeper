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


def write_markers(game: Path, target: Path) -> int:
    markers = bonfires(game)
    lines = [f"{kind}\t{name}\t{map_id}\t{x:.2f}\t{y:.2f}\t{z:.2f}" for kind, name, map_id, (x, y, z) in markers]
    target.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(markers)


if __name__ == "__main__":
    game_dir = Path(sys.argv[1])
    count = write_markers(game_dir, game_dir / "FirekeeperCompass-markers.tsv")
    print(f"Wrote {count} markers")
