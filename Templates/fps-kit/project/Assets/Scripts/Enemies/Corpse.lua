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
-- Getting up again (an Arch-vile) is the job of Monsters/Monster.lua.

@tooltip "How strongly gravity pulls the body down. Higher: falls faster. In units per second, added each second. Doom: 1225."
public number fallAcceleration = 1225
@tooltip "How much of its speed a sliding body keeps each tic, 0 to 1. Lower stops sooner. Doom: 0.90625."
public number slideFriction = 0.90625
@tooltip "The highest step a sliding body can climb, in units. Doom: 24."
public number slideStepHeight = 24

local dead = false
local fallSpeed = 0
local slideX, slideZ = 0, 0            -- units per second: the shove it died with

-- Doom's slide stops at walls and steps too high. Checked with a line at step height
-- from the body's middle to its edge past the new spot.
local function CanSlideTo(position, x, z)
    if Game.GetSectorAt(Vector3(x, position.y, z)) == nil then return false end
    local dx, dz = x - position.x, z - position.z
    local length = math.sqrt(dx * dx + dz * dz)
    if length <= 0 then return true end
    local radius = entity.collider.scale.x * entity.transform.scale.x
    local y = position.y + slideStepHeight + 1
    local edge = Vector3(x + dx / length * radius, y, z + dz / length * radius)
    return Game.LineOfSight(Vector3(position.x, y, position.z), edge)
end

local function Slide(position, dt)
    if slideX == 0 and slideZ == 0 then return position end

    -- Straight on; along one wall (one axis), as Doom's P_SlideMove; or stop.
    local nx, nz = position.x + slideX * dt, position.z + slideZ * dt
    if CanSlideTo(position, nx, nz) then position = Vector3(nx, position.y, nz)
    elseif CanSlideTo(position, nx, position.z) then position = Vector3(nx, position.y, position.z); slideZ = 0
    elseif CanSlideTo(position, position.x, nz) then position = Vector3(position.x, position.y, nz); slideX = 0
    else slideX, slideZ = 0, 0 end

    local keep = slideFriction ^ (dt * 35)
    slideX, slideZ = slideX * keep, slideZ * keep
    -- Doom's STOPSPEED: 1/16 of a unit a tic.
    if slideX * slideX + slideZ * slideZ < (35 / 16) ^ 2 then slideX, slideZ = 0, 0 end
    return position
end

-- Called by its Monster object (Monsters/Monster.lua) as it dies: the shove the killing
-- blow gave it, in units per second.
public function Shove(x, z)
    slideX, slideZ = x, z
end

function BecomeCorpse()
    dead = true
    entity.collider.isTrigger = true
    entity.rigidbody.gravityScale = 0
    entity.rigidbody:Stop()
    if Global.Fx ~= nil then Global.Fx.Pool(entity) end
end

function Update()
    if not dead then return end

    entity.rigidbody:Stop() -- physics doesn't move it: Slide below does, stopping at walls

    local transform = entity.transform
    local position = Slide(transform.position, GameTime.deltaTime)
    local sector = Game.GetSectorAt(position)
    if sector == nil then return end

    -- The floor the body is on (or above): a room over a room has several, and
    -- floor 1 is the lowest one, so a body upstairs would drop through to it.
    local floor = sector:GetFloorHeightAt(position, sector:GetFloorIndexAt(position))
    local height = floor
    if position.y > floor then
        local dt = GameTime.deltaTime
        fallSpeed = fallSpeed + fallAcceleration * GameTime.deltaTime
        height = math.max(floor, position.y - fallSpeed * dt)
    else
        fallSpeed = 0
    end
    transform.position = Vector3(position.x, height, position.z)
end
