"""Local web server: JSON API + the browser interface. Listens on 127.0.0.1 only."""
import difflib
import json
import os
import re
import threading
import traceback
import uuid
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

from . import __version__, documents, eventdefs, games, merge, refdata, workspace
from .formats import paramdef
from .formats.dcx import UnsupportedFormat

WEB = os.path.join(os.path.dirname(os.path.abspath(__file__)), "web")
LOCK = threading.RLock()


def pretty_mod(name):
    """'Better Backsteps-281-1-1-1607163476' -> 'Better Backsteps'."""
    return re.sub(r"(-\d+)+(-[0-9a-z]+)*-\d{9,}$", "", name).strip() or name


class App:
    def __init__(self):
        self.settings = workspace.load_settings()
        self.docs = {}        # path -> document
        self.plans = {}       # id -> dict
        self._paramdex = None
        self._eventdefs = None

    # ------------------------------------------------------------ helpers
    @property
    def ws(self):
        return workspace.Workspace(self.settings)

    @property
    def paramdex(self):
        if self._paramdex is None:
            px = paramdef.Paramdex(refdata.paramdex_dir(self.settings["game"]))
            self._paramdex = px if px.available else None
        return self._paramdex

    @property
    def eventdefs(self):
        if self._eventdefs is None and os.path.exists(refdata.emedf_path(self.settings["game"])):
            self._eventdefs = eventdefs.EventDefs(refdata.emedf_path(self.settings["game"]))
        return self._eventdefs

    def doc(self, path, reload=False):
        path = os.path.normpath(path)
        d = self.docs.get(path)
        if d is None or reload:
            d = documents.open_document(path)
            if isinstance(d, documents.ParamBundle):
                d.paramdex = self.paramdex
            self.docs[path] = d
        return d

    def vanilla_doc(self, path):
        t = workspace.target_of(path)
        vp = self.ws.vanilla_path(t) if t else None
        if not vp or os.path.normpath(vp) == os.path.normpath(path):
            return None
        return self.doc(vp)

    def ev_text(self, ins):
        if self.eventdefs:
            return self.eventdefs.text(ins)
        return f"{ins.bank}[{ins.id:02d}] {ins.args.hex(' ')}"

    # ------------------------------------------------------------ status
    def status(self, q):
        game = games.get(self.settings["game"])
        return {
            "app": "Firekeeper", "version": __version__,
            "settings": self.settings,
            "games": [{"id": g.id, "name": g.name, "supported": g.supported, "notes": g.notes}
                      for g in games.GAMES.values()],
            "refdata": refdata.status(game.id),
            "open_docs": [{"path": p, "dirty": bool(d.dirty)} for p, d in self.docs.items()],
        }

    def set_settings(self, body):
        for k in ("game_dir", "vortex_mods_dir", "extra_dirs", "vanilla_overrides", "game"):
            if k in body:
                self.settings[k] = body[k]
        workspace.save_settings(self.settings)
        self._paramdex = self._eventdefs = None
        return self.status({})

    def import_refdata(self, body):
        done = refdata.import_from(self.settings["game"], body.get("paramdex_tool") or None,
                                   body.get("emedf_tool") or None)
        self._paramdex = self._eventdefs = None
        return {"done": done, "refdata": refdata.status(self.settings["game"])}

    def files(self, q):
        ws = self.ws
        out = []
        for t, info in ws.targets().items():
            out.append({
                "target": t, "kind": "events" if ".emevd" in t else "params",
                "vanilla": info["vanilla"],
                "sources": [dict(s, name=pretty_mod(s["mod"])) for s in info["sources"]],
            })
        return {"targets": out, "mods": [{"name": pretty_mod(n), "folder": f, "deployed": d}
                                         for n, f, d in ws.mods()]}

    # ------------------------------------------------------------ documents
    def open(self, body):
        path = body["path"]
        d = self.doc(path, reload=body.get("reload", False))
        van = self.vanilla_doc(path)
        if d.kind == "params":
            params = []
            for name in d.names:
                p = d.get(name)
                pdef = self.paramdex.get(p.param_type, p.row_size) if self.paramdex else None
                info = {"name": name, "type": p.param_type, "rows": len(p.rows),
                        "has_def": pdef is not None, "dirty": name in d.dirty}
                if van is not None and name in van.names:
                    vp = van.get(name).index()
                    mine = p.index()
                    info["changed"] = sum(1 for k, r in mine.items() if k in vp and vp[k].data != r.data)
                    info["added"] = sum(1 for k in mine if k not in vp)
                    info["removed"] = sum(1 for k in vp if k not in mine)
                params.append(info)
            return {"path": path, "kind": "params", "target": workspace.target_of(path),
                    "vanilla": van.path if van else None, "params": params, "dirty": bool(d.dirty)}
        evs = []
        vmap = {e.id: e for e in van.emevd.events} if van else {}
        for e in d.emevd.events:
            v = vmap.get(e.id)
            status = "added" if van and v is None else ("changed" if v is not None and not e.same_as(v) else "same")
            evs.append({"id": e.id, "lines": len(e.instructions), "status": status})
        removed = [i for i in vmap if d.emevd.find(i) is None]
        return {"path": path, "kind": "events", "target": workspace.target_of(path),
                "vanilla": van.path if van else None, "events": evs, "removed": removed,
                "dirty": bool(d.dirty), "has_defs": self.eventdefs is not None}

    def _row_name(self, pname, row):
        names = self.paramdex.row_names(pname) if self.paramdex else {}
        community = names.get(row.id, "")
        return community or row.name, row.name

    def rows(self, q):
        d = self.doc(q["path"][0])
        pname = q["param"][0]
        p = d.get(pname)
        van = self.vanilla_doc(q["path"][0])
        vp = van.get(pname).index() if van is not None and pname in van.names else None
        out = []
        for r in p.rows:
            status = "same"
            if vp is not None:
                v = vp.get(r.id)
                status = "added" if v is None else ("changed" if v.data != r.data else "same")
            display, file_name = self._row_name(pname, r)
            out.append({"id": r.id, "name": display, "file_name": file_name, "status": status})
        return {"rows": out, "has_vanilla": vp is not None}

    def row(self, q):
        path, pname, rid = q["path"][0], q["param"][0], int(q["id"][0])
        d = self.doc(path)
        p = d.get(pname)
        r = p.find(rid)
        if r is None:
            raise KeyError(f"Row {rid} not found")
        van = self.vanilla_doc(path)
        vr = None
        if van is not None and pname in van.names:
            vr = van.get(pname).find(rid)
        pdef = self.paramdex.get(p.param_type, p.row_size) if self.paramdex else None
        fields = []
        if pdef is None:
            for off in range(0, p.row_size, 4):
                chunk = r.data[off:off + 4].hex()
                fields.append({"name": f"@0x{off:03X}", "label": f"bytes @0x{off:03X}", "type": "hex",
                               "value": chunk, "vanilla": vr.data[off:off + 4].hex() if vr else None,
                               "editable": True})
        else:
            for f in sorted(pdef.fields, key=lambda f: (f.sort_id or 10**9, pdef.fields.index(f)))\
                    if False else pdef.fields:
                val = f.read(r.data)
                item = {"name": f.name, "label": f.label, "type": f.type + (f"[{f.count}]" if f.count > 1 else "")
                        + (f":{f.bits}" if f.bits is not None else ""),
                        "value": val, "vanilla": f.read(vr.data) if vr is not None else None,
                        "default": f.default, "description": f.description, "editable": f.editable,
                        "is_bool": f.is_bool or f.bits == 1, "min": f.minimum, "max": f.maximum}
                if f.enum and self.paramdex.enum(f.enum):
                    item["enum"] = self.paramdex.enum(f.enum)
                if f.refs and isinstance(val, int):
                    refs = []
                    for ref in f.refs.split(","):
                        ref = ref.split("(")[0].strip()
                        if ref in d.names:
                            target_row = d.get(ref).find(val)
                            if target_row is not None:
                                refs.append({"param": ref, "name": self._row_name(ref, target_row)[0]})
                    item["refs"] = refs
                    item["ref_params"] = [x.split("(")[0].strip() for x in f.refs.split(",")]
                fields.append(item)
        display, file_name = self._row_name(pname, r)
        return {"id": r.id, "name": display, "file_name": file_name, "fields": fields,
                "vanilla_exists": vr is not None,
                "description": pdef.description if pdef else ""}

    def set_field(self, body):
        path, pname, rid, field = body["path"], body["param"], int(body["id"]), body["field"]
        with LOCK:
            d = self.doc(path)
            p = d.get(pname)
            r = p.find(rid)
            pdef = self.paramdex.get(p.param_type, p.row_size) if self.paramdex else None
            value = body["value"]
            if field.startswith("@0x"):
                off = int(field[3:], 16)
                raw = bytes.fromhex(str(value).replace(" ", ""))
                if len(raw) != len(r.data[off:off + 4]):
                    raise ValueError("Enter exactly the same number of bytes")
                r.data[off:off + len(raw)] = raw
            else:
                f = pdef.by_name[field]
                if f.count > 1 and isinstance(value, str):
                    value = [float(x) if f.type == "f32" else int(x) for x in value.split(",")]
                f.write(r.data, value)
            d.mark_dirty(pname)
        return self.row({"path": [path], "param": [pname], "id": [str(rid)]})

    def row_op(self, body):
        path, pname, op = body["path"], body["param"], body["op"]
        with LOCK:
            d = self.doc(path)
            p = d.get(pname)
            rid = int(body["id"])
            r = p.find(rid)
            if op == "duplicate":
                new_id = int(body["new_id"])
                if p.find(new_id) is not None:
                    raise ValueError(f"Row {new_id} already exists")
                nr = r.copy()
                nr.id = new_id
                p.rows.append(nr)
                p.sort()
                result = new_id
            elif op == "delete":
                p.rows.remove(r)
                result = None
            elif op == "rename":
                r.name = body.get("name", "")
                result = rid
            elif op == "revert":
                van = self.vanilla_doc(path)
                vr = van.get(pname).find(rid) if van is not None and pname in van.names else None
                if vr is None:
                    raise ValueError("This row doesn't exist in vanilla")
                r.data[:] = vr.data
                result = rid
            else:
                raise ValueError(op)
            d.mark_dirty(pname)
        return {"ok": True, "id": result}

    def event(self, q):
        path, eid = q["path"][0], int(q["id"][0])
        d = self.doc(path)
        e = d.emevd.find(eid)
        van = self.vanilla_doc(path)
        v = van.emevd.find(eid) if van else None
        mine = [self.ev_text(i) for i in e.instructions]
        lines = []
        if v is None:
            lines = [{"text": t, "tag": "added" if van else "same"} for t in mine]
        else:
            theirs = [self.ev_text(i) for i in v.instructions]
            sm = difflib.SequenceMatcher(a=theirs, b=mine, autojunk=False)
            for tag, i1, i2, j1, j2 in sm.get_opcodes():
                if tag == "equal":
                    lines += [{"text": t, "tag": "same"} for t in mine[j1:j2]]
                else:
                    lines += [{"text": t, "tag": "removed"} for t in theirs[i1:i2]]
                    lines += [{"text": t, "tag": "added"} for t in mine[j1:j2]]
        return {"id": eid, "rest": e.rest, "parameters": [p.key() for p in e.parameters], "lines": lines}

    def save(self, body):
        with LOCK:
            d = self.doc(body["path"])
            bak = d.save()
            self.plans.clear()
        return {"ok": True, "backup": bak}

    def discard(self, body):
        with LOCK:
            self.doc(body["path"], reload=True)
        return {"ok": True}

    # ------------------------------------------------------------ merging
    def _labels(self, sources):
        labels, seen = [], {}
        for s in sources:
            base = s.get("name") or pretty_mod(os.path.basename(os.path.dirname(s["path"])))
            seen[base] = seen.get(base, 0) + 1
            labels.append(base if seen[base] == 1 else f"{base} #{seen[base]}")
        return labels

    def plan(self, body):
        target = body["target"]
        sources = body["sources"]            # [{path, name}] lowest priority first
        if not sources:
            raise ValueError("Pick at least one mod to merge")
        vpath = self.ws.vanilla_path(target)
        if not vpath:
            raise FileNotFoundError(f"No vanilla copy of {target} found. Set it in Settings.")
        labels = self._labels(sources)
        base = self.doc(vpath)
        docs = [(lab, self.doc(s["path"])) for lab, s in zip(labels, sources)]
        pid = uuid.uuid4().hex[:10]
        if ".emevd" in target:
            m = merge.EventMerge(base, docs)
            kind = "events"
        else:
            m = merge.ParamMerge(base, docs, self.paramdex)
            kind = "params"
        self.plans[pid] = {"target": target, "merge": m, "kind": kind, "labels": labels,
                           "sources": sources, "vanilla": vpath}
        return self.plan_view(pid)

    def _show(self, v, field=None):
        if v is None:
            return "—"
        if isinstance(v, tuple) and len(v) == 2 and isinstance(v[0], (bytes, bytearray)):
            return f"whole row ({len(v[0])} bytes)"
        if isinstance(v, (bytes, bytearray)):
            return v.decode("shift_jis", "replace")
        if isinstance(v, tuple):
            return ", ".join(str(x) for x in v)
        return str(v)

    def plan_view(self, pid):
        pl = self.plans[pid]
        m = pl["merge"]
        conflicts = []
        if pl["kind"] == "params":
            for c in m.conflicts():
                pname, rid, field = c.key
                p = m.base.get(pname)
                row = p.find(rid)
                names = self.paramdex.row_names(pname) if self.paramdex else {}
                pdef = self.paramdex.get(p.param_type, p.row_size) if self.paramdex else None
                flabel = pdef.by_name[field].label if pdef and field in pdef.by_name else field
                conflicts.append({
                    "key": "|".join(map(str, c.key)), "where": f"{pname} › {rid} {names.get(rid, row.name if row else '')}",
                    "field": flabel, "base": self._show(c.base),
                    "options": [{"source": s, "value": self._show(v)} for s, v in c.values.items()],
                    "chosen": c.chosen})
            summary = {s: m.summary[s] for s in m.sources}
            extra = {"missing_params": m.missing_params}
        else:
            for c in m.conflicts():
                eid = c.key[1]
                opts = []
                for s, v in c.values.items():
                    opts.append({"source": s, "value": "event removed" if v is None
                                 else f"{len(v.instructions)} lines"})
                item = {"key": f"event|{eid}", "where": f"Event {eid}", "field": "whole event",
                        "base": f"{len(c.base.instructions)} lines" if c.base else "—",
                        "options": opts, "chosen": c.chosen}
                if eid in m.line_merged:
                    item["line_conflicts"] = m.line_merged[eid][1]
                    notes = ["Lines from several mods were combined (recommended)."]
                    for lc in m.line_merged[eid][1]:
                        a, b = c.values.get(lc["lost"]), c.values.get(lc["won"])
                        if a is None or b is None:
                            continue
                        sm = difflib.SequenceMatcher(a=[i.key() for i in a.instructions],
                                                     b=[i.key() for i in b.instructions], autojunk=False)
                        n = sum(max(i2 - i1, j2 - j1) for t, i1, i2, j1, j2 in sm.get_opcodes() if t != "equal")
                        notes.append(f"{lc['won']} and {lc['lost']} edit the same spot; {lc['won']}'s lines are "
                                     f"used because it's later in your list. Their versions differ in only {n} "
                                     f"line{'s' if n != 1 else ''}" + (", so one is probably a variant of the other's file (for example a mod's optional file that flips a setting)."
                                                                       if n <= 3 else "."))
                    item["note"] = " ".join(notes)
                conflicts.append(item)
            merged = m._apply()
            warn = []
            for eid, srcs, van in m.uninitialized(merged):
                warn.append({"event": eid, "sources": srcs,
                             "vanilla_line": self.ev_text(van[1]) if van else None})
            summary = m.summary
            extra = {"not_started": warn,
                     "combined": {str(k): {"lines": len(v[0].instructions), "conflicts": v[1]}
                                  for k, v in m.line_merged.items()}}
        return {"plan": pid, "target": pl["target"], "kind": pl["kind"], "vanilla": pl["vanilla"],
                "sources": pl["labels"], "summary": summary, "conflicts": conflicts, **extra}

    def plan_changes(self, q):
        pl = self.plans[q["plan"][0]]
        m = pl["merge"]
        source = q.get("source", [None])[0]
        limit = int(q.get("limit", ["400"])[0])
        out = []
        if pl["kind"] == "params":
            for c in m.changes.values():
                if c.kind == "name":
                    continue
                if source and source not in c.values:
                    continue
                pname, rid, field = c.key
                names = self.paramdex.row_names(pname) if self.paramdex else {}
                out.append({"param": pname, "row": rid, "row_name": names.get(rid, ""),
                            "field": field, "base": self._show(c.base),
                            "value": self._show(c.values.get(source, c.values[c.chosen])),
                            "winner": c.chosen})
                if len(out) >= limit:
                    break
        else:
            for eid, c in m.changes.items():
                if source and source not in c.values:
                    continue
                v = c.values.get(source) if source else c.values[c.chosen]
                out.append({"event": eid, "what": "added" if c.base is None else
                            ("removed" if v is None else "changed"), "winner": c.chosen})
        return {"changes": out, "truncated": len(out) >= limit}

    def apply(self, body):
        pl = self.plans[body["plan"]]
        m = pl["merge"]
        for key, src in (body.get("choices") or {}).items():
            parts = key.split("|")
            if pl["kind"] == "params":
                k = (parts[0], int(parts[1]), parts[2])
                if k in m.changes and src in m.changes[k].values:
                    m.changes[k].chosen = src
            else:
                eid = int(parts[1])
                if eid in m.changes and src in m.changes[eid].values:
                    m.changes[eid].chosen = src
        out_path = os.path.normpath(body["output"])
        if workspace.target_of(out_path) != pl["target"]:
            raise ValueError(f"The output must be a {pl['target']} file")
        with LOCK:
            if pl["kind"] == "params":
                bundle, stats = m.apply()
                data = bundle.to_bytes()
                ref = bundle
            else:
                merged, stats = m.apply(restore_inits=[int(x) for x in body.get("restore_inits", [])])
                base = self.doc(pl["vanilla"])
                ref = documents.EventFile(pl["vanilla"], raw=base.to_bytes())
                ref.emevd = merged
                data = ref.to_bytes()
            bak = documents.backup(out_path)
            os.makedirs(os.path.dirname(out_path), exist_ok=True)
            documents.write_in_place(out_path, data)
            self.docs.pop(out_path, None)
        return {"ok": True, "output": out_path, "backup": bak, "stats": stats}

    def output_suggestions(self, q):
        target = q["target"][0]
        out = []
        info = self.ws.targets().get(target, {"sources": []})
        live = None
        gd = self.settings.get("game_dir")
        if gd:
            lp = os.path.join(gd, *target.split("/"))
            if os.path.islink(lp):
                live = os.path.normcase(os.path.realpath(lp))
        # Only mods that already ship this file: the copy the game uses now first,
        # then other deployed ones, then the rest.
        def rank(s):
            is_live = live is not None and os.path.normcase(os.path.realpath(s["path"])) == live
            return (not is_live, not s["deployed"])
        for s in sorted(info["sources"], key=rank):
            is_live = rank(s)[0] is False
            out.append({"label": f"Overwrite {pretty_mod(s['mod'])}'s copy"
                                 + (" (the one the game uses now)" if is_live
                                    else " (deployed)" if s["deployed"] else " (not deployed)"),
                        "path": s["path"]})
        vm = self.settings["vortex_mods_dir"]
        if vm:
            out.append({"label": "New mod folder: Firekeeper Merge (enable it in Vortex)",
                        "path": os.path.join(vm, "Firekeeper Merge", *target.split("/"))})
        return {"outputs": out}


