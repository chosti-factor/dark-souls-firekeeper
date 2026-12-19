# Hand-over: Firekeeper Compass, before the pathfinding work (2026-12-19)

## Where things stand
- Main has test build 7 (installed in the game folder, not yet tested; 6d was played once). Builds 6 to 6c: style option B
  (Cinzel + EB Garamond, own glyph texture), Objectives / Atlas / character window, effect bullets, NPC
  presence fixed (6c: "things look good, npcs appear now"). History and verdicts: [TODO.md](TODO.md)
  ("Test history", "Test build 6d").
- Settled facts: [FINDINGS.md](FINDINGS.md) ("Game memory", "Look and style", "Minimap", "Character panel").
  Open questions: [RESEARCH.md](RESEARCH.md) ("Minimap" holds the route plan).

## Next
1. Test 6d (TODO "Test build 6d"): its log also carries what the pathfinding chat needs first: the
   game's navmesh classes and objects in memory (`Navmesh ...` lines).
2. Test build 7 (TODO "Test build 7"): the route to the first pin over the game's navmeshes
   (`firekeeper/route.py`, `compass/src/route.cpp`; findings in FINDINGS "Minimap", open points in
   RESEARCH "Minimap"). 6d was tested before it (log of 2026-12-19 13:41), its verdicts not yet filed.
3. Later (not chosen yet): hide collected items and killed bosses (item flags), Quest Objectives, the
   Compass page in Firekeeper, release 0.2.0 (TODO "Next").

## First message for the new chat
> Load chosti-coding, chosti-modding and dark-souls-modding. Read docs/HANDOFF.md, then RESEARCH
> "Minimap" (route plan) and the 6d test results in TODO if I've sent the log. Goal: pathfinding for the
> Firekeeper Compass, a route to the pinned objective. First find out what the game's navigation files
> (.nvmbnd.dcx, .mcg, .mcp, .nvmdump in each map folder) hold and whether they beat a grid search on our
> collision floors; then describe a plan and estimate before building.
