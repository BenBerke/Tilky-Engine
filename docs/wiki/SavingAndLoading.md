# Saving and Loading

The `Saving` table keeps values **after the game closes**: unlocked levels, the best time, coins,
options, the last checkpoint. Values live in named **save files**, and each value has a name.

```lua
Saving.SaveNumber("progress", "coins", 120)
local coins = Saving.LoadNumber("progress", "coins")   -- 120, even after a restart
```

There's nothing else to call: whatever you save is written to disk at the end of the frame.

For values that only need to last until the game closes, use [`Global`](Global.md) instead.

To save **the whole game** at once, the way Doom's Save Game does, use
[saved games](#saved-games) instead: one call keeps everything, and loading carries on from there.

---

## Saving

```lua
Saving.SaveNumber(fileName, name, value)
Saving.SaveText(fileName, name, value)
Saving.SaveBool(fileName, name, value)
Saving.SaveVector3(fileName, name, value)
```

| Parameter | Type | |
|---|---|---|
| `fileName` | string | Which save file, e.g. `"progress"` or `"options"`. Made the first time you save to it. See [File names](#file-names). |
| `name` | string | The value's name inside the file, e.g. `"coins"`. Any non-empty text. |
| `value` | number, string, boolean or `Vector3` | What to save. It must be the kind the function is for: `SaveText` takes a string, and so on. |

Saving again under the same name replaces the old value, even with a different kind.

| Function | Saves | |
|---|---|---|
| `SaveNumber` | any number | Whole numbers stay whole: save `5` and you load `5`, not `5.0`. NaN and infinity can't be saved. |
| `SaveText` | a string | |
| `SaveBool` | `true` or `false` | |
| `SaveVector3` | a `Vector3` | Positions, rotations as angles, colours. |

---

## Loading

```lua
Saving.LoadNumber(fileName, name, [default])    -- number
Saving.LoadText(fileName, name, [default])      -- string
Saving.LoadBool(fileName, name, [default])      -- boolean
Saving.LoadVector3(fileName, name, [default])   -- Vector3
```

Returns the value saved as `name` in `fileName`. When nothing is saved there yet (the first time
the game runs, or the file doesn't exist), you get `default`, or without one:

| Function | Without a default |
|---|---|
| `LoadNumber` | `0` |
| `LoadText` | `""` |
| `LoadBool` | `false` |
| `LoadVector3` | `Vector3(0, 0, 0)` |

```lua
local volume = Saving.LoadNumber("options", "volume", 0.8)   -- 0.8 until the player changes it
```

These raise an error:

- **Loading with the wrong kind.** `LoadNumber` on a value saved with `SaveText` tells you which
  `Load` function it needs.
- **A default of the wrong kind**, like `Saving.LoadNumber("options", "volume", "loud")`.

A value you saved this frame can be loaded straight away, before it's on disk.

---

## Other functions

| Function | Returns | |
|---|---|---|
| `HasKey(fileName, name)` | boolean | Whether `name` is saved in the file. |
| `DeleteKey(fileName, name)` | boolean | Removes `name` from the file. `false` if it wasn't there. |
| `FileExists(fileName)` | boolean | Whether the save file exists. |
| `DeleteFile(fileName)` | boolean | Deletes the whole save file. `false` if there was none. |
| `GetFiles()` | list of strings | Every save file's name, sorted. Good for a "pick a slot" menu. |

`Saving.ClearSavedStates()` is for something else: it forgets every Object State saved with **Save Permanently**, in every
level, for a New Game. Objects keep their current state until their level loads again.

The functions above see this frame's changes: a file you just saved to exists, one you just deleted doesn't.

---

## File names

Each save file is one file on disk, so its name has to be a valid, plain file name:

- Not empty, at most 100 characters.
- **No folders**: no `/` or `\`. Every save file sits in the same folder.
- Can't start with `.`, or end with `.` or a space.
- None of `: * ? " < > |`.
- Not a name Windows reserves (`CON`, `NUL`, `COM1`...).

Anything else raises an error at the call. Don't add an extension: the engine adds its own.

Using a few files for different things keeps them tidy: `"options"` for settings, `"slot1"`,
`"slot2"`... for save slots.

---

## When it's written

Saving never waits for the disk. Everything saved during a frame is collected, and **at the end of
the frame** each changed file is written once, whether the save came from `Update`, a collision,
an [`Invoke`](Invoke.md) or an event. So saving the same value ten times in a frame costs one write.

The writing itself happens in the background, on another thread, so the game doesn't stop for it.
Quitting, or stopping Play, waits until everything is on disk.

Each file is written to a temporary file first and then put in place, so a crash or power cut
during a write leaves the old save or the new one, never a broken file.

Still, writing files is work for the computer. Save when something happens (a checkpoint, a level finished,
an option changed), **not every frame**. Saving the player's position in every `Update` writes
the file 60 times a second.

---

## Where the files are

| | Folder | Format |
|---|---|---|
| Playing in the editor | `Saves` in your project folder, next to `Assets` | JSON: plain text you can open and read while testing |
| The exported game | The player's own app-data folder: `C:\Users\<player>\AppData\Roaming\<project name>\Saves` | BSON: smaller and quicker to read, and not as easy for players to edit |

- The project's `Saves` folder isn't shown in the Asset Browser, and **exports never include it**,
  so your test saves don't ship with the game.
- The exported game saves per Windows user, so players sharing a PC keep their own progress. It
  doesn't write next to the game, which may be in a read-only folder.
- The folder is named after the project, so **renaming the project** gives an exported game a new,
  empty save folder.
- **Project Settings > Saves > Clear Saves** deletes everything in the project's `Saves` folder, so
  the next Play starts fresh. It doesn't touch players' saves from an exported game.

If a save file can't be read (it was damaged, or edited into broken JSON while testing), it is
renamed to `<name>.json.unreadable` and that save starts empty, with an error in the log. It isn't
overwritten, so you can look at what went wrong.

---

## Saved games

`Saving` keeps the values you pick. A **saved game** keeps everything: the whole level as it is
right now, so loading it carries on from that moment, like Save Game and Load Game in Doom.

```lua
Game.SaveGame("slot1")       -- at the end of this frame
Game.LoadGame("slot1")       -- at the end of this frame; false if slot1 is empty
```

| Function | Returns | |
|---|---|---|
| `Game.SaveGame(slot, [title])` | | Saves the game into `slot` at the end of this frame, replacing what was there. `title` is shown in save lists; left out, it is the level's name. |
| `Game.LoadGame(slot)` | boolean | Loads the game saved in `slot` at the end of this frame. `false`, and nothing happens, when the slot is empty. |
| `Game.HasSaveGame(slot)` | boolean | Whether anything is saved in `slot`. |
| `Game.DeleteSaveGame(slot)` | boolean | Deletes the saved game in `slot`. `false` if there was none. |
| `Game.GetSaveGame(slot)` | table or `nil` | What the save says about itself (below), without loading it. |
| `Game.GetSaveGames()` | list of tables | Every saved game, newest first. |

A slot is a plain name, like `"slot1"` or `"autosave"`, with the same rules as
[save file names](#file-names). The tables `GetSaveGame` and `GetSaveGames` return have:

| Field | Type | |
|---|---|---|
| `slot` | string | The slot it is in. |
| `title` | string | The title it was saved with, or the level's name. |
| `level` | string | The level it was saved in. |
| `time` | integer | When it was saved, in seconds since 1970. Bigger is newer. |
| `date` | string | That time on the computer's clock, like `"2026-12-10 14:05"`. |

Without code, the **Save Game** and **Load Game** dispatches do the same, with the slot (and the
title) typed in.

### How long saving takes

Saving happens in two steps:

1. **Within the frame**, the game copies the level and reads the state of every script. This is the
   only part that holds the game up.
2. **In the background**, on another thread, that copy becomes the save file while the game carries on.

The first step takes longer the more entities and scripts the level has. Measured in Release builds
on one computer (yours will differ):

| Level | Entities | The game is held up for |
|---|---|---|
| The FPS kit's Level 1 | 237 | about 4 ms |
| A big level | 495 | about 22 ms |

A frame at 60 FPS lasts about 17 ms, so saving in a big level can still drop a frame or two. If that
shows, save at a moment when it doesn't matter: a level's start, a checkpoint, a menu closing.
Scripts that keep big tables add to it, so leave out what can be worked out again after loading.

You never need to wait for the background step:

- From the next frame, `HasSaveGame`, `GetSaveGame` and `GetSaveGames` count the game as saved.
- Loading or deleting a slot that is still being written waits for it by itself.
- Quitting, or stopping Play, waits until the file is on disk.
- If the file can't be written (a full disk, for example), there is an error in the log and the slot
  keeps the save it had before.

`GetSaveGames` is quick right after a save too: the engine remembers what the new save says about
itself and doesn't read the file back.

### What a saved game keeps

- **Every entity and component**, including ones spawned while playing and without the ones
  destroyed: where they are, how fast they move, their health, sprites, flipbook frames, Monster
  AI and Pathfinder state.
- **The map**: floor and ceiling heights, lights, textures, walls, Object States, and doors and
  lifts halfway through moving.
- **Event variables**, the level's and the project's, and the event system's own state: trigger
  counts, timers, waiting dispatches and cooldowns.
- **Every script's state**: public fields, everything else the script set, its top-level `local`
  variables, [`Global`](Global.md), and pending [`Invoke`](Invoke.md)s. Tables keep being
  shared: a table two scripts both hold is still one table after loading.
- The game clock (`GameTime.time`, `timeScale`), the cursor, and the post shaders that were on.

Left out, as Doom leaves them out: sounds that were playing, particles, stains, messages on screen,
and where the music was in its track.

### What loading does

Loading replaces the running level with the saved one, even from another level or the main
menu. Scripts **don't run `Start` again** and **On Start** events don't fire: everything carries on
as it was. Instead each script's [`OnLoadGame`](CallbackFunctions.md#onsavegame--onloadgame) runs,
once all of it is back.

`Saving`'s files aren't part of a saved game, so options and unlocks stay as they are when the
player loads an older save.

### What a script can't save

A function can be saved only when it can be found again by name after loading: a function the
script defines (`function Fire()`, `local function Aim()`), one in a table the script makes when it
loads (`local Actions = { chase = function() ... end }`), one in `Global`, or one of the engine's.
A function made later, like a `function() ... end` written inside `Update` and kept in a variable,
can't be: it is left out of the save with a warning in the log, and after loading that variable
holds what the script's own code gave it.

The same goes for `Invoke`: invoking a named function is saved, invoking an anonymous one isn't.

For anything a script wants to save its own way, use the callbacks:

```lua
function OnSaveGame(data)
    data.combo = combo          -- anything a saved game can hold
end

function OnLoadGame(data)
    combo = data.combo or 0
end
```

### Where saved games are

In the same `Saves` folder as `Saving`'s files, one `<slot>.tsave` file per slot: JSON while playing
in the editor, BSON in the exported game. **Clear Saves** deletes them too.

---

## Examples

### Unlocked levels

```lua
-- Scripts/LevelExit.lua (trigger at the end of a level)
public string nextLevel = "Level2"

function OnTriggerEnter(other)
    if not other.hasPlayerController then return end

    Saving.SaveBool("progress", "unlocked_" .. nextLevel, true)
    Game.LoadLevel(nextLevel)
end
```

```lua
-- In the level select menu
if Saving.LoadBool("progress", "unlocked_Level2") then
    -- show the Level 2 button
end
```

### Best time

```lua
-- Scripts/Finish.lua
function OnTriggerEnter(other)
    if not other.hasPlayerController then return end

    local time = GameTime.time
    local best = Saving.LoadNumber("records", Game.levelName, math.huge)

    if time < best then
        Saving.SaveNumber("records", Game.levelName, time)
        Game.MessageBox.SetMessage("New best time: " .. mathT.Round(time, 2))
    end
end
```

### Checkpoints

```lua
-- Scripts/Checkpoint.lua (trigger)
function OnTriggerEnter(other)
    if not other.hasPlayerController then return end

    Saving.SaveText("slot1", "level", Game.levelName)
    Saving.SaveVector3("slot1", "position", entity.transform.position)
end
```

```lua
-- Scripts/Player.lua: start at the checkpoint, if this level has one.
function Start()
    if Saving.LoadText("slot1", "level") == Game.levelName then
        entity.transform.position = Saving.LoadVector3("slot1", "position")
    end
end
```

### A "New Game" button

```lua
function NewGame()
    Saving.DeleteFile("slot1")
    Game.LoadLevel("Level1")
end
```
