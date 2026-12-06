# 19 - Driving Shaders from Lua

> **Advanced.** Shaders are written in GLSL. See the wiki's [Shaders](../wiki/Shaders.md) page for
> how they work, and [Shader Examples](../wiki/ShaderExamples.md) for the `.glsl` files these
> scripts use.

Every script here turns a shader on and off or changes its values with the
[`Renderer`](../wiki/Renderer.md) table:

| Function | Does |
|--------|-------|
| `Renderer.AddPostShader(shader)` | Runs a post shader after the ones already on |
| `Renderer.RemovePostShader(shader)` | Stops it |
| `Renderer.SetPostShader(shader)` / `Renderer.ClearPostShaders()` | Only this one / none |
| `Renderer.SetVertexShader(shader)` | The one vertex shader (`nil` = none) |
| `Renderer.SetShaderParam(shader, name, value)` | Sets a `uniform` in the shader's file |

Each script has a `public Shader` field. Drag the `.glsl` from the Asset Browser onto it in the
inspector. Everything a script changes lasts until the level ends. The next level starts with
**Project Settings > Default Assets** again.

---

## Damage flash

Flashes the screen edges red when the player is hurt, then fades out. Uses the
[Damage flash](../wiki/ShaderExamples.md#damage-flash) shader. Put this on the player and call
`Flash` from your health script.

```lua
-- Scripts/Effects/DamageFlash.lua (on the player)
public Shader flashShader = nil
public number fadeTime = 0.4      -- seconds to fade out

local amount = 0

function Start()
    Renderer.SetShaderParam(flashShader, "amount", 0)
    Renderer.AddPostShader(flashShader)
end

-- From another script: entity:GetScript("DamageFlash"):Flash(1)
public function Flash(strength)
    amount = math.max(amount, strength or 1)
end

function Update()
    if amount <= 0 then return end
    amount = math.max(0, amount - GameTime.deltaTime / fadeTime)
    Renderer.SetShaderParam(flashShader, "amount", amount)
end
```

From the health script:

```lua
public function TakeDamage(damage)
    health = health - damage
    local flash = entity:GetScript("DamageFlash")
    if flash.isValid then flash:Flash(math.min(1, damage / 20)) end
end
```

The shader stays on all the time with `amount` at 0. That's simple, but it costs a full-screen pass
every frame. To save that, add it in `Flash` and remove it when `amount` reaches 0.

---

## Underwater sectors

Turns the [Underwater](../wiki/ShaderExamples.md#underwater) shader on while the player is in a
sector tagged `water`. Tag the water sectors' floors in the sector inspector.

```lua
-- Scripts/Effects/Underwater.lua (on the player)
public Shader underwaterShader = nil
public string waterTag = "water"

local underwater = false

local function SetUnderwater(on)
    if on == underwater then return end
    underwater = on
    if on then Renderer.AddPostShader(underwaterShader)
    else Renderer.RemovePostShader(underwaterShader) end
end

function Start()
    local here = entity:GetSector()
    SetUnderwater(here ~= nil and here:HasTag(waterTag))
end

function OnSectorChange(sector)
    SetUnderwater(sector ~= nil and sector:HasTag(waterTag))
end
```

This checks the **sector** the player stands in, not whether the camera is below a water surface.
For deep water, use a sector whose floor is the water bed.

---

## Night vision goggles

**N** toggles the [Night vision](../wiki/ShaderExamples.md#night-vision) shader while the player
has the goggles. A pickup sets `Global.hasGoggles = true`.

```lua
-- Scripts/Effects/NightVision.lua (on the player)
public Shader nightVisionShader = nil
public Key toggleKey = Key.N
public number battery = 30        -- seconds of use

local on = false

local function SetOn(value)
    on = value
    if on then Renderer.AddPostShader(nightVisionShader)
    else Renderer.RemovePostShader(nightVisionShader) end
end

function Update()
    if Input.GetKeyDown(toggleKey) and Global.hasGoggles then
        SetOn(not on)
    end

    if on then
        battery = battery - GameTime.deltaTime
        -- Flicker when the battery is nearly empty.
        if battery < 5 then
            Renderer.SetShaderParam(nightVisionShader, "gain", 3 * mathT.RandomF(0.6, 1.0))
        end
        if battery <= 0 then SetOn(false) end
    end
end
```

---

## Fade out before the next level

An exit that fades the world to black, then loads the next level. Uses the
[Screen fade](../wiki/ShaderExamples.md#screen-fade) shader. Put this on an exit entity with a
trigger collider.

```lua
-- Scripts/Effects/FadeExit.lua (on an exit trigger)
public Shader fadeShader = nil
public number fadeTime = 1.0

local fading = false
local amount = 0

function OnTriggerEnter(other)
    if fading or not other:HasTag("Player") then return end
    fading = true
    Renderer.SetShaderParam(fadeShader, "amount", 0)
    Renderer.AddPostShader(fadeShader)
end

function Update()
    if not fading then return end
    amount = amount + GameTime.unscaledDeltaTime / fadeTime
    Renderer.SetShaderParam(fadeShader, "amount", amount)
    if amount >= 1 then
        fading = false
        Game.LoadNextLevel()
    end
end
```

The new level starts without the fade, because each level starts with the project's defaults. To
fade **in** as well, add the same shader at `amount = 1` in the next level's `Start` and count
down to 0.

---

## Pause-menu blur

Blurs and greys the world while the game is paused (`GameTime.timeScale == 0`). Uses the
[Blur](../wiki/ShaderExamples.md#blur) shader, followed by [Greyscale](../wiki/ShaderExamples.md#greyscale).
`unscaledDeltaTime` keeps it moving while the game is paused.

```lua
-- Scripts/UI/PauseBlur.lua
public Shader blurShader = nil
public Shader greyShader = nil

local shown = false

function Update()
    local paused = GameTime.timeScale == 0
    if paused == shown then return end
    shown = paused

    if paused then
        Renderer.SetShaderParam(blurShader, "radius", 2)
        Renderer.SetShaderParam(greyShader, "strength", 0.7)
        Renderer.AddPostShader(blurShader)
        Renderer.AddPostShader(greyShader)
    else
        Renderer.RemovePostShader(blurShader)
        Renderer.RemovePostShader(greyShader)
    end
end
```

The HUD (and a pause menu made of UI entities) is drawn after post shaders, so it stays sharp.

---

## Highlight what the player looks at

Gives the entity under the crosshair Shader Mask `3`, so the [Highlight](../wiki/ShaderExamples.md#highlight)
shader makes it pulse. Only entities tagged `Usable` are highlighted.

```lua
-- Scripts/Effects/LookHighlight.lua (on the player, which has the camera)
public Shader highlightShader = nil
public number reach = 96
public integer highlightMask = 3

local current = nil
local currentOldMask = 0

local function Clear()
    if current ~= nil and current.isValid then current.shaderMask = currentOldMask end
    current = nil
end

function Start()
    Renderer.SetShaderParam(highlightShader, "mask", highlightMask)
    Renderer.AddPostShader(highlightShader)
end

function Update()
    -- camera:Raycast starts at the eye and goes the way the camera looks.
    local hit = entity.camera:Raycast(reach)
    local target = hit ~= nil and hit.entity or nil

    if target ~= nil and not target:HasTag("Usable") then target = nil end
    if target == current then return end

    Clear()
    if target ~= nil then
        current = target
        currentOldMask = target.shaderMask
        target.shaderMask = highlightMask
    end
end
```

See [Game.Raycast](../wiki/Game.md#raycast) for what a ray can hit.

---

## Water floors rock while a switch is on

The [Rocking water](../wiki/ShaderExamples.md#rocking-water) vertex shader moves floors with
Object State `2`. This sector script turns its own floor into water when the level's `Flooded`
event variable becomes 1, so the vertex shader starts rocking it.

```lua
-- Scripts/Effects/FloodFloor.lua (sector script)
public Shader waterShader = nil

function Start()
    if Renderer.GetVertexShader() == nil then Renderer.SetVertexShader(waterShader) end
end

function Update()
    local floor = sector:GetFloor(1)
    local flooded = Game.GetVariable("Flooded") == 1
    floor.state = flooded and 2 or 0
end
```

Object State is also used by doors and events, so only do this on floors no event changes.

---

## Drunk for a while

Turns on the [Drunk](../wiki/ShaderExamples.md#drunk) vertex shader for some seconds and eases it
out, then puts back whatever vertex shader was on before.

```lua
-- Scripts/Effects/Drunk.lua (on the player)
public Shader drunkShader = nil
public number duration = 10

local timeLeft = 0
local previous = nil

-- From a pickup: other:GetScript("Drunk"):Drink()
public function Drink()
    if timeLeft <= 0 then
        previous = Renderer.GetVertexShader()
        Renderer.SetVertexShader(drunkShader)
    end
    timeLeft = duration
end

function Update()
    if timeLeft <= 0 then return end
    timeLeft = timeLeft - GameTime.deltaTime
    -- Full strength until the last 3 seconds, then ease out.
    Renderer.SetShaderParam(drunkShader, "amount", math.min(1, timeLeft / 3))
    if timeLeft <= 0 then Renderer.SetVertexShader(previous) end
end
```
