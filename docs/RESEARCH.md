# Research: open questions

Questions not settled yet, with what is known and what would settle each. Settled findings are in
[FINDINGS.md](FINDINGS.md) (same topics); a question moves there once it is answered.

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
- **Area entrances** (measured, none seen in game). The uncertain pairs are listed in FINDINGS.
- **Hiding collected items and killed bosses.** Known: each item lot has a pickup flag. Needs event
  flags read from memory.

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
  repo. Optimus Princeps looks very Souls-like but is freeware with an unclear licence: avoid.
- **How to load them** (open): quickest test is ReShade's own font setting (Settings tab), which also
  changes ReShade's menus. Loading our own fonts into the ImGui font atlas that a ReShade 6.9 add-on shares
  with ReShade is not checked yet.
- **Icons suggested** (drawn shapes, no game art): bonfire = coiled sword in a flame; boss = plain skull or
  a soul wisp; fog gate = arch with white haze; NPC = hooded head and shoulders; merchant = coin pouch,
  blacksmith = hammer on anvil (if they're split); item = glowing dot (already fits); entrance = archway
  outline without green; pinned = gold ring. Panels: square corners, near-black fading at the edges, thin
  dull-gold lines, titles in Cinzel; minimap rim a thin double gold line.
