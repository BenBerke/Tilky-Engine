# Visual Scripting Blocks

This page explains the general-purpose blocks in a [Visual Script](VisualScripting.md) and how to find the rest. There are over a
thousand blocks in total, covering nearly everything available to Lua scripts.

**Search is the quickest way.** Press `Ctrl+F` to search all blocks, or click a field and type to search only
the blocks that fit it. Hover over a block to see its description.

## Events

| Header | Events |
|---|---|
| **Lifecycle** | `On Start`, `On Update` (every frame), `On Fixed Update`, `On Enable`, `On Disable`, `On Destroy` |
| **Physics** | `On Collision` and `On Trigger`: `Enter`, `Stay` or `Exit`. `On Teleport`. |
| **Sectors** | `On Entity Enter` and `Exit`, for scripts on a sector. `On Sector Change`, for scripts on an entity. |
| **UI** | `On Click`, `On Release`, `On Hover Enter`, `On Hover Exit` |
| **Pathfinder**, **Monster AI** | `On Pathfinder Arrived`, `On Target Spotted`, `On Pain`, `On Death` and more |
| **Levels and Saves** | `On Level Loaded`, `On Save Game`, `On Load Game` |

For details on when each event runs, see [Callback Functions](CallbackFunctions.md).

## Flow

| Block | What it does |
|---|---|
| `if` | Runs the blocks inside it if the condition is true, or the blocks under `else` if it's false. `else` is optional. |
| `while` | Repeats while the condition is true. If it never becomes false, the game freezes until the engine stops the script after 10 seconds. |
| `for ... to` | Repeats a set number of times. For example, `for 1 to 10` runs ten times. `Index` is the current number. |
| `for each in` | Runs once for each `Item` in a list. |
| `for each key and value in` | Runs once for each entry of a dictionary, in no particular order. |
| `after ... seconds` | Runs the blocks inside it after a delay. The blocks below it continue immediately. |
| `break` | Exits the loop. |
| `continue` | Skips to the next iteration of the loop. |
| `return` | Ends the current event or function. |
| `--` | A comment. It has no effect on the script. |

An `after` that is still waiting isn't kept in a [saved game](SavingAndLoading.md).

## Logic, Maths and Text

| Block | What it does |
|---|---|
| `<` `<=` `>` `>=` | Compare two numbers. |
| `==` `!=` | Check whether two values are equal or different. |
| `AND` `OR` `XOR` `NAND` `NOR` `XNOR` | Combine two conditions. All of these, and the comparisons above, are one block with a dropdown. |
| `NOT` | Turns true into false, and false into true. |
| `!= nil` | Checks whether a value exists, such as whether an entity was found. |
| `if ... then ... else ...` | Returns one of two values, depending on a condition. |
| `+` `-` `*` `/` `%` `^` | Arithmetic, one block with a dropdown. `%` is the remainder of a division, and `^` is exponentiation. |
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

Setting a variable to another list doesn't copy the list. Both variables refer to the same list, so changing one also changes the other.
To create a separate list, use `copy of`.

Getting a key that isn't in the dictionary returns `nil`. Check with `contains key` first.

## Your own functions

A function is a reusable stack of blocks that can be run from several places.

1. Add a `function` block from **Functions** and click its name to change it.
2. Press **+** on it for each value it needs (a **parameter**), and give that a name and a type.
3. Put blocks under it.
4. Run it with a `call` block. Click the name in it to pick the function.

To return a result, use `return` with a value. The `call` block can then be placed in a field. Renaming a function also renames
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

## Engine blocks

The other headers are the engine's own types: **Entity**, **Components**, **UI**, **Level Geometry** (sectors and walls), **Input**,
**Audio**, **Rendering** and **Game**. In them, blocks are sorted into:

- **Get**: read something, such as `Position of`.
- **Set**: change it.
- **Actions**: do something, such as `Destroy` or `Play`.

The blocks you are most likely to need come first under each header, and in search results too.

Blocks that change a component need to know which one. For example, place `Light of (this entity)` in the empty field of
`set Intensity of ( ) to 2`. Clicking the field adds it for you.

Each block does what the Lua function or property of that name does, so the [reference pages](README.md) explain them all.
