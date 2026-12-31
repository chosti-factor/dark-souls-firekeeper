# TODO: Firekeeper Compass

Findings (formats, memory, marker sources, design reasons) are in [FINDINGS.md](FINDINGS.md), open questions in [RESEARCH.md](RESEARCH.md); this file holds the tests.

The compass is a ReShade add-on (`compass/`) that draws a compass bar with markers, a pin list
and an objectives list. Firekeeper writes the marker list from the game's files
(`python -m firekeeper.compass "<game folder>"` → `FirekeeperCompass-markers.tsv`).
The add-on logs to `FirekeeperCompass.log` in the game folder (previous run: `.prev.log`).

## What the user asked for (word for word)

- "i'm just tired of getting lost while trying to get to an objective/follow a walkthrough. let's start
  with 1b, with a compass bar. i like this one from skyrim which also shows ot only the directionn of
  the objective, but also whether the objective is higher or lower" (Skyrim SE mod 189628, Compass
  Navigation Overhaul: look only, no code).
- Markers: "entrances to sub-areas within areas like blighttown upper,etc. these could come from
  walkthroughs or game map files", bonfires, bosses / fog gates, NPCs and merchants, items, "and those
  should be toggable".
- "could we also come up with a list of objectives, based on the IGN, polygon, or other walkthrough?
  That way, the could be used as "quests" to be completed. It's be nice if the overlay showed them."
  Wording: generic walkthrough wording may stay ("go to the gate"); terms the author coined must be
  reworded.
- Name and place (user): "let's rename the walkthrough objectives as "Quest Objectives" and make sure it's
  the first screen in the objectives window when opened for the first time."
- Overlapping icons (user, side chat, passed on by another session): "it bother me a bit that icons can be
  too close together in the compass, even when they're far away in 3d space. for example, if i'm near a
  bonfire and another is near me horizontally but far away vertically, it's far away from me in the game,
  but the icons are overlapping each other." Of offset by height / push apart / fade by distance / nearest
  only, chosen: "fade by distance and pass it for the next build". Done in build 3: by 3D distance,
  markers go from 2x size and full brightness within 10 m to 0.7x and 35 % at the range's edge; pinned
  ones stay bright; nearer markers are drawn on top.
- Stats on the HUD (user, 2026-12-18): "any way to see the x/y in the hud when our compass objectives are up?
  Like some basic character stats that are not easy to find (you need to go through several button presses
  to find). Might be a nice addition." Proposed coordinates, load, stats; the
  user's pick: "character name, equip load, active status effects, area name if it is easy to
  find/extrapolate from what we have)". Test build 4a: character panel under the objectives list.
  After 4a (user): "don't need position x y z displayed, as it doesn't really give me important info. it's
  onhly important to the code. but leave it alone for now. testing first." -> drop the Position line after
  the 4a test. Done in 4c.
- After 4a/4b (user, 2026-12-18): "1) way too many icons in the compass, 2) many of the people icons seem to
  be duplicates and many seem to lead to where no npcs, so they may be placeholders for npcs that will
  appear in the future or have appeared and left 3) i should have been more clear: i want the additional
  hud info to only appear when i open the objectives with the back key. it can sit on top of it or
  wherever you like it best. 4) the icons getting bigger and fading away work." And: "instead of reshade,
  could the category selection be done from the objectives menu (like press A to disable this catgory or
  press A again to re-enable)". Build 4c: at most 6 unpinned icons in all and 2 per kind, items only
  within 40 m; NPC icons only where a loaded character stands within 5 m; character panel only with the
  pin list open, left of it, without the position line; Y (H on the keyboard) shows/hides the page's kind
  (A stays pin/unpin).
- After 4c (user, 2026-12-19): "icon count much better, person icons still show some missing npcs. i think we
  should have a separate tag for merchant nps/blaksmiths. i'll also take names on the next run of the
  missing npcs so youhave something to work with. the objection selection window doesn't need the rb and
  lb to navigate pages, it already has the dpad left/right to navigate and it feels good. also, how that
  you know havok collision, how much work would it be to draw a minipap to the obejctive? here are some
  skyrim mods to take inspiration/code from: https://www.nexusmods.com/skyrimspecialedition/mods/200047,
  https://github.com/Neutral9/DetailedMiniMap, https://www.nexusmods.com/skyrimspecialedition/mods/194402".
  (Reusing code needs the user's OK, given here, AND a licence that allows it in this public repo: not
  checked yet; the check was stopped.) Build 4e: kind "merchant" (Merchants and blacksmiths, coin icon)
  = NPCs matching a ShopLineupParam owner; LB/RB no longer switch pages. Waiting: names of NPC icons where
  nobody stands. Minimap: estimate given after the 2026-12-19 doc sweep; go given, built as 5a/5b (see below).
  And (user): "also, change the distance to 100m vs 120m, and for bosses, 50m". Done in 4e: marker range
  100 m, bosses and fog gates (same kind) 50 m; new settings keys MarkerRange/BossRange (the old saved
  Range=120 is ignored).
- Minimap go-ahead (user, 2026-12-19): after the 5a plan, asked "are you using inspo or code from the mods i
  suggested?" (answer: neither yet, I hadn't opened them), then "ye" (read them first), then "check the source
  for wayfarers first, it's in my downloads", then "build". After the 5a test: "look at logs. i also took two
  clips ... the first clip shows an npc which appears in game, which may help you narrow down those who don't.
  it also shows the objective menu opened by the back key. it will show some misalignment between the
  character and objective windows, also show that the text with the key instructions at the bottom doesn't fit
  the window. the second clip is to show that both entrance icons appear in the compass when approaching an
  entrance/exit and only one is necessary. both clips show the map, which looks nice." Then "Yes, build 5b".
