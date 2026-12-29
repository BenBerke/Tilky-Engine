# Sector API

A sector is an area of the map with its own floor, ceiling and light: a room, a step, a pool. This page has the
editor features that belong to sectors and everything a script can do with one.

## Getting a sector

| Where from | How |
|---|---|
| A script attached to the sector | the global `sector` |
| A public field | `public Sector door` |
| A point in the map  | `Game.GetSectorAt(position)` |
| An entity  | `entity:GetSector()` |
| A raycast hit | `hit.sector` |
| A neighbour | `sector:GetNeighbor(i)` |

## Conventions

- **Indices are 1-based**: floors, vertices, walls, entities, neighbours and tags.
- **Map space.** A `Vector2` position is `(x, z)` on the map: `.x` is world x and `.y` is world z.
  Functions that take a position accept a `Vector3` too and use only its `x` and `z`.
- **`floorIndex`** picks one floor/ceiling interval of a multi-storey sector. Most sectors have
  only one, `1`. When it's optional, it defaults to `1`.
- **Bad arguments raise a Lua error.** Examples: a floor index out of range, a speed of 0 or a
  negative time. Wrap the call in `pcall` if the values come from somewhere you don't control.
- **Every sector handle stays safe.** If the sector no longer exists, `isValid` is `false` and any
  other call raises an error.

---

## Game.GetSectorAt

```lua
Game.GetSectorAt(position) -> Sector?
```

| Parameter | Type | |
|---|---|---|
| `position` | `Vector2` or `Vector3` | Map position. Height is ignored. |

