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
· [Character panel](#character-panel) · [Merging](#merging) · [Mods](#mods-whats-in-them)
· [Graphics add-ons](#graphics-add-ons-dlss-5) · [Firekeeper decisions](#firekeeper-decisions-and-why)
· [Firekeeper tests](#firekeeper-tests-2026-12-16) · [Build and release](#build-and-release) · [Traps](#traps)
· Open questions: [RESEARCH.md](RESEARCH.md)

## File formats

| Format | What it holds | Layout notes | Status |
|---|---|---|---|
| DCX (DFLT) | A compressed wrapper around most files | Big-endian header; the zlib data starts at the DCA block + 8. Some mods ship streams without the zlib end checksum, e.g. 4K Ultimate Edition Patch 1's `item.msgbnd` and MTD Update's files. The data still decodes in full, so Firekeeper reads them leniently and keeps the size check | Measured |
| BND3 | An archive of files | The format byte (0x74 in DSR) is a set of bit-reversed flags; the first parser read garbage until that was handled. Entries are 24 bytes; data is aligned to 16 | Measured, round-trips byte for byte |
| PARAM (DS1) | One parameter table (rows of game data) | 32-bit; 0x30-byte header, 12-byte row table, row names at the end (Shift-JIS). DSMapStudio pools identical names. Params with a single row need the row size from Paramdex: LevelSyncParam is 220 bytes, and guessing gave 222 and a merge crash | Measured |
| Paramdex definitions | Field names and types per param | Imported locally into `data/`, never committed (licence unclear). They include FromSoftware's Japanese field labels, which settle what a field means, e.g. MoveParam `superDash` = ダッシュ移動, the sprint | Measured |
| EMEVD (DS1, version 0xCC) | Event scripts | 32-bit (not 64). Instructions are 0x18 bytes; vanilla arguments are 4-aligned plus 4 trailing bytes, while DarkScript3 pads to 16. The game loads both. Events 0 and 50 start everything; InitializeEvent = 2000[00], with the event id at argument offset 4 | Measured, 20 files byte-identical after a round trip |
| EMEDF (DarkScript3's instruction list) | Instruction names | JSON with `//` comments and trailing commas: strip them before parsing. Imported locally, never committed (DarkScript3: "All Rights Reserved") | Measured |
| Talk ESD (`script/talk/*.talkesdbnd.dcx`) | Menus and dialogue state machines | DCX + BND3 of `t<id>.esd`. "fsSL", 64-bit layout in DSR, header 0x6C, data offsets relative to 0x6C. The state-machine table sits at data + 72 (id, states offset, count). A state is 0x48 bytes (id, conditions offset/count, entry/exit/while command offset/count, all int64); a condition 0x38 (target state offset, pass commands, subconditions, expression offset/size); a command 0x18 (bank, id int32, arguments offset/count); an argument 0x10 (offset, size). Expression bytecode: 0x00–0x7F = value − 64, 0x82 int32, 0x80 float, 0x84+n = call with n arguments (function id pushed first), 0x8C–0x96 arithmetic and comparisons, 0x98 &&, 0x99 \|\|, 0xA5 UTF-16 string, 0xA1 end; 0xA6/0xB7 sit between operands (short-circuit markers, can be ignored when reading). Functions: 15(flag) = event flag status, 23() = chosen menu entry (13 kindle, 14 reverse hollowing in the bonfire menu), 35() = character type (0 human, 8 hollow), 21()/22() = Yes/No result. Commands: c1.0(string) = FromSoftware's Japanese debug label of the state, c1.11(flag, 1) = set flag, c1.17(…, text id, …) = show a message or box, c1.47(10,1,1) = humanity −1 (assumed, see RESEARCH) | Measured (decoded with a throwaway script, not in the repo) |
| TAE (animation events, inside `.anibnd`) | Timings of events in each animation | 'TAE ', animation count at 0x54, id table at 0x58; each animation has events (start, end, data pointer), times in seconds (×30 = frames). Files re-saved by a tool differ in layout and padding everywhere: compare event content, not bytes | Measured |
| MSB (`map/MapStudio/*.msb`) | Map layout | Sections MODEL, EVENT, POINT, PARTS. Parts: position at +0x14, rotation at +0x20, base data offset at +0x58, type data offset at +0x5C; entity id = first int of the base data. Part types: 0 map piece, 1 object, 2 enemy, 4 player, 5 collision, 8 navmesh, 9 dummy object, 10 dummy enemy, 11 connect collision. Enemy type data: [2] think, [3] NpcParam, [4] talk id (0 = can't talk), [6] character init, [7] collision index. Collision type data: byte 0 = hit filter (8 = normal ground); short 18 = place-name id (−1 = none). Connect collision: bytes 4–5 = the neighbouring map's area and block. Events: entity at base data + 8; type 4 = treasure (data[1] = part index, data[2..6] = item lots); type 8 = spawn point (data[0] = point index). Points: position at +0x10 | Measured |
| FMG (text) | Names and messages | Group count at 0x0C, string offsets at 0x14, groups from 0x1C (index, first id, last id), UTF-16LE. `item.msgbnd`: 10 items, 11 weapons, 12 armour, 13 rings, 14 spells, 18/119 NPC names (boss bars), 19/120 place names (1000–1810). `menu.msgbnd`: 30/101 event text | Measured |
| HKX collision (`map/mXX_YY_00_00/hXX_YY_00_00.hkxbhd` + `.hkxbdt`) | Ground and wall shapes | A split binder (BHF3 header with BND3-style 24-byte entries; BDF3 data) of DCX'd Havok 2015 files, one per MSB collision model (`mXX_YY_00_00\h1000B1A10.hkx.dcx` = model h1000B1). Havok 2015 tagfile (TAG0, SDKV 20150100): sections start with a big-endian uint32 size (top 2 bits: leaf) and a tag; TYPE/TSTR hold names, TNAM the type list (varints), INDX/ITEM 12-byte little-endian items (type \| flags << 24, DATA offset, count). Meshes are hkpStorageExtendedMeshShape subparts: an hkVector4 vertex array followed by hkUint16 indices, 4 per triangle (a, b, c, 0). Vertices are relative to the model; the MSB part's position (and, on 3 parts, a y rotation) places them in the shared world space. Reader: `firekeeper/formats/hkx.py` | Measured |
| NVM navmesh (`map/mXX_YY_00_00/mXX_YY_00_00.nvmbnd.dcx`, a DCX + BND3 of `nNNNNBxAxx.nvm`) | Where characters can walk (the AI's walkable surface) | Header: version 1, vertex count, vertex offset (0x80), triangle count, triangle offset, a search-tree offset, then an entity count + offset (non-zero in only 9 of ~800 files). Vertices 3 floats in the navmesh MODEL's space: place them with the MSB navmesh part (PARTS type 8, model `nNNNNBx`) position/rotation, as for collisions (the `.nvmdump` text gives the same positions but is missing for m11_00 and lists stale names). Triangles 0x1C bytes: 3 vertex indices, 3 neighbour triangle indices (edge v0-v1, v1-v2, v2-v0; -1 = open edge), flags (bits 16-31 seen; bit 29 comes with a small count in bits 2-4; meanings not decoded). 18 real maps: ~800 navmeshes, ~100,000 triangles (m99 test maps skipped) | Measured 2026-12-19 |
| MCP (`.mcp`, same folder) | The navmesh "rooms" and which touch | Header (2, ?, room count, room table offset); index lists from 0x10; rooms 0x28 bytes: map id (bytes 00 00 YY XX = mXX_YY), room index, neighbour count, offset of its neighbour index list, bounding box min/max (6 floats, world space). Rooms ~ one per navmesh (m10_01: 102 rooms, 108 navmeshes) | Measured 2026-12-19 |
| MCG (`.mcg`, same folder) | The game's coarse route graph | Header (1, 0, node count, node offset, edge count, edge offset). Nodes 0x20: neighbour count, position (3 floats, world), offset of a node index list, offset of an edge index list, a room index or -1, junk pointer. Edges 0x24: node A, count + offset of a triangle index list, node B, count + offset, room (MCP index), map id, cost (float). Nodes sit on the borders between rooms ("gates"); the triangle lists name the gate's triangles on each side. Every map's graph is one connected piece; maps are not linked to each other. Cost vs straight distance: median 1.8x, 231 of 2,799 edges over 50x (assumed: penalised links such as ladders or doors) | Measured 2026-12-19 |

## Game facts

- **One world space:** all maps share one coordinate space; y is up. Seen for Firelink, Undead Burg and
  Parish; the collision work fits it everywhere.
- **Bonfires** are object model o0200 (o0201 also at Firelink). The same bonfire often sits in two maps,
  so they're deduplicated by position. m12_01 has a grid of unused o0200_02xx copies (an unused arena),
  skipped. Of 62 o0200 objects, 46 are real bonfires; the 16 without a name are dropped as decorations or
  unused copies (whether some are unlit decorations wasn't checked).
- **Bonfire names (Better Bonfire mod):** common.emevd event 9930 (the one with WarpPlayer 2003[14]) is
  started from event 0 once per bonfire with (slot, 9930, text id, area, block, flag 1AB99xx, spawn
  entity). The text id is in menu.msgbnd Event text (9930–9975 names, 9910–9921 area headings). The
  spawn entity is an MSB event of type 8 ("復活イベントNN"; entity at base data + 8, base data offset at
  entry + 0x2C) whose type data[0] is a point index; that POINT entry's position is at +0x10 (its index at
  +8). All 46 land within 8 m of an o0200. The warp flags are 11AB99xx (Better Bonfire's menu scripts).
  Labels: generic names get their area ("Blacksmith (Undead Burg / Parish)"); "Lordvessel" becomes
  Firelink Shrine. Readers: `firekeeper/formats/fmg.py`, `msb.read_points` / `msb.read_events`. Measured;
  names seen in game.
- **Better Bonfire flags 9909 / 9908,** decoded from its bonfire menu scripts (`script/talk`, 77 bonfire
  ESDs t1x0xxx, all identical in this logic), vanilla against Better Bonfire. Measured; both seen working
  in game:

  | Flag | Set by | Vanilla | With the flag on |
  |---|---|---|---|
  | 9909 | No Human Check's common.emevd (Better Bonfire's own: off) | Kindle while hollow is refused ("can't kindle while hollow", text 10010725), checked first | Kindle works while hollow. Still refused with no humanity and at the kindle maximum (those checks come before it). Still costs humanity (assumed: the kindle states are unchanged) |
  | 9908 | Nothing shipped sets it (Better Bonfire's: off); a personal merge set it | Reverse Hollowing: cursed → refused; already human → refused; no humanity → refused; else a Yes/No box, then 1 humanity is spent | No humanity needed, no Yes/No box, none spent: Better Bonfire's added state 904 is vanilla's "offered humanity" state minus the stat change c1.47(10,1,1). The cursed and already-human refusals stay |

  "Spends humanity" for c1.47(10,1,1) is read from FromSoftware's Japanese debug label in that state
  ("人間性を捧げた", offered humanity) plus it being the only difference; not traced in game.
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
- **Patched vs launch GameParam:** a 2018-05-24 (pre-patch) GameParam differs from the 2018-07-11
  (patched) one only in 30 SpEffectParam rows: that's the game patch, not mods. Measured.
- **The exe** is x64 and D3D11, with no DLSS of its own. Blighttown's swamp slows walking (game fact).
- **More HP:** SpEffect `maxHpRate` 2 on an always-on effect doubles the player's max HP; PlayerGameData
  showed max 1484 against base 742. Enemy HP is per NpcParam row. Seen in game.
- **Move-speed edit:** in MoveParam, giving rows 5/6 (medium load) the light rows' walk/dash/superDash
  animations (walk 300-303 → 200-203, dash 550-553 → 500-503, superDash 760 → 510) makes medium load
  walk and run like light load. Rolls and backsteps are separate fields. Not yet seen in game (the test
  character was at heavy load).

## Game memory (exe of 2025-11-15)

Found at runtime by the Compass from RTTI class names, not from fixed addresses. The values below are
what this exe gave.

| What | Where | Status |
|---|---|---|
| How they're found | RTTI class names (the exe has 3061 RTTI classes) → vtables through their CompleteObjectLocators → `.data` slots holding an object with that vtable | Measured |
| Static slots | CameraMan exe+1C6E188 (filled at start), WorldChrManImp exe+1C77E50, FieldArea exe+1C7A058 (both filled once a character is loaded), MenuMan exe+1C88D98, GameMan exe+1C74E08, FadeMan exe+1C86518, FrpgMenuSys exe+1A32EC8 | Measured |
| vtable RVAs | PlayerIns 0x13251F0, WorldChrManImp 0x1328210, CameraMan 0x12EDF98, FieldArea 0x13387C8, PlayerGameData 0x13DD620, SpecialEffect 0x133F238, EquipGameData 0x13DA138, GameDataMan 0x13DBF70 | Measured |
| Player | WorldChrManImp + 0x68 → PlayerIns | Measured |
| Player position | FieldArea + 0x110 (x, y, z float; copies at +0x170/+0x180). It tracked walking and an elevator ride (y 28.5 → −60.6) and ended 0.8 m from the Firelink bonfire o0200 in m10_02's MSB; the start point matched m10_01's parts. A later route (Firelink → elevator → Parish/Burg) ended 1 m from m10_01's o0200_0005 (87.9, 15.0, 107.5), the same spot as m15_00's o0200_0000. Also at PlayerIns → +0x7B8 → +0x30 (learnt at runtime, still matched after 3 moves in both sessions) | Seen |
| Any character's position | NOT the player's first path: build 6 read EnemyIns → +0x7B8 → +0x30 and got no character within 5 m of any NPC spot all session (nearest 100-220 m), while Siegmeyer and Andre stood 3-10 m from the player (seen in two clips). Build 6b collects every path from PlayerIns (2 pointer steps) that holds the player's position (13 in one session: +0x7B8 → +0x30/+0xC0/+0xD0/+0x130, +0x840 → four offsets, +0x18 → +0x28 → +0x10/+0xA0/+0xB0/+0x110, one deeper) and picks, for EnemyIns, the one that puts the most characters on a collision floor at distinct spots: +0x7B8 → +0x130 (and +0x18 → +0x28 → +0x10 etc.) put 88 of 96 on a floor, +0x30 none. One loaded character stood exactly at the Undead Parish bonfire's spot (87.9, 15.5, 107.5); assumed to be the bonfire's kindle "character" (bonfires are NpcParam 100000 enemy parts in the MSB) | Measured (6b) |
| Camera | Matrix at CameraMan + 0x30; forward = row 2; heading = atan2(m[8], m[10]). 10 of 10 running samples agreed (build 1b). Only 2 rigid matrices live under CameraMan: +0x30 and DbgCamera + 0x10 (translation (0, 4, −8), likely a local orbit offset). 57 objects of 10 camera classes were on the heap; ChrCam + 0x140 also has the heading in row 2 (205 of 220 samples) but follows the character's facing, not the camera (see the dead end below) | Seen |
| Game menu open | MenuMan + 0x50 ≠ 0 (0 in game, 8 = Start menu; 2 and 5 seen in other menus). Found by learning at runtime: on Start or Esc presses, 4-byte fields of MenuMan, GameMan, FadeMan and FrpgMenuSys (0x1000 bytes each) were compared with their in-game values (taken 3 s after each load); a field that moved within 0.7 s of a press on ≥ 2 openings, came back ≥ 2 times and rarely changed otherwise won. +0x50 moved on 5 of 5 presses, 23 changes in a 13-minute session. Which other menus (bonfire, shop, talk) set it: see RESEARCH. Fallback if it ever fails: RTTI menu classes (MenuMan, FrpgMenuDlgStartTab, …Inventory, NowLoading, FadeMan, InGameMenuStep…) | Seen |
| Loading screens | Position unreadable for ~0.5 s, then 0,0,0, then a new PlayerIns. The player is ready before the loading screen ends (the compass showed early "during loading screens with the bonfire in the corner"), so after a load the compass waits until you move 0.5 m or turn the camera (or 60 s), from a reference taken 1 s after the new player object | Seen |
| Loaded characters | EnemyIns objects, two pointer steps from WorldChrManImp (collected every 5 s): 52–153 at a time. Not all of them: Andre (Undead Parish) was not among the 96 found while the player stood 3 m from his spot (6b). Cause found with 6c's deep search (not the 8000 cap: a scan looks at ~21000 objects): Andre's EnemyIns sits at WorldChrManImp → +0x7B8 → +0x1DF8, past the 0x800 bytes the scan read at depth 1 (6d reads 0x2000); and human NPCs (Siegmeyer, Rhea, Lautrec, Oswald, Big Hat Logan) are PlayerIns objects, like the player (Siegmeyer: WorldChrManImp → +0x10C8 → +0x70). With both, all present NPCs read "here", standing exactly on their spawn points; Frampt and Kaathe (not loaded, ~90 m) stayed empty | Measured (6c) |
| PlayerGameData | PlayerIns + 0x578. Name at +0xA8 (UTF-16; other strings: +0x12C a masked copy, +0x1C8 the Steam account name). HP +0x14 / max +0x18 / base max +0x1C. Stats from +0x40, one every 8 bytes: 18 11 23 18 13 10 11 10 for the test character (order assumed VIT ATN END STR DEX RES INT FTH). Equipment from +0x324: weapons L1 R1 L2 R2, 4 ammo slots, armour head/body/arms/legs at +0x344, +0x354 unknown (1400, hair?), rings +0x358/+0x35C, then quick items. Read on the test character: Knight Shield 1451000, Broadsword 202002, Sorcerer's Catalyst 1300000, Claymore 301000, ammo −1; Elite Knight Helm 350000, Armor of the Glorious 111000, Elite Knight Gauntlets 352000, Elite Knight Leggings 353001; rings 147 Blue Tearstone, 142 Evil Eye | Measured |
| Equip load | No float equal to the summed weight was found in PlayerGameData or PlayerIns: the game probably computes it on the spot | Measured (negative) |
| Active effects | SpecialEffect at PlayerIns + 0x278. A pool of nodes, 0x50 bytes apart: effect id at +0x30, next at +0x40, previous at +0x48. The path to a node differs per load (one session: SpecialEffect → +0x350 → +0x90 → +0x150; 125000 wasn't within 2 steps of SpecialEffect's first 0x100 bytes), so the compass keeps the node holding the always-on effect 125000 and walks +0x40/+0x48 from it, searching again every 5 s when lost. Right after a load that effect isn't there yet (found ~30 s later). Build 4c read +0x120 of a pool object instead and flickered between 7 effects and 0. Active in one test: 125000 (twice), 40, 16, 50, 6300 Super Armor, 6210 (armour stamina-recovery loss), none with an icon | Measured |
| Controller | The exe imports XINPUT1_3.dll by ordinal (#2 XInputGetState, #3 XInputSetState) and DINPUT8's DirectInput8Create. Patching the #2 import hides buttons from the game | Seen (Back, and the whole pad while the pin list is open) |
| RTTI classes that exist | ChrIns, EnemyIns, PlayerIns, PlayerGameData, EquipGameData, ChrAsm, SpecialEffect, GameDataMan, MenuMan, FrpgMenuDlgTE_MapName (area banner), FrpgMenuDlgIngameStatus, 10 camera classes | Measured |

Dead ends:
- Picking "the biggest moving float triple" as the position chose a misaligned wrong source
  (BloodStainMan + 0x330/0x340), so on an elevator the tester saw "x" change when it was y. It also fed
  the camera's forward-axis learning, which stayed ambiguous (8 of 16) in build 1.
- Learning the camera from the running direction moved from CameraMan + 0x30 to a heap FrpgPersCam
  (−row 2, 1 of 1) and then ChrCam + 0x140 (7 of 10 "confirmed"). ChrCam + 0x140 follows the character's
  facing, which agrees with the running direction by construction, so the compass turned with the left
  stick (build 2a). Never learn the camera that way once it's known; build 2b fixed it to CameraMan + 0x30
  and only logs the running agreement (10/10 and 8/10 after that).
- The game's equip-load figure: no float equal to the summed weight with a 40–400 float beside it was
  found (builds 4a–4c).

## Compass markers: where each kind comes from

Firekeeper writes them with `python -m firekeeper.compass "<game folder>"` to
`FirekeeperCompass-markers.tsv` (kind, name, map, x, y, z). The add-on reads it from the game folder, so
each game folder has its own file; it's plain text and can be edited by hand.

| Kind | Source | Count | Accuracy |
|---|---|---|---|
| Bonfire | Better Bonfire's warp events (see Game facts) | 46 | Seen |
| Boss | Map scripts' DisplayBossHealthBar (2003[11]: state, entity, slot short, NPC-name id short) → that enemy part; the NPC-name FMG (item.msgbnd) holds the bar names (2240 Capra Demon…); same name within 50 m merged (two Bell Gargoyles, Ornstein & Smough, Seath twice). Bosses without a bar (hydras) are missing | 28 | Measured |
| Fog gate (shares the boss kind) | Events that play the walk-through-fog animation 7410 (ForceAnimation 2003[18]); their object entities (part type 1) come from literal arguments or the InitializeEvent 2000[00] parameters (e.g. 11010090 gets objects 1011700/1011701 and regions 1012600/1012601); named after the nearest boss within 60 m, else the map | 46 | Measured |
| NPC | Enemy parts with a talk id (type data [4] > 0), named by NpcParam row names (DSMapStudio's, e.g. 251000 "Undead Merchant"); "Bonfire" (100000) skipped. The map places an NPC at every spot they can ever appear in the story (events enable and disable them), so the add-on shows one only within 5 m of a loaded EnemyIns (since 6c only after someone was seen at an NPC spot this session; until then all show and none is dimmed "(not here)", because a broken character list marked everyone absent in 6 and 6b) | 36 | Some still show where nobody is (seen, 4c); 6/6b: present NPCs marked "(not here)" (seen), see Game memory |
| Merchant / blacksmith | NPCs whose name matches a shop owner (owner inside the name, name inside the owner, or the owner's first word unless it's generic: Undead, Crestfallen, Giant, Knight, Lady). "Crestfallen Warrior" was a false match before that rule | 34 (20 names) | Measured |
| Item | Treasure events (type 4; type data [1] = corpse or chest part index, [2..6] = item lots) → ItemLotParam lotItemId/Category 01–08 → names by category (0 weapon, 0x10000000 armour, 0x20000000 ring, 0x40000000 goods) from item.msgbnd. Each lot's pickup flag (`getItemFlagId`) could hide collected items later | 420 | Measured |
| Area entrance | Collision shapes: ground-filter floor triangles (\|ny\| ≥ 0.5) sampled every 1 m; two areas meet where samples lie within 1 m (same map or linked maps), or one area's walls stand on another's floor (ladder shafts, only for pairs whose floors never touch); contacts grouped within ~15 m, groups under 3 points dropped; marker on the entered area's side. Takes ~17 s | 98 | Measured; not seen in game |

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
- **Agree with known routes:** Burg/Parish, Parish/Sen's gate, Parish/Firelink elevator, Firelink/
  Catacombs, Catacombs/Tomb, Burg/Depths, Depths/Blighttown, Blighttown/Quelaag's, Blighttown/Valley,
  Blighttown/Great Hollow, Great Hollow/Ash Lake, Quelaag's/Demon Ruins, Darkroot Basin/Valley ladder,
  the Oolacile chain (Sanctuary Garden → Sanctuary → Royal Wood → Township → Chasm), Anor Londo/Duke's
  Archives, Archives/Crystal Cave, Firelink Altar/Kiln. Measured.
- **Uncertain:** several markers for one pair on long seams or duplicated geometry (Demon Ruins/Lost
  Izalith 5, Burg/Darkroot Basin 4 up Havel's tower, Great Hollow/Ash Lake 4 in the trunk, Darkroot
  Garden/Basin 3, Burg/Firelink 2 along the aqueduct); Battle of Stoicism + Gazebo / Township (arena
  geometry); Firelink/Valley of Drakes (a wall contact near the New Londo stairs); Firelink/Firelink Altar.
- **One marker per crossing (5b):** each crossing is found from both sides ("A (from B)" and "B (from A)", about 1 m apart); the compass showed both icons (5a clip at Sen's gate; user: "only one is necessary"). Pairs within 10 m became one marker "A / B" halfway between: 98 -> 50 markers (2 with no partner keep their name). Measured.
- **Missing by design:** transitions with no ground between the areas (elevators such as the one to New
  Londo, the bats to Anor Londo, paintings, warps).
- **Dropped methods:** collision parts carry the place-name id but their shapes are in the Havok files,
  so build 3 first placed areas by the enemies and spawns standing on their collisions (enemy type data
  [7]); each entrance was the closest spot to a neighbouring area. Of 30 areas with collisions, 26 were
  located that way (none for Anor Londo, The Great Hollow, Battle of Stoicism + Gazebo). Neighbour pairs:
  5 within 40 m (16 entrances), 24 within 80 m, 64 within 150 m (many false). Widened to 80 m with parts
  of types 1/2/4/9/10, and the Kiln (1800) and Firelink Altar (1801) only with each other (they made
  false neighbours): 40 entrances, 650 markers in all. The old guesses were up to 35 m off. Kept as
  `approximate_entrances()`, the fallback when collision files can't be read.
- **Options weighed** when asked "could there be more than the 16 you found?": A widen to 80 m (~1 h,
  approximate), B read the Havok shapes (near exact, 1–2 days, best in a fresh session), C learn the
  area-name changes in game (exact, visited places only). Chosen: "A now, B fresh session"; both done.
- **Place-id sign:** negative place ids are treated like positive (meaning unknown, see RESEARCH).
- **Not in the files:** sub-areas such as "upper Blighttown" (there's only one "Blighttown"). They'd have
  to be hand-made markers.

Other files Firekeeper writes for the add-on:
- `-areas.tsv`: 4 m columns of each area's floor height range (unnamed ground = the map default), for the
  Area line: 69225 columns in the file, 48676 (x, z) cells and 32 areas once loaded in the add-on.
- `-minimap.bin`: the minimap's floors (format in `write_minimap`, firekeeper/compass.py). 1 m cells, every
  floor height in a cell (decimetres) with its map; floors of one map within 1 m in a cell are one (the
  higher end kept). 660k cells, 1.6M floors, up to 33 floors in one cell, 7.4 MB, ~10 s to bake. Also the
  maps the game loads together (connect collisions), so overlapping maps that don't link (the Kiln over the
  Tomb) aren't drawn together. Measured.
- `-effects.tsv`: every SpEffectParam row (851): id, icon, name, shown, what it does (the last two since
  build 6; the add-on still reads the old 3-column file: shown = has an icon). Shown (105): an icon
  (iconId ≥ 0: spells, items, most rings) or a ring gives it (EquipParamAccessory.refId; Havel's Ring and 9
  other rings have no icon). Names of rings and items come from item.msgbnd. "What it does" comes from
  the stat fields (`describe_effect`: maxHpRate, maxStaminaRate, equipWeightChangeRate, the four
  AttackPowerRate / AttackRate, Diffence (flat) / DiffenceRate, the DamageCutRates, staminaRecoverChangeSpeed,
  changeSuperArmorPoint, the regist*ChangeRates, soulRate, fallDamageRate, changeHpPoint per
  motionInterval, conditionHp as "(HP under n%)"); rates read "+50%", "-50%" or "x3" (≥ 2). Where the fields
  say nothing players know, or miss the point, a ring's own short description from the game
  (Accessory_description) is used: White Seance "Grants additional attunement slots", Dusk Crown "Grants
  extra magic castings, but halves HP" (fields alone: -50% max HP), Leo Ring "Boosts counter attacks of
  thrust weapons" (fields alone: +40% physical damage). Checked offline against all 41 rings, measured.
  Not shown: the merge's always-on 125000 (no name; it would read "x2 max HP, x3 damage, -95% damage
  taken, x10 souls, -50% fall damage") and armour effects such as 6210.
- `-equipment.tsv`: weapon, armour and ring weights (1610), keyed by kind and id.

The add-on itself writes `FirekeeperCompass-pins.txt` (kind, map, name per pin) and keeps its settings in
ReShade.ini under `[FirekeeperCompass]` (MarkerRange, BossRange, ItemRange, MaxMarkersTotal, MaxPerKind,
kind switches, "Hide while a game menu is open", "Show character panel"; the old Range and MaxMarkers keys
are ignored). Pins are matched by kind, so a pin saved as "npc" for someone who's now a merchant no
longer matches. Pins survive a restart (seen in the log).

Other games: the marker builder and the add-on's memory reading are DSR-only. Another game needs its own
addresses (a few days, a guess) and format readers.

## Compass design: decisions and why

- **Goal (player):** "i'm just tired of getting lost while trying to get to an objective/follow a
  walkthrough". A compass bar like Skyrim's Compass Navigation Overhaul: the look only, no code.
- **Effort estimates given first (2026-12-18)**, all needing an overlay DLL since the HUD can't be
  extended by data files: on-screen markers / compass 1–2 weeks; minimap 3–6 weeks (DS is very
  vertical: Blighttown, the Depths, Anor Londo stack floors, so a full map on a key would beat a corner
  minimap; re-estimated at 1–2 days plus test rounds once the collision shapes could be read, see TODO);
  a tracker for the game's NPC quests 2–3 weeks (mapping flags to steps); a journal item without an
  overlay 1–2 weeks (clunky); new quests with NPCs and dialogue: months, not realistic. The overlay is
  the shared base. Chosen: the compass; the minimap was dropped then ("forget about 2"); a quest list was
  asked for later as walkthrough "Quest Objectives", not the game's NPC-quest tracker.
- **ReShade add-on:** the game's HUD can't be extended with data files. ReShade 6.9.0's add-on build was
  already installed (it loads add-ons), and drawing uses ImGui. The code lives inside the Firekeeper repo
  (`compass/`, xmake, C++23, ReShade headers vendored in `compass/third_party`).
- **Controller route,** from ReShade 6.9.0's source: its overlay's "Gamepad navigation" (LB+RB+Start)
  only blocks mouse and keyboard from the game, not XInput (it reads XInput, doesn't hook it). Chosen:
  our own controller shortcut and pin list, hiding XInput from the game while it's open (~1 day). The
  route without ReShade (our own DLL/loader, Present hook and ImGui) was +3–5 days and riskier next to
  ReShade and the DLSS 5 feeder hooking the same swapchain.
- **Marker data** comes from the map files (MSB) and text (FMG) through Firekeeper (Python), written to a
  marker file the add-on loads; nothing is hard-coded in the add-on.
- **Test plan per build:** 1 find position/camera/area + an empty bar; 2 bonfire markers with name,
  distance and up/down; 3 more kinds, pinning, objectives list, settings. Mark keys (F8 / L3+R3 / a button
  in ReShade's Add-ons tab) were never pressed by the tester, so tests now learn from normal play and log
  a status line every 10 s.
- **Range:** markers within 100 m (3D straight-line distance; the game is very vertical), bosses and fog
  gates within 50 m, items within 40 m (player's picks; items and the totals are my picks). At most 6
  unpinned icons, 2 per kind. Pinned objectives always show.
- **Look:** a flame for bonfires, a red horned skull for bosses, a misty doorway for fog gates, a blue
  figure for NPCs, a coin for merchants, a glowing dot for items, a green doorway for entrances.
  - Seen and liked: icons grow (0.7×–2×) and brighten (35–100 %) as you approach (range edge → 10 m);
    nearer ones are drawn on top. Picked over "offset by height", "push apart" and "nearest only" to
    stop icons overlapping when one is far above or below.
  - Seen, too crowded: 400 m (build 1b) and 5 per kind (build 3).
  - Pinned markers: gold with a ring, always bright, clamped to the bar's end with a pointer when behind
    you. An up/down arrow shows when |dy| > 3 m; the focused marker shows name, distance and above/below.
    Bar 36 px tall, icons 9 px base with a dark outline. Test info under the bar is off by default.
- **Hiding:** the compass hides at the title screen, in menus (MenuMan + 0x50) and during loads. Seen,
  including the late-loading-screen fix.
- **Pin list:** Back on the controller (hidden from the game) or F7. D-pad left/right switch pages (LB/RB
  dropped: player). A pins and unpins; Y (H on the keyboard) shows or hides the page's kind. Holding the
  D-pad scrolls; entries are sorted nearest first. "Quest Objectives" is the first page, still empty.
  The whole pad is hidden from the game while the list is open, and buttons held when it closes stay
  hidden until released: before that, the B that closed the list also rolled (build 2a).
- **Objectives list:** top right (player's pick), name, distance, up/down.
- **Install:** copy `FirekeeperCompass.addon64` into the game folder, outside Vortex (like the DLSS
  add-ons); re-add it after a Steam verify. Build: `cd compass; xmake config -y -p windows -a x64 -m
  release; xmake build -y`. Log: `<game>\FirekeeperCompass.log` (previous run `.prev.log`).
- **ReShade headers:** tag v6.9.0, RESHADE_API_VERSION 21; its `deps/imgui` submodule is ocornut/imgui
  at 144727fa (IMGUI_VERSION 1.93.1).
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
- **Game navmesh vs our collision floors (measured 2026-12-19, for the route).** The navmesh covers
  every player position in the 6d logs (39 of 39 status lines), all 46 bonfires, 404 of 420 items, 71 of
  74 bosses, 33 of 34 merchants, 33 of 36 NPCs (within 2 m), but only 28 of 50 area entrances (map seams
  and fog walls lie outside it). It covers 13-50 % of our 1 m floor cells per map: the rest is roofs,
  ledges and walls' tops nobody walks on. So the navmesh is the cleaner walking surface, already split
  into triangles with neighbours (~100,000 in all, against ~660,000 floor cells), plus the game's own
  gate graph. Maps link only through our area entrances. The game's live navmesh objects are in memory
  too (6d probe: NvmMan at exe+1C7E368, WorldNvmManImpl at exe+1C81FD0, 108 NvmResCap in m10_01), but the
  files hold everything, so the route doesn't read memory.
- **The route graph (build 7, measured offline 2026-12-19).** Navmesh room i = the map's i-th MSB navmesh
  part (102 rooms = 102 parts in m10_01; boxes match); 6 navmesh files in m10_01 have no part (unused).
  Links: neighbours inside a navmesh; seams (open edges of two navmeshes, any maps, whose ends lie within
  0.6 m); the MCG gates (a node's triangles in each room it joins, through the node's position; gates over
  40 m dropped, one of 297 m in Oolacile). Result: 80,771 triangles, 221,332 links, one piece holding
  every Lordran map; apart: the Asylum (reached by the crow) and a few scraps. Seams found between 17 map
  pairs, all among the pairs the game loads together. A* over triangles (cost = path through portal
  middles), then string pulling (the simple funnel) in xz, cut wherever the path climbed or dropped 5 m
  and at gates (stacked floors overlap in xz: without the cut the line went straight through Blighttown's
  levels; a first version also mislaid the portals by one and sent every route up to a gate at 209 m).
  Speed in the add-on (C++ harness): Firelink -> Lost Izalith 1789 m, 46,654 triangles searched, 2.8 ms
  in all, at most 0.4 ms per frame (6000 steps a frame).
- **Objectives off the navmesh (measured 2026-12-19 after the 7c test).** With no navmesh within 10 m at
  their own height: 20 of 50 area entrances (collision-only crossings, e.g. "Darkroot Garden / Undead
  Parish" under the Parish courtyards), 5 of 420 items, 4 bosses (Four Kings, Taurus Demon, Moonlight
  Butterfly, Manus at 10 m), Nito, Kaathe, the Four Kings bonfire. 7c picked the nearest triangle within
  30 m in 3D as the goal, which was the player's floor 20 m above; from 7d the goal must be on the
  objective's level (4 m up/down, 10 m across) or there is no line.

- **NPCs that aren't there (measured 2026-12-19, build 7d dumps).** The game keeps absent NPCs loaded and
  standing exactly at their spots (Frampt at the shrine and at the Lordvessel, Siegmeyer, Patches...), so a
  character at the spot proves nothing. EnemyIns +0x26C (int) was -1 for the 4 present at Firelink and 1
  for all absent ones and for NPCs in other maps; see TODO "Build 7d test" for what's still open.

## Character panel

The player asked for "character name, equip load, active status effects, area name if it is easy". It
shows only while the pin list is open, to its left (player).

| Line | How | Status |
|---|---|---|
| Name | PlayerGameData + 0xA8 | Measured |
| Area | Nearest floor in the area map, at the player's height. Offline spot checks: right (a Firelink-area bonfire point → Undead Parish, the Bell Gargoyle roof → Undead Parish, Ornstein & Smough → Anor Londo) | Measured |
| Equip load | Sum of the equipped weights / (40 + Endurance at PlayerGameData + 0x50) × rings, marked `*`. Armour ids not in the table fall back to id − id % 100 (upgrades). Build 4a found no armour (upgraded ids); build 4c's sum (35.9) missed both weapons (id clash with armour), fixed in 4d by keying on kind + id (44.9) | Measured (build 4d); the test character is at ~71 %, heavy |
| Effects | Effect-node walk (see Game memory). Hidden effect 40 "No resonance - Always applied to player" switches on and off about every second (6b log); since 6c the log notes only changes to the shown effects. Build 6: one bullet per effect players know (an icon, or a ring gives it), "Name – what it does" (from `-effects.tsv`), wrapped under the name when too long; the panel grows down to fit them all (user, 2026-12-19). Worn rings are in the list (log: 2240 Ring of the Evil Eye, 2290 Blue Tearstone Ring) | Measured (build 4d); bullets not yet seen |
| Position | Dropped (player: only useful to the code) | — |

## Look and style (build 6)

- **Choice (user, 2026-12-19):** the mockup's option C (Optimus Princeps headings + EB Garamond), then
  option B fonts instead: "lets use option B for fonts (Cinzel and EB Garamod) since we're bundlign it with
  our addons". So: Cinzel Regular for panel titles, N/E/S/W and the area name; EB Garamond Regular for all
  other text. Both SIL OFL 1.1, so they may ship in the public repo and inside the add-on.
- **Font files:** static TTFs from the fonts' own repos (the Google Fonts copies are variable fonts, and GDI's
  handling of a private variable font wasn't worth the risk): `compass/fonts/Cinzel-Regular.ttf`
  (github.com/NDISCOVER/Cinzel) and `EBGaramond-Regular.ttf` (github.com/octaviopardo/EBGaramond12), each
  with its OFL.txt. Family names in the name table: "Cinzel", "EB Garamond". Embedded as RCDATA 101/102
  (`compass/src/fonts.rc`): one file to install; the add-on grew to 1.24 MB. The release ships
  `FirekeeperCompass-fonts-OFL.txt` (both licences) next to it.
- **ReShade 6.9 can't take an add-on's fonts:** its ImGui (1.92.x, `IMGUI_VERSION_NUM` 19310, dynamic fonts)
  is shared through `imgui_function_table`, which has no ImFontAtlas calls (no AddFont*). Measured from
  the headers. The other routes: ReShade's own font setting (changes ReShade's menus too, one font), or
  compiling our own copy of ImGui's font code against ReShade's atlas (version-locked, two CRT heaps).
- **Chosen route:** `fonts.cpp` loads the embedded fonts with AddFontMemResourceEx (private to the process),
  draws each glyph with GDI (GetGlyphOutline, GGO_GRAY8_BITMAP, 65 levels) at the sizes the compass uses
  (body 12/14.5/17/20/24 px, headings 13/16/19.5/24 px at 1080p, × screen height / 1080; EB Garamond × 1.12
  as its letters are small for their size), packs them into one RGBA texture (white, coverage in alpha;
  2048 wide) with GDI's kerning pairs, made on a worker thread and uploaded through ReShade's device
  (create_resource + create_resource_view); text is drawn as AddImage quads with the view's handle as the
  ImTextureID. A request uses the smallest baked size at least as big (slight scale down). Until the
  texture exists, or if anything fails, text uses ReShade's font, and the log says which fonts loaded.
  ReShade draws our texture in the HUD's draw list: seen in game (build 6, "looks good"; log: atlas
  2048x752 at 4K, both fonts loaded). GDI's GetKerningPairs found 0 pairs in both fonts (measured): they
  keep kerning in OpenType GPOS, which GDI doesn't read, so text is drawn without kerning. The atlas is
  built twice at start (4.0 s and 5.6 s in both test logs): the first is released when ReShade destroys its
  first effect runtime (assumed: the swap chain is made again once at start); harmless, ~1.5 s on a worker
  thread.
- **Look (from the mockup):** text #e9dfc8, headings #d8c79a, lines #8a7444, pinned gold #c9a85a, panels
  rgba(6,5,4,.88 → .78) with square corners, a soft dark halo and 1 px gold lines top and bottom, a faint rule
  under titles; the compass bar near-black fading at both ends with a gold hairline that fades too; the
  minimap rim 2 px gold, a dark 3 px gap, 1 px gold. Icons drawn as shapes from the mockup's SVGs (24 units,
  sz ≈ 8 units): coiled sword in a flame (replaced by the old flame in 6b), bone skull, arch with haze, hooded figure, coin pouch, glowing
  dot, archway outline; quest objectives a gold ring. No game art.
- **Objectives position:** top right, its top edge level with the compass bar's top (44 px at 1080p; 6d, user: it felt "just floating" at 120 px).
- **Names on the compass:** without a closing "(...)" (6d, user); the Atlas and Objectives keep the full name.
- **Layout:** the character panel was already left of the pin list with level tops (build 5b), as the
  user asked; build 6 keeps it. After build 6 the user asked for the Objectives and character text to be as
  big as the middle list's rows: 19 px at 1080p everywhere (6b).
- **Names (user, 2026-12-19):** top right = **Objectives** (what you pinned, always on screen); the middle
  list opened with Back = **Atlas** (every known place by kind, to pin from); left of it = the **character
  window**. Older docs say "pin list" for the Atlas.
- **Bonfire icon:** the old flame (orange teardrop, pale core) is back; the user found the coiled-sword
  icon worse (6b).

## Merging

- **Params:** a three-way merge against vanilla, field by field; the later mod in the list wins. A row
  added by several mods is merged field by field against the first one that added it (Easy Mode and a
  personal merge both add 125000: that was a false whole-row conflict before).
- **Events:** per event. Events several mods edit (and events 0/50) are merged line by line (difflib
  hunks); two inserts at the same spot are both kept. Events need `__eq__`: identical events showed up as
  conflicts before it was added.
- **A mod's optional file** that flips one setting (No Human Check on Better Bonfire's page) is a variant
  of the main file, not a conflict. Earlier wordings ("conflict", then "two versions of the same mod")
  were wrong and objected to; the merge screen now says "one is probably a variant of the other's file
  (for example a mod's optional file that flips a setting)".
- **Start-up lines:** a merge can leave an event that nothing starts (Better Bonfire's event 0 drops
  Easy Mode's 51321000); Firekeeper warns and offers a one-click fix.

## Mods: what's in them

Measured from the files unless marked.

- **Better Bonfire Menu** (Nexus 313): `script/talk` for all areas (the bonfire menus), 16 MSBs in
  `map/MapStudio`, 4 map emevd (m10_02, m14_00, m15_01, m18_00), `msg/*/menu.msgbnd`, and a common.emevd
  with events 9900–9999. Its event 0 drops Easy Mode's 51321000 line and two "Initialize Event 260" lines.
- **No Human Check** is not a standalone mod: it's "Optional File 01" on Better Bonfire's own Nexus page
  (both carry Nexus id 313) and ships only common.emevd, a full copy of Better Bonfire's with one line
  changed (flag 9909 on). The features live in Better Bonfire's menu scripts, which read 9909 and 9908.
- **Easy Mode** (95): SpEffect 125000 with damage cut 0.05 (take 5 %), an AI tweak (AIStandardInfoBank
  8090) and event 51321000 started from event 0 (which applies 125000). Its shipped `.bak` files are
  vanilla (GameParam 2018-07-11 patched, common.emevd 2020-12-10). A personal merge re-adds the effect
  with an event 3333 = SetSpEffect(10000, 125000) started from event 0: same effect as 51321000.
- **SpEffect 125000 fields** confirmed with Paramdex: physics/magic/fire/thunder AttackRate (damage
  dealt), `maxHpRate`, `fallDamageRate`, `soulRate` (souls from kills).
- **BKH_100_Drop_Rate** also ships Easy Mode's GameParam changes and its 51321000 event; its real drop
  changes are in 16 map .emevd files plus DrawParams.
- **Fist Power Max AR 340** and **Covenant Items Offline** each ship a whole GameParam, so they only work
  if they win in Vortex. Firekeeper merged both with BKH and a personal merge (Easy Mode + All Weapons
  Buffable + own edits): 0 conflicts.
- **Kalameet Hitbox Fix v2** ships `chr/c4510.anibnd.dcx` (identical md5 in a personal merge).
- **Display Soul Values** ships only `msg/*/item.msgbnd` (13 languages) plus a readme/URL.
- **DSR 4K Ultimate Edition** (Nexus 543): Part 1 (91 files), Part 2 (1423), Patch 1 (704). All three
  archives have a top folder ("DSR 4KUE Part 1/", "DSR 4KUE Part 2/", "Patch 1/"), so Vortex deploys them
  inactive into subfolders until flattened (see Traps). Part 2 and Patch 1 share 684 files: Patch 1 must
  win. Patch 1's `item.msgbnd` is byte-identical to Display Soul Values' in all 13 languages, so DSV is
  redundant with it. Patch 1 ships a newer `sfx/FRPG_SfxBnd_CommonEffects.ffxbnd.dcx`; with it live, no
  endless loading screens were seen in game. Patch 1 also ships `map/m14_0003.tpfbdt` at the map ROOT
  (the game reads `map/m14/`) without a `.tpfbhd`; Part 1's m14 pair is the one used. Left alone: Patch's
  bdt differs in size (526.8 vs 533.7 MB), so pairing it with Part 1's `.tpfbhd` would likely break the
  textures (assumed, not tested). Part 2's `chr/c0000.anibnd.dcx` (player animations) is byte-identical to
  the one in a personal merge (md5 691492b7…), see below. Part 2's archive also carries junk ("- Copy",
  .bak, .tpupbak, .old files). Seen in game: "looks ok, not much different".
- **DS-R MTD Update** (Nexus 90) and 4K UE Part 2 both ship `mtd/Mtd.mtdbnd` + `MtdPatch.mtdbnd`: a real
  conflict, compared below. MTD Update's `MtdPatch.mtdbnd.dcx` and "Mtd.mtdbnd - Copy.dcx" lack the zlib
  end checksum (the data decodes fully, 31304 bytes).

### Player animations (`chr/c0000.anibnd.dcx`) compared with Steam's original

The modded file (2021-08-13, md5 691492b7…, = 4K UE Part 2's) against Steam's original (md5 64fefa58…).
It was re-saved by a TAE tool, so layout and parameter padding differ everywhere; the content differs in
116 animations of 16 TAEs. Measured; what the animations are is assumed:
- **Rolls,** in every stance TAE (a00, a02, a03, a10, a12–a16): x_550–553 = a copy of x_500–503 and
  x_560–563 = a copy of x_550–553, i.e. the mid roll uses the fast roll and the fat roll the mid roll
  (fast/mid/fat read from the copy pattern and Nexus pages, e.g. DSR mods 193/938).
- **a00 6800–6830** (15 long animations, likely gestures): cancel windows (JumpTable events) start at
  frame 0–1 instead of ~165 = a gesture cancel (fits Gesture Cancel Remastered; a guess).
- **a00 680–733** (backstep/evade range, assumed): timings and events reworked (fits a Better
  Backsteps-style edit, but differs from Better Backsteps' No-GCR files; those weren't at hand to compare).
- **x_5100** in a20, a27, a28, a42, a48, a71, a91: one event (type 1, behaviour 450) ends 1 frame later.
- **a16_1500** = a copy of a00_1500.
TAE event type names (JumpTable ids, types 24/300/…) are unnamed, so "gestures"/"backsteps" stay
assumptions. The comparison scripts were throwaway (not in the repo).

### Materials (`mtd/Mtd.mtdbnd`): MTD Update vs 4K UE Part 2

Against MTD Update's `.bak` (assumed vanilla), 580 entries: MTD Update changes 386, 4K UE changes 208,
184 both, 24 only 4K UE. Read as byte words near the parameter names (meanings assumed from the names):
MTD Update mainly sets g_ShadowPowMul (0.8 → 1.0 on 220 materials, → 0.5 on 36), ~10 values per changed
material; 4K UE changes ~36 values per material (diffuse/specular colour and power, specular power, blend
mode, env slot, scroll) and never ShadowPowMul; neither swaps shaders. Of the 184 both change: 4
identical, 158 merge cleanly (different values), 25 clash on 119 values, 1 has a different layout. A
word-level three-way merge (4K UE as base + MTD Update's non-clashing changes) is feasible as a one-off
script; Firekeeper has no MTD support yet.

## Graphics add-ons (DLSS 5)

- DSR has no DLSS of its own, so the route is DLSS5-Feeder plus Krish's RenoDX DLSS 5 add-on.
  ShortFuse's renodx-dlss only hooks a game's own DLSS: wrong for DSR.
- The installer (RHI) adds to the game folder, outside Vortex: dxgi.dll (ReShade add-on build),
  dlss5-feed.addon64 + .cfg, renodx-dlss5.addon64, renodx-dlss5sliders.addon64, nvngx_dlss.dll,
  nvngx_dlssnr.dll, 0-byte `*.original` placeholders, `reshade-shaders\Shaders\DLSS5Feeder\`, a
  ReShade.ini backup. Logs: ReShade.log, dlss5-feed.log, RenoDX-DLSS5-crash.log (a normal session log,
  not a crash). Re-add them after a Steam verify.
- Its ReShade.ini ships with `DisabledAddons=Generic Depth,Effect Runtime Sync`, so ReShade's Generic
  Depth options don't show and the feeder's depth probe stays flat (min = max = 0): DLSS gets no depth
  until Generic Depth is ticked in the Add-ons tab, the game restarted and a buffer picked. Measured.

## Firekeeper: decisions and why

- **Name and scope** (owner's picks): Firekeeper ("Bonfire Utility or something better, you can
  decide"). Param editing, param merging and event (EMEVD) merging ("some mods edit that"). No map
  editor; event editing stays view-only (DarkScript3 for hand edits).
- **Other games:** "just plan for it", little effort: game profiles in `firekeeper/games.py` (DS2S, DS3,
  ER stubs with notes on what each needs: DS3/ER use BND4, an AES-encrypted regulation.bin, KRAK/ZSTD
  DCX and 64-bit PARAM/EMEVD; DS2 an encrypted BND4).
- **Local first, with a UI** (owner): stdlib Python backend, HTML UI.
- **Window:** a PyInstaller .exe with a pywebview (WebView2) window, better for big tables and diffs
  than Tkinter (which the owner's Chosti Disk Cleanup uses); Edge app mode stays only as a fallback in
  `desktop.py` when pywebview is missing.
- **Install like Chosti Disk Cleanup** (owner asked for uninstall from Windows' Installed apps): per-user
  install, Start menu shortcut, HKCU Uninstall entry; uninstall asks separately before deleting the data
  folder (default keep: it holds the backups).
- **Third-party data** (Paramdex, DarkScript3's EMEDF) is imported once into `data/` (git-ignored),
  never committed or bundled: DarkScript3's LICENSES.txt says "All Rights Reserved"; Paramdex's licence
  is unverified. No code copied from other projects.
- **Licence:** none for now ("MIT maybe later"). Public repo; releases carry the app and the installer.
- **Ideas not built:** see RESEARCH (ESD viewer, MTD view/merge, save editor, item names in rows).

## Firekeeper tests (2026-12-16)

All run on real game and mod files.

| What | Result |
|---|---|
| BND3 round trip | Byte-identical for every file tried; DCX recompresses fine |
| Param rebuild | Same content for every param; untouched params written as they were |
| Paramdex definitions vs row sizes | All match (LevelSyncParam needs the 220-byte hint) |
| Field decode → encode | Identical (200 SpEffect rows by hand; 300 rows × 3 params in tests) |
| EMEVD round trip | 20 files byte-identical; 14 DarkScript3-written files: same content, different end padding |
| Re-merging Easy Mode + All Weapons Buffable + a personal merge | Reproduces the hand-made merge exactly |
| Merging a personal merge + BKH + Covenant Items + Fist Power | 0 conflicts |
| Event rebuild from Easy Mode + Better Bonfire + No Human Check (scratch output) | Warns that 51321000 never starts, with a one-click fix. Against the hand-made merge: 51321000 instead of 3333 (same effect) and flag 9908 off (set by hand there; tick that merge last to keep it) |
| UI in a browser | Editor, event viewer, merge (params and events), settings work |
| pywebview window from source, Firekeeper.exe, Firekeeper-Setup.exe | Window opens; the exe's status API answers; the setup updated an install and its Uninstall entry is right |
| GitHub Actions | Passes (the tests skip there: no game files) |

`python -m unittest -v`: 12 tests; they use real files found via the settings or autodetection and skip
when those are absent.

## Build and release

- `.github/workflows/build.yml` (windows-latest; Python 3.15, pywebview 6.2.1, PyInstaller 6.22.3
  pinned): a push to main refreshes the rolling `test-build` pre-release; a `v*` tag makes a versioned
  release (the tag must equal `__version__`), notes from CHANGELOG.md via `packaging/release_notes.py`.
  Pushes of `**.md` only don't build. Since 18271a5 it also builds `FirekeeperCompass.addon64` with
  xmake and attaches it to test-build and v* releases.
- Releases carry Firekeeper.exe + Firekeeper-Setup.exe (v0.1.0's were uploaded by hand).
- `python packaging/build.py` → `dist/Firekeeper.exe` (~14 MB) + `dist/Firekeeper-Setup.exe` (carries
  the app, ~23 MB). The icon is drawn by `packaging/make_icon.py` (generated files git-ignored).
- Each significant milestone raises the minor version. CHANGELOG has "0.2.0 (in progress)" for the
  compass, not tagged.

## Traps

- **windows.h macros:** windows.h defines `far` and `near` as macros, so don't use them as variable names
  (hit three times: C2513; the last in build 6b, a variable named `near`).
- **ReShade's ImGui table is partial:** inline ImGui helpers that call functions missing from
  `imgui_function_table` fail at link time (LNK2019), e.g. `ImDrawList::AddPolyline` (→ `_AddPolyline`), which
  PathStroke also needs. Draw strokes as AddLine segments; AddLine, AddConvexPolyFilled, AddCircle(Filled),
  AddImage are there. Fonts can't be added to the atlas (see "Look and style").
- **ReShade overlay:** the `reshade_overlay` event fires every frame once an add-on registers it; the
  "OSD" overlay title only shows with ReShade's FPS/clock window.
- **Testing the compass:** play offline (advised).
- **ReShade gamepad navigation:** it blocks mouse and keyboard from the game, but not XInput.
- **Where Vortex keeps the mods:** its mod staging folder can be on any drive, so don't assume `%APPDATA%\Vortex\<game>\mods`. `vortex.deployment.json` in the game folder names it (`stagingPath`). After the folder was moved on 2026-12-29, Firekeeper found 0 mods; since 2026-12-31 it reads that file first, then the usual place, and looks again when a saved folder is gone (measured: all 7 mods found; `load_settings` and `autodetect` in `firekeeper/workspace.py`).
- **Vortex top folders:** mod archives with a top folder make Vortex deploy into a game subfolder, where
  the files are silently inactive. Move the files up one level and deploy again.
  After every install, check the game folder for mod-named subfolders with links (old links dangle until
  the next Deploy).
- **Worktrees lack `data/`:** Paramdex is git-ignored, so `python -m firekeeper.compass` run from a git
  worktree writes markers without items and fails on the effects file (seen 2026-12-19: 288 markers instead
  of 708). Link the main checkout's `data` into the worktree first (a junction), then rerun.
- **Steam "Verify integrity":** it silently replaces every non-original file in the game folder. Never run
  it with Vortex links deployed (Steam could write through them into the mods). Before one, list EVERY
  non-original file (compare dates with the Steam install date), not just `*.bak`/`.vortex_backup`/
  ReShade: a check that only looked at those missed a manual texture/model mod, which was lost.
- **Vortex "External Changes"** box: after a Steam verify choose Revert (keeps the mod's files; "Use
  newer file" / "Save" would copy vanilla into the mod). After editing a staged file through its link,
  any choice keeps the edit (same file).
- **Vortex keeps overwritten originals** as `<file>.vortex_backup`; Purge puts them back.
- **DarkScript3 recompiles** change events without changing their logic (seen on events 350/745/8090/
  8200/8300): compare logic, not bytes.
- **GitHub workflow:** a force-push with no file changes doesn't start the workflow (paths filter): run
  `gh workflow run build.yml --ref main` to refresh test-build.
- **Sandboxed sessions:** `git clone` of github.com fails from the desktop app's sandbox; `curl` from
  codeload.github.com works (unsandboxed).
