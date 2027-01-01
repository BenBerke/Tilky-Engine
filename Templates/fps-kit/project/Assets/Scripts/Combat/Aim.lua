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

-- The camera a player sees through: the player's own, or the one on the Player
-- Controller's Camera Entity. nil for something without either, like a monster.
function Aim.Camera(player)
    local own = player.camera
    local controller = player.playerController
    local separate = controller ~= nil and controller.cameraEntity or nil
    if separate == nil or (own ~= nil and own.isActive) then return own end
    return separate.camera
end

-- Whether a player is seen in 3rd person. Scripts ask once, when they start, and keep
-- the answer: a script that changes the Player Controller's View while playing would
-- have to tell them.
function Aim.IsThirdPerson(player)
    local controller = player.playerController
    return controller ~= nil and controller.view == PlayerView.ThirdPerson
end

-- Where a player's shots start. In 1st person that's the camera. In 3rd person the
-- camera is far behind the player, so it's the eye of the player's body.
function Aim.Eye(player, thirdPerson)
    if not thirdPerson then return Aim.Camera(player):GetEyePosition() end
    return player.transform.position + Vector3(0, player.playerController.eyeHeight, 0)
end

-- The yaw and pitch, in degrees, from `eye` to what the crosshair is on.
--
-- In 3rd person the camera looks past the player from behind, above and to the side, so
-- a shot that only copied its angles would land beside the crosshair. This finds the
-- point under the crosshair first, then aims from the eye at that.
local FURTHEST = 8000
local NEAREST = 96 -- something closer than this would twist the shot sideways
function Aim.Look(player, eye, thirdPerson)
    local camera = Aim.Camera(player)
    if not thirdPerson then return camera.yaw, camera.pitch end

    -- Starts beside the player, so what's between the camera and the player doesn't count.
    local hit = camera:Raycast(FURTHEST, true, RayType.General)
    local distance = hit ~= nil and math.max(hit.distance, NEAREST) or FURTHEST
    local forward = Aim.View(camera)
    local back = camera:GetEyePosition()
    local toEye = eye - back
    local beside = math.max(0, toEye.x * forward.x + toEye.y * forward.y + toEye.z * forward.z)

    local way = back + forward * (beside + distance) - eye
    local flat = math.sqrt(way.x * way.x + way.z * way.z)
    return math.deg(math.atan(way.x, way.z)), math.deg(math.atan(way.y, flat))
end

-- The middle of an entity's picture: its Transform's position is at the bottom.
function Aim.Centre(e)
    return e.transform.position + Vector3(0, e.boxSize.y * 0.5, 0)
end

function Aim.PutCentreAt(e, point)
    e.transform.position = point - Vector3(0, e.boxSize.y * 0.5, 0)
end
