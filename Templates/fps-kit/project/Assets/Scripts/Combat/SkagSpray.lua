-- Scripts/Combat/SkagSpray.lua
--
-- ONE JOB: the SKAG 1337's real damage, done the way Doom's BFG does it. The ball
-- itself only hurts what it hits head-on (Projectile.lua). A moment after it bursts,
-- 40 invisible tracers fan out across 90 degrees FROM THE PLAYER, the way the ball
-- was flying, and every monster a tracer reaches takes 15 rolls of 1 to 8 damage. A
-- monster that several tracers reach is hit by each of them, so big ones up close
-- take the most. That's why you fire it into a crowd and stand where you can see them.
--
-- It sits on the SKAG Explosion prefab. Projectile.lua leaves it who fired the ball
-- and which way the ball was going (see Spawn.lua).
--
-- Why this is a script: dispatches can't fan out tracers or roll damage.

@tooltip "How many invisible rays spread out from the burst and hurt what they hit. Doom: 40."
public int tracers = 40
@tooltip "How wide the rays spread out, in degrees, around the direction the ball flew in."
public number arc = 90
@tooltip "How far each ray goes, in units. Doom: 1024."
public number reach = 1024
@tooltip "Seconds between the burst and the rays. Doom: 0.229 (8 tics)."
public number delay = 0.229
@tooltip "How strong each ray is: its damage is this many random numbers from 1 to 8, added up. Doom: 15."
public int rolls = 15
@tooltip "How steeply a ray can go up or down to hit a monster. 0.625: up to 62.5 units up or down for every 100 units ahead. Doom: 0.625."
public number aimSlope = 0.625
@tooltip "Prefab shown on every monster a ray hits."
public Entity splashPrefab = nil
@tooltip "How far around the burst the burn marks and debris reach, in units. 0: none."
public number scorchRadius = 64
@tooltip "How hard the burst shakes the view up close. 0: not at all."
public number shakeStrength = 0.8

local owner = nil
local direction = nil
local timer = 0
local done = false
local power = 1 -- damage multiplier: more than 1 for a charged shot

-- Radius and height of a body, from its collider and Transform scale.
local function BodySize(target)
    local collider = target.collider
    local scale = target.transform.scale
    if collider.type == ColliderType.Box then
        return math.max(collider.scale.x * scale.x, collider.scale.z * scale.z) * 0.5, collider.scale.y * scale.y
    elseif collider.type == ColliderType.Sphere then
        local radius = collider.scale.x * scale.x
        return radius, radius * 2
    end
    return collider.scale.x * scale.x, collider.scale.y * scale.y
end

-- Where tracers start: the shooter's eye, or somewhere near a monster's chest.
local function ShotOrigin()
    if Aim.Camera(owner) ~= nil then return Aim.Eye(owner, Aim.IsThirdPerson(owner)) end
    return owner.transform.position + Vector3(0, 32, 0)
end

-- What could be hit: living monsters and barrels (Doom's "shootable" things).
local function Targets(origin)
    local list = {}
    for _, target in ipairs(Game.OverlapSphere(origin, reach + 64)) do
        local ai = target.monsterAI
        if target.id ~= owner.id and target.isValid and ai ~= nil and ai.health > 0 then
            local radius, height = BodySize(target)
            table.insert(list, { entity = target, radius = radius, height = height })
        end
    end
    return list
end

-- The first target along one tracer, like Doom's P_AimLineAttack: nearest along the
-- line, inside the up/down aim range, with no wall in the way.
local function FirstAlong(origin, dx, dz, targets)
    local best, bestAlong = nil, reach
    for _, t in ipairs(targets) do
        if t.entity.isValid and t.entity.monsterAI.health > 0 then
            local position = t.entity.transform.position
            local ox, oz = position.x - origin.x, position.z - origin.z
            local along = ox * dx + oz * dz
            local across = math.abs(ox * dz - oz * dx)
            if along > 0 and along < bestAlong and across <= t.radius then
                local bottom, top = position.y, position.y + t.height
                local low, high = origin.y - along * aimSlope, origin.y + along * aimSlope
                if top >= low and bottom <= high then
                    local aimY = math.max(bottom, math.min(top, origin.y))
                    if Game.LineOfSight(origin, Vector3(position.x, aimY, position.z)) then
                        best, bestAlong = t, along
                    end
                end
            end
        end
    end
    return best
end

local function Spray()
    if owner == nil or not owner.isValid or direction == nil then return end

    local origin = ShotOrigin()
    local targets = Targets(origin)
    if #targets == 0 then return end

    local facing = math.atan(direction.x, direction.z)
    local step = mathT.DegToRad(arc) / tracers
    for i = 0, tracers - 1 do
        local angle = facing - mathT.DegToRad(arc) * 0.5 + step * i
        local hit = FirstAlong(origin, math.sin(angle), math.cos(angle), targets)
        if hit ~= nil then
            local damage = 0
            for _ = 1, rolls do damage = damage + mathT.Random(1, 8) end
            if splashPrefab ~= nil then
                local splash = Game.CreateEntity(splashPrefab)
                splash.transform.position = hit.entity.transform.position + Vector3(0, hit.height * 0.25, 0)
            end
            Global.ApplyDamage(hit.entity, math.floor(damage * power + 0.5), owner)
        end
    end
end

function Start()
    local orders = Spawn.Take(entity)
    if orders ~= nil then owner, direction, power = orders.owner, orders.direction, orders.power or 1 end

    local centre = Aim.Centre(entity)
    if Global.Fx ~= nil and scorchRadius > 0 then Global.Fx.Blast(centre, scorchRadius) end
    local viewer = Game.FindNearestWithTag("Player", centre)
    if viewer ~= nil and Global.ShakeView ~= nil then
        local away = (viewer.transform.position - centre).length
        if away < reach then Global.ShakeView(shakeStrength * (1 - away / reach)) end
    end
end

function Update()
    if done then return end
    timer = timer + GameTime.deltaTime
    if timer >= delay then
        done = true
        Spray()
    end
end
