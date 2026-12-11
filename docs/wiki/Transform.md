# Transform

**Inspector name:** Transform · **Lua:** `entity.transform` · **Public field type:** `Transform`

The Transform says **where an entity is**: its position, rotation and size in the world. Every
world entity gets one when it is created, and almost every other component depends on it. Sprites
and models are drawn at it, physics moves it, audio plays from it, and the camera looks out from
it. [UI entities](Entity.md#world-entities-and-ui-entities) use a [UI Transform](UITransform.md)
instead.

## How it works

### Position is the pivot

`position` is the point the entity's components hang off:

- A sprite is drawn upward from it.
- A [Collider](Collider.md)'s bottom sits at it plus the collider's `offset`. Physics only moves
  `position` to keep the collider out of floors, walls and ceilings.
- The player camera is `eyeHeight` above it.

With the default collider offset of `0, 0, 0`, an entity standing on a floor at height 0 has
`position.y == 0`.

### Sector membership

Every frame, any entity whose Transform changed is assigned to the [sector](Sector.md) that
contains its `(x, z)` position. This drives `entity:GetSector()`, the sector's occupancy lists and
the `OnSectorChange` / `OnEntityEnter` / `OnEntityExit` callbacks. It doesn't matter what moved the
entity: physics, the player controller or a script.

`relativeHeight` is the height of the entity's base collider's bottom above the current floor (the
base collider is its lowest active, non-trigger collider). Physics keeps it up to date for entities with
a Rigidbody and a Collider.

### Height Mode

`heightMode` keeps an entity at the floor or ceiling **without a [Rigidbody](Rigidbody.md)**:

| Mode | What it does |
|---|---|
| **Free** | Nothing: the height is whatever `position.y` says. The default. |
| **Floor** | `position.y` is always the height of the floor under it. |
| **Ceiling** | Its top always touches the ceiling above it. The top is its highest active sprite (as tall as it is drawn) or solid collider; with neither, its [box](Entity.md#scripting) height (`entity.boxSize.y`) is used. |

It is applied every frame, so the entity rides lifts, doors and moving floors and snaps straight up
or down steps and ledges. In a sector with stacked floors it uses the floor nearest its feet. It is
also applied live in the editor: dragging the entity or changing a floor height moves it.

- It is applied after scripts, so a script that sets `position.y` is put back the same frame.
- It is ignored while the entity has a Rigidbody (physics decides its height then), while the
  entity is disabled, and outside every sector.

In the inspector it is the **Height Mode** dropdown under the Snap to Wall button, not in the
Transform section.

### Scale

`scale` is a multiplier: `1, 1, 1` (the default) draws everything at its own size, `2, 2, 2`
twice as big. Each component that reads it multiplies its own size:

| Used by | Size at scale 1 | How the scale is used |
|---|---|---|
| [Sprite](Sprite.md) | The picture's pixel size over the project's **Texels Per Unit** (1 by default: a 62 × 58 picture is 62 × 58 units). | `scale.x` multiplies the width, `scale.y` the height. `scale.z` is not used. |
| [Model](Model.md) | 64 units on its longest side. | Multiplies the model on each axis. |
| [Collider](Collider.md) | Its own size, in world units. | Multiplies its size and offset: a radius by `scale.x`, a capsule's height by `scale.y`, a box on each axis. See [Size and scale](Collider.md#size-and-scale). |
| Rays without `requireCollider` | The entity's box, see `entity.boxSize` in [Entity](Entity.md#scripting). | |

On the 2D map, the entity's square is 16 units across times `scale.x` by `scale.z` (**User
Settings > Entity Square Size** changes the 16). Sprites and colliders don't change it: the
collider outlines show a collider's real size.

Projects saved by engine 2.2.x and older used the scale as a size in units (the old default was
`64, 64, 64`). They are converted when opened, so nothing changes size, and saved the new way.
Scripts that read or write `transform.scale` as a size need changing by hand: use
`entity.sprite.size` or `entity.boxSize` for an entity's size.

### Rotation

`rotation` is a quaternion. The inspector shows it as X/Y/Z angles in degrees. From Lua it is a
`Vector4` `(x, y, z, w)`.

An entity **faces its local +Z**. With rotation `0, 0, 0` it faces +Z on the map, and rotation Y
turns it left and right the same way as camera `yaw`, so Y `90` faces +X. The rotation is used by:

- [Models](Model.md) and **static** [sprites](Sprite.md), which turn with it fully.
- 4- and 8-direction [sprites](Sprite.md#directions), which use the facing flattened onto
  the map to pick which of their images you see.
- The [Audio Source's](AudioSource.md#sound-cone) sound cone, which points along the facing,
  tilted up or down too.

It does not move the camera. The camera has its own `yaw` and `pitch` (see [Camera](Camera.md)).

### Parenting

An entity with a parent ([Entity parenting](Entity.md#parenting)) still has its world
`position`, `rotation` and `scale` here: everything reads those. The engine keeps them following
the parent every frame. `localPosition`, `localRotation` and `localScale` are the same values
measured from the parent; writing them places the entity relative to it at once.

```lua
-- A turret on a tank: 20 units above and 10 in front of it, whichever way the tank faces.
function Start()
    entity:SetParent(Game.FindEntity("Tank"))
    entity.transform.localPosition = Vector3(0, 20, 10)
end
```

## In the editor

| Field | Lua | Default | Notes |
|---|---|---|---|
| **Position** (X, Y, Z) | `position` | `0, 0, 0` | World position of the entity's pivot. |
| **Rotation** (X, Y, Z) | `rotation` | `0, 0, 0` | Degrees in the inspector, a quaternion in Lua. |
| **Scale** (X, Y, Z) | `scale` | `1, 1, 1` | A multiplier. See [Scale](#scale). |
| **Height Mode** | `heightMode` | Free | Under the Snap to Wall button. See [Height Mode](#height-mode). |

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Transform is gone. |
| `position` | Vector3 | read/write | Pivot position. Setting it updates sector membership this frame. |
| `rotation` | Vector4 | read/write | Quaternion `(x, y, z, w)`. Normalised when written. |
| `scale` | Vector3 | read/write | A multiplier, `1` = as authored. See [Scale](#scale). |
| `localPosition` | Vector3 | read/write | Position relative to the parent: turned and scaled with it. The same as `position` without a parent. See [Parenting](#parenting). |
| `localRotation` | Vector4 | read/write | Rotation relative to the parent. The same as `rotation` without a parent. |
| `localScale` | Vector3 | read/write | Scale relative to the parent (multiplied by the parent's). The same as `scale` without a parent. |
| `relativeHeight` | number | read/write | Height of the base collider's bottom above the floor. Physics overwrites it every frame on physics bodies. |
| `heightMode` | HeightMode | read/write | `HeightMode.Free`, `HeightMode.Floor` or `HeightMode.Ceiling`. See [Height Mode](#height-mode). |
| `sectorIndex` | integer | read-only | Internal index of the current sector, `-1` outside the map. Use `entity:GetSector()` instead: it returns the sector itself and survives map edits. |
| `isDirty` | boolean | read/write | Engine flag meaning "moved this frame". You shouldn't need it. |
| `forward` | Vector3 | read-only | Unit vector the entity faces (local +Z), from `rotation`. |
| `right` | Vector3 | read-only | Unit vector to the entity's right, from `rotation`. With rotation `0, 0, 0` it is -X, the same as the camera's screen right at yaw `0`. |
| `up` | Vector3 | read-only | Unit vector out of the top of the entity (local +Y), from `rotation`. |

| Method | Description |
|---|---|
| `AddPosition(offset)` | Moves by a `Vector3` offset. Same as `position = position + offset`. |
| `LookAt(point, [yawOnly])` | Turns so the entity faces a world `Vector3` point. Does nothing if the point is at the entity's position. |
| `LookDirection(direction, [yawOnly])` | Turns so the entity faces along a `Vector3` direction. Does nothing for a zero direction. |
| `DistanceTo(target)` | Straight-line distance to `target`, which is an `Entity` (its position) or a `Vector3` point. |
| `DistanceTo2D(target)` | Like `DistanceTo`, but ignores height: distance across the map. |
| `DirectionTo(target)` | Unit `Vector3` pointing at `target`. Zero if the target is exactly at this position. |
| `DirectionTo2D(target)` | Like `DirectionTo`, but flat (`y` is `0`). Good for `LookDirection` and walking along the ground. |

Passing an `Entity` that has no Transform (a UI entity) to `DistanceTo` and the others raises an
error.

`yawOnly` defaults to `true`: the entity only turns left and right, and the height of the point or
direction is ignored. Pass `false` to tilt up and down as well (never any roll). Upright things
such as sprites and characters usually want the default.

You can change one component directly: `entity.transform.position.x = 5` moves the entity. A
vector stored in a variable is a copy, so assign it back when you've changed it:

```lua
local p = entity.transform.position
p.x = 5                                 -- only changes p
entity.transform.position = p           -- moves the entity
```

### Moving things that have a Rigidbody

Setting `position` teleports the entity. On an entity with a [Rigidbody](Rigidbody.md) that is fine
for teleports and respawns. For normal movement, set the Rigidbody's `velocity` so physics can do
the moving and stop it at walls. A position set by a script is not checked against walls until
physics runs later in the frame, and a big jump can pass straight through a thin wall.

### Rotation helpers

[`mathT`](mathT.md#quaternions) has the quaternion functions. Angles are in degrees, the same as
the inspector:

```lua
-- Face +X (rotation Y 90 in the inspector).
entity.transform.rotation = mathT.QuaternionFromEuler(0, 90, 0)

-- Read the angles back.
local angles = mathT.QuaternionToEuler(entity.transform.rotation)

-- Turn a further 45 degrees to the left (positive Y turns from +Z toward +X).
local turn = mathT.QuaternionAngleAxis(Vector3(0, 1, 0), 45)
entity.transform.rotation = mathT.QuaternionMultiply(turn, entity.transform.rotation)

-- The direction the entity faces, as a unit Vector3.
local facing = entity.transform.forward
```

## Examples

### Bob up and down, and spin

```lua
-- Scripts/Movement/BobAndSpin.lua (pickup with a Model)
public number bobHeight = 4
public number bobSpeed = 0.5
public number spinSpeed = 90

local base
local t = 0

function Start()
    base = entity.transform.position
end

function Update()
    t = t + GameTime.deltaTime

    local y = base.y + (mathT.Sin(t * bobSpeed * mathT.Tau) + 1) * 0.5 * bobHeight
    entity.transform.position = Vector3(base.x, y, base.z)

    entity.transform.rotation = mathT.QuaternionFromEuler(0, t * spinSpeed, 0)
end
```

### Patrol between two points

```lua
-- Scripts/Movement/Patrol.lua (no Rigidbody needed)
public Vector3 pointA = Vector3(0, 0, 0)
public Vector3 pointB = Vector3(128, 0, 0)
public number speed = 30

local target

function Start()
    entity.transform.position = pointA
    target = pointB
end

function Update()
    local here = entity.transform.position
    local moved = mathT.Vector3MoveTowards(here, target, speed * GameTime.deltaTime)
    entity.transform.position = moved

    -- Face the way we're walking (for 4/8-direction sprites).
    entity.transform:LookAt(target)

    if mathT.Vector3Distance(moved, target) < 0.01 then
        target = (target == pointB) and pointA or pointB
    end
end
```

### Chase the player when they come close

```lua
-- Scripts/Movement/Chase.lua (enemy with a Rigidbody)
public Entity player
public number sightRange = 300
public number speed = 40

function Update()
    if player == nil or not player.isValid then return end

    local t = entity.transform
    local rb = entity.rigidbody
    local v = rb.velocity

    if t:DistanceTo2D(player) > sightRange then
        rb.velocity = Vector3(0, v.y, 0)
        return
    end

    local dir = t:DirectionTo2D(player)
    t:LookDirection(dir)
    rb.velocity = Vector3(dir.x * speed, v.y, dir.z * speed)
end
```

### Keep an entity on the floor

```lua
-- Scripts/Movement/SnapToFloor.lua
-- For entities without a Rigidbody that are moved by script over sloped or stepped floors.
function Update()
    local sector = entity:GetSector()
    if sector == nil then return end

    local p = entity.transform.position
    entity.transform.position = Vector3(p.x, sector:GetFloorHeightAt(p), p.z)
end
```
