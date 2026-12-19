# Research: open questions

Questions not settled yet, with what is known and what would settle each. Settled findings are in
[FINDINGS.md](FINDINGS.md) (same topics); a question moves there once it is answered.

## Compass markers
- **NPC icons where nobody stands** (seen in game, 4c). Known: the map places an NPC at every spot they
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

## Minimap (asked 2026-12-19, not started)
- Toward the pinned objective, drawn from the collision floors. Estimate: 1-2 days of work plus 2-3 test
  rounds; a drawn route needs pathfinding, 1-2 days more (see TODO). Open: how to draw stacked floors
  readably, and whether the game's navmesh is worth decoding for the route.
