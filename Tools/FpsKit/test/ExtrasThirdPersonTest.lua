-- Test only, never shipped: the Extras that Use works on, in 3rd person.
-- Run: PT_PLAYER_PREFAB="Prefabs/Player/Third Person Player.prefab"
--      PT_PLACE="Extras/Prefabs/People/Talking Marine.prefab@0,56;Extras/Prefabs/World/Security Camera.prefab@200,200;Extras/Prefabs/World/Jump Pad.prefab@-200,0"
--      playtest <project.tilky> "Third Person Blank Base Level" <outDir> 2500 --lua ExtrasThirdPersonTest
-- Prints "EXTRAS <check> PASS|FAIL ..." lines; the last one is "EXTRAS done <passed>/<total>".

local req
local step, left, passed, total, top = 0, 1, 0, 0, 0

local function check(name, ok, detail)
    total += 1
    if ok then passed += 1 end
    Debug.LogWarning("EXTRAS " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail == nil and "" or detail))
end
local function keys(list, commands) req.name = "BOT:" .. list .. "|" .. (commands or "") end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    req.name = "BOT:|"
end

function Update()
    left -= GameTime.unscaledDeltaTime
    top = math.max(top, entity.transform.position.y)
    if left > 0 then return end
    step += 1
    left = 0.2
    if step == 1 then keys("E")
    elseif step == 2 then
        keys("")
        check("talks", GameTime.timeScale == 0 and Game.FindEntity("Talk Box") ~= nil)
        left = 1.5
    elseif step == 3 then keys("", "SHOT=tp_talk")
    elseif step >= 4 and step < 30 then
        left = 0.12
        keys(step % 2 == 0 and GameTime.timeScale == 0 and "E" or "")
    elseif step == 30 then
        keys("")
        check("talk ends", GameTime.timeScale == 1)
        -- The monitor's script on its own: it needs no wall for this.
        Global.TestMonitor = entity:AddComponent("SecurityMonitor")
        left = 0.3
    elseif step == 31 then
        entity:GetScript("SecurityMonitor"):Watch()
        left = 0.4
    elseif step == 32 then
        check("camera view", not entity.camera.isActive and not UI.IsLayoutVisible("Third Person HUD"))
        keys("", "SHOT=tp_camera")
    elseif step == 33 then keys("E")
    elseif step == 34 then
        keys("")
        check("back again", entity.camera.isActive and entity.playerController.isActive and UI.IsLayoutVisible("Third Person HUD"))
        entity.transform.position = Vector3(-200, 4, entity.transform.position.z)
        top = 0
        left = 1
    elseif step == 35 then
        check("jump pad", top > 150, top)
        Debug.LogWarning("EXTRAS done " .. passed .. "/" .. total)
        keys("", "DONE")
        left = 100
    end
end
