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
    entity_id: int = -1
    # The first 12 ints of the type data. Enemies (type 2): [2] think param, [3] NpcParam id,
    # [4] talk id (0 = can't be spoken to), [6] chara init, [7] collision part index.
    # Collisions (type 5): the place-name id (area banner) is the 19th short, see place_name().
    type_ints: tuple = ()
    type_raw: bytes = b""

    def place_name(self) -> int:
        """Collision parts only: the area-name text id (Place_name FMG), 0 if none. Negative values in
        the file seem to mean the same area without its banner; their absolute value is returned."""
        if self.type != 5 or len(self.type_raw) < 38:
            return 0
        value = struct.unpack_from("<h", self.type_raw, 36)[0]
        return 0 if value == -1 else abs(value)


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


def _type_data(data: bytes, at: int) -> tuple[tuple, bytes]:
    raw = data[at:at + 0x30].ljust(0x30, b"\0")  # the last part can end before 0x30 bytes
    return struct.unpack_from("<12i", raw), raw


def read_parts(path: str | Path) -> list[Part]:
    data = Path(path).read_bytes()
    sections = read_sections(data)
    models = [_cstr(data, o + struct.unpack_from("<i", data, o)[0]) for o in sections["MODEL_PARAM_ST"]]
    parts = []
    for o in sections["PARTS_PARAM_ST"]:
        name_offset, part_type, _, model_index = struct.unpack_from("<iiii", data, o)
        model = models[model_index] if 0 <= model_index < len(models) else ""
        base, type_data = struct.unpack_from("<ii", data, o + 0x58)
        parts.append(Part(_cstr(data, o + name_offset), part_type, model,
                          struct.unpack_from("<3f", data, o + 0x14), struct.unpack_from("<3f", data, o + 0x20),
                          struct.unpack_from("<i", data, o + base)[0],
                          *_type_data(data, o + type_data)))
    return parts


@dataclass
class MsbEvent:
    name: str
    type: int
    entity_id: int
    type_data: tuple
    # Treasure events (type 4): type_data[1] = part index of the corpse/chest, [2..6] item lot ids.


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
                               struct.unpack_from("<8i", data[o + type_data:o + type_data + 32].ljust(32, b"\0"))))
    return events
