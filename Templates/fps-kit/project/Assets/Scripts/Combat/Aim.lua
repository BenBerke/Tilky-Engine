-- Scripts/Combat/Aim.lua
--
-- ONE JOB: where a view points and where the middle of a thing is, for every script
-- that shoots, throws or explodes.
--
-- It only holds a class, so it isn't attached to anything.

class Aim
end

-- The direction of a yaw and a pitch, in degrees.
function Aim.Direction(yawDegrees, pitchDegrees)
    local yaw = mathT.DegToRad(yawDegrees)
    local pitch = mathT.DegToRad(pitchDegrees)
    return Vector3(math.sin(yaw) * math.cos(pitch), math.sin(pitch), math.cos(yaw) * math.cos(pitch))
end

-- Where a camera looks, turned by some degrees.
function Aim.View(camera, yawOffset, pitchOffset)
    return Aim.Direction(camera.yaw + (yawOffset or 0), camera.pitch + (pitchOffset or 0))
end

-- The middle of an entity's picture: its Transform's position is at the bottom.
function Aim.Centre(e)
    return e.transform.position + Vector3(0, e.boxSize.y * 0.5, 0)
end

function Aim.PutCentreAt(e, point)
    e.transform.position = point - Vector3(0, e.boxSize.y * 0.5, 0)
end
