"""Open files the app works on: param bundles (.parambnd.dcx) and event scripts.

Saving rules (your files are precious):
  * A backup of the existing file is copied to <app>/backups/<timestamp>/ first.
  * Params you did not touch are written back byte-for-byte as they were.
  * The file is overwritten in place (not deleted and re-created), so Vortex's
    hard-link deployments keep pointing at the new content.
"""
import datetime
import os
import re
import shutil

from .formats import bnd3, dcx, emevd, param

from .paths import USER_ROOT as APP_ROOT
BACKUP_ROOT = os.path.join(APP_ROOT, "backups")


def read_bytes(path):
    with open(path, "rb") as fh:
        return fh.read()


def backup(path):
    if not os.path.exists(path):
        return None
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    safe = re.sub(r"[:\\/]+", "_", os.path.abspath(path)).strip("_")
    dst = os.path.join(BACKUP_ROOT, stamp, safe)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(path, dst)
    return dst


def write_in_place(path, data: bytes):
    """Write data to path without breaking hard links; verify by reading back."""
    tmp = path + ".firekeeper-tmp"
    with open(tmp, "wb") as fh:        # first prove we can write the whole thing
        fh.write(data)
    try:
        os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
        with open(path, "wb") as fh:   # truncate + write keeps the same file (hard links)
            fh.write(data)
        with open(path, "rb") as fh:
            if fh.read() != data:
                raise IOError(f"Verification failed after writing {path}")
    finally:
        os.remove(tmp)


class ParamBundle:
    """A .parambnd(.dcx): an archive of params."""

    kind = "params"

    def __init__(self, path, raw=None, paramdex=None):
        self.path = path
        self.paramdex = paramdex      # used to size single-row params correctly
        raw = raw if raw is not None else read_bytes(path)
        payload, self.dcx_info = dcx.decompress(raw)
        self.bnd = bnd3.BND3.read(payload)
        self._params = {}
        self.dirty = set()
        self.mtime = os.path.getmtime(path) if os.path.exists(path) else None

    @property
    def names(self):
        return [os.path.splitext(f.short_name)[0] for f in self.bnd.files]

    def _file(self, name):
        for f in self.bnd.files:
            if os.path.splitext(f.short_name)[0] == name:
                return f
        raise KeyError(name)

    def param_type(self, name):
        return param.peek_type(self._file(name).data)

    def get(self, name) -> param.Param:
        if name not in self._params:
            data = self._file(name).data
            hint = None
            if self.paramdex is not None:
                d = self.paramdex.get(param.peek_type(data))
                hint = d.row_size if d else None
            self._params[name] = param.Param.read(data, hint)
        return self._params[name]

    def mark_dirty(self, name):
        self.dirty.add(name)

    def add_param(self, template_bundle, name):
        """Copy a whole param file that this bundle lacks (rare: mods adding params)."""
        src = template_bundle._file(name)
        self.bnd.files.append(bnd3.BinderFile(max(f.id for f in self.bnd.files) + 1,
                                              src.name, src.data, src.flags))

    def to_bytes(self):
        for name in self.dirty:
            p = self._params[name]
            p.sort()
            self._file(name).data = p.write()
        return dcx.compress(self.bnd.write(), self.dcx_info)

    def save(self, path=None):
        path = path or self.path
        data = self.to_bytes()
        bak = backup(path)
        write_in_place(path, data)
        self.dirty.clear()
        self.path = path
        self.mtime = os.path.getmtime(path)
        return bak


class EventFile:
    kind = "events"

    def __init__(self, path, raw=None):
        self.path = path
        raw = raw if raw is not None else read_bytes(path)
        payload, self.dcx_info = dcx.decompress(raw)
        self.emevd = emevd.EMEVD.read(payload)
        self.dirty = False
        self.mtime = os.path.getmtime(path) if os.path.exists(path) else None

    def to_bytes(self):
        return dcx.compress(self.emevd.write(), self.dcx_info)

    def save(self, path=None):
        path = path or self.path
        data = self.to_bytes()
        bak = backup(path)
        write_in_place(path, data)
        self.dirty = False
        self.path = path
        self.mtime = os.path.getmtime(path)
        return bak


def open_document(path):
    low = path.lower()
    if ".parambnd" in low:
        return ParamBundle(path)
    if ".emevd" in low:
        return EventFile(path)
    raise ValueError(f"Don't know how to open {os.path.basename(path)}")
