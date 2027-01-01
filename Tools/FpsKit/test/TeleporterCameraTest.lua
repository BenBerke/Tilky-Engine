-- Test only, never shipped: a Teleporter prefab turns the view the way its destination points.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 2000 --lua TeleporterCameraTest
-- Prints "TCTEST <check> PASS|FAIL ..." lines; the last one is "TCTEST done <passed>/<total>".

local req, pad, destination
local time, phase, passed, total = 0, 0, 0, 0

local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    Debug.LogWarning("TCTEST " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
end

function Update()
    time = time + GameTime.deltaTime
    if phase == 0 and time > 0.5 then
        for _, e in ipairs(Game.GetEntities()) do
            if e:HasScriptNamed("Teleporter") and e:GetScript("Teleporter").destination ~= nil then
                pad, destination = e, e:GetScript("Teleporter").destination
            end
        end
        check("a teleporter to use", pad ~= nil)
        if pad ~= nil then
            local f = destination.transform.forward
            Aim.Camera(entity).yaw = math.deg(math.atan(f.x, f.z)) + 120
            entity.transform.position = pad.transform.position
        end
        phase, time = 1, 0
    elseif phase == 1 and time > 0.5 then
        if pad ~= nil then
            local f, at = destination.transform.forward, Aim.Camera(entity)
            check("moved", mathT.Vector3Distance(entity.transform.position, destination.transform.position) < 40)
            local view = Aim.Direction(at.yaw, 0)
            check("turned", view.x * f.x + view.z * f.z > 0.99, at.yaw)
        end
        Debug.LogWarning("TCTEST done " .. passed .. "/" .. total)
        req.name = "BOT:|DONE"
        phase = 2
    end
end
