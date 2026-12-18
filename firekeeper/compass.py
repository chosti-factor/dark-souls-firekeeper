"""Marker list for the Firekeeper Compass add-on, built from the game's map files.

Writes FirekeeperCompass-markers.tsv next to the add-on: one marker per line,
kind <TAB> name <TAB> map <TAB> x <TAB> y <TAB> z (world coordinates, y is up).

Run: python -m firekeeper.compass "<game folder>"
"""
from __future__ import annotations

import math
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


def bonfires(game: Path) -> list[tuple[str, str, str, tuple[float, float, float]]]:
    out: list[tuple[str, str, str, tuple[float, float, float]]] = []
    for msb in sorted((game / "map" / "MapStudio").glob("m1*_00_00.msb")):
        map_id = msb.name[:6]
        for part in read_parts(msb):
            if part.model != BONFIRE_MODEL:
                continue
            # Oolacile's grid of copies (o0200_02xx) sits in an unused arena; skip it.
            if map_id == "m12_01" and part.name.split("_")[-1].startswith("02"):
                continue
            # The same bonfire is often placed in two neighbouring maps: keep one.
            if any(math.dist(part.position, other[3]) < 2.0 for other in out):
                continue
            out.append(("bonfire", f"Bonfire ({MAP_NAMES.get(map_id, map_id)})", map_id, part.position))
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
