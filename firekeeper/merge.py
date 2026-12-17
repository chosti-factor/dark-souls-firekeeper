"""Three-way merging: vanilla + changes from several mods -> one merged file.

Every source is compared with vanilla. Changes are collected per smallest
meaningful unit:
  params: one field of one row  (param, row, field)   or a whole added/deleted row
  events: one whole event       (event id)            except "initializer" events
          (event 0 / 50 and any event several sources edit) which merge line by line
If two sources change the same unit to different values, that's a conflict:
the later source in priority order wins unless you pick otherwise.
"""
import difflib
import struct

from .formats import emevd as emevd_mod

ROW = "<row>"        # pseudo-field: the whole row (added / deleted)
NAME = "<name>"      # pseudo-field: the row's name (cosmetic, never a conflict)


class Change:
    __slots__ = ("key", "base", "values", "chosen", "label", "kind")

    def __init__(self, key, base, kind):
        self.key = key            # tuple
        self.base = base          # vanilla value (None if absent)
        self.values = {}          # source -> value (in priority order of insertion)
        self.chosen = None        # source whose value wins
        self.kind = kind
        self.label = ""

    @property
    def conflict(self):
        distinct = []
        for v in self.values.values():
            if v not in distinct:
                distinct.append(v)
        return len(distinct) > 1

    def winner_value(self):
        return self.values[self.chosen]


# ---------------------------------------------------------------- params ---

def _row_fields(pdef, row_size):
    """(name, reader, writer) for each comparable unit of a row."""
    if pdef is not None:
        return [(f.name, f.read, f.write) for f in pdef.fields]
    units = []
    for off in range(0, row_size, 4):
        size = min(4, row_size - off)

        def rd(data, off=off, size=size):
            return bytes(data[off:off + size]).hex()

        def wr(data, value, off=off, size=size):
            data[off:off + size] = bytes.fromhex(value)
        units.append((f"@0x{off:03X}", rd, wr))
    return units


def _freeze(v):
    return tuple(v) if isinstance(v, list) else v


def diff_param(base_p, mod_p, pdef):
    """Yield (row_id, field, base_value, new_value) for every difference."""
    base_rows = base_p.index() if base_p else {}
    mod_rows = mod_p.index()
    units = _row_fields(pdef, mod_p.row_size)
    for rid, mrow in mod_rows.items():
        brow = base_rows.get(rid)
        if brow is None:
            yield rid, ROW, None, (bytes(mrow.data), mrow.name_raw)
            continue
        if mrow.name_raw != brow.name_raw:
            yield rid, NAME, brow.name_raw, mrow.name_raw
        if mrow.data == brow.data:
            continue
        for name, rd, _ in units:
            a, b = rd(brow.data), rd(mrow.data)
            if a != b:
                yield rid, name, _freeze(a), _freeze(b)
    for rid, brow in base_rows.items():
        if rid not in mod_rows:
            yield rid, ROW, (bytes(brow.data), brow.name_raw), None


