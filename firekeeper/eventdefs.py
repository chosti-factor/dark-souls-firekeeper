"""Readable event instructions, using an EMEDF file (DarkScript3's format)."""
import json
import re
import struct

# EMEDF argument type codes -> (struct code, size)
ARG_TYPES = {0: ("B", 1), 1: ("H", 2), 2: ("I", 4), 3: ("b", 1), 4: ("h", 2),
             5: ("i", 4), 6: ("f", 4), 8: ("I", 4)}


class EventDefs:
    def __init__(self, path):
        with open(path, encoding="utf-8-sig") as fh:
            txt = fh.read()
        # DarkScript3's file has // comments and trailing commas
        txt = re.sub(r"^\s*//.*$", "", txt, flags=re.M)
        txt = re.sub(r",(\s*[}\]])", r"\1", txt)
        data = json.loads(txt)
        self.enums = {e["name"]: {int(k): v for k, v in e["values"].items()}
                      for e in data.get("enums", [])}
        self.instrs = {}
        self.class_names = {}
        for c in data["main_classes"]:
            self.class_names[c["index"]] = c["name"]
            for i in c["instrs"]:
                self.instrs[(c["index"], i["index"])] = i

    def name(self, bank, iid):
        d = self.instrs.get((bank, iid))
        return d["name"] if d else f"Instruction {bank}[{iid:02d}]"

    def decode(self, bank, iid, args: bytes):
        """Return (name, [(arg name, value text)])."""
        d = self.instrs.get((bank, iid))
        if not d:
            return f"Instruction {bank}[{iid:02d}]", [("bytes", args.hex(" "))]
        out = []
        o = 0
        for a in d["args"]:
            code, size = ARG_TYPES.get(a["type"], ("i", 4))
            o = (o + size - 1) // size * size
            if o + size > len(args):
                break
            v = struct.unpack_from("<" + code, args, o)[0]
            o += size
            en = a.get("enum_name")
            if en and en in self.enums and v in self.enums[en]:
                v = self.enums[en][v]
            elif code == "f":
                v = round(v, 6)
            out.append((a["name"], str(v)))
        return d["name"], out

    def text(self, ins):
        name, args = self.decode(ins.bank, ins.id, ins.args)
        s = f"{name}({', '.join(f'{k}={v}' for k, v in args)})"
        if ins.layer is not None:
            s += f"  [layers {ins.layer:#x}]"
        return s
