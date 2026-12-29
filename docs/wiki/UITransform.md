# UI Transform

**Inspector name:** UI Transform · **Lua:** `entity.uiTransform` · **Public field type:** not available

The UI Transform places a UI element on the screen. It is to UI entities what the
[Transform](Transform.md) is to world entities: every UI entity has one, and the
[Image](UISprite.md) and [Text](UIText.md) components draw inside the rectangle it describes.

Its layout model is **anchors + pivot + offset**. Elements can stick to a corner or an edge of the
screen, or stretch with it, so a HUD keeps its layout at any window size. Elements can also be put
inside a [parent](#parents), and then do the same with the parent's rectangle.

## How it works

All values are in **screen space**:

- `(0, 0)` is the **top-left** corner of the window and `(1, 1)` the **bottom-right**. Y grows
  **downward**.
- **Anchors** and **pivot** are fractions from `0` to `1`.
- **Position** and **scale** are in **pixels**, or in pixels at the UI Reference Height with
  [Scale UI With Screen](#scale-ui-with-screen) on.

The rectangle is recalculated every frame from the current window size.

### Anchors

The anchors say which point, or which part, of the screen the element is attached to.

- **Min Anchor = Max Anchor** (the default, `0.5, 0.5`): the element is attached to that **point**
  of the screen. Its size is `scale` in pixels. Examples: `0, 0` is the top-left corner,
  `1, 0` the top-right, `0.5, 1` the bottom middle.
- **Min Anchor ≠ Max Anchor on an axis**: the element **stretches** along that axis to cover the
  span between the two anchors, and `scale` is ignored for that axis. For example, Min `0, 0` and
  Max `1, 0` makes a bar across the whole top of the screen, `scale.y` pixels tall.

Each axis is handled separately, so an element can stretch horizontally and have a fixed height.

### Pivot

The pivot is the point **of the element itself** that is placed on the anchor, as a fraction of
the element's size. `0.5, 0.5` centres the element on the anchor, `0, 0` puts its top-left corner
there, and `1, 1` its bottom-right. Match the pivot to the anchor for corner elements: anchor
`1, 0` with pivot `1, 0` keeps a top-right element fully on screen.

### Position

`position` is an offset **in pixels** from the anchor point. Positive `x` moves right and positive
`y` moves **down**.

### Putting it together

```
anchor point  = screen size × anchor
top-left      = anchor point + position − size × pivot
size          = scale  (or the anchor span, on stretched axes)
```

On a stretched axis the element always covers the span between its anchors, whatever its pivot:
its top-left on that axis is `screen size × Anchor Min + position`.

Those results are readable as `resolvedPosition` (top-left corner) and `resolvedSize`.

### Rotation

`rotation` turns the element around its centre, in degrees. It applies to [Images](UISprite.md).
[Text](UIText.md) ignores it.

### Opacity

`opacity` (`0..1`) is multiplied with the alpha of everything the entity and its children draw, so
one number fades a whole panel. An invisible button can still be clicked: disable the entity to
stop that.

### Parents

A UI entity can have another UI entity as its **Parent** (Inspector > **Information**, or
`entity:SetParent(panel)`). Then:

- Its anchors are fractions of the **parent's rectangle** instead of the screen, so `1, 0` is the
  parent's top-right corner, and stretched anchors make it as wide as the parent.
- It moves and turns with the parent, and the parent's opacity fades it.
- It is disabled and deleted with the parent.
- The parent's `scale` is its size, so it doesn't make children bigger. Stretch their anchors for
  that.

Setting a parent, or taking it away, doesn't move the entity on screen (its position is worked out
again). `SetParent(panel, false)` keeps the numbers instead. Children don't draw above their parent
by themselves: with equal [Draw Orders](UISprite.md) the later image is on top, so give a panel's
background a lower Draw Order than what's on it. A UI entity's parent has to be a UI entity of the
same level or UI layout.

### Scale UI With Screen

**Project Settings > UI > Scale UI With Screen** multiplies every UI Transform's position and size
by `window height / UI Reference Height`, the same way [Font Size](UIText.md) always works. The UI
then looks the same at every resolution: `300` pixels wide at the default height of `1080` is `600`
on a 2160-pixel-tall screen.

It is on for new projects. In projects made before it existed it is off, and positions and sizes
are plain pixels.

## In the editor

UI entities are edited in the **UI** panel, a tab beside the Scene (**U** over the Map shows it, **U** again
goes back). **+ Add** in its toolbar makes one:

| Kind | What you get |
|---|---|
| **Image** | A white 100 × 100 rectangle. Give it a texture in the Inspector. |
| **Text** | A line of text. |
| **Button** | A dark rectangle with a label and a [UI Button](UIButton.md). |
| **Toggle** | A rectangle with a label and a [UI Toggle](UIToggle.md), grey while off and blue while on. |
| **Empty** | Only the UI Transform, 100 × 100. |

The entities are listed under **UI Entities** in the Hierarchy and edited in the Inspector, like
everything else: the same Inspector as a level entity's, without what only makes sense in the world
(**Snap to Wall**, **Height Mode**...). Double-click one in the Hierarchy to frame it.

| To | Do this |
|---|---|
| Move or resize without snapping | Hold **Ctrl** (or **Alt**) while dragging. Snapping, the grid and its size are under **View**. |
| Make an entity a child of another | Drag its row onto the other's in the Hierarchy. Drop it on the list's title to take it out. It stays where it is on the screen. |
| Change the order | Drag the row between two others. With the same **Draw Order**, what is lower in the list is drawn on top (and a text above an image). |
| Rename | **F2** |
| Copy, cut, paste | **Ctrl + C**, **Ctrl + X**, **Ctrl + V**, with the children. Also into another layout or level: there, what a copy points at outside itself is cleared. **Paste Here** in the canvas's right-click menu pastes at the cursor. |
| Group | **Ctrl + G** puts the selection under a new, empty parent. **Ungroup** takes it apart again. |
| Draw above or below everything else | **Arrange > Bring to Front** or **Send to Back**, which change the **Draw Order** |

The canvas is a game screen of the size picked in the toolbar (1920 × 1080 at first, or any custom
size). The panel's own size never changes the layout, only how large you see it, so try a few
sizes to check the UI on other screens. It is only a preview: it doesn't set the game's resolution.
**Fit** keeps the whole screen in view, and **M** fills the editor window with the panel.

An entity field of a script on the level's own UI can point at something in the level: press
**Pick**, then click it on the Map. UI layouts are shared between levels, so theirs can't.

| Field | Lua | Default | Notes |
|---|---|---|---|
| **Anchor Min** | `anchorMin` | `0.5, 0.5` | Fractions of the screen. **Anchor Preset** sets both anchors at once: corners, edges, centre, and horizontal, vertical or full stretch. |
| **Anchor Max** | `anchorMax` | `0.5, 0.5` | |
| **Pivot** | `pivot` | `0.5, 0.5` | Fraction of the element. **Pivot Preset** has the corners, edges and centre, and a box to drag the pivot in. |
| **Position** | `position` | `0, 0` | Pixels from the anchor. |
| **Scale** | `scale` | `1, 1` | **Size in pixels**. The default is a 1 × 1 pixel dot, so set a real size. |
| **Rotation** | `rotation` | `0` | Degrees. |
| **Opacity** | `opacity` | `1` | `0..1`, for this entity and its children. |
| **Resolved Layout** | `resolvedPosition`, `resolvedSize` | | The computed result, read-only. |

**Reset Transform**, in the component's **⋮** menu, puts every field back to its default.

### On the canvas

| Do this | To |
|---|---|
| Right-click | The same kinds as **+ Add**, centred on the cursor; on an element also Duplicate, Frame and Delete. |
| Drop a texture from the Asset Browser | Make an image of it, at the texture's own size (smaller if it wouldn't fit the screen). |
| Drop a UI prefab from the Asset Browser | Place it at the cursor. |
| Click | Select the topmost element under the cursor. Click the same spot again to select the one underneath. |
| Shift/Ctrl + click | Add the element to the selection, or take it out. |
| Drag on empty canvas | Box select every element the box touches. |
| Drag an element, the square or an arrow | Move the selection, with its children (an arrow moves along its axis only). |
| Drag a corner or edge handle | Resize; the opposite side stays put. Hold Shift to keep the aspect ratio. A stretched axis has no handles: its size comes from the anchors. |
| Drag the handle above the top edge | Rotate. |
| Arrow keys | Nudge the selection 1 pixel (10 with Shift). |
| Ctrl+D, Delete, Ctrl+Z / Ctrl+Y | Duplicate, delete, undo / redo. |
| F | Frame the selection (or the whole screen). |
| Escape | Cancel the drag, else deselect. |

