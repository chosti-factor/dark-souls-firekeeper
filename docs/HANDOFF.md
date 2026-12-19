# Hand-over: Firekeeper Compass, before the pathfinding work (2026-12-19)

## Where things stand
- Main has test build 6d (installed in the game folder, not yet tested). Builds 6 to 6c: style option B
  (Cinzel + EB Garamond, own glyph texture), Objectives / Atlas / character window, effect bullets, NPC
  presence fixed (6c: "things look good, npcs appear now"). History and verdicts: [TODO.md](TODO.md)
  ("Test history", "Test build 6d").
- Settled facts: [FINDINGS.md](FINDINGS.md) ("Game memory", "Look and style", "Minimap", "Character panel").
  Open questions: [RESEARCH.md](RESEARCH.md) ("Minimap" holds the route plan).

## Next
1. Test 6d (TODO "Test build 6d"): its log also carries what the pathfinding chat needs first: the
   game's navmesh classes and objects in memory (`Navmesh ...` lines).
2. Pathfinding (new chat): a route to the pinned objective drawn on the minimap (and maybe the compass).
   What it can build on:
   - `FirekeeperCompass-minimap.bin`: every collision floor in 1 m cells (format in
     `firekeeper/compass.py`, `write_minimap`; reader `compass/src/minimap.cpp`).
   - The Havok collision shapes (`firekeeper/formats/hkx.py`) and the area entrances from them.
   - The game's own navigation data on disk: each map folder has `<map>.nvmbnd.dcx` (navmeshes),
     `.mcg` / `.mcp` (assumed: the navmesh's room graph) and a text `.nvmdump`; not decoded yet.
   - The plan sketched in RESEARCH "Minimap" (grid A* on the floors; ladders, lifts and doors need the
     navmesh or hand-made links); the user's earlier estimate request is in TODO "Next" item 6.
3. Later (not chosen yet): hide collected items and killed bosses (item flags), Quest Objectives, the
   Compass page in Firekeeper, release 0.2.0 (TODO "Next").

## First message for the new chat
> Load chosti-coding, chosti-modding and dark-souls-modding. Read docs/HANDOFF.md, then RESEARCH
> "Minimap" (route plan) and the 6d test results in TODO if I've sent the log. Goal: pathfinding for the
> Firekeeper Compass, a route to the pinned objective. First find out what the game's navigation files
> (.nvmbnd.dcx, .mcg, .mcp, .nvmdump in each map folder) hold and whether they beat a grid search on our
> collision floors; then describe a plan and estimate before building.
