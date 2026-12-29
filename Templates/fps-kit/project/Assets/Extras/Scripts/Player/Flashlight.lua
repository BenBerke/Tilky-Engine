-- Extras/Scripts/Player/Flashlight.lua
--
-- ONE JOB: a flashlight that shines where the player looks. T turns it on and off.
-- The light itself (its colour, range and width) is the Light on the Flashlight prefab.

public bool hasFlashlight = true
public Key toggleKey = Key.T
public bool onAtStart = false
public Entity lightPrefab = nil
public string sound = "Sounds/World/switch on.wav"

local light = nil
local on = false

local function Aimed()
    local camera = entity.camera
    local eye = Aim.Eye(entity, Aim.IsThirdPerson(entity))
    light.transform.position = eye - Vector3(0, 6, 0)
    light.transform.rotation = mathT.QuaternionFromEuler(-camera.pitch, camera.yaw, 0)
end

function Start()
    if lightPrefab == nil then return end
    light = Game.CreateEntity(lightPrefab, entity.transform.position)
    on = onAtStart
    light.light.isActive = on
end

function Update()
    if light == nil or not light.isValid then return end
    if hasFlashlight and GameTime.timeScale > 0 and Input.GetKeyDown(toggleKey) and Game.GetVariable("Health") > 0 then
        on = not on
        light.light.isActive = on
        if sound ~= "" then Audio.Play2D(sound) end
    end
    if on then Aimed() end
end
