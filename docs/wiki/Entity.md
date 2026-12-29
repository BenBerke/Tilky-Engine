# Entity

An entity is one thing placed in a level: the player, a monster, a lamp, a pickup, a HUD label.
On its own an entity is just a **name**, some **tags** and an **ID**. Everything it can actually do
comes from its **components**: a [Transform](Transform.md) gives it a place in the world, a
[Sprite](Sprite.md) makes it visible, a [Collider](Collider.md) makes it solid, a
[Script](Script.md) gives it custom behaviour, and so on.

## World entities and UI entities

There are two kinds of entity:

| Kind | Starts with | Used for |
|---|---|---|
| World entity | a [Transform](Transform.md) | Anything that exists in the 3D level. |
| UI entity | a [UI Transform](UITransform.md) | HUD elements drawn on top of the screen: [Image](UISprite.md), [Text](UIText.md), [Button](UIButton.md) and [Toggle](UIToggle.md). |

UI entities are listed separately in the Hierarchy. They have no Transform, so they are never
"inside" a sector, never collide and `entity:GetSector()` returns `nil` for them.

## In the Hierarchy

- **F2** renames what is selected. It works for sectors, walls and linedefs too.
- Drag an entity onto another one to make it a child, and onto the list's title to take it out of
  its parent. It stays where it is. With several selected, all of them go. Sectors work the same way.
- Drag a row between two others to move it there, in any of the lists. Its children come along. Below
  the last child of a parent, move the cursor left to drop it outside that parent. Not while
  searching.
- The arrow in front of a parent hides or shows its children.
- Disabled entities are dimmed.
- Right-click a row for the rest: enable or disable, duplicate, remove from the parent, delete. On a
  selected row it acts on the whole selection.

## In the editor

In **Entity Mode**, press `E` to create a world entity under the cursor. Left click selects an
entity and dragging moves it (Ctrl/Shift click adds to the selection); left clicking empty space
deselects. Right click opens an entity's settings. The map only selects entities in Entity Mode; the
Hierarchy and the Scene view select them in any mode.

