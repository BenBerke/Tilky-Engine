# Rigidbody

**Inspector name:** Rigidbody · **Lua:** `entity.rigidbody` · **Public field type:** `Rigidbody`

A Rigidbody lets physics move an entity. It holds a **velocity**, and every frame the engine applies
gravity to it and moves the entity by it. The Rigidbody is only the motion: all contact comes from
a [Collider](Collider.md). Without an active Collider the body collides with nothing and falls
through floors (the inspector warns about this). The player needs one, and so does anything that
should fall, be pushed or be launched.

## How it works

Every frame, for every Rigidbody:

1. **Gravity.** If the entity is inside a sector **and** isn't grounded, its vertical velocity is
   reduced by `level gravity × gravityScale × deltaTime`. Standing on the floor, no gravity is
   added.
2. **Friction.** The horizontal velocity (`x` and `z`) is slowed toward zero by `friction` units per
   second, every second. Vertical velocity isn't affected.
3. **Move.** The entity's [Transform](Transform.md) moves by `velocity × deltaTime`.
4. **Collide.** If the entity has an active [Collider](Collider.md) (any shape), physics pushes it
   out of walls, other entities, the floor and the ceiling, removes the velocity going into walls,
   floors and ceilings, and updates `isGrounded`.

On a frame where something moves fast for its size, steps 1 to 4 run several times in smaller
steps (see [Fast bodies](Collider.md#fast-bodies)).

An entity can have several Rigidbodies, but only the **first** one simulates. The others are kept
with their settings and do nothing, and the inspector says so. To switch, drag another one to the
top of the component list, or remove the first one from a script.

### Gravity

The level's **Gravity** (the Physics section of the level settings, default `1225`, Doom's) is multiplied by the
Rigidbody's **Gravity Scale** (default `1`). So a default body falls with an acceleration of
**1225 units/s²**. To make one thing float or fall slowly, lower its Gravity Scale. `0` means no gravity.

Gravity only applies inside a sector and while the body isn't grounded. Only a Collider can ground
a body, so give falling things a collider or they fall through the floor.

### Static bodies

**Is Static** freezes the body: no gravity, and physics never moves it. Other bodies still collide
with it. An entity with a Collider and **no** Rigidbody behaves the same way. Use static bodies for
props that should block the player but never move.

### Grounded

`isGrounded` is `true` when physics found the body resting on a floor this frame (a collider's
bottom within a small distance of a floor no steeper than its **Max Slope**, and not moving away
from it), or when it just climbed a step. On a steeper slope it is `false` and the body slides. The
[Player Controller](PlayerController.md) only jumps when it is `true`. It is recalculated every
frame, so writing it from a script has no lasting effect.

### Mass

**Mass** decides who gives way when two moving bodies overlap. They're pushed apart, and the lighter one
moves more: a body of mass `1` against one of mass `3` takes three quarters of the push. With equal masses
each takes half.

- A mass of `0` (or less) makes a body **immovable** by other bodies. Unlike **Is Static**, it still falls and
  moves by its own velocity.
- A body standing on top of another is held up by it, whatever they weigh.
- Mass doesn't change how fast something falls, and bodies don't pass their speed on when they bump.
- `AddImpulse` divides by the mass, so a heavy body gains less speed. There, a mass of `0` counts as `1`.

## In the editor

| Field | Lua | Default | Notes |
|---|---|---|---|
| **Is Static** | `isStatic` | off | Frozen in place. |
| **Mass** | `mass` | `1` | Who gives way to whom. `0` = other bodies can't push it. See [Mass](#mass). |
| **Gravity Scale** | `gravityScale` | `1` | Multiplies the level's gravity. |
| **Friction** | `friction` | `1` | Horizontal slow-down, units/s per second. |

`velocity` isn't shown in the inspector. It starts at zero.

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Rigidbody is gone. |
| `velocity` | Vector3 | read/write | Units per second. |
| `isGrounded` | boolean | read/write | Resting on a floor this frame. Recalculated by physics every frame. |
| `isStatic` | boolean | read/write | |
| `mass` | number | read/write | Only used by `AddImpulse`. |
| `gravityScale` | number | read/write | |
| `friction` | number | read/write | |

| Method | Description |
|---|---|
| `AddVelocity(v)` | Adds a `Vector3` to the velocity. Every body gets the same change, whatever its mass. |
| `AddImpulse(impulse)` | Adds `impulse / mass` to the velocity, so heavier bodies move less. Good for explosions and knockback that should push a crate further than a boulder. A mass of `0` or less counts as `1`. |
| `Stop()` | Sets the velocity to zero. |

`rigidbody.velocity.y = 50` changes just the vertical speed. A velocity stored in a variable is a
copy, so assign it back after changing it.

On the **player**, the [Player Controller](PlayerController.md#movement) pulls the horizontal
velocity back toward what the movement keys ask for every frame, at its Friction rate, so
horizontal pushes fade out. Vertical changes (jump pads, launches) work
normally.

## Examples

### Jump pad

```lua
-- Scripts/JumpPad.lua (entity with a trigger Collider)
public number launchSpeed = 500   -- about 100 units high with the default gravity

function OnTriggerEnter(other)
    local body = other.rigidbody
    if body == nil then return end

    local v = body.velocity
    body.velocity = Vector3(v.x, launchSpeed, v.z)
end
```

### Explosion

```lua
-- Scripts/Barrel.lua (entity with a Collider)
-- Call barrel:GetScript("Barrel"):Explode() from another script.
public number radius = 96
public number force = 250

public function Explode()
    local center = entity.transform.position

    for _, e in ipairs(Game.GetEntities()) do
        local body = e.rigidbody
        if e.id ~= entity.id and body ~= nil and not body.isStatic then
            local offset = e.transform.position - center
            local distance = offset.length

            if distance < radius and distance > 0.001 then
                local strength = force * (1 - distance / radius)
                body:AddImpulse(offset.normalized * strength + Vector3(0, strength * 0.5, 0))
            end
        end
    end

    entity:Destroy()
end
```

(Against the player only the upward part has an effect, as explained above.)

### Low gravity room

```lua
-- Scripts/LowGravity.lua (on anything with a Rigidbody)
-- Floaty physics in sectors tagged "lowgravity".
public number lowScale = 2

local normalScale

function Start()
    normalScale = entity.rigidbody.gravityScale
end

function OnSectorChange(sector)
    local low = sector ~= nil and sector:HasTag("lowgravity")
    entity.rigidbody.gravityScale = low and lowScale or normalScale
end
```

### Drop a crate when shot

```lua
-- Scripts/HangingCrate.lua (entity with a Collider and a static Rigidbody, placed in the air)
-- Another script calls crate:GetScript("HangingCrate"):Drop()
public function Drop()
    entity.rigidbody.isStatic = false
end
```

A static body floating in the air starts falling as soon as it's made non-static. It lands on the
floor below, because its Collider keeps track of the floor under it.