Returns the sector containing `position`, or `nil` if the point is outside every sector. It uses
the same lookup that decides which sector an entity is in (see [Occupancy](#occupancy)).

```lua
local here = Game.GetSectorAt(entity.transform.position)
if here ~= nil and here:HasTag("water") then Debug.Print("splash") end
```

## entity:GetSector

```lua
entity:GetSector() -> Sector?
```

Returns the sector the entity is standing in. It returns `nil` if the entity is outside the map
or has no Transform (UI entities, for example). This is the same membership `ContainsEntity` and
`OnEntityEnter` use.

## OnSectorChange

A callback you **define** in a script attached to an entity. The engine calls it when that entity
ends up in a different sector.

```lua
function OnSectorChange(sector) end
```

| Parameter | Type | |
|---|---|---|
| `sector` | `Sector?` | The sector the entity is in now, or `nil` if it left the map. |

- It fires at the end of the frame the entity crossed over, right after the sectors'
  `OnEntityExit` / `OnEntityEnter`.
- The sector the entity starts the level in does not count as a change.
- It only runs on **entity** scripts, and only while the script is enabled. On a sector script it
  is ignored. `OnSectorChange` is a reserved name, so you can't use it for a public field.

```lua
function OnSectorChange(sector)
    if sector ~= nil and sector:HasTag("water") then Debug.Print(entity.name .. " is swimming") end
end
```

---

## Properties

| Property | Type | | Notes |
|---|---|---|---|
| `id` | integer | read-only | Stable sector ID (the `#` number in the editor). |
| `isValid` | boolean | read-only | `false` once the sector no longer exists. |
| `name` | string | read/write | Set in the sector inspector. Empty if unnamed. |
| `floorHeight` | number | read/write | Floor height of floor 1. Same as `GetFloor(1).floorHeight`. |
| `light` | Vector3 | read/write | Light colour, 0-255 per channel. Changes reach child sectors. Setting it cancels a running `FadeLight`. |
| `floorCount` | integer | read-only | Number of floor/ceiling intervals. |
| `vertexCount` | integer | read-only | |
| `wallCount` | integer | read-only | |
| `entityCount` | integer | read-only | Entities inside right now. Same as `CountEntities()`. |
| `neighborCount` | integer | read-only | |
| `tagCount` | integer | read-only | Tags are set in the editor; scripts can't add or remove them. |

---

## Occupancy

### How "inside" is decided

- An entity is inside the sector that contains its `(x, z)` position. **Height is ignored**, so
  on a multi-storey sector every storey counts as the same sector.
- An entity is inside **exactly one** sector: the innermost one. An entity standing on a pillar
  or platform that is a child sector is inside the child, **not** the parent.
- Entities without a Transform are never inside a sector.
- Membership updates every frame for every entity that moved, whether a Rigidbody, the player
  controller or a script moved it.

### ContainsEntity

```lua
sector:ContainsEntity(entity) -> boolean
```

| Parameter | Type | |
|---|---|---|
| `entity` | `Entity` | The entity to look for. |

Returns `true` if `entity` is inside this sector.

```lua
public Entity player = nil

function Update()
    if sector:ContainsEntity(player) then sector:FadeLight(Vector3(255, 80, 80), 0.5) end
end
```

### ContainsEntityWithTag 

```lua
sector:ContainsEntityWithTag(tag) -> boolean
```

| Parameter | Type | |
|---|---|---|
| `tag` | string | Tag name, as created in Project Settings. |

Returns `true` if at least one entity inside this sector has `tag`. An unknown tag returns
`false`.

```lua
if not sector:ContainsEntityWithTag("enemy") then OpenExitDoor() end
```

### GetEntities 

```lua
sector:GetEntities() -> Entity[]
```

Every entity inside this sector, as a Lua list. The order isn't meaningful.

### GetEntitiesWithTag 

```lua
sector:GetEntitiesWithTag(tag) -> Entity[]
```

Every entity inside this sector that has `tag`.

```lua
for _, e in ipairs(sector:GetEntitiesWithTag("burnable")) do
    e:GetScript("Health"):TakeDamage(5)
end
```

### CountEntities 

```lua
sector:CountEntities() -> integer
sector:CountEntities(tag) -> integer
```

| Parameter | Type | |
|---|---|---|
| `tag` | string, optional | Count only entities with this tag. |

The number of entities inside, or only those with `tag`.

### IsEmpty 

```lua
sector:IsEmpty() -> boolean
```

Returns `true` if no entity is inside this sector.

### GetEntity

```lua
sector:GetEntity(index) -> Entity
```

The `index`-th entity inside (1-based, up to `entityCount`). This is the old way to walk the list.
`GetEntities()` is usually simpler.

### OnEntityEnter / OnEntityExit 

These are callbacks. You **define** them in a script attached to a sector and the engine calls
them.

```lua
function OnEntityEnter(entity) end
function OnEntityExit(entity) end
```

| Parameter | Type | |
|---|---|---|
| `entity` | `Entity` | The entity that came in or went out. |

- They fire once, at the end of the frame the entity crossed the boundary, after all movement and
  physics for that frame.
- Entities already inside when the level starts **do not** trigger `OnEntityEnter`. Use
  `sector:GetEntities()` in `Start` if you need them.
- Moving from one sector to another fires the old sector's `OnEntityExit` first, then the new
  sector's `OnEntityEnter`.
- An entity that is destroyed while inside, or that leaves the map entirely, also fires
  `OnEntityExit`. After a destroy, `entity.isValid` is `false`, so check it before using the
  entity.
- They only run on **sector** scripts, and only while the script is enabled. On an entity script
  they are ignored.
- `OnEntityEnter` and `OnEntityExit` are reserved names: you can't use them for public fields.

```lua
-- Trap room: slam the door behind the player, reopen it when the room is clear.
public Sector door = nil

function OnEntityEnter(entity)
    if entity.hasPlayerController then door:MoveCeilingToFloor(1, 200) end
end

function OnEntityExit(entity)
    if sector:CountEntities("enemy") == 0 then door:MoveFloorToCeiling(1, 60) end
end
```

---

## Floors

### Make Door

In the editor, every floor of the sector inspector has **Make Door...** in the **⋮** menu on its header. It opens a small
window that asks for a **Lip**, a **Wait** (seconds) and four textures, then turns that floor into
a door you open with Use. The textures start from Project Settings > **Default Assets** (Default
Door / Door Track / Door Ceiling / Door Floor Texture); drag one from the Asset Browser onto a box
to change it, and an empty box leaves that part as it is:

- **Door**: the Top texture of every wall with another sector behind it.
- **Track**: the Top texture of every one-sided wall (the sides the door slides in).
- **Ceiling** and **Floor**: that floor's ceiling and floor textures.

It shuts the door (the floor's ceiling drops to its floor height), sets the Top texture's
[Anchor](Wall.md#anchor) of every one-sided wall to **World**, so the track stays still while the
door moves, and adds:

- A new event tag, `Door <sector name>` (`Door 2`, ... when taken; `Door #<id>` for an unnamed
  sector), in Project Settings > **Event Tags**.
- A **Receive Ray** event on every wall with another sector behind it (the door itself, not the
  one-sided track walls): Interact rays (the
  [Player Controller](PlayerController.md)'s Use key) from entities tagged **Player**.
- A **Door** dispatch on the sector for that floor: the ceiling opens to the lowest neighbouring
  ceiling minus the lip, waits, then closes. Using it while it closes reopens it. The dispatch
  has an **Open Sound** and a **Close Sound** (empty at first), played from the sector when the
  door starts opening or closing, with their **Gain** and **Pitch**.

Everything it adds is an ordinary event and dispatch, editable afterwards, and the whole thing is
one undo step (the new tag stays in the project).

### Tags, events and dispatches are on floors

A sector has no tags, events or dispatches of its own: each floor has them, in its **Tags, Events
and Dispatches** section of the inspector. Levels saved before this load their sector's tags,
events and dispatches onto floor 1. For a one-floor sector nothing changes; on a sector with
several floors, those now only count what's on floor 1.

- A floor's **Enter**, **Exit**, **Stay** and **Grounded** events count only what's on that floor:
  between it and its ceiling. A bridge above a lava pool is another floor, so walking on the bridge
  doesn't fire the pool's events.
- A **Stay** event fires every **Interval** seconds for each entity inside. Each entity has its own
  clock from when it came in, so a visit shorter than the Interval never fires it. Tick **Level Clock**
  to use one clock for the whole level instead: each time it passes a multiple of the Interval, every
  entity inside fires, however long it has been there (how Doom's damaging floors hurt).
- A floor's **Receive Ray** events count only rays that hit that floor or its ceiling.
- A floor's dispatches act on the sector: a Light Effect lights all of it, a Door with its Floor
  field opens that floor. A call to **Self** finds that floor's dispatches. A call to a **Sector**
  (or a Teleport, Door or other dispatch aimed at one) reaches the dispatches of all its floors.
- **Move Finished** events on any floor of the sector hear every floor's moves; their **Floor**
  field picks which one they wait for.
- **Make Door**, **Make Lift** and **Make Teleporter** put their events and dispatches on the floor
  whose button you pressed.
- Entity events that filter by the sector entered (Change Sector, Grounded In Sector) see the
  tags of the floor the entity is on.

Make the hurting part of a pool a floor's own, and a bridge over it stays safe.

### Sector presets

A `.sectorpreset` file holds chosen parts of a sector, to give other sectors the same setup in
one click: a hurting floor, a secret, an exit. The parts are **Events and dispatches**, **Tags**,
**Floor texture and color**, **Ceiling texture and color**, **Light** and **Scripts**. Heights and
the outline are never part of a preset.

- **Save as Preset...** saves the ticked parts to `Assets/Presets/<name>.sectorpreset` and links
  them to it. The **⋮** menu beside the sector's name works on the whole sector; the one on each floor's
  header works on that floor's own layer: its tags, events and dispatches, and its floor
  and ceiling look. A floor has no light or scripts, so those can't be saved from or applied to one.
- **Apply Preset** applies one, the same way: to the whole sector or to that floor, of this sector or
  of every selected sector. Dragging the file from the Asset Browser onto a sector does the same
  (onto a selected sector: the whole selection). A preset with only floor parts goes to the floor:
  the one under the cursor in the Scene, the bottom one on the 2D map. Anything else goes to the
  whole sector. The preset's parts **replace** what was there; parts it doesn't hold are left alone.
- One file works both ways. A sector can follow one preset itself and one per floor. On the whole
  sector, a preset's tags, events and dispatches go to floor 1, unless floor 1 follows a preset of
  its own that holds them. When both the sector's preset and a floor's hold a floor look, the
  floor's wins there.
- Saved from a floor, a preset's dispatches that act on that floor (a Door, a Lift) act on whichever
  floor it's applied to. The preset editor says so.
- A linked sector follows the file. Saving the preset (double-click it to edit) updates every linked
  sector in the open level; other levels catch up when they load.
- Changing a linked sector overrides that part, like a prefab instance: it shows in blue, and
  right-clicking it offers **Revert** and **Apply to Preset**. Each event row (by position), each
  dispatch (by name), the tags, the light, the scripts, and each floor's floor and ceiling look are
  overridden separately. Events and dispatches the sector adds are kept as its own.
- The **Preset** bar (at the top of the inspector, or at the top of a floor for a floor's link) has
  **Open**, **Revert All**, **Apply All**, **Unlink** and the list of overrides.
- Inside a preset, the sector itself becomes whichever sector the preset is on, so calls to that
  sector keep working. Other references to the level (an entity, a wall, another sector) are left
  out when saving, with a warning.
- If the file is deleted, linked sectors keep everything they have.

Lua sees a linked sector as an ordinary sector: the preset only matters in the editor and when a
level loads.

### GetFloor

```lua
sector:GetFloor(floorIndex) -> SectorFloor
```

One floor/ceiling interval. `SectorFloor` has `floorHeight`, `ceilingHeight`, `floorColor`,
`ceilingColor`, `floorTexture` and `ceilingTexture` (all read/write), plus `index`, `isValid`,
`ClearFloorTexture()` and `ClearCeilingTexture()`. Writing a height raises an error if the floor
would reach its ceiling or overlap another interval.

The floor's tags (see [Tags, events and dispatches are on floors](#tags-events-and-dispatches-are-on-floors)):
`floor.tagCount`, `floor:HasTag(tag)` and `floor:GetTag(index)` (1-based).

| More on a `SectorFloor` | Type | |
|---|---|---|
| `floorSky`, `ceilingSky` | boolean | Draws the surface as a sky: its texture wrapped around the camera, unlit. |
| `floorSkyProjection`, `ceilingSkyProjection` | SkyProjection | How the texture is wrapped, while the surface is a sky. |
| `floorPhaseOffset`, `ceilingPhaseOffset` | number | Seconds its animation is ahead of others with the same frames. |
| `state` | integer | **Object State**: a whole number that events can check and **Set Variable** can change. |
| `shaderMask` | integer | `0` to `255`, a label [post shaders](PostShaders.md#shader-mask) read. `0` is none. |
| `maskOnly` | boolean | **Draw Only To Mask**: the floor isn't drawn, it only writes its Shader Mask. |

### GetFloorIndexAt

```lua
sector:GetFloorIndexAt(position) -> number
```

Which floor (1-based) a point is on: the one whose floor-to-ceiling interval holds `position.y`, or
the nearest one when it is between floors. Use it with `HasTag(tag, floorIndex)` and `GetFloorHeightAt(position, floorIndex)`.

```lua
local sector = Game.GetSectorAt(position)
local floor = sector:GetFloorIndexAt(position)
if sector:HasTag("Liquid", floor) then Debug.Print("in the pool, not on the bridge") end
```

Reading `floorTexture` / `ceilingTexture` gives the frame showing right now; writing one replaces
every frame with that one texture. The frame and scroll members are below.

### Animated textures

A floor and a ceiling each have an **Animation** (Loop, Ping-Pong or Once) and a list of **frames**,
each with its own texture, duration, offset, scale, flip and offset per second, set in the sector
inspector under each floor and ceiling. Color and slope stay one per floor or ceiling. They work
exactly like a wall's; see [Wall: Animated textures](Wall.md#animated-textures) for the rules and
the inspector layout.

| Member | Type | Description |
|---|---|---|
| `floorAnimation`, `ceilingAnimation` | TextureAnimation | read/write. `TextureAnimation.Loop`, `PingPong` or `Once`. |
| `floorScrollSpeed`, `ceilingScrollSpeed` | Vector2 | read/write. Offset / Sec, in map units. Reading gives the showing frame's, writing sets every frame's. |
| `GetFloorFrames()`, `GetCeilingFrames()` | table | `{ {texture, duration, offset, scale, flipX, flipY, scrollSpeed}, ... }` |
| `SetFloorFrames(frames)`, `SetCeilingFrames(frames)` | | Replaces the frames and starts from frame 1. Entries are tables with those keys (only `texture` required; a key left out keeps the old frame's value) or texture paths. A bad list raises an error and changes nothing. |
| `AddFloorFrame(texture, duration?)`, `AddCeilingFrame(...)` | | Adds a frame at the end, placed like the last frame. Default duration `0.5`. |
| `ClearFloorFrames()`, `ClearCeilingFrames()` | | Removes every frame. Same as `ClearFloorTexture()` / `ClearCeilingTexture()`. |
| `RestartFloorAnimation()`, `RestartCeilingAnimation()` | | Back to frame 1. The scroll carries on. |

Changes to a parent sector's floor reach its child sectors, like every other `SectorFloor` write.

```lua
-- Scripts/World/Lava.lua (sector script)
-- Bubbling lava that slowly drifts.
public Texture lava1 = nil
public Texture lava2 = nil
public Texture lava3 = nil

function Start()
    local floor = sector:GetFloor(1)
    floor:SetFloorFrames({lava1, lava2, lava3})
    floor.floorAnimation = TextureAnimation.PingPong
    floor.floorScrollSpeed = Vector2(1, 0.5)
end
```

### GetFloorHeightAt 

```lua
sector:GetFloorHeightAt(position) -> number
sector:GetFloorHeightAt(position, floorIndex) -> number
```

| Parameter | Type | |
|---|---|---|
| `position` | `Vector2` or `Vector3` | Map position (x, z). |
| `floorIndex` | integer, optional | Default `1`. |

The floor height at `position`, **including slope**. On a flat floor this is just
`GetFloor(i).floorHeight`. On a sloped one, it's the height where something standing at
`position` would actually be. It uses the same slope math as physics and rendering. Points
outside the sector are extrapolated along the slope.

```lua
local p = Vector2(12, 4)
spawned.transform.position = Vector3(p.x, sector:GetFloorHeightAt(p), p.y)
```

### GetCeilingHeightAt 

```lua
sector:GetCeilingHeightAt(position) -> number
sector:GetCeilingHeightAt(position, floorIndex) -> number
```

Same as `GetFloorHeightAt`, for the ceiling.

---

## Movement

Every move below is **fire-and-forget**. You call it once and the engine moves the surface a bit
each frame until it arrives. No `Update` code is needed.

- Starting a new move on the same surface replaces the old one.
- A floor never passes its ceiling and a ceiling never passes its floor (they stop 0.01 apart).
  Neither passes into the interval above or below.
- Moves pass on to child sectors, the same as an edit in the inspector.
- Every move takes an optional last `collision` argument (a [SectorCollision](#sectorcollision)
  value) that decides what happens when the surface would hit an entity. Leaving it out moves
  through entities.

### SectorCollision

What a moving floor or ceiling does when it would hit an entity's collider. Pass it as the last
argument of any move.

| Value | |
|---|---|
| `SectorCollision.ForceMove` | Moves through entities as if they weren't there. The default. |
| `SectorCollision.Stop` | Stops the move at the last height that fit. The move is over (`IsMoving` turns `false`). |
| `SectorCollision.Retract` | Goes back to the height the move started from, at the same speed. The way back doesn't check for entities. |
| `SectorCollision.DontMove` | Holds still while blocked and carries on once the entity is out of the way. Stays moving the whole time. |

The check is a simple height test, done every frame the surface moves:

- Only entities inside this sector count (see [How "inside" is decided](#how-inside-is-decided)),
  and only their active, non-trigger colliders, in the interval being moved.
- A **ceiling coming down** hits an entity when it would go below the top of its collider.
- A **floor going up** carries entities standing on it, so it only hits one when it would push
  it into the ceiling (the collider no longer fits between floor and ceiling).
- A floor going down or a ceiling going up moves away from entities and is never blocked.

```lua
-- A door that won't close on the player: it bounces back open instead.
sector:MoveCeilingToFloor(1, 80, 0, SectorCollision.Retract)

-- A lift that waits for whoever is stuck under the ceiling to get out of the way.
sector:MoveFloorTo(1, 128, 40, SectorCollision.DontMove)
```

### MoveFloorToCeiling / MoveCeilingToFloor

```lua
sector:MoveFloorToCeiling(floorIndex, speed)
sector:MoveFloorToCeiling(floorIndex, speed, gap)
sector:MoveFloorToCeiling(floorIndex, speed, gap, collision)
sector:MoveCeilingToFloor(floorIndex, speed)
sector:MoveCeilingToFloor(floorIndex, speed, gap)
sector:MoveCeilingToFloor(floorIndex, speed, gap, collision)
```

| Parameter | Type | |
|---|---|---|
| `floorIndex` | integer | Which interval. |
| `speed` | number | Units per second, above 0. |
| `gap` | number, optional | Stop this far short of the opposite surface. Default 0 (really 0.01). Not negative. |
| `collision` | [SectorCollision](#sectorcollision), optional | What to do on hitting an entity. Default `SectorCollision.ForceMove`. Needs `gap` before it. |

Moves the floor up to its ceiling, or the ceiling down to its floor. The target follows the
opposite surface, so it still stops at the right place if that surface is moving too.

### MoveFloorToCeilingOverTime / MoveCeilingToFloorOverTime

```lua
sector:MoveFloorToCeilingOverTime(floorIndex, seconds)
sector:MoveFloorToCeilingOverTime(floorIndex, seconds, gap)
sector:MoveFloorToCeilingOverTime(floorIndex, seconds, gap, collision)
sector:MoveCeilingToFloorOverTime(floorIndex, seconds)
sector:MoveCeilingToFloorOverTime(floorIndex, seconds, gap)
sector:MoveCeilingToFloorOverTime(floorIndex, seconds, gap, collision)
```

The same moves, but arriving after `seconds` (not negative; `0` snaps next frame) instead of at a
set speed. A `SectorCollision.Retract` goes back at the speed the move was given.

### MoveFloorTo / MoveCeilingTo 

```lua
sector:MoveFloorTo(floorIndex, height, speed)
sector:MoveFloorTo(floorIndex, height, speed, collision)
sector:MoveCeilingTo(floorIndex, height, speed)
sector:MoveCeilingTo(floorIndex, height, speed, collision)
```

| Parameter | Type | |
|---|---|---|
| `floorIndex` | integer | Which interval. |
| `height` | number | Absolute world height to move to. Can be above or below the current height. |
| `speed` | number | Units per second, above 0. |
| `collision` | [SectorCollision](#sectorcollision), optional | What to do on hitting an entity. Default `SectorCollision.ForceMove`. |

Moves the floor or ceiling to an exact height, up or down. Use these for multi-stop lifts,
crushers that stop partway and rising water. If `height` is past the opposite surface, the move
stops just short of it.

```lua
-- Three-stop lift.
local stops = {0, 64, 128}
local current = 1

function GoTo(stop)
    current = stop
    sector:MoveFloorTo(1, stops[stop], 40)
end
```

### MoveFloorToOverTime / MoveCeilingToOverTime 

```lua
sector:MoveFloorToOverTime(floorIndex, height, seconds)
sector:MoveFloorToOverTime(floorIndex, height, seconds, collision)
sector:MoveCeilingToOverTime(floorIndex, height, seconds)
sector:MoveCeilingToOverTime(floorIndex, height, seconds, collision)
```

`MoveFloorTo` / `MoveCeilingTo`, arriving after `seconds` (not negative).

### IsMoving

```lua
sector:IsMoving(floorIndex) -> boolean
```

Returns `true` while this interval's floor **or** ceiling is still moving.

### IsFloorMoving / IsCeilingMoving

```lua
sector:IsFloorMoving(floorIndex) -> boolean
sector:IsCeilingMoving(floorIndex) -> boolean
```

The same check for just one surface. For example, a door can wait for its ceiling to finish
opening before starting its close timer:

```lua
local waiting = false

function Open()
    sector:MoveCeilingTo(1, 128, 80)
    waiting = true
end

function Update()
    if waiting and not sector:IsCeilingMoving(1) then
        waiting = false
        -- fully open: start the close timer here
    end
end
```

### StopMoving

```lua
sector:StopMoving(floorIndex)
```

Stops this interval's floor and ceiling where they are.

---

## Light

### FadeLight

```lua
sector:FadeLight(color, seconds)
```

| Parameter | Type | |
|---|---|---|
| `color` | `Vector3` | Target light, 0-255 per channel. |
| `seconds` | number | Fade length. Not negative; `0` snaps next frame. |

Fades `light` from its current value to `color` over `seconds`, in a straight line. It runs by
itself each frame and child sectors follow along. Starting another fade replaces this one, and
setting `sector.light` directly cancels it.

```lua
-- Power cut
sector:FadeLight(Vector3(20, 20, 30), 2.0)
```

### IsLightFading

```lua
sector:IsLightFading() -> boolean
```

Returns `true` while a `FadeLight` is running.

---

## Shape

All shape values are in map space. Child sectors cut out of this one (pillars, islands) are
**not** part of its area.

### GetArea

```lua
sector:GetArea() -> number
```

Floor area in square units.

### GetCenter

```lua
sector:GetCenter() -> Vector2
```

The area-weighted centre, `(x, z)`. For L-shaped or ring-shaped sectors this point can fall
**outside** the sector, like any centroid. Use `RandomPointInside` when you need a point that is
guaranteed to be inside.

### GetBounds

```lua
sector:GetBounds() -> Vector2, Vector2
```

Returns **two** values: the minimum and maximum corner of the sector's bounding rectangle,
`(x, z)`.

```lua
local min, max = sector:GetBounds()
local width, depth = max.x - min.x, max.y - min.y
```

### DistanceToSector

```lua
sector:DistanceToSector(entity) -> number
```

| Parameter | Type | |
|---|---|---|
| `entity` | Entity | Measured from its transform's `x` and `z`. Height is ignored. |

Distance from the entity to the nearest edge of the sector's outline. Returns `0` while the entity
is inside the sector. Child sectors cut out of this one count as **outside**, same as
`ContainsEntity`, and their edges count as part of the outline. Works for a sector of any shape.
Raises an error if the entity has no Transform.

```lua
-- Open a door when the player comes within 64 units of it.
if sector:DistanceToSector(player) <= 64 then
    sector:MoveCeilingToFloor(1, 70, 96)   -- 96 units of headroom
end
```

### DistanceToSectorSquared

```lua
sector:DistanceToSectorSquared(entity) -> number
```

`DistanceToSector` squared, without the square root. Compare it against a squared range when you
only need "is it within range":

```lua
if sector:DistanceToSectorSquared(player) <= range * range then
    -- in range
end
```

### RandomPointInside

```lua
sector:RandomPointInside() -> Vector3
sector:RandomPointInside(floorIndex) -> Vector3
```

| Parameter | Type | |
|---|---|---|
| `floorIndex` | integer, optional | Which floor to stand the point on. Default `1`. |

Returns a random point inside the sector, evenly spread over its area and never inside a child
sector. `y` is the floor height at that spot, slope included, so the point is ready to use as an
entity position. It uses the same generator as `mathT.Random*`, so `mathT.RandomSeed` makes it
repeatable.

```lua
for i = 1, 5 do
    local e = Game.FindEntity("Coin" .. i)
    if e ~= nil then e.transform.position = sector:RandomPointInside() end
end
```

---

## Geometry and links

| Function | Returns | |
|---|---|---|
| `GetVertex(index)` | `Vector2` | Outer boundary corner, 1-based. |
| `GetWall(index)` | `Wall` | A wall on this sector's boundary, 1-based. |
| `GetNeighbor(index)` | `Sector` | A sector sharing a wall with this one, 1-based. |

## Tags

| Function | Returns | |
|---|---|---|
| `HasTag(tag)` | boolean | `true` if any floor of this sector has `tag`. |
| `HasTag(tag, floorIndex)` | boolean | `true` if floor `floorIndex` (1-based) has `tag`. An index past the last floor is an error. |
| `GetTag(index)` | string | The `index`-th of all the floors' tags (no duplicates, floor 1's first), 1-based. |
| `tagCount` | integer | How many different tags the floors have. |

Tags are assigned in the editor. Scripts can read them but not change them. A floor's own tags are
also on [GetFloor](#getfloor).
