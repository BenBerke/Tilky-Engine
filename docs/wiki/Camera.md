# Camera

**Inspector name:** Camera · **Lua:** `entity.camera` · **Public field type:** `Camera`

The Camera is the eye the game is rendered through. It decides where the view is, which way it
looks and how wide it sees. A level **must** have at least one camera to play. Without one the
level refuses to start, and no scripts run.

The usual setup puts the Camera on the player entity, next to a
[Player Controller](PlayerController.md), which turns it with the mouse. A camera can also sit on
any other entity: a security camera, a cutscene viewpoint, a spectator.

## How it works

### Only one camera renders

A level can contain many cameras, but only **one** is used at a time: the one with **Is Active**
ticked. This counts each Camera component, so an entity with two cameras can only have one of them
active, and only if no other camera in the level is.

- **Ticking a camera's Is Active switches to it** and unticks every other camera, including other
  cameras on the same entity, in the inspector or from a script (`camera.isActive = true`). Is
  Active always shows which camera is in use.
- Unticking the active camera leaves **no** camera active, and nothing is drawn until a script
  ticks one.
- Adding a Camera in the editor ticks it, so it takes over. A Camera added by a script
  (`entity:AddComponent(Component.Camera)`) starts unticked.
- A copied entity's camera starts unticked. The original stays active.

When the level starts:

1. If several cameras were saved ticked, the first one keeps Is Active and the rest are unticked.
2. If no camera has Is Active ticked, the first camera in the level is used.
3. If the level has no camera at all, the level doesn't start.

### Where the camera is

The view is placed at the camera entity's [Transform](Transform.md) position:

- If the **same entity** also has an active [Player Controller](PlayerController.md), the view is
  raised by the controller's **Eye Height**. A player stands with its position at the
  bottom of its collider, so this puts the eye at head height.
- If it is a Player Controller's [Camera Entity](PlayerController.md#camera-entity), the controller moves
  and turns its entity with the player's view.
- Otherwise the view is **exactly** at the Transform position. For a standalone camera, put its
  Transform at the height you want to see from.

The Transform's rotation is only added to `yaw` and `pitch` when the level starts. After that the camera has its own direction.

### Which way it looks

The direction comes from two angles, in degrees:

- **`yaw`** turns left and right around the vertical axis. At `0` the camera looks along **+z**;
  in general it looks along `x = sin(yaw)`, `z = cos(yaw)`.
- **`pitch`** tilts up and down. `0` is level, positive looks up and negative looks down.

