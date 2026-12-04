# Player Controller

**Inspector name:** Player Controller · **Lua:** `entity.playerController` · **Public field type:** `PlayerController`

The Player Controller is built-in first-person movement: WASD to walk, the mouse to look, Space to
jump. Add it to your player entity and you have a playable character without writing any code.
Everything it does could also be written as a Lua script. It's there so you don't have to.

## Setting up a player

The player entity needs:

| Component | Why |
|---|---|
| [Transform](Transform.md) | Where the player is. |
| [Rigidbody](Rigidbody.md) | **Required.** The controller moves the player by setting the Rigidbody's velocity. Without one the controller is skipped and an error is logged. Leave **Is Static** off. |
| [Collider](Collider.md), Capsule | The player's body: needed to stand on floors, bump into walls and ceilings and climb steps. Keep its offset at `0, 0, 0` so the player's position is at the bottom of the capsule, and make it taller than **Eye Height**. Give it a **Step Height** (e.g. `24`, Doom's) so the player can walk up stairs. |
| [Camera](Camera.md) | What you see through. It is normally on the same entity, so the view sits at **Eye Height** above the player's position. |
| Player Controller | Tick **Is Active**. |

## How it works

### Which controller is used

Only one Player Controller runs: the one with **Is Active** ticked.

- **Ticking a controller's Is Active switches control to it** and unticks every other controller,
  including others on the same entity, in the inspector or from a script
  (`playerController.isActive = true`).
- The camera does **not** switch with it. To see through the new player too, also set its
  `camera.isActive = true`.
- When control leaves a player, its horizontal velocity is set to `0`, so it stops instead of
  sliding on.
- Unticking the active controller leaves none active, which pauses player control.
- Adding a Player Controller in the editor ticks it and its Camera, so it takes over. A copied
  entity's controller starts unticked.
- If several controllers were saved ticked, the first one keeps Is Active when the level starts.

### Movement

Every frame, while it is active:

| Input | Action |
|---|---|
| **W** / **S** | Walk forward / backward. |
| **A** / **D** | Strafe left / right. |
| **Left Shift** + a movement key | Run at **Running Speed** / **Running Strafe Speed**. With **Can Only Run Forwards** ticked, running only works while W is held. |
| **Space** | Jump, if the Rigidbody is on the ground. |
| Mouse | Look around. |

- "Forward" is the direction the player's **own** [Camera](Camera.md) faces (its `yaw`), flattened
  onto the ground, even while another entity's camera is in use. A player without a Camera of its
  own uses the active camera's instead.
- The keys give a **target** horizontal velocity: `speed` (or `runningSpeed`) forward or backward,
  plus `strafeSpeed` (or `runningStrafeSpeed`) sideways, or zero when no movement key is held.
  Like Doom, the two add up rather than being capped, so moving diagonally is faster than either
  alone (Doom's "straferunning").
- Movement works like Doom's thrust and friction. Every frame the Rigidbody's **horizontal**
  velocity closes a share of the gap to the target: after one second the gap has shrunk to
  `e^-Friction` of what it was. The default Friction `3.445` is Doom's (it keeps `0.90625` of its
  velocity every 1/35 s tic). So the player gets half way to full speed in about 0.2 seconds,
  brakes hardest when moving fastest, and an old direction fades as quickly as a stop, which
  makes turning crisp.
- With no movement key held, the player stops dead once slower than Doom's stop speed (1/16 unit
  a tic at Doom's walk, scaled with **Speed**).
- Higher Friction is snappier, lower is more slippery. `1` feels like ice.
- While the Rigidbody isn't grounded, Friction is multiplied by **Air Control**. Below `1` the
  player keeps most of their momentum in the air and can only steer a little. `0` gives no control
  at all until they land, like Doom.
- Other things can push the player sideways (knockback, explosions, conveyor belts): the push is
  added to the velocity, then pulled back toward the target by Friction. A small Friction lets a
  push carry the player further.
- **Vertical** velocity is left alone, apart from jumping. Gravity, falling, jump pads and
  launches all work normally.

### Jumping

Pressing Space sets the Rigidbody's vertical velocity to **Jump Strength**, but only while the
Rigidbody is **grounded** (`rigidbody.isGrounded`). A press shortly before landing still counts:
it is remembered for **Jump Buffer Milliseconds**, and the jump happens as soon as the player
touches down.

How high a jump goes depends on Jump Strength and gravity. Gravity is the level's **Gravity**
setting × the Rigidbody's **Gravity Scale**, 1225 units/s² with the defaults. With the default
Jump Strength of 280, a jump peaks at roughly `280² / (2 × 1225) = 32` units.

### View bob

With **View Bob** ticked, the camera rises and falls while the player walks on the ground, like
Doom's. Its size grows with the square of the horizontal speed, reaching **View Bob Amount**
(Doom's `8` units each way) at **Speed** and above, and it eases in and out when the player starts,
stops, leaves the ground or lands. **View Bob Speed** is how many bobs a second (Doom's `1.75`, one
every 20 tics). Only the drawn view moves: the use ray and the sound listener stay at Eye Height.
`currentEyeHeight` gives the height the camera is drawn from this frame.

Levels saved before View Bob existed load with it off.

### Looking

Moving the mouse turns the player's own camera, **only while it is the active camera** and the
cursor is locked ([`Cursor.lockState`](Input.md#cursor) is `CursorLockMode.Locked`, as it is when
the game starts). While another entity's camera is in use, or a script has freed the cursor for a
menu, the mouse does nothing. Horizontal movement changes `yaw` by
`mouse × Sensitivity X` and vertical movement changes `pitch` by `mouse × Sensitivity Y`. Pitch is
kept between **Min Pitch** and **Max Pitch**. Yaw wraps around to stay within `0..360`, then is
kept between **Min Yaw** and **Max Yaw** (the defaults allow a full turn).

### Sound

The audio **listener**, the "ears" for every [Audio Source](AudioSource.md), follows the active
[Camera](Camera.md), not the controller. When the player's own camera is active, that puts it at
the player's eye position, facing where they look.

## In the editor

| Field | Lua | Default | Notes |
|---|---|---|---|
| **Is Active** | `isActive` | off | Must be ticked for the controller to do anything. |
| **Speed** | `speed` | `291.67` | Walking speed, units per second. Doom's. |
| **Running Speed** | `runningSpeed` | `583.33` | Forward speed while holding Left Shift. Doom's. |
| **Strafe Speed** | `strafeSpeed` | `280` | Sideways walking speed. Doom's. |
| **Running Strafe Speed** | `runningStrafeSpeed` | `466.67` | Sideways speed while holding Left Shift. Doom's. |
| **Can Only Run Forwards** | `canOnlyRunForwards` | off | Running only works while W is held. Levels saved before this setting existed have it ticked. |
| **Always Run** | `alwaysRun` | on | Runs without holding Left Shift; holding it walks. Levels saved before this setting existed have it off. |
| **Can Jump** | `canJump` | on | When off, the jump key does nothing. |
| **Friction** | `friction` | `3.445` | Per second. How quickly the player reaches the keys' velocity, stops and turns. See [Movement](#movement). |
| **Jump Strength** | `jumpPower` | `280` | Upward speed at the start of a jump. |
| **Jump Buffer Milliseconds** | | `5` | How early before landing a jump press is kept. Editor only. |
| **Eye Height** | `eyeHeight` | `41` | Camera height above the player's position. |
| **View Bob** | `viewBob` | on | The camera bobs while walking. See [View bob](#view-bob). |
| **View Bob Amount** | `viewBobAmount` | `8` | Units up and down at full speed. Doom's. |
| **View Bob Speed** | `viewBobSpeed` | `1.75` | Bobs a second. Doom's. |
| **Air Control** | `airControl` | `0.3` | Multiplies Friction while airborne. `1` = full control, `0` = none (Doom). |
| **Sensitivity X** / **Y** | `sensitivityX` / `sensitivityY` | `0.5` | Degrees per mouse unit. |
| **Min Pitch** / **Max Pitch** | | `-89` / `89` | Editor only. |
| **Min Yaw** / **Max Yaw** | | `0` / `360` | Editor only. |

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Player Controller is gone. |
| `isActive` | boolean | read/write | `true` switches control to this controller and unticks the others. `false` pauses movement and mouse look. |
| `speed` | number | read/write | |
| `runningSpeed` | number | read/write | |
| `jumpPower` | number | read/write | |
| `eyeHeight` | number | read/write | Takes effect on the next frame. |
| `viewBob` | boolean | read/write | |
| `viewBobAmount` | number | read/write | |
| `viewBobSpeed` | number | read/write | |
| `strafeSpeed` | number | read/write | |
| `runningStrafeSpeed` | number | read/write | |
| `canOnlyRunForwards` | boolean | read/write | |
| `alwaysRun` | boolean | read/write | `true` runs without the run key; holding it walks. |
| `canJump` | boolean | read/write | `false` makes the jump key do nothing. |
| `friction` | number | read/write | Per second. |
| `airControl` | number | read/write | Multiplier while airborne. |
| `sensitivityX` | number | read/write | |
| `sensitivityY` | number | read/write | |
| `currentSpeed` | number | read-only | `speed` or `runningSpeed`, whichever was used this frame. |
| `acceleration`, `deceleration` | number | | Removed: movement uses `friction` now. Kept so old scripts still run; they read `0` and writing does nothing. |
| `velocity` | Vector3 | read-only | Always `0,0,0`. Read `entity.rigidbody.velocity` for the real velocity. |
| `currentEyeHeight` | number | read-only | `eyeHeight` plus this frame's view bob. |

Whatever you aim "from the player's eyes" (raycasts, projectiles) should start at
`transform.position.y + playerController.eyeHeight`, not at the Transform position.

## Examples

### Crouch

```lua
-- Scripts/Player/Crouch.lua (on the player)
public number crouchEyeHeight = 24
public number crouchSpeed = 100

local standEye, standSpeed

function Start()
    local pc = entity.playerController
    standEye, standSpeed = pc.eyeHeight, pc.speed
end

function Update()
    local pc = entity.playerController
    local crouching = Input.GetKey(Key.LCtrl)

    local wantedEye = crouching and crouchEyeHeight or standEye
    pc.eyeHeight = mathT.MoveTowards(pc.eyeHeight, wantedEye, 160 * GameTime.deltaTime)
    pc.speed = crouching and crouchSpeed or standSpeed
end
```

### Double jump

```lua
-- Scripts/Player/DoubleJump.lua (on the player)
public number airJumpPower = 90

local usedAirJump = false

function Update()
    local body = entity.rigidbody

    if body.isGrounded then
        usedAirJump = false
        return
    end

    -- The controller already handles the jump from the ground; this adds one in the air.
    if Input.GetKeyDown(Key.Space) and not usedAirJump then
        usedAirJump = true
        local v = body.velocity
        body.velocity = Vector3(v.x, airJumpPower, v.z)
    end
end
```

### Freeze the player during a cutscene

```lua
-- Scripts/Cutscene.lua (on the player)
-- Other scripts call player:GetScript("Cutscene"):Play(3)
local timeLeft = 0

public function Play(seconds)
    timeLeft = seconds
    entity.playerController.isActive = false -- also stops the player's walking velocity
end

function Update()
    if timeLeft <= 0 then return end

    timeLeft = timeLeft - GameTime.deltaTime
    if timeLeft <= 0 then entity.playerController.isActive = true end
end
```

### Speed zone

```lua
-- Scripts/Player/SpeedZone.lua (on the player)
-- Walk faster in sectors tagged "fast".
local baseSpeed

function Start()
    baseSpeed = entity.playerController.speed
end

function OnSectorChange(sector)
    local fast = sector ~= nil and sector:HasTag("fast")
    entity.playerController.speed = fast and baseSpeed * 2 or baseSpeed
end
```

More player scripts (jump pads, sprint stamina and more) are in
[`docs/scripts/03_player.md`](../scripts/03_player.md).