class ParamMerge:
    """Merge plan for one .parambnd file."""

    def __init__(self, base_bundle, sources, paramdex, include_names=True):
        """sources: list of (label, ParamBundle) lowest priority first."""
        self.base = base_bundle
        self.sources = [s for s, _ in sources]
        self.paramdex = paramdex
        self.changes = {}            # key -> Change
        self.summary = {s: {} for s in self.sources}   # source -> param -> count
        self.missing_params = []     # params a mod has that vanilla lacks
        added_first = {}             # (param, row) -> row data of the first source adding it
        for label, bundle in sources:
            for pname in bundle.names:
                mod_p = bundle.get(pname)
                base_p = base_bundle.get(pname) if pname in base_bundle.names else None
                if base_p is None:
                    self.missing_params.append((label, pname))
                    continue
                pdef = paramdex.get(mod_p.param_type, mod_p.row_size) if paramdex else None
                units = _row_fields(pdef, mod_p.row_size)
                count = 0
                diffs = []
                for rid, field, old, new in diff_param(base_p, mod_p, pdef):
                    if field == ROW and new is not None and (pname, rid) in added_first:
                        # Another source already adds this row: merge field by field
                        # against that first version instead of a whole-row clash.
                        first = added_first[(pname, rid)]
                        for name, rd, _ in units:
                            a, b = _freeze(rd(first)), _freeze(rd(new[0]))
                            if a != b:
                                diffs.append((rid, name, a, b))
                        continue
                    if field == ROW and new is not None:
                        added_first[(pname, rid)] = bytearray(new[0])
                    diffs.append((rid, field, old, new))
                for rid, field, old, new in diffs:
                    if field == NAME and not include_names:
                        continue
                    key = (pname, rid, field)
                    ch = self.changes.get(key)
                    if ch is None:
                        kind = "row" if field == ROW else ("name" if field == NAME else "field")
                        ch = self.changes[key] = Change(key, old, kind)
                    ch.values[label] = new
                    ch.chosen = label          # later sources override earlier
                    if field != NAME:
                        count += 1
                if count:
                    self.summary[label][pname] = count

    def conflicts(self):
        return [c for c in self.changes.values() if c.kind != "name" and c.conflict]

    def apply(self, exclude_sources=()):
        """Build the merged bundle (a fresh copy of vanilla with changes applied)."""
        from .documents import ParamBundle
        out = ParamBundle(self.base.path, raw=self.base.to_bytes(), paramdex=self.paramdex)
        by_param = {}
        for ch in self.changes.values():
            live = {s: v for s, v in ch.values.items() if s not in exclude_sources}
            if not live:
                continue
            chosen = ch.chosen if ch.chosen in live else list(live)[-1]
            by_param.setdefault(ch.key[0], []).append((ch, live[chosen]))
        stats = {"fields": 0, "rows_added": 0, "rows_deleted": 0, "renamed": 0}
        for pname, items in by_param.items():
            p = out.get(pname)
            pdef = self.paramdex.get(p.param_type, p.row_size) if self.paramdex else None
            writers = {name: wr for name, _, wr in _row_fields(pdef, p.row_size)}
            rows = p.index()
            for ch, value in items:
                rid, field = ch.key[1], ch.key[2]
                if field == ROW:
                    if value is None:
                        if rid in rows:
                            p.rows.remove(rows.pop(rid))
                            stats["rows_deleted"] += 1
                    else:
                        data, name = value
                        if rid in rows:
                            rows[rid].data[:] = data
                            rows[rid].name_raw = name
                        else:
                            from .formats.param import Row
                            rows[rid] = Row(rid, name, data)
                            p.rows.append(rows[rid])
                        stats["rows_added"] += 1
            for ch, value in items:
                rid, field = ch.key[1], ch.key[2]
                if field in (ROW,) or rid not in rows:
                    continue
                if field == NAME:
                    rows[rid].name_raw = value
                    stats["renamed"] += 1
                else:
                    writers[field](rows[rid].data, list(value) if isinstance(value, tuple) else value)
                    stats["fields"] += 1
            p.sort()
            out.mark_dirty(pname)
        return out, stats


# ---------------------------------------------------------------- events ---

INIT_EVENTS = {0, 50}   # run at load; mods typically append lines to these


def _line_merge(base_lines, versions):
    """Merge several edited versions of a line list against a common base.

    Each version's edits (relative to base) are applied in priority order.
    Overlapping edits from different sources are reported as conflicts and
    the later source's edit wins.
    """
    def overlap(a, b):
        if a[0] == a[1] and b[0] == b[1]:
            return False                      # two insertions at one spot: keep both
        if a[0] == a[1]:
            return b[0] < a[0] < b[1]
        if b[0] == b[1]:
            return a[0] < b[0] < a[1]
        return a[0] < b[1] and b[0] < a[1]

    accepted = []                             # in priority order; later wins
    conflicts = []
    for source, lines in versions:
        sm = difflib.SequenceMatcher(a=base_lines, b=lines, autojunk=False)
        for tag, i1, i2, j1, j2 in sm.get_opcodes():
            if tag == "equal":
                continue
            h = (i1, i2, tuple(lines[j1:j2]), source)
            if any(a[:3] == h[:3] for a in accepted):
                continue                      # identical edit already taken
            for a in [a for a in accepted if a[3] != source and overlap(a, h)]:
                accepted.remove(a)
                conflicts.append({"lost": a[3], "won": source,
                                  "base_from": min(a[0], i1), "base_to": max(a[1], i2)})
            accepted.append(h)
    inserts, replaces = {}, {}
    for h in accepted:
        if h[0] == h[1]:
            inserts.setdefault(h[0], []).extend(h[2])
        else:
            replaces[h[0]] = h
    out, i = [], 0
    while True:
        out += inserts.get(i, [])
        if i >= len(base_lines):
            break
        if i in replaces:
            out += replaces[i][2]
            i = replaces[i][1]
        else:
            out.append(base_lines[i])
            i += 1
    return out, conflicts


