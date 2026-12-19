# Findings: Dark Souls Remastered files, memory and the Compass

What was found while building Firekeeper and the Firekeeper Compass add-on, and how sure each finding is.
Everything was worked out from a Steam copy of Dark Souls Remastered (DSR), with general knowledge of
SoulsFormats-style tools. No code was copied from other projects.

How sure:
- **Seen**: checked in game by the player.
- **Measured**: checked in files or logs, but not seen in game.
- **Assumed**: inferred; it may be wrong.

Open questions are in [RESEARCH.md](RESEARCH.md). Test steps and verdicts per build are in [TODO.md](TODO.md). The changelog for players is
[CHANGELOG.md](../CHANGELOG.md).

Contents: [File formats](#file-formats) · [Game facts](#game-facts) · [Game memory](#game-memory-exe-of-2025-11-15)
· [Compass markers](#compass-markers-where-each-kind-comes-from) · [Compass design](#compass-design-decisions-and-why)
· [Character panel](#character-panel) · [Merging](#merging) · [Firekeeper tests](#firekeeper-tests-2026-12-16)
· [Traps](#traps) · [Open questions](#open-questions)

## File formats

| Format | What it holds | Layout notes | Status |
|---|---|---|---|
| DCX (DFLT) | A compressed wrapper around most files | Big-endian header; the zlib data starts at the DCA block + 8. Some mods ship streams without the zlib end checksum, e.g. 4K Ultimate Edition Patch 1's `item.msgbnd` and MTD Update's files. The data still decodes in full, so Firekeeper reads them leniently and keeps the size check | Measured |
| BND3 | An archive of files | The format byte (0x74 in DSR) is a set of bit-reversed flags; the first parser read garbage until that was handled. Entries are 24 bytes; data is aligned to 16 | Measured, round-trips byte for byte |
| PARAM (DS1) | One parameter table (rows of game data) | 32-bit; 0x30-byte header, 12-byte row table, row names at the end (Shift-JIS). DSMapStudio pools identical names. Params with a single row need the row size from Paramdex: LevelSyncParam is 220 bytes, and guessing gave 222 and a merge crash | Measured |
| Paramdex definitions | Field names and types per param | Imported locally into `data/`, never committed (licence unclear). They include FromSoftware's Japanese field labels, which settle what a field means, e.g. MoveParam `superDash` = ダッシュ移動, the sprint | Measured |
| EMEVD (DS1, version 0xCC) | Event scripts | 32-bit (not 64). Instructions are 0x18 bytes; vanilla arguments are 4-aligned plus 4 trailing bytes, while DarkScript3 pads to 16. The game loads both. Events 0 and 50 start everything; InitializeEvent = 2000[00], with the event id at argument offset 4 | Measured, 20 files byte-identical after a round trip |
| EMEDF (DarkScript3's instruction list) | Instruction names | JSON with `//` comments and trailing commas: strip them before parsing. Imported locally, never committed (DarkScript3: "All Rights Reserved") | Measured |
| Talk ESD (`script/talk/*.talkesdbnd.dcx`) | Menus and dialogue state machines | "fsSL", 64-bit layout in DSR, header 0x6C, data offsets relative to 0x6C. The state-machine table sits at data + 72. A state is 0x48 bytes, a condition 0x38, a command 0x18, an argument 0x10. Expression bytecode: 0x00–0x7F = value − 64, 0x82 int32, 0x80 float, 0x84+n = call with n arguments, 0x8C–0x96 arithmetic and comparisons, 0x98 &&, 0x99 \|\|, 0xA5 UTF-16 string, 0xA1 end. Functions: 15 = event flag, 23 = chosen menu entry (13 kindle, 14 reverse hollowing), 35 = character type (0 human, 8 hollow), 21/22 = Yes/No result. Commands: c1.0 = FromSoftware's Japanese debug label, c1.11 = set flag, c1.17 = show a message, c1.47(10,1,1) = humanity −1 (assumed) | Measured (decoded with a throwaway script) |
| TAE (animation events, inside `.anibnd`) | Timings of events in each animation | 'TAE ', animation count at 0x54, id table at 0x58; each animation has events (start, end, data pointer), times in seconds (×30 = frames). Files re-saved by a tool differ in layout and padding everywhere: compare event content, not bytes | Measured |
| MSB (`map/MapStudio/*.msb`) | Map layout | Sections MODEL, EVENT, POINT, PARTS. Parts: position at +0x14, rotation at +0x20, base data offset at +0x58, type data offset at +0x5C; entity id = first int of the base data. Part types: 0 map piece, 1 object, 2 enemy, 4 player, 5 collision, 8 navmesh, 9 dummy object, 10 dummy enemy, 11 connect collision. Enemy type data: [2] think, [3] NpcParam, [4] talk id (0 = can't talk), [6] character init, [7] collision index. Collision type data: byte 0 = hit filter (8 = normal ground); short 18 = place-name id (−1 = none). Connect collision: bytes 4–5 = the neighbouring map's area and block. Events: entity at base data + 8; type 4 = treasure (data[1] = part index, data[2..6] = item lots); type 8 = spawn point (data[0] = point index). Points: position at +0x10 | Measured |
| FMG (text) | Names and messages | Group count at 0x0C, string offsets at 0x14, groups from 0x1C (index, first id, last id), UTF-16LE. `item.msgbnd`: 10 items, 11 weapons, 12 armour, 13 rings, 14 spells, 18/119 NPC names (boss bars), 19/120 place names (1000–1810). `menu.msgbnd`: 30/101 event text | Measured |
| HKX collision (`map/mXX_XX_00_00/h*.hkxbhd` + `.hkxbdt`) | Ground and wall shapes | A split binder of DCX'd Havok 2015 files, one per MSB collision model. Each mesh is a vertex list plus triangles (index groups of 4). Vertices are relative to the model; the MSB part's position (and, on 3 parts, a y rotation) places them in the shared world space. Reader: `firekeeper/formats/hkx.py` | Measured |

## Game facts

- **One world space:** all maps share one coordinate space; y is up. Seen for Firelink, Undead Burg and
  Parish; the collision work fits it everywhere.
- **Bonfires** are object model o0200 (o0201 also at Firelink). The same bonfire often sits in two maps,
  so they're deduplicated by position. m12_01 has a grid of unused o0200 copies. Of 62 o0200 objects, 46
  are real bonfires.
- **Bonfire names (Better Bonfire mod):** common.emevd event 9930 is started from event 0 once per
  bonfire with (slot, 9930, text id, area, block, flag, spawn entity). The text id is in menu.msgbnd
  (9930–9975 names, 9910–9921 area headings). The spawn entity is an MSB spawn event whose point gives the
  position. All 46 land within 8 m of an o0200.
- **Better Bonfire flags,** decoded from its 77 bonfire menu scripts: 9909 on = kindle while hollow (No
  Human Check is Better Bonfire's own optional file that only flips this). 9908 on = Reverse Hollowing
  without humanity. Its state 904 is vanilla's "offered humanity" state minus the humanity cost. The
  cursed and already-human refusals stay. Measured; seen working in game.
- **Movement speed:** comes from the animations (root motion). MoveParam picks the walk, run, sprint and
  roll animations per equip-load tier: rows 0/1 light, 5/6 medium, 10 heavy, 15 overloaded. Fields:
  `walk*` walking, `dash*` running, `superDash` sprint, `escape*` roll, `stepMove` backstep (assumed).
  SpEffectParam has no move-speed field, only stamina ones.
- **Equip load:** maximum = 40 + Endurance, ×1.5 with Havel's Ring (id 100), ×1.2 with the Ring of Favor
  and Protection (id 143). Assumed, not checked against the game's screen. Tiers: under 25 % light,
  25–50 % medium, 50–100 % heavy.
- **Item ids:** weapon and armour ids overlap, e.g. 202000 is both the Broadsword and the Gauntlets of
  Thorns, and 301000 both the Claymore and the Black Leather Armor, so look them up by kind and id.
  Upgraded weapons and armour are the base row + level (353001 = Elite Knight Leggings +1).
- **Shops:** ShopLineupParam row names (DSMapStudio's) start with the owner, e.g. "[Undead Merchant -
  Male]", "[Giant Blacksmith]", "[Andre]". That's how the compass tells merchants and blacksmiths apart.
- **Humanity** count lives in the save file, not in params. Falls from a height are deaths, not damage
  (`fallDamageRate` only softens falls you survive). Death drops souls and humanity, not items.
- **No pause offline:** "paused" means a game menu is open.

## Game memory (exe of 2025-11-15)

Found at runtime by the Compass from RTTI class names, not from fixed addresses. The values below are
what this exe gave.

| What | Where | Status |
|---|---|---|
| Static slots | WorldChrManImp exe+1C77E50, CameraMan exe+1C6E188, FieldArea exe+1C7A058 (filled once a character is loaded), MenuMan exe+1C88D98, GameMan exe+1C74E08, FadeMan exe+1C86518, FrpgMenuSys exe+1A32EC8 | Measured |
| vtable RVAs | PlayerIns 0x13251F0, WorldChrManImp 0x1328210, CameraMan 0x12EDF98, FieldArea 0x13387C8, PlayerGameData 0x13DD620, SpecialEffect 0x133F238, EquipGameData 0x13DA138, GameDataMan 0x13DBF70 | Measured |
| Player | WorldChrManImp + 0x68 → PlayerIns | Measured |
| Player position | FieldArea + 0x110 (x, y, z float; copies at +0x170/+0x180). It tracked an elevator ride and ended 0.8 m from the Firelink bonfire in the MSB. Also at PlayerIns → +0x7B8 → +0x30 | Seen |
| Any character's position | Same path as the player: ChrIns → +0x7B8 → +0x30 (learnt on the player, re-checked after moving) | Measured |
| Camera | Matrix at CameraMan + 0x30; forward = row 2; heading = atan2(m[8], m[10]) | Seen |
| Game menu open | MenuMan + 0x50 ≠ 0 (8 = Start menu; 2 and 5 seen in other menus) | Seen |
| Loading screens | Position unreadable for ~0.5 s, then 0,0,0, then a new PlayerIns. The player is ready before the loading screen ends, so the compass waits until you move or turn the camera | Seen |
| Loaded characters | EnemyIns objects, two pointer steps from WorldChrManImp: 50–150 at a time | Measured |
| PlayerGameData | PlayerIns + 0x578. Name at +0xA8 (UTF-16). HP +0x14 / max +0x18 / base max +0x1C. Stats from +0x40, one every 8 bytes: 18 11 23 18 13 10 11 10 for the test character (order assumed VIT ATN END STR DEX RES INT FTH). Equipment from +0x324: weapons L1 R1 L2 R2, 4 ammo slots, armour head/body/arms/legs at +0x344, +0x354 unknown (1400), rings +0x358/+0x35C, then quick items | Measured |
| Equip load | No float equal to the summed weight was found in PlayerGameData or PlayerIns: the game probably computes it on the spot | Measured (negative) |
| Active effects | A pool of nodes, 0x50 bytes apart: effect id at +0x30, next at +0x40, previous at +0x48. Reached through SpecialEffect, but the path to a node differs per load, so the compass keeps the node holding the always-on effect 125000 and walks from it. Right after a load that effect isn't there yet (found ~30 s later) | Measured |
| Controller | The exe imports XINPUT1_3.dll by ordinal (#2 XInputGetState). Patching that import hides buttons from the game | Seen (Back, and the whole pad while the pin list is open) |
| RTTI classes that exist | ChrIns, EnemyIns, PlayerIns, PlayerGameData, EquipGameData, ChrAsm, SpecialEffect, GameDataMan, MenuMan, FrpgMenuDlgTE_MapName (area banner), FrpgMenuDlgIngameStatus, 10 camera classes | Measured |

Dead end: picking "the biggest moving float triple" as the position chose a misaligned wrong source
(BloodStainMan). Learning the camera from the running direction picked a camera that follows the
character's facing (ChrCam + 0x140), so the compass turned with the left stick. Never learn the camera
that way once it's known.

## Compass markers: where each kind comes from

Firekeeper writes them with `python -m firekeeper.compass "<game folder>"` to
`FirekeeperCompass-markers.tsv` (kind, name, map, x, y, z). The add-on reads it from the game folder, so
each game folder has its own file; it's plain text and can be edited by hand.

| Kind | Source | Count | Accuracy |
|---|---|---|---|
| Bonfire | Better Bonfire's warp events (see Game facts) | 46 | Seen |
| Boss | Map scripts' DisplayBossHealthBar (2003[11]: state, entity, slot, NPC-name id) → that enemy part; same name within 50 m merged. Bosses without a bar (hydras) are missing | 28 | Measured |
| Fog gate (shares the boss kind) | Events that play the walk-through-fog animation 7410 (2003[18]); their object entities come from the event or its InitializeEvent arguments; named after the nearest boss within 60 m, else the map | 46 | Measured |
| NPC | Enemy parts with a talk id, named by NpcParam row names. The map places an NPC at every spot they can ever appear in the story, so the add-on shows one only where a loaded character stands within 5 m | 36 | Some still show where nobody is (seen, 4c) |
| Merchant / blacksmith | NPCs whose name matches a shop owner (owner inside the name, name inside the owner, or the owner's first word unless it's generic: Undead, Crestfallen, Giant, Knight, Lady). "Crestfallen Warrior" was a false match before that rule | 34 (20 names) | Measured |
| Item | Treasure events (corpse or chest part) → item lots → names by category (0 weapon, 0x10000000 armour, 0x20000000 ring, 0x40000000 goods). Each lot's pickup flag (`getItemFlagId`) could hide collected items later | 420 | Measured |
| Area entrance | Collision shapes: where two areas' floors meet within 1 m, or one area's walls stand on another's floor (ladder shafts, only if the floors never touch); same pair within ~15 m merged | 98 | Measured; not seen in game |

Area entrances, in more detail:
- **Unnamed ground:** 62 % of the collision area has no place name. Each map's default is its map number
  × 10, e.g. m15_01 → 1510 Anor Londo. Assumed from the files.
- **Hit filter:** only filter 8 (normal ground) counts. Other filters are kill planes and invisible walls,
  which made the Kiln "touch" Demon Ruins.
- **Overlapping maps:** some maps share space without being loaded together (the Kiln over the Tomb of the
  Giants). The connect-collision parts list each map's real neighbours, and contacts between different
  maps only count between neighbours.
- **Checks:** Burg/Parish lands 8 m from the earlier guess. Quelaag's Domain / Demon Ruins lands at
  (130, −243, 130), where the two areas really meet; the earlier guess was 35 m off.
- **Uncertain:** several markers on long seams (Demon Ruins/Lost Izalith 5, Burg/Darkroot Basin 4, Great
  Hollow/Ash Lake 4); Battle of Stoicism; Firelink/Valley of Drakes; Firelink/Firelink Altar.
- **One marker per crossing (5b):** each crossing is found from both sides ("A (from B)" and "B (from A)", about 1 m apart); the compass showed both icons (5a clip at Sen's gate; user: "only one is necessary"). Pairs within 10 m became one marker "A / B" halfway between: 98 -> 50 markers (2 with no partner keep their name). Measured.
- **Missing by design:** transitions with no ground between the areas (elevators, the bats to Anor
  Londo, paintings, warps).
- **Dropped methods:** placing areas by the enemies standing on their collisions found 16 entrances at
  40 m and 40 at 80 m, some false. It's kept as the fallback when collision files can't be read.
- **Not in the files:** sub-areas such as "upper Blighttown" (there's only one "Blighttown"). They'd have
  to be hand-made markers.

Other files Firekeeper writes for the add-on:
- `-areas.tsv`: 4 m columns of each area's floor height range, for the Area line.
- `-minimap.bin`: the minimap's floors (format in `write_minimap`, firekeeper/compass.py). 1 m cells, every
  floor height in a cell (decimetres) with its map; floors of one map within 1 m in a cell are one (the
  higher end kept). 660k cells, 1.6M floors, up to 33 floors in one cell, 7.4 MB, ~10 s to bake. Also the
  maps the game loads together (connect collisions), so overlapping maps that don't link (the Kiln over the
  Tomb) aren't drawn together. Measured.
- `-effects.tsv`: every SpEffectParam row, with its icon and name.
- `-equipment.tsv`: weapon, armour and ring weights.

## Compass design: decisions and why

- **Goal (player):** "i'm just tired of getting lost while trying to get to an objective/follow a
  walkthrough". A compass bar like Skyrim's Compass Navigation Overhaul: the look only, no code.
- **ReShade add-on:** the game's HUD can't be extended with data files. ReShade 6.9.0's add-on build was
  already installed, and drawing uses ImGui. Our own Present hook was ruled out: it's riskier next to
  ReShade and the DLSS 5 feeder.
- **Range:** markers within 100 m (3D straight-line distance; the game is very vertical), bosses and fog
  gates within 50 m, items within 40 m (player's picks; items and the totals are my picks). At most 6
  unpinned icons, 2 per kind. Pinned objectives always show.
- **Look:** a flame for bonfires, a red horned skull for bosses, a misty doorway for fog gates, a blue
  figure for NPCs, a coin for merchants, a glowing dot for items, a green doorway for entrances.
  - Seen and liked: icons grow (0.7×–2×) and brighten (35–100 %) as you approach.
  - Seen, too crowded: 400 m (build 1b) and 5 per kind (build 3).
- **Hiding:** the compass hides at the title screen, in menus (MenuMan + 0x50) and during loads. Seen,
  including the late-loading-screen fix.
- **Pin list:** Back on the controller (hidden from the game) or F7. D-pad left/right switch pages (LB/RB
  dropped: player). A pins and unpins; Y (H on the keyboard) shows or hides the page's kind. Holding the
  D-pad scrolls. "Quest Objectives" is the first page, still empty. Buttons held when the list closes stay
  hidden from the game until released, so B no longer rolls.
- **Quest Objectives (planned):** route steps in our own words, ticked from event flags. Generic
  walkthrough wording is fine; terms an author coined are reworded.

## Minimap: decisions and why

- **Request (user, 2026-12-19):** "how much work would it be to draw a minipap to the obejctive?" with three
  Skyrim mods for inspiration. Build 5a seen in game 2026-12-19 at the Undead Parish / Sen's Fortress gate
  (log + 2 clips); user: "both clips show the map, which looks nice". Blighttown, the Depths and Anor Londo
  not seen in game yet (offline previews only).
- **Cost (measured, 5a log, 4K screen):** 0.24-0.87 ms per frame for 2,250-4,200 cells drawn.
- **Which map you're on (measured):** the floor nearest under your feet. At Sen's gate it switched between
  Undead Parish (m10_01) and Sen's Fortress (m15_00) three times while standing in the gateway: harmless,
  the two maps are linked so the same floors show.
- **Drawn from the collision floors,** not the game's map textures (DSR has no in-game map). Each 1 m cell
  shows the highest floor at most 2 m above your feet: what's over your head is cut away (Detailed
  MiniMap's cutaway idea). Floors near your height bright, darker further down, gone past 30 m. A cell
  with nothing below but a floor up to 10 m above shows it faint (stairs, hills going up). Lines: edge of
  the ground; steps 2–4 m (thin); drops over 4 m (thick). Only the map you stand on (the floor nearest
  under your feet) and the maps linked to it. My picks, measured on offline previews.
- **No anti-aliasing on the map's cells:** with it, ImGui's soft quad edges left faint lines between the rows (5a clip, 4K). Turned off for the cell fill only (5b).
- **Steps at 2 m, not 1.2 m:** floor triangles go up to 60° (|ny| ≥ 0.5), so steep ramps climb ~1.7 m per
  cell; at 1.2 m Blighttown's ramps were striped with lines (offline preview, measured).
- **Place and size (my picks):** round, bottom right above the souls counter (5b: 35 px higher at 1080p; at 5a's place the area name sat on the souls box, seen in a clip) (HP top left, objectives top
  right, items bottom left), 270 px across at 1080p, 40 m around you; turns with the camera (option: north
  up). Settings: on/off, north up, range 20–100 m, size 0.5–2, opacity. Hides with the bar.
- **Markers:** same kinds and rules as the bar (NPC icons only where someone stands, items within the item
  range); half-bright with an up/down arrow when more than 8 m / 4 m higher or lower. Pinned: icon with a
  gold ring on the map, or a gold arrow on the rim (first pin: with distance and up/down).
- **Player arrow = the camera's direction:** the character's own facing isn't read from memory yet.
- **Reference mods (ideas only):** Detailed MiniMap (GitHub Neutral9/DetailedMiniMap, also Nexus 194402) is
  GPL-3.0: its code can't be used without making this repo GPL. It renders the loaded 3D meshes from above
  into a texture, with a cutaway above the head and quest targets pinned to the rim. The Wayfarer's Vantage
  (Nexus 200047; the user's download "Source And Modders Guide") states no licence, so no code may be
  used. It bakes one terrain height per point (outdoor relief, contours, tilt), which doesn't fit stacked
  floors; its route search is in RESEARCH (Minimap).

## Character panel

The player asked for "character name, equip load, active status effects, area name if it is easy". It
shows only while the pin list is open, to its left (player).

| Line | How | Status |
|---|---|---|
| Name | PlayerGameData + 0xA8 | Measured |
| Area | Nearest floor in the area map, at the player's height. Offline spot checks: right | Measured |
| Equip load | Sum of the equipped weights / (40 + Endurance) × rings, marked `*` | Measured (build 4d); the test character is at ~71 %, heavy |
| Effects | Effect-node walk (see Game memory); only effects with an icon are shown | Measured (build 4d) |
| Position | Dropped (player: only useful to the code) | — |

## Merging

- **Params:** a three-way merge against vanilla, field by field; the later mod in the list wins. A row
  added by several mods is merged field by field against the first one that added it.
- **Events:** per event. Events several mods edit (and events 0/50) are merged line by line; two inserts
  at the same spot are both kept. Identical events must compare equal, or they show up as conflicts.
- **A mod's optional file** that flips one setting (No Human Check on Better Bonfire's page) is a variant
  of the main file, not a conflict.

## Firekeeper tests (2026-12-16)

| What | Result |
|---|---|
| BND3 round trip | Byte-identical; DCX recompresses fine |
| Param rebuild | Same content for every param; untouched params written as they were |
| Paramdex definitions vs row sizes | All match (LevelSyncParam needs the 220-byte hint) |
| Field decode → encode | Identical |
| EMEVD round trip | 20 files byte-identical; DarkScript3-written files: same content, different end padding |
| Re-merging three mods | Reproduces a hand-made merge exactly |
| UI, window, exe and installer | Work |

## Traps

- **windows.h macros:** windows.h defines `far` and `near` as macros, so don't use them as variable names
  (hit twice: C2513).
- **ReShade overlay:** the `reshade_overlay` event fires every frame once an add-on registers it.
- **ReShade gamepad navigation:** it blocks mouse and keyboard from the game, but not XInput.
- **Vortex top folders:** mod archives with a top folder make Vortex deploy into a game subfolder, where
  the files are silently inactive. Move the files up one level and deploy again.
- **Worktrees lack `data/`:** Paramdex is git-ignored, so `python -m firekeeper.compass` run from a git
  worktree writes markers without items and fails on the effects file (seen 2026-12-19: 288 markers instead
  of 708). Link the main checkout's `data` into the worktree first (a junction), then rerun.
- **Steam "Verify integrity":** it silently replaces every non-original file in the game folder. Never run
  it with Vortex links deployed.
