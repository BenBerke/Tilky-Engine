-- Scripts/Enemies/Corpse.lua
--
-- ONE JOB: keeps a dead monster's body on the floor, without it getting in the way.
--
-- Why this is a script: nothing should bump into or shoot a corpse, so its collider
-- becomes a trigger. But a trigger doesn't stand on floors, so physics would let the
-- body fall out of the level. This does the falling itself, and follows the floor if
-- it moves, so a flying monster drops to the ground and a body on a lift rides it.
--
-- The monster's Die dispatch calls BecomeCorpse with a Call Function dispatch.
--
-- It also does two small jobs for other scripts, because every monster has it:
--   * A body with a Raise Prefab can be brought back by a Necromancer
--     (Necromancer.lua): it is listed in Global.Corpses.
--   * A monster made by a Necromancer or a Boss Spitter finds its orders in
--     Global.RaiseOrders / Global.WakeOrders when it starts: get up first, or go
--     straight after someone.

public Entity raisePrefab = nil   -- what a Necromancer turns this body back into (usually its own prefab)
public string raiseFlipbook = ""  -- getting up: the death frames backwards
public number raiseSeconds = 0    -- how long that takes

local FALL_ACCELERATION = 1200 -- units per second, each second

local dead = false
local fallSpeed = 0

function BecomeCorpse()
    dead = true
    entity.collider.isTrigger = true
    entity.rigidbody.gravityScale = 0
    entity.rigidbody:Stop()
    if Global.Fx ~= nil then Global.Fx.Pool(entity) end

    if raisePrefab ~= nil then
        Global.Corpses = Global.Corpses or {}
        Global.Corpses[entity.id] = { body = entity, prefab = raisePrefab, flipbook = raiseFlipbook, seconds = raiseSeconds }
    end
end

local function Hunt(target)
    if target ~= nil and target.isValid then entity.monsterAI:Wake(target) end
end

local function GetUp(target)
    entity.monsterAI.isActive = true
    entity.pathfinder.isActive = true
    entity.flipbook:Play(entity.monsterAI.walkFlipbook, true)
    Hunt(target)
end

function Start()
    local raise = Global.RaiseOrders and Global.RaiseOrders[entity.id]
    if raise ~= nil then
        Global.RaiseOrders[entity.id] = nil
        -- Lies still and plays its death backwards, then carries on.
        entity.monsterAI.isActive = false
        entity.pathfinder.isActive = false
        if raiseFlipbook ~= "" then entity.flipbook:Play(raiseFlipbook, true) end
        Invoke(GetUp, raiseSeconds, raise.target)
        return
    end

    local wake = Global.WakeOrders and Global.WakeOrders[entity.id]
    if wake ~= nil then
        Global.WakeOrders[entity.id] = nil
        Hunt(wake.target)
    end
end

function Update()
    if not dead then return end

    entity.rigidbody:Stop() -- a last shot's knockback mustn't slide it along

    local position = entity.transform.position
    local sector = Game.GetSectorAt(position)
    if sector == nil then return end

    local floor = sector:GetFloorHeightAt(position)
    if position.y > floor then
        fallSpeed = fallSpeed + FALL_ACCELERATION * GameTime.deltaTime
        position.y = math.max(floor, position.y - fallSpeed * GameTime.deltaTime)
    else
        fallSpeed = 0
        position.y = floor
    end
    entity.transform.position = position
end
