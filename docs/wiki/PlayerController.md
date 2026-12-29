# Player Controller

**Inspector name:** Player Controller · **Lua:** `entity.playerController` · **Public field type:** `PlayerController`

The Player Controller is built-in movement for a first-person or [third-person](#third-person)
player: WASD to walk, the mouse to look, Space to jump. Add it to your player entity and you have a playable character without writing any code.
Everything it does could also be written as a Lua script. It's there so you don't have to.

## Setting up a player

The player entity needs:

| Component | Why |
|---|---|
| [Transform](Transform.md) | Where the player is. |
| [Rigidbody](Rigidbody.md) | **Required.** The controller moves the player by setting the Rigidbody's velocity. Without one the controller is skipped and an error is logged. Leave **Is Static** off. |
| [Collider](Collider.md), Capsule | The player's body: needed to stand on floors, bump into walls and ceilings and climb steps. Keep its offset at `0, 0, 0` so the player's position is at the bottom of the capsule, and make it taller than **Eye Height**. Give it a **Step Height** (e.g. `24`, Doom's) so the player can walk up stairs. |
| [Camera](Camera.md) | What you see through. On the same entity, the view sits at **Eye Height** above the player's position. It can also be on [an entity of its own](#camera-entity). |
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

### Camera Entity

Normally the Camera is on the player. The player itself never turns when you look around, so nothing
parented to it can follow the view. With a **Camera Entity**, the Camera is on an entity of its own
that the controller keeps in the player's eye and turns with the view. Everything parented to it
follows too: a flashlight, a gun model, a lamp.

**Create Camera Entity** in the inspector sets it up: it makes an entity called Camera under the
player at Eye Height, moves the player's Camera onto it and fills in the field. Then parent things to
that entity in the Hierarchy. For a flashlight, add a child with a [Light](Light.md) set to Spot.

- **Where you place it is where the eye is.** Its position from the player replaces Eye Height, and
  crouching lowers it. A distance to the side or back turns with the view. For a camera behind the
  player, use [View](#third-person) instead: it goes around the player and avoids walls. In 3rd Person
  the Camera Entity's place is not used, and what is parented to it follows the camera.
- Its Transform is the **drawn** view, with the view bob, smooth steps, tilt and `positionOffset`, so
  a gun under it doesn't shake against the picture. The aim (`yaw`, `pitch`, `camera:Raycast`,
  `GetEyePosition()`, the use ray) doesn't have those.
- Moving or turning it from a script has no effect while it is a Camera Entity. Use `cameraOffset`,
  or the Camera's `yaw` and `pitch`.
- Keep it a child of the player, so deleting, copying, disabling and carrying the player to the next
  level includes it.
- `entity.camera` on the player is `nil` then. Use `entity.playerController.cameraEntity.camera`.

### Third person

Set **View** to **3rd Person** and the player's Camera goes around the player instead of sitting in
their eyes. Everything else works the same, so a game can switch between the two while playing
(`playerController.view = PlayerView.ThirdPerson`).

- The camera looks at a point **Camera Height** above Eye Height, from **Camera Distance** away.
  **Shoulder Offset** moves it to the player's right, or left when negative.
- With **Stop At Walls** ticked, walls, floors, ceilings and solid mesh colliders pull the camera
  in. It moves in at once and eases back out. When it is almost inside the player, the player isn't
  drawn.
- View bob, tilts, side bob, falling and landing effects are for 1st Person and do nothing here. Run FOV
  works in both.
- The use ray and `camera:Raycast` follow the middle of the screen but start at the player, so
  **Use Reach** is counted from the player and nothing between the camera and the player is hit. Shoot
  with `camera:Raycast`, not from `camera:GetEyePosition()`, which is where the camera is.

**Body Faces** is where the player's body points:

- **Camera**: always where the camera looks. The player sidesteps and walks backwards. For shooters.
- **Movement**: where the player walks, turning at **Turn Speed** degrees a second. Standing still, the
  mouse moves the camera around the player. **Speed**, **Running Speed** and **Crouch Speed** count in
  every direction, so Strafe Speed, Running Strafe Speed and Can Only Run Forwards aren't used.

The body is the player's Transform, so everything parented to the player turns with it. In 1st Person the
Transform doesn't turn unless **Turn Body With View** is ticked, and **Hide Own Body** hides the player's own
Sprites and Models from their own camera only: other cameras still see them.

### Animations

Under **Animations**, choose which row of the player's [Flipbook](Flipbook.md) list to play for each
thing they do. **Add Sprite and Flipbook** adds the two components when they are missing. Set the
Sprite's direction level to 8-Sided to draw the player from every side.

| Field | Plays while | Empty plays |
|---|---|---|
| **Idle** | Standing still | Nothing: the Flipbook is left alone |
| **Walk** | Walking | Idle |
| **Run** | Running | Walk |
| **Crouch** | Crouched and still | Idle |
| **Crouch Walk** | Crouched and moving | Crouch, then Walk |
| **Jump** | Rising after a jump | Idle |
| **Fall** | Falling, after a moment in the air | Jump |
| **Interact** | From pressing the use key until it has finished | What the player is doing |

- An Interact flipbook that loops plays for as long as the use key is held.
- A flipbook that a script or dispatch plays and that isn't in these fields (an attack, getting hurt)
  plays to its end when it is a Once flipbook, then these take over again. A looping one is replaced at
  once.
- For a death animation, set `playerController.isActive = false` too, so nothing takes over after it.
- They play in 1st Person too, for other cameras.
- Only the player's first Flipbook is used. Model Animations aren't supported here: play them from a
  script.

### Use key

Pressing **Use Key** casts a ray of **Use Ray Type** from the eye along the view, **Use Reach** long.
It hits walls, floors and entities with a [Collider](Collider.md). Entities without one don't receive
it and don't block it. A trigger Collider counts only when its entity has a Receive Ray event for
that ray type, so a switch on a wall can be pressed without being solid. With the camera behind the player, the reach is
counted from the player.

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

**Coyote Time**, **Air Jumps** and **Variable Jump Height** add to this. All three are off by default:

- **Coyote Time Milliseconds**: a jump still works this long after walking off an edge.
- **Air Jumps**: how many more times the player can jump before landing, each at **Air Jump
  Strength**. `1` is a double jump. A Coyote Time jump doesn't use one up.
- **Variable Jump Height**: letting go of the jump key while rising multiplies the upward speed by
  **Short Jump Multiplier**, once per jump. A jump pad's faster throw is never cut short.

### Crouching

With **Can Crouch** ticked, holding the crouch key (Left Ctrl) lowers the player to **Crouch
Height**, a share of their standing height. That goes for the eyes and for every Collider on the
entity, so a crouched player fits under lower ceilings and shots pass over them. The feet stay where
they are. `collider.scale` and `eyeHeight` keep their standing values.

- A Capsule is never shorter than twice its radius: the default one (radius 16) goes down to 32.
- The player moves at **Crouch Speed**, running or not, and going all the way down or up
  takes **Crouch Time** seconds.
- With **Toggle Crouch** ticked, one press goes down and the next stands up.
- Letting go under a low ceiling, a door frame or another body leaves the player as high as they fit.
  They stand up once there is room.

### View bob

With **View Bob** ticked, the camera rises and falls while the player walks on the ground, like
Doom's. Its size grows with the square of the horizontal speed, reaching **View Bob Amount**
(Doom's `8` units each way) at **Speed** and above, and it eases in and out when the player starts,
stops, leaves the ground or lands. **View Bob Speed** is how many bobs a second (Doom's `1.75`, one
every 20 tics). Only the drawn view moves: the use ray and the sound listener stay at Eye Height.
`currentEyeHeight` gives the height the camera is drawn from this frame.

Levels saved before View Bob existed load with it off.

### View effects

These move the **drawn view only**, and all of them are off by default. The camera's `yaw`, `pitch`,
`fov` and `forward`, `camera:Raycast`, `GetEyePosition()`, the use ray and the sound listener don't
see them, so they never move the player's aim. While the view is tipped up or down, the middle of the
screen is therefore a little off from where a shot goes. `camera:WorldToScreen` and
`camera:ScreenToRay` do follow the picture.

- **Strafe Tilt** leans the view to the side the player is moving to, and **Turn Tilt** leans it into
  mouse turns (full at 360° a second). **Tilt Speed** is how quickly they follow.
- **Side Bob** swings the view left and right while walking, one swing for every two view bobs. It
  works with View Bob on or off.
- **Fall Tilt** tips the view up while rising and down while falling. **Fall Sway** makes it wobble,
  growing with the square of the falling speed.
- **Landing Kick** nods the view down on landing, also growing with the square of the falling speed.
  The Camera's **Smooth Stepping** already lowers the view on hard landings; the two add up.
- **Full Fall Speed** is the falling speed where those three reach their full amounts.
- **Run FOV** widens the view while running, on top of the Camera's own Field of View, so a script
  that zooms with `camera.fov` still works. With **Always Run** on, running is the normal state.

Negative tilt amounts lean the other way.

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
| **View** | `view` | 1st Person | Where the camera is: in the player's eyes or behind them. See [Third person](#third-person). |
| **Camera Distance** | `cameraDistance` | `128` | 3rd Person. How far the camera is from the player. |
| **Camera Height** | `cameraHeight` | `24` | 3rd Person. How far above Eye Height the point is that the camera goes around. |
| **Shoulder Offset** | `shoulderOffset` | `0` | 3rd Person. How far to the right the camera is. Negative is left. |
| **Stop At Walls** | `cameraCollision` | on | 3rd Person. Walls, floors and ceilings pull the camera in. |
| **Body Faces** | `bodyFacing` | Camera | 3rd Person. Camera or Movement. |
| **Turn Speed** | `turnSpeed` | `720` | Body Faces Movement. Degrees a second. 0 = at once. |
| **Turn Body With View** | `turnBodyWithView` | off | 1st Person. The player's Transform turns with the view. |
| **Hide Own Body** | `hideOwnBody` | on | 1st Person. The player's own camera doesn't draw their Sprites and Models. Levels saved before this setting existed have it off. |
| **Idle** … **Interact** | `idleAnimation` … `interactAnimation` | none | See [Animations](#animations). |
| **Speed** | `speed` | `291.67` | Walking speed, units per second. Doom's. |
| **Running Speed** | `runningSpeed` | `583.33` | Forward speed while holding Left Shift. Doom's. |
| **Strafe Speed** | `strafeSpeed` | `280` | Sideways walking speed. Doom's. |
| **Running Strafe Speed** | `runningStrafeSpeed` | `466.67` | Sideways speed while holding Left Shift. Doom's. |
| **Stay On Steps** | `stayOnSteps` | on | Walking down stairs or off a small ledge keeps the player on the ground, for drops up to the [Collider](Collider.md)'s Step Size. Off, walking off a step is a fall, like in Doom. Levels saved before this setting existed have it off. |
| **Can Only Run Forwards** | `canOnlyRunForwards` | off | Running only works while W is held. Levels saved before this setting existed have it ticked. |
| **Always Run** | `alwaysRun` | on | Runs without holding Left Shift; holding it walks. Levels saved before this setting existed have it off. |
| **Can Jump** | `canJump` | on | When off, the jump key does nothing. |
| **Friction** | `friction` | `3.445` | Per second. How quickly the player reaches the keys' velocity, stops and turns. See [Movement](#movement). |
| **Jump Strength** | `jumpPower` | `280` | Upward speed at the start of a jump. |
| **Jump Buffer Milliseconds** | | `5` | How early before landing a jump press is kept. Editor only. |
| **Camera Entity** | `cameraEntity` | none | A separate entity with a Camera to see through. See [Camera Entity](#camera-entity). |
| **Eye Height** | `eyeHeight` | `41` | Camera height above the player's position. Hidden while there is a Camera Entity, which is placed by hand. |
| **View Bob** | `viewBob` | on | The camera bobs while walking. See [View bob](#view-bob). |
| **View Bob Amount** | `viewBobAmount` | `8` | Units up and down at full speed. Doom's. |
| **View Bob Speed** | `viewBobSpeed` | `1.75` | Bobs a second. Doom's. |
| **Coyote Time Milliseconds** |  | `0` | How long after walking off an edge a jump still works. 0 = off. Editor only. |
| **Air Jumps** | `airJumps` | `0` | How many more times the player can jump before landing. 1 = double jump, 0 = off. |
| **Air Jump Strength** | `airJumpPower` | `280` | Upward speed of a jump made in the air. |
| **Variable Jump Height** | `variableJumpHeight` | off | When on, letting go of the jump key early makes a shorter jump. |
| **Short Jump Multiplier** | `shortJumpMultiplier` | `0.5` | What the upward speed is multiplied by when the jump key is let go early. 0 stops the rise at once, 1 changes nothing. |
| **Can Crouch** | `canCrouch` | off | When on, the crouch key lowers the view and the collider. The player stays down where there is no room to stand. |
| **Toggle Crouch** | `toggleCrouch` | off | When on, one press of the crouch key crouches and the next one stands up. When off, the key has to be held. |
| **Crouch Height** | `crouchHeight` | `0.5` | Height while crouched, as a share of the standing height, for both the eyes and the colliders. A capsule is never shorter than twice its radius. |
| **Crouch Speed** | `crouchSpeed` | `291.67` | Top speed while crouched, in every direction, in units per second. The run key doesn't change it. |
| **Crouch Time** | `crouchTime` | `0.17` | Seconds to go all the way down or up. 0 = at once. |
| **Strafe Tilt** | `strafeTilt` | off | When on, the view leans to the side the player is moving to. |
| **Strafe Tilt Amount** | `strafeTiltAmount` | `2` | Degrees of lean at Strafe Speed. Negative leans the other way. |
| **Turn Tilt** | `turnTilt` | off | When on, the view leans into turns made with the mouse. |
| **Turn Tilt Amount** | `turnTiltAmount` | `1.5` | Degrees of lean when turning a full circle a second or faster. Negative leans the other way. |
| **Tilt Speed** | `tiltSpeed` | `8` | How quickly Strafe, Turn and Fall Tilt follow the movement. Higher is snappier. |
| **Side Bob** | `sideBob` | off | When on, the view also swings left and right while walking, once for every two view bobs. |
| **Side Bob Amount** | `sideBobAmount` | `3` | How far the view swings to each side at full speed, in world units. Keep it below the collider's radius, or the view can poke into walls. |
| **Fall Tilt** | `fallTilt` | off | When on, the view tips up while rising and down while falling. |
| **Fall Tilt Amount** | `fallTiltAmount` | `4` | Degrees of tip at Full Fall Speed. Negative tips the other way. |
| **Fall Sway** | `fallSway` | off | When on, the view wobbles while falling, more the faster the fall. |
| **Fall Sway Amount** | `fallSwayAmount` | `2` | Degrees of wobble at Full Fall Speed. |
| **Fall Sway Speed** | `fallSwaySpeed` | `1.5` | Wobbles a second. |
| **Landing Kick** | `landingKick` | off | When on, the view nods down when landing, more after a faster fall. The camera's Smooth Stepping also lowers the view on hard landings. |
| **Landing Kick Amount** | `landingKickAmount` | `6` | Degrees of nod when landing at Full Fall Speed or faster. |
| **Landing Kick Speed** | `landingKickSpeed` | `12` | How quickly the nod plays. Higher is shorter and sharper. |
| **Full Fall Speed** | `fullFallSpeed` | `600` | The falling speed, in units a second, where the falling and landing effects reach their full amounts. |
| **Run FOV** | `runFov` | off | When on, the view widens while running. The camera's own Field of View doesn't change. With Always Run on, running is the normal state. |
| **Run FOV Amount** | `runFovAmount` | `10` | Degrees added to the camera's Field of View at full running speed. Negative narrows it. |
| **Run FOV Speed** | `runFovSpeed` | `8` | How quickly the view widens and narrows. Higher is snappier. |
| **Crouch** (Keybinds) | | Left Ctrl | Editor only. |
| **Air Control** | `airControl` | `0.3` | Multiplies Friction while airborne. `1` = full control, `0` = none (Doom). |
| **Sensitivity X** / **Y** | `sensitivityX` / `sensitivityY` | `0.5` | Degrees per mouse unit. |
| **Min Pitch** / **Max Pitch** | | `-89` / `89` | Editor only. |
| **Min Yaw** / **Max Yaw** | | `0` / `360` | Editor only. |

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Player Controller is gone. |
| `isActive` | boolean | read/write | `true` switches control to this controller and unticks the others. `false` pauses movement and mouse look. |
| `view` | PlayerView | read/write | `PlayerView.FirstPerson` or `PlayerView.ThirdPerson`. |
| `cameraDistance`, `cameraHeight`, `shoulderOffset` | number | read/write | Where the 3rd person camera is. |
| `cameraCollision` | boolean | read/write | Walls, floors and ceilings pull the 3rd person camera in. |
| `bodyFacing` | PlayerBodyFacing | read/write | `PlayerBodyFacing.Camera` or `PlayerBodyFacing.Movement`. |
| `turnSpeed` | number | read/write | Degrees a second with `PlayerBodyFacing.Movement`. 0 = at once. |
| `turnBodyWithView` | boolean | read/write | 1st person: the Transform turns with the view. |
| `hideOwnBody` | boolean | read/write | 1st person: the player's own camera doesn't draw them. |
| `idleAnimation`, `walkAnimation`, `runAnimation`, `crouchAnimation`, `crouchWalkAnimation`, `jumpAnimation`, `fallAnimation`, `interactAnimation` | string | read/write | Names of flipbooks in the player's Flipbook list. `""` = none. |
| `speed` | number | read/write | |
| `runningSpeed` | number | read/write | |
| `jumpPower` | number | read/write | |
| `eyeHeight` | number | read/write | Takes effect on the next frame. Not used while `cameraEntity` is set. |
| `cameraEntity` | Entity or nil | read/write | The [Camera Entity](#camera-entity). Setting it takes where that entity is now as its place on the player. |
| `cameraOffset` | Vector3 | read/write | Where `cameraEntity` sits from the player, turning with the view: `y` up, `z` ahead, `x` to the left. Starts as where you placed it. |
| `viewBob` | boolean | read/write | |
| `viewBobAmount` | number | read/write | |
| `viewBobSpeed` | number | read/write | |
| `strafeSpeed` | number | read/write | |
| `runningStrafeSpeed` | number | read/write | |
| `canOnlyRunForwards` | boolean | read/write | |
| `alwaysRun` | boolean | read/write | `true` runs without the run key; holding it walks. |
| `canJump` | boolean | read/write | `false` makes the jump key do nothing. |
| `airJumps` | number | read/write | How many more times the player can jump before landing. 1 = double jump. |
| `airJumpPower` | number | read/write | Upward speed of a jump made in the air. |
| `stayOnSteps` | boolean | read/write | When true, walking down stairs keeps the player on the steps, for drops up to the collider's step size. When false, walking off a step is a fall. |
| `variableJumpHeight` | boolean | read/write | When true, letting go of the jump key early makes a shorter jump. |
| `shortJumpMultiplier` | number | read/write | What the upward speed is multiplied by when the jump key is let go early. |
| `canCrouch` | boolean | read/write | When true, the crouch key lowers the view and the collider. |
| `toggleCrouch` | boolean | read/write | When true, one press crouches and the next stands up. |
| `crouchHeight` | number | read/write | Height while crouched, as a share of the standing height (eyes and colliders). |
| `crouchSpeed` | number | read/write | Top speed while crouched, in every direction, in units per second. The run key doesn't change it. |
| `crouchTime` | number | read/write | Seconds to go all the way down or up. |
| `strafeTilt` | boolean | read/write | The view leans to the side the player is moving to. |
| `strafeTiltAmount` | number | read/write | Degrees of lean at strafeSpeed. Negative leans the other way. |
| `turnTilt` | boolean | read/write | The view leans into turns made with the mouse. |
| `turnTiltAmount` | number | read/write | Degrees of lean when turning a full circle a second or faster. |
| `tiltSpeed` | number | read/write | How quickly the strafe, turn and fall tilts follow the movement. |
| `sideBob` | boolean | read/write | The view also swings left and right while walking. |
| `sideBobAmount` | number | read/write | How far the view swings to each side at full speed, in world units. |
| `fallTilt` | boolean | read/write | The view tips up while rising and down while falling. |
| `fallTiltAmount` | number | read/write | Degrees of tip at fullFallSpeed. Negative tips the other way. |
| `fallSway` | boolean | read/write | The view wobbles while falling, more the faster the fall. |
| `fallSwayAmount` | number | read/write | Degrees of wobble at fullFallSpeed. |
| `fallSwaySpeed` | number | read/write | Wobbles a second. |
| `landingKick` | boolean | read/write | The view nods down when landing, more after a faster fall. |
| `landingKickAmount` | number | read/write | Degrees of nod when landing at fullFallSpeed or faster. |
| `landingKickSpeed` | number | read/write | How quickly the nod plays. |
| `fullFallSpeed` | number | read/write | The falling speed where the falling and landing effects reach their full amounts. |
| `runFov` | boolean | read/write | The view widens while running. camera.fov itself doesn't change. |
| `runFovAmount` | number | read/write | Degrees added to the camera's fov at full running speed. |
| `runFovSpeed` | number | read/write | How quickly the view widens and narrows. |
| `isCrouching` | boolean | read-only | `true` while down, or on the way down or up. |
| `friction` | number | read/write | Per second. |
| `airControl` | number | read/write | Multiplier while airborne. |
| `sensitivityX` | number | read/write | |
| `sensitivityY` | number | read/write | |
| `currentSpeed` | number | read-only | `speed` or `runningSpeed`, whichever was used this frame. |
| `acceleration`, `deceleration` | number | | Removed: movement uses `friction` now. Kept so old scripts still run; they read `0` and writing does nothing. |
| `velocity` | Vector3 | read-only | Always `0,0,0`. Read `entity.rigidbody.velocity` for the real velocity. |
| `currentEyeHeight` | number | read-only | `eyeHeight`, lowered while crouching, plus this frame's view bob. |

Whatever you aim "from the player's eyes" (raycasts, projectiles) should start at
`camera:GetEyePosition()`, not at the Transform position. It includes crouching. In 3rd Person that
is the camera's place behind the player: use `camera:Raycast` there.

## Examples

### Crouch

The controller's own **Can Crouch** does this and more (see [Crouching](#crouching)). This shows how to
change the height and speed yourself.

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

Same as setting **Air Jumps** to `1`, done from a script.

```lua
-- Scripts/Player/DoubleJump.lua (on the player)
public number airJumpPower = 280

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
