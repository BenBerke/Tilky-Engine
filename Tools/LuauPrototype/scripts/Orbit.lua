-- Circles its start point and measures the distance to it. Mostly engine calls.
public number radius = 32
public number degreesPerSecond = 90

local centre = nil
local angle = 0

function Start()
    centre = entity.transform.position
end

function Update()
    angle = angle + mathT.DegToRad(degreesPerSecond) * GameTime.deltaTime
    entity.transform.position = centre + Vector3(math.sin(angle), 0, math.cos(angle)) * radius
    entity.transform.position.y = centre.y + math.sin(angle * 4) * 4
    Global.distance = entity.transform:DistanceTo(centre)
end
