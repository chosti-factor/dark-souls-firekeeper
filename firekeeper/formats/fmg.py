"""Read-only reader for Dark Souls text files (FMG, little-endian, DS1 layout).

Header: group count at 0x0C, string count at 0x10, string offsets table at 0x14; groups from
0x1C, 12 bytes each (first string index, first id, last id). Strings are UTF-16LE, zero-ended.
"""
from __future__ import annotations

import struct


def read(data: bytes) -> dict[int, str]:
    group_count, _, offsets = struct.unpack_from("<iii", data, 0x0C)
    out: dict[int, str] = {}
    for g in range(group_count):
        index, first, last = struct.unpack_from("<iii", data, 0x1C + g * 12)
        for k in range(last - first + 1):
            o = struct.unpack_from("<i", data, offsets + 4 * (index + k))[0]
            if o:
                end = o
                while data[end:end + 2] != b"\0\0":
                    end += 2
                out[first + k] = data[o:end].decode("utf-16-le")
    return out
