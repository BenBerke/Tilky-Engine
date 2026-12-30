# Visual Scripting

A **Visual Script** is a script made of blocks instead of text. It does what a [Lua script](Script.md) does, and you
attach and use it the same way. You don't need to know any Lua.

![The Visual Script editor](images/visual-scripting-window.png)

- This page: making a Visual Script, and how the editor works.
- [Visual Scripting Blocks](VisualScriptingBlocks.md): what the blocks do.
- [Visual Scripting Examples](VisualScriptingExamples.md): a coin, an automatic door, timed lamps and a price list.

## Create a Visual Script

1. In the Asset Browser, right-click a folder, choose **Create > Scripts > Visual Script (.vscript)** and enter a name.
2. Double-click the file to open it. New scripts start with two events: **On Start** and **On Update**.
3. Add blocks, then save with `Ctrl+S`.
4. Attach it to something:
   - **An entity:** add a **Custom Script** component and drag the file onto **File Name**.
   - **A sector:** add it in the **Scripts** section of the sector inspector. Use this for behaviour that belongs to a room.
5. Press Play.

Several Visual Scripts can be open at once, each in its own window or tab.

Don't give a `.lua` and a `.vscript` in the same folder the same name. The game would use the `.lua`, and the editor warns
you about it.

## How blocks work

There are three types of block:

| Type | Description | Example |
|---|---|---|
| **Event** | Starts a stack. The blocks below it run when the event happens. | `On Trigger Enter` |
| **Statement** | Performs an action. Statements snap together and run from top to bottom. | `set angle to 0` |
| **Value** | Provides a value to a field of another block. Value blocks are rounded. | `this entity`, `2 * 3` |

Value blocks that also perform an action, such as `Set Parent`, can be used as statements too.

Blocks that aren't connected to an event or a function don't run, so you can leave unused ones on the canvas.

### Fields

A field is a slot in a block that holds a value. Click an empty field to fill it:

- If there is an obvious choice, it's added automatically. For example, a `Vector3` field gets a `Vector3` block, and an `Entity`
  field gets `this entity`.
- Otherwise a menu opens. Type a value, pick a variable or a value of the event, or search for a block that fits.

![Filling in a field](images/visual-scripting-field.png)

You can also drag a block or a variable onto a field. Its type must match, so a number can't be used where an entity is needed.

- **Swap a block:** right-click the field and pick **Change value...**. The previous block is placed next to the stack.
- **Edit a typed value:** click it.
- **Some fields can stay empty**, such as `Template` and `Color` on `Game.MessageBox Show`. The default value is then used. The
  editor shows a problem if a required field is empty.
- **Dropdowns** change what a block does: `Enter` on `On Trigger Enter` can also be `Stay` or `Exit`.
- **+** on a block adds another field, such as one more item for a `List`.

### Event and loop values

Some blocks provide a value to the blocks inside them. For example, `On Trigger` provides `Other`, the entity that touched the trigger,
and `for each in` provides `Item`, the current item in the loop. Drag the value from the block onto a field, or pick it from the field's
menu. It can only be used inside the block that provides it.

### This entity, this sector

**this entity** is the entity the script is on, and **this sector** the sector it is on. They are at the top of the
**Variables** tab. Use `this entity` in entity scripts and `this sector` in sector scripts.

## Variables

A variable remembers a value between events. Make one in the **Variables** tab with **+ Add variable**.

![The Variables tab](images/visual-scripting-variables.png)

- **Name:** letters, digits and `_`, not starting with a digit.
- **Type:** a number, a `bool` (true or false), a `string` (text), an `Entity`, a `Sector`, a `Texture` and so on. It can also be
  a **List** or a **Dictionary**, then pick what is in it.
- **Starting value:** what the variable holds when the game starts. For a list or dictionary, open **Starts as** and press
  **+ Add**. Objects and assets, such as an `Entity` or a `Texture`, can only be picked in the Inspector.
- **Public:** the variable shows in the Inspector, so each entity or sector can have its own value, and other scripts can use
  it. New variables are public. See [public fields](Script.md#public-fields).
- **Tooltip:** for a public variable, the text shown when the mouse is over it in the Inspector.

Drag the dot in front of the name onto a field to use the variable. The `set` and `change` blocks under **Variables** give it a
new value.

To refer to another object in the level, create a public `Entity` or `Sector` variable and pick the object in the Inspector. Using the
variable while nothing is picked causes an error at runtime. Use the `!= nil` block to check it first.

## Editor controls

| Do this | To |
|---|---|
| Click a block in the list, or drag it onto the canvas | Add it |
| Right-click the canvas | Add a block there |
| Drag a block | Move it and all blocks below it |
| Hold **Left Alt** while dragging a block | Move only that block |
| Drag a block onto the block list | Delete it |
| Drag on the empty canvas | Select blocks |
| `Ctrl` + click, `Ctrl` + drag | Add to the selection |
| Middle mouse, or hold `Space` and move the mouse | Pan |
| Mouse wheel | Zoom |
| `J` | Show all blocks |
| `F` | Show the selection |
| `Escape` | Cancel a drag, or select nothing |

| Key | Does |
|---|---|
| `Ctrl+S` | Save |
| `Ctrl+Z`, `Ctrl+Y` | Undo, redo |
| `Ctrl+C`, `Ctrl+X`, `Ctrl+V` | Copy, cut, paste. Also between two Visual Scripts. |
| `Ctrl+D` | Duplicate |
| `Ctrl+A` | Select everything |
| `Ctrl+E` | Disable or enable the selected blocks. A disabled block doesn't run. |
| `Ctrl+F` | Search the blocks |
| `Delete` | Delete the selection |

`Space`, `J` and `F` are the Map's keys for the same things, and can be changed in **User Settings**. Hover the **?** button for this list with the keys you have set.

The toolbar has, from left to right: save, undo, redo, show the script, copy as Lua, show all blocks, line the blocks up, the
zoom (click for 100%) and help.

## Fixing problems

Blocks with a problem get a red outline, and the problems are listed at the bottom. Click one to go to its block.

![A problem](images/visual-scripting-problem.png)

| Problem | What to do |
|---|---|
| `"Entity" is empty.` | Fill in the field with that name. |
| `What's in "value" doesn't fit there.` | The block or variable is of another type. Often a variable's type was changed. |
| `There is already a block for this event.` | A script can have each event once. Put everything under one of them. |
| `This block has to be plugged into another one.` | A value block sits in a stack. Put it in a field. |
| `"Other" can only be used inside the block it comes from.` | Move the block under the event or into the loop. To use the value elsewhere, `set` a variable to it. |
| `This block only works inside a loop.` | `break` and `continue` need a `while` or a `for` around them. |

A script with problems can be saved, but it doesn't run until they are fixed.

## From blocks to Lua

The engine turns the blocks into a Lua script. **Show the script made from the blocks** shows it beside them. Click a line to
find its block. It's a good way to learn Lua.

![The script made from the blocks](images/visual-scripting-code.png)

The conversion only works in one direction: Lua can't be converted back into blocks. To continue in Lua, press **Copy as Lua**, create a
**Lua Script** with a different name and paste the code into it. Then attach the new script in place of the Visual Script.

## Limitations

Blocks can't:

- Define [classes](Classes.md) or use [directives](Directives.md).
- Pass a function as a value. To delay an action, use the `after` block.
- Have a public `enum` variable.

A Visual Script can use [other scripts](VisualScriptingBlocks.md#other-scripts), so one part of your game can be in Lua and the
rest in blocks.
