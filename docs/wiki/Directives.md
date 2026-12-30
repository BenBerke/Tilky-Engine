# Directives: @editor, @export, @define and @tooltip

Directives are lines that start with `@`. They change a script before it runs:

| Directive | What it does |
|---|---|
| [`@editor`](#editor-and-export) ... `@end` | The lines in between only exist in the editor (and in Play). Export removes them from the game. |
| [`@export`](#editor-and-export) ... `@end` | The lines in between only exist in the exported game. The editor and Play skip them. |
| [`@define NAME VALUE`](#define) | Every `NAME` after this line becomes `VALUE`, in this script only. |
| [`@tooltip "text"`](#tooltip) | Shows the text when the mouse is over the next public field in the inspector. |

```lua
@define MAX_AMMO 200

@editor
-- Testing help: never shipped.
function Update()
    if Input.GetKeyDown(Key.F5) then ammo = MAX_AMMO end
end
@end

public number ammo = 50
```

There's nothing else: no `@if`, no macros and no project-wide names.

## Where a directive can go

A line is a directive when its **first character after any spaces or tabs** is `@`. Indenting is
fine:

```lua
function Start()
    @editor
    Debug.Print("Started " .. entity.name)
    @end
end
```

An `@` anywhere else on a line isn't a directive, and neither is a line inside a `[[ long string ]]`
or a `--[[ long comment ]]`.

A directive line, and every line a block removes, turns into an empty line. Error messages
therefore still point at the line numbers you see in the script editor.

## @editor and @export

```lua
@editor
Debug.Print("Only while testing")
@end

@export
Debug.Print("Only in the shipped game")
@end
```

- `@editor` blocks run in Play and in the Scene view, and are **removed** from the exported game.
  The exported game doesn't just skip that code: it isn't in the game's files at all.
- `@export` blocks are the opposite. Only the exported game has them.
- Every block ends with `@end`.
- Blocks **don't nest**. `@editor` inside `@export` (or inside another `@editor`) is an error.
- Anything after `@editor`, `@export` or `@end` on the same line must be a `--` comment.

A block works on lines, not on Lua code. So a block can cut through an `if` or a function, and the
script still has to make sense **without** the block. This works in the editor but not in the
exported game:

```lua
@editor
if Game.isEditor then
@end
    Debug.Print("hello")
end      -- in the exported game this `end` has no `if`
```

The script editor checks both versions as you type. An error that only the exported game would
have is shown as **"In the exported game: ..."**. Export checks the exported version too, and
refuses a script that is broken there.

### Public fields in a block

A [public field](Script.md#public-fields) declared inside an `@editor` block doesn't exist in the
exported game, so whatever the inspector set for it is not used there. One declared inside an
`@export` block isn't shown in the inspector at all, and starts at its inline default in the
game.

### Compared with Game.isEditor

[`Game.isEditor` and `Game.isExported`](Game.md#iseditor-and-isexported) are checked while the
game runs, so both branches are always in the game. Use them when you want to switch at run time.
Use `@editor` when the code shouldn't ship at all, such as cheats or test shortcuts.

## @define

```lua
@define JUMP_HEIGHT 1.5
@define GREETING "Welcome back"   -- a trailing comment isn't part of the value

function Start()
    Debug.Print(GREETING)
    entity.transform.position.y = entity.transform.position.y + JUMP_HEIGHT
end
```

`@define NAME VALUE` swaps the word `NAME` for `VALUE` on every line **after** it, before the script
runs. It is a plain swap of words:

- Only the whole word is swapped: `JUMP_HEIGHT_MAX` stays as it is.
- Strings and comments are left alone: `"JUMP_HEIGHT"` stays a string.
- Every other place the word appears is swapped, including after a dot (`obj.JUMP_HEIGHT`).
- `VALUE` is the rest of the line, minus a trailing `--` comment. It can be anything that fits on
  one line: a number, a string, `Vector3(0, 1, 0)`, `entity.transform`.
- A define only applies to the script it's in.
- A `@define` inside an `@editor` or `@export` block only exists in that version of the game. So
  each version can have its own value:

```lua
@editor
@define START_LIVES 99
@end
@export
@define START_LIVES 3
@end
```

These are errors:

| Written | Why |
|---|---|
| `@define SQR(x) x * x` | No macros: a define can't take arguments. |
| `@define end 1` | Lua keywords can't be redefined. |
| A name defined twice | Each name is defined once per script. |
| `@define NAME` | The value is missing. |

## @tooltip

```lua
@tooltip "How fast the player walks, in units per second"
public number speed = 40

@tooltip "Damage per hit."
@tooltip "Armor halves it."
expose int damage = 10
```

Hover the field in the inspector (of an entity, a sector or a prefab) to see the text. The script
editor shows it too: hover the field's name, or select it in autocomplete, also from another script
(`GetScript("Health").maxHealth`).

- It belongs to the `public` or `expose` variable declared next. Only empty lines, comments and
  other directives can be in between; anything else is an error.
- Several `@tooltip` lines above one field are one line of text each. `\n` in the text starts a
  new line as well, and long lines wrap.
- The text goes in `"` or `'` quotes. Write `\"` for a quote inside it.
- A list or dictionary shows it on its name, not on its rows.
- The name always shows it. A value with help of its own, such as the entity picker, shows that instead.
- Exported games don't contain the texts.

In [Visual Scripting](VisualScripting.md), a public variable has a **Tooltip** box instead.

## In the script editor

- Directive lines have their own colour, **Preprocessor** in the script editor's colour settings.
- Type `@` at the start of a line to get a list of the directives.
- Names you `@define` show up in autocomplete on the lines below the define, labelled `define`.
- Mistakes, such as an unknown `@word`, a missing `@end` or a nested block, are listed in the
  Problems panel with their line.

External editors such as VS Code with the Lua extension don't know about directives, and mark the
`@` lines as errors. That doesn't affect the game.
