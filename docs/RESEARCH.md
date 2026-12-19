# Research: open questions

Questions not settled yet, with what is known and what would settle each. Settled findings are in
[FINDINGS.md](FINDINGS.md) (same topics); a question moves there once it is answered.

## Game facts
- **c1.47(10,1,1) = humanity −1** (assumed from the state's Japanese debug label "人間性を捧げた" and it
  being the only difference in Better Bonfire's free Reverse Hollowing state). Would settle it: in game,
  hollow with 0 humanity, Reverse Hollowing with flag 9908 on, and the same with it off and 1 humanity.
- **Kindle while hollow (9909) still costs humanity** (assumed: the kindle states are unchanged).
- **Medium-load move-speed edit** (MoveParam rows 5/6): not seen in game; needs a character at 25–50 % load.
- **Unlit o0200 decorations:** some unnamed o0200 objects may be decorations; not checked.

## Game memory
- **Which menus set MenuMan + 0x50:** the Start menu sets 8 (seen); bonfire, shop and talk menus are
  logged but not known.
- **The game's own loading flag:** build 2d logs "Loading-flag candidates" (fields of MenuMan, GameMan,
  FadeMan, FrpgMenuSys that changed at the load start and changed back before the player moved). Not
  read yet; the compass waits for movement instead.

## Compass markers
- **NPC icons where nobody stands** (seen in game, 4c). 5a clip: Siegmeyer stands at Sen's gate (his marker
  there, 7 m) while his other spot 200 m away is empty; Logan, Lautrec and Frampt also have two spots each.
  5b logs `NPC here` / `NPC spot empty` for every spot within 100 m and dims empty ones in the pin list
  (assumed: the game has loaded everyone within 100 m). Known: the map places an NPC at every spot they
  can appear in the story; icons only show within 5 m of a loaded character. Assumed: disabled NPCs stay
  loaded at their old spot. Would settle it: the player's list of names, then an "enabled" flag on
  EnemyIns or the scripts' enable/disable events.
- **Unnamed ground = the map's default area** (assumed from the files). Would settle it: the area banner
  or the Area line in game at such a spot.
- **Negative place-name ids** on collisions: treated like positive; maybe "same area, no banner" (a guess).
- **Area entrances** (measured, none seen in game). The uncertain pairs are listed in FINDINGS.
- **Hiding collected items and killed bosses.** Known: each item lot has a pickup flag (e.g. 51010000).
  Needs event flags read from memory.
- **Minimap code reuse:** the player OK'd taking code from the linked Skyrim minimap mods, but their
  licences (needed for this public repo) weren't checked yet.

## Character panel
- **The game's own equip-load figure**: not found in PlayerGameData or PlayerIns; our formula is shown
  with `*`. Also not confirmed: the stat order (VIT ATN END STR DEX RES INT FTH) and the ring factors.
- **Effect list after build 4d** (measured, not seen in game).

## Minimap (asked 2026-12-19; 5a seen in game, 5b not yet)
- **Readable where floors stack?** Seen and liked at the Parish / Sen's gate (FINDINGS). Blighttown, the
  Depths and Anor Londo: offline previews only. Would settle it: the user's words after playing there.
