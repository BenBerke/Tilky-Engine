-- Scripts/Combat/Projectile.lua
--
-- ONE JOB: flies a fireball, rocket or plasma bolt until it hits something.
-- Every prefab in Prefabs/Projectiles runs this script with different numbers.
--
-- Why this is a script: no dispatch can aim a shot at something that moves.
--
-- Whoever fires it spawns the prefab, then leaves it its orders in a shared table,
-- because a new entity's scripts don't start until the next frame:
--     Global.LaunchOrders[shot.id] = { owner = owner, direction = direction }
-- (see Weapon.lua and Enemies/DoomMonster.lua). Target is optional, only
-- Homing uses it. An optional velocity (units per second) replaces direction and
-- speed: Doom's monsters aim their missiles up or down on top of their speed.
--
-- It doesn't use physics. Each frame it casts a short ray along the way it's about
-- to go, so even a very fast rocket can't skip through a thin wall. With a Radius it
-- is a ball that size, like Doom's missiles: it bursts as soon as its edge touches a
-- wall or something solid, so it can't slip past the side of a monster.

public number speed = 348
public int damageMin = 3
public int damageMax = 24
public number lifetime = 8          -- seconds before it disappears by itself
public number homing = 0            -- degrees per second it turns toward its target (per turn with Tracer Tics)
public int tracerTics = 0           -- Doom's Revenant missile: every this many tics it turns up to Homing degrees and climbs 1/8 unit per tic toward the target. 0: smooth homing
public Entity impactPrefab = nil    -- spawned where it hits: a flash or an explosion
public int damageMultipleOf = 0     -- 0: any amount from min to max. Else only multiples of it (Doom: 1d8 x 100 for the SKAG)
public number radius = 0            -- how big it is. 0: just a point

local owner = nil
local target = nil
local direction = Vector3(0, 0, 1)
local velocity = nil -- units per second
local age = 0
local tic = 0

-- Picks up the orders left by whoever fired it.
function Start()
    local orders = Global.LaunchOrders and Global.LaunchOrders[entity.id]
    if orders == nil then return end
    Global.LaunchOrders[entity.id] = nil
    owner = orders.owner
    target = orders.target
    direction = mathT.Vector3Normalize(orders.direction)
    if orders.velocity ~= nil then velocity = orders.velocity end
end

local function Velocity()
    if velocity == nil then velocity = direction * speed end
    return velocity
end

-- The middle of the sprite: the Transform's position is at the sprite's bottom.
local function Centre()
    return entity.transform.position + Vector3(0, entity.boxSize.y * 0.5, 0)
end

-- A damage roll. With damageMultipleOf, only multiples of it (Doom's 1d8 x damage).
local function RollDamage()
    if damageMultipleOf > 0 then
        local low = math.ceil(damageMin / damageMultipleOf)
        local high = math.max(low, math.floor(damageMax / damageMultipleOf))
        return mathT.Random(low, high) * damageMultipleOf
    end
    return mathT.Random(damageMin, damageMax)
end

local function Explode(hit)
    local at = Centre()

    if hit ~= nil then
        -- Back out of the wall, so the flash isn't drawn inside it.
        at = hit.position - direction * 8

        -- Monsters of one kind never hurt each other with missiles, as in Doom.
        local ownerAlive = owner ~= nil and owner.isValid
        local sameKind = hit.entity ~= nil and ownerAlive and hit.entity.name == owner.name
        if hit.entity ~= nil and ownerAlive and Global.SameSpecies ~= nil and Global.SameSpecies(owner, hit.entity) then sameKind = true end
        if hit.entity ~= nil and not sameKind then
            -- Shoved away from where it struck, not from whoever fired it.
            Global.ApplyDamage(hit.entity, RollDamage(), owner, Centre())
        end
    end

    if impactPrefab ~= nil then
        local impact = Game.CreateEntity(impactPrefab)
        impact.transform.position = at - Vector3(0, impact.boxSize.y * 0.5, 0)

        -- An explosion wants to know who to blame for what it hits, and the SKAG's
        -- spray which way the shot was flying.
        Global.BlastAttackers = Global.BlastAttackers or {}
        Global.BlastAttackers[impact.id] = owner
        Global.BlastDirections = Global.BlastDirections or {}
        Global.BlastDirections[impact.id] = direction
    end

    entity:Destroy()
end

-- Anything solid the ball's edge touches along this step, before `limit` (where the
-- centre line meets something). Checked in steps no longer than the radius, so a fast
-- ball can't jump over a thin monster.
local function TouchAlong(from, step, ignored, limit)
    local samples = math.max(1, math.ceil(step / radius))
    for i = 0, samples do
        local along = step * i / samples
        if limit ~= nil and along >= limit then return nil end
        local at = from + direction * along
        for _, other in ipairs(Game.OverlapSphere(at, radius)) do
            if other.id ~= entity.id and other.id ~= ignored and other.isValid and not other.collider.isTrigger then
                return { entity = other, position = at + direction * radius, distance = along }
            end
        end
    end
    return nil
