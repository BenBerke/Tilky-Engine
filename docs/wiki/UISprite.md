# UI Sprite

**Inspector name:** Image · **Lua:** `entity.uiSprite` · **Public field type:** not available

An Image draws a picture on the HUD, on top of the game: crosshairs, health bar backgrounds,
icons, a logo. It fills the rectangle of the entity's [UI Transform](UITransform.md).

## How it works

- The texture is stretched to fill the UI Transform's rectangle exactly (`resolvedPosition`,
  `resolvedSize`). For an undistorted picture, turn on **Keep Aspect**, or give the UI Transform
  the same aspect ratio as the image.
- It turns with the UI Transform's `rotation`.
- It isn't affected by any sector's light. The texture's own transparency is kept.
- **Color** multiplies the texture. Its alpha makes the whole image see-through: `0.5` is half
  transparent, `0` hides it.
- With no texture, the Image is a solid rectangle of its **Color**: panels, bars, fades. Turn
  **Fill When Empty** off and it draws nothing until it has a texture, for an image a script fills
  in later. The UI panel shows it only as an outline, when hovered or selected.
- **Draw Order** decides what is on top: higher draws over lower, across all UI, whichever UI layout
  each image is in. [Texts](UIText.md) are in the same order; with equal numbers a text is on top of
  the images. Otherwise, with equal numbers, UI layouts draw in their World Settings order and
  the level's own UI is on top. Images spawned from a script count as the level's own UI, so give
  them a negative Draw Order to put them under a HUD.
- The UI Transform's **Opacity**, and its parents', are multiplied with the alpha.
- An inactive image (**Is Active** off) isn't drawn in the game. The UI panel still shows it,
  faded, so you can find and select it.
- Like every image in `Assets`, it is packed into the texture atlas when the level loads.

## In the editor

In the **UI** panel, **+ Add > Image** makes one, and so does dropping a texture on the canvas. On an existing UI
entity, pick **Image** under **Add Component**.

