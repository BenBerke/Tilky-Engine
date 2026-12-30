-- Scripts/World/LiquidSplashes.lua
--
-- ONE JOB: makes things splash when they land in or move through a liquid. It's on the
-- Player prefab and watches every moving thing near the player, a few times a second.
--
-- Why this is a script: no event fires for "something entered a liquid" that also says
-- how fast it was going.
--
-- To make a sector a liquid, give it the tag Liquid and one of Water, Nukage or Lava.
-- Fx.lua does the splash. Grenades tell it themselves, because they have no collider.

@tooltip "Things further from the player than this make no splashes, in units."
public number watchRadius = 1680
@tooltip "How many times a second it checks for things in liquids."
public number checksPerSecond = 10
@tooltip "How fast a thing must move through a liquid to make splashes, in units per second."
public number wadeSpeed = 100
@tooltip "Seconds between two wading splashes of the same thing."
public number wadeGap = 0.35
@tooltip "How far above a liquid a thing can be and still count as in it, in units."
public number surfaceReach = 6

local wait = 0
local wading = {}       -- entity id -> seconds until its next wading splash

function Update()
    local dt = GameTime.deltaTime
    wait = wait - dt
    if wait > 0 or dt <= 0 or Global.Fx == nil then return end
    local interval = 1 / checksPerSecond
    wait = interval

    local seen = {}
    for _, thing in ipairs(Game.OverlapSphere(entity.transform.position, watchRadius)) do
        local body = thing.rigidbody
        if body ~= nil and not body.isStatic then
            local position = thing.transform.position
            local sector = Game.GetSectorAt(position)
            -- The floor it's on: a bridge over the liquid is another floor.
            local floor = sector ~= nil and sector:GetFloorIndexAt(position) or 1

            if sector ~= nil and sector:HasTag("Liquid", floor) and position.y <= sector:GetFloorHeightAt(position, floor) + surfaceReach then
                seen[thing.id] = true
                local velocity = body.velocity
                local speed = math.sqrt(velocity.x * velocity.x + velocity.z * velocity.z)

                local left = wading[thing.id]
                if left == nil then
                    -- Just arrived.
                    Global.Fx.Splash(position, sector, true, floor)
                    wading[thing.id] = wadeGap
                else
                    left = left - interval
                    if left <= 0 and speed >= wadeSpeed then
                        Global.Fx.Splash(position, sector, false, floor)
                        left = wadeGap
                    end
                    wading[thing.id] = left
                end
            end
        end
    end

    -- Out of it, so that coming back splashes again.
    for id in pairs(wading) do
        if not seen[id] then wading[id] = nil end
    end
end