end

function Update()
    local dt = GameTime.deltaTime
    age = age + dt
    if age > lifetime then
        Explode(nil)
        return
    end

    -- Homing: bend a little toward the target each frame.
    if homing > 0 and tracerTics <= 0 and target ~= nil and target.isValid then
        local wanted = mathT.Vector3Normalize(target.transform.position + Vector3(0, 32, 0) - Centre())
        local turn = math.min(1, mathT.DegToRad(homing) * dt)
        direction = mathT.Vector3Normalize(direction + (wanted - direction) * turn)
        velocity = direction * Velocity().length
    end

    local v = Velocity()
    direction = mathT.Vector3Normalize(v)
    local step = v.length * dt
    local ignored = owner ~= nil and owner.isValid and owner.id or 0
    -- A ball touches a wall when its centre is `radius` away from it.
    local hit = Game.Raycast(Centre(), direction, step + 4 + radius, ignored, true, RayType.Bullet)
    if radius > 0 then
        local touched = TouchAlong(Centre(), step, ignored, hit and hit.distance or nil)
        if touched ~= nil then hit = touched end
    end
    if hit ~= nil then
        Explode(hit)
    else
        entity.transform.position = entity.transform.position + direction * step
    end
end

-- Doom's A_Tracer, once a tic (FixedUpdate runs at Doom's 35 tics a second):
-- every Tracer Tics it turns at most Homing degrees toward the target, and its
-- climb changes by 1/8 unit per tic toward the target's height + 40.
function FixedUpdate()
    if tracerTics <= 0 then return end
    tic = tic + 1
    if tic % tracerTics ~= 0 then return end
    if target == nil or not target.isValid then return end
    if target.monsterAI ~= nil and target.monsterAI.state == MonsterAIState.Dead then return end

    local v = Velocity()
    local flatSpeed = math.sqrt(v.x * v.x + v.z * v.z)
    if flatSpeed <= 0 then return end

    local me, t = entity.transform.position, target.transform.position
    local current = math.deg(math.atan(v.x, v.z))
    local exact = math.deg(math.atan(t.x - me.x, t.z - me.z))
    local delta = (exact - current + 180) % 360 - 180
    if math.abs(delta) <= homing then current = exact
    elseif delta > 0 then current = current + homing
    else current = current - homing end
    local yaw = math.rad(current)

    local perTic = flatSpeed / 35
    local dx, dz = math.abs(t.x - me.x), math.abs(t.z - me.z)
    local ticsAway = math.max(1, math.floor((dx + dz - math.min(dx, dz) * 0.5) / perTic))
    local slope = (t.y + 40 - me.y) / ticsAway
    local climb = v.y / 35
    if slope < climb then climb = climb - 0.125 else climb = climb + 0.125 end

    velocity = Vector3(math.sin(yaw) * flatSpeed, climb * 35, math.cos(yaw) * flatSpeed)
end
