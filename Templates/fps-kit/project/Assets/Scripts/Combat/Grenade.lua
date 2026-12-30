-- Scripts/Combat/Grenade.lua
--
-- ONE JOB: a thrown grenade: it flies, bounces off walls, floors and monsters, rolls to
-- a stop, and goes off when its fuse runs out.
--
-- Why this is a script: physics bodies don't bounce. Each frame it casts a short ray
-- along the way it's about to go, so it can't skip through a thin wall.
--
-- Whoever throws it spawns the prefab and leaves its orders (see Spawn.lua and
-- QuickActions.lua):
--     Spawn.Give(grenade, { owner = owner, velocity = velocity })

@tooltip "Seconds until it goes off."
public number fuse = 2.5
@tooltip "How strongly gravity pulls it down. Higher: falls faster. In units per second, added each second."
public number gravity = 1040
@tooltip "How much speed it keeps when it bounces, 0 to 1. 0: doesn't bounce."
public number bounciness = 0.45
@tooltip "How much speed it keeps when it slides or rolls along a surface, 0 to 1. Lower: stops sooner."
public number rollFriction = 0.7
@tooltip "When it moves slower than this on a floor, it stops. In units per second."
public number stopSpeed = 64
@tooltip "How big the grenade is, in units."
public number radius = 4.8
@tooltip "Sound of a hard bounce."
public string bounceSound = "Sounds/FX/grenade bounce.wav"
@tooltip "Prefab of the explosion."
public Entity explosionPrefab = nil

local owner = nil
local velocity = Vector3(0, 0, 0)
local age = 0
local resting = false

function Start()
    local orders = Spawn.Take(entity)
    if orders == nil then return end
    owner = orders.owner
    velocity = orders.velocity
end

local function Explode()
    if explosionPrefab ~= nil then
        local blast = Game.CreateEntity(explosionPrefab)
        Aim.PutCentreAt(blast, Aim.Centre(entity))
        -- An explosion wants to know who to blame for what it hits.
        Spawn.Give(blast, { owner = owner })
    end
    entity:Destroy()
end

local function Bounce(hit)
    local speed = velocity.length
    local normal = hit.normal
    local into = velocity.x * normal.x + velocity.y * normal.y + velocity.z * normal.z

    -- Split the speed into straight off the surface and along it, and lose some of each.
    local along = velocity - normal * into
    velocity = along * rollFriction - normal * (into * bounciness)
    Aim.PutCentreAt(entity, hit.position + normal * radius)

    if speed > 100 then Audio.PlayAt(bounceSound, hit.position, math.min(1, speed / 480)) end

    -- In a liquid it splashes and stays down.
    local isFloor = hit.type == "SectorFloor"
    local sector = isFloor and hit.sector or nil
    if sector ~= nil and sector:HasTag("Liquid", hit.floorIndex) then
        if Global.Fx ~= nil then Global.Fx.Splash(hit.position, sector, true, hit.floorIndex) end
        velocity = Vector3(0, 0, 0)
        resting = true
        return
    end

    if isFloor and velocity.length < stopSpeed then
        velocity = Vector3(0, 0, 0)
        resting = true
    end
end

function Update()
    local dt = GameTime.deltaTime
    age = age + dt
    if age >= fuse then
        Explode()
        return
    end

    if resting then
        -- Rides a floor that moves, and falls if the floor drops away.
        local position = entity.transform.position
        local sector = Game.GetSectorAt(position)
        if sector ~= nil then
            -- The floor it lies on: floor 1 is the lowest, and one upstairs would drop to it.
            local floor = sector:GetFloorHeightAt(position, sector:GetFloorIndexAt(position))
            if position.y > floor + 2 then
                resting = false
            else
                entity.transform.position.y = floor
            end
        end
        return
    end

    velocity = velocity - Vector3(0, gravity * dt, 0)
    local step = velocity.length * dt
    if step <= 0 then return end

    local ignored = owner ~= nil and owner.isValid and owner.id or entity.id
    local hit = Game.Raycast(Aim.Centre(entity), velocity, step + radius, ignored, true)
    if hit ~= nil and (hit.entity == nil or hit.entity.id ~= entity.id) then
        Bounce(hit)
    else
        entity.transform.position = entity.transform.position + velocity * dt
    end
end
