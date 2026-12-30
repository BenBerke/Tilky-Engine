-- Extras/Scripts/Story/Patrol.lua
--
-- ONE JOB: somebody who walks a round. Each stop is counted from where you put them:
-- 200, 0, 0 is 200 units along the map's X. After the last stop it starts again.
-- A talk stops the whole game, so nobody walks away in the middle of one.

@tooltip "Where they walk, one stop after the other, counted from where you put them: 200, 0, 0 is 200 units along the map's X."
public Vector3[] stops = {Vector3(160, 0, 0), Vector3(0, 0, 0)}
@tooltip "Seconds they wait at each stop."
public number waitAtStop = 2
@tooltip "Animation while walking."
public FlipbookAsset walkFlipbook = nil
@tooltip "Animation while waiting."
public FlipbookAsset standFlipbook = nil

local home = nil
local stop = 1
local waiting = 0
local walking = nil

local function Show(walk)
    if walking == walk then return end
    walking = walk
    local book = walk and walkFlipbook or standFlipbook
    if entity.hasFlipbook and book ~= nil and book ~= "" then entity.flipbook:Play(book, true) end
end

local function Go()
    if #stops == 0 then return end
    entity.pathfinder:SetDestination(home + stops[stop])
    entity.pathfinder:Resume()
    Show(true)
end

function Start()
    home = entity.transform.position
    Show(false)
    Go()
end

function OnPathfinderArrived()
    if waiting > 0 or #stops == 0 then return end
    waiting = math.max(0.05, waitAtStop)
    entity.pathfinder:Stop()
    Show(false)
end

function Update()
    if waiting <= 0 then return end
    waiting -= GameTime.deltaTime
    if waiting <= 0 then
        stop = stop % #stops + 1
        Go()
    end
end
