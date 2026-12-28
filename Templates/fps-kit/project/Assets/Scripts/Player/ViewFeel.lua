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

public number hardLandingSpeed = 280  -- falling this fast (units per second) grunts. Doom's: 8 units a tic
public string landSound = "Sounds/Player/oof.wav"
public string jumpSound = "Sounds/Player/jump.wav"
public number jumpSoundSpeed = 4      -- leaving the ground faster than this upward plays the jump sound

-- Not in Doom: the kit's own screen shake and recoil kick.
public number shakeDegrees = 1.4      -- how far a strength 1 shake moves the view
public number shakeFade = 2.6         -- how much strength it loses per second
public number maxShake = 2            -- shakes never add up past this strength
public number shakeUpDown = 0.7       -- how much of the shake is up and down (1 = as much as side to side)
public number kickRecovery = 7        -- how fast a recoil kick settles back
public number maxKick = 8             -- kicks never add up past this many degrees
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

local function UpdateViewOffsets(dt)
    local camera = entity.camera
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
