-- Test only, never shipped: ViewFeel's shake and kick reach the camera the player sees
-- through, on the player itself and then on a separate Camera Entity.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 1500 --lua ViewFeelCameraTest
-- Prints "VFTEST <check> PASS|FAIL ..." lines; the last one is "VFTEST done <passed>/<total>".

local req, cam
local time, phase, passed, total = 0, 0, 0, 0
local most = 0      -- the furthest the view has been from straight ahead

local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    Debug.LogWarning("VFTEST " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

local function Seen() return cam ~= nil and cam.camera or entity.camera end

-- Kicks the view, then shakes it, and looks that it settles where it was.
local function Steps(first, label)
    local camera = Seen()
    if phase == first and time > 0.5 then
        camera.yaw, camera.pitch, most = 90, 0, 0 -- yaw wraps at 0
        Global.KickView(5)
        phase, time = first + 1, 0
    elseif phase == first + 1 then
        most = math.max(most, camera.pitch)
        if time > 2 then
            check(label .. ": kick moves the view", most > 2, most)
            check(label .. ": kick settles back", math.abs(camera.pitch) < 0.05, camera.pitch)
            most = 0
            Global.ShakeView(1)
            phase, time = first + 2, 0
        end
    elseif phase == first + 2 then
        most = math.max(most, math.abs(camera.yaw - 90))
        if time > 2 then
            check(label .. ": shake moves the view", most > 0.1, most)
            check(label .. ": shake settles back", math.abs(camera.yaw - 90) < 0.05 and math.abs(camera.pitch) < 0.05, camera.yaw)
            phase, time = first + 3, 0
        end
    end
end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
end

function Update()
    time = time + GameTime.deltaTime
    if phase < 3 then
        Steps(0, "own camera")
    elseif phase == 3 then
        -- What the Create Camera Entity button leaves: no Camera on the player.
        cam = Game.CreateEntity()
        cam:AddComponent(Component.Camera)
        cam.transform.position = entity.transform.position + Vector3(0, 41, 0)
        entity.playerController.cameraEntity = cam
        entity:RemoveComponent(Component.Camera)
        cam.camera.isActive = true
        phase, time = 4, 0
    elseif phase < 7 then
        if phase == 4 and time <= 0.5 then return end
        if phase == 4 then check("the player has no Camera", entity.camera == nil) end
        Steps(4, "camera entity")
    elseif phase == 7 then
        Debug.LogWarning("VFTEST done " .. passed .. "/" .. total)
        req.name = "BOT:|DONE"
        phase = 8
    end
end
