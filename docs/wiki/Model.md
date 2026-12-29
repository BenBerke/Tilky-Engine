# Model

**Inspector name:** Model · **Lua:** `entity.model` · **Public field type:** `Model`

A Model draws a 3D mesh at the entity's position: crates, furniture, weapons on a table, a statue.
Unlike a [Sprite](Sprite.md), it's real 3D geometry that looks right from every angle.

## How it works

### File formats

Supported files: **`.glb`, `.gltf`, `.obj`, `.fbx`, `.dae`, `.3ds`, `.ply`, `.stl`**. `.glb` is the
easiest, because textures are packed inside the one file. Put models anywhere under `Assets`, for
example `Assets/Models/crate.glb`.

A model can bring its own textures, either embedded in the file or as separate image files next to
it. The inspector's **Textures & Files** list shows what the model needs, marking each one
**embedded** or **missing**. **Rescan Dependencies** checks again after you've added files.

### Loading

- A file is loaded the first time an entity needs it, then **shared**: a hundred crates using
  `crate.glb` load it once.
- If a file fails to load, the error is logged once and the entity draws nothing. The engine
  doesn't retry that file while running.
- Changing `fileName` from a script swaps the model on the **next frame**. Swapping to a file that
  isn't loaded yet loads it at that moment, which can cause a small hitch the first time.

### Position, rotation and scale

When a model is loaded, the engine **normalises** it, whatever size or origin it had in your
modelling tool:

- it is shrunk or grown so its **longest side is exactly 1 unit**, keeping its proportions;
- it is moved so its **bottom centre** sits at the origin.

Then it is drawn from its [Transform](Transform.md):

- The bottom centre sits at the Transform **position**, the feet, so models stand on the floor
  without any adjustment.
- The Transform's **rotation** turns it.
- The Transform's **scale** multiplies it on each axis. At the default scale of `1, 1, 1` any
  model shows up with its longest side **64 units** long. A crate at `0.25, 0.25, 0.25` is 16
  units across. A tall statue whose longest side is its height becomes 64 units tall.

The units a model was authored in don't matter. Only the Transform scale decides how big it is.

### Several on one entity

An entity can have several Models, all drawn. Each sits at the Transform position plus its
`offset` (turned with the entity's rotation), with the Transform's rotation and scale.
`entity.model` is the first one; `entity:GetComponents(Component.Model)` lists them all. See
[Several components of one type](Entity.md#several-components-of-one-type).

### Lighting

The model's own colours and textures are shaded by the [sector](Sector.md#light)'s light: each
channel is multiplied by `light / 255`. [Lights](Light.md) that reach it are added on top, and it casts
their [shadows](Light.md#shadows). Pixels whose texture alpha is below 0.1 are cut out.

### Hands and held weapons

Tick **Draw As View Model** and the model becomes a view model: the hands or weapon the player sees
in front of them.

1. Give the player a [Camera Entity](PlayerController.md) (or use the entity that has the Camera).
2. Make a child entity of it, and place it a little in front, to the right and below.
3. Add a Model, tick **Draw As View Model**, and add a [Model Animation](ModelAnimation.md) if it moves.

In the game, a view model:

- is drawn over the world, so it never goes into walls;
- uses the camera's own **View Model FOV**, so a wide view or the run FOV doesn't stretch it;
- comes in the UI's draw order, at the camera's **View Model Draw Order**. See
  [View models](Camera.md#view-models);
- is lit by the room the camera is in and the [Lights](Light.md) there, and casts no shadow;
- goes through the [post shaders](PostShaders.md) like the rest of the world. Its entity's
  [Shader Mask](PostShaders.md#shader-mask) tells them which pixels it covers;
- only shows through the camera its entity is a child of (at any depth), and not in 3rd person, not
  through gateways and not while an automap with a solid background is open.

The editor's Scene view shows it as a normal model, so you can select and place it.

`uDepth` in a post shader still has the depth of the world behind a view model.

### Animation

A Model shows its file at rest. To play the animations inside the file, add a
[Model Animation](ModelAnimation.md). Its page starts with a
[step-by-step guide](ModelAnimation.md#add-your-first-animation).

### Collision

A Model has **no** collision of its own. To make a model solid, add a [Collider](Collider.md):

- a Capsule, Sphere or AABB roughly the size of the model, for anything that moves;
- a [Mesh](Collider.md#mesh) for its exact shape, for scenery the player walks on or through.

## In the editor

| Field | Lua | Notes |
|---|---|---|
| **Model File** | `fileName` | Path relative to `Assets`, with extension. Drag a model from the Asset Browser. |
| **Offset** | `offset` | Position relative to the Transform. See [Several on one entity](#several-on-one-entity). |
| **Culling** | `culling` | Which triangles are left out. **Backface** (the default): the ones seen from behind. **Frontface**: the ones seen from the front, so only the inside shows. **Both**: all of them, so the model is invisible but still casts its shadow. **None**: nothing, for thin things like leaves and cloth. |
| **Shadow** | `shadow` | Outline by default: casts its shape away from every [Light](Light.md#shadows) with Cast Shadows on. **Blob** draws a soft dark circle on the floor under it and needs no Light. **None** casts nothing. |
| **Draw As View Model** | `drawAsViewModel` | Off by default. For hands and weapons, see [Hands and held weapons](#hands-and-held-weapons). |
| **Textures & Files** | | What the model depends on. |
| **Rescan Dependencies** | | Looks for missing files again. |

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Model is gone. |
| `fileName` | string | read/write | Model path, e.g. `"Models/crate.glb"`. Empty draws nothing. |
| `offset` | Vector3 | read/write | Position relative to the Transform, turned with its rotation. See [Several on one entity](#several-on-one-entity). |
| `color` | Vector3 | read/write | RGB, each `0..1`, multiplied with the model's own colours and textures. White leaves it as it is. |
| `shadow` | string | read/write | `"none"`, `"blob"` or `"outline"`. |
| `drawAsViewModel` | boolean | read/write | See [Hands and held weapons](#hands-and-held-weapons). |
| `culling` | string | read/write | `"backface"`, `"frontface"`, `"both"` or `"none"`. |

| Method | Description |
|---|---|
| `ClearFileName()` | Empties `fileName`, so nothing is drawn. |

Everything else about how a model looks is set through its [Transform](Transform.md).

## Examples

### Spinning pickup

```lua
-- Scripts/Models/Spin.lua
public number degreesPerSecond = 120

local angle = 0

function Update()
    angle = angle + degreesPerSecond * GameTime.deltaTime
    local half = mathT.DegToRad(angle) * 0.5
    entity.transform.rotation = Vector4(0, mathT.Sin(half), 0, mathT.Cos(half))
end
```

### Breakable object

```lua
-- Scripts/Models/Breakable.lua
-- Swap to a broken model after enough hits: crate:GetScript("Breakable"):Hit()
public string brokenModel = "Models/crate_broken.glb"
public int hitsToBreak = 3

local hits = 0

public function Hit()
    hits = hits + 1
    if hits == hitsToBreak then
        entity.model.fileName = brokenModel
        if entity.collider ~= nil then entity.collider.isActive = false end
    end
end
```

### Pop in with a scale animation

```lua
-- Scripts/Models/PopIn.lua
public number duration = 0.4

local finalScale
local t = 0

function Start()
    finalScale = entity.transform.scale
    entity.transform.scale = Vector3(0, 0, 0)
end

function Update()
    if t >= duration then return end

    t = math.min(t + GameTime.deltaTime, duration)
    local k = mathT.SmoothStep(0, 1, t / duration)
    entity.transform.scale = finalScale * k
end
```
