"""DCX: FromSoftware's compression wrapper.

Supported now: DFLT (zlib), used by Dark Souls Remastered and Dark Souls III.
Planned: KRAK (Oodle Kraken, Elden Ring / Sekiro, needs the game's oo2core DLL)
and ZSTD (newer Elden Ring regulation files). Those raise UnsupportedFormat for now.
"""
import struct
import zlib


class UnsupportedFormat(Exception):
    pass


class DcxInfo:
    """What we need to re-compress a file the same way it was read."""

    def __init__(self, kind="DFLT", level=9):
        self.kind = kind
        self.level = level

    def __repr__(self):
        return f"DcxInfo({self.kind!r}, level={self.level})"


def is_dcx(data: bytes) -> bool:
    return data[:4] == b"DCX\0"


def decompress(data: bytes):
    """Return (payload, DcxInfo). Non-DCX data is returned unchanged with info None."""
    if not is_dcx(data):
        return data, None
    if data[0x18:0x1C] != b"DCS\0" or data[0x24:0x28] != b"DCP\0":
        raise UnsupportedFormat("Unrecognised DCX header layout")
    kind = data[0x28:0x2C].decode("ascii", "replace")
    usize, csize = struct.unpack_from(">II", data, 0x1C)
    if kind != "DFLT":
        raise UnsupportedFormat(
            f"DCX compression '{kind}' is not supported yet "
            "(DFLT only; KRAK/ZSTD are planned for Elden Ring)")
    level = data[0x30]
    dca = data.index(b"DCA\0", 0x2C)
    header_len = struct.unpack_from(">I", data, dca + 4)[0]
    # Lenient: some mods ship streams without the zlib end checksum (MTD Update, DSR 4K UE Patch 1's
    # item.msgbnd). The data still decodes in full; the header's size is the check that counts.
    d = zlib.decompressobj()
    payload = d.decompress(data[dca + header_len:]) + d.flush()
    if len(payload) != usize:
        raise ValueError(f"DCX size mismatch: header says {usize}, got {len(payload)}")
    return payload, DcxInfo(kind, level or 9)


def compress(payload: bytes, info: DcxInfo) -> bytes:
    if info is None:
        return payload
    if info.kind != "DFLT":
        raise UnsupportedFormat(f"Cannot write DCX compression '{info.kind}' yet")
    z = zlib.compress(payload, info.level)
    header = b"".join([
        b"DCX\0", struct.pack(">IIIII", 0x10000, 0x18, 0x24, 0x24, 0x2C),
        b"DCS\0", struct.pack(">II", len(payload), len(z)),
        b"DCP\0", b"DFLT", struct.pack(">I", 0x20),
        bytes([info.level, 0, 0, 0]), struct.pack(">III", 0, 0, 0),
        struct.pack(">I", 0x00010100),
        b"DCA\0", struct.pack(">I", 8),
    ])
    return header + z
