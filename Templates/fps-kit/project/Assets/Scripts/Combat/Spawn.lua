-- Scripts/Combat/Spawn.lua
--
-- ONE JOB: tells a new entity what to do first.
--
-- A new entity's scripts can't be reached until the next frame, so whoever creates it
-- leaves its orders here, and its own script takes them in Start:
--
--     local shot = Game.CreateEntity(projectilePrefab)
--     Spawn.Give(shot, { owner = entity, direction = aim })
--
--     function Start()
--         local orders = Spawn.Take(entity)     -- nil if nobody left any
--
-- What each script looks for:
--   Projectile.lua            owner, direction, and optionally velocity, target, power and damage
--   Grenade.lua               owner, velocity
--   Explosion.lua             owner, and optionally power, damage and hurt
--   SkagSpray.lua             owner, direction, and optionally power
--   BossCube.lua              to, monster
--   DoomMonster.lua           why: "raise", "respawn", "wake" or "skull" (see Monster.lua's Appear),
--                             and optionally damage
--
-- It only holds a class, so it isn't attached to anything.

class Spawn
end

function Spawn.Give(e, orders)
    if e == nil then return end
    local waiting = Global.SpawnOrders or {}
    Global.SpawnOrders = waiting

    -- Orders nobody took (a puff of smoke has no script to take them) go with their entity.
    for id, left in pairs(waiting) do
        if not left.entity.isValid then waiting[id] = nil end
    end
    waiting[e.id] = { entity = e, orders = orders }
end

function Spawn.Take(e)
    local id = e.id
    local left = Global.SpawnOrders and Global.SpawnOrders[id]
    if left ~= nil then
        Global.SpawnOrders[id] = nil
        return left.orders
    end

    -- Scripts written for older versions of the kit leave a shot's orders here.
    local old = Global.LaunchOrders and Global.LaunchOrders[id]
    if old ~= nil then Global.LaunchOrders[id] = nil end
    return old
end
