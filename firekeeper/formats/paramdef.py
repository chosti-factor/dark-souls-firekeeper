"""Paramdex definitions: turn raw param rows into named, typed fields.

Reads the community Paramdex format (as shipped with DSMapStudio/Smithbox):
  <game>/Defs/*.xml   field layout (types, bitfields, arrays, defaults)
  <game>/Meta/*.xml   English descriptions, enums, references between params
  <game>/Names/*.txt  community row names ("id name" per line)
"""
import math
import os
import re
import struct
import xml.etree.ElementTree as ET

TYPES = {
    # type: (struct code, size)
    "s8": ("b", 1), "u8": ("B", 1), "s16": ("h", 2), "u16": ("H", 2),
    "s32": ("i", 4), "u32": ("I", 4), "f32": ("f", 4), "f64": ("d", 8),
    "b32": ("i", 4), "angle32": ("f", 4),
    "dummy8": (None, 1), "fixstr": (None, 1), "fixstrW": (None, 2),
}
DEF_RE = re.compile(r"^\s*(\w+)\s+(\w+)\s*(?:\[(\d+)\])?\s*(?::\s*(\d+))?\s*(?:=\s*(\S+))?\s*$")


class Field:
    __slots__ = ("name", "type", "offset", "size", "count", "bit_offset", "bits",
                 "default", "minimum", "maximum", "increment", "description",
                 "alt_name", "enum", "refs", "is_bool", "sort_id")

    @property
    def editable(self):
        return self.type not in ("dummy8", "fixstr", "fixstrW") or self.bits is not None

    @property
    def label(self):
        return self.alt_name or self.name

    def read(self, data):
        if self.bits is not None:
            unit = struct.unpack_from("<" + {1: "B", 2: "H", 4: "I"}[self.size], data, self.offset)[0]
            return (unit >> self.bit_offset) & ((1 << self.bits) - 1)
        if self.type == "fixstr":
            return data[self.offset:self.offset + self.size].split(b"\0")[0].decode("shift_jis", "replace")
        if self.type == "fixstrW":
            return data[self.offset:self.offset + self.size].decode("utf-16-le", "replace").split("\0")[0]
        if self.type == "dummy8":
            return data[self.offset:self.offset + self.size].hex()
        code, size = TYPES[self.type]
        if self.count > 1:
            return list(struct.unpack_from(f"<{self.count}{code}", data, self.offset))
        v = struct.unpack_from("<" + code, data, self.offset)[0]
        if code in "fd":
            v = clean_float(v)
        return v

    def write(self, data: bytearray, value):
        if self.bits is not None:
            code, size = TYPES.get(self.type, ("B", 1))
            ucode = "<" + {1: "B", 2: "H", 4: "I"}[size]
            unit = struct.unpack_from(ucode, data, self.offset)[0]
            mask = ((1 << self.bits) - 1) << self.bit_offset
            v = int(value)
            if v < 0 or v >= (1 << self.bits):
                raise ValueError(f"{self.name} must be between 0 and {(1 << self.bits) - 1}")
            struct.pack_into(ucode, data, self.offset, (unit & ~mask) | (v << self.bit_offset))
            return
        if self.type == "dummy8":
            raw = bytes.fromhex(value) if isinstance(value, str) else bytes(value)
            if len(raw) != self.size:
                raise ValueError(f"{self.name} needs exactly {self.size} bytes")
            data[self.offset:self.offset + self.size] = raw
            return
        if self.type in ("fixstr", "fixstrW"):
            enc = value.encode("shift_jis" if self.type == "fixstr" else "utf-16-le")
            if len(enc) > self.size:
                raise ValueError(f"{self.name} is limited to {self.size} bytes")
            data[self.offset:self.offset + self.size] = enc.ljust(self.size, b"\0")
            return
        code, size = TYPES[self.type]
        if self.count > 1:
            vals = list(value)
            struct.pack_into(f"<{self.count}{code}", data, self.offset, *vals)
            return
        if code in "fd":
            v = float(value)
        else:
            v = int(value)
            lo, hi = int_range(code)
            if not lo <= v <= hi:
                raise ValueError(f"{self.name} must be between {lo} and {hi}")
        struct.pack_into("<" + code, data, self.offset, v)


def int_range(code):
    bits = struct.calcsize(code) * 8
    if code.islower():
        return -(1 << (bits - 1)), (1 << (bits - 1)) - 1
    return 0, (1 << bits) - 1


def clean_float(v):
    """Shortest decimal that maps back to the same 32-bit float (1.0 not 0.9999999)."""
    if math.isnan(v) or math.isinf(v):
        return v
    for digits in range(1, 10):
        s = float(f"{v:.{digits}g}")
        if struct.pack("<f", s) == struct.pack("<f", v):
            return s
    return v