| Field | What it does |
|---|---|
| **Name** | Display name. `Game.FindEntity("Name")` looks entities up by it. Names don't have to be unique. |
| **Tags** | Labels from the project's tag list (Project Settings > **Tags**). Every project has a **Player** tag, added automatically; give it to your player so things like [Make Door](Sector.md#make-door) react to it. Scripts can test tags with `HasTag`, and `Game.FindEntitiesWithTag` finds every entity with one. Scripts can also give an entity a tag or take one away while the game runs ([`AddTag` / `RemoveTag`](#tags)), but only tags from this list. **Event Tags** (their own list in Project Settings) aren't offered here: they only link events to dispatches. |
| **Parent** | Under **Information**, below Tags (world entities only). Pick an entity from the list, or press **Pick** and click one on the map (right-click in the Scene view). See [Parenting](#parenting). |
| **Components** | The components on this entity, each a section you can fold and unfold by clicking its header (the editor remembers this per component type). Components that can be switched off have a checkbox on the header. The **⋮** button (or right-click on the header) has [**Copy Values** and **Paste Values**](#copying-component-values), **Move Up**, **Move Down**, the prefab **Revert** / **Apply to Prefab** and **Remove Component**. **Add component...** at the bottom adds one. |

An entity can hold **one** of each component, except scripts: it can have any number of
**Custom Script** components, even several copies of the same script.

---

## Scripting

In an entity script, the global `entity` is the entity the script is attached to. You can get
other entities from:

| Where from | How |
|---|---|
| A public field | `public Entity target` |
| A callback | `other` in `OnCollisionEnter(other)`, `entity` in a sector's `OnEntityEnter(entity)` |
| A new one | `Game.CreateEntity()`, see [Creating entities](#creating-entities) |
| By name | `Game.FindEntity("Player")` (first match or `nil`), `Game.FindEntities("Crate")` (list) |
| By tag | `Game.FindEntitiesWithTag("enemy")` (list), `Game.FindNearestWithTag("enemy", entity)` (the closest) |
| Around a point | `Game.OverlapSphere(center, radius)` (every entity whose collider touches the sphere) |
| By ID | `Game.GetEntity(id)`, for example with a raycast hit's `entityID` |
| All of them | `Game.GetEntities()` |
| In a sector | `sector:GetEntities()`, `sector:GetEntitiesWithTag(tag)` |
| From a script reference | `behaviour.entity` |
| A raycast | `Game.Raycast(...).entity` |

An `Entity` value is a **safe handle**, not the entity itself. If the entity is destroyed, the
handle stays usable: `isValid` becomes `false`, component properties return `nil`, and writes do
nothing. Check `isValid` on any entity you keep around between frames.

### Properties

| Property | Type | | Description |
|---|---|---|---|
| `id` | integer | read-only | Stable ID, unique within the level. It never changes while the level is loaded. |
| `isValid` | boolean | read-only | `false` once the entity has been destroyed. |
| `name` | string | read/write | The display name. |
| `enabled` | boolean | read/write | Whether the entity is switched on: drawn, solid, heard and running its scripts. See [enabled](#enabled). |
| `state` | integer | read/write | **Object State**: a whole number that events can check and **Set Variable** can change. |
| `shaderMask` | integer | read/write | `0` to `255`, a label [post shaders](PostShaders.md#shader-mask) read. `0` is none. |
| `maskOnly` | boolean | read/write | **Draw Only To Mask**: the entity isn't drawn, it only writes its Shader Mask. |
| `tagCount` | integer | read-only | Number of tags. |
| `boxSize` | Vector3 | read-only | The box the entity takes up in rays without `requireCollider`: width (`x`), height above its feet (`y`) and depth (`z`). Its widest active [Sprite](Sprite.md) as drawn (as deep as it is wide, and up to the top of its highest sprite, offset included; rays leave out the transparent sides of the picture), else its [Model](Model.md) (64 × the Transform's scale; rays hit the model's own surface instead), else 64 × the scale. |
| `hasScript` | boolean | read-only | `true` if any script is attached. |

### Components

Each component has a `has...` flag and a property that returns the component, or `nil` if the
entity doesn't have one. An entity can have **several** components of the same type (every type
except Transform and UI Transform). The property returns the **first** one, and
`GetComponents` returns them all. See [Several components of one type](#several-components-of-one-type).

| Flag | Component property | Page |
|---|---|---|
| `hasTransform` | `transform` | [Transform](Transform.md) |
| `hasSprite` | `sprite` | [Sprite](Sprite.md) |
| `hasModel` | `model` | [Model](Model.md) |
| `hasFlipbook` | `flipbook` | [Flipbook](Flipbook.md) |
| `hasModelAnimation` | `modelAnimation` | [Model Animation](ModelAnimation.md) |
| `hasAudioSource` | `audioSource` | [Audio Source](AudioSource.md) |
| `hasPlayerController` | `playerController` | [Player Controller](PlayerController.md) |
| `hasCamera` | `camera` | [Camera](Camera.md) |
| `hasCollider` | `collider` | [Collider](Collider.md) |
| `hasRigidbody` | `rigidbody` | [Rigidbody](Rigidbody.md) |
| `hasPathfinder` | `pathfinder` | [Pathfinder](Pathfinder.md) |
| `hasMonsterAI` | `monsterAI` | [Monster AI](MonsterAI.md) |
| `hasParticleEmitter` | `particleEmitter` | [Particle Emitter](ParticleEmitter.md) |
| `hasLight` | `light` | [Light](Light.md) |
| `hasUITransform` | `uiTransform` | [UI Transform](UITransform.md) |
| `hasUISprite` | `uiSprite` | [UI Sprite](UISprite.md) |
| `hasUIText` | `uiText` | [UI Text](UIText.md) |
| `hasUIButton` | `uiButton` | [UI Button](UIButton.md) |
| `hasUIToggle` | `uiToggle` | [UI Toggle](UIToggle.md) |

Scripts can add and remove them with `AddComponent` and `RemoveComponent`. See
[Adding and removing components](#adding-and-removing-components).

### Methods

| Method | Returns | Description |
|---|---|---|
| `Destroy()` | | Queues the entity for removal at the end of this frame. See [Destroying](#destroying-entities). |
| `GetScript(name)` | Behaviour | An attached script by name. `"Health"` and `"Player/Health"` both match `Scripts/Player/Health.lua`. With several matches, returns the first. If there's no match, returns an invalid reference (`isValid == false`), never `nil`. |
| `GetScriptById(instanceId)` | Behaviour | An attached script by its unique instance ID. |
| `GetScripts()` | Behaviour[] | Every script on the entity. |
| `HasScriptNamed(name)` | boolean | `true` if a script matching `name` is attached. Same matching as `GetScript`. |
| `HasTag(tag)` | boolean | `true` if the entity has `tag`. An unknown tag name returns `false`. |
| `GetTag(index)` | string | The `index`-th tag, 1-based. Raises an error if out of range. |
| `AddTag(tag)` | boolean | Gives the entity `tag`. `false` if it already had it. See [Tags](#tags). |
| `RemoveTag(tag)` | boolean | Takes `tag` away. `false` if it didn't have it. See [Tags](#tags). |
| `GetSector()` | Sector or `nil` | The sector the entity stands in, or `nil` outside the map or without a Transform. See [Sector occupancy](Sector.md#occupancy). |
| `SetParent(parent, keepWorld)` | boolean | Makes the entity follow `parent` (`nil` unparents). `keepWorld` (default `true`) keeps it where it is; `false` makes its current position, rotation and scale count from the parent. A UI entity goes under a UI entity only, see [UI parents](UITransform.md#parents). `false` when only one of the two is a UI entity, or when `parent` is the entity itself or one of its children. See [Parenting](#parenting). |
| `GetParent()` | Entity or `nil` | The entity this one follows. |
| `GetChildren()` | Entity[] | The entities whose parent is this one (not their children). |
| `AddComponent(component)` | the component | Adds a new component, e.g. `Component.Sprite`, after any it already has, and returns it. With a script name (`"EnemyAI"`) it adds that script and returns its `Behaviour`. See [Adding and removing components](#adding-and-removing-components) and [Adding scripts](#adding-scripts). |
| `GetComponents(component)` | table | Every component of that type, in order, e.g. `entity:GetComponents(Component.AudioSource)`. An empty table if there are none. |
| `RemoveComponent(component)` | boolean | With a type (`Component.Collider`), removes **every** component of that type. With a component (`entity.collider`), removes just that one. `false` if there was nothing to remove. |

Script references (`Behaviour`) are covered on the [Script](Script.md#behaviour-references) page.

### Callbacks

Entity scripts can define these, on top of the usual `Start`, `Update` and friends. Details and
timing are in [Callback Functions](CallbackFunctions.md).

| Callback | Called when |
|---|---|
| `OnCollisionEnter(other)`, `OnCollision(other)`, `OnCollisionExit(other)` | This entity's solid collider starts touching, keeps touching, or stops touching another. |
| `OnTriggerEnter(other)`, `OnTrigger(other)`, `OnTriggerExit(other)` | A trigger collider starts, keeps, or stops overlapping (this entity is the trigger, or the thing inside it). |
| `OnSectorChange(sector)` | This entity moved into a different sector. `sector` is `nil` if it left the map. |

---

## Tags

```lua
entity:AddTag("Burning")      -- true, or false if it already had it
entity:RemoveTag("Burning")   -- true, or false if it didn't have it
entity:HasTag("Burning")      -- false
```

Tags are made in **Project Settings > Tags**. Scripts can't make new ones, only give an entity one
from that list or take one away:

- A tag name that isn't in the list raises an error, so a typo is caught at the line. So does an
  **Event Tag**: those only link events to dispatches and can't go on an entity.
- The change counts straight away for everything that looks at tags: `HasTag`,
  `Game.FindEntitiesWithTag`, `sector:GetEntitiesWithTag`, and the tag filters of events (so
  adding **Player** to an entity lets it open [Make Door](Sector.md#make-door) doors).
- Like every change made while the game runs, it isn't saved into the level. Stopping the game in
  the editor puts the tags back.

```lua
-- Scripts/Alarm.lua: guards that hear the alarm become "Alerted", which other scripts check.
function RaiseAlarm()
    for _, guard in ipairs(Game.FindEntitiesWithTag("Guard")) do
        guard:AddTag("Alerted")
    end
end
```

## enabled

`entity.enabled` switches the whole entity off and on, like the Enabled box at the top of the
inspector. While it is `false`:

- **Scripts:** none of its scripts get `Update` or `FixedUpdate`, and they don't receive collision,
  trigger or sector-change callbacks. Each script gets `OnDisable` once.
- **Drawing:** its sprites, models, UI sprites and UI texts aren't drawn. In the editor it is
  still shown, greyed out, so you can find and select it.
- **Physics:** its colliders leave physics, so nothing bumps into it and rays pass through it. A
  rigidbody stops where it is but keeps its velocity, and carries on when the entity is enabled
  again. It isn't carried by moving floors.
- **Everything else:** its sounds pause, its flipbooks pause on the current frame, its particle
  emitters stop, its Player Controller ignores input, its Pathfinder and Monster AI stop thinking
  and its UI buttons can't be clicked. If its camera is the active one, the screen shows
  *No Active Camera*.
- **Events:** its own events (triggers, Receive Ray, timers) don't fire, and dispatches sent to it
  are ignored, except **Enable Entity** and **Destroy Entity**.
- It is still found by `Game.FindEntity`, `Game.FindEntitiesWithTag` and the like, and its handle
  stays valid.

Turning it back on resumes all of that where it stopped, and calls `OnEnable` (and `Start`, the
first time) on every script whose own Enabled box is ticked. If it is enabled while standing inside
a trigger, the trigger's enter callback fires again. Disabling it inside a trigger doesn't fire the
exit callback.

It is saved with the level.

A disabled entity's children are out of the game with it, as if disabled themselves (their own
`enabled` stays as it was, and they come back with the parent). See [Parenting](#parenting).

## Parenting

A world entity can have a **parent**: another world entity it follows. Set it with the **Parent**
field in the inspector, or `entity:SetParent(other)` from a script.

- When the parent moves, the child moves by the same amount. When it turns, the child turns with
  it and swings around it. When it is scaled, the child is scaled too and its distance from the
  parent grows or shrinks with it.
- The child can still be moved on its own: it then follows from wherever it was put. Its position
  relative to the parent is `transform.localPosition` (and `localRotation`, `localScale`); see
  [Transform](Transform.md#parenting).
- A child with a **Height Mode** of Floor or Ceiling follows sideways only: it stays on its floor
  or ceiling.
- A child with a dynamic **Rigidbody** doesn't follow while the game runs: physics moves it. It
  follows again from where it is once the body is static or removed. (In the editor it follows.)
- **Disabling** the parent takes its children out of the game too; **deleting** it (in the editor,
  or with `Destroy`) deletes them too, each getting `OnDestroy`. Undo brings them all back.
- **Copy/Paste**, **Duplicate** and `Game.CreateEntity(entity)` copy the children with it.
  **Persist Between Levels** carries an entity's children with it.
- An entity can't be the parent of itself or of one of its own parents. A UI entity's
  parent has to be a UI entity, see [UI parents](UITransform.md#parents).

## Destroying entities

`entity:Destroy()` removes an entity and all of its components, and its children (see
[Parenting](#parenting)). It is safe to call from any callback, including on the script's own entity.

The removal is **deferred** to the end of the frame. Until then the entity keeps working: it is
drawn, it collides, its handle is valid. At the end of the frame every script on it gets
`OnDestroy`, then it is gone. After that:

- `isValid` is `false` on every handle to it;
- its sector gets `OnEntityExit`;
- anything that was touching it gets `OnCollisionExit` / `OnTriggerExit` next frame, with an
  invalid `other`.

## Creating entities

`Game.CreateEntity()` adds a new, empty world entity to the level and returns it;
`Game.CreateEntity(true)` adds a UI entity. It starts with only a Transform (or UI Transform). Give
it more with [`AddComponent`](#adding-and-removing-components), scripts included (see
[Adding scripts](#adding-scripts)). A world entity can be placed in the same call:
`Game.CreateEntity(false, position, rotation)`.

`Game.CreateEntity(otherEntity)` adds a copy of another entity, scripts and children included. Pass an `Entity`
field holding a `.prefab` to spawn that prefab. See [Game.CreateEntity](Game.md#createentity).

## Adding and removing components

```lua
local sprite = entity:AddComponent(Component.Sprite)   -- returns the new Sprite
entity:RemoveComponent(sprite)                         -- removes that one Sprite
entity:RemoveComponent(Component.Collider)             -- removes every Collider; true if there was one
```

Components are picked from the global `Component` table. The script editor and VS Code suggest
its values as you type `Component.`:

| World entities | UI entities |
|---|---|
| `Component.Transform`, `Component.Sprite`, `Component.Model`, `Component.Flipbook`, `Component.ModelAnimation`, `Component.AudioSource`, `Component.PlayerController`, `Component.Camera`, `Component.Collider`, `Component.Rigidbody`, `Component.Pathfinder`, `Component.MonsterAI`, `Component.ParticleEmitter`, `Component.Light` | `Component.UITransform`, `Component.UISprite`, `Component.UIText`, `Component.UIButton`, `Component.UIToggle`, `Component.Flipbook` |

`Component.Flipbook` is the only one that goes on both: on a UI entity it animates a UI Sprite.

- The values are plain numbers. A misspelled one (`Component.Sprit`) is `nil`, and passing `nil` or
  a number that isn't in the table raises an error.
- `AddComponent` always adds a **new** component after the ones the entity already has, and
  returns it. On an entity with no Sprite yet, that is the same value as `entity.sprite`.
  Transform and UI Transform are the exception: an entity has only one, so for those the existing
  one is returned.
- A new component starts with its default settings, listed on its own page. Set what you need on
  the returned value. Only that component is added: unlike in the editor, adding
  `Component.PlayerController` doesn't also add a Rigidbody, Collider and Camera.
- `RemoveComponent(Component.X)` removes **every** component of that type.
  `RemoveComponent(component)` removes only the component you pass, which must belong to this
  entity (another entity's raises an error). Either way it returns `true` if something was
  removed and `false` if not. Removed components are gone straight away: `entity.collider` moves
  on to the next Collider (or `nil`) from the next line on, and component values you kept report
  `isValid == false`.
- World components can't be added to a UI entity (one with a UI Transform), and UI components
  can't be added to a world entity (one with a Transform). Trying raises an error.
- **Scripts** are added by name instead of with a `Component` value. See
  [Adding scripts](#adding-scripts).
- On an entity that has been destroyed, `AddComponent` returns `nil` and `RemoveComponent`
  returns `false`.

Changes made while the game runs are not saved into the level. Stopping the game in the editor
puts every entity back the way it was.

Some components behave differently when added while the game runs:

- **Player Controller**: a new one starts with `isActive` off. Set it to `true` to switch control
  to it (see [Which controller is used](PlayerController.md#which-controller-is-used)). Removing the
  running one stops player movement until another is ticked.
- **Camera**: a new camera starts with `isActive` off, so it doesn't cut the view. Set it to `true`
  to switch to it (see [Only one camera renders](Camera.md#only-one-camera-renders)). Removing the
  active camera leaves nothing to draw the level with until another is ticked.
- **Audio Source**: `playOnStart` has nothing to wait for, so a new source never starts by itself.
  Call `Play()`, or set `looping` with a `soundFileName`.

## Adding scripts

```lua
local ai = enemy:AddComponent("EnemyAI")   -- Scripts/EnemyAI.lua, returns its Behaviour
ai.speed = 80                               -- set its public fields straight away
ai:SetTarget(player)                        -- or call its public functions
```

`AddComponent` with a **string** attaches that script and returns a
[`Behaviour`](Script.md#behaviour-references) for it. Scripts go on world and UI entities alike, and
an entity can have the same script more than once.

**The name** is the script's path under `Assets`, without `.lua` (adding it is fine too). You can
leave out leading folders as long as only one script matches:

| Name | Finds |
|---|---|
| `"Scripts/Enemies/EnemyAI"` | exactly that file |
| `"Enemies/EnemyAI"` | any `.../Enemies/EnemyAI.lua` |
| `"EnemyAI"` | any `EnemyAI.lua`, in any folder |

No match raises an error, and so does a name that matches more than one script (the error lists
them; write more of the path). `AddComponent("Sprite")` and the other component names are looked up
as scripts too; if there is no such script, the error reminds you to write `Component.Sprite`.

**When it runs**, the same as in Unity:

1. Inside the `AddComponent` call, the script is loaded: its top-level code runs and its public
   fields get their default values. Then `OnEnable` runs, if the entity is enabled.
2. `AddComponent` returns. The `Behaviour` works straight away, so you can set fields and call
   functions on it.
3. `Start` runs on the next frame, before the script's first `Update`. So it already sees the fields
   you set in step 2.

On a disabled entity, step 1 stops after loading. `OnEnable` and `Start` run once the entity is
enabled, like any other script.

- If the script fails to load (a syntax error, an error in its top-level code), the error is
  shown in the console, the script isn't left attached, and `AddComponent` returns `nil`.
- On an entity that has been destroyed, it returns `nil`.
- Like every change made while the game runs, it isn't saved into the level.

```lua
-- Scripts/Infect.lua (trigger): whatever walks in starts burning.
function OnTriggerEnter(other)
    if not other:HasScriptNamed("Burning") then
        other:AddComponent("Burning").damagePerSecond = 5
    end
end
```

## Copying component values

In the inspector, **Copy Values** in a component's **⋮** menu (or right-click its header) copies everything set
on that component. **Paste Values** on the same kind of component of another entity puts the values there. Only the
entity the inspector shows changes, and Undo takes the paste back.

- **Several at once.** Each kind of component keeps its own copy: copy a Transform, then a Sprite, and you can still
  paste both. Scripts are kept per file, so values only go onto the same script.
- **Transform.** The position is pasted too, so the entity moves to where the copied one was.
- **Camera and Player Controller.** The target stays on or off as it was, since a level has one active one.
- **References.** Pasted in the same level, a field that points to an entity still points to that entity. Pasted in
  another level or in a prefab, it is left empty.

## Several components of one type

Every component except Transform and UI Transform can be added more than once: two Audio Sources
so footsteps don't cut off the voice, a Sprite plus a shadow Sprite, several Colliders making one
shape.

- **Order.** An entity's components of one type have an order. `entity.audioSource` and the other
  component properties return the **first** one; `entity:GetComponents(Component.AudioSource)`
  returns all of them in order. In the inspector each one has its own section. Drag a section's
  header onto another of the same type, or use **Move Up** / **Move Down** in its **⋮** menu, to
  reorder them. The order is saved with the level.
- **Offsets.** Sprite, Model, Collider, Light and Audio Source have an `offset`: a position relative to the
  [Transform](Transform.md), turned with the entity's rotation. Use it to place several of them
  at different spots on one entity.
- **References.** A `public AudioSource door` field (and the other component fields) points at one
  exact component, so it keeps pointing at the right one when others are added, removed or
  reordered. See [public fields](Script.md#public-fields).
- **What duplicates do:**

| Component | With several on one entity |
|---|---|
| Sprite, Model | Each is drawn, at its own offset. They all use the Transform's scale. |
| Audio Source | Each plays its own sound at its own offset, so they don't cut each other off. |
| Collider | Together they are one compound shape. Each sits at its offset and pushes the whole entity. Collision and trigger callbacks still fire once per pair of entities. See [Collider](Collider.md#several-on-one-entity). |
| Light | Each shines from its own offset. |
| Rigidbody | Only the **first** one simulates. The others are kept but do nothing. |
| Camera, Player Controller | Still only one active in the whole level, counting each component: ticking one unticks every other, including the ones on the same entity. |
| UI Sprite, UI Text | Each is drawn in the UI Transform's rectangle. UI components have no offset. |

```lua
-- Scripts/Robot.lua: a voice that footsteps can't interrupt.
local feet, voice

function Start()
    local sources = entity:GetComponents(Component.AudioSource)
    feet, voice = sources[1], sources[2]
    voice.offset = Vector3(0, 12, 0) -- at head height
end

function Speak()
    voice.soundFileName = "Sounds/beep.wav"
    voice:Play()
end
```

```lua
-- Scripts/Thrower.lua (on the player): F throws a ball with a sprite and a trigger collider.
public number speed = 300

local balls = {}

function Update()
    if Input.GetKeyDown(Key.F) then
        local ball = Game.CreateEntity()
        ball.name = "Ball"
        ball.transform.position = entity.transform.position

        ball:AddComponent(Component.Sprite).northTextureFileName = "Textures/ball.png"

        local collider = ball:AddComponent(Component.Collider)
        collider.isTrigger = true
        collider.scale = Vector3(8, 8, 8)

        table.insert(balls, ball)
    end

    for _, ball in ipairs(balls) do
        if ball.isValid then
            ball.transform.position = ball.transform.position + entity.camera.forward * speed * GameTime.deltaTime
        end
    end
end
```

## Examples

### Follow another entity

```lua
-- Scripts/Follow.lua
public Entity target = nil
public number speed = 30
public number stopDistance = 16

function Update()
    if target == nil or not target.isValid then return end

    local here = entity.transform.position
    local there = target.transform.position
    local toTarget = Vector3(there.x - here.x, 0, there.z - here.z)

    if toTarget.length <= stopDistance then return end

    local step = toTarget.normalized * math.min(speed * GameTime.deltaTime, toTarget.length - stopDistance)
    entity.transform.position = here + step
end
```

### Count everything with a tag

```lua
-- Scripts/EnemyCounter.lua
local enemies = {}

function Start()
    enemies = Game.FindEntitiesWithTag("enemy")
end

function Update()
    local alive = 0
    for _, e in ipairs(enemies) do
        if e.isValid then alive = alive + 1 end
    end

    if alive == 0 then
        Debug.Print("All enemies defeated!")
        entity.enabled = false -- stop checking
    end
end
```

### Hide and show an entity

Set `enabled` from another entity's script: a disabled entity's own scripts don't run, so it can't
switch itself back on. This lever hides every entity tagged `Bridge` and shows it again on the next
use:

```lua
-- Scripts/BridgeLever.lua (on the lever, with a trigger Collider)
function OnTriggerEnter(other)
    if not other.hasPlayerController then return end

    for _, part in ipairs(Game.FindEntitiesWithTag("Bridge")) do
        part.enabled = not part.enabled
    end
end
```

Disabled entities are still found by tag, so the same loop finds them to show them again. To hide
only a sprite and keep the entity solid and running, set the [sprite's](Sprite.md#is-active) `isActive` instead.

### Pick up whatever touches you

```lua
-- Scripts/Coin.lua (entity with a trigger Collider)
function OnTriggerEnter(other)
    if not other.hasPlayerController then return end

    Global.coins = (Global.coins or 0) + 1
    Debug.Print("Coins:", Global.coins)
    entity:Destroy()
end
```
