-- Extras/Scripts/World/JumpPad.lua
--
-- ONE JOB: throws whoever steps on it into the air. Turn the entity to choose the way
-- Forward pushes.

public number up = 750                   -- units per second. About 230 units high
public number forward = 0                -- units per second
public string sound = "Sounds/World/tink.wav"

local wait = 0

local function Launch(other)
    if wait > 0 or not other.hasRigidbody or other.rigidbody.isStatic then return end
    wait = 0.3
    local body = other.rigidbody
    local push = Aim.Direction(Screen.Yaw(entity), 0) * forward
    body.velocity = Vector3(body.velocity.x + push.x, up, body.velocity.z + push.z)
    if sound ~= "" then Audio.PlayAt(sound, entity.transform.position) end
end

function OnTriggerEnter(other) Launch(other) end
function OnTrigger(other) Launch(other) end

function Update()
    wait -= GameTime.deltaTime
end