- Style (user, 2026-12-19, word for word): "also, let's talk style. i think the color palette you're using is
  not bad, it sorta fits the Dark Souls style, but the font and some icons don't really fit. Any font/icon
  suggestions that could fit better in the compass, menus, and map we're adding? As simple/clean as we can
  while still fitting with the Dark Souls aesthetic?" Then: "or does this fit better in the main chat?"
  (agreed: yes, decide it there after 5b is merged; suggestions in RESEARCH "Look and style").
- Pin list scrolling (user): "it would be nice if i hold dpad up down in the objectives menu, that the
  selection would move instead of me having to press the button several times."
- After test 1b: "there were too many bonfire icons to be able to read clearly ... i'd prefer only
  bonfires within a reasonable distance appear on the compass (or if it's selected as a quest
  objective) the others can be greyed out or invisible. also, the icons need to be larger, and the
  icons should get even larger as you approach them."
- After test 2a (word for word): "most things worked, didnt get to test 5 and 6 yet. a few things: 1) i want
  the compass to appear only when in-game and not paused. 2) There is a new bug where the compass doesn't
  change direction with the right stick, it uses the left stick now and it doesnt work well, 3) navigating
  the objectives is great, only problem is button B when exiting also triggers the in-game response which
  is a dodge."
- Pin list: "just the back button. i don't need gestures. if that's not possible L3+R3 works".
  Objectives list: top right. Bonfire icon: flame only.
- Style, after the mockup (2026-12-19, word for word): "yes to all suggestions, but also feel free to use
  optimus princeps, all sources point to it free for personal and commercial use. if the author contacts us
  to change that, we could replace it. that being said, if the other fonts (or a mix of them) look better,
  let's go for it." Then: "Agree with you, option C. Also, character window needs to be on the left side of
  the obejctive selection window, and you list the rings in effects, but not what the effects are, like
  +50% carry weight, these effects should be bulleted and the window should grow to accommodate active
  effects."
- Style, after the plan for build 6 (2026-12-19, word for word): "lets use option B for fonts (Cinzel and EB
  Garamod) since we're bundlign it with our addons."
- After test 6 (2026-12-19, word for word): "look at logs, i tested build 6. looks good. would make the font size
  for the lists under quest/pinned objectives window and character the same size as the options in the
  middle window. let's come up with terminology for the windows, character window is easy to distinguish, but
  the other two are not. replace the new bonfire icon with the previous one, it was better. also, npcs availble
  seem to be backwards. took two clips that showed that two active npcs/merchants right in front of me were
  marked as "not here". see clips. ask me questions if needed." Names (question box): "Objectives + Atlas"
  (top right = Objectives, the middle list opened with Back = Atlas).
- After test 6c (2026-12-19, word for word): "look at logs, i tested build 6c. things look good, npcs appear now.
  need to move objective window so that it's top boundary is aligned with the compass' top boundary as well.
  right now it feels like it's just floating." Then: "also need to remove the parenthesis in the objectives that
  appear on the compass. maybe those could stay in the atlas and objective windows."
- Before the pathfinding chat (2026-12-19): "after this, i want to start the pathfinding on another chat.
  anything else we could add to 6d that's relevant?" Offered: 1 navmesh probe, 2 hide collected items and
  killed bosses, 3 the game's own equip load, 4 path steadiness across loads. User: "add 1l 3l and 4"
  (= 1, 3 and 4; 2 stays for later).
- 2026-12-19, after test build 7: "something to add is to unpin the objective when within 2m of the objective IN ALL 3 coordinates, x,y,z, not just a subset" (built as 7b).
- 2026-12-19, after test build 7c: "color looks good. unpinning should happen within 1m not 2m, some npcs that are not there still appear in the compass (e.g., frampt seigmeyer). didn't work on my way to a waypoint, see logs and clip."

## Test history

