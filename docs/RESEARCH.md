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

## Minimap (asked 2026-12-19; build 5a, not yet seen in game)
- **Readable in game?** Offline previews (Firelink, Depths, Archives, Blighttown) looked clear; in game not
  seen. Would settle it: the 5a test (TODO) and the user's words on Blighttown and the Depths.
- **Map at seams** (assumed): the map you're on = the floor nearest under your feet within 1 cell. Could
  flip at map borders. Would settle it: `Minimap: now on ...` lines in the log.
- **Cost per frame** (assumed under 1 ms): up to ~6,600 cells looked up and drawn as row runs. The log's
  10-s line gives the time.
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