While moving and resizing, edges and centres **snap** to the screen's edges and centre, to other
elements (**To Elements**), to the grid and to the safe area while those overlays are shown; a pink
guide shows what it snapped to. Rotation snaps to 15°. Hold Alt to ignore snapping, or turn
**Snap** off (N). Every key here can be rebound in **User Settings** (UI Editor groups).

**Arrange** aligns the selection's left/centre/right/top/middle/bottom edges: to its parent
(or the screen without one) when one element is selected, to their combined bounds when several are. **Distribute** spaces three or
more evenly.

## UI layouts

A UI layout is a UI kept in a file (`.uilayout`) that any number of levels can share: a HUD, a pause menu. Make one
in the Asset Browser with **Create > UI Layout (.uilayout)**, double-click it to edit it, and add it to a level in
**World Settings > UI Layouts**.

Scripts show and hide a whole layout with the `UI` table. `name` is the file's name without `.uilayout`:

| Function | Returns | |
|---|---|---|
| `UI.SetLayoutVisible(name, visible)` | | Shows or hides every UI entity of the layout. A hidden layout isn't drawn and its buttons don't respond, but its scripts and events keep running. It stays hidden in the next level if that level uses it too. |
| `UI.IsLayoutVisible(name)` | boolean | `false` while it's hidden with `SetLayoutVisible`. |

