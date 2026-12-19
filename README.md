# Firekeeper

A param editor and mod merger for FromSoftware games. Dark Souls Remastered for now;
Dark Souls II, III and Elden Ring are planned (see `firekeeper/games.py`).

**Status:** 0.1.0, first public release. Works with Dark Souls Remastered (Steam) and
Vortex-managed mods. See the [changelog](CHANGELOG.md).
In progress: the **Compass** add-on (test builds; see [docs/TODO.md](docs/TODO.md)). What was learnt about the game's files and memory along the way: [docs/FINDINGS.md](docs/FINDINGS.md) (open questions: [docs/RESEARCH.md](docs/RESEARCH.md)).

- **Editor**: open any `.parambnd.dcx` or `.emevd.dcx` from the game or your Vortex mods.
  Params show real field names, descriptions and dropdowns; anything a mod changed
  from vanilla is highlighted. Edit values, duplicate/rename/delete/revert rows, save.
  Event scripts show as readable instructions, with differences from vanilla marked.
- **Merge**: pick a game file, tick the mods that ship it and order them. Every mod is
  compared with vanilla and the changes are combined field by field (params) or event
  by event (events). Start-up events that several mods edit are combined line by line.
  Real conflicts are listed for you to choose; events that a merge would leave without
  a start-up line are flagged, with a one-click fix.

## Download

Get **Firekeeper-Setup.exe** from the [Releases](../../releases) page and run it. It installs
for your Windows user (no admin), adds a Start menu shortcut, and can be uninstalled from
Settings › Apps › Installed apps. `Firekeeper.exe` on the same page is the app on its own,
if you'd rather not install it. Windows 10/11 (uses the built-in WebView2).

On first start, open **Settings › Reference data** and point Firekeeper at your copies of
DSMapStudio (or Smithbox) and DarkScript3 so it can show field and instruction names.

Windows SmartScreen may warn that the app is unrecognised, because it isn't code-signed.

## Run from source

Double-click `Firekeeper.pyw`, or:

```
python -m firekeeper
```

Needs Python 3.10+ and nothing else. If `pywebview` is installed it opens in its own
window; otherwise it uses an Edge app window.

### Build the .exe

```
python -m pip install --user pywebview pyinstaller
python packaging/build.py
```

Produces `dist/Firekeeper.exe` (one file, no console) and `dist/Firekeeper-Setup.exe`. The .exe keeps its settings,
reference data, vanilla snapshots and backups in `%LOCALAPPDATA%\Firekeeper`;
`packaging/seed-user-data.ps1` copies them over from a source checkout.

### Install / uninstall

```
dist\Firekeeper.exe --install
```

Copies the .exe to `%LOCALAPPDATA%\Programs\Firekeeper`, adds a Start menu shortcut and
an entry in **Settings › Apps › Installed apps** (per user, no admin). Run it again after a
rebuild to update. Uninstall from Installed apps (or `Firekeeper.exe --uninstall`): it removes
the program, shortcut and entry, and asks separately before deleting your data folder
(default: keep it, since it holds the backups). Your game and Vortex files are never touched.

## Safety

- Before any file is overwritten, a copy goes to `backups/<date-time>/`.
- Params you didn't touch are written back byte-for-byte.
- Files are overwritten in place, so Vortex's links keep working.
- Vanilla is detected from the game folder (`.bak`, `.vortex_backup`, untouched files)
  and snapshotted into `data/vanilla/` the first time it's used.

## Reference data

Field and instruction names come from community projects (Paramdex via
DSMapStudio/Smithbox, EMEDF via DarkScript3). They aren't part of this repository:
Settings › Reference data copies them once from your own installs into `data/`.

## Tests

```
python -m unittest -v
```

Uses the real game and mod files on this PC and skips what it can't find.

## Roadmap

- **Compass** (in progress): a ReShade add-on that draws a compass bar with markers for bonfires, bosses, NPCs, items and area entrances, shows whether a marker is above or below you, and lists objectives to follow. Source in `compass/`. Its text uses the fonts Cinzel and EB Garamond (SIL Open Font License 1.1; licences in `compass/fonts/`). *High priority*
- Item, weapon and armour names in item-lot and shop rows (from the game's text files). *Medium priority*
- Dark Souls III and Elden Ring support (encrypted regulation files, newer formats). *Planned*
- Dark Souls II: Scholar of the First Sin support. *Planned*

Suggestions from players are marked **(Player feedback)** when they come in.

