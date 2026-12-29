-- Scripts/World/ExitDamageFloor.lua
--
-- ONE JOB: Doom's sector type 11, the floor at the end of E1M8. Standing on it:
--   * god mode (iddqd) is switched off,
--   * it hurts `damage` every `interval` seconds, Radiation Suit or not,
--   * and once the player's health is down to `exitHealth` or less, the level ends.
--
-- It is a SECTOR script, on the sector the Exit Damage Floor preset (Presets) is put
-- on. The level ends the way any exit does: the Intermission, then `level` (empty =
-- the next level in Project Settings > Levels). See Scripts/Level Logic/LevelExit.lua.

public int floorIndex = 1          -- which floor of the sector does it (1 = the bottom one)
public number damage = 20          -- Doom's: 20
public number interval = 0.914     -- seconds between hits. Doom's: 32 tics
public number exitHealth = 10      -- the level ends at this much health or less. Doom's: 10
public string level = ""           -- where the Intermission goes after: empty = the next level
public string healthVariable = "Health"

local clock = 0
local exited = false

local function StandingHere(e)
    local p = e.transform.position
    if sector:GetFloorIndexAt(p) ~= floorIndex then return false end
    return e.hasRigidbody and e.rigidbody.isGrounded
end

function FixedUpdate()
    if exited then return end

    clock = clock + GameTime.fixedDeltaTime
    local hit = clock >= interval
    if hit then clock = clock - interval end

    for _, e in ipairs(sector:GetEntities()) do
        if e.isValid and e:HasTag("Player") and StandingHere(e) then
            Global.GodMode = false

            if hit and Global.ApplyDamage ~= nil then Global.ApplyDamage(e, damage, nil) end

            if Game.GetVariable(healthVariable) <= exitHealth then
                exited = true
                Global.ExitLevel = level ~= "" and level or nil
                Game.Signal("Exit Level")
                return
            end
        end
    end
end
