"""Settings, file discovery and vanilla detection.

A "target" is a game file path relative to the game folder, e.g.
param/GameParam/GameParam.parambnd.dcx or event/common.emevd.dcx. For each
target we find:
  * vanilla: the untouched game file (snapshotted into data/vanilla/ once found)
  * sources: every Vortex mod (and extra folder) that ships its own copy
"""
import hashlib
import json
import os
import re
import shutil

from . import games, refdata

APP_ROOT = refdata.APP_ROOT
SETTINGS_PATH = os.path.join(APP_ROOT, "settings.json")
VANILLA_ROOT = os.path.join(APP_ROOT, "data", "vanilla")
BACKUP_SUFFIXES = (".bak", ".prev", ".vortex_backup", ".firekeeper-tmp")
ANCHORS = ("param", "event")      # folders whose files Firekeeper handles

DEFAULTS = {
    "game": "DS1R",
    "game_dir": "",
    "vortex_mods_dir": "",
    "extra_dirs": [],
    "vanilla_overrides": {},      # target -> path
    "port": 8642,
}


def load_settings():
    s = dict(DEFAULTS)
    if os.path.exists(SETTINGS_PATH):
        with open(SETTINGS_PATH, encoding="utf-8") as fh:
            s.update(json.load(fh))
    # A saved Vortex folder that is gone (moved to another drive) is looked up again.
    vortex_ok = os.path.isdir(s["vortex_mods_dir"])
    if not s["game_dir"] or not vortex_ok:
        guess = autodetect(s["game"], s["game_dir"])
        if not s["game_dir"]:
            s["game_dir"] = guess["game_dir"]
        if not vortex_ok and guess["vortex_mods_dir"]:
            s["vortex_mods_dir"] = guess["vortex_mods_dir"]
    return s


def save_settings(s):
    with open(SETTINGS_PATH, "w", encoding="utf-8") as fh:
        json.dump(s, fh, indent=2)


def autodetect(game_id, game_dir=""):
    """Find the Steam install (unless given) and the Vortex staging folder."""
    game = games.get(game_id)
    found = {"game_dir": game_dir, "vortex_mods_dir": ""}
    libs = []
    vdf = r"C:\Program Files (x86)\Steam\steamapps\libraryfolders.vdf"
    if os.path.exists(vdf):
        with open(vdf, encoding="utf-8", errors="replace") as fh:
            libs = [p.replace("\\\\", "\\") for p in re.findall(r'"path"\s+"([^"]+)"', fh.read())]
    for lib in [] if game_dir else libs:
        cand = os.path.join(lib, "steamapps", "common", game.steam_folder)
        if os.path.isdir(cand) and any(f.lower().endswith(".exe") for f in os.listdir(cand)):
            found["game_dir"] = cand
            break
    appdata = os.environ.get("APPDATA", "")
    # Vortex writes down where the mods are when it deploys; the folder can be on any
    # drive. Its usual place comes second, for a game nothing is deployed to.
    for vm in (deployment(found["game_dir"]).get("stagingPath") or "",
               os.path.join(appdata, "Vortex", game.vortex_id, "mods")):
        if os.path.isdir(vm):
            found["vortex_mods_dir"] = vm
            break
    return found


def target_of(path):
    """Relative game path for a file anywhere (mod folders may nest extra folders)."""
    parts = re.split(r"[\\/]+", os.path.normpath(path))
    for i in range(len(parts) - 1, -1, -1):
        if parts[i].lower() in ANCHORS and i < len(parts) - 1:
            rel = "/".join(parts[i:])
            for suf in BACKUP_SUFFIXES:
                if rel.lower().endswith(suf):
                    rel = rel[: -len(suf)]
            return rel
    return None


def is_backup(path):
    return path.lower().endswith(BACKUP_SUFFIXES)


