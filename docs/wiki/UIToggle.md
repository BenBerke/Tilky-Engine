# UI Toggle

**Inspector name:** Toggle · **Lua:** `entity.uiToggle` · **Public field type:** not available

A Toggle is a [UI Button](UIButton.md) that stays on or off: a checkbox, a mute button, an option
in a settings menu. Each click flips its **State**.

## How it works

- It is clicked like a Button: the same rules for the cursor, for overlapping buttons and for
  pausing, the same [callbacks](UIButton.md#callbacks), and the same **Button Click**, **Button
  Release** and **Button Hover** events.
- It looks different while off and while on, see [Looks](#looks).
- It can [write to an event variable](#write-to-variable), and it follows the variable back.
- **Toggle Set True** and **Toggle Set False** events fire when its state changes.
- Only the entity's **first** Toggle does anything. A Button on the same entity does nothing.

## In the editor

In the **UI** panel, **+ Add > Toggle** makes one with an Image and a label. On an existing UI
entity, pick **Toggle** under **Add Component**.

| Field | Lua | Notes |
|---|---|---|
| **Interactable** | `interactable` | On by default. Off = clicks do nothing, Disabled look. It still follows its variable. |
| **State** | `state` | On or off when the level starts. With a variable, it comes from the variable's value instead. |
| **Write to Variable** | | The event variable it is linked to. |
| **While Off**, **While On** | `offNormalColor`, `onNormalColor`, ... | A tint and a texture for each state, see [Looks](#looks). |
| **Hover Sound / Click Sound** | `hoverSound`, `clickSound` | As a Button's. |

### Looks

**While Off** and **While On** each have the four states a Button has: **Normal**, **Hover**,
**Pressed** and **Disabled**, with a **Tint** and a **Texture**. They change the entity's first
[Image](UISprite.md).

You only need to fill in the textures that differ. An empty one uses, in this order:

1. its own set's **Normal** texture,
2. while on, the same state's texture from **While Off**, then **While Off**'s Normal,
3. the Image's own texture.

For a checkbox, set **While Off** Normal to the empty box and **While On** Normal to the ticked one.

### Write to Variable

The variable (level or global) is `1` while the toggle is on and `0` while it is off. The link goes
both ways:

- A click, or a script setting `state`, writes the variable straight away.
- When anything else changes the variable, the toggle follows. Any value but `0` is on.
- When the level starts, the toggle takes the variable's value, so an options menu shows the
  current setting.

## Events

On top of the Button's events:

| Event | Fires when |
|---|---|
| **Toggle Set True** | The toggle was turned on. |
| **Toggle Set False** | The toggle was turned off. |

They fire however the state changed: a click, a script, a **Change Component Field** dispatch or the variable.
They don't fire when the level starts. The **instigator** is the player, as for the Button's.

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Toggle is gone. |
| `state` | boolean | read/write | On or off. Setting it writes the variable. |
| `interactable` | boolean | read/write | `false` = no events or callbacks from the mouse. Setting `state` still works. |
| `isHovered`, `isPressed` | boolean | read-only | As a Button's. |
| `offNormalColor`, `offHoverColor`, `offPressedColor`, `offDisabledColor` | Vector4 | read/write | RGBA, each `0..1`. |
| `onNormalColor`, `onHoverColor`, `onPressedColor`, `onDisabledColor` | Vector4 | read/write | |
| `offNormalTexture`, `offHoverTexture`, `offPressedTexture`, `offDisabledTexture` | string | read/write | Image paths. |
| `onNormalTexture`, `onHoverTexture`, `onPressedTexture`, `onDisabledTexture` | string | read/write | |
| `hoverSound`, `clickSound` | string | read/write | Sound paths. `""` = none. |

In `OnClick()`, `state` is already the new one:

```lua
-- Scripts/UI/MuteToggle.lua (UI entity with an Image, a Text and a Toggle)
function OnClick()
    entity.uiText.text = entity.uiToggle.state and "Sound: Off" or "Sound: On"
end
```