From those the engine computes `forward`, a unit `Vector3` pointing where the camera looks:
`(sin(yaw)·cos(pitch), sin(pitch), cos(yaw)·cos(pitch))`. Use it to aim projectiles. For "what am
I looking at", `camera:Raycast()` already shoots from the eye along this direction (see
[Scripting](#scripting)).

On screen, **right** is `(-cos(yaw), 0, sin(yaw))`. At yaw `0` that is **-x**, which is the way
the player strafes with **D**.

While a [Player Controller](PlayerController.md) is active, the mouse changes its own camera's
`yaw` and `pitch` every frame, **but only while that camera is the active one**. When another
entity's camera is active (a cutscene or security camera), the mouse does nothing. The mouse
**adds** to the current angles, so a script can still nudge them (recoil, screen shake) and the
mouse carries on from there.

The audio **listener**, the "ears" for every [Audio Source](AudioSource.md), is at the active
camera, facing where it looks, so you hear from where you see.

### Lens

- **`fov`** is the **vertical** field of view in degrees. The horizontal view follows from the
  window's shape. Bigger values see more but make things look smaller and more stretched at the
  edges. 60 to 100 is the useful range.
- **`nearPlane`** / **`farPlane`** are the closest and furthest distances that get drawn. Anything
  nearer than `nearPlane` or further than `farPlane` is cut off. Keep `nearPlane` small (the default
  0.1 is fine) so walls don't vanish when you press your face against them.
- **`aspectRatio`** is width divided by height. The engine sets it from the window size **every
  frame**, so changing it has no lasting effect.

### View models

[Models](Model.md#hands-and-held-weapons) under the camera with **Draw As View Model** on have two
settings here:

- **View Model FOV** is their own vertical field of view. The world's FOV doesn't change them.
- **View Model Draw Order** is their place in the UI's **Draw Order**. Images and texts with a lower
  number are behind them, and ones with the same or a higher number are in front. At the default
  of `1` they cover UI that is still at `0`. Give menus and the crosshair a higher number.

A post shader that moves the picture (a wobble, say) moves the view models but not the place where
they cover the UI behind them, so their edges can look slightly off there. UI ticked **Affected by Post
Shaders** doesn't have that problem.

Because of the separate FOV, a gun's barrel shows somewhere else on screen than the same point in the
world. `ViewModelToWorld(point)` turns one into the other, for a tracer or smoke that starts at the
muzzle:

```lua
local start = entity.camera:ViewModelToWorld(muzzle.transform.position)
```

### Smooth stepping

When a physics body walks up a step, physics lifts it onto the step in a single frame. Without
smoothing, the view would jump up. With **Smooth Stepping** on, the view moves the way Doom's does:

- **Up a step**, the view starts where it was and rises back to the eye, quickly at first and
  speeding up: a 24-unit step takes about a fifth of a second. Climbing stairs fast, the view is
  never more than half the **Eye Height** below the body (Doom's limit), so it can't fall behind.
- **Down a step**, with the [Player Controller](PlayerController.md)'s **Stay On Steps** on, the body
  goes straight onto the lower step and the view glides down after it, faster the further it is
  behind. With it off nothing is smoothed: as in Doom, the body walks off the edge and falls onto the
  lower step under gravity, and the view goes with it.
- **Landing hard** (falling faster than 8 Doom tics of the level's **Gravity**, about 280 units a
  second at Doom's gravity), the view squats like Doom's: it dips at an eighth of the landing speed,
  never below half the **Eye Height**, then rises back the same way it does after a step up.
- It only applies to a camera whose entity has a [Rigidbody](Rigidbody.md) and a
  [Collider](Collider.md) with a **Step Height** above 0, which is how a player is normally set up.
- **Smoothing Speed** plays that motion faster or slower: `1` is Doom's speed, `2` twice as fast,
  `0.5` half as fast.
- Walking up and down slopes, riding lifts, jumping, falling and teleporting are never smoothed.
  Only steps and hard landings are.

## In the editor

| Field | Lua | Default | Notes |
|---|---|---|---|
| **Is Active** | `isActive` | on | See [Only one camera renders](#only-one-camera-renders). |
| **FOV** | `fov` | `90` | Vertical field of view, degrees. |
| **Aspect Ratio** | `aspectRatio` | `1.75` | Overwritten from the window size while playing. |
| **Near Plane** | `nearPlane` | `0.1` | |
| **Far Plane** | `farPlane` | `32768` | |
| **View Model FOV** | `viewModelFov` | `60` | Vertical, degrees. See [View models](#view-models). |
| **View Model Draw Order** | `viewModelDrawOrder` | `1` | See [View models](#view-models). |
| **Position Offset** | `positionOffset` | `0, 0, 0` | Added to where the view is drawn from, on the world axes. It doesn't turn with the camera. |
| **Rotation Offset** | `rotationOffset` | `0, 0, 0` | Degrees added to where the view looks: X looks up, Y turns (yaw), Z leans to the right. |
| **Smooth Stepping** | | on | Editor only. |
| **Smoothing Speed** | | `1` | Editor only. `1` is Doom's speed. |

`yaw` and `pitch` aren't shown in the inspector. They start at `0` (looking along +z, level) unless
a script sets them.

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Camera is gone. |
| `isActive` | boolean | read/write | Whether this is the camera in use. Setting it to `true` switches to this camera and unticks the others. |
| `yaw` | number | read/write | Degrees, left/right. |
| `pitch` | number | read/write | Degrees, up/down. |
| `fov` | number | read/write | Vertical field of view, degrees. |
| `aspectRatio` | number | read/write | Overwritten every frame. Treat it as read-only. |
| `nearPlane` | number | read/write | |
| `farPlane` | number | read/write | |
| `viewModelFov` | number | read/write | The view models' own vertical field of view, degrees. |
| `viewModelDrawOrder` | integer | read/write | The view models' place in the UI's draw order. |
| `positionOffset` | Vector3 | read/write | Added to the drawn view's position, on the world axes. |
| `rotationOffset` | Vector3 | read/write | Degrees added to the drawn view's direction: `x` up, `y` yaw, `z` leans right. |
| `forward` | Vector3 | read-only | Unit look direction, updated once per rendered frame. |
| `target` | Vector3 | read-only | Not kept up to date. Use `forward`. |

`forward` is updated when the frame is drawn, which happens after scripts run. If you change `yaw`
or `pitch` in `Update` and read `forward` straight away, you get last frame's direction. Compute
it yourself if you need it at once:

```lua
local function Forward(yaw, pitch)
    local y, p = mathT.DegToRad(yaw), mathT.DegToRad(pitch)
    return Vector3(mathT.Sin(y) * mathT.Cos(p), mathT.Sin(p), mathT.Cos(y) * mathT.Cos(p))
end
```

The methods below don't have that delay: they read `yaw` and `pitch` when you call them.

| Method | Returns | Description |
|---|---|---|
| `Raycast([length], [requireCollider], [rayType], [requiredTags], [ignoredTags])` | table or `nil` | Shoots a ray from the eye through the middle of the screen (the crosshair), ignoring the camera's own entity. `length` defaults to `farPlane`, `requireCollider` to `false` and `rayType` to `RayType.General` (see [Ray types](Game.md#ray-types)). `requiredTags` and `ignoredTags` are lists of tag names that choose which entities it can hit (see [Filtering by tag](Game.md#filtering-by-tag)). Returns the same hit table as [`Game.Raycast`](Game.md#raycast), or `nil` on a miss. |
| `GetEyePosition()` | Vector3 | Where the camera sees from: the Transform position, raised by **Eye Height** when the entity has an active Player Controller. For a player's Camera Entity, the player's eye without the view bob. See [Where the camera is](#where-the-camera-is). |
| `ViewModelToWorld(point)` | Vector3 | The world point that shows at the same place on screen as `point` on a view model, just as far away. See [View models](#view-models). |
| `WorldToScreen(point)` | Vector2 or `nil` | Where a world `point` shows up on screen, from `(0, 0)` top-left to `(1, 1)` bottom-right, the same space as UI anchors. Values outside `0`–`1` are off screen. `nil` when the point is behind the camera. |
| `ScreenToRay(x, y)` | Vector3, Vector3 | The ray through a screen point (same `0`–`1` space): returns `origin, direction`, ready for `Game.Raycast`. `ScreenToRay(0.5, 0.5)` is the ray `Raycast` uses. |

Two details:

- The eye is the **body's** eye. When [Smooth stepping](#smooth-stepping) is gliding the view up a
  step, the drawn view is briefly a little lower than `GetEyePosition()`. The Player Controller's
  [view effects](PlayerController.md#view-effects) only change the drawn view too, so `yaw`, `pitch`,
  `fov`, `forward` and `Raycast` don't include them. `WorldToScreen` and `ScreenToRay` do. The same
  goes for **Position Offset** and **Rotation Offset**.
- `Raycast` skips the camera's own entity. That matters most with `requireCollider = false`, where
  every entity without a model counts as its box (`entity.boxSize`), and the eye is inside your own box.

## Examples

### Zoom while holding the right mouse button

```lua
-- Scripts/Camera/Zoom.lua (on the player)
public number zoomFov = 40
public number speed = 10

local normalFov

function Start()
    normalFov = entity.camera.fov
end

function Update()
    local camera = entity.camera
    local wanted = Input.GetMouseButton(Input.MouseRight) and zoomFov or normalFov
    camera.fov = mathT.Lerp(camera.fov, wanted, 1 - mathT.Exp(-speed * GameTime.deltaTime))
end
```

### Screen shake

```lua
-- Scripts/Camera/Shake.lua (on the player)
-- Other scripts call entity:GetScript("Shake"):Shake(strength, seconds).
local strength = 0
local timeLeft = 0
local lastYaw, lastPitch = 0, 0

public function Shake(amount, seconds)
    strength = amount
    timeLeft = seconds
end

function Update()
    local camera = entity.camera

    -- Undo last frame's offset so the shake never drifts the view.
    camera.yaw = camera.yaw - lastYaw
    camera.pitch = camera.pitch - lastPitch
    lastYaw, lastPitch = 0, 0

    if timeLeft <= 0 then return end
    timeLeft = timeLeft - GameTime.deltaTime

    lastYaw = mathT.RandomF(-strength, strength)
    lastPitch = mathT.RandomF(-strength, strength)
    camera.yaw = camera.yaw + lastYaw
    camera.pitch = camera.pitch + lastPitch
end
```

### Shoot whatever is under the crosshair

```lua
-- Scripts/Camera/Shoot.lua (on the player)
public number range = 2000
public number damage = 25

function Update()
    if not Input.GetMouseButtonDown(Input.MouseLeft) then return end

    local hit = entity.camera:Raycast(range, true)
    if hit == nil or hit.entity == nil then return end

    local health = hit.entity:GetScript("Health")
    if health.isValid then health:TakeDamage(damage) end
end
```

### A marker that follows an entity on screen

```lua
-- Scripts/Camera/Marker.lua (on a UI entity with a UITransform and a UISprite)
public Entity player
public Entity target

function Update()
    if player == nil or target == nil or not target.isValid then
        entity.uiSprite.isActive = false
        return
    end

    -- Aim at the target's head, not its feet.
    local point = target.transform.position + Vector3(0, target.boxSize.y, 0)
    local screen = player.camera:WorldToScreen(point)

    entity.uiSprite.isActive = screen ~= nil
    if screen ~= nil then
        entity.uiTransform.anchorMin = screen
        entity.uiTransform.anchorMax = screen
    end
end
```

### Switching cameras

```lua
-- Scripts/Camera/CameraSwitcher.lua
-- Press C to cycle through every entity tagged "camera".
local cameras = {}
local current = 1

function Start()
    for _, e in ipairs(Game.FindEntitiesWithTag("camera")) do
        if e.hasCamera then cameras[#cameras + 1] = e.camera end
    end
end

local function Use(index)
    cameras[index].isActive = true -- unticks every other camera
    current = index
end

function Update()
    if #cameras > 0 and Input.GetKeyDown(Key.C) then
        Use(current % #cameras + 1)
    end
end
```

Switching to a camera on another entity doesn't stop the [Player Controller](PlayerController.md):
WASD still moves the player along the player's own camera, but the mouse no longer looks around.
To freeze the player during a cutscene, also set `playerController.isActive = false`, and turn it
back on when you switch back.

### Security camera that sweeps side to side

```lua
-- Scripts/Camera/Sweep.lua (on an entity with a Camera, placed high on a wall)
public number centerYaw = 0
public number range = 45
public number period = 6

local t = 0

function Start()
    entity.camera.pitch = -20
end

function Update()
    t = t + GameTime.deltaTime
    entity.camera.yaw = centerYaw + mathT.Sin(t / period * mathT.Tau) * range
end
```

More camera effects (FOV kick, head bob) are in
[`docs/scripts/16_camera_effects.md`](../scripts/16_camera_effects.md).
