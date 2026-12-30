-- Test only, never shipped: the kit's Extras. What it checks depends on the level.
-- Run: PT_PLAYER_PREFAB=<the level's player> playtest <project.tilky> "<level>" <outDir> 6000 --lua ExtrasTest
--   Story Base Level    Prefabs/Player/Player.prefab
--   Arena Base Level    Extras/Prefabs/Player/Modern Player.prefab
--   Extras Gallery      Extras/Prefabs/Player/Modern Player.prefab
-- Prints "EXTRAS <check> PASS|FAIL ..." lines; the last one is "EXTRAS done <passed>/<total>".

local req
local passed, total = 0, 0
local thread, wake, clock = nil, 0, 0
local player

local function check(name, ok, detail)
    total += 1
    if ok then passed += 1 end
    Debug.LogWarning("EXTRAS " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail == nil and "" or detail))
end

-- Real seconds, so it goes on while a talk has stopped the game.
local function wait(seconds)
    wake = clock + seconds
    coroutine.yield()
end
local function keys(list, commands) req.name = "BOT:" .. (list or "") .. "|" .. (commands or "") end
local function press(key, commands)
    keys(key, commands)
    wait(0.12)
    keys("")
    wait(0.12)
end
local function shot(name)
    keys("", "SHOT=" .. name)
    wait(0.15)
end
local function stand(x, z, yaw, pitch, y)
    player.transform.position = Vector3(x, y or (Game.GetSectorAt(Vector3(x, 0, z)).floorHeight + 1), z)
    player.rigidbody.velocity = Vector3(0, 0, 0)
    player.camera.yaw = yaw
    player.camera.pitch = pitch or 0
    wait(0.3)
end
local function near(name, x, z)
    local best, distance = nil, 1e9
    for _, e in ipairs(Game.GetEntities()) do
        if e.name == name and (not x or e.transform ~= nil) then
            local p = x and e.transform.position
            local d = p and (p.x - x) ^ 2 + (p.z - z) ^ 2 or 0
            if d < distance then best, distance = e, d end
        end
    end
    return best
end
local function text(name)
    local e = near(name)
    return e ~= nil and e.uiText.text or nil
end
local function paused() return GameTime.timeScale == 0 and Game.GetVariable("MenuState") == 3 end
local var = Game.GetVariable
-- Reads on until the talk is over.
local function readOn(times)
    for _ = 1, times or 20 do
        if not paused() then return end
        press("E")
    end
end
local function finish()
    Debug.LogWarning("EXTRAS done " .. passed .. "/" .. total)
    keys("", "DONE")
    wait(100)
end