- **Other map seams** (assumed harmless like Sen's gate): `Minimap: now on ...` lines in later logs.
- **5b fixes** (measured offline, not seen in game): minimap 35 px higher, seams, one entrance per crossing,
  panel layout, NPC presence (TODO "Test build 5b").
- **Character facing** for the arrow: not found in memory (PlayerIns rotation); the arrow shows the camera.
- **Route to the objective (later, not built).** How it would go, after Wayfarer's road graph (idea only):
  walkable cells from `-minimap.bin` (a floor and its neighbour within ~0.6 m up, any drop down to ~4 m
  one way); coarse nodes every ~8 m (one per block, on a floor), linked with the walking cost between them
  by a local search on the fine cells; A* on the coarse graph toward the first pin, refined near the player,
  redone when you leave the line. Fails where the floors don't connect: ladders, lifts, elevators, warps,
  doors that are walls in collision. Those need the game's navigation data (each map folder has `<map>.nvmbnd.dcx`,
  `.mcg`, `.mcp` and a text `.nvmdump`; seen, formats not decoded; the mcg/mcp pair is assumed to be the
  navmesh's room graph) or hand-made links (ladder objects from the map files could give some). 1–2 days, plus the
  navmesh if needed.

## Look and style (asked 2026-12-19, to decide in the main chat)
- **The user's verdict** (seen in game): the colours "sorta fit the Dark Souls style"; the font and some
  icons don't. Cause (measured): all text uses ReShade's built-in programmer's font; the person and coin
  icons are generic shapes.
- **Fonts suggested** (not tried): EB Garamond for body text (reads better small than Cormorant Garamond),
  Cinzel for headings and N/E/S/W (carved Roman capitals). Both SIL OFL, so they may ship in this public
  repo. Optimus Princeps (Manfred Klein, freeware): the user OK'd it (2026-12-19: "all sources point to it free for personal and commercial use. if the author contacts us to change that, we could replace it"); pick between it, Cinzel/EB Garamond or a mix from a mockup.
- **How to load them** (open): quickest test is ReShade's own font setting (Settings tab), which also
  changes ReShade's menus. Loading our own fonts into the ImGui font atlas that a ReShade 6.9 add-on shares
  with ReShade is not checked yet.
- **Icons suggested** (drawn shapes, no game art): bonfire = coiled sword in a flame; boss = plain skull or
  a soul wisp; fog gate = arch with white haze; NPC = hooded head and shoulders; merchant = coin pouch,
  blacksmith = hammer on anvil (if they're split); item = glowing dot (already fits); entrance = archway
  outline without green; pinned = gold ring. Panels: square corners, near-black fading at the edges, thin
  dull-gold lines, titles in Cinzel; minimap rim a thin double gold line.

## Mods
- **MTD merge** (MTD Update vs 4K UE Part 2): a word-level three-way merge is feasible (see FINDINGS);
  not decided: the player wanted to see the game first.
- **4K UE Patch 1's stray `map/m14_0003.tpfbdt`:** assumed unusable with Part 1's `.tpfbhd` (sizes
  differ); not tested.
- **TAE event types** (JumpTable ids, types 24/300/…) are unnamed, so the gesture/backstep reading of the
  player animation changes is a guess.

## Graphics (DLSS 5)
- **Sluggish feel with DLSS 5:** the player found the character "much more sluggish" with 4K UE + DLSS 5.
  4K UE ships no player file that wins (its c0000 is identical to the one already used), so the
  animations didn't change. dlss5-feed.log: 60 fps held, but the feed used 13.3 ms of the 16.7 ms frame
  (80 %), worst frames 33 ms, one 280 ms stall: suspected input latency, not confirmed. With the feed off
  it felt less sluggish (seen). Next: try once more with a depth buffer picked; if the lag stays, DLSS 5
  goes off ("in this title, the added lag doesn't justify the graphical gains").
- **Depth buffer:** Generic Depth was enabled but no buffer chosen yet; depth stays flat. Pick the one
  with the largest draw count at 3840×2160.

## Firekeeper
- **Untested:** uninstall from Installed apps; the first run on a clean PC (no `data/`, reference-data
  import from the exe). Not looked at visually: the wrapped path in the "Write merged file" box, the
  "variant" note in the merge screen, the pywebview window's content (checked via the status API only).
- **Ideas:** a read-only ESD (menu script) viewer, like the event viewer; MTD (material) view and merge;
  item/weapon/armour names in ItemLot and Shop rows from the msg FMGs (README roadmap); a save editor for
  souls and humanity (DRAKS0005.sl2: BND4, AES-CBC slots + MD5 checksums; needs AES without the stdlib).
- **Other games:** DS3/ER need BND4, an AES regulation.bin, KRAK/ZSTD DCX, 64-bit PARAM/EMEVD; DS2 an
  encrypted BND4.
