-- Scripts/UI/ScreenBlood.lua
--
-- ONE JOB: blood on the player's visor when they're hurt, fading away. It shows the HUD's
-- Screen Blood images. Other scripts call Global.ScreenBlood(damage).
--
-- Why this is a script: how thick it gets depends on the damage, and several hits add up.
-- The Gore setting's Off turns it off.

@tooltip "Name of the blood images without their number: \"Screen Blood\" finds \"Screen Blood 1\", \"Screen Blood 2\" and so on."
public string pictureName = "Screen Blood"
@tooltip "How many blood images there are."
public int pictureCount = 4
@tooltip "How fast the blood clears each second. 1 clears solid blood in one second."
public number fadePerSecond = 0.3
@tooltip "One hit of this much damage gives the thickest blood."
public number fullAtDamage = 40
@tooltip "How solid the blood is after the smallest hit, 0 to 1."
public number leastShown = 0.2
@tooltip "How solid the blood gets at most, 0 to 1. 0: never any blood on the screen."
public number mostShown = 0.5

local pictures = {}

local function Show(picture)
    picture.entity.uiSprite.isActive = picture.alpha > 0
    picture.entity.uiSprite.color = Vector4(1, 1, 1, picture.alpha)
end

function Start()
    for index = 1, pictureCount do
        local found = Game.FindEntity(pictureName .. " " .. index)
        if found ~= nil then
            local picture = { entity = found, alpha = 0 }
            table.insert(pictures, picture)
            Show(picture)
        end
    end
end

function OnLevelLoaded()
    for _, picture in ipairs(pictures) do
        picture.alpha = 0
        Show(picture)
    end
end

function Global.ScreenBlood(damage)
    if #pictures == 0 or Global.Fx == nil or not Global.Fx.GoreOn() then return end
    local picture = pictures[mathT.Random(1, #pictures)]
    picture.alpha = math.min(mostShown, picture.alpha + math.max(leastShown, damage / fullAtDamage * mostShown))
    Show(picture)
end

function Update()
    for _, picture in ipairs(pictures) do
        if picture.alpha > 0 then
            picture.alpha = math.max(0, picture.alpha - fadePerSecond * GameTime.deltaTime)
            Show(picture)
        end
    end
end