class ParamDef:
    def __init__(self, param_type, fields, row_size, meta_self=None):
        self.param_type = param_type
        self.fields = fields
        self.by_name = {f.name: f for f in fields}
        self.row_size = row_size
        self.description = (meta_self or {}).get("Wiki", "")

    def decode(self, data):
        return {f.name: f.read(data) for f in self.fields}


def _parse_def(path):
    root = ET.parse(path).getroot()
    param_type = root.findtext("ParamType")
    fields = []
    offset = 0
    bit_unit = None  # (type, size, start offset, bits used)
    for el in root.find("Fields"):
        m = DEF_RE.match(el.get("Def"))
        if not m:
            raise ValueError(f"Cannot parse field '{el.get('Def')}' in {path}")
        typ, name, count, bits, default = m.groups()
        count = int(count) if count else 1
        f = Field()
        f.name, f.type, f.count = name, typ, count
        f.default = default
        f.minimum = el.findtext("Minimum")
        f.maximum = el.findtext("Maximum")
        f.increment = el.findtext("Increment")
        f.sort_id = int(el.findtext("SortID") or 0)
        f.description = ""
        f.alt_name = None
        f.enum = None
        f.refs = None
        f.is_bool = False
        size = TYPES[typ][1] if typ in TYPES else 1
        if bits is not None:
            unit_type = "u8" if typ == "dummy8" else typ
            usize = TYPES[unit_type][1]
            if (bit_unit is None or bit_unit[0] != unit_type
                    or bit_unit[3] + int(bits) > usize * 8):
                bit_unit = [unit_type, usize, offset, 0]
                offset += usize
            f.type = unit_type
            f.offset = bit_unit[2]
            f.bit_offset = bit_unit[3]
            f.bits = int(bits)
            f.size = usize
            bit_unit[3] += int(bits)
        else:
            bit_unit = None
            f.offset = offset
            f.bit_offset = 0
            f.bits = None
            f.size = size * count
            offset += f.size
        fields.append(f)
    return param_type, fields, offset


def _parse_meta(path):
    """Return (field_meta, enums, self_meta)."""
    if not os.path.exists(path):
        return {}, {}, {}
    root = ET.parse(path).getroot()
    enums = {}
    for en in root.iter("Enum"):
        enums[en.get("Name")] = [(int(o.get("Value"), 0), o.get("Name")) for o in en.iter("Option")]
    fields = {}
    fel = root.find("Field")
    if fel is not None:
        for child in fel:
            fields[child.tag] = dict(child.attrib)
    self_el = root.find("Self")
    return fields, enums, (dict(self_el.attrib) if self_el is not None else {})


def _parse_names(path):
    names = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8-sig") as fh:
            for line in fh:
                line = line.rstrip("\r\n")
                if not line:
                    continue
                rid, _, name = line.partition(" ")
                try:
                    names[int(rid)] = name
                except ValueError:
                    pass
    return names


class Paramdex:
    """All definitions for one game, loaded lazily."""

    def __init__(self, root):
        self.root = root
        self._defs = {}
        self._names = {}
        self._enums = {}
        self._index = None

    @property
    def available(self):
        return os.path.isdir(os.path.join(self.root, "Defs"))

    def _build_index(self):
        self._index = {}
        ddir = os.path.join(self.root, "Defs")
        if not os.path.isdir(ddir):
            return
        for fn in os.listdir(ddir):
            if fn.lower().endswith(".xml"):
                path = os.path.join(ddir, fn)
                with open(path, encoding="utf-8-sig") as fh:
                    m = re.search(r"<ParamType>([^<]+)</ParamType>", fh.read(2000))
                if m:
                    self._index[m.group(1).strip()] = fn[:-4]

    def get(self, param_type, row_size=None):
        if self._index is None:
            self._build_index()
        if param_type in self._defs:
            d = self._defs[param_type]
        else:
            stem = self._index.get(param_type)
            d = None
            if stem:
                ptype, fields, size = _parse_def(os.path.join(self.root, "Defs", stem + ".xml"))
                fmeta, enums, smeta = _parse_meta(os.path.join(self.root, "Meta", stem + ".xml"))
                self._enums.update(enums)
                for f in fields:
                    m = fmeta.get(f.name, {})
                    f.description = (m.get("Wiki") or "").replace("\\n", "\n").replace("%%", "%")
                    f.alt_name = m.get("AltName")
                    f.enum = m.get("Enum")
                    f.refs = m.get("Refs")
                    f.is_bool = "IsBool" in m
                d = ParamDef(ptype, fields, size, smeta)
            self._defs[param_type] = d
        if d is not None and row_size is not None and d.row_size != row_size:
            return None  # layout doesn't match this file: fall back to raw bytes
        return d

    def enum(self, name):
        return self._enums.get(name)

    def row_names(self, param_name):
        if param_name not in self._names:
            self._names[param_name] = _parse_names(os.path.join(self.root, "Names", param_name + ".txt"))
        return self._names[param_name]
