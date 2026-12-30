-- Scripts/Combat/Fx.lua
--
-- ONE JOB: the blood, chunks, marks and splashes, in one place, so that every weapon
-- and explosion gets the same ones and the Gore setting reaches them all.
--
-- It lives on the Player prefab and puts its functions in the shared Global table:
--     Global.Fx.Blood(position, direction, amount)
--     Global.Fx.BulletHit(from, direction, hit)
--     Global.Fx.Gib(target)
--     Global.Fx.Pool(target)
--     Global.Fx.Blast(centre, radius)
--     Global.Fx.Splash(position, sector, big)
--     Global.Fx.Flash(position, amount)
--
-- Why this is a script: the amount changes with the Gore setting, and a splash has to
-- find out what it landed in.
--
-- The effects themselves are prefabs in Prefabs/Effects holding Particle Emitters. Open
-- one and change its numbers to change how much blood there is, how far it flies, or
-- how big the stains are. Nothing is spawned: Game.EmitParticles fires a prefab's
-- emitters directly, so a hundred shots cost almost nothing.

@tooltip "Event variable with the Gore setting: 0 Off, 1 Normal, 2 Extra."
public string goreVariable = "GoreLevel"
@tooltip "How much more blood the Extra gore setting has than Normal. 2: twice as much."
public number extraGoreScale = 2

@tooltip "Particle prefab for blood from a hit."
public Entity bloodPrefab = nil
@tooltip "Particle prefab for the blood of a bursting body."
public Entity bloodBurstPrefab = nil
@tooltip "Particle prefab for the pieces of a bursting body."
public Entity gibPrefab = nil
@tooltip "Particle prefab for the dust where a bullet hits a wall."
public Entity puffPrefab = nil
@tooltip "Particle prefab for the debris of an explosion."
public Entity debrisPrefab = nil
@tooltip "Particle prefab for a splash in water."
public Entity splashWaterPrefab = nil
@tooltip "Particle prefab for a splash in nukage."
public Entity splashNukagePrefab = nil
@tooltip "Particle prefab for a splash in lava."
public Entity splashLavaPrefab = nil

@tooltip "Sound of a body bursting."
public string gibSound = "Sounds/Player/gib.wav"
@tooltip "Sound of a splash in water."
public string waterSound = "Sounds/FX/splash water.wav"
@tooltip "Sound of a splash in nukage."
public string nukageSound = "Sounds/FX/splash goo.wav"
@tooltip "Sound of a splash in lava."
public string lavaSound = "Sounds/FX/splash lava.wav"

-- None of this is in Doom: the kit's own marks, splashes and light.
@tooltip "Picture of a bullet hole."
public string holePicture = "Sprites/FX/Marks/Bullet Hole.png"
@tooltip "Size of a bullet hole, in units. 0: no bullet holes."
public number holeSize = 6
@tooltip "Size of the stain a burst body leaves, compared with the body's width. 1.6: 1.6 times as wide. 0: none."
public number gibStainSize = 1.6
@tooltip "Size of the pool of blood under a corpse, compared with the body's width. 0.9: a bit narrower than the body. 0: none."
public number poolStainSize = 0.9
@tooltip "How close a body has to burst to put blood on the player's screen, in units."
public number gibScreenBloodReach = 160
@tooltip "How much blood a bursting body puts on the screen. 50: as much as if the player took a hit of 50 damage."
public number gibScreenBloodDamage = 50
@tooltip "Size of an explosion's burn marks, compared with its radius. 1: as big as the explosion. 0: none."
public number scorchSize = 0.7
@tooltip "Size of the ripple when something lands in a liquid, in units."
public number bigSplashSize = 48
@tooltip "Size of the ripple when something wades through a liquid, in units."
public number smallSplashSize = 24
@tooltip "How many particles a splash from wading has, compared with one from landing. 0.35: about a third as many."
public number smallSplashShare = 0.35
@tooltip "How loud a splash from wading is, compared with one from landing. 0.45: a bit less than half as loud."
public number smallSplashVolume = 0.45
@tooltip "Seconds a muzzle flash takes to fade."
public number flashSeconds = 0.14
@tooltip "How blue the light of a muzzle flash is. 1: white light. Lower: warmer, more yellow light."
public number flashBlueShare = 0.8

local SCORCH_PICTURES = { "Sprites/FX/Marks/Scorch 1.png", "Sprites/FX/Marks/Scorch 2.png", "Sprites/FX/Marks/Scorch 3.png" }
local STAIN_PICTURES = { "Sprites/FX/Blood/Stain 1.png", "Sprites/FX/Blood/Stain 2.png", "Sprites/FX/Blood/Stain 3.png",
                         "Sprites/FX/Blood/Stain 4.png", "Sprites/FX/Blood/Stain 5.png" }
local WHITE = Vector4(1, 1, 1, 1)
local NO_STAINS_ON = "Liquid"
local NO_BULLET_DECAL = "No Bullet Decal"   -- a wall with this tag keeps no bullet holes (sky, invisible walls)

local LIQUIDS = {
    { tag = "Water", prefab = function() return splashWaterPrefab end, sound = function() return waterSound end,
      ripple = "Sprites/FX/Splash/Water Ripple.png" },
    { tag = "Nukage", prefab = function() return splashNukagePrefab end, sound = function() return nukageSound end,
      ripple = "Sprites/FX/Splash/Nukage Ripple.png" },
    { tag = "Lava", prefab = function() return splashLavaPrefab end, sound = function() return lavaSound end,
      ripple = "Sprites/FX/Splash/Lava Ripple.png" },
}

