# Light

**Inspector name:** Light · **Lua:** `entity.light` · **Public field type:** `Light`

A Light shines on the walls, floors, ceilings, sprites and models around it. Its light is added on top of
the sector's own light, so a lamp in a black room lights it up, and a lamp in a bright room makes it
brighter still, up to white.

An entity can have several Lights.

## Quick start

1. Make the sector dark: select it and lower its light.
2. Create an entity in it and add a **Light**.
3. Change **Range** until it covers the room.

## Settings

| Setting | Default | What it does |
|---|---|---|
| **Type** | Point | **Point** shines every way. **Spot** shines in a cone the way the entity faces. |
| **Color** | white | The colour of the light. |
| **Intensity** | 1 | How bright it is. 1 fully lights a surface right beside it in a dark sector. |
| **Range** | 256 | How far it shines, in world units. It fades to nothing at this distance. |
| **Outer Angle** | 60 | Spot only. The width of the whole cone, in degrees. |
| **Inner Angle** | 30 | Spot only. The width of the fully lit middle. From here it fades out to **Outer Angle**. |
| **Cast Shadows** | off | Walls, floors, models and sprites block this light. See [Shadows](#shadows). |
| **Offset** | 0, 32, 0 | Where the light sits, relative to the entity's feet and turned with its rotation. A light at floor height barely lights the floor. |

The checkbox in its header turns it off.

For a look closer to Doom's, set **Light Steps** in World Settings > Rendering: it splits every Light's fade
into that many visible bands.

## Seeing its reach

Select the entity in the Scene view to see an outline in the light's colour: a sphere for a Point, as big as its
**Range**, or the cone of a Spot, with a smaller ring for its **Inner Angle**. It shows for a light that is turned
off too. It follows the **Entity Markers** button, so it can be hidden by walls or turned off with them.

## Where the light goes

Light goes from its own sector through open doorways into the next ones, as far as its range. A closed door
blocks it, and opening the door lets it through at once. In a sector with several floors, a lamp upstairs
doesn't light the floor below, unless the floor between them is see-through.

Without **Cast Shadows**, a Light also lights what is behind a pillar or round a corner in a room it reaches.
A Light doesn't shine through gateways.

## Sprites

You see the side of a sprite that is towards you, so that is the side that is lit. An enemy between you and a
lamp is dark, one with the lamp behind you is bright, and one with the lamp beside it is about a third as bright.
Walk around it and its light changes. A lamp above a sprite, or a torch it carries, lights it from every side.

A sprite with **Static** on is flat, so it is lit like a wall: from beside it gets nothing.

Particles are lit the same from every side.

## Shadows

Turn on **Cast Shadows** and walls, floors, ceilings, models and sprites block the light. It is off by default.

- Each [Model](Model.md) and [Sprite](Sprite.md) has a **Shadow** setting: **Outline** (the default) casts its real
  shape, **Blob** draws a soft dark circle on the floor under it instead, and **None** casts nothing. A Blob needs no
  Light at all.
- Holes in a texture let light through, so a fence or a grate casts its pattern. A see-through wall, floor or
  ceiling lets all of it through.
- The Light's own entity and its parents cast no shadow in it, so a torch isn't darkened by whoever carries it.
- Particles and stains cast none.
- At most **16** Lights cast shadows at once: the ones nearest the camera. The others still shine, without shadows.

**Shadow Edges** (soft or hard) and **Shadow Resolution** are in World Settings > Rendering, for the whole level. See
[Rendering settings](RenderingSettings.md#shadows).

## Cost

Each sector only draws with the lights that reach it, so what counts is how many overlap in one place, not how
many the level has. Short ranges keep that low.

Where a Light reaches is only worked out again when it moves or turns, when its range or angle changes, or when
a door, lift or wall changes near it. Changing its colour or intensity never does, so that is the cheap way to
make it flicker.

A Light that casts shadows costs more. Its shadows are kept and only drawn again when the Light, a surface or
something that casts a shadow changes within its reach, so a still lamp is much cheaper than one with monsters
walking past. A Point draws six directions, a Spot of up to 120 degrees only one.

## From events

**Change Component Field** changes any of its settings, also over time. **Enable / Disable Component** turns it on and off.

## Lua

| Property | Type | |
|---|---|---|
| `isValid` | boolean | Read-only. False once it is gone. |
| `isActive` | boolean | |
| `isSpot` | boolean | True for a Spot, false for a Point. |
| `color` | Vector3 | RGB, each 0..1. |
| `intensity` | number | |
| `range` | number | |
| `innerAngle`, `outerAngle` | number | Degrees. Spot only. |
| `castShadows` | boolean | |
| `offset` | Vector3 | |

```lua
-- A failing lamp. Attach to an entity with a Light.
local base
local timer = 0.0

function Start()
    base = entity.light.intensity
end

function Update()
    timer = timer - GameTime.deltaTime
    if timer > 0.0 then return end

    timer = 0.03 + math.random() * 0.15
    entity.light.intensity = base * (0.3 + math.random() * 0.7)
end
```

More scripts, such as a torch, a flashlight and a searchlight, are in the
[Lighting examples](../scripts/07_lighting.md#the-light-component).

See also: [Material](Material.md) and [Rendering settings](RenderingSettings.md)