ROUTES_GET = {"/api/status": "status", "/api/files": "files", "/api/rows": "rows", "/api/row": "row",
              "/api/event": "event", "/api/plan/changes": "plan_changes",
              "/api/outputs": "output_suggestions"}
ROUTES_POST = {"/api/settings": "set_settings", "/api/import-refdata": "import_refdata",
               "/api/open": "open", "/api/set": "set_field", "/api/row-op": "row_op",
               "/api/save": "save", "/api/discard": "discard", "/api/plan": "plan",
               "/api/apply": "apply"}
TYPES = {".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".svg": "image/svg+xml"}


def make_handler(app):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def _send(self, code, body, ctype="application/json"):
            data = body if isinstance(body, bytes) else json.dumps(body, default=_jsonable).encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype + "; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def _call(self, name, arg):
            try:
                self._send(200, getattr(app, name)(arg))
            except (UnsupportedFormat, ValueError, KeyError, FileNotFoundError) as e:
                self._send(400, {"error": str(e).strip("'\"")})
            except Exception as e:
                traceback.print_exc()
                self._send(500, {"error": f"{type(e).__name__}: {e}"})

        def do_GET(self):
            u = urlparse(self.path)
            if u.path in ROUTES_GET:
                return self._call(ROUTES_GET[u.path], parse_qs(u.query))
            rel = "index.html" if u.path in ("/", "") else u.path.lstrip("/")
            full = os.path.normpath(os.path.join(WEB, rel))
            if not full.startswith(WEB) or not os.path.isfile(full):
                return self._send(404, {"error": "not found"})
            with open(full, "rb") as fh:
                self._send(200, fh.read(), TYPES.get(os.path.splitext(full)[1], "application/octet-stream"))

        def do_POST(self):
            u = urlparse(self.path)
            if u.path not in ROUTES_POST:
                return self._send(404, {"error": "not found"})
            # Only accept requests from our own page (blocks other websites).
            origin = self.headers.get("Origin")
            if origin and not re.match(r"^http://(127\.0\.0\.1|localhost):\d+$", origin):
                return self._send(403, {"error": "forbidden"})
            n = int(self.headers.get("Content-Length") or 0)
            body = json.loads(self.rfile.read(n) or b"{}")
            return self._call(ROUTES_POST[u.path], body)

    return Handler


def _jsonable(o):
    if isinstance(o, (bytes, bytearray)):
        return o.hex()
    if isinstance(o, (set, tuple)):
        return list(o)
    return str(o)


def run(open_browser=True, port=None):
    app = App()
    port = port or app.settings.get("port", 8642)
    srv = ThreadingHTTPServer(("127.0.0.1", port), make_handler(app))
    url = f"http://127.0.0.1:{port}/"
    print(f"Firekeeper is running at {url}  (close this window to stop)")
    if open_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
