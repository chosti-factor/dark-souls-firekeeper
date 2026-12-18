# TODO: Firekeeper Compass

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

## Test history

| Build | Result |
|---|---|
| 1 | Position found (FieldArea+0x110; matched the Firelink bonfire in the map file within 1 m). Camera picker unsure (fed by a wrong position source). |
| 1b | Camera confirmed (CameraMan+0x30 / ChrCam, forward = row 2; 205 of 220 running samples agree). Markers shown, but too many to read. |
| 1c | Fewer, larger markers (5 nearest within 120 m, grow to 2x within 10 m). Not tested on its own; folded into 2a. |
| 2a | Mostly worked: real names, pin list, pinning, objectives list. Steps 5 (pins kept after restart) and 6 (settings) not tried. Bugs: heading followed the left stick (log: the picker switched to ChrCam+0x140, which follows the character's facing); B that closed the list also rolled; compass showed in menus. |
| 2b | Log: camera stays on CameraMan+0x30 (10/10 and 8/10 running checks); menu flag learnt after 2 Start presses: MenuMan+0x50 (0 in game, 8 with the menu open; 5 of 5 presses); 3 warps seen (position unreadable for ~0.5 s, then 0,0,0 for a moment, then a new player object); pins kept after a restart (1 pinned at start). Settings not changed (no [FirekeeperCompass] in ReShade.ini). On-screen results not reported yet. |
| 2c | User: hidden at the title, in the Start menu and mostly during loads, "except partially during loading screens with the bonfire in the corner. it would appear prematurely"; B no longer rolls ("its fine"). |
| 2d | After a load the compass waits until you move or turn the camera (or 60 s); loading-flag candidates logged. Also: holding D-pad up/down (or arrow keys) in the pin list scrolls (user: "it would be nice if i hold dpad up down in the objectives menu, that the selection would move"). Not yet tested. |

## Test build 2d: what to try, what the log should say

| Try | Expect on screen | Expect in the log |
|---|---|---|
| Warp from a bonfire, wait on the loading screen (bonfire in the corner) without touching anything | No compass until the screen is gone and you move or turn the camera | `Load began (...)`, later `Load ended: you moved / the camera turned, N s after it began` |
| Same, after the load | Compass back as soon as you move | `Loading-flag candidates ...: N; MenuMan+0x...` (for the next build) |
| Open the Start menu, a bonfire menu, a shop, talk to an NPC | Compass hidden in the Start menu; the others are logged | `Menu state (MenuMan+0x50): 0 -> X` per screen |
| Open the pin list for the first time | It opens on "Quest Objectives" (empty for now; LB / RB go to Bonfires) | (nothing) |
| In the pin list, hold D-pad down / up | After a short pause the selection keeps moving, stopping at the ends of the list | (nothing) |
| Settings (Home -> Add-ons), still untried | Kind switches, range, count; kept after a restart | `[FirekeeperCompass]` appears in ReShade.ini |

## Next

1. Bosses / fog gates, NPCs and merchants (map files: enemy parts with boss/NPC models; names from
   the game's text), items (treasure events + item lots; needs a lenient DCX reader: 4K UE Patch 1's
   item.msgbnd and MTD Update's files lack the zlib end checksum), area entrances.
2. Quest Objectives in route order, in our own words, ticked from the game's event flags
   (boss killed, bell rung) where known.
3. A "Compass" page in Firekeeper that writes the marker file (today: the command line only).
4. Release: version 0.2.0 with the add-on in the release (the GitHub build now builds it).
