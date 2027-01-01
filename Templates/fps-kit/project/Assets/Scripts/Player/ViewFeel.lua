-- Scripts/Player/ViewFeel.lua
--
-- ONE JOB: how the view feels on the move: the player grunts on a hard landing, and
-- jumping plays its sound. The landing dip is the engine's: the camera's Smooth
-- Stepping squats the view on hard landings, the way Doom does.
--
-- The walking bob isn't here: it's the Player Controller's View Bob (untick it there).
--
-- It changes the camera's aim for a moment.
--
-- It also shakes and kicks the view for everything else:
--     Global.ShakeView(strength)     -- explosions, big guns. 1 is a good thump.
--     Global.KickView(degrees)       -- the view jumps up, then settles back. Recoil.

@tooltip "How fast the player must be falling to grunt on landing, in units per second. Doom: 280."
public number hardLandingSpeed = 280
@tooltip "Sound of a hard landing."
public string landSound = "Sounds/Player/oof.wav"
@tooltip "Sound of a jump."
public string jumpSound = "Sounds/Player/jump.wav"
@tooltip "How fast the player must leave the ground for the jump sound to play, in units per second."
public number jumpSoundSpeed = 4

-- Not in Doom: the kit's own screen shake and recoil kick.
@tooltip "How far a shake of strength 1 moves the view, in degrees. 0: no screen shake."
public number shakeDegrees = 1.4
@tooltip "How much strength a shake loses each second."
public number shakeFade = 2.6
@tooltip "The strongest the shake can get, even when several shakes add up."
public number maxShake = 2
@tooltip "How much of the shake is up and down. 1: as much as side to side."
public number shakeUpDown = 0.7
@tooltip "How fast the view settles back after recoil. Higher is faster."
public number kickRecovery = 7
@tooltip "The most the view can jump from recoil, in degrees, even when several shots add up."
public number maxKick = 8
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"

local wasGrounded = true
local jumpSoundReady = true
local lastFallSpeed = 0
local shakeStrength = 0
local kickUp = 0
local appliedYaw = 0    -- what's on the camera right now, to take off before mouse look is read
local appliedPitch = 0

function Global.ShakeView(strength)
    shakeStrength = math.min(maxShake, math.max(shakeStrength, strength))
end

function Global.KickView(degrees)
    kickUp = math.min(maxKick, kickUp + degrees)
end

-- The camera the player sees through: the player's own, or the one on the Player
-- Controller's Camera Entity.
local function ViewCamera()
    local own = entity.camera
    local controller = entity.playerController
    local separate = controller ~= nil and controller.cameraEntity or nil
    if separate == nil or (own ~= nil and own.isActive) then return own end
    return separate.camera
end

local function UpdateViewOffsets(dt)
    local camera = ViewCamera()
    if camera == nil then return end

    camera.yaw = camera.yaw - appliedYaw
    camera.pitch = camera.pitch - appliedPitch

    shakeStrength = math.max(0, shakeStrength - shakeFade * dt)
    kickUp = kickUp * math.max(0, 1 - kickRecovery * dt)

    local amount = shakeStrength * shakeDegrees
    appliedYaw = mathT.RandomF(-amount, amount)
    appliedPitch = mathT.RandomF(-amount, amount) * shakeUpDown + kickUp

    camera.yaw = camera.yaw + appliedYaw
    camera.pitch = camera.pitch + appliedPitch
end

function Update()
    local dt = GameTime.deltaTime
    if dt > 0 then UpdateViewOffsets(dt) end

    -- The Die dispatch lowers the eye by itself, so step aside.
    if Game.GetVariable(healthVariable) <= 0 then return end

    local body = entity.rigidbody
    local velocity = body.velocity
    local grounded = body.isGrounded

    if grounded and not wasGrounded then
        if lastFallSpeed >= hardLandingSpeed then Audio.Play2D(landSound) end
    elseif wasGrounded and not grounded and velocity.y > jumpSoundSpeed and jumpSoundReady then
        Audio.Play2D(jumpSound)
        jumpSoundReady = false
    end
    -- A jump that catches a higher ledge while still rising touches the ground and
    -- leaves it again on the way up: that's the same jump, so no second sound until
    -- the player has really stood on the ground.
    if grounded and velocity.y <= jumpSoundSpeed then jumpSoundReady = true end
    wasGrounded = grounded
    lastFallSpeed = math.max(0, -velocity.y)
end
