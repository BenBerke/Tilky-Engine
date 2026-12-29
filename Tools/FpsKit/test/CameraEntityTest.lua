-- Test only, never shipped: playerController.cameraEntity and cameraOffset from Lua.
-- The player keeps its own Camera (the kit's scripts use it); this one is added in the game.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 1500 --lua CameraEntityTest
-- Prints "CETEST <check> PASS|FAIL ..." lines; the last one is "CETEST done <passed>/<total>".

local req, cam, child
local time, phase, passed, total = 0, 0, 0, 0

local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    Debug.LogWarning("CETEST " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

local function Near(a, b, reach) return mathT.Vector3Distance(a, b) < (reach or 0.1) end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
end

function Update()
    time = time + GameTime.deltaTime
    local pc, me = entity.playerController, entity.transform.position

    if phase == 0 and time > 0.5 then
        check("none at first", pc.cameraEntity == nil)
        pc.cameraEntity = req
        check("one without a Camera is refused", pc.cameraEntity == nil)

        cam = Game.CreateEntity()
        cam:AddComponent(Component.Camera)
        cam.transform.position = me + Vector3(0, 50, 0)
        child = Game.CreateEntity()
        child.transform.position = cam.transform.position + Vector3(0, 0, 10)
        child:SetParent(cam)
        pc.cameraEntity = cam
        cam.camera.isActive = true
        check("set", pc.cameraEntity ~= nil and pc.cameraEntity.id == cam.id)
        phase, time = 1, 0
    elseif phase == 1 and time > 0.5 then
        check("placed where it was put", Near(pc.cameraOffset, Vector3(0, 50, 0)), pc.cameraOffset.y)
        check("eye", Near(cam.camera:GetEyePosition(), me + Vector3(0, 50, 0)))
        cam.camera.yaw, cam.camera.pitch = 90, 0
        entity.rigidbody.velocity = Vector3(200, 0, 0)
        phase, time = 2, 0
    elseif phase == 2 and time > 0.2 then
        check("follows the player", Near(cam.transform.position, me + Vector3(0, pc.currentEyeHeight, 0), 1), pc.currentEyeHeight)
        check("child turned with the view", Near(child.transform.position, cam.transform.position + Vector3(10, 0, 0), 0.5))
        pc.cameraOffset = Vector3(0, 60, -40)
        phase, time = 3, 0
    elseif phase == 3 and time > 0.3 then
        check("offset turns with the view", Near(cam.camera:GetEyePosition(), me + Vector3(-40, 60, 0), 1))
        local hit = cam.camera:Raycast(200, true)
        check("its ray ignores the player", hit == nil or hit.entity == nil or hit.entity.id ~= entity.id)
        pc.cameraEntity = nil
        check("cleared", pc.cameraEntity == nil)
        entity.camera.isActive = true
        phase, time = 4, 0
    elseif phase == 4 and time > 0.2 then
        check("own camera again", Near(entity.camera:GetEyePosition(), me + Vector3(0, pc.eyeHeight, 0), 1))
        Debug.LogWarning("CETEST done " .. passed .. "/" .. total)
        req.name = "BOT:|DONE"
        phase = 5
    end
end
