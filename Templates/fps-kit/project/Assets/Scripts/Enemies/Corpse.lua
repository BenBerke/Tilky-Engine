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
-- Getting up again (an Arch-vile) and the orders a spawned monster finds when it
-- starts are DoomMonster.lua's job.

public number fallAcceleration = 1225 -- units per second, each second. Doom's gravity: 1 unit a tic, each tic

local dead = false
local fallSpeed = 0

function BecomeCorpse()
    dead = true
    entity.collider.isTrigger = true
    entity.rigidbody.gravityScale = 0
    entity.rigidbody:Stop()
    if Global.Fx ~= nil then Global.Fx.Pool(entity) end
end

function Update()
    if not dead then return end

    entity.rigidbody:Stop() -- a last shot's knockback mustn't slide it along

    local transform = entity.transform
    local position = transform.position
    local sector = Game.GetSectorAt(position)
    if sector == nil then return end

    -- The floor the body is on (or above): a room over a room has several, and
    -- floor 1 is the lowest one, so a body upstairs would drop through to it.
    local floor = sector:GetFloorHeightAt(position, sector:GetFloorIndexAt(position))
    if position.y > floor then
        local dt = GameTime.deltaTime
        fallSpeed = fallSpeed + fallAcceleration * GameTime.deltaTime
        position.y = math.max(floor, position.y - fallSpeed * dt)
    else
        fallSpeed = 0
        position.y = floor
    end
    transform.position = position
end
