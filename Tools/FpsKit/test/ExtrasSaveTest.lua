-- Test only, never shipped: saving and loading with the kit's Extras on the screen.
-- Run: PT_PLAYER_PREFAB="Extras/Prefabs/Player/Modern Player.prefab" playtest <project.tilky> "Extras Gallery" <outDir> 2500 --lua ExtrasSaveTest
-- Prints "EXTRAS <check> PASS|FAIL ..." lines; the last one is "EXTRAS done <passed>/<total>".

local step, left, passed, total = 0, 1, 0, 0

local function check(name, ok, detail)
    total += 1
    if ok then passed += 1 end
    Debug.LogWarning("EXTRAS " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail == nil and "" or detail))
end
local function count(name)
    local n = 0
    for _, e in ipairs(Game.GetEntities()) do if e.name == name then n += 1 end end
    return n
end
local function keys(list, commands) Game.FindEntity(Global.TestBot).name = "BOT:" .. list .. "|" .. (commands or ""); Global.TestBot = "BOT:" .. list .. "|" .. (commands or "") end

function Start()
    local req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    req.name = "BOT:|"
    Global.TestBot = req.name
end

function Update()
    left -= GameTime.unscaledDeltaTime
    if left > 0 then return end
    step += 1
    left = 0.5
    if step == 1 then
        check("one objective line", count("Objective Line") == 1)
        Game.SetVariable("Magazine", 5)
        entity.transform.position = Vector3(-590, 1, 448)
        entity.camera.yaw = -90
        keys("T")
    elseif step == 2 then
        keys("")
        Game.SaveGame("extrastest", "Test")
    elseif step == 3 then
        for _, e in ipairs(Game.GetEntities()) do if e.name == "Crate" then e:Destroy() end end
        Game.SetVariable("Magazine", 1)
        Global.TestLoaded = nil
        Game.LoadGame("extrastest")
        left = 5
    end
    -- From here on it's the loaded game: `step` came back as 2.
end

function OnLoadGame()
    step, left = 100, 0.5
    passed, total = 1, 1
end

local update = Update
function Update()
    if step < 100 then return update() end
    left -= GameTime.unscaledDeltaTime
    if left > 0 then return end
    step += 1
    left = 0.4
    if step == 101 then
        check("loads", count("Crate") == 3 and Game.GetVariable("Magazine") == 5, count("Crate"))
        check("objective line comes back once", count("Objective Line") == 1, count("Objective Line"))
        local light = Game.FindEntity("Flashlight")
        check("flashlight still on", light ~= nil and light.light.isActive)
        keys("E")
    elseif step == 102 then
        keys("")
        check("can talk", GameTime.timeScale == 0 and count("Talk Box") == 1)
        keys("", "SHOT=loaded")
    elseif step >= 103 and step < 118 then
        keys(step % 2 == 1 and "E" or "")
        left = 0.12
    elseif step == 118 then
        keys("")
    elseif step == 119 then
        if GameTime.timeScale == 0 then step = 102; return end
        check("talk ends", count("Talk Box") == 0)
        keys("LCtrl")
        left = 0.6
    elseif step == 120 then
        keys("")
        check("can shoot", Game.GetVariable("Magazine") < 5 or Game.GetVariable("Bullets") < 50, Game.GetVariable("Magazine"))
        Game.DeleteSaveGame("extrastest")
        Debug.LogWarning("EXTRAS done " .. passed .. "/" .. total)
        keys("", "DONE")
        left = 100
    end
end
