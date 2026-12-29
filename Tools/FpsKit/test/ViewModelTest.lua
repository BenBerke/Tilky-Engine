-- Test only, never shipped: view models (Model.drawAsViewModel, Camera.viewModelFov and viewModelDrawOrder,
-- Camera:ViewModelToWorld) from Lua, on the gun of the "View Model Test" level.
-- Run: vmlevel <project.tilky> Scripts/Test/ViewModelTest, then playtest <project.tilky> "View Model Test" <outDir> 600
-- Prints "VMTEST <check> PASS|FAIL ..." lines; the last one is "VMTEST done <passed>/<total>".

local time, done, passed, total = 0, false, 0, 0

local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    Debug.LogWarning("VMTEST " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

local function Near(a, b, reach) return mathT.Abs(a - b) < reach end

function Update()
    time = time + GameTime.deltaTime
    if done or time < 0.5 then return end
    done = true

    local camera = entity:GetParent().camera
    local muzzle = entity:GetChildren()[1].transform.position

    check("saved and loaded", entity.model.drawAsViewModel and camera.viewModelFov == 55 and camera.viewModelDrawOrder == 1, camera.viewModelFov)

    -- On screen a view model point is further from the middle by the two lenses' ratio.
    local plain = camera:WorldToScreen(muzzle)
    local moved = camera:WorldToScreen(camera:ViewModelToWorld(muzzle))
    local ratio = mathT.Tan(mathT.DegToRad(camera.fov / 2)) / mathT.Tan(mathT.DegToRad(55 / 2))
    check("the lenses' ratio, x", Near(moved.x - 0.5, (plain.x - 0.5) * ratio, 0.002), moved.x)
    check("the lenses' ratio, y", Near(moved.y - 0.5, (plain.y - 0.5) * ratio, 0.002), moved.y)

    camera.viewModelFov = camera.fov
    check("the same lens moves nothing", mathT.Vector3Distance(camera:ViewModelToWorld(muzzle), muzzle) < 0.01)
    camera.viewModelFov = 55

    camera.viewModelDrawOrder = -3
    check("draw order", camera.viewModelDrawOrder == -3)
    camera.viewModelDrawOrder = 1

    entity.model.drawAsViewModel = false
    check("off", entity.model.drawAsViewModel == false)
    entity.model.drawAsViewModel = true

    Debug.LogWarning("VMTEST done " .. passed .. "/" .. total)
end
