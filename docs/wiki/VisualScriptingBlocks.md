# Visual Scripting Blocks

What the blocks of a [Visual Script](VisualScripting.md) do. There are over a thousand, because nearly everything a Lua script
can use is a block. So this page explains the general ones and how to find the rest.

**Search is the quickest way.** Press `Ctrl+F`, or click a field and type there: that only finds blocks that fit it. Hover a block
to read what it does.

## Events

| Header | Events |
|---|---|
| **Lifecycle** | `On Start`, `On Update` (every frame), `On Fixed Update`, `On Enable`, `On Disable`, `On Destroy` |
| **Physics** | `On Collision` and `On Trigger`: `Enter`, `Stay` or `Exit`. `On Teleport`. |
| **Sectors** | `On Entity Enter` and `Exit`, for scripts on a sector. `On Sector Change`, for scripts on an entity. |
| **UI** | `On Click`, `On Release`, `On Hover Enter`, `On Hover Exit` |
| **Pathfinder**, **Monster AI** | `On Pathfinder Arrived`, `On Target Spotted`, `On Pain`, `On Death` and more |
| **Levels and Saves** | `On Level Loaded`, `On Save Game`, `On Load Game` |

[Callback Functions](CallbackFunctions.md) says exactly when each one runs.

## Flow

| Block | What it does |
|---|---|
| `if` | Runs what is in it when the condition is true, and what is under `else` when it isn't. `else` can stay empty. |
| `while` | Repeats as long as the condition is true. If it never turns false, the game hangs until the engine stops the script after 10 seconds. |
| `for ... to` | Repeats, counting. `for 1 to 10` runs ten times. `Index` is the number it is at. |
| `for each in` | Runs once for each `Item` in a list. |
| `for each key and value in` | Runs once for each entry of a dictionary, in no particular order. |
| `after ... seconds` | Runs what is in it later. The blocks under it don't wait. |
| `break` | Leaves the loop. |
| `continue` | Goes on with the loop's next turn. |
| `return` | Stops the event or function here. |
| `--` | A comment: a note for yourself. |

An `after` that is still waiting isn't kept in a [saved game](SavingAndLoading.md).

## Logic, Maths and Text

| Block | What it does |
|---|---|
| `<` `<=` `>` `>=` | Compare two numbers. |
| `==` `!=` | Whether two values are the same, or not. |
| `AND` `OR` `XOR` `NAND` `NOR` `XNOR` | Combine two conditions. All of these, and the comparisons above, are one block with a dropdown. |
| `NOT` | Turns true into false, and false into true. |
| `!= nil` | Whether there is anything there, such as an entity that was found. |
| `if ... then ... else ...` | One of two values. |
| `+` `-` `*` `/` `%` `^` | Arithmetic, one block with a dropdown. `%` is the rest of a division, `^` is to the power of. |
| `concat` | Joins two values into one text. Numbers work too. |

Under **Maths** are also the blocks of [mathT](mathT.md): random numbers, rounding, clamping, smooth movement and rotations.
**Vectors** has positions, directions and colors.

To make something move at the same speed on every computer, multiply its speed by `GameTime Delta Time`.

## Lists and Dictionaries

A **list** holds values in order. The first one is number `1`. A **dictionary** holds values by a key, such as a price by a name.

| Lists | Dictionaries |
|---|---|
| `List` makes one from values | `Dictionary` makes one from keys and values |
| `get`, `set` an item by its number | `get`, `set` a value by its key |
| `add` at the end, `insert` at a number | |
| `remove` a value (the first one like it), `remove index` | `remove key` |
| `length of`, `contains`, `index of` | `count of`, `contains key`, `keys` or `values of` as a list |
| `sort` ascending or descending, for numbers or text | |
| `copy of`, `clear` | `copy of`, `clear` |

Make a list or dictionary variable in the **Variables** tab, and fill it in there under **Starts as**. If it's public, each object
can have its own values in the Inspector.

In a `List` or `Dictionary` block, **+** adds another entry. Entries left blank don't count.

Setting a variable to another list doesn't copy it: both are then the same list, and changing one changes the other. Use
`copy of` for one of its own.

A key that isn't in the dictionary gives nothing (`nil`). Check with `contains key` first.

## Your own functions

A function is a stack you can run from several places.

1. Add a `function` block from **Functions** and click its name to change it.
2. Press **+** on it for each value it needs (a **parameter**), and give that a name and a type.
3. Put blocks under it.
4. Run it with a `call` block. Click the name in it to pick the function.

`return` with a value gives an answer back, and the `call` block can then go into a field. Renaming a function also renames
it where it's called.

A function can be run from outside too: by a **Call Lua Function** [dispatch](guide/09-Events-And-Dispatches.md) if it has no
parameters, and by other scripts.

## Other scripts

These are under **Functions**, and work with a `.lua` as well as a Visual Script:

| Block | What it does |
|---|---|
| `call ... of script ... with ...` | Runs a function of another script. **+** adds a value for a parameter. |
| `variable ... of script ...` | Reads a public variable. |
| `set variable ... of script ... to ...` | Changes one. |

The **script** field needs a script on an entity. Get it with a public variable of type `Behaviour`, picked in the Inspector, or
with the entity's `Get Script` block and the script's path, such as `Scripts/Health`.

Type the function's or variable's name exactly as it is in the other script. The editor can't check it.

## Everything else

The other headers are the engine's own types: **Entity**, **Components**, **UI**, **Level Geometry** (sectors and walls), **Input**,
**Audio**, **Rendering** and **Game**. In them, blocks are sorted into:

- **Get**: read something, such as `Position of`.
- **Set**: change it.
- **Actions**: do something, such as `Destroy` or `Play`.

The blocks you are most likely to need come first under each header, and in search results too.

To change a component, say which one: `Light of (this entity)` goes into `set Intensity of ( ) to 2`. Clicking the empty field
puts that in for you.

Each block does what the Lua function or property of that name does, so the [reference pages](README.md) explain them all.