def _md5(path):
    h = hashlib.md5()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def deployment(game_dir):
    """Vortex's own record in the game folder of what it deployed; {} without one."""
    p = os.path.join(game_dir, "vortex.deployment.json") if game_dir else ""
    if not os.path.exists(p):
        return {}
    with open(p, encoding="utf-8") as fh:
        return json.load(fh)


def vortex_deployed(game_dir):
    """Mod folder names Vortex currently deploys into the game."""
    return {f["source"] for f in deployment(game_dir).get("files", [])}


class Workspace:
    def __init__(self, settings):
        self.settings = settings
        self.game = games.get(settings["game"])

    # -------------------------------------------------------------- sources
    def mods(self):
        """[(mod name, folder, deployed?)] from Vortex staging and extra folders."""
        out = []
        deployed = vortex_deployed(self.settings["game_dir"]) if self.settings["game_dir"] else set()
        vm = self.settings["vortex_mods_dir"]
        if vm and os.path.isdir(vm):
            for name in sorted(os.listdir(vm)):
                p = os.path.join(vm, name)
                if os.path.isdir(p) and not name.startswith("__"):
                    out.append((name, p, name in deployed))
        for p in self.settings.get("extra_dirs", []):
            if os.path.isdir(p):
                out.append((os.path.basename(p.rstrip("\\/")) + " (folder)", p, False))
        return out

    def targets(self):
        """{target: {"sources": [...], "vanilla": {...}}} for every handled file."""
        result = {}
        for name, folder, deployed in self.mods():
            seen = {}
            files = self.game.find_param_files(folder) + self.game.find_event_files(folder)
            # shallowest first: the top-level copy is the one Vortex deploys
            files.sort(key=lambda f: (f.count(os.sep), f.lower()))
            for f in files:
                if is_backup(f) or os.path.isdir(f):
                    continue
                t = target_of(f)
                if not t:
                    continue
                digest = _md5(f)
                if seen.get(t) == digest:
                    continue           # same file nested twice in one mod
                seen[t] = digest
                result.setdefault(t, {"sources": []})["sources"].append({
                    "mod": name, "path": f, "deployed": deployed,
                    "label": name if list(seen).count(t) == 1 else f"{name} ({os.path.relpath(f, folder)})",
                })
        for t, info in result.items():
            info["vanilla"] = self.vanilla_info(t)
        return dict(sorted(result.items()))

    # -------------------------------------------------------------- vanilla
    def vanilla_candidates(self, target):
        gd = self.settings["game_dir"]
        if not gd:
            return []
        live = os.path.join(gd, *target.split("/"))
        cands = []
        if os.path.isfile(live) and not os.path.islink(live):
            cands.append(live)
        for suf in (".bak", ".vortex_backup"):
            if os.path.isfile(live + suf) and not os.path.islink(live + suf):
                cands.append(live + suf)
        return cands

    def snapshot_path(self, target):
        return os.path.join(VANILLA_ROOT, self.game.id, *target.split("/"))

    def vanilla_info(self, target):
        snap = self.snapshot_path(target)
        override = self.settings["vanilla_overrides"].get(target)
        if override:
            return {"path": override, "how": "chosen by you"}
        if os.path.exists(snap):
            return {"path": snap, "how": "saved snapshot"}
        cands = self.vanilla_candidates(target)
        if not cands:
            return {"path": None, "how": "not found"}
        best = min(cands, key=os.path.getmtime)   # oldest = least likely to be modded
        return {"path": best, "how": "oldest game copy (will be snapshotted)"}

    def vanilla_path(self, target):
        """Path to vanilla, snapshotting the detected copy the first time."""
        info = self.vanilla_info(target)
        if info["path"] and info["how"].startswith("oldest"):
            snap = self.snapshot_path(target)
            os.makedirs(os.path.dirname(snap), exist_ok=True)
            shutil.copy2(info["path"], snap)
            with open(snap + ".source.txt", "w", encoding="utf-8") as fh:
                fh.write(info["path"])
            return snap
        return info["path"]
