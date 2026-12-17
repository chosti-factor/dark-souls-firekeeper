# Changelog

## 0.1.0 (2026-12-16)

First public release. Dark Souls Remastered only.

- **Param editor**: open GameParam and DrawParam from the game or your Vortex mods, with field names, descriptions and dropdowns. Changes from vanilla are highlighted. Edit, duplicate, rename, delete or revert rows.
- **Param merging**: combines several mods field by field against vanilla. Real conflicts are listed for you to pick.
- **Event merging** (`.emevd`): event by event, plus line-by-line merging of start-up events that several mods edit. Warns when a merge would leave a mod's event never starting, with a one-click fix.
- Backs up every file before overwriting it, and writes through Vortex's links.
- **Firekeeper-Setup.exe**: installs per user (no admin), Start menu shortcut, uninstall from Installed apps (asks before deleting your data and backups).
