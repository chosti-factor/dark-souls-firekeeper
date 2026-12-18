"""Read-only reader for Dark Souls (Remastered) map layout files, MSB (map/MapStudio/*.msb).

Layout worked out from the game's own files: four sections (MODEL_PARAM_ST, EVENT_PARAM_ST,
POINT_PARAM_ST, PARTS_PARAM_ST), each an int 0, a name offset and count+1 entry offsets, the
last one pointing at the next section (0 after the last). Part entries start with name offset,
type, type index, model index, a path offset, then position, rotation and scale (3 floats each);
offsets are relative to the entry.

Positions are in one world space shared by the maps (checked in game: the player's position at
the Firelink Shrine bonfire matches the bonfire object in m10_02 within 1 m).
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from pathlib import Path


@dataclass
class Part:
    name: str
    type: int
    model: str
    position: tuple[float, float, float]
    rotation: tuple[float, float, float]


def _cstr(data: bytes, offset: int) -> str:
    end = data.index(b"\0", offset)
    return data[offset:end].decode("cp932", "replace")


def read_sections(data: bytes) -> dict[str, list[int]]:
    sections: dict[str, list[int]] = {}
    offset = 0
    while True:
        _, name_offset, count = struct.unpack_from("<iii", data, offset)
        offsets = struct.unpack_from(f"<{count}i", data, offset + 12)
        sections[_cstr(data, name_offset)] = list(offsets[:-1])
        offset = offsets[-1]
        if offset == 0:
            return sections


def read_parts(path: str | Path) -> list[Part]:
    data = Path(path).read_bytes()
    sections = read_sections(data)
    models = [_cstr(data, o + struct.unpack_from("<i", data, o)[0]) for o in sections["MODEL_PARAM_ST"]]
    parts = []
    for o in sections["PARTS_PARAM_ST"]:
        name_offset, part_type, _, model_index = struct.unpack_from("<iiii", data, o)
        model = models[model_index] if 0 <= model_index < len(models) else ""
        parts.append(Part(_cstr(data, o + name_offset), part_type, model,
                          struct.unpack_from("<3f", data, o + 0x14), struct.unpack_from("<3f", data, o + 0x20)))
    return parts


@dataclass
class MsbEvent:
    name: str
    type: int
    entity_id: int
    type_data: tuple[int, int, int, int]


def read_points(path: str | Path) -> dict[int, tuple[float, float, float]]:
    """Point (region) index -> position. Entries: name offset, ?, index, shape, position at +0x10."""
    data = Path(path).read_bytes()
    points = {}
    for o in read_sections(data)["POINT_PARAM_ST"]:
        index = struct.unpack_from("<i", data, o + 8)[0]
        points[index] = struct.unpack_from("<3f", data, o + 0x10)
    return points


def read_events(path: str | Path) -> list[MsbEvent]:
    """Events: name offset, event index, type, type index, base data offset, type data offset.
    Base data: part index, point index, entity id. Spawn points (type 8) keep their point index
    in the first int of the type data."""
    data = Path(path).read_bytes()
    events = []
    for o in read_sections(data)["EVENT_PARAM_ST"]:
        name_offset, _, event_type, _, base, type_data = struct.unpack_from("<6i", data, o)
        entity = struct.unpack_from("<i", data, o + base + 8)[0]
        events.append(MsbEvent(_cstr(data, o + name_offset), event_type, entity,
                               struct.unpack_from("<4i", data, o + type_data)))
    return events
