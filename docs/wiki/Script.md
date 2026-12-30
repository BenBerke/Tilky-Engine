# Script

**Inspector name:** Custom Script · **Lua:** reach it with `entity:GetScript(name)` · **Public field type:** `Behaviour` (or `Script`)

The Custom Script component attaches a script, written in [Luau](Luau.md), to an entity. That's how you add behaviour the
built-in components don't have: health, doors, enemies, pickups, puzzles, UI logic. An entity can
have **any number** of scripts, including several copies of the same one.

Sectors take scripts too, in the **Scripts** section of the sector inspector. They work the same
way, with the differences listed in [Sector scripts](#sector-scripts).

New to scripting? Start with [Getting Started](GettingStarted.md).

## How it works

### The script file

A script is a `.lua` file anywhere under `Assets`. Create one in the Asset Browser with
**Create > Scripts > Lua Script (.lua)**. The new file comes with a small template.

A [**Visual Script**](VisualScripting.md) (`.vscript`), made from blocks instead of text, is attached and used the same way. Make one with
**Create > Scripts > Visual Script (.vscript)**.

The component refers to the file by its path inside `Assets`, **without** the `.lua`:
`Assets/Scripts/Enemies/Imp.lua` is `Scripts/Enemies/Imp`. Drag the file from the Asset Browser onto
**File Name** to set it.

### One environment per attachment

Every attachment runs in its **own environment**. Each copy of a script has its own globals, so two
imps running `Imp.lua` never share a `health` variable. What they do share:

| Shared | What it is |
|---|---|
| Engine globals | `Input`, `Game`, `GameTime`, `Debug`, `mathT`, `Vector2`, `Vector3`, `Vector4`, `ColliderType` and the other [built-in tables](README.md#built-in-lua-tables), and Lua's `math`, `string`, `table`, `bit32`, `utf8`. Scripts can't change these. |
| `Global` | A table **every** script can read and write. It keeps its contents when the level changes and starts empty each time the game starts. See [Global](Global.md). |

Each environment also gets its own owner globals:

| Global | Entity script | Sector script |
|---|---|---|
| `entity` | The entity the script is on. | An empty placeholder (`entity.isValid == false`). |
| `sector` | Not set. | The sector the script is on. |

### When the script runs

1. **Loading** (level start): the file runs from top to bottom once. That defines its functions
   and sets every variable to its inline default.
2. The inspector's values for the public fields are then written **over** those defaults.
3. Once every script in the level has loaded, `OnEnable` and `Start` run, then `Update` every
   frame, and so on. See [Callback Functions](CallbackFunctions.md).

So code at the top of the file only ever sees the inline defaults. Anything that depends on a
public field belongs in `Start` or later.

### Enabled

The component's **Enabled** box is the script's own switch. A script runs only while **both** it
and its entity are enabled (see [Entity: enabled](Entity.md#enabled)). Scripts can flip a
script's switch through a [Behaviour reference](#behaviour-references): `behaviour.enabled = false`.

### Errors

- A **syntax error** is shown in the inspector under File Name as soon as you save the file,
  without pressing play. At level start the script fails to load, its error is printed, and it
  doesn't run.
- An error **inside a callback** is printed in red in the in-game console and logged. Only that one
  call stops. The script stays loaded and its callbacks keep being called.
- A callback that runs for more than 10 seconds, such as one with an endless loop, is stopped with an
  error too.
- The script editor also lists **warnings** in yellow. Those don't stop the script. See
  [Warnings in the script editor](Luau.md#warnings-in-the-script-editor).
- When you **export**, every script is compiled ahead of time and the game ships only the compiled
  form, not your `.lua` source. A script with a mistake in it stops the export and is listed in its
  output.

### Editor-only code

Lines between `@editor` and `@end` only exist in the editor; the exported game doesn't have them.
`@export` ... `@end` is the opposite, and `@define NAME VALUE` gives a value a name. See
[Directives](Directives.md).

### Classes

A script can declare classes (`class Weapon ... end`) at its top level, next to its public fields
and callbacks, and make objects of them with `new`. Every script can use every class by name. See
[Classes](Classes.md).

## Public fields

A public field is a top-level variable the inspector can edit. Declare it with `public`, its
type, its name and a default:

```text
public <type> <name> = <default>
```

- The inspector label comes from the name: `moveSpeed` shows as "Move Speed".
- [`@tooltip "text"`](Directives.md#tooltip) on the line above shows the text when you hover the field.
- `public` only works at the top level of the script (not inside functions or blocks, and not with
  `local`).
- The default must be a plain value, because the editor reads it without running the script.
  `= <default>` is optional; without it the field starts at zero, empty or `nil`.
- Mistakes in a declaration (unknown type, wrong kind of default, a field declared twice) are
  shown in the inspector like a syntax error, and the script doesn't run until they're fixed.
- Names used by the engine can't be fields: every [callback](CallbackFunctions.md) name, `entity`,
  `sector`, `Global`, `GameTime`, `Input`, `Game` and `Debug`.
- If you delete or rename a field in the script, its saved value is dropped. A renamed field
  starts again from its default.

### Types

| Type | In Lua | Default value | Inspector |
|---|---|---|---|
| `number` / `float` | number | `1.5` | number box |
| `int` / `integer` | whole number | `3` | whole-number box |
| `bool` / `boolean` | boolean | `true` | checkbox |
| `string` | string | `"text"` | text box |
| `Vector2` / `Vector3` / `Vector4` | vector | `Vector3(0, 1, 0)` | 2 to 4 number boxes |
| `enum(A, B, C)` | whole number: `0` for A, `1` for B, ... | one of the options, e.g. `B` | dropdown |
| `Key` | a [`Key`](Input.md#keys) value | `Key.E` | dropdown of every key |
| `Entity` | [Entity](Entity.md) or `nil` | `nil` | entity picker |
| `Sector` | [Sector](Sector.md) or `nil` | `nil` | sector picker |
| `Wall` | [Wall](Wall.md) or `nil` | `nil` | wall picker |
| `Behaviour` / `Script` | [Behaviour](#behaviour-references) or `nil` | `nil` | picks one script on one entity |
| `Transform`, `Sprite`, `Model`, `Flipbook`, `ModelAnimation`, `AudioSource`, `PlayerController`, `Camera`, `Collider`, `Rigidbody`, `Pathfinder`, `MonsterAI`, `ParticleEmitter`, `Light` | that component or `nil` | `nil` | picks one component on one entity (an entity can have several) |
| `Asset` / `Texture` | the texture's path as a string (`""` if unset) | `nil` | texture picker |
| `Shader` | a `.glsl` file's path as a string, or `nil`, for the [Renderer](Renderer.md) table | `nil` | shader picker |
| `FlipbookAsset` | the `.fpk` file's path as a string (`""` if unset), ready for [`flipbook:Play`](Flipbook.md#scripting) | `nil` | flipbook picker |
| `T[]`, such as `number[]` | a [list](#lists-and-dictionaries) of any type here | `{1, 2, 3}` | rows to add, move and delete |
| `Dictionary<K, V>` | a [table](#lists-and-dictionaries) of values by key | `{apple = 5}` | rows with a key and a value |

### Lists and dictionaries

A public list or dictionary holds any number of values. In the inspector it folds out: **+ Add** makes a
row, dragging a row by its number moves it, and its **⋮** menu duplicates or deletes it. **↺** brings back
the values written in the script: changing those doesn't change objects that already have the script.

```lua
public number[] waveSizes = {3, 5, 8}
public Entity[] spawnPoints
public Dictionary<string, int> prices = {apple = 5, ["big pear"] = 7}
public Dictionary<Key, string> actions = {[Key.E] = "use", [Key.F] = "kick"}
public Dictionary<string, number[]> dropChances = {rat = {0.5, 0.1}}

function Start()
    for i, point in ipairs(spawnPoints) do
        Debug.Print(i, point.name)
    end
    for name, price in pairs(prices) do
        Debug.Print(name, price)
    end
end
```

- The items and values can be any field type, also another list or dictionary, as deep as you like.
- A dictionary's keys are `string`, `int`, `enum(...)` or `Key`.
- Without a default, or with nothing in the inspector, the script gets an empty table, never `nil`.
- Every script gets its own table. Changing it while the game runs doesn't change another script's,
  or what is set in the inspector.
- A list leaves out references that are empty or whose target is gone, so it has no holes. A
  dictionary has no entry for them.
- `pairs` goes through a dictionary in no particular order, not the inspector's.
- If two entries have the same key, the first one counts (the inspector warns about it).
- A class can have these fields too: `string[] tags`. Every object starts with its own empty one.
- Change Component Field dispatches can't set them. Use a `public function` for that.

#### In a Visual Script

Pick **List** or **Dictionary** as the type of a variable or parameter, then the type of what's in it. Fill it in
under **Starts as**; a public one can also be changed in the inspector. The first item of a list is `1`, as in Lua. These are the
blocks:

| Lists | Dictionaries |
|---|---|
| `List` makes one from values | `Dictionary` makes one from keys and values |
| `get`, `set` an item by its index | `get`, `set` a value by its key |
| `add` at the end, `insert` at an index | |
| `remove` a value, `remove index` | `remove key` |
| `length of`, `contains`, `index of` | `count of`, `contains key`, `keys` or `values of` as a list |
| `sort` ascending or descending | |
| `copy of`, `clear` | `copy of`, `clear` |
| `for each in`, under Flow | `for each key and value in`, under Flow |

A block knows what is in the list, so only fitting values go in: a number can't be added to a list of entities.

Reference fields (Entity, Sector, Wall, Behaviour, components) store the target's **ID**, so they
survive renames. If the target is deleted, the field is `nil` when the level starts. A component
field stores the exact component, so it still points at the same one when the entity's other
components of that type are added, removed or reordered. Component fields saved before entities
could have several components of a type load empty: pick the component again in the inspector.

Entity, Sector, Wall and component fields can also be filled by dragging an entity, sector or wall
from the hierarchy (or an entity straight off the level) onto the field. On a component field, the
dropped entity's **first** component of that type is picked, and an entity without one isn't
accepted. The dropdown picks any of them.

```lua
public number speed = 40
public enum(Idle, Patrol, Chase) mode = Patrol
public Key useKey = Key.E
public Entity target = nil
public Rigidbody targetBody = nil
public Sector door = nil

function Start()
    if mode == 2 then Debug.Print("starting in Chase mode") end
end
```

## Behaviour references

A **Behaviour** is a handle to one script instance on some entity. You get one from:

- `entity:GetScript("Health")`: the first attached script whose file name is `Health`. Matching
  uses only the last part of the path, so `"Health"` also finds `Player/Health`. If several
  match, you get the first.
- `entity:GetScriptById(id)` or `entity:GetScripts()` (all of them);
- a public field of type `Behaviour`.

Through the handle you can reach the target script's **globals**, variables and functions alike:

| Access | Meaning |
|---|---|
| `ref.isValid` | `false` if there's no such script, or it has been destroyed. Always check it. |
| `ref.entity` | The entity the script is on. |
| `ref.enabled` | The script's own Enabled switch (read/write). |
| `ref.someVariable` | Reads a global of the target script. |
| `ref.someVariable = v` | Writes a global of the target script. |
| `ref:SomeFunction(a, b)` | Calls a function of the target script. |

`GetScript` never returns `nil`. When nothing matches, it returns a handle with `isValid == false`,
and reading anything through it gives `nil`.

### Calling functions: `public function`

Declare a function that other scripts call with `public function`:

```lua
-- Scripts/Health.lua
public number maxHealth = 100

health = 0 -- global, so other scripts can read it

function Start()
    health = maxHealth
end

public function TakeDamage(amount)
    health = math.max(0, health - amount)
    if health == 0 then entity:Destroy() end
end

public function Heal(amount)
    health = math.min(maxHealth, health + amount)
end
```

```lua
-- Anywhere else
local hp = target:GetScript("Health")
if hp.isValid then
    hp:TakeDamage(25)
    Debug.Print("HP left:", hp.health)
end
```

Inside the target function, `entity` and every other global are the **target's**, not the caller's.

`ref:Fn(a, b)` is Lua shorthand for `ref.Fn(ref, a, b)`: the handle goes in as the **first**
argument. `public function` adds a hidden first parameter that receives it, so `TakeDamage(amount)`
gets `25`, not the handle. The script's own calls, like `TakeDamage(5)` inside `Health.lua`, work
as written. Call it with a colon from other scripts; `hp.TakeDamage(25)` with a dot puts `25` in the
hidden parameter.

Rules for public functions, all reported like a syntax error:

- Only at the top level, with a plain name: not `local`, not `public function a.b()` or
  `a:b()`, and not a [callback](CallbackFunctions.md) or other engine name.
- It can only be **called** by name, not used as a value: `pcall(TakeDamage, 5)` or
  `onHit = TakeDamage` are errors. Wrap it instead: `onHit = function(...) TakeDamage(...) end`.
  The exception is the first argument of an [Invoke function](Invoke.md): `Invoke(TakeDamage, 1, 5)`.
- No `local`, parameter or loop variable with the same name, and no second definition.

A function without `public` can still be called through a reference, but it then gets the handle
as its first parameter.

[Flipbook frame events](Flipbook.md#frame-events) call their function by name with only the frame
name, so an event function must **not** be `public`.

Only variables declared **without** `local` are visible through a reference. `local` variables stay
private.

## Sector scripts

Scripts attached to a sector:

- use `sector` instead of `entity`;
- also get `OnEntityEnter` / `OnEntityExit`, but **not** the collision, trigger or sector-change
  callbacks;
- have no entity-style Enabled switch other than their own **Enabled** box;
- **can't** be reached with `GetScript` or a `Behaviour` field. Talk to them through the shared
  `Global` table, or let the sector script find the entities it needs itself;
- are ordered after all entity scripts.

## In the editor

| Field | Notes |
|---|---|
| **File Name** | The script, as a path inside `Assets` without `.lua`. Drag a `.lua` file onto it. |
| **Open File** | Opens the script in the script editor. Shown once a file is set, on entity and sector scripts, in every editor. |
| **Enabled** | The script's own on/off switch. |
| *public fields* | One control per `public` field in the script, as described [above](#types). |

## Examples

### A shared score

```lua
-- Scripts/Score/Coin.lua (coin with a trigger Collider)
public int value = 1

function OnTriggerEnter(other)
    if not other.hasPlayerController then return end
    Global.score = (Global.score or 0) + value
    entity:Destroy()
end
```

```lua
-- Scripts/Score/ScoreLabel.lua (UI entity with a Text)
local shown = -1

function Update()
    local score = Global.score or 0
    if score ~= shown then
        shown = score
        entity.uiText.text = "Score: " .. score
    end
end
```

### Switch between behaviours

```lua
-- Scripts/AI/Brain.lua
-- The entity also has "Patrol" and "Chase" scripts. Only one is enabled at a time.
public Entity player = nil
public number sightRange = 200

local patrol, chase

function Start()
    patrol = entity:GetScript("Patrol")
    chase = entity:GetScript("Chase")
end

function Update()
    if player == nil or not patrol.isValid or not chase.isValid then return end

    local d = mathT.Vector3Distance(player.transform.position, entity.transform.position)
    local seen = d < sightRange

    patrol.enabled = not seen
    chase.enabled = seen
end
```

### Events between scripts

```lua
-- Scripts/Events/Button.lua (entity with a trigger Collider)
-- Anything can listen with: Global.onButton = function(name) ... end
function OnTriggerEnter(other)
    if other.hasPlayerController and Global.onButton ~= nil then
        Global.onButton(entity.name)
    end
end
```

```lua
-- Scripts/Events/Listener.lua (can be a sector script)
function Start()
    Global.onButton = function(buttonName)
        Debug.Print("Button pressed:", buttonName)
        if sector ~= nil then sector:MoveFloorTo(1, 64, 40) end
    end
end
```

Remember to mutate `Global` (`Global.x = ...`) rather than replace it (`Global = {}`), which
would only change your own script's copy of the variable.

For a fuller event bus, timers and other helpers, see
[`docs/scripts/13_utilities.md`](../scripts/13_utilities.md).
