# WAD level import: notes for review

Branch `wad-level-import`. Written while you were away, so everything I would
normally have asked is collected here. Nothing is pushed.

## What it does

`src/Editor/WadLevels.cpp` turns a Doom-format map into an ordinary, editable
Tilky level made of the FPS kit. The import dialog runs it once, at import time.
Nothing from it runs while a game plays.

The recipe is `Templates/fps-kit/project/WadLevels.json`, copied into every
project made from the kit. It is meant to be edited, and it holds:

- `lineSpecials`: Doom special number → trigger (`W1`, `SR`, `DR`, ...) + action
  (`door`, `floor`, `ceiling`, `lift`, `crusher`, `stairs`, `light`, `donut`,
  `teleport`, `exit`, `scroll`) + parameters (speed, key, texture change...).
- `sectorTypes`: Doom sector type → sector preset, light effect, timed door.
- `things`: Doom thing number → prefab (or the player start, or skipped).
- `maps`: per map: music, sky, next level, secret level, boss deaths.
- `animations`, `switches`, `flatTags`, `keys`, `sounds`, `tags`.

A special, sector type or thing without an entry is skipped and listed in the
report. The map is still converted.

`Tools/FpsKit/wad_levels.py` wrote the first version of the JSON.
**Running it again overwrites hand edits to the JSON.**

## Results so far

All 164 maps of DOOM.WAD, DOOM2.WAD, PLUTONIA.WAD and TNT.WAD convert with
no errors, taking 0.1 to 1.3 s per map.

Geometry:
- 85 sector outlines that Doom leaves open are closed automatically. Each one
  is listed in the report as "closed a N-unit gap".
- 6 real sectors can't be built:
  - E4M1 62: a 16-unit self-overlapping notch; 2 torches are lost.
  - MAP19 174 and 250.
  - PLUTONIA MAP24 39.
  - TNT MAP27 173 and 176: 4-unit door slivers.
- 68 more sectors with only 1-2 lines are Doom tricks with no room inside.
  They are left out.

## Decisions I made that you might want to change

1. **New engine option: Receive Ray > Through Openings** (walls only, off by
   default, so old levels are unchanged).
   - With it on, a ray passing through the wall's opening fires the event too,
     and stops there for events.
   - Doom uses it so you can press an open door to close it. Without it, the Use
     ray flies through the open door and nothing happens.
   - The converter turns it on for every two-sided S/D/G special line.
2. **Level names** are `<WAD> <MAP>` ("DOOM E1M1", "DOOM2 MAP01"), saved as
   `Assets/Levels/<WAD>/<WAD> <MAP>.bson`, so maps from two WADs never clash.
3. **Episode ends and MAP30 go to "Main Menu".** There is no finale text yet.
   id's story text lives in the exe and is copyrighted, so I didn't copy it.
   The kit's Text Screen prefab can show your own text if you want it.
