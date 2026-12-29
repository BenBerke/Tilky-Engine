# Luau, the Scripting Language

Tilky's scripts are written in [Luau](https://luau.org): the Lua language, made faster and with
optional **types**. If you know Lua, you know almost all of it. Script files still end in `.lua`.

New to scripting? Read [Getting Started](GettingStarted.md) first. You don't need anything on this
page to write a working script.

- [Shorter ways to write things](#shorter-ways-to-write-things)
- [Types](#types)
- [Warnings in the script editor](#warnings-in-the-script-editor)
- [The first line](#the-first-line)
- [A Vector3 is a value](#a-vector3-is-a-value)
- [What scripts can't do](#what-scripts-cant-do)
- [If you know Lua 5.4](#if-you-know-lua-54)

---

## Shorter ways to write things

| Luau | The same as |
|---|---|
| `health -= 10` | `health = health - 10`. Also `+=`, `*=`, `/=`, `//=`, `%=`, `^=` and `..=`. |
| `` `{name} has {health} HP` `` | `name .. " has " .. health .. " HP"`. Any expression can go in the braces. |
| `local text = if alive then "ok" else "dead"` | An `if` block that sets `text`. It always needs an `else`, and has no `end`. |
| `continue` | Skips to the next round of a loop. |
| `for _, enemy in enemies do` | `for _, enemy in ipairs(enemies) do` |

```lua
function Update()
    for _, enemy in Game.FindEntitiesWithTag("Enemy") do
        if not enemy.enabled then continue end
        local away = enemy.transform:DistanceTo(entity)
        Debug.Print(`{enemy.name} is {if away < 100 then "close" else "far"}`)
    end
end
```

`transform.position.y += 5` works too.

## Types

You can write what a variable, a parameter or a result is. Types are never required:

```lua
local lives: number = 3
local target: Entity? = nil           -- an Entity or nil
local enemies: { Entity } = {}        -- a list of entities

local function Damage(who: Entity, amount: number): boolean
    local body = who.rigidbody
    if body ~= nil then body:Stop() end
    return amount > 50
end
```

| Type | What it is |
|---|---|
| `number`, `string`, `boolean`, `nil`, `any` | The basic ones. `any` turns checking off for that value. |
| `Entity`, `Transform`, `Sector`, `Rigidbody`, `Vector3`, ... | Every type in this reference, by its name. |
| `T?` | A `T` or `nil`. |
| `{ T }` | A list of `T`. |
| `{ name: string, count: number }` | A table with these fields. |
| `(number, string) -> boolean` | A function. |

Give a type your own name with `type`:

```lua
type Item = { name: string, count: number }

local bag: { Item } = { { name = "Key", count = 1 } }
```

Types are for you and the script editor. The game ignores them while it runs, so a wrong type
doesn't stop a script.

[Public fields](Script.md#public-fields) have their own way to write a type, in front of the name:
`public number speed = 40`. The same goes for the fields of a [class](Classes.md). There a dictionary is written
`Dictionary<string, number>`, which is Luau's `{[string]: number}`.

## Warnings in the script editor

The built-in script editor checks a script a moment after you stop typing. What it finds is listed
under the code:

- **Errors** (red): the script can't run until they're fixed, such as a missing `end`.
- **Warnings** (yellow): the script runs, but something in it looks wrong.

Click one to go to its line. These are warnings in every script:

| Mistake | Warning |
|---|---|
| `Game.Raycst(...)` | `Key 'Raycst' not found in table 'Game'` |
| `print(helth)` when there is no `helth` | `Unknown global 'helth'; consider assigning to it first` |
| `entity:HasTag()` | `the function 'entity.HasTag' will error at runtime if it is not called with 2 arguments, but we are calling it here with 1 arguments` |
| `mathT.Clamp("a", 1, 2)` | `the function 'mathT.Clamp' expects to get a number as its 1st argument, but is being given a string` |
| `entity.transform.forward = aim` | `Property forward of type 'Transform' is read-only` |

The object in front of a `:` counts as an argument, which is why `entity:HasTag()` says 1 and 2.

## The first line

A comment on the first line of a script changes how it is handled:

| First line | |
|---|---|
| `--!strict` | Reports everything that doesn't fit the types, also a value that may be `nil`: `entity.rigidbody:Stop()` gets a warning until you check that there is a rigidbody. |
| `--!nocheck` | No warnings at all. |
| `--!native` | Turns the script into machine code. Only for long calculations in one script; ordinary scripts gain next to nothing. |

## A Vector3 is a value

A `Vector3` works like a number: you can't change a part of one that is in a variable, you make a
new one.

```lua
local p = entity.transform.position
p = Vector3(p.x, 50, p.z)               -- `p.y = 50` is an error
entity.transform.position = p

entity.transform.position.y = 50        -- straight on the component works
```

See [Vector2, Vector3, Vector4](Vector.md#vectors-in-variables).

## What scripts can't do

Scripts run in a **sandbox**, so a script you got from somebody else can't harm your computer:

- There is no `os`, `io`, `require`, `load` or `debug`. Scripts can't open files or programs.
  [Saving](SavingAndLoading.md) keeps values between games.
- Scripts can't change the engine's own tables, such as `Game`, `mathT` or `math`. Put what you
  want to share in [`Global`](Global.md).
- A script that runs for more than **10 seconds** without finishing is stopped with an error that
  names the line, so an endless loop doesn't freeze the editor or the game for good.

There are no coroutines either. See [Invoke](Invoke.md) for doing something later.

Scripts have Lua's `math`, `string`, `table`, `bit32` and `utf8` libraries.

## If you know Lua 5.4

| Lua 5.4 | Luau |
|---|---|
| `goto` | Not there. Use `continue`, `break` or a function. |
| `local x <const> = 5` | Not there. Write `local x = 5`. |
| `a & b`, `a \| b`, `a << 2` | `bit32.band(a, b)`, `bit32.bor(a, b)`, `bit32.lshift(a, 2)` |
| Whole numbers are a separate kind: `10 / 2` prints `5.0` | One kind of number: `10 / 2` prints `5`. Whole numbers are exact up to 9007199254740991 (2^53 - 1). |
| `math.type`, `math.tointeger` | Not there. `x % 1 == 0` tells whether a number is whole. |

`a // b` and `math.atan(y, x)` work as in Lua 5.4.

Games exported with an older version of the engine keep working as they are. To use a newer
engine, export the game again.