local function GoreScale()
    local level = Game.GetVariable(goreVariable)
    if level <= 0 then return 0 end
    return level >= 2 and extraGoreScale or 1
end

local function Pick(list)
    return list[mathT.Random(1, #list)]
end

Global.Fx = {}

function Global.Fx.GoreOn()
    return GoreScale() > 0
end

-- `direction` is the way the hit was going, so blood carries on past the target and
-- stains what's behind it. `amount` multiplies the emitter's burst numbers.
function Global.Fx.Blood(position, direction, amount)
    local scale = GoreScale() * (amount or 1)
    if scale <= 0 or bloodPrefab == nil then return end
    Game.EmitParticles(bloodPrefab, position, direction, scale)
end

-- A shot that reached a wall, floor or ceiling, or something that doesn't bleed.
function Global.Fx.BulletHit(from, direction, hit)
    if puffPrefab ~= nil then Game.EmitParticles(puffPrefab, hit.position + hit.normal * 2.4, hit.normal) end
    if hit.entity == nil and not (hit.wall ~= nil and hit.wall:HasTag(NO_BULLET_DECAL)) then
        Game.StainSurface(from, direction, hit.distance + 4, holePicture, holeSize, WHITE, 0, NO_STAINS_ON)
    end
end

-- Enough damage to burst it. The entity stays, as an unseen corpse, so that kill
-- counts and drops work the same as any other death.
function Global.Fx.Gib(target)
    local scale = GoreScale()
    if scale <= 0 then return false end

    local position = target.transform.position
    local centre = position + Vector3(0, target.boxSize.y * 0.5, 0)
    if bloodBurstPrefab ~= nil then Game.EmitParticles(bloodBurstPrefab, centre, nil, scale) end
    if gibPrefab ~= nil then Game.EmitParticles(gibPrefab, centre, nil, scale) end
    Game.StainSurface(centre, Vector3(0, -1, 0), 800, Pick(STAIN_PICTURES), target.boxSize.x * gibStainSize, WHITE, 0, NO_STAINS_ON)
    Audio.PlayAt(gibSound, position)

    if target.sprite ~= nil then target.sprite.isActive = false end

    -- Close enough to get some on your visor.
    local away = (position - entity.transform.position).length
    if away < gibScreenBloodReach and Global.ScreenBlood ~= nil then Global.ScreenBlood(gibScreenBloodDamage) end
    return true
end

-- A body's pool of blood on the floor under it.
function Global.Fx.Pool(target)
    if GoreScale() <= 0 or not target:HasTag("Bleeds") then return end
    local above = target.transform.position + Vector3(0, 16, 0)
    Game.StainSurface(above, Vector3(0, -1, 0), 1600, Pick(STAIN_PICTURES), target.boxSize.x * poolStainSize, WHITE, 0, NO_STAINS_ON)
end

-- What an explosion leaves: burnt surfaces on every side in reach, and flying debris.
function Global.Fx.Blast(centre, radius)
    if debrisPrefab ~= nil then Game.EmitParticles(debrisPrefab, centre) end
    local size = radius * scorchSize
    for _, direction in ipairs({ Vector3(0, -1, 0), Vector3(1, 0, 0), Vector3(-1, 0, 0), Vector3(0, 0, 1), Vector3(0, 0, -1), Vector3(0, 1, 0) }) do
        Game.StainSurface(centre, direction, radius, Pick(SCORCH_PICTURES), size, WHITE, 0, NO_STAINS_ON)
    end
end

-- Something landed in or moved through a liquid. Does nothing if the sector isn't one:
-- tag a sector, or the floor of it that holds the liquid, Liquid plus Water, Nukage or
-- Lava to make it splash. `floor` is which of the sector's floors (default: the one at
-- `position`).
function Global.Fx.Splash(position, sector, big, floor)
    if sector == nil then return end
    floor = floor or sector:GetFloorIndexAt(position)
    if not sector:HasTag(NO_STAINS_ON, floor) then return end
    for _, liquid in ipairs(LIQUIDS) do
        if sector:HasTag(liquid.tag, floor) then
            local surface = Vector3(position.x, sector:GetFloorHeightAt(position, floor), position.z)
            local prefab = liquid.prefab()
            if prefab ~= nil then Game.EmitParticles(prefab, surface + Vector3(0, 2, 0), nil, big and 1 or smallSplashShare) end
            Game.StainSurface(surface + Vector3(0, 12, 0), Vector3(0, -1, 0), 32, liquid.ripple, big and bigSplashSize or smallSplashSize, WHITE, 0.7)
            Audio.PlayAt(liquid.sound(), position, big and 1 or smallSplashVolume)
            return
        end
    end
end

-- A gun's flash lights the room it's in for a moment. Sectors with their own light
-- effect go on flickering over it. `amount` is added to the sector's red, green and blue.
local flashingFrom = {}
function Global.Fx.Flash(position, amount)
    local sector = Game.GetSectorAt(position)
    if sector == nil or amount <= 0 then return end

    local rest = flashingFrom[sector.id]
    if rest == nil or not sector:IsLightFading() then
        rest = sector.light
        flashingFrom[sector.id] = rest
    end
    -- Up to full light, or the sector's own if it is brighter than that.
    sector.light = Vector3(
        math.min(math.max(255, rest.x), rest.x + amount),
        math.min(math.max(255, rest.y), rest.y + amount),
        math.min(math.max(255, rest.z), rest.z + amount * flashBlueShare)
    )
    sector:FadeLight(rest, flashSeconds)
end
