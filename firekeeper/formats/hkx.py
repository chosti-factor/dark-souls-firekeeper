"""Read-only reader for Dark Souls Remastered's map collision files (Havok 2015 tagfiles).

Worked out from the game's own files (map/mXX_YY_00_00/hXX_YY_00_00.hkxbhd + .hkxbdt):

- The .hkxbhd/.hkxbdt pair is a split binder: the header file ("BHF3", same flags and 24-byte entries
  as BND3: flags, compressed size, data offset, id, name offset, size) indexes DCX-compressed files in
  the data file ("BDF3"). Each file is one collision model, e.g. "m10_01_00_00\\h1000B1A10.hkx.dcx" for
  the MSB collision model h1000B1.
- A tagfile is a tree of sections: big-endian uint32 size (top 2 bits: 1 = leaf), 4-byte tag. TAG0
  holds SDKV ("20150100"), DATA (the objects), TYPE (TSTR type names, TNAM type list, ...) and INDX
  (ITEM: 12-byte little-endian entries = type index | flags << 24, offset into DATA, count).
- TNAM: a varint count, then per type a varint TSTR index and its template parameters (name index,
  value; "t" parameters are type indices). Varints: 0xxxxxxx, 10xxxxxx +1 byte, 110xxxxx +2, 1110xxxx +3.
- Collision meshes are hkpStorageExtendedMeshShape mesh subparts: an item of hkVector4 (x, y, z, 0
  floats, in the model's space) followed by its triangle indices, hkUint16 (or hkUint32 / hkUint8) in
  groups of 4 (a, b, c, 0). The MSB collision part's position moves them into world space (checked: 1615
  of 1854 enemies are within 8 m of a vertex of the collision they stand on; the rest stand on large
  triangles). A few parts are also rotated about y.
"""
from __future__ import annotations

import struct
from pathlib import Path

from . import dcx


def read_split_binder(header: bytes, data: bytes) -> dict[str, bytes]:
    """BHF3 + BDF3 -> {file name: decompressed bytes}."""
    if header[:4] != b"BHF3" or data[:4] != b"BDF3":
        raise ValueError("Not a BHF3/BDF3 binder pair")
    count = struct.unpack_from("<i", header, 0x10)[0]
    out = {}
    for i in range(count):
        _, size, offset, _, name_offset, _ = struct.unpack_from("<6i", header, 0x20 + 24 * i)
        name = header[name_offset:header.index(b"\0", name_offset)].decode("shift_jis")
        out[name] = dcx.decompress(data[offset:offset + size])[0]
    return out


def _sections(data: bytes) -> dict[str, tuple[int, int]]:
    found: dict[str, tuple[int, int]] = {}

    def walk(offset: int, end: int):
        while offset + 8 <= end:
            raw = struct.unpack_from(">I", data, offset)[0]
            size, leaf = raw & 0x3FFFFFFF, raw >> 30
            if size < 8:
                raise ValueError("Bad tagfile section size")
            tag = data[offset + 4:offset + 8].decode("ascii", "replace")
            found.setdefault(tag, (offset + 8, offset + size))
            if leaf == 0:
                walk(offset + 8, offset + size)
            offset += size

    if data[4:8] != b"TAG0":
        raise ValueError("Not a Havok tagfile (TAG0)")
    walk(0, len(data))
    return found


def _varint(data: bytes, offset: int) -> tuple[int, int]:
    b = data[offset]
    if b < 0x80:
        return b, offset + 1
    for extra, mask in ((1, 0x3F), (2, 0x1F), (3, 0x0F)):
        if b < 0x100 - (0x80 >> extra):
            value = b & mask
            for k in range(1, extra + 1):
                value = value << 8 | data[offset + k]
            return value, offset + 1 + extra
    raise ValueError("Unsupported tagfile varint")


def type_names(data: bytes, sections=None) -> list[str]:
    """Type index -> plain type name (template parameters left out; index 0 = none)."""
    sections = sections or _sections(data)
    a, b = sections["TSTR"]
    strings = data[a:b].split(b"\0")
    offset, _ = sections["TNAM"]
    count, offset = _varint(data, offset)
    names = [""]
    for _ in range(1, count):
        name, offset = _varint(data, offset)
        params, offset = _varint(data, offset)
        for _ in range(params):
            _, offset = _varint(data, offset)
            _, offset = _varint(data, offset)
        names.append(strings[name].decode("ascii", "replace"))
    return names


def items(data: bytes) -> list[tuple[str, int, int]]:
    """(type name, absolute offset, count) for every ITEM entry."""
    sections = _sections(data)
    names = type_names(data, sections)
    base = sections["DATA"][0]
    a, b = sections["ITEM"]
    out = []
    for offset in range(a, b - 11, 12):
        kind, at, count = struct.unpack_from("<III", data, offset)
        index = kind & 0xFFFFFF
        out.append((names[index] if index < len(names) else "", base + at, count))
    return out


INDEX_FORMATS = {"hkUint16": "H", "hkUint32": "I", "hkUint8": "B"}


def meshes(data: bytes) -> list[tuple[list[tuple[float, float, float]], list[tuple[int, int, int]]]]:
    """The collision meshes of one tagfile: [(vertices, triangles)], world coordinates, y up."""
    found = []
    entries = items(data)
    for i, (name, offset, count) in enumerate(entries):
        if name not in ("hkVector4", "hkVector4f") or not count:
            continue
        vertices = [struct.unpack_from("<3f", data, offset + 16 * k) for k in range(count)]
        triangles = []
        nxt = entries[i + 1] if i + 1 < len(entries) else None
        if nxt and nxt[0] in INDEX_FORMATS and nxt[2] % 4 == 0:
            fmt = INDEX_FORMATS[nxt[0]]
            raw = struct.unpack_from(f"<{nxt[2]}{fmt}", data, nxt[1])
            for k in range(0, len(raw), 4):
                tri = raw[k:k + 3]
                if max(tri) < count:
                    triangles.append(tri)
        found.append((vertices, triangles))
    return found


def map_collisions(map_dir: str | Path) -> dict[str, list]:
    """A map folder's high-detail collisions (h*, not the low-detail l* files): {model name, e.g.
    'h1000B1': meshes}, in model space."""
    map_dir = Path(map_dir)
    out: dict[str, list] = {}
    for bhd in sorted(map_dir.glob("h*.hkxbhd")):
        files = read_split_binder(bhd.read_bytes(), bhd.with_suffix(".hkxbdt").read_bytes())
        for name, content in files.items():
            short = name.replace("/", "\\").split("\\")[-1].split(".")[0]   # h1000B1A10
            model = short[:-3] if len(short) > 3 and short[-3] == "A" else short
            out[model] = meshes(content)
    return out
