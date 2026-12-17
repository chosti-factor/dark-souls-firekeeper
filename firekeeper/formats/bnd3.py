"""BND3: the archive format holding Dark Souls Remastered param files.

Later games use BND4 (Dark Souls II/III, Elden Ring); that will be a sibling module
exposing the same BinderFile / read / write interface.
"""
import struct


def _reverse_bits(b: int) -> int:
    return int(f"{b:08b}"[::-1], 2)


# Binder format flags, in SoulsFormats' (bit-reversed) numbering.
BIG_ENDIAN, IDS, NAMES1, NAMES2, LONG_OFFSETS, COMPRESSION = 0x01, 0x02, 0x04, 0x08, 0x10, 0x20


class BinderFile:
    def __init__(self, id, name, data, flags=0x40):
        self.id = id
        self.name = name          # full internal path, e.g. N:\FRPG\...\SpEffectParam.param
        self.data = data
        self.flags = flags

    @property
    def short_name(self):
        return self.name.replace("/", "\\").split("\\")[-1] if self.name else str(self.id)


class BND3:
    def __init__(self):
        self.version = b"07D7R6\0\0"
        self.raw_format = 0x74
        self.big_endian = 0
        self.bit_big_endian = 0
        self.unk0f = 0
        self.unk18 = 0
        self.unk1c = 0
        self.files = []

    @property
    def format(self):
        return self.raw_format if self.bit_big_endian else _reverse_bits(self.raw_format)

    def _layout(self):
        f = self.format
        if f & LONG_OFFSETS:
            raise NotImplementedError("BND3 with 64-bit offsets is not supported")
        e = ">" if (self.big_endian or f & BIG_ENDIAN) else "<"
        return e, bool(f & IDS), bool(f & (NAMES1 | NAMES2)), bool(f & COMPRESSION)

    @classmethod
    def read(cls, data: bytes):
        if data[:4] != b"BND3":
            raise ValueError("Not a BND3 archive")
        b = cls()
        b.version = data[4:0xC]
        b.raw_format, b.big_endian, b.bit_big_endian, b.unk0f = data[0xC:0x10]
        e, has_id, has_name, has_usize = b._layout()
        count = struct.unpack_from(e + "i", data, 0x10)[0]
        b.unk18, b.unk1c = struct.unpack_from(e + "ii", data, 0x18)
        off = 0x20
        for _ in range(count):
            flags = data[off]
            csize, doff = struct.unpack_from(e + "ii", data, off + 4)
            p = off + 12
            fid = name = None
            if has_id:
                fid = struct.unpack_from(e + "i", data, p)[0]; p += 4
            if has_name:
                noff = struct.unpack_from(e + "i", data, p)[0]; p += 4
                name = data[noff:data.index(b"\0", noff)].decode("shift_jis")
            if has_usize:
                p += 4
            b.files.append(BinderFile(fid, name, data[doff:doff + csize], flags))
            off = p
        return b

    def write(self) -> bytes:
        e, has_id, has_name, has_usize = self._layout()
        entry_size = 12 + 4 * (has_id + has_name + has_usize)
        names_start = 0x20 + entry_size * len(self.files)
        names = bytearray()
        name_offsets = []
        for f in self.files:
            name_offsets.append(names_start + len(names))
            if has_name:
                names += f.name.encode("shift_jis") + b"\0"
        headers_end = names_start + len(names)
        out = bytearray()
        out += b"BND3" + self.version
        out += bytes([self.raw_format, self.big_endian, self.bit_big_endian, self.unk0f])
        out += struct.pack(e + "iiii", len(self.files), headers_end, self.unk18, self.unk1c)
        entry_pos = len(out)
        out += bytes(entry_size * len(self.files))
        out += names
        for i, f in enumerate(self.files):
            out += bytes(-len(out) % 0x10)
            doff = len(out)
            out += f.data
            entry = bytearray([f.flags, 0, 0, 0]) + struct.pack(e + "ii", len(f.data), doff)
            if has_id:
                entry += struct.pack(e + "i", f.id)
            if has_name:
                entry += struct.pack(e + "i", name_offsets[i])
            if has_usize:
                entry += struct.pack(e + "i", len(f.data))
            out[entry_pos + i * entry_size: entry_pos + (i + 1) * entry_size] = entry
        return bytes(out)
