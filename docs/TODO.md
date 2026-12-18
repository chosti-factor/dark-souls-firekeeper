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
- After test 1b: "there were too many bonfire icons to be able to read clearly ... i'd prefer only
  bonfires within a reasonable distance appear on the compass (or if it's selected as a quest
  objective) the others can be greyed out or invisible. also, the icons need to be larger, and the
  icons should get even larger as you approach them."
- Pin list: "just the back button. i don't need gestures. if that's not possible L3+R3 works".
  Objectives list: top right. Bonfire icon: flame only.

## Test history

| Build | Result |
|---|---|
| 1 | Position found (FieldArea+0x110; matched the Firelink bonfire in the map file within 1 m). Camera picker unsure (fed by a wrong position source). |
| 1b | Camera confirmed (CameraMan+0x30 / ChrCam, forward = row 2; 205 of 220 running samples agree). Markers shown, but too many to read. |
| 1c | Fewer, larger markers (5 nearest within 120 m, grow to 2x within 10 m). Not tested on its own; folded into 2a. |
| 2a | Not yet tested. |

## Test build 2a: what to try, what the log should say

| Try | Expect on screen | Expect in the log |
|---|---|---|
| Load a character | Bar with N/E/S/W; nearby bonfires as flames | `Loaded 46 markers, N pinned; controller hook installed (Back opens the pin list)` |
| Press Back (controller) or F7 | Pin list opens; character doesn't move while it's open; Back no longer opens gestures | (nothing) |
| Pin 2–3 bonfires, one far away (A / Enter) | Gold flames with a ring; objectives list top right with distances and up/down arrows | `Pinned <name>` per pin |
| Turn away from a pinned bonfire | It sits at the bar's end with a pointer | (nothing) |
| Restart the game | Pins are still there | `Loaded 46 markers, 3 pinned ...` |
| Settings (Home → Add-ons) | Kind switches, range, count; saved across restarts | (nothing) |

If the log says `controller hook NOT installed`, Back isn't hidden from the game and only F7 opens the list.

## Next

1. Bosses / fog gates, NPCs and merchants (map files: enemy parts with boss/NPC models; names from
   the game's text), items (treasure events + item lots; needs a lenient DCX reader: 4K UE Patch 1's
   item.msgbnd and MTD Update's files lack the zlib end checksum), area entrances.
2. Objectives ("quests") in route order, in our own words, ticked from the game's event flags
   (boss killed, bell rung) where known.
3. A "Compass" page in Firekeeper that writes the marker file (today: the command line only).
4. Release: version 0.2.0 with the add-on in the release (the GitHub build now builds it).
