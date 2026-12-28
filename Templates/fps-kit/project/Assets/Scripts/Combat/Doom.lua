-- Scripts/Combat/Doom.lua
--
-- ONE JOB: the small sums Doom does everywhere: its dice, its quick distance, its angles.
--
-- It only holds a class, so it isn't attached to anything. Any script can call these:
--     local roll = Doom.Random() % 8 + 1

class Doom
end

-- Doom's P_Random: 0 to 255.
function Doom.Random() return math.random(0, 255) end

-- Doom's P_AproxDistance.
function Doom.Distance(dx, dz)
    dx, dz = math.abs(dx), math.abs(dz)
    return dx + dz - math.min(dx, dz) * 0.5
end

-- Yaw in degrees for a direction on the map (rotation Y 0 faces +Z, 90 faces +X).
function Doom.YawOf(dx, dz) return math.deg(math.atan(dx, dz)) end

function Doom.Forward(yaw)
    local r = math.rad(yaw)
    return Vector3(math.sin(r), 0, math.cos(r))
end

function Doom.RadiusOf(e)
    local c = e.collider
    if c == nil then return 0 end
    return c.scale.x * e.transform.scale.x
end

function Doom.HeightOf(e)
    local c = e.collider
    if c == nil then return 0 end
    return math.max(c.scale.y * e.transform.scale.y, Doom.RadiusOf(e) * 2)
end

-- Anything solid other than `mover` standing within `radius` of `spot` on the map.
-- Doom's P_CheckPosition: things block at any height. `reach` is how far around to look.
function Doom.IsBlocked(spot, radius, height, reach, mover)
    for _, other in ipairs(Game.OverlapSphere(spot + Vector3(0, height * 0.5, 0), reach)) do
        if other.id ~= mover.id and other.collider ~= nil and not other.collider.isTrigger then
            local q = other.transform.position
            local apart = radius + Doom.RadiusOf(other)
            if math.abs(q.x - spot.x) < apart and math.abs(q.z - spot.z) < apart then return true end
        end
    end
    return false
end

-- A player's PlayerHealth script and its Health Variable, by entity ID, so Alive
-- doesn't call GetScript (one of the slowest calls) every tic.
local playerHealths = {}

function Doom.Alive(e)
    if e == nil or not e.isValid or not e.enabled then return false end
    local ai = e.monsterAI
    if ai ~= nil then return ai.state ~= MonsterAIState.Dead end
    local known = playerHealths[e.id]
    if known == nil or not known.script.isValid then
        local health = e:GetScript("PlayerHealth")
        if not health.isValid then return true end
        known = { script = health, variable = health.healthVariable or "Health" }
        playerHealths[e.id] = known
    end
    return Game.GetVariable(known.variable) > 0
end

-- Something damage does anything to: a monster, a barrel or the player.
function Doom.CanBeHurt(e)
    return e.monsterAI ~= nil or e:GetScript("PlayerHealth").isValid
end
