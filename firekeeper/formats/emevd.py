"""EMEVD: event scripts (event/*.emevd.dcx).

Supported now: the Dark Souls / Dark Souls Remastered layout (32-bit, version 0xCC).
Planned: the 64-bit layout used by Dark Souls III and Elden Ring (same structure,
wider offsets), which raises UnsupportedFormat for now.

An event is a list of instructions (bank, id, packed argument bytes) plus
"parameters" that copy bytes from the event's initialisation arguments into
an instruction's arguments at run time.
"""
import struct

from .dcx import UnsupportedFormat


class Instruction:
    __slots__ = ("bank", "id", "args", "layer")

    def __init__(self, bank, id, args=b"", layer=None):
        self.bank, self.id, self.args, self.layer = bank, id, bytes(args), layer

    def key(self):
        return (self.bank, self.id, self.args, self.layer)

    def __eq__(self, other):
        return isinstance(other, Instruction) and self.key() == other.key()

    def __hash__(self):
        return hash(self.key())


class Parameter:
    __slots__ = ("instr_index", "target_start", "source_start", "byte_count", "unk")

    def __init__(self, instr_index, target_start, source_start, byte_count, unk=0):
        self.instr_index, self.target_start = instr_index, target_start
        self.source_start, self.byte_count, self.unk = source_start, byte_count, unk

    def key(self):
        return (self.instr_index, self.target_start, self.source_start, self.byte_count, self.unk)


class Event:
    __slots__ = ("id", "rest", "instructions", "parameters")

    def __init__(self, id, rest=0, instructions=None, parameters=None):
        self.id, self.rest = id, rest
        self.instructions = instructions or []
        self.parameters = parameters or []

    def key(self):
        return (self.rest, tuple(i.key() for i in self.instructions),
                tuple(p.key() for p in self.parameters))

    def same_as(self, other):
        return other is not None and self.key() == other.key()

    def __eq__(self, other):
        return isinstance(other, Event) and self.id == other.id and self.key() == other.key()

    def __hash__(self):
        return hash((self.id, self.key()))

    def initialized_events(self):
        """Event ids this event starts with 'Initialize Event' (2000[00])."""
        out = []
        for ins in self.instructions:
            if ins.bank == 2000 and ins.id == 0 and len(ins.args) >= 8:
                out.append(struct.unpack_from("<i", ins.args, 4)[0])
        return out

    def copy(self):
        return Event(self.id, self.rest,
                     [Instruction(*i.key()) for i in self.instructions],
                     [Parameter(*p.key()) for p in self.parameters])


class EMEVD:
    def __init__(self):
        self.header = b"EVD\0\0\0\0\0"
        self.version = 0xCC
        self.events = []
        self.linked_files = []   # offsets into the strings block
        self.strings = b""

    def find(self, event_id):
        for e in self.events:
            if e.id == event_id:
                return e
        return None

    @classmethod
    def read(cls, d: bytes):
        if d[:4] != b"EVD\0":
            raise ValueError("Not an event script (EVD)")
        if d[4]:
            raise UnsupportedFormat("Big-endian event scripts are not supported")
        if d[5] == 0xFF:
            raise UnsupportedFormat(
                "64-bit event scripts (Dark Souls III / Elden Ring) are not supported yet")
        m = cls()
        m.header = d[:8]
        m.version = struct.unpack_from("<I", d, 8)[0]
        (ev_n, ev_o, in_n, in_o, _un, _uo, ly_n, ly_o, pa_n, pa_o,
         lf_n, lf_o, ar_l, ar_o, st_l, st_o) = struct.unpack_from("<16i", d, 0x10)
        layers = {}
        for k in range(ly_n):
            two, mask, z, neg, one = struct.unpack_from("<iIiii", d, ly_o + k * 20)
            layers[k * 20] = mask
        for k in range(ev_n):
            eid, icount, ioff, pcount, poff, rest, _pad = struct.unpack_from("<7i", d, ev_o + k * 28)
            ev = Event(eid, rest)
            for j in range(icount):
                bank, iid, alen, aoff, loff, _p = struct.unpack_from("<6i", d, in_o + ioff + j * 24)
                args = d[ar_o + aoff: ar_o + aoff + alen] if alen > 0 else b""
                layer = layers.get(loff) if loff >= 0 else None
                ev.instructions.append(Instruction(bank, iid, args, layer))
            for j in range(pcount):
                ev.parameters.append(Parameter(*struct.unpack_from("<5i", d, pa_o + poff + j * 20)))
            m.events.append(ev)
        m.linked_files = list(struct.unpack_from(f"<{lf_n}i", d, lf_o)) if lf_n else []
        m.strings = d[st_o:st_o + st_l]
        return m

    def write(self) -> bytes:
        events = bytearray()
        instrs = bytearray()
        args = bytearray()
        params = bytearray()
        layer_masks = []
        n_instr = n_param = 0
        for ev in self.events:
            for ins in ev.instructions:
                if ins.layer is not None and ins.layer not in layer_masks:
                    layer_masks.append(ins.layer)
        for ev in self.events:
            ioff = len(instrs)
            for ins in ev.instructions:
                aoff = len(args)
                args += ins.args
                args += bytes(-len(args) % 4)
                loff = layer_masks.index(ins.layer) * 20 if ins.layer is not None else -1
                instrs += struct.pack("<6i", ins.bank, ins.id, len(ins.args), aoff, loff, 0)
                n_instr += 1
            poff = len(params) if ev.parameters else -1
            for p in ev.parameters:
                params += struct.pack("<5i", *p.key())
                n_param += 1
            events += struct.pack("<7i", ev.id, len(ev.instructions),
                                  ioff, len(ev.parameters), poff, ev.rest, 0)
        args += bytes(4)
        layers = b"".join(struct.pack("<iIiii", 2, m, 0, -1, 1) for m in layer_masks)
        ev_o = 0x54
        in_o = ev_o + len(events)
        ly_o = in_o + len(instrs)
        ar_o = ly_o + len(layers)
        pa_o = ar_o + len(args)
        lf_o = pa_o + len(params)
        linked = struct.pack(f"<{len(self.linked_files)}i", *self.linked_files)
        st_o = lf_o + len(linked)
        size = st_o + len(self.strings)
        head = bytearray(self.header) + struct.pack("<II", self.version, size)
        head += struct.pack("<16i", len(self.events), ev_o, n_instr, in_o, 0, ly_o,
                            len(layer_masks), ly_o, n_param, pa_o,
                            len(self.linked_files), lf_o, len(args), ar_o,
                            len(self.strings), st_o)
        head += bytes(4)
        return bytes(head + events + instrs + layers + args + params + linked + self.strings)