| Field | Lua | Notes |
|---|---|---|
| **Texture** | `textureIndex` | Image path relative to `Assets`, with the extension. A [material](Material.md#ui-images) (`.mat`) works too, and makes the image take the light at the camera. The editor warns if the file can't be found. Empty = a solid rectangle of **Color**, unless **Fill When Empty** is off. |
| **Fill When Empty** | `fillWhenEmpty` | On by default. Off = nothing is drawn while there's no texture. |
| **Color** | `color` | RGBA, `0..1`, default `1, 1, 1, 1`. Multiplied with the texture; alpha below `1` makes it see-through. |
| **Is Active** | `isActive` | On by default. Off = not drawn in the game. |
| **Draw Order** | `drawOrder` | Whole number, default `0`. Higher draws on top of lower. Negative numbers are fine. 3D hands take part too: see [View models](Camera.md#view-models). |
| **Fill Mode**, **Fill From**, **Clockwise**, **Fill Amount** | `fillMode`, `fillOrigin`, `fillClockwise`, `fillAmount` | See [Fill](#fill). |
| **Fill From Variable**, **Max From Variable**, **Max** | `fillMax` (the variables are set in the editor) | See [Fill](#fill). |
| **Keep Aspect** | `keepAspect` | Draws the texture in its own proportions, as big as fits, in the middle of the rectangle. |
| **Tiled**, **Tile Scale** | `tiled`, `tileScale` | Repeats the texture from the top-left corner instead of stretching it. Tile Scale `1` is the texture's own size in pixels (scaled too with **Scale UI With Screen**). |
| **Flip X / Flip Y** | `flipX`, `flipY` | Mirrors the texture. |
| **Scroll Speed** | `scrollSpeed` | Slides the texture right and down, in textures per second. Runs in real time, also while the game is paused. The UI panel shows it standing still. |

**Set Native Size** sizes the UI Transform to the texture's own pixel size (not while the anchors
stretch it).

## Fill

A fill draws only part of the image, for health bars, progress bars and cooldowns. The rest is cut
off, not squashed.

| Fill Mode | Fill From |
|---|---|
| **Horizontal** | Left or Right |
| **Vertical** | Bottom or Top |
| **Radial** | Any side; it goes round the centre, **Clockwise** or not |

**Fill Amount** is how much is drawn, from `0` (nothing) to `1` (all of it).

**Fill From Variable** follows an event variable instead: the fill is its value divided by **Max
From Variable**'s value, or by the number **Max** without one. A health bar is then an Image with
Fill Mode Horizontal and Fill From Variable `Health`, and needs no script.

```lua
-- Scripts/UI/Cooldown.lua (UI entity with an Image, Fill Mode Radial)
public number seconds = 5

local left = 0

public function Begin() left = seconds end

function Update()
    left = math.max(0, left - GameTime.deltaTime)
    entity.uiSprite.fillAmount = left / seconds
end
```

## Scripting

| Property | Type | | Description |
|---|---|---|---|
| `isValid` | boolean | read-only | `false` if the entity or its Image is gone. |
| `textureIndex` | string | read/write | Despite the name, the image's **path**, e.g. `"Textures/UI/crosshair.png"`. |
| `isActive` | boolean | read/write | `false` hides the image. |
| `color` | Vector4 | read/write | RGBA, each `0..1`. `color.w` is the alpha. A colour read from `color` is a copy, so change it and assign it back. |
| `drawOrder` | integer | read/write | Higher draws on top of lower, across all UI. Takes effect on the next frame. |
| `fillWhenEmpty` | boolean | read/write | `false` draws nothing while there's no texture. |
| `fillMode` | UIFillMode | read/write | `UIFillMode.None`, `Horizontal`, `Vertical` or `Radial`. |
| `fillOrigin` | UIFillOrigin | read/write | `UIFillOrigin.Left`, `Right`, `Bottom` or `Top`. |
| `fillClockwise` | boolean | read/write | Radial only. |
| `fillAmount` | number | read/write | `0..1`. Not used with Fill From Variable. |
| `fillMax` | number | read/write | The variable's value that is a full image. |
| `keepAspect`, `tiled`, `flipX`, `flipY` | boolean | read/write | |
| `tileScale` | number | read/write | |
| `scrollSpeed` | Vector2 | read/write | Textures per second, right and down. |

Switching images from a script works like any other texture change: any image in `Assets` can be
used (see the note on the [Sprite](Sprite.md) page).

```lua
-- Scripts/UI/AmmoIcon.lua (UI entity with an Image)
public string fullIcon = "Textures/UI/ammo_full.png"
public string emptyIcon = "Textures/UI/ammo_empty.png"

function Update()
    local wanted = (Global.ammo or 0) > 0 and fullIcon or emptyIcon
    if entity.uiSprite.textureIndex ~= wanted then entity.uiSprite.textureIndex = wanted end
end
```

### Animating an image

Add a [Flipbook](Flipbook.md#on-ui-entities) to the same entity. It swaps the image's texture
frame by frame, using slot 0 (N) of each frame in the `.fpk` file.

### Fading an image

```lua
-- Scripts/UI/FadeOut.lua (UI entity with an Image)
public number duration = 1

local elapsed = 0

function Update()
    elapsed = elapsed + GameTime.deltaTime
    local c = entity.uiSprite.color
    entity.uiSprite.color = Vector4(c.x, c.y, c.z, math.max(0, 1 - elapsed / duration))
end
```

### Showing and hiding an image

Set `isActive`. A [UI Text](UIText.md) on the same entity is separate and stays visible.
To hide the whole entity and its children, set `entity.enabled = false`; its scripts stop too, so show it again from
another entity.

```lua
-- Scripts/UI/Crosshair.lua (UI entity with an Image)
-- Hides the crosshair while the player holds Tab.
function Update()
    entity.uiSprite.isActive = not Input.GetKey(Key.Tab)
end
```

## Examples

### Damage flash overlay

```lua
-- Scripts/UI/DamageFlash.lua
-- A red, semi-transparent full-screen Image (anchors 0,0 to 1,1).
-- Call flash:GetScript("DamageFlash"):Flash() when the player is hurt.
public number duration = 0.2

local timeLeft = 0

function Start()
    entity.uiTransform.position = Vector2(0, -100000) -- hidden
end

public function Flash()
    timeLeft = duration
    entity.uiTransform.position = Vector2(0, 0)
end

function Update()
    if timeLeft <= 0 then return end

    timeLeft = timeLeft - GameTime.deltaTime
    if timeLeft <= 0 then entity.uiTransform.position = Vector2(0, -100000) end
end
```

### Key icons

```lua
-- Scripts/UI/KeyIcon.lua (one Image per key, e.g. a red key icon)
-- Shows the icon once Global.keys[keyName] is true (set by a pickup script).
public string keyName = "red"
public Vector2 size = Vector2(48, 48)

function Update()
    local has = Global.keys ~= nil and Global.keys[keyName] == true
    entity.uiTransform.scale = has and size or Vector2(0, 0)
end
```
