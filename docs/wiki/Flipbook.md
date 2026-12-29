# Flipbook

**Inspector name:** Flipbook · **Lua:** `entity.flipbook` · **Public field type:** `Flipbook`
(the component) and `FlipbookAsset` (a `.fpk` file)

A Flipbook animates a [Sprite](Sprite.md): a walking monster, a burning torch, a spinning coin. On
a UI entity it animates a [UI Sprite](UISprite.md) instead: a blinking icon, an animated
crosshair. The animation itself lives in a **flipbook file** (`.fpk`) that you make in the editor.
The Flipbook component plays that file on one of the entity's sprites. It can also hold a
[list of flipbooks](#several-flipbooks), such as Walk, Attack and Die, and switch between them.

A Flipbook never draws anything itself. While the game runs, it copies the current frame's
textures into the sprite, and the sprite draws them as usual.

## How it works

### Flipbook files (.fpk)

A `.fpk` file is a list of **frames** plus a few playback settings. Many entities can use the same
file: a hundred imps share one `imp_walk.fpk`.

Each frame has:

- a **name**, unique within the file, e.g. `windup`. Scripts use it with `SetFrame` and `GetFrame`.
- **8 textures**, one for each direction, in the same order as the Sprite's slots: N, NE, E, SE, S,
  SW, W, NW.
- an optional **duration** in seconds. `0` uses the file's frames per second.
- an optional **event function**: a script function called when playback reaches the frame. See
  [Frame events](#frame-events).
- optional **dispatches** to run when playback reaches the frame. See
  [Dispatches on a frame](#dispatches-on-a-frame).

The file's settings:

| Setting | Default | |
|---|---|---|
| **Frames per second** | `10` | How long each frame shows, unless it has its own duration. |
| **Loop mode** | Loop | **Once** stops on the last frame. **Loop** starts over. **Ping-pong** plays forward, then backward, and repeats. |
| **Play on start** | on | Starts playing when the level starts, or, for an entity spawned during play (a Spawn Prefab dispatch or `Game.CreateEntity`), when it appears. A script that calls `Play`, `Pause`, `Stop`, `SetFrame` or sets `flipbookFileName` before then decides instead. Off: a script starts it with `Play()`, or a [Play Flipbook](#events-and-dispatches) dispatch does. |

### Several flipbooks

Press **+ Add Flipbook** (or drop a `.fpk` on it) to turn the component into a list. Each flipbook
gets a collapsible row, and scripts play it by its name or its number:

```lua
entity.flipbook:Play("Attack")
entity.flipbook:Play(2) -- the second one from the top
```

Each row has:

| Field | |
|---|---|
| **Name** | What scripts call it. Filled in from the file's name. |
| **Flipbook File** | The `.fpk`. |
| **Loop** | **Same as File**, or a loop mode that replaces the file's here. |
| **Speed** | Times the component's own Speed. |
| **Then Play** | The one that follows when it finishes, e.g. Attack, then Idle. Greyed out unless **Loop** is Once. **Nothing** stays on the last frame. |

**Start With** picks the one shown when the level starts. Drag a row's header to reorder it. During
Play, the name of the one being shown is in the accent colour.

**Use Priority** makes the order matter: while a flipbook that plays **once** is playing, only ones
**higher** in the list can interrupt it. With Die, Attack, Walk, Idle from top to bottom, Walk can't
cut off Attack, but Die can.

- A request that's held off is dropped, not kept for later.
- Looping flipbooks never hold others off, so Walk and Idle switch freely.
- Once it finishes, or after `Stop()` or `Pause()`, anything can play.
- `ForcePlay`, and playing a `.fpk` by its path from a script, ignore priority.

### Directions

A flipbook has no direction setting of its own: it uses the **sprite's** Direction Level. A frame
always stores all 8 textures, but a single-direction sprite only shows slot 0 (N), and a 4-sided
sprite only shows N, E, S and W. See [Sprite: Directions](Sprite.md#directions).

So one file can drive sprites with different direction levels. The Flipbook inspector warns about
frames that are missing a texture the sprite will actually show.

### On UI entities

The same component works on UI entities. Select one in the **UI** panel and use **Add Component >
Flipbook**, or from a script with `entity:AddComponent(Component.Flipbook)`. It animates one of
the entity's UI Sprites, and everything else on this page applies unchanged: same `.fpk` files,
same settings, same frame events, same `entity.flipbook` in Lua.

A UI Sprite shows one picture, so it only uses each frame's **slot 0 (N)**. For a UI flipbook,
fill in N on every frame and leave the rest empty. While it plays, the UI Sprite's `textureIndex`
is overwritten at every frame change.

### Which sprite

An entity can have several Sprites (or UI Sprites). The inspector's **Sprite** dropdown picks the
one this Flipbook animates. **First sprite** (the default) always means whichever sprite is first, even
after you reorder them. An entity can have several Flipbooks, for example one per sprite.

### When it runs

Flipbooks only play in the game. In the editor (the UI panel's canvas too), a sprite
shows its own textures.

Each frame, after every script's `Update`, every Flipbook advances and copies its frame into its
sprite. A `Play()` call in `Update` is visible on the same frame. If the game stalls, playback
catches up by skipping ahead, and **every frame passed still fires its event**.

The sprite's textures are overwritten while the game runs, but never saved: Play mode works on a
copy of the level. A script that sets the sprite's textures itself while a flipbook plays is
overwritten at the next frame change. Call `Stop()` or `Pause()` first.

## Frame events

Type a function name into a frame's **Event function** box, e.g. `Footstep`. When playback reaches
that frame, the engine calls `Footstep` on **every enabled script on the entity** that defines it,
passing the frame's name:

```lua
function Footstep(frameName)
    entity.audioSource:Play()
end
```

- Several frames can call the same function: frames 2 and 6 can both call `Footstep`.
- An event fires when playback **reaches** a frame: at the start of playback, at each step, and
  again each time a loop comes back to it. `SetFrame` jumps without firing.
- If none of the entity's scripts defines the function, a warning is logged once and nothing
  else happens. Check the spelling.
- The name must be a plain Lua name (letters, digits and `_`, not starting with a digit). Lua
  keywords and engine names like `Update` or `Start` are refused. The editor marks a bad name in
  red and won't save until it's fixed.
- An error in the function is reported like any callback error and doesn't stop the animation.
- Don't declare an event function `public`. The event calls it without the hidden handle
  parameter (see [Script: public function](Script.md#calling-functions-public-function)), so
  `frameName` would arrive empty.

### Dispatches on a frame

A frame can also run [dispatches](guide/09-Events-And-Dispatches.md), with no script. Press **Edit**
on the frame, then **+ Call Dispatch**, and pick whose:

| Call | Runs |
|---|---|
| **This entity** | The dispatches with that **Name** on the entity playing the flipbook. |
| **Everything tagged...** | The dispatches with that name on every entity, floor and wall with the tag. |
| **Event tag...** | Every dispatch listening on the event tag. |

- They fire exactly when a frame's event function does (after it, when a frame has both), and stack:
  one frame can have several.
- The entity playing the flipbook is the instigator.
- The names offered come from the open level. A flipbook is shared by many entities, so you can type
  a name that isn't there yet. An entity without a dispatch of that name just ignores the call.

## Events and dispatches

An entity with a Flipbook gets these, so animations can be switched without a script:

| | |
|---|---|
| **Flipbook Finished** (event) | A flipbook that plays **once** got to its end, also when it goes on to its **Then Play**. Pick one from the list, or **Any**. Never fires for one that loops, or that's stopped or interrupted. The entity is the instigator. |
| **Play Flipbook** (dispatch) | Plays one from the list, or **The current one**. Does nothing if it's already playing, unless **Restart** is on. **Force** ignores **Use Priority**. |
| **Stop Flipbook** (dispatch) | Stops and goes back to the first frame. |

- They remember the row, not its name, so renaming and reordering the list is safe.
- When **Use Priority** holds a Play Flipbook off, it counts as not run: its **Next Dispatch** steps
  don't follow.
- With several Flipbook components, **Which** picks the component by its place in the inspector.

For example, a barrel that explodes: **Receive Ray** calls **Play Flipbook** (Explode), a frame of
Explode calls **Play Sound**, and **Flipbook Finished** (Explode) calls **Destroy**.

## In the editor

### Making a flipbook

1. In the Asset Browser, right-click a folder (or empty space) and choose
   **Create > Flipbook (.fpk)**. The new file opens in the flipbook editor.
2. Press **Add Frame** for each picture of the animation.
3. Press **Edit** on a frame and drag a texture from the Asset Browser onto each direction you
   need.
4. Press **Play** to check the timing. The **Direction** buttons pick which side the preview shows,
   also while it plays. A dimmed one has no texture in any frame.
5. **Save** (or Ctrl+S).

Double-clicking a `.fpk` in the Asset Browser opens it. Each file gets its own window, and a `*`
in the title means unsaved changes. Closing a window with unsaved changes asks whether to save.

### The frame list

| Action | How |
|---|---|
| Reorder | Drag a frame onto another one. |
| Rename | Double-click the name, or right-click > **Rename**. Enter keeps it, Escape cancels. |
| Edit textures, event and dispatches | **Edit** opens the frame in its own window. |
| Duplicate, insert, delete | Right-click the frame. |

A frame's event function and dispatches are shown under its name, in red if the function isn't a valid name.

Renaming a frame doesn't update scripts that call `SetFrame` with the old name. They report an
error when they run.

### Renaming and moving files

Renaming or moving a `.fpk` in the Asset Browser updates everything that uses
it in the whole project: every level, prefab and layout, not only the open level. Renaming or moving a texture updates every
`.fpk` under `Assets` that uses it, including ones open in the flipbook editor.

### The Flipbook component

| Field | Lua | Default | Notes |
|---|---|---|---|
| **Flipbook File** | `flipbookFileName` | empty | Path relative to `Assets`, with `.fpk`. Drag a flipbook from the Asset Browser. **Open in Flipbook Editor** opens it. |
| **Loop** | | Same as File | How it plays on this entity. |
| **Speed** | `speed` | `1` | Playback rate. `2` is twice as fast, `0` freezes it. |
| **Sprite** | | First sprite | Which of the entity's sprites to animate. Only shown when there are several. |
| **Play On Start** | | the file's setting | Replaces the file's **Play on start** once you change it. |

With several flipbooks, there are more: see [Several flipbooks](#several-flipbooks).

It warns if the entity has no sprite, a file can't be loaded, or a frame has no texture for a side
the sprite shows.

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Flipbook is gone. |
| `isPlaying` | boolean | read-only | `true` while frames are advancing. `false` when paused, stopped, or a Once flipbook has finished. |
| `flipbookFileName` | string | read/write | The `.fpk` path, e.g. `"Animations/imp_walk.fpk"`. Setting a different file rewinds to its first frame, without changing whether it plays. |
| `speed` | number | read/write | Playback rate, `1` = the file's own timing. `0` or less freezes it. |
| `current` | string | read-only | The name of the flipbook being shown. For one that isn't in the list, its file's name without the folder and `.fpk`. |
| `currentIndex` | integer | read-only | Its place in the list, `1` = the top one. `nil` when it isn't in the list. |

| Method | Description |
|---|---|
| `Play()` | Plays the current file. Resumes from the current frame. A finished Once flipbook starts over. |
| `Play(name)`, `Play(number)` | Plays that flipbook from the [list](#several-flipbooks). Does nothing if it's already playing. Returns `false` if one with priority held it off, or there's no such flipbook. |
| `ForcePlay(name)` | Like `Play`, but ignores priority. |
| `IsPlaying(name)` | Whether that flipbook is the one playing. Also takes a number or a path. |
| `Play(file)` | Plays `file`, a `.fpk` path, whatever the priority. Does nothing if `file` is already playing, so it's safe to call every frame. A different file starts from its first frame. |
| `Play(file, true)` | Plays `file` from its first frame, even if it's already playing. Works with a name or number too. |
| `Pause()` | Stops advancing and keeps the current frame. |
| `Resume()` | Continues from the current frame. |
| `Stop()` | Stops and rewinds to the first frame, which the sprite then shows. |
| `SetFrame(name)` | Jumps to the frame called `name`, without firing its event. An unknown name is reported in the console (with the script's file and line) and changes nothing. |
| `GetFrame()` | The name of the frame being shown. `""` if there's no file. |

A `FlipbookAsset` public field holds the file's path as a string, so it can go straight into
`Play`:

```lua
public FlipbookAsset walkAnim = nil
-- walkAnim is "Animations/imp_walk.fpk", or "" if nothing is picked
```

## Examples

### Walk and idle

```lua
-- Scripts/Flipbooks/WalkIdle.lua
-- Entity with a Sprite, a Flipbook and a Rigidbody.
public FlipbookAsset idleAnim = nil
public FlipbookAsset walkAnim = nil

function Update()
    local velocity = entity.rigidbody.velocity
    local moving = velocity.x * velocity.x + velocity.z * velocity.z > 1

    -- Play does nothing when that file is already playing, so this is
    -- safe every frame.
    if moving then entity.flipbook:Play(walkAnim) else entity.flipbook:Play(idleAnim) end
end
```

### Footsteps from frame events

```lua
-- Scripts/Flipbooks/Footsteps.lua
-- In the walk flipbook, set the Event function of the frames where a foot
-- lands to "Footstep".
public number pitchVariation = 0.1

function Footstep(frameName)
    local audio = entity.audioSource
    if audio == nil then return end

    audio.pitch = mathT.RandomF(1 - pitchVariation, 1 + pitchVariation)
    audio:Play()
end
```

### Attack that deals damage on one frame

```lua
-- Scripts/Flipbooks/Attack.lua
-- attackAnim is a Once flipbook. Its "strike" frame calls DealDamage.
-- The target needs the Health script from docs/scripts/10_health_and_damage.md.
public FlipbookAsset attackAnim = nil
public FlipbookAsset idleAnim = nil
public Entity target = nil
public number damage = 10

local attacking = false

function StartAttack()
    attacking = true
    entity.flipbook:Play(attackAnim, true)
end

function DealDamage(frameName)
    if target ~= nil then target:GetScript("Health"):TakeDamage(damage) end
end

function Update()
    -- A Once flipbook stops on its last frame.
    if attacking and not entity.flipbook.isPlaying then
        attacking = false
        entity.flipbook:Play(idleAnim)
    end
end
```

### Show a frame for a state

```lua
-- Scripts/Flipbooks/Lever.lua
-- A flipbook with two frames named "off" and "on", Play on start turned off.
public bool isOn = false

function Start()
    entity.flipbook:SetFrame(isOn and "on" or "off")
end

function Toggle()
    isOn = not isOn
    entity.flipbook:SetFrame(isOn and "on" or "off")
end
```
