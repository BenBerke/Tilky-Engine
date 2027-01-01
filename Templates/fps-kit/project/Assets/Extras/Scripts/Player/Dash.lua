-- Extras/Scripts/Player/Dash.lua
--
-- ONE JOB: a quick dash the way the player is walking, or forward when standing still.

@tooltip "Untick to play without the dash."
public bool canDash = true
@tooltip "Key that dashes."
public Key dashKey = Key.Q
@tooltip "How hard the dash pushes, in units per second. Friction ends it."
public number speed = 900
@tooltip "Seconds before you can dash again."
public number cooldown = 1
@tooltip "Also lets you dash while jumping or falling."
public bool inTheAir = true
@tooltip "Sound of the dash."
public string sound = "Sounds/FX/kick swing.wav"

local wait = 0

function Update()
    wait -= GameTime.deltaTime
    if not canDash or GameTime.timeScale == 0 or not Input.GetKeyDown(dashKey) or wait > 0 then return end
    if Game.GetVariable("Health") <= 0 or not entity.playerController.isActive then return end
    local body = entity.rigidbody
    if not inTheAir and not body.isGrounded then return end

    local forward = (Input.GetKey(Key.W) and 1 or 0) - (Input.GetKey(Key.S) and 1 or 0)
    local right = (Input.GetKey(Key.D) and 1 or 0) - (Input.GetKey(Key.A) and 1 or 0)
    if forward == 0 and right == 0 then forward = 1 end
    -- Yaw 90 is to the right of yaw 0 on the map, which the view shows on its left.
    local yaw = Aim.Camera(entity).yaw - math.deg(math.atan2(right, forward))
    body:AddVelocity(Aim.Direction(yaw, 0) * speed)
    wait = cooldown
    if sound ~= "" then Audio.Play2D(sound) end
end
