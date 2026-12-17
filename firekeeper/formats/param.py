"""PARAM: a table of fixed-size rows, keyed by row ID.

Supported now: the 32-bit layout used by Dark Souls / Dark Souls Remastered.
Planned: the 64-bit layout (Dark Souls III, Elden Ring), where row offsets are
64-bit and the param type name is stored by offset. Those raise
UnsupportedFormat for now.

Writing follows the layout SoulsFormats (DSMapStudio) produces, which the game
accepts: header, row table, data, then row names.
"""
import struct

from .dcx import UnsupportedFormat

NAME_ENCODING = "shift_jis"


class Row:
    __slots__ = ("id", "name_raw", "data")

    def __init__(self, id, name_raw, data):
        self.id = id
        self.name_raw = name_raw      # bytes or None (no name)
        self.data = bytearray(data)

    @property
    def name(self):
        if not self.name_raw:
            return ""
        return self.name_raw.decode(NAME_ENCODING, "replace")

    @name.setter
    def name(self, value):
        self.name_raw = value.encode(NAME_ENCODING, "replace") if value else None

    def copy(self):
        return Row(self.id, self.name_raw, bytes(self.data))


def peek_type(data: bytes) -> str:
    """The param type name (e.g. SP_EFFECT_PARAM_ST) without parsing rows."""
    return data[0x0C:0x2C].split(b"\0")[0].decode("ascii", "replace")


class Param:
    def __init__(self):
        self.param_type = ""
        self.type_block = b""         # 0x0C..0x2C, kept verbatim
        self.unk06 = 0
        self.version = 0
        self.tail_flags = b"\0\0\0\0"  # 0x2C..0x30 (big endian, format flags)
        self.row_size = 0
        self.gap = b""                # bytes between row table and data
        self.blob = b""               # bytes between data and names (rare)
        self.rows = []

    # -- helpers ---------------------------------------------------------
    def find(self, row_id):
        for r in self.rows:
            if r.id == row_id:
                return r
        return None

    def index(self):
        return {r.id: r for r in self.rows}

    def sort(self):
        self.rows.sort(key=lambda r: r.id)

    # -- I/O ---------------------------------------------------------------
    @classmethod
    def read(cls, data: bytes, row_size_hint=None):
        p = cls()
        big = data[0x2C]
        fmt2d, fmt2e = data[0x2D], data[0x2E]
        if big:
            raise UnsupportedFormat("Big-endian params (console versions) are not supported")
        if fmt2d & 0x04 or fmt2d & 0x80:
            raise UnsupportedFormat(
                "64-bit param layout (Dark Souls III / Elden Ring) is not supported yet")
        strings_off, data_start, p.unk06, p.version, count = struct.unpack_from("<IHHHH", data, 0)
        p.type_block = data[0x0C:0x2C]
        p.param_type = p.type_block.split(b"\0")[0].decode("ascii", "replace")
        p.tail_flags = data[0x2C:0x30]
        table = [struct.unpack_from("<iII", data, 0x30 + i * 12) for i in range(count)]
        table_end = 0x30 + count * 12
        offsets = [t[1] for t in table]
        if count > 1:
            p.row_size = offsets[1] - offsets[0]
        elif row_size_hint:
            p.row_size = row_size_hint
        else:
            # a single row: it runs until the names (or strings offset)
            names = [t[2] for t in table if t[2]]
            end = min(names) if names else strings_off
            p.row_size = end - offsets[0] if count else 0
        if count and offsets[0] != data_start:
            data_start = offsets[0]
        p.gap = data[table_end:data_start] if data_start >= table_end else b""
        data_end = data_start + count * p.row_size
        name_offs = [t[2] for t in table if t[2]]
        names_start = min(name_offs) if name_offs else data_end
        p.blob = data[data_end:names_start] if names_start > data_end else b""
        for rid, doff, noff in table:
            name = None
            if noff:
                name = data[noff:data.index(b"\0", noff)]
            p.rows.append(Row(rid, name, data[doff:doff + p.row_size]))
        return p

    def write(self) -> bytes:
        count = len(self.rows)
        if count > 0xFFFF:
            raise ValueError("Too many rows for this param format")
        table_end = 0x30 + count * 12
        data_start = table_end + len(self.gap)
        data_end = data_start + count * self.row_size
        names_start = data_end + len(self.blob)
        names = bytearray()
        name_offs = []
        pool = {}  # identical names are stored once, like SoulsFormats does
        for r in self.rows:
            if r.name_raw is None:
                name_offs.append(0)
            elif r.name_raw in pool:
                name_offs.append(pool[r.name_raw])
            else:
                pool[r.name_raw] = names_start + len(names)
                name_offs.append(pool[r.name_raw])
                names += r.name_raw + b"\0"
        out = bytearray()
        out += struct.pack("<IHHHH", names_start, data_start & 0xFFFF, self.unk06, self.version, count)
        out += self.type_block
        out += self.tail_flags
        for i, r in enumerate(self.rows):
            if len(r.data) != self.row_size:
                raise ValueError(f"Row {r.id} has {len(r.data)} bytes, expected {self.row_size}")
            out += struct.pack("<iII", r.id, data_start + i * self.row_size, name_offs[i])
        out += self.gap
        for r in self.rows:
            out += r.data
        out += self.blob
        out += names
        return bytes(out)