4. **Exits:** each map gets "Exit" / "Secret Exit" entities with LevelExit.lua
   (the `level` field set to the next map's level name). Exit lines call
   them, and they show the Intermission.
5. **Doors:**
   - DR doors toggle when used again while open (Doom does this).
   - Tagged doors ignore a press while open.
   - Only special 1 lets monsters open doors.
6. **Lifts (downWaitUp):** the low point is worked out at import, as Doom's
   lowest neighbour floor (or the lift's own floor if lower). It's stored as a
   fixed height.
7. **Texture changes** (raise-and-change, 37/84 type changes) happen when the
   move starts, not when it ends.
8. **Sector type change** (37, 84, 59, 93): done with the Hurts tag, as you
   chose. The damage preset is added to the target floor with Hurts off, and
   switched on or off by the model sector's type.
9. **Crushers** use the kit's Crusher preset on the whole sector. Speed and
   silence are set through its public fields. If two crusher lines with
   different speeds target the same sector, the last one wins.
10. **Two-sided middle textures** (grates, bars) tile vertically. Doom draws
    them once.
11. **Hanging bodies:** both the blocking (49-53) and non-blocking (59-63)
    kinds use the same (blocking) prefab.
12. **Thing 23** (dead Lost Soul) is skipped: it vanishes at once in Doom.
13. **Multiplayer-only things** are skipped. A thing with no skill bits is
    skipped too, except the player start, which is always placed (Doom does
    the same).

## Questions for you

1. **Teleport crossing (asked before):** a teleport jump counts as crossing
   every walk-over line between the two spots. The converter avoids
   double-firing by making teleport lines front-only, as in Doom. Long
   teleports over W lines can still fire them. Should a teleport stop counting
   as a crossing?
2. **Copyright:** converted id maps are normal levels, so Export would pack them.
   Should Export refuse or skip levels converted from a commercial WAD, the way
   it treats the WAD's art?
3. **Levels list:** should converted levels be added to Project Settings > Levels,
   in map order, so Load Next Level works without the exit's level field?
4. **Through Openings:** OK as an engine option? Alternatives:
   - Make it the default for walls.
   - Make it a property of the wall rather than of the event.
5. **Generator vs hand edits:** keep `wad_levels.py`, or treat the JSON as the
   source from now on?

## More questions found while testing

6. **The Use button stops at any entity**, even ones without a collider
   (corpses, items). In E1M1 a dead body lying in front of a door blocks Use
   on that door. Doom's use line ignores things entirely. Options:
   - the player's use ray ignores entities with no collider (engine change in
     `LevelSystem.cpp`, changes old games slightly);
   - a "Use ray ignores entities" setting in Project Settings or the Player
     Controller (off by default, the kit turns it on);
   - leave it.
7. **Zero-height sky sectors at map edges** (Doom's trick to cut the sky off,
   e.g. the ring around DOOM2 MAP01's courtyard): Doom draws sky from their
   floor up. The converter hides their floor (alpha 0) so the sky shows. Only
   done when nothing can open the sector (no tag, no door line). OK?

8. **"Not on automap" lines** (Doom flag 128, used ~1,000 times in the
   IWADs): Tilky has no "never on the automap" bit, so the converter sets the
   wall's automap Secret bit (hidden until seen) as the nearest match. Doom's
   "secret" line flag (32, drawn as one-sided on the map) is ignored. Want a
   real "Never" bit on walls?

## Known gaps

- **Not tested in the real editor UI.** The import dialog checkbox and the
  progress text were never clicked; all tests ran through the harness.
- **Finale text, episode menu:** episode ends go to the Main Menu (see 3).
- **Demo compatibility:** not a goal. Movement and monsters play like Doom but
  are not tic-exact.
- **PWADs:** only the four IWADs are tested. PWAD maps that use only vanilla
  specials should work, but the importer still requires an IWAD for the art.
- **Two-sided middle textures tile** instead of drawing once (decision 10).
- **6 lost sectors** listed under Results.
- **Specials test results** (each line triggered by a generated Lua bot, monsters
  disabled): E1M1 12/14, E1M2 39/42, DOOM2 MAP01 12/12, E1M3 34/51,
  E2M1 teleports 6/6 (the test first counted 3 as failures because their
  destination is next to the line). Every failure looked at was either:
  - a door/light already in the state the line asks for (Doom does nothing
    too),
  - the Use ray blocked by an entity (question 6),
  - or the test walking through an earlier line that had already used the
    sector (test order).
- **Wider test runs (2026-12-07):**
  - Doom episode 1, all 9 maps: 339/417 lines pass, no Lua errors.
  - DOOM2 MAP01-MAP11: 425/504 lines pass, no Lua errors.
  - Same failure kinds as above. Some extra test-only misses come from use
    switches only 8 units long, and from "self-referencing" lines that have
    one sector on both sides but lie inside another sector (DOOM2 MAP05 line
    517). The bot can't stand where Doom's player would.
- **Also verified:**
  - MAP07 boss deaths (666 lowers, 667 raises), E1M8 boss death.
  - Damage floors 4/5/7/11/16 at the right rate.
  - Exit and Secret Exit level fields, and following the E1M3 secret exit to
    E1M9.
  - Sky at map edges.
- **Type 11 (E1M8 end):** damage tested; the "exit when health drops below 11"
  part was not tested.
