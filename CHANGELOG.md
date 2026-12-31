# Changelog

## 0.2.0 (in progress)

- **Compass** (new, test builds): a ReShade add-on that draws a compass bar at the top of the screen. Nearby bonfires show as flames that grow as you get close, with an arrow when a bonfire is above or below you; the one you face shows its name and distance. Bonfire names are the ones from Better Bonfire's warp menu.
- **Pinned objectives**: the controller's Back button (or F7) opens a list to pin bonfires; pinned ones always show on the compass and in an objectives list at the top right, and are kept between sessions. Back no longer opens the gestures menu.
- The compass turns with the camera only (a test build followed where your character faced), shows only in game (not at the title or during loading screens) and hides while a game menu is open; it learns which menu is open from your first few Start presses.
- Closing the pin list with B no longer makes your character roll.
- Holding up or down in the pin list keeps scrolling.
- The pin list opens on a "Quest Objectives" page (route steps to follow; filled in a later build).
- **More markers**: bosses (red horned skull), fog gates (misty doorway), NPCs and merchants (blue figure), item pickups (glowing dot) and area entrances (green doorway), each with its own on/off switch and its own page in the pin list. "Most markers shown" now counts per kind. Farther markers are drawn smaller and dimmer, so the nearest stands out when two share a direction.
- Area entrances now come from the game's collision shapes: 98 spots where two areas' ground meets (before: 40 guessed from where enemies stand), including Anor Londo, the Great Hollow and the Oolacile areas.
- **Character panel** next to the pin list (Back): your character's name, the area you're in, equip load and active effects (rings, spells, items). Test build: it searches the game's memory and logs what it finds.
- Fewer icons: at most 6 on the bar (2 of each kind, items only within 40 m); people icons only where someone is actually standing.
- Show or hide a kind of marker from the pin list with Y (H on the keyboard).
- **Merchants and blacksmiths** have their own kind (coin icon), page and switch, separate from other NPCs. Pages in the pin list switch with the D-pad left/right only. Markers show within 100 m, bosses and fog gates within 50 m (both adjustable).
- **Area entrances from the game's collision shapes**: about 100 entrances, placed where two areas' ground meets, including Anor Londo, the Great Hollow and Oolacile.
- Firekeeper finds your Vortex mods when their folder is on another drive: it reads the place from Vortex's own record in the game folder, and looks again when a saved folder is gone.
- Firekeeper reads files whose compressed data lacks the final checksum (some texture and text mods ship them).
- **Route to your objective** (test build): a gold line on the minimap shows the way to the first pinned objective along the game's own walkable paths (lifts and ladders included), and a gold chevron under the compass bar points along it. It updates as you go. Turn it off in the add-on's settings. Pinned objectives unpin themselves once you reach them (within 1 m). No line is drawn to an objective that isn't on a walkable path (some area entrances and boss arenas), instead of one that leads to the wrong floor.
- Firekeeper reads map layout (`.msb`) and text (`.fmg`) files, and writes the compass's marker list: `python -m firekeeper.compass "<game folder>"`. It also writes the route graph from the game's navigation meshes (`FirekeeperCompass-route.bin`).

## 0.1.0 (2026-12-16)

First public release. Dark Souls Remastered only.

- **Param editor**: open GameParam and DrawParam from the game or your Vortex mods, with field names, descriptions and dropdowns. Changes from vanilla are highlighted. Edit, duplicate, rename, delete or revert rows.
- **Param merging**: combines several mods field by field against vanilla. Real conflicts are listed for you to pick.
- **Event merging** (`.emevd`): event by event, plus line-by-line merging of start-up events that several mods edit. Warns when a merge would leave a mod's event never starting, with a one-click fix.
- Backs up every file before overwriting it, and writes through Vortex's links.
- **Firekeeper-Setup.exe**: installs per user (no admin), Start menu shortcut, uninstall from Installed apps (asks before deleting your data and backups).