class EventMerge:
    """Merge plan for one .emevd file."""

    def __init__(self, base_file, sources, line_merge_events=None):
        self.base = base_file.emevd
        self.sources = [s for s, _ in sources]
        self.changes = {}           # event id -> Change(value = Event or None)
        self.summary = {s: {"added": 0, "changed": 0, "removed": 0} for s in self.sources}
        base_ev = {e.id: e for e in self.base.events}
        for label, f in sources:
            mod_ev = {e.id: e for e in f.emevd.events}
            for eid, ev in mod_ev.items():
                b = base_ev.get(eid)
                if b is not None and ev.same_as(b):
                    continue
                ch = self.changes.setdefault(eid, Change(("event", eid), b, "event"))
                ch.values[label] = ev
                ch.chosen = label
                self.summary[label]["added" if b is None else "changed"] += 1
            for eid in base_ev:
                if eid not in mod_ev:
                    ch = self.changes.setdefault(eid, Change(("event", eid), base_ev[eid], "event"))
                    ch.values[label] = None
                    ch.chosen = label
                    self.summary[label]["removed"] += 1
        # Events several sources edit differently: try a line-level merge.
        self.line_merged = {}       # eid -> (Event, [conflicts])
        force = set(line_merge_events or ()) | INIT_EVENTS
        for eid, ch in self.changes.items():
            if ch.base is None or None in ch.values.values():
                continue
            if not ch.conflict and eid not in force:
                continue
            if len(ch.values) < 2:
                continue
            if any(len(v.parameters) != len(ch.base.parameters) or v.rest != ch.base.rest
                   for v in ch.values.values()):
                continue   # structure differs too much; whole-event choice only
            base_lines = [i.key() for i in ch.base.instructions]
            versions = [(s, [i.key() for i in v.instructions]) for s, v in ch.values.items()]
            merged, conflicts = _line_merge(base_lines, versions)
            params_ok = all([p.key() for p in v.parameters] == [p.key() for p in ch.base.parameters]
                            for v in ch.values.values())
            if not params_ok:
                continue   # parameter slots point at instruction indexes; don't guess
            ev = emevd_mod.Event(eid, ch.base.rest,
                                 [emevd_mod.Instruction(*k) for k in merged],
                                 [emevd_mod.Parameter(*p.key()) for p in ch.base.parameters])
            self.line_merged[eid] = (ev, conflicts)
            ch.values["(combined)"] = ev
            ch.chosen = "(combined)"

    def conflicts(self):
        out = []
        for eid, ch in self.changes.items():
            if eid in self.line_merged:
                if self.line_merged[eid][1]:
                    out.append(ch)
            elif ch.conflict:
                out.append(ch)
        return out

    def uninitialized(self, merged):
        """Events a mod adds or changes that nothing starts in the merged file.

        Returns [(event id, sources, vanilla init line or None)].
        Typical cause: one mod removes the start-up line another mod relies on.
        """
        started = set()
        for ev in merged.events:
            started.update(ev.initialized_events())
        vanilla_inits = {}
        for ev in self.base.events:
            for ins in ev.instructions:
                if ins.bank == 2000 and ins.id == 0 and len(ins.args) >= 8:
                    vanilla_inits.setdefault(struct.unpack_from("<i", ins.args, 4)[0], (ev.id, ins))
        merged_ids = {e.id for e in merged.events}
        out = []
        for eid, ch in self.changes.items():
            if eid in INIT_EVENTS or eid not in merged_ids or eid in started:
                continue
            srcs = [s for s, v in ch.values.items() if v is not None and s != "(combined)"]
            out.append((eid, srcs, vanilla_inits.get(eid)))
        return out

    def apply(self, exclude_sources=(), restore_inits=()):
        """Build the merged script. restore_inits: event ids to (re)start from event 0."""
        out = self._apply(exclude_sources)
        stats = self._stats
        if restore_inits:
            ev0 = out.find(0)
            for eid in restore_inits:
                van = next((x for x in self.uninitialized(out) if x[0] == eid), None)
                if van is None:
                    continue
                if van[2] is not None:
                    line = emevd_mod.Instruction(*van[2][1].key())     # the vanilla line, as it was
                else:
                    line = emevd_mod.Instruction(2000, 0, struct.pack("<iii", 0, eid, 0))
                ev0.instructions.append(line)
                stats["restored_inits"] = stats.get("restored_inits", 0) + 1
        return out, stats

    def _apply(self, exclude_sources=()):
        out = emevd_mod.EMEVD()
        out.header, out.version = self.base.header, self.base.version
        out.linked_files, out.strings = list(self.base.linked_files), self.base.strings
        events = {e.id: e.copy() for e in self.base.events}
        order = [e.id for e in self.base.events]
        stats = {"added": 0, "changed": 0, "removed": 0}
        for eid, ch in self.changes.items():
            live = {s: v for s, v in ch.values.items()
                    if s not in exclude_sources and (s != "(combined)" or not exclude_sources)}
            if not live:
                continue
            value = live[ch.chosen] if ch.chosen in live else live[list(live)[-1]]
            if value is None:
                events.pop(eid, None)
                stats["removed"] += 1
            else:
                if eid not in events:
                    order.append(eid)
                    stats["added"] += 1
                else:
                    stats["changed"] += 1
                events[eid] = value.copy()
        out.events = [events[e] for e in order if e in events]
        self._stats = stats
        return out
