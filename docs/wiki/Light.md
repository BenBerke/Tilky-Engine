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
| **Offset** | 0, 32, 0 | Where the light sits, relative to the entity's feet and turned with its rotation. A light at floor height barely lights the floor. |

The checkbox in its header turns it off.

For a look closer to Doom's, set **Light Steps** in World Settings > Rendering: it splits every Light's fade
into that many visible bands.

## Where the light goes

Light goes from its own sector through open doorways into the next ones, as far as its range. A closed door
blocks it, and opening the door lets it through at once. In a sector with several floors, a lamp upstairs
doesn't light the floor below, unless the floor between them is see-through.

A Light **casts no shadows**. In a room it reaches, it also lights what is behind a pillar or round a corner.
It doesn't shine through gateways either.

## Cost

Each sector only draws with the lights that reach it, so what counts is how many overlap in one place, not how
many the level has. Short ranges keep that low.

Where a Light reaches is only worked out again when it moves or turns, when its range or angle changes, or when
a door, lift or wall changes near it. Changing its colour or intensity never does, so that is the cheap way to
make it flicker.

## From events

**Set Field** changes any of its settings, also over time. **Set Component** turns it on and off.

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

See also: [Rendering settings](RenderingSettings.md)