```lua
-- Hide the HUD while H is held, for screenshots.
function Update()
    if Input.GetKeyDown(Key.H) then UI.SetLayoutVisible("HUD", false) end
    if Input.GetKeyUp(Key.H) then UI.SetLayoutVisible("HUD", true) end
end
```

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its UI Transform is gone. |
| `anchorMin` | Vector2 | read/write | |
| `anchorMax` | Vector2 | read/write | |
| `pivot` | Vector2 | read/write | |
| `position` | Vector2 | read/write | Pixels. |
| `scale` | Vector2 | read/write | Size in pixels. |
| `rotation` | number | read/write | Degrees. |
| `opacity` | number | read/write | `0..1`, multiplied with everything the entity and its UI children draw. |
| `resolvedPosition` | Vector2 | read-only | Final top-left corner on screen, in pixels. Updated when the frame is drawn. |
| `resolvedSize` | Vector2 | read-only | Final size in pixels. |
| `resolvedRotation` | number | read-only | Its rotation with its parents' added. |
| `resolvedOpacity` | number | read-only | Its opacity with its parents' multiplied in. |

Set a whole vector (`ui.position = Vector2(10, 20)`) or one component (`ui.position.x = 10`).

## Examples

### Health bar that shrinks

An Image's [Fill](UISprite.md#fill) does this without a script when health is an event variable.
This one is for health that a script keeps.

```lua
-- Scripts/UI/HealthBar.lua (UI entity with an Image, anchored top-left, pivot 0, 0)
public Entity player = nil
public number fullWidth = 300

local health

function Start()
    if player ~= nil then health = player:GetScript("Health") end
end

function Update()
    if health == nil or not health.isValid then return end

    local fraction = mathT.Clamp01(health.health / health.maxHealth)
    local ui = entity.uiTransform
    ui.scale = Vector2(fullWidth * fraction, ui.scale.y)
end
```

Because the pivot is at the left edge, the bar shrinks toward the left.

### Slide in from off-screen

```lua
-- Scripts/UI/SlideIn.lua
public Vector2 from = Vector2(0, -200)
public number duration = 0.5

local target
local t = 0

function Start()
    target = entity.uiTransform.position
    entity.uiTransform.position = target + from
end

function Update()
    if t >= duration then return end

    t = math.min(t + GameTime.deltaTime, duration)
    local k = mathT.SmoothStep(0, 1, t / duration)
    entity.uiTransform.position = mathT.Vector2Lerp(target + from, target, k)
end
```

### Crosshair that spins while aiming

```lua
-- Scripts/UI/Crosshair.lua (Image anchored and pivoted at 0.5, 0.5)
function Update()
    local ui = entity.uiTransform
    if Input.GetMouseButton(Input.MouseRight) then
        ui.rotation = ui.rotation + 180 * GameTime.deltaTime
        ui.scale = Vector2(48, 48)
    else
        ui.scale = Vector2(32, 32)
    end
end
```
