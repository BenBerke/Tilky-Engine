# 07 - Lighting

There are two kinds of light:

| | What it lights | Scripts |
|---|---|---|
| **Sector light** | A whole sector, evenly | [Flicker](#flicker), [pulse](#smooth-pulse), [alarm](#alarm-strobe), [day and night](#day--night-cycle), [switch](#light-switch) |
| A [**Light** component](../wiki/Light.md) | What is around an entity, with shadows if you like | [Torch](#torch), [flashlight](#flashlight), [flash of light](#flash-of-light), [searchlight](#searchlight) |

For the common sector effects you don't need a script: the **Light Effect** dispatch flickers, pulses and strobes.

## Sector light

Every sector has a `light` property: a `Vector3` of red, green, blue in the range **0-255**
(`255, 255, 255` is full white, `0, 0, 0` is dark). `sector.light.x = 0` changes one channel. A
light stored in a variable can't be changed that way: make a new `Vector3` and assign it.

```lua
local base = sector.light                     -- copy
sector.light = Vector3(base.x * 0.5, base.y * 0.5, base.z * 0.5)   -- half brightness
```

These are all **sector scripts**.

---

## Flicker

**Attach to:** a sector.

Holds a random brightness for a random short time, then picks another.

```lua
-- Scripts/Lighting/Flicker.lua (sector script)
public number minBrightness = 0.3
public number maxBrightness = 1.0
public number minInterval = 0.03
public number maxInterval = 0.15

local base
local timer = 0.0

function Start()
    base = sector.light   -- remember the light the designer painted
end

function Update()
    timer = timer - GameTime.deltaTime
    if timer > 0 then return end

    timer = mathT.RandomF(minInterval, maxInterval)
    local k = mathT.RandomF(minBrightness, maxBrightness)
    sector.light = Vector3(base.x * k, base.y * k, base.z * k)
end

function OnDisable()
    if base ~= nil then sector.light = base end   -- restore
end
```

---

## Smooth pulse

**Attach to:** a sector with a glowing thing: a reactor room, a heartbeat.

```lua
-- Scripts/Lighting/Pulse.lua (sector script)
public number period = 2.0
public number minBrightness = 0.35
public number maxBrightness = 1.0

local base
local clock = 0.0

function Start()
    base = sector.light
end

function Update()
    clock = clock + GameTime.deltaTime

    -- Sine wave remapped from -1..1 to 0..1, then to minBrightness..maxBrightness.
    local wave = 0.5 + 0.5 * math.sin(clock / period * 2 * math.pi)
    local k = mathT.Lerp(minBrightness, maxBrightness, wave)

    sector.light = Vector3(base.x * k, base.y * k, base.z * k)
end
```

---

## Alarm strobe

**Attach to:** a sector that should flash red while an alarm is on.

The alarm is a channel in the shared `Global` table (the same trick the doors use), so any
script can trigger it: `Global.channels = Global.channels or {}` then
`Global.channels["alarm"] = true`.

```lua
-- Scripts/Lighting/AlarmStrobe.lua (sector script)
public string channel = "alarm"
public number flashesPerSecond = 2
public Vector3 alarmColor = Vector3(255, 0, 0)

local base
local clock = 0.0
local wasActive = false

function Start()
    base = sector.light
end

function Update()
    local active = Global.channels ~= nil and Global.channels[channel] == true

    if not active then
        if wasActive then
            sector.light = base   -- alarm just ended: restore the normal light
            wasActive = false
        end
        return
    end

    if not wasActive then
        wasActive = true
        clock = 0.0   -- restart the flash pattern each time the alarm begins
    end

    clock = clock + GameTime.deltaTime

    -- Two half-cycles per flash: even = alarm color, odd = dark.
    local lit = math.floor(clock * flashesPerSecond * 2) % 2 == 0

    if lit then
        sector.light = alarmColor
    else
        sector.light = Vector3(base.x * 0.15, base.y * 0.15, base.z * 0.15)
    end
end
```

**Notes**

- Every strobe sector restarts its clock on the frame the alarm switches on, so sectors that share
  a channel flash in sync without needing a shared timer.
- A `Vector3` public field (`alarmColor`) can be assigned straight to `sector.light`.

---

## Day / night cycle

**Attach to:** an outdoor sector (or one script per outdoor sector).

Blends through a list of colors over a day.

```lua
-- Scripts/Lighting/DayNight.lua (sector script)
public number dayLength = 120
public number startTime = 0.5

-- One entry per key moment of the day, evenly spaced from midnight (0) around to midnight (1).
local KEYFRAMES = {
    {40, 50, 90},      -- midnight
    {255, 170, 110},   -- dawn
    {255, 255, 255},   -- noon
    {255, 130, 80},    -- dusk
    {40, 50, 90},      -- midnight again (so it loops)
}

local clock = 0.0

local function SampleDay(t)
    local segments = #KEYFRAMES - 1
    local scaled = (t % 1) * segments
    local index = math.floor(scaled)
    local blend = scaled - index

    local a = KEYFRAMES[index + 1]
    local b = KEYFRAMES[index + 2]

    return Vector3(
        mathT.Lerp(a[1], b[1], blend),
        mathT.Lerp(a[2], b[2], blend),
        mathT.Lerp(a[3], b[3], blend)
    )
end

function Start()
    clock = startTime
end

function Update()
    clock = (clock + GameTime.deltaTime / dayLength) % 1
    sector.light = SampleDay(clock)
end
```

**Notes**

- `%` is Lua's modulo, so `(t % 1)` keeps the time inside `0..1`.
- The keyframe table is plain Lua data. Add more entries to add more moods, and the math adapts
  because it uses `#KEYFRAMES`.

---

## Light switch

**Attach to:** the sector whose lights you want to toggle.

Press a key while standing in the sector to toggle its lights.

```lua
-- Scripts/Lighting/LightSwitch.lua (sector script)
public Entity player = nil
public Key toggleKey = Key.F
public number offBrightness = 0.1

local base
local lightsOn = true

local function PlayerIsInside()
    for i = 1, sector.entityCount do
        if sector:GetEntity(i).id == player.id then return true end
    end
    return false
end

function Start()
    base = sector.light
end

function Update()
    if player == nil or not Input.GetKeyDown(toggleKey) or not PlayerIsInside() then return end

    lightsOn = not lightsOn

    if lightsOn then
        sector.light = base
    else
        local k = offBrightness
        sector.light = Vector3(base.x * k, base.y * k, base.z * k)
    end
end
```

---

## The Light component

These are **entity scripts**, on an entity with a [Light](../wiki/Light.md). The members they use:

| Member | Notes |
|--------|-------|
| `light.isActive` | On or off |
| `light.color` | `Vector3`, each channel `0..1` (a sector's `light` is `0..255`) |
| `light.intensity` | Brightness, `1` is normal |
| `light.range` | How far it shines, in units |
| `light.isSpot`, `innerAngle`, `outerAngle` | A cone instead of every way |
| `light.castShadows` | Whether things block it |

Changing the color or intensity every frame is cheap. Changing the range or moving the light costs more, because the
engine has to work out again where it reaches.

---

## Torch

**Attach to:** an entity with a Light, such as a wall torch or a candle.

A soft, uneven flicker that never jumps, made of three waves of different speeds.

```lua
-- Scripts/Lighting/Torch.lua (entity script)
public number amount = 0.25   -- 0 = steady
public number speed = 1.0

local light
local base = 1.0
local clock = 0.0

function Start()
    light = entity.light
    if light == nil then
        Debug.LogError("Torch: " .. entity.name .. " has no Light")
        return
    end

    base = light.intensity
    clock = mathT.RandomF(0, 100)   -- so torches side by side don't flicker together
end

function Update()
    if light == nil then return end

    clock = clock + GameTime.deltaTime * speed
    local wave = math.sin(clock * 11) * 0.5 + math.sin(clock * 17.3) * 0.3 + math.sin(clock * 29.7) * 0.2
    light.intensity = base * (1 + wave * amount)
end
```

---

## Flashlight

**Attach to:** an entity of its own with a Light: **Type** Spot, **Range** 600, **Offset** `0, 0, 0`. Set **Player** to the
player.

Press a key to switch it. It follows the player's eyes and points where they look.

```lua
-- Scripts/Lighting/Flashlight.lua (entity script)
public Entity player = nil
public Key toggleKey = Key.L
public string clickSound = ""

function Start()
    entity.light.isActive = false
end

function Update()
    if player == nil or not player.isValid or player.camera == nil then return end

    if Input.GetKeyDown(toggleKey) then
        entity.light.isActive = not entity.light.isActive
        if clickSound ~= "" then Audio.Play2D(clickSound) end
    end

    local camera = player.camera
    entity.transform.position = camera:GetEyePosition()
    entity.transform:LookDirection(camera.forward, false)   -- false: tilt up and down too
end
```

**Notes**

- Without the script: press **Create Camera Entity** on the Player Controller and put the Light's entity under the new
  Camera in the Hierarchy. It then follows the view by itself. See
  [Camera Entity](../wiki/PlayerController.md#camera-entity).
- With **Cast Shadows** on, everything you point it at throws a shadow. If the player has a sprite or a model, set its
  **Shadow** to **None**, or it blocks the light from inside.

---

## Flash of light

**Attach to:** an entity with a Light, such as one at a gun's muzzle or on an explosion.

Lights up for a moment and fades. Another script calls `Flash()`.

```lua
-- Scripts/Lighting/LightFlash.lua (entity script)
public number peak = 2.0        -- intensity at the brightest
public number fadeTime = 0.12   -- seconds
public bool flashOnStart = false

local left = 0.0

public function Flash()
    left = fadeTime
    entity.light.isActive = true
end

function Start()
    entity.light.isActive = false
    if flashOnStart then Flash() end
end

function Update()
    if left <= 0 then return end

    left = left - GameTime.deltaTime
    if left <= 0 then
        entity.light.isActive = false
    else
        entity.light.intensity = peak * left / fadeTime
    end
end
```

**Notes**

- From the weapon's script: `muzzle:GetScript("LightFlash"):Flash()`.
- For an explosion prefab, tick **Flash On Start**.

---

## Searchlight

**Attach to:** an entity with a Light: **Type** Spot, **Cast Shadows** on.

Sweeps from side to side, and turns red when it finds the player.

```lua
-- Scripts/Lighting/Searchlight.lua (entity script)
public Entity player = nil
public number sweepAngle = 60      -- degrees to each side
public number secondsPerSweep = 6
public number downAngle = 25       -- how far it looks down
public Vector3 alertColor = Vector3(1, 0.1, 0.1)

local light, transform
local startAngles, normalColor
local clock = 0.0

local function SeesPlayer()
    if player == nil or not player.isValid then return false end

    local from = transform.position
    local chest = player.transform.position + Vector3(0, 32, 0)
    local toPlayer = chest - from
    if toPlayer.length > light.range then return false end

    -- Inside the cone: the angle between the two directions is under half the cone's width.
    local dot = mathT.Vector3Dot(transform.forward, toPlayer.normalized)
    if dot < math.cos(math.rad(light.outerAngle * 0.5)) then return false end

    return Game.LineOfSight(from, chest)
end

function Start()
    light = entity.light
    transform = entity.transform
    normalColor = light.color
    startAngles = mathT.QuaternionToEuler(transform.rotation)
end

function Update()
    clock = clock + GameTime.deltaTime
    local yaw = startAngles.y + math.sin(clock / secondsPerSweep * 2 * math.pi) * sweepAngle
    local flat = Vector3(math.sin(math.rad(yaw)), 0, math.cos(math.rad(yaw)))
    transform:LookDirection(flat - Vector3(0, math.tan(math.rad(downAngle)), 0), false)

    light.color = SeesPlayer() and alertColor or normalColor
end
```

**Notes**

- The Light only draws. What it "sees" is worked out by the script, from the same range and angle.
- A Light whose place doesn't change but that turns still redraws its shadows, so use a few of these, not dozens.