local function Story()
    wait(0.6)
    check("first objective", text("Objective Line") == "- Talk to the marine", text("Objective Line"))
    stand(96, 200, 0)
    press("E")
    check("talk opens", paused() and text("Speaker") == "Marine")
    wait(0.4)
    check("typing", #text("Talk Text") > 0 and #text("Talk Text") < 60, text("Talk Text"))
    shot("talk")
    press("Esc")
    check("Escape doesn't open the pause menu", var("MenuState") == 3)
    readOn()
    check("talk closes", GameTime.timeScale == 1 and var("MenuState") == 0 and near("Talk Box") == nil)
    wait(0.5)
    check("doesn't open again by itself", not paused())
    check("first objective done", text("Objective Line") == "Done: Talk to the marine", text("Objective Line"))
    press("E")
    wait(3)
    check("second talk differs", string.find(text("Talk Text") or "", "The code is on", 1, true) == 1, text("Talk Text"))
    readOn()
    wait(3.2)
    check("second objective", text("Objective Line") == "- Find the vault code", text("Objective Line"))
    stand(-176, 312, 0, -15)
    press("E")
    check("note opens", text("Speaker") == "Note")
    readOn()
    wait(3.5)
    check("third objective", text("Objective Line") == "- Open the vault", text("Objective Line"))

    local door = Game.GetSectorAt(Vector3(0, 0, 520)):GetFloor(1)
    check("vault shut", door.ceilingHeight - door.floorHeight < 1)
    stand(96, 470, 0)
    shot("keypad_wall")
    press("E")
    check("keypad opens", paused() and near("Keypad Display") ~= nil)
    for _, key in ipairs({ "1", "2", "3", "4", "Enter" }) do press(key) end
    check("wrong code", text("Keypad Title") == "Wrong code", text("Keypad Title"))
    for _, key in ipairs({ "4", "8", "2" }) do press(key) end
    check("typed", text("Keypad Display") == "482_", text("Keypad Display"))
    shot("keypad")
    press("7")
    press("Enter")
    wait(1.5)
    check("vault opens", door.ceilingHeight > 100 and not paused(), door.ceilingHeight)
    wait(3)
    check("last objective", text("Objective Line") == "- Press the exit switch", text("Objective Line"))
    shot("vault")

    local before = Game.HasSaveGame("autosave") and Game.GetSaveGame("autosave").title or ""
    stand(160, 560, 0)
    wait(0.5)
    local save = Game.GetSaveGame("autosave")
    check("checkpoint saves", save ~= nil and string.find(save.title, "Checkpoint", 1, true) == 1, before .. " -> " .. (save and save.title or "none"))
    finish()
end

local function Arena()
    wait(0.6)
    shot("arena_start")
    check("boss bar quiet", near("Boss Name") == nil)
    local arena = near("Arena")
    local door = Game.GetSectorAt(Vector3(0, 0, 264)):GetFloor(1)
    local open = door.ceilingHeight
    stand(0, 700, 0)
    wait(1)
    check("doors shut", door.ceilingHeight - door.floorHeight < 1, door.ceilingHeight)
    check("wave text", text("Arena Text") == "Wave 1 of 3", text("Arena Text"))
    Game.SetVariable("Health", 200)
    local counts = {}
    for wave = 1, 3 do
        for _ = 1, 40 do
            wait(0.25)
            Game.SetVariable("Health", 200)
            local count = #Game.FindEntitiesWithTag("Enemy")
            counts[wave] = math.max(counts[wave] or 0, count)
            if wave == 3 and near("Boss Name") ~= nil and count > 0 then break end
            if wave == 1 and count == 3 or wave == 2 and count >= 4 + 3 then break end
        end
        wait(1)
        shot("wave" .. wave)
        local awake = 0
        for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
            if e.monsterAI.state == MonsterAIState.Chasing or e.monsterAI.state == MonsterAIState.Attacking then awake += 1 end
        end
        check("wave " .. wave .. " attacks", awake >= 1, awake .. " awake, " .. counts[wave] .. " seen")
        if wave == 3 then
            check("boss bar", text("Boss Name") == "Pain Bringer", text("Boss Name"))
            local fill = near("Boss Health")
            local full = fill.uiTransform.anchorMax.x
            for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
                if e.name == "Pain Bringer" then Global.ApplyDamage(e, e.monsterAI.health / 2, player) end
            end
            wait(0.3)
            check("boss bar falls", fill.isValid and fill.uiTransform.anchorMax.x < full - 0.1, fill.isValid and fill.uiTransform.anchorMax.x)
        end
        check("still locked", door.ceilingHeight - door.floorHeight < 1)
        for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
            if e.monsterAI.state ~= MonsterAIState.Dead then Global.ApplyDamage(e, 5000, player) end
        end
    end
    wait(1.5)
    check("arena clear", text("Arena Text") == "Arena clear!", text("Arena Text"))
    check("doors open", math.abs(door.ceilingHeight - open) < 1, door.ceilingHeight)
    wait(2.5)
    check("texts go away", near("Arena Text") == nil and near("Boss Name") == nil)
    finish()
end

local function Gallery()
    wait(0.8)
    shot("gallery")

    -- The Modern Player.
    local floor = player.transform.position.y
    local top = 0
    keys("Space")
    for _ = 1, 12 do wait(0.05); top = math.max(top, player.transform.position.y - floor) end
    keys("")
    wait(0.8)
    local single = top
    top = 0
    keys("Space")
    for _ = 1, 5 do wait(0.05); top = math.max(top, player.transform.position.y - floor) end
    keys("")
    wait(0.05)
    keys("Space")
    for _ = 1, 14 do wait(0.05); top = math.max(top, player.transform.position.y - floor) end
    keys("")
    check("double jump", top > single * 1.5, single .. " -> " .. top)
    wait(0.8)
    local eye = player.camera:GetEyePosition().y
    keys("C")
    wait(0.4)
    check("crouch", player.camera:GetEyePosition().y < eye - 15, player.camera:GetEyePosition().y - eye)
    keys("")
    wait(0.4)
    stand(0, 300, 0)
    local from = player.transform.position
    keys("Q")
    wait(0.1)
    keys("")
    wait(0.8)
    local way = player.transform.position - from
    check("dash forward", way.z > 100 and math.abs(way.x) < 5, way)
    wait(0.5)
    from = player.transform.position
    keys("Q,D")
    wait(0.08)
    keys("")
    wait(0.8)
    way = player.transform.position - from
    check("dash right", way.x < -80 and math.abs(way.z) < 40, way) -- facing +z, right is -x

    -- Weapons.
    stand(0, 300, 0)
    press("2", "SHOT=bar")
    wait(1.2)
    local start = Global.WeaponIconPicture
    if not string.find(start, "Service") then press("2"); wait(1.2) end
    check("service pistol up", string.find(Global.WeaponIconPicture, "Service") ~= nil, Global.WeaponIconPicture)
    check("ammo number is the magazine", var("CurrentAmmo") == 12, var("CurrentAmmo"))
    local bullets = var("Bullets")
    keys("Fire")
    wait(1.4)
    keys("")
    wait(0.5)
    local fired = 12 - var("CurrentAmmo")
    check("shoots from the magazine", fired >= 2 and var("Bullets") == bullets - fired and var("SpareAmmo") == bullets - 12, fired)
    keys("R")
    wait(0.1)
    keys("")
    wait(0.8)
    check("reloading takes time", var("CurrentAmmo") == 12 - fired)
    wait(1.4)
    check("reloads", var("CurrentAmmo") == 12 and var("Bullets") == bullets - fired, var("CurrentAmmo") .. " " .. var("Bullets"))
    Game.SetVariable("Bullets", 50)
    keys("Fire")
    for _ = 1, 200 do wait(0.05); if var("Bullets") <= 38 then break end end
    keys("")
    wait(2.4)
    check("empty reloads by itself", var("CurrentAmmo") == 12 and string.find(Global.WeaponIconPicture, "Service") ~= nil, var("CurrentAmmo"))

    -- Flashlight.
    stand(-840, 176, -90)
    shot("dark")
    press("T")
    shot("flashlight")
    local light = near("Flashlight")
    check("flashlight", light ~= nil and light.light.isActive)
    press("T")
    check("flashlight off", not light.light.isActive)

    -- People.
    stand(-590, 448, -90)
    press("E")
    wait(0.2)
    readOn(3)
    wait(0.5)
    shot("answers")
    check("answers", near("Answer 3") ~= nil and text("Answer 1") == "> What happened here?", text("Answer 1"))
    press("Down")
    check("pick moves", text("Answer 2") == "> Anything I should know?", text("Answer 2"))
    press("1")
    wait(0.5)
    check("answer leads on", string.find(text("Talk Text") or "", "The gate", 1, true) == 1, text("Talk Text"))
    readOn()
    check("ends", not paused())

    Game.SetVariable("Money", 0)
    Game.SetVariable("Health", 50)
    stand(-590, 576, -90)
    press("E")
    readOn(2)
    press("1")
    wait(2.5)
    check("too poor", string.find(text("Talk Text") or "", "You can't pay", 1, true) == 1, text("Talk Text"))
    readOn()
    for i = 0, 3 do stand(-560 + 40 * i, 640, 0) end
    check("coins", var("Money") == 40, var("Money"))
    stand(-590, 576, -90)
    press("E")
    readOn(2)
    shot("shop")
    press("1")
    wait(0.2)
    readOn()
    wait(0.5)
    check("buys", var("Money") == 15 and var("Health") == 75, var("Money") .. " " .. var("Health"))
    stand(-590, 704, -90)
    press("E")
    readOn()
    wait(0.5)
    check("gift", var("HasShotgun") == 1)
    press("E")
    wait(1.5)
    check("gift only once", string.find(text("Talk Text") or "", "Make them pay", 1, true) == 1, text("Talk Text"))
    readOn()
    local guard = near("Patrolling Marine")
    local low, high = 1e9, -1e9
    for _ = 1, 60 do
        wait(0.1)
        low = math.min(low, guard.transform.position.x)
        high = math.max(high, guard.transform.position.x)
    end
    check("patrols", high - low > 100, low .. " to " .. high)

    -- World.
    stand(160, 80, 0)
    local crates = 0
    for _, e in ipairs(Game.GetEntities()) do if e.name == "Crate" then crates += 1 end end
    shot("crates")
    press("3")
    wait(1.2)
    keys("Fire")
    wait(0.5)
    keys("", "SHOT=broken")
    wait(1)
    local left = 0
    for _, e in ipairs(Game.GetEntities()) do if e.name == "Crate" then left += 1 end end
    check("crate breaks", crates == 3 and left == 2, left)
    stand(416, 60, 0)
    shot("glass")
    keys("Fire")
    wait(0.5)
    keys("")
    check("glass breaks", near("Glass Pane") == nil)
    stand(576, 160, 90, 0, 8)
    top = 0
    for _ = 1, 30 do wait(0.04); top = math.max(top, player.transform.position.y) end
    check("jump pad", top > 170 and top < 256, top)
    wait(0.6)

    local platform = near("Moving Platform")
    repeat wait(0.02) until (platform.transform.position - Vector3(448, 0, 448)).z < 1
    local p = platform.transform.position
    player.transform.position = p + Vector3(0, 12 + 1, 0)
    player.rigidbody.velocity = Vector3(0, 0, 0)
    wait(0.4)
    shot("platform")
    local furthest, highest, grounded = 0, 0, 0
    for _ = 1, 45 do
        wait(0.1)
        furthest = math.max(furthest, player.transform.position.z - p.z)
        highest = math.max(highest, player.transform.position.y)
        local away = player.transform.position - platform.transform.position
        if math.abs(away.z) < 40 and math.abs(away.y - 12) < 6 then grounded += 1 end
    end
    check("platform carries", furthest > 290 and highest > 90 and grounded > 40, furthest .. " " .. highest .. " " .. grounded)

    -- The monitor.
    stand(716, 512, 90)
    shot("monitor_wall")
    press("E")
    check("camera view", not player.camera.isActive and near("Camera Name") ~= nil and not UI.IsLayoutVisible("HUD"))
    wait(0.3)
    shot("camera1")
    press("D")
    shot("camera2")
    check("other camera", text("Camera Name") == "CAMERA 2", text("Camera Name"))
    local spot = player.transform.position
    keys("W")
    wait(0.5)
    keys("")
    check("stands still meanwhile", (player.transform.position - spot).x < 1)
    press("E")
    wait(0.3)
    check("back again", player.camera.isActive and player.playerController.isActive and near("Camera Name") == nil and UI.IsLayoutVisible("HUD"))
    keys("S")
    wait(0.4)
    keys("")
    check("walks again", (player.transform.position - spot).x < -20, player.transform.position)
    stand(660, 688, 90)
    shot("window")
    keys("W")
    wait(1.2)
    keys("")
    check("window can't be walked into", player.transform.position.x < 780 and player.transform.position.z > 600 and player.transform.position.z < 760, player.transform.position)

    stand(690, 688, 90)
    keys("W,Space")
    wait(0.35)
    keys("W")
    wait(0.05)
    keys("W,Space")
    wait(1.2)
    keys("")
    check("jumping into it leads to the yard", player.transform.position.x < 740 and player.transform.position.z > 1040, player.transform.position)
    stand(660, 688, 90)

    -- The door from the inside.
    local yard = Game.GetSectorAt(Vector3(560, 0, 1032)):GetFloor(1)
    check("automatic door shut", yard.ceilingHeight - yard.floorHeight < 1, yard.ceilingHeight)
    stand(560, 1070, 180)
    wait(0.7)
    check("automatic door opens", yard.ceilingHeight > 100, yard.ceilingHeight)
    keys("W")
    wait(0.7)
    keys("")
    stand(660, 688, 90)
    wait(2.5)
    check("and shuts again", yard.ceilingHeight - yard.floorHeight < 1, yard.ceilingHeight)

    -- The companion.
    local friend = near("Companion")
    local away = (friend.transform.position - player.transform.position)
    check("companion follows", math.sqrt(away.x ^ 2 + away.z ^ 2) < 260, away)
    local enemy = Game.CreateEntity(near("Arena").GetScript(near("Arena"), "Arena").wave2[3], player.transform.position + Vector3(-420, 0, 0))
    wait(0.2)
    enemy.monsterAI:Wake(player)
    local hurt = enemy.monsterAI.health
    for _ = 1, 60 do
        wait(0.15)
        Game.SetVariable("Health", 200)
        if enemy.monsterAI.state == MonsterAIState.Dead then break end
    end
    shot("companion")
    check("companion shoots", enemy.monsterAI.health < hurt, enemy.monsterAI.health)
    check("companion lives", friend.monsterAI.state ~= MonsterAIState.Dead, friend.monsterAI.health)
    Global.ApplyDamage(friend, 5000, enemy)
    wait(1)
    check("companion can die", friend.monsterAI.state == MonsterAIState.Dead and near("Companion") ~= nil)
    finish()
end

function Start()
    player = entity
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    req.name = "BOT:|"
    local level = Game.levelName
    thread = coroutine.create(string.find(level, "Story") and Story or string.find(level, "Arena") and Arena or Gallery)
end

function Update()
    clock += GameTime.unscaledDeltaTime
    if clock < wake or thread == nil or coroutine.status(thread) == "dead" then return end
    local ok, message = coroutine.resume(thread)
    if not ok then
        check("test script", false, message)
        thread = nil
        req.name = "BOT:|DONE"
    end
end
