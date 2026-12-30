-- Extras/Scripts/World/MovingPlatform.lua
--
-- ONE JOB: a platform that goes back and forth, and carries what stands on it.
-- Move is where it goes, counted from where you put it.

@tooltip "How far it moves from where you put it, in units. 0, 0, 256: 256 units along the map's Z."
public Vector3 move = Vector3(0, 0, 256)
@tooltip "Seconds it takes to get from one end to the other."
public number seconds = 3
@tooltip "Seconds it waits at each end."
public number wait = 1
@tooltip "Starts moving with the level. Off: waits for its \"Start Platform\" dispatch."
public bool movesAtStart = true
@tooltip "Goes there once and stays."
public bool onlyOnce = false

local home = nil
local share = 0                          -- 0 at home, 1 at the other end
local way = 1
local waiting = 0
local running = false

public function StartPlatform()
    running = true
end

public function StopPlatform()
    running = false
end

function Start()
    home = entity.transform.position
    running = movesAtStart
    waiting = wait
end

-- Everything standing on top of it.
local function Riders()
    local riders = {}
    local at, scale, box = entity.transform.position, entity.transform.scale, entity.collider.scale
    local size = Vector3(box.x * scale.x, box.y * scale.y, box.z * scale.z)
    local top = at.y + size.y
    for _, other in ipairs(Game.OverlapSphere(Vector3(at.x, top, at.z), math.max(size.x, size.z) * 0.75 + 32)) do
        if other.id ~= entity.id and other.hasRigidbody and not other.rigidbody.isStatic then
            local p = other.transform.position
            if math.abs(p.x - at.x) < size.x / 2 + 12 and math.abs(p.z - at.z) < size.z / 2 + 12 and math.abs(p.y - top) < 8 then
                table.insert(riders, other)
            end
        end
    end
    return riders
end

function Update()
    local dt = GameTime.deltaTime
    if not running or dt <= 0 then return end
    if waiting > 0 then
        waiting -= dt
        return
    end

    share += way * dt / math.max(0.05, seconds)
    if share >= 1 or share <= 0 then
        share = math.max(0, math.min(1, share))
        way = -way
        waiting = wait
        if onlyOnce then running = false end
    end
    local smooth = share * share * (3 - 2 * share) -- starts and stops softly
    local riders = Riders()
    local before = entity.transform.position
    entity.transform.position = home + move * smooth
    local step = entity.transform.position - before
    for _, rider in ipairs(riders) do rider.transform.position = rider.transform.position + step end
end
