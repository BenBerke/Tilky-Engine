-- Extras/Scripts/World/SecurityCamera.lua
--
-- ONE JOB: turns a security camera slowly left and right. A Security Monitor shows what
-- it sees. Turn the entity to aim it; Pitch on its Camera component tilts it.

public number turn = 35                  -- degrees to each side
public number seconds = 8                -- for a whole swing

local time = 0
local yaw = nil

function Update()
    if yaw == nil then yaw = Screen.Yaw(entity) end
    time += GameTime.deltaTime
    entity.camera.yaw = yaw + math.sin(time / math.max(0.1, seconds) * math.pi * 2) * turn
end