| Build | Result |
|---|---|
| 1 | Position found (FieldArea+0x110; matched the Firelink bonfire in the map file within 1 m). Camera picker unsure (fed by a wrong position source). |
| 1b | Camera confirmed (CameraMan+0x30 / ChrCam, forward = row 2; 205 of 220 running samples agree). Markers shown, but too many to read. |
| 1c | Fewer, larger markers (5 nearest within 120 m, grow to 2x within 10 m). Not tested on its own; folded into 2a. |
| 2a | Mostly worked: real names, pin list, pinning, objectives list. Steps 5 (pins kept after restart) and 6 (settings) not tried. Bugs: heading followed the left stick (log: the picker switched to ChrCam+0x140, which follows the character's facing); B that closed the list also rolled; compass showed in menus. |
| 2b | Log: camera stays on CameraMan+0x30 (10/10 and 8/10 running checks); menu flag learnt after 2 Start presses: MenuMan+0x50 (0 in game, 8 with the menu open; 5 of 5 presses); 3 warps seen (position unreadable for ~0.5 s, then 0,0,0 for a moment, then a new player object); pins kept after a restart (1 pinned at start). Settings not changed (no [FirekeeperCompass] in ReShade.ini). On-screen results not reported yet. |
| 2c | User: hidden at the title, in the Start menu and mostly during loads, "except partially during loading screens with the bonfire in the corner. it would appear prematurely"; B no longer rolls ("its fine"). |
| 2d | After a load the compass waits until you move or turn the camera (or 60 s); loading-flag candidates logged. Also: holding D-pad up/down (or arrow keys) in the pin list scrolls (user: "it would be nice if i hold dpad up down in the objectives menu, that the selection would move"). Played 2026-12-19 (log 16:00 + clip 15:58:50): see "Build 7d test" below. |
| 3 | All marker kinds: 46 bonfires, 28 bosses, 46 fog gates, 70 NPCs and merchants, 420 item pickups, 40 area entrances (approximate; option A: objects too, 80 m, Kiln/Firelink Altar only with each other). Own icon per kind; "most markers shown" counts per kind. Played 2026-12-19 (log 16:00 + clip 15:58:50): see "Build 7d test" below. |
| 4a | Character panel: name, area (from the collision map), position, equip load, active effects; the memory layout is searched for and logged. 98 area entrances from collision shapes. Tested: name found (PlayerGameData+0xA8); armour not found (upgraded armour ids are row + level); effects not found. |
| 4b | Armour found with upgrade levels; maximum load = (40 + Endurance) x rings, marked "*"; deeper search for the effect list. Tested by the user (observations 1-4 above). |
| 4c | Fewer icons (6 in all, 2 per kind, items within 40 m); NPC icons only where a loaded character stands (layout learnt on the player); character panel only with the pin list open; Y shows/hides a kind from the pin list. Log: character positions and the effect list found; weapons missing from the load sum (id clash); effects flickered. No visual verdict yet. |
| 4d | Load sum includes weapons (ids keyed by kind); effect list walked from its own node (no flicker). Played 2026-12-19 (log 16:00 + clip 15:58:50): see "Build 7d test" below. |
| 4e | Merchants and blacksmiths as their own kind (coin icon, own page and switch); pages only with D-pad left/right. 4c seen: icon count "much better"; some person icons still where nobody is. |
| 6d | Objectives panel top level with the compass bar's top; names on the compass without their "(...)" (Atlas and Objectives keep them); the scan collects PlayerIns (human NPCs, not the player) from the start and reads 0x2000 bytes at depth 1 (Andre). Probes (logged only): the game's navmesh classes and live objects; the game's equip-load figure searched from MenuMan when a menu opens; whether the characters' position path is the same choice as last time. Played 2026-12-19 (log 16:00 + clip 15:58:50): see "Build 7d test" below. |
| 7 | Route to the first pinned objective over the game's navmeshes (FirekeeperCompass-route.bin): a gold line on the minimap and a gold chevron under the compass bar pointing 10 m ahead along it; new search when the pin changes, when you stray 4 m, and every 5 s. Setting "Show the route...". The 6d probes stay in. Played 2026-12-19 (log only, no words yet): routes to 5 pins around the Parish (Siegmeyer, Andre, the Darkroot Garden and Basin entrances, Sen's gate), 33 searches, none failed; you stayed 0-1 m off the line (once 3 m); each search done the next frame. No ladder, lift or long route tried yet. User: "everything looked good" (the line and chevron on screen). |
| 7b | Pins unpin themselves when you are within 2 m of them in x, y and z alike (every pin, not only the first). Log: "m left by path" is now what's left from where you stand; "no route" once unpinned. Played 2026-12-19 (log 16:00 + clip 15:58:50): see "Build 7d test" below. |
| 7c | Route line and chevron in a more saturated gold, #f0b228 (pins keep #c9a85a). User: "the line could be slightly more saturated to make it easier to follow"; value my pick. User: "color looks good". |
| 7d | Unpin within 1 m (x, y, z). Route goal only on the objective's own level (a floor within 4 m up/down, 10 m across), else no line. Probe: the loaded character at every NPC spot written to FirekeeperCompass-npcdump-1.txt and -2.txt (30 s apart). Played 2026-12-19 (log 16:00 + clip 15:58:50): see "Build 7d test" below. |
| 7e | NPC markers only where the character at the spot has EnemyIns +0x26C = -1; log lines `NPC here/not here ... +0x26C = n ..., you <d> m away` on every change; the 7d dump probe removed. Route: a `Route: stuck? ...` line once when the distance left hasn't dropped 5 m for 60 s while you walked 30 m. Not yet tested. |
| 6c | NPC presence: the character scan looks at up to 60000 objects (was 8000) and logs when it hits the cap; standing within 8 m of an NPC spot where nobody was found starts a deep search (3 pointer steps from WorldChrManImp, every player position path) that logs what stands there and adds its class and depth to the scan; a character off a floor with the chosen path tries the other paths; spots are only dimmed "(not here)" (and NPC icons filtered) once someone was seen at an NPC spot; effects logged only when the shown ones change. Tested 2026-12-19 (log): user "things look good, npcs appear now". The scan looked at ~21000 objects (no cap hit). Deep search for Andre: an EnemyIns at WorldChrManImp → +0x7B8 → +0x1DF8 (depth 1), exactly on his spot (the scan read only 0x800 bytes at depth 1). Deep search for Siegmeyer: a PlayerIns at WorldChrManImp → +0x10C8 → +0x70, exactly on his spot; with PlayerIns added the scan went 97 → 124 characters and Rhea, Lautrec, Oswald, Big Hat Logan and Siegmeyer read "here" (0.0 m: they stand on their spawn points); Andre "here" later (137 loaded). Frampt and Kaathe stayed empty (Firelink / Abyss, ~90 m away, correct). Position paths: 4 of the 13 still matched after moving; the chosen one moved from +0x7B8 → +0x130 to +0x18 → +0x28 → +0x10 (both 89 of 97 on a floor). |
| 6b | Objectives and character text as big as the Atlas rows (19 px at 1080p); middle window named "Atlas"; the old flame back as the bonfire icon; characters' position path chosen among all the player's paths by which one stands the most characters on a collision floor (6 read the wrong one: every NPC "not here"). Tested 2026-12-19 (log only, Undead Parish): 13 player paths found; the characters' path picked was PlayerIns → +0x7B8 → +0x130 (also the +0x18 → +0x28 paths), 88 of 96 characters on a floor (build 6's +0x30: 0 of 96). Still wrong for Andre: the player stood ~3 m from his spot (87.0, 5.4, 107.8) for 80+ s and no loaded character came within 10 m of it, so Andre is not among the 96 EnemyIns collected (or reads off-floor: 8 of 96 did). Nearest character at the bonfire level, 5.7 m: at the bonfire's own spot (the kindle "character"). Also: effect 40 "No resonance" flips on and off every second (log noise only, no icon). |
| 6 | Seen 2026-12-19 (log + 2 clips, Sen's gate and the Parish blacksmith): "looks good". Log: both fonts loaded, atlas 2048x752 made, 0 kerning pairs. Asked: bigger list text in Objectives and character window, names for the windows, the old bonfire icon back. Bug: Siegmeyer (3 m, standing there) and Andre (10 m) shown "(not here)"; no "NPC here" line all session, every spot's nearest character 100-220 m away. Style option B: Cinzel (headings, N/E/S/W, area name) and EB Garamond (other text) from our own glyph texture; new icons; square near-black panels with gold lines; compass bar and its gold line fade at the ends; minimap double gold rim; effects as bullets saying what they do (from SpEffectParam fields or the game's ring text), panel grows to fit. Not yet tested. |
| 5b | Fixes from the 5a clips: minimap 35 px higher and no seams; one entrance marker per crossing ("A / B"); character panel level with the pin list, sized to its text, Effects wrapped; key line on two lines; NPC spots nobody stands at dimmed "(not here)" and logged. Not yet tested. |
| 5a | Minimap (bottom right) from the collision floors. Tested 2026-12-19 (log + 2 clips, Undead Parish / Sen's Fortress gate). User: "both clips show the map, which looks nice". Log: 0.24-0.87 ms per frame, floor 0.0 m under you, map flips m10_01/m15_00 at Sen's gate (the seam, harmless). Clips: the area name under the map overlaps the souls counter's box; faint horizontal seams between the map's row quads. Also seen: the character panel's top isn't level with the pin list and its Effects line runs out of its box; the pin list's key line ("B: close") runs past the window; both entrance markers of one crossing show side by side (user: "only one is necessary"); Siegmeyer stands at Sen's gate (his marker 7 m) while his other spot (200 m) is empty. The log's start line still said "test build 4d" (label not raised since 4d). |

## Test build 7e: NPCs that are there, route stuck note (what to try, what the log should say)

Installed 2026-12-19.

| Try | Expected | Log |
|---|---|---|
| Firelink Shrine | NPC icons only for the Crestfallen Warrior, Petrus, Griggs and Lautrec (not Frampt, Siegmeyer, Patches...) | `NPC here: ... +0x26C = -1` / `NPC not here: ... +0x26C = 1` |
| Walk to Andre (Parish) or Solaire | His icon appears when he's there (settles whether 1 far away only means "not active") | his `NPC here/not here` lines with `you <d> m away` |
| Pin the Kiln entrance again and walk the line to the wall | — | `Route: stuck? ... next bends: ...` after a minute of walking about |

## Build 7d test (log 2026-12-19 16:00 + clip 15:58:50): verdicts

- Unpin at 1 m: worked (Crestfallen Warrior, dx 0.4, dy 0.5, dz 1.0).
- NPC dumps written (28 and 26 NPC spots matched, all at 0.00 m). **Measured: EnemyIns +0x26C is -1 for the
  4 NPCs at Firelink that are there (by the 7c words and the game's progress: Crestfallen Warrior,
  Petrus, Griggs, Lautrec) and 1 for every other one** (Frampt, Siegmeyer, Sieglinde, Big Hat Logan,
  Rhea, Nico, Vince, Patches, Ingward, the Undead Burg Griggs copy at the shrine, and every NPC in other
  maps, e.g. Andre and Solaire). Other fields split the same way (+0x864 a float -0.3 / 0.2 vs 0; +0xC40
  0x15F3C0 vs 0; +0xCF0 16.0 vs 0). Not settled: whether NPCs in other loaded maps (Andre at 1) are
  absent or just not active from this far; the next build logs +0x26C as you walk up to them.
- **Route to "Firelink Altar / Kiln of the First Flame" not followed:** ~2.5 minutes around Frampt's spot
  and the ruins east of it; the route stayed 126-158 m. Offline the route leaves Firelink through room 16
  at about (-29.7, -58.8, 116.5) into the Firelink Altar map (m18_00) and down to (11, -73, 121). The
  navmesh doesn't know doors or passages the game keeps shut until later. Clip at 0:16 (seen after the
  user asked "in the clip, did you see where the path kept going but a wall blocked it?"): the line runs
  north up the steps past the two big pots just north of (-39.6, -54.9, 82.4), next to Frampt's spot, and
  into a stone wall between two pillars. Assumed: the passage to the Firelink Altar the game opens later.
  User: "i guess temporarily block until we know more". Done: route.py BLOCKED_PARTS leaves out navmesh
  part n0018B2_0000 (m10_02, 12 triangles), the only link from the shrine to that way down. Offline from
  Frampt's steps after that: Kiln entrance 1613 m (some long way round, not checked), Undead Burg entrance
  196 m, Andre 366 m, Crestfallen Warrior 35 m. Route file rewritten in the game folder (80759 triangles).

## Test build 7d: goal on its own level, unpin at 1 m, absent-NPC dump (what to try, what the log should say)

Installed 2026-12-19. Offline (C++ harness): from the Parish courtyard (7.5, 17.4, 21.7) the entrance at
(28.9, -3.0, 22.6) now gives "no walkable floor ... no line"; the one by Andre (87.0, -5.5, 42.1) a
295 m route; the earlier long routes are unchanged.

| Try | Expected | Log |
|---|---|---|
| Load in at Firelink Shrine and stay ~40 s (just play) | — | `NPC dump 1: <n> of <m> NPC spots matched ...` and 30 s later `NPC dump 2: ...`; files FirekeeperCompass-npcdump-1.txt / -2.txt. Then tell me which NPCs are really at the shrine (from 7c: Frampt and Siegmeyer are not; the Crestfallen Warrior is) |
| Pin the "Darkroot Garden / Undead Parish" entrance under the Parish again | No line (the rim arrow still points); no circling | `Route: no walkable floor within 10 m of the objective at its height (...): no line` |
| Pin a bonfire or NPC and walk to it | Unpins only when within 1 m in x, y and z | `Reached <name> (dx, dy, dz all within 1): unpinning` |

## Build 7c test (log 2026-12-19 15:29 + clip 15:26:42): verdicts

- Colour: "color looks good".
- Unpinning worked each time (Sieglinde, the Crestfallen Warrior, Siegmeyer, Frampt, Sunlight Altar; dx/dz
  up to 2.0 m). User: make it 1 m.
- **Route failed to "Darkroot Garden / Undead Parish" (the entrance at 28.9, -3.0, 22.6):** about 3 minutes
  circling in the Parish courtyards 20-26 m above it (clip: the line ended near you). Measured offline: no
  navmesh lies within 47 m of that spot at its height (it's a collision-only crossing under the Parish).
  The add-on took the nearest triangle within 30 m in 3D as the goal, which was on YOUR floor 20 m up, so
  the line led nowhere. Same kind of spot: 20 of 50 entrances, 5 items, 4 bosses, 1 NPC, 1 merchant, 1
  bonfire have no navmesh within 10 m at their height (Four Kings, Taurus Demon, Moonlight Butterfly,
  Nito, Kaathe...). The other "Darkroot Garden / Undead Parish" (87.0, -5.5, 42.1) is on the navmesh.
- NPCs not there still show (Frampt, Siegmeyer): every NPC in the log is "here, nearest loaded character
  0.0 m", Frampt both at the shrine and at the Lordvessel. So the game keeps absent NPCs loaded at their
  spots; telling them apart needs a flag on the character (TODO "Next" 5).

## Test build 7b: pins unpin when reached (what to try, what the log should say)

Installed 2026-12-19. Everything from build 7 still applies (its table below).

| Try | Expected | Log |
|---|---|---|
| Walk up to a pinned bonfire, NPC or item | It leaves the Objectives list once you're within 2 m of its spot in all three directions; standing 2 m below or above it doesn't count | `Reached <name> (dx .., dy .., dz ..): unpinning`, `Unpinned <name>` |
| Pin something right where you stand (e.g. the bonfire you rest at) | It unpins again at once (user, 2026-12-19: "no, unpinning should not wait") | same lines |
| Walk along a route | — | `Minimap: ... route .. (<m> m left by path, ..)` falling as you go; `no route` after the pin is gone |

Firelink tests (suggested 2026-12-19 after "everything looked good"; offline routes from the Firelink
bonfire, so what the line should do is known):

| Pin | Offline route | Checks |
|---|---|---|
| Kingseeker Frampt / the Crestfallen Warrior / Siegmeyer | 41 m / 8 m / 4 m | Short routes inside the shrine; walk up to them: each unpins within 2 m (7b) |
| Rhea of Thorolund (Parish) or the "Firelink Shrine / Undead Parish" entrance | 181 m / 175 m, straight up from -44 to +21 m | The Firelink lift to the Parish (a gate link): the line should lead into the lift and go on at the top |
| Undead Merchant (Undead Burg) | 251 m | The aqueduct and the Burg: a long route with no lift |
| "Firelink Shrine / The Catacombs" entrance | 164 m | The path down past the graveyard |
| Ingward or the New Londo fog gate | 860 m and more (from 92-200 m straight): EXPECTED WRONG | Offline the route goes a long way round: no seam links Firelink (m10_02) and New Londo (m16_00) though the game loads them together. Tell me where the line goes; I'll look for the missing link |
| Capra Demon's fog gate (via the Burg) | 286 m, with a 6 m drop | A drop or ladder in the lower Burg |


## Test build 7: route to the first pinned objective (what to try, what the log should say)

Installed 2026-12-19 (add-on + FirekeeperCompass-route.bin written by `python -m firekeeper.compass`).
Offline (same search in Python and in a C++ test harness): Firelink -> Undead Burg 248 m, -> Blighttown
swamp 998 m, Bell Tower -> Sen's Fortress 559 m, Anor Londo -> Painted World 1133 m, Firelink -> Lost
Izalith 1789 m (2.8 ms spread over 9 frames). Previews looked right: the Firelink lift up to the Parish,
the Anor Londo lifts and the ride from Sen's roof to Anor Londo come out as links.

| Try | Expected | Log |
|---|---|---|
| Load in | — | `test build 7 started (route to the first pinned objective)`; `Route: loaded 80771 triangles, 221332 links, 17 maps, ...` |
| Pin a bonfire a few areas away (e.g. from Firelink: Undead Burg, Blighttown) | Within a second a gold line on the minimap from you along the paths, and a gold chevron under the compass bar | `Route: searching to '<name>'`, then `Route: <n> points, <m> m by path (<s> m straight), ...` |
| Walk along it | The line stays under you; the chevron points along the path (round corners, not through walls) | `Minimap: ... route <k> segments on the map (<m> m to go by path, <x> m off the line)` every 10 s, x small |
| Leave the line on purpose (another way round) | Within ~1-5 s a new line from where you are | a new `Route: ...` line |
| Ladders and lifts on the way | The line goes up the ladder / into the lift (tell me where it goes wrong) | — |
| Pin something with no way to it from here (Four Kings, the Asylum from Lordran) | No line; the old rim arrow still shows | `Route: the goal is not near the navmesh` or `Route: no way found` |
| Settings: untick "Show the route..." | Line and chevron gone | — |

Verdict (log of 2026-12-19 15:01, measured): every pin got a route at once (16 ms = one frame; 2 to 620
triangles searched); the route lengths shrank as you walked (e.g. Sen's gate 110 -> 8 m) and the 10-s
status lines put you 0.0-1.2 m off the line (3.0 m once). Not tried: ladders, lifts, routes over ~110 m,
unreachable pins. Log wording to fix next build: "m to go by path" prints the whole route's length, not
what's left; after unpinning, the last route's figures still print.

## Test build 6d: Objectives aligned, short names on the compass, NPCs from the start (what to try, what the log should say)

Installed 2026-12-19.

| Try | Expected | Log |
|---|---|---|
| Pin a few things | Objectives panel's top edge level with the compass bar's top | — |
| Face a pinned or near marker | Its name above the compass without the bracket part ("Blacksmith   10 m"); the Atlas and Objectives still show "Blacksmith (Undead Burg / Parish)" | — |
| Load in near Andre or Siegmeyer | They count as here without standing next to their spot first (no deep search needed) | `test build 6d started (with navmesh, equip-load and path probes)`; `Loaded characters: <n> (..., 0 extra classes)` with n above 6c's first count (97); `NPC here: ...` soon after load |
| Just play (navmesh, for the pathfinding chat) | — | Once: `Navmesh classes (<n>): ...`, `Navmesh static slots: ...`, `Navmesh objects reachable from WorldChrManImp (3 steps): <Class> x<count> (first at ...)` |
| Open the Start menu, then the Equipment screen (up to 3 times; best: straight to Equipment) | — | `Equip-load search in menus (menu opened, our load 44.90, our max 63.00): <objects>, <k> hits; load 44.90 at MenuMan->... (Class)`. Hits = where the game keeps its figure; "none" = it isn't reachable from MenuMan |
| Warp or die once (a load), then move | — | `Characters' position path (same as the last choice): ...` or `(CHANGED from the last choice)` |
| Compare with the game | Does the character window's equip load (44.9 / 63.0*) match the game's equipment screen? Tell me if not | — |

## Test build 6c: finding NPCs the character list misses (what to try, what the log should say)

Installed 2026-12-19. Stand within a few metres of Andre (Undead Parish, below the bonfire) or anyone who's
there for ~15 s; walk to a second NPC if you can.

| Try | Expected | Log |
|---|---|---|
| Load in | — | `test build 6c started`; `Loaded characters: <n> (<m> objects looked at, depth 2, 0 extra classes)`; if `CAP HIT` shows, the cap was the problem |
| Stand by Andre | Atlas NPC page: no "(not here)" on Andre; his icon on the compass | Either `NPC here: Andre of Astora ...` right away (the bigger scan found him), or `Looking for Andre of Astora at (87.0 5.4 107.8), you <d> m away: ... <k> within 4 m; <Class> (WorldChrManImp->..., depth <n>), path #<i> ...` followed by `Loaded characters: <more>` and `NPC here: Andre ...` |
| Anywhere | Before any NPC is seen at a spot, all NPC icons show and none is dimmed | — |
| Effects | — | `Active effects` only when a ring or shown effect changes, not every second |

If the deep search finds nothing within 4 m, the log says "(none)": then Andre's position is kept in a way
none of the player's paths read, and the next step is a different search.

## Test build 6b: list text size, Atlas, flame icon, NPC presence (what to try, what the log should say)

Installed 2026-12-19. Normal play; walk past a few NPCs who are there (Andre, Siegmeyer, Firelink's).

| Try | Expected | Log |
|---|---|---|
| Start, load, move a bit | — | `test build 6b started`; `Character position learnt on the player: <n> paths; PlayerIns->...`; after moving `Character position paths: <k> of <n> still match after moving` (maybe); then `Characters' position path: #<i> <path>, <good> of <all> characters on a floor at distinct spots; scores ...; nearest to you: <d> m (...)` with the nearest ones a few metres away when someone stands near |
| Stand by Andre / Siegmeyer / anyone there | No "(not here)" next to them in the Atlas NPC page; their icon on the compass | `NPC here: Andre of Astora ...` with nearest loaded character under 5 m |
| A spot where nobody is now | Dimmed "(not here)" | `NPC spot empty: ...` with a plausible nearest distance |
| Objectives (top right), character window | Text as big as the Atlas rows; Objectives as wide as its longest name | — |
| Atlas (Back) | Title "Atlas:  <  Bonfires  >" | — |
| Bonfires | The old orange flame with a pale core | — |

If no path scores (good 0 for all), the log line says so and NPC spots aren't judged (no "(not here)" at all).

## Test build 6: look and style (what to try, what the log should say)

Installed 2026-12-19 (add-on + compass files rewritten). Normal play is enough; the log says the rest.

| Try | Expected | Log (FirekeeperCompass.log) |
|---|---|---|
| Start the game | — | `Firekeeper Compass test build 6 started`; `Fonts: EB Garamond <n> px: <~200> glyphs, <k> kerning pairs` (5 sizes) and `Fonts: Cinzel <n> px: ...` (4 sizes); `Fonts: atlas 2048x<h> made; body EB Garamond, headings Cinzel` |
| Look at the compass bar | N/E/S/W in Cinzel (carved capitals); bar near-black fading at both ends with a thin gold line under it | — |
| Walk near markers | New icons: flame with a coiled sword (bonfire), plain bone skull (boss), arch with white haze (fog gate), hooded figure (NPC), coin pouch (merchant), glowing dot (item), archway outline (entrance); pinned = gold with a gold ring | — |
| Objectives list (top right), pin list (Back) | Square near-black panels, gold lines top and bottom, titles in Cinzel with a faint rule under them; names in EB Garamond; selected row: faint gold band with a gold edge | — |
| Character panel (opens with the pin list) | Left of the pin list, tops level; Effects as bullets: "• Havel's Ring – +50% equip load"; long ones wrap under their name; the panel grows down to fit all | `Active effects (n): ...` as before |
| Minimap | Rim = two thin gold lines with a dark gap; N and the area name in Cinzel | — |
| If the text looks like the old ReShade font | Fonts failed: the log says why (`Fonts: ... not loaded`, `Windows gave ...`, or `atlas ... NOT made`) | as left |

What to tell me: does the look fit, are letters sharp or blurry (at 4K), any text cut off or overlapping,
which icons read badly, are the effect texts right for what you wear.

## Test build 5b: fixes from the 5a clips (what to try, what the log should say)

| Try | Expect on screen | Expect in the log |
|---|---|---|
| Load a character | Minimap ~35 px higher (at 1080p): the area name clears the souls box; no faint lines across the map | `Firekeeper Compass test build 5b started` |
| Sen's Fortress gate (or any crossing) | ONE green doorway, named "Sen's Fortress / Undead Parish" (98 entrance markers became 50) | (nothing) |
| Open the pin list (Back) | Character panel's top level with the list's; panel as wide as its longest line, Effects wrapping onto more lines; the key line on two lines inside the box | (nothing) |
| NPC page near NPC spots (within 100 m) | Spots where nobody stands: dimmed, "(not here)" | `NPC here: <name> ...` / `NPC spot empty: <name> (npc, mXX_YY at x y z), nearest loaded character N m, M loaded` once per change; again after each load |

Send the log: the `NPC spot empty` lines are the list of placeholder spots (no names to note by hand).

## Test build 5a: minimap (what to try, what the log should say)

Data: `python -m firekeeper.compass "<game folder>"` now also writes `FirekeeperCompass-minimap.bin`
(1 m cells, every floor height per cell; 7.4 MB). Offline previews looked readable at Firelink, the
Depths/Burg and the Archives; on steep Blighttown ramps step lines were raised from 1.2 to 2 m to avoid
stripes (measured on previews, not seen in game).

| Try | Expect on screen | Expect in the log |
|---|---|---|
| Load a character | Round map bottom right, ~270 px at 1080p, above the souls counter: floors around you (40 m), white arrow in the centre pointing up, N on the rim, the area name under it | `Minimap: 1013 chunks, 1598081 floors, 17 maps, ... links, cell 1.0 m`, then `Minimap: first position (...), map m10_02, disc 270 px at (...)` |
| Turn the camera | The map turns so up = where the camera looks; N moves round the rim | (nothing) |
| Firelink: walk up the hill toward the aqueduct / Undead Burg | Ground under you bright; the hill above shows faint grey-blue until you climb it; ledges as dark lines | `Minimap: now on m10_01 ...` when crossing into the Burg |
| Go down somewhere stacked (Depths, Blighttown, Anor Londo inside) | Floors over your head cut away; floors far below darker; nothing deeper than 30 m | Every 10 s: `Minimap: map mXX_YY, N cells drawn + M above, floor X m under you, K markers, pin ..., T ms` |
| Pin something far away (Back, A) | Gold arrow on the rim pointing its way with "123 m" and an up/down arrow; when within ~36 m, its icon on the map with a gold ring | `pin '<name>' ... off the map` / `on the map` in the 10-s line |
| Near bonfires, merchants, items | Their icons on the map (same rules as the bar); half-bright when more than 8 m higher or lower, with a small up/down arrow | (nothing) |
| Open a menu, a loading screen | Minimap hidden with the bar | (nothing) |
| Settings: untick "Show minimap"; tick north up; change range, size, opacity | Gone / north stays up and the arrow turns instead / scale changes; kept after a restart | (nothing) |
| Performance | No stutter | the 10-s line's `T ms` (my guess: under 1 ms) |

Tell me: is it readable in Blighttown and the Depths, is it the right size and place, wrong map at seams
(`now on ...` flipping back and forth), and anywhere the floors look wrong.

## Test build 4c: what to try, what the log should say

| Try | Expect on screen | Expect in the log |
|---|---|---|
| Walk around anywhere | At most 6 icons (plus pinned ones), no more than 2 of one kind; items only within 40 m | (nothing) |
| Near Firelink (Crestfallen Warrior, Petrus) and where an NPC is NOT | Person icons only where someone stands | `Character position learnt on the player: PlayerIns->...`, `Character position path check 1 after moving: still matches`, `Loaded characters (EnemyIns): N` |
| Open the pin list (Back) | Character panel to its left: name, Area, Equip load, Effects | `Equipped weight (our sum) ...`, `Deep search for effect 125000: N hits: ...` |
| In the pin list press Y on a page | "on compass" / "hidden" top right of the list; the kind disappears from / returns to the bar; kept after a restart | `<kind>: hidden from the compass` |

## Test build 4a/4b: what to try, what the log should say

Build 3's table below still applies (bonfires, bosses, NPCs, items, entrances, fade, loading screens).

| Try | Expect on screen | Expect in the log |
|---|---|---|
| Load a character | Panel top right, under the objectives: your name as its title, Area, Position x y z, Equip load, Effects | `Character panel: 851 effects, 1610 equipment weights loaded`, `Area map: ... columns`, `PlayerGameData at PlayerIns+0x...`, `Name candidates in PlayerGameData (...)`, 16 `PGD +0x...` lines |
| Walk between areas (Firelink -> Undead Burg, Parish) | Area changes near the real border | (nothing) |
| Open Equipment, note "Equip Load" there; change a piece of armour | Panel's load follows the game's number (ours is our own sum until the game's value is found) | `Armour ids at ...`, `Equipped weight (our sum) ...`, `Floats equal to our equip-load sum ...`, ideally `Game's equip load at ... maximum beside it` |
| Put on a ring with an icon (e.g. Hornet Ring), cast a buff, eat an item | Its name under Effects; gone when it ends | `SpecialEffect at PlayerIns+0x...`, `Effect list: ...`, `Active effects (N): ...` |
| Settings: untick "Show character panel" | Panel gone | (nothing) |

## Test build 3: what to try, what the log should say

| Try | Expect on screen | Expect in the log |
|---|---|---|
| Load a character | Icons per kind: flame (bonfire), red horned skull (boss), white misty doorway (fog gate), blue person (NPC / merchant), glowing dot (item), green door with arrow (area entrance) | `Loaded 650 markers, ...` |
| Walk past a corpse with an item, an NPC, a fog gate | Each icon sits on the thing; its name shows when you face it | (nothing) |
| Pick up an item | Its marker STAYS for now (hiding collected items needs the game's pickup flags: next build) | (nothing) |
| Pin list: LB / RB through the pages | Quest Objectives (empty), Bonfires, Bosses / fog gates, NPCs and merchants, Area entrances, Items; nearest first | `Pinned <name>` |
| Area entrances | Where the area-name banner should appear when walking from one area to another (from the collision shapes); tell me which are off or missing | (nothing) |
| Stand near a bonfire with another one far above or below on the same bearing | The near one large and bright, the far one small and dim | (nothing) |
| Settings: untick Items, or lower "Most markers shown (per kind)" | Items disappear / fewer per kind | (nothing) |
| From 2d: loading screen | Compass hidden until you move or turn the camera | `Load began`, `Load ended`, `Loading-flag candidates` |

## Next

- **Firekeeper: find Vortex mods wherever they are kept** (found 2026-12-31 by reading the code; not tried in the program). `autodetect()` in `firekeeper/workspace.py` only looks in `%APPDATA%\Vortex\<game>\mods`. When Vortex's mod staging folder has been moved (as on 2026-12-29, to the game's own drive), it finds none, so the mods are missing from the lists until the folder is set by hand in the settings. Fix: read `stagingPath` from `vortex.deployment.json` in the game folder first, and use a saved path only while it exists.

1. Done in build 3 (see the table above). Still to do: hide collected items (ItemLotParam's
   getItemFlagId, e.g. 51010000, read from the game's event flags in memory) and killed bosses;
   better area entrances. User: "could there be more than the 16 you found?" Options A (widen, ~45-50,
   approximate), B (read the Havok collision shapes, near exact, fresh session), C (learn in game).
   User: "A now, B fresh session". A done (40 entrances); B done: 98 entrances from the Havok collision
   shapes (firekeeper/formats/hkx.py), A kept as the fallback.
2. Quest Objectives in route order, in our own words, ticked from the game's event flags
   (boss killed, bell rung) where known.
3. A "Compass" page in Firekeeper that writes the marker file (today: the command line only).
4. Release: version 0.2.0 with the add-on in the release (the GitHub build now builds it).
5. NPC icons where nobody stands (4c): the user will note names next run. Then: find an "enabled" flag on
   EnemyIns, or the scripts' enable/disable events.
6. Minimap toward the objective (asked 2026-12-19; build 5a, see its test table). Route: see RESEARCH.
   Original estimate: Firekeeper bakes the collision
   floors into a fine height grid (like the area map, ~2 m cells); the add-on draws the floors around you
   within a height band (DS stacks floors), you, facing, markers and the pinned objective's direction.
   About 1-2 days of my work plus 2-3 test rounds. A drawn route to the objective needs pathfinding (on
   that grid, approximate: ladders, drops and elevators would fail; or on the game's navmesh, a new format)
   = 1-2 days more. Best in a fresh session (the Havok session's brief style). Earlier estimate "3-6 weeks"
   (2026-12-18, FINDINGS "Compass design") was before the collision shapes could be read.
   2026-12-19 (pathfinding session): the game's navmesh files decoded and measured (FINDINGS "File
   formats" NVM / MCP / MCG, "Minimap"); they beat the grid. Build 7 planned (RESEARCH "Minimap", route):
   offline export + route previews ~0.5 day, add-on A* + drawing ~0.5-1 day, then one test round.
   Waits for the user's yes.
6b. Look and style = test build 6 (built 2026-12-19, see its test table). Chosen from the mockup: option C,
   then changed by the user to option B fonts (Cinzel for headings, compass letters and the area name;
   EB Garamond for body text) as they're bundled with the add-on;
   the new icons (coiled-sword bonfire, skull boss, fog arch, hooded NPC, coin pouch, glowing item dot,
   archway entrance, gold pin ring); square panels, near-black, thin dull-gold lines; minimap rim a double
   gold line. Also: character panel to the LEFT of the pin list; effects as bullets saying what they do
   (e.g. "+50% equip load"), not only the ring's name; the panel grows to fit. Built in 6, seen "looks
   good"; 6b (sizes, Atlas, flame) not yet seen. NPC presence: 6c waits for its test (Andre).
7. Character panel: effect names only for effects with an icon; check 4d's list and equip load in game.
8. Draft dark-souls-modding skill updates for the user (PlayerGameData layout, equip id overlap, effect
   list nodes, character position path, MenuMan+0x50, hkx format, map default place, hit filter 8).
