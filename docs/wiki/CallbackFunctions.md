# Callback Functions

A callback is a function **you** define in a script and **the engine** calls at the right moment.
Every callback is optional: define only the ones you need. The names are reserved, so you can't use
them for public fields.

| Callback | Entity scripts | Sector scripts | When |
|---|:---:|:---:|---|
| [`Start()`](#start) | ✓ | ✓ | Once, the first time the script is active |
| [`Update()`](#update) | ✓ | ✓ | Every frame |
| [`FixedUpdate()`](#fixedupdate) | ✓ | ✓ | On a fixed step, 35 times a second by default |
| [`OnEnable()`](#onenable--ondisable) | ✓ | ✓ | When the script becomes active |
| [`OnDisable()`](#onenable--ondisable) | ✓ | ✓ | When the script stops being active |
| [`OnDestroy()`](#ondestroy) | ✓ | ✓ | When the script is torn down |
| [`OnCollisionEnter(other)`](#oncollisionenter--oncollision--oncollisionexit) | ✓ | | Another solid collider starts touching this entity |
| [`OnCollision(other)`](#oncollisionenter--oncollision--oncollisionexit) | ✓ | | Every frame while they touch |
| [`OnCollisionExit(other)`](#oncollisionenter--oncollision--oncollisionexit) | ✓ | | They stop touching |
| [`OnTriggerEnter(other)`](#ontriggerenter--ontrigger--ontriggerexit) | ✓ | | A collider starts overlapping a trigger |
| [`OnTrigger(other)`](#ontriggerenter--ontrigger--ontriggerexit) | ✓ | | Every frame while they overlap |
| [`OnTriggerExit(other)`](#ontriggerenter--ontrigger--ontriggerexit) | ✓ | | They stop overlapping |
| [`OnSectorChange(sector)`](#onsectorchange) | ✓ | | This entity moved into a different sector |
| [`OnLevelLoaded()`](#onlevelloaded) | ✓ | | This entity was carried into a new level |
| [`OnTeleport(from)`](#onteleport) | ✓ | | A teleport dispatch moved this entity |
| [`OnSaveGame(data)`](#onsavegame--onloadgame) | ✓ | ✓ | The game is being saved with `Game.SaveGame` |
| [`OnLoadGame(data)`](#onsavegame--onloadgame) | ✓ | ✓ | A saved game was loaded, instead of `Start` |
| [`OnClick()`](#onclick--onrelease--onhoverenter--onhoverexit) | ✓ | | The left mouse button went down on this entity's [UI Button](UIButton.md) or [UI Toggle](UIToggle.md) |
| [`OnRelease()`](#onclick--onrelease--onhoverenter--onhoverexit) | ✓ | | The left mouse button was let go after a click on it |
| [`OnHoverEnter()`](#onclick--onrelease--onhoverenter--onhoverexit) | ✓ | | The cursor came onto the button |
| [`OnHoverExit()`](#onclick--onrelease--onhoverenter--onhoverexit) | ✓ | | The cursor left the button |
| [`OnPathfinderArrived()`](#onpathfinderarrived) | ✓ | | This entity's [Pathfinder](Pathfinder.md) got to its destination |
| [`OnPathfinderBlocked()`](#other-pathfinder-callbacks) | ✓ | | The way it is walking got blocked |
| [`OnPathfinderStuck()`](#other-pathfinder-callbacks) | ✓ | | It has made no progress for its Stuck Time |
| [`OnPathfinderStartedMoving()`](#other-pathfinder-callbacks) | ✓ | | It started walking |
| [`OnPathfinderStoppedMoving()`](#other-pathfinder-callbacks) | ✓ | | It stopped walking |
| [`OnTargetSpotted(target)`](#monster-ai-callbacks) | ✓ | | Its [Monster AI](MonsterAI.md) woke and started chasing |
| [`OnTargetLost()`](#monster-ai-callbacks) | ✓ | | It has nothing left to chase |
| [`OnMeleeReady(target)`](#monster-ai-callbacks) | ✓ | | It decided on a melee attack |
| [`OnMissileReady(target)`](#monster-ai-callbacks) | ✓ | | It decided on a ranged attack |
| [`OnPain(attacker)`](#monster-ai-callbacks) | ✓ | | A `Hurt` passed its Pain Chance |
| [`OnActive()`](#monster-ai-callbacks) | ✓ | | Now and then while chasing |
| [`OnDeath(attacker)`](#monster-ai-callbacks) | ✓ | | Its health reached 0 |
| [`OnEntityEnter(entity)`](#onentityenter--onentityexit) | | ✓ | An entity entered this sector |
| [`OnEntityExit(entity)`](#onentityenter--onentityexit) | | ✓ | An entity left this sector |
| [Flipbook frame events](#flipbook-frame-events) | ✓ | | A [Flipbook](Flipbook.md) reached a frame with an event function |

If a callback is defined on the wrong kind of script (for example `OnEntityEnter` on an entity
script), it is silently ignored.

If a callback raises an error, the message is printed in red in the in-game console and written to
the log. The script keeps running, and the callback is called again next time as normal.

---

## Active, enabled and started

Most callbacks only run while a script is **active**:

- **Entity scripts** are active when the script's own **Enabled** box is ticked **and** its entity
  is enabled (`entity.enabled`).
- **Sector scripts** are active when the script's **Enabled** box is ticked. Sectors can't be
  disabled.

Scripts can switch both flags at run time: `entity.enabled = false` on an entity, and
`behaviour.enabled = false` on a script reference (see [Script](Script.md#behaviour-references)).
Disabling the entity doesn't change each script's own flag, so re-enabling the entity brings back
exactly the scripts that were enabled before.

---

## Start

```lua
function Start() end
```

Runs **once per script instance**, the first time the script is active.

- At level start, every script in the level is loaded before any `Start` runs. So inside `Start`
  every other script already exists and all public fields hold their inspector values. It's the
  right place to look things up (`Game.FindEntity`, `GetScript`) and to set up state.
- Entity scripts start before sector scripts.
- A script that is inactive when the level starts doesn't run `Start` then. It runs `Start` the
  first frame it becomes active, right after `OnEnable`.
- Code at the very top of the file (outside any function) runs even earlier, when the script is
  loaded, and **before** the inspector values are applied. Public fields still hold their inline
  defaults there. Put setup code in `Start`.

```lua
local player

function Start()
    player = Game.FindEntity("Player")
    if player == nil then Debug.LogWarning(entity.name .. ": no Player in the level") end
end
```

---

## Update

```lua
function Update() end
```

Runs **every frame** while the script is active. `GameTime.deltaTime` is the length of the last
frame in seconds. Multiply anything that changes over time by it.

```lua
public number speed = 20

function Update()
    entity.transform:AddPosition(Vector3(0, 0, speed * GameTime.deltaTime))
end
```

---

## FixedUpdate

```lua
function FixedUpdate() end
```

Runs on a fixed step, independent of the frame rate. `GameTime.fixedDeltaTime` is the step length.

- How often it runs is the project's **Fixed Update Rate** (Project Settings > Scripting). The default
  is **35 Hz**, Doom's tic rate, so each call can stand for one Doom tic. Projects saved before the
  setting existed get 35 Hz too.
- The engine adds each frame's time to a counter and runs `FixedUpdate` once for every full step
  in it. At 35 Hz, a 30 fps frame sometimes runs it twice; a 144 fps frame often runs it zero times.
- It runs after every script's `Update` in the same frame.
- At most **5 steps** run per frame, so a long stall doesn't cause a burst of hundreds of calls.
  The steps beyond that are skipped.
- The engine's physics does **not** use this fixed step yet. It still steps once per frame.
  `FixedUpdate` is best for logic that must tick at a steady rate, like counters, AI decisions or
  anything that should behave identically at any frame rate.

---

## OnEnable / OnDisable

```lua
function OnEnable() end
function OnDisable() end
```

- `OnEnable` runs when the script becomes active: at level start (just before `Start`), and
  whenever it becomes active again later.
- `OnDisable` runs when the script stops being active, because its own Enabled flag or its
  entity's `enabled` was switched off.
- The switch is noticed when the engine next reaches that script in the `Update` pass: later in
  the same frame if that script hasn't run yet, otherwise next frame. It never happens in the middle
  of your own call.

```lua
-- A light that only hums while its entity is enabled.
function OnEnable()
    if entity.audioSource ~= nil then entity.audioSource.looping = true end
end

function OnDisable()
    if entity.audioSource ~= nil then entity.audioSource.looping = false end
end
```

---

## OnDestroy

```lua
function OnDestroy() end
```

Runs once when a script instance is torn down:

- its entity was destroyed with `entity:Destroy()`;
- the script was removed from its entity or sector, or the sector was deleted;
- the level is left for another one with [`Game.LoadLevel`](Game.md#loadlevel) or
  [`Game.RestartLevel`](Game.md#restartlevel).

It does **not** run when the game ends: pressing **Stop** in the editor, closing the exported game,
or [`Game.Quit`](Game.md#quit). Don't rely on `OnDestroy` to save progress at the end of a session.

`OnDestroy` only runs if `Start` ran first. A script that was never active has nothing to tear
down, so it gets no `OnDestroy`.

`entity:Destroy()` is **deferred**. The entity keeps working normally until the end of the
current frame, then every script on it gets `OnDestroy`, then it is removed.

---

## OnCollisionEnter / OnCollision / OnCollisionExit

```lua
function OnCollisionEnter(other) end
function OnCollision(other) end
function OnCollisionExit(other) end
```

| Parameter | Type | |
|---|---|---|
| `other` | [`Entity`](Entity.md) | The entity this one collided with. |

Called on entity scripts when this entity's [Collider](Collider.md) and another entity's collider
are pushed apart by physics.

- `OnCollisionEnter` runs on the first frame of contact.
- `OnCollision` runs **every frame** the two are in contact, **including** the first frame.
- `OnCollisionExit` runs on the first frame they are no longer in contact.
- Both entities get the call, each receiving the other as `other`.
- They fire at the end of the frame, after all movement and physics.

What counts as a collision:

- Both colliders are active and **not** triggers. Any shapes work: sphere, capsule or box.
- At least one of the two has a non-static [Rigidbody](Rigidbody.md). Two static things never
  collide with each other.
- Walls, floors and ceilings are not entities, so they never cause these callbacks.
- Two bodies resting against each other keep a tiny overlap, so `OnCollision` keeps firing while
  they touch, even when nothing moves.

If `other` is destroyed while touching, the next frame calls `OnCollisionExit` with an entity
whose `isValid` is `false`. Check `other.isValid` before using it in `OnCollisionExit`.

```lua
-- Scripts/BouncePad.lua: launch whatever bumps into this entity straight up.
-- Give the pad a Sphere Collider (not a trigger) and no Rigidbody.
public number launchSpeed = 500

function OnCollisionEnter(other)
    local body = other.rigidbody
    if body == nil then return end

    local v = body.velocity
    body.velocity = Vector3(v.x, launchSpeed, v.z)
end
```

Pushing the **player** sideways works, but only briefly: the built-in
[Player Controller](PlayerController.md#movement) pulls the player's horizontal velocity back toward
what the movement keys ask for, at its Friction rate. Upward velocity is kept,
so launches and jump pads work.

---

## OnTriggerEnter / OnTrigger / OnTriggerExit

```lua
function OnTriggerEnter(other) end
function OnTrigger(other) end
function OnTriggerExit(other) end
```

| Parameter | Type | |
|---|---|---|
| `other` | [`Entity`](Entity.md) | The entity overlapping the trigger, or the trigger itself when this script is on the other entity. |

A trigger is a [Collider](Collider.md) with **Is Trigger** ticked. Nothing collides with it: things
pass straight through, and the engine reports the overlap instead.

- `OnTriggerEnter` runs on the first frame of overlap, `OnTrigger` **every frame** of overlap
  (including the first), and `OnTriggerExit` on the first frame they no longer overlap.
- Both entities get the call. The script on the trigger learns who came in, and the script on the
  visitor learns which trigger it entered.
- A trigger does **not** need a Rigidbody. A static trigger volume is the usual setup.
- Two overlapping triggers call each other too.
- A pair involving a trigger only ever calls the `OnTrigger*` callbacks, never `OnCollision*`.
- Every [Collider](Collider.md) shape works, [Mesh](Collider.md#mesh) included. The trigger's entity must be inside a sector.
- They fire at the end of the frame, just after the collision callbacks.

```lua
-- Scripts/Checkpoint.lua: a trigger that saves where the player last was.
function OnTriggerEnter(other)
    if not other.hasPlayerController then return end

    Global.checkpoint = entity.transform.position
    Debug.Print("Checkpoint reached")
end
```

```lua
-- Scripts/HealingPool.lua: heal whoever stands in it, a bit every frame.
public number healPerSecond = 10

function OnTrigger(other)
    local health = other:GetScript("Health")
    if health.isValid then
        health.health = math.min(health.maxHealth, health.health + healPerSecond * GameTime.deltaTime)
    end
end
```

---

## OnSectorChange

```lua
function OnSectorChange(sector) end
```

| Parameter | Type | |
|---|---|---|
| `sector` | [`Sector`](Sector.md) or `nil` | The sector the entity is in now, or `nil` if it left the map. |

Called on entity scripts when their entity ends up in a different sector.

- It fires at the end of the frame the entity crossed over, right after the sectors'
  `OnEntityExit` / `OnEntityEnter`.
- The sector the entity starts the level in does not count as a change.
- Which sector an entity is "in" works exactly like `entity:GetSector()`: only the `(x, z)`
  position matters, and the innermost sector wins. See [Sector](Sector.md#occupancy).

```lua
-- Scripts/Footsteps.lua: change footstep sound by floor type.
function OnSectorChange(sector)
    local audio = entity.audioSource
    if audio == nil or sector == nil then return end

    -- Paths are inside Assets, with the extension.
    if sector:HasTag("water") then audio.soundFileName = "Sounds/Footsteps/splash.wav"
    elseif sector:HasTag("metal") then audio.soundFileName = "Sounds/Footsteps/clank.wav"
    else audio.soundFileName = "Sounds/Footsteps/step.wav" end
end
```

---

## OnLevelLoaded

```lua
function OnLevelLoaded() end
```

Called on entity scripts whose entity went on into a new level with `Game.LoadLevel` or a Load
Level dispatch: entities with **Persist Between Levels** ticked, and the entities of a UI layout
the new level shows too.

- Their scripts keep running through the switch: their variables, `Global` and pending `Invoke`s
  stay, and `Start` doesn't run again.
- It runs after the new level's own scripts have run `Start`, and only while the script is
  active.
- References the script holds to things of the old level that didn't come along (entities,
  components, walls, sectors) stop working: `isValid` is `false`, and using one logs a warning.

```lua
-- Scripts/Player.lua: say which level we arrived in.
function OnLevelLoaded()
    Debug.Print("Arrived in " .. Game.levelName)
end
```

---

## OnTeleport

```lua
function OnTeleport(from) end
```

| Parameter | Type | |
|---|---|---|
| `from` | `Vector3` | Where the entity was before. |

Called on entity scripts right after a **Teleport**, **Teleport Entity** or **Teleport Entities Inside**
dispatch moved the entity. It isn't called when a script sets the position itself.

```lua
-- Scripts/TeleportSound.lua: a sound at both ends of the trip.
public string sound = "Sounds/teleport.wav"

function OnTeleport(from)
    Audio.PlayAt(sound, from)
    Audio.PlayAt(sound, entity.transform.position)
end
```

---

## OnSaveGame / OnLoadGame

```lua
function OnSaveGame(data) end
function OnLoadGame(data) end
```

A [saved game](SavingAndLoading.md#saved-games) already keeps a script's fields, its top-level
`local` variables and `Global` on its own. These are for anything else:

- `OnSaveGame(data)` runs when the game is saved, before anything is written down. Put what you
  want into `data`, a new empty table.
- `OnLoadGame(data)` runs when that save is loaded, once every script, entity and event has its
  state back. `data` holds what `OnSaveGame` put in it.

A loaded script doesn't run `Start` again, so `OnLoadGame` is also the place for anything `Start`
did that isn't saved, like a sound that should play again.

```lua
-- Scripts/Alarm.lua: sounds aren't saved, so a looping alarm starts again on load.
local ringing = false

function StartAlarm()
    ringing = true
    entity.audioSource:Play()
end

function OnLoadGame(data)
    if ringing then entity.audioSource:Play() end   -- `ringing` came back on its own
end
```

---

## OnEntityEnter / OnEntityExit

```lua
function OnEntityEnter(entity) end
function OnEntityExit(entity) end
```

| Parameter | Type | |
|---|---|---|
| `entity` | [`Entity`](Entity.md) | The entity that came in or went out. |

Called on sector scripts when an entity crosses into or out of their sector.

- They fire once, at the end of the frame the entity crossed the boundary.
- Entities already inside when the level starts **don't** trigger `OnEntityEnter`. Use
  `sector:GetEntities()` in `Start` if you need them.
- Moving from one sector to another fires the old sector's `OnEntityExit` first, then the new
  sector's `OnEntityEnter`.
- An entity that is destroyed inside, or leaves the map, also fires `OnEntityExit`. After a
  destroy, `entity.isValid` is `false`.
- The parameter is named `entity` here, which hides the script's own `entity` global inside the
  function. On a sector script that global is an empty placeholder anyway.

```lua
-- Scripts/TrapRoom.lua (sector script): lock the door behind the player
-- and open it once every enemy in the room is gone.
public Sector door = nil

function OnEntityEnter(e)
    if e.hasPlayerController and door ~= nil then door:MoveCeilingToFloor(1, 200) end
end

function OnEntityExit(e)
    if door ~= nil and sector:CountEntities("enemy") == 0 then door:MoveFloorToCeiling(1, 60) end
end
```

---

## OnClick / OnRelease / OnHoverEnter / OnHoverExit

```lua
function OnClick() end
function OnRelease() end
function OnHoverEnter() end
function OnHoverExit() end
```

Called on the scripts of a UI entity with a [UI Button](UIButton.md) or a [UI Toggle](UIToggle.md).

- `OnClick` fires when the left mouse button goes down on the button. `OnRelease` fires when it
  is let go after that, wherever the cursor is by then.
- `OnHoverEnter` / `OnHoverExit` fire when the cursor comes onto or leaves the button. Only the
  topmost button under the cursor counts as hovered.
- Only while the cursor is unlocked and visible, and the button is **Interactable**. When the
  cursor gets locked or hidden, or the button stops being interactable, its hover and press are
  dropped without `OnHoverExit` or `OnRelease`.
- They work while the game is paused (`GameTime.timeScale` 0).
- They run before the button's own [events](UIButton.md#events) of the same kind.

```lua
-- Scripts/UI/MenuButton.lua (UI entity with a Button and a Text)
public string levelName = "E1M1"

function OnHoverEnter() entity.uiText.color = Vector4(1, 0.8, 0.2, 1) end
function OnHoverExit() entity.uiText.color = Vector4(1, 1, 1, 1) end

function OnClick()
    Game.LoadLevel(levelName)
end
```

---

## OnPathfinderArrived

```lua
function OnPathfinderArrived() end
```

Called when this entity's [Pathfinder](Pathfinder.md) gets to its destination: close enough to
it, or within **Range** for a ranged entity.

- It fires once each time it arrives, not every frame it stays there. `pathfinder.hasArrived`
  stays `true` meanwhile.
- Following an entity that walks away, the Pathfinder sets off again, and catching up calls
  `OnPathfinderArrived` again.
- `SetDestination` and `SetTarget` to a different place count as a new trip: arriving fires it
  again. Sending the place it is already heading for changes nothing, so doing it from this
  callback doesn't loop.
- It doesn't fire when the Pathfinder stops because its target was destroyed.

```lua
-- Walk back and forth between two points.
public Vector3 a = Vector3(0, 0, 0)
public Vector3 b = Vector3(128, 0, 0)

local goingToB = true

function Start()
    entity.pathfinder:SetDestination(b)
end

function OnPathfinderArrived()
    goingToB = not goingToB
    entity.pathfinder:SetDestination(goingToB and b or a)
end
```

---


## Other Pathfinder callbacks

```lua
function OnPathfinderBlocked() end
function OnPathfinderStuck() end
function OnPathfinderStartedMoving() end
function OnPathfinderStoppedMoving() end
```

- **Blocked:** the direction it is walking in can't go on, at most once per chase step.
- **Stuck:** it has made no progress for its **Stuck Time**, once until it moves again. Waiting at a
  door that is opening doesn't count.
- **Started / Stopped Moving:** it started or stopped walking, for any reason. This is where to swap
  walk and idle flipbooks.

## Monster AI callbacks

```lua
function OnTargetSpotted(target) end
function OnTargetLost() end
function OnMeleeReady(target) end
function OnMissileReady(target) end
function OnPain(attacker) end
function OnActive() end
function OnDeath(attacker) end
```

Called by this entity's [Monster AI](MonsterAI.md). It decides, and these are where your attack and
sounds go: the AI does no attacking itself. `attacker` is `nil` when `Hurt` was called with nobody.
`OnDeath` also runs when a script or Change Component Field sets its health to 0, with `attacker` as `nil`.

## Flipbook frame events

```lua
function Footstep(frameName) end   -- any name you type into the frame
```

| Parameter | Type | |
|---|---|---|
| `frameName` | string | The name of the frame that was reached. |

Unlike the callbacks above, the function's name is up to you: it's whatever you type into a
frame's **Event function** box in the flipbook editor. When a [Flipbook](Flipbook.md) reaches that
frame, the function is called on every enabled script on the entity that defines it.

- It fires each time playback reaches the frame, including every time a loop comes back to it,
  and for frames skipped over in a slow frame. `SetFrame` doesn't fire it.
- The callback names in the table above, and other names the engine defines (`entity`, `Game`,
  `Key`, ...), can't be used as event functions.
- If no script on the entity defines it, a warning is logged once.

See [Flipbook: Frame events](Flipbook.md#frame-events).

---

## Order within one frame

| # | Step | Callbacks |
|---|---|---|
| 0 | UI Buttons | `OnHoverExit`, `OnHoverEnter`, `OnClick`, `OnRelease` (only while the cursor is free). |
| 1 | Scripts | For each script in turn: `OnEnable`/`Start` or `OnDisable` if its active state changed, then `Update`. Then all `FixedUpdate` steps. |
| 2 | Sector movement | Floor/ceiling moves and light fades advance. |
| 3 | Animations | Every [Flipbook](Flipbook.md) and [Model Animation](ModelAnimation.md) advances and updates its sprite, then their frame events and calls fire. |
| 4 | Monster AI and Pathfinders | Every [Monster AI](MonsterAI.md) thinks and its callbacks fire. Then every [Pathfinder](Pathfinder.md) picks its direction and sets its entity moving, then its callbacks fire. |
| 5 | Player controller | WASD movement, jumping, mouse look. |
| 6 | Physics | Gravity, velocity, collisions. |
| 7 | Sector membership | Every moved entity is assigned to the sector it's in now. |
| 8 | Sector events | `OnEntityExit`, `OnEntityEnter` (sector scripts), then `OnSectorChange` (entity scripts). |
| 9 | Contact events | `OnCollisionExit`, `OnCollisionEnter`, `OnCollision`, then `OnTriggerExit`, `OnTriggerEnter`, `OnTrigger`. |
| 10 | Destroys | Entities queued with `Destroy()` run `OnDestroy` and are removed. |

In step 1, entity scripts run before sector scripts. Something a script does in
`Update` (moving an entity, starting a door) is already reflected in the events at the end of the
same frame.
