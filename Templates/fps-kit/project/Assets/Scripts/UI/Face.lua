-- Scripts/UI/Face.lua
--
-- ONE JOB: the face on the status bar. It looks around, gets bloodier as health
-- drops, flinches when hit, grins at new weapons and snarls while you keep firing.
--
-- Why this is a script: choosing between this many pictures, with timers, would take
-- dozens of events and dispatches.
--
-- The pictures are in UI/Faces. Each kind has five versions, 0 (healthy) to 4 (nearly dead).

@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"
@tooltip "Event variable that says if the player can't be hurt, which the face shows. 0: can be hurt. Anything else: can't."
public string invulnerableVariable = "Invulnerable"
@tooltip "Folder with the face pictures, ending in \"/\"."
public string pictureFolder = "UI/Faces/"

-- Doom's timings (st_stuff.c).
@tooltip "Seconds the face looks one way. Doom: 0.5."
public number lookSeconds = 0.5       -- how long it looks one way (ST_STRAIGHTFACECOUNT)
@tooltip "Seconds it looks to one side after a small hit. Doom: 1."
public number flinchSeconds = 1.0     -- a small hit: it looks to one side (ST_TURNCOUNT)
@tooltip "Seconds it shows a big hit. Doom: 1."
public number ouchSeconds = 1.0       -- a big hit (ST_TURNCOUNT)
@tooltip "Losing more health than this in one go is a big hit. Doom: 20."
public int ouchDamage = 20            -- losing more than this in one go is a big hit (ST_MUCHPAIN)
@tooltip "Seconds it grins after picking up a new weapon. Doom: 2."
public number grinSeconds = 2.0       -- picking up a new weapon (ST_EVILGRINCOUNT)
@tooltip "Seconds of holding the trigger before it snarls. Doom: 2."
public number snarlAfter = 2.0        -- seconds of holding the trigger (ST_RAMPAGEDELAY)

local lastHealth = nil
local holdPicture = nil       -- a reaction being shown
local holdTimer = 0
local lookTimer = 0
local look = 0
local firingTime = 0

local function Band(health)
    return math.min(4, math.floor((100 - math.min(100, health)) * 5 / 101))
end

-- Only when the picture changes: setting a texture looks it up by name.
local shownName = nil
local function Show(name)
    if name == shownName then return end
    shownName = name
    entity.uiSprite.textureIndex = pictureFolder .. name .. ".png"
end

local function React(name, seconds)
    holdPicture = name
    holdTimer = seconds
end

function Update()
    local dt = GameTime.unscaledDeltaTime
    local health = math.max(0, Game.GetVariable(healthVariable))
    local band = Band(health)

    if health <= 0 then Show("STFDEAD0") return end
    if Game.GetVariable(invulnerableVariable) ~= 0 or Global.GodMode then Show("STFGOD0") return end

    -- What just happened?
    if lastHealth ~= nil and health < lastHealth then
        if lastHealth - health > ouchDamage then
            React("STFOUCH" .. band, ouchSeconds)
        else
            local side = math.random(2) == 1 and "STFTL" or "STFTR"
            React(side .. band .. "0", flinchSeconds)
        end
    end
    lastHealth = health

    if Global.FaceGrin then
        Global.FaceGrin = false
        React("STFEVL" .. band, grinSeconds)
    end

    if GameTime.timeScale > 0 and Input.GetMouseButton(Input.MouseLeft) then
        firingTime = firingTime + dt
    else
        firingTime = 0
    end

    -- A reaction first, then snarling, otherwise looking around.
    holdTimer = holdTimer - dt
    if holdTimer > 0 and holdPicture ~= nil then
        Show(holdPicture)
    elseif firingTime >= snarlAfter then
        Show("STFKILL" .. band)
    else
        lookTimer = lookTimer - dt
        if lookTimer <= 0 then
            lookTimer = lookSeconds
            look = math.random(0, 2)
        end
        Show("STFST" .. band .. look)
    end
end
