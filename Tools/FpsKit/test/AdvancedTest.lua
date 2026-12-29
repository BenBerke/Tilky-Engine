-- Test only, never shipped: plays the Advanced Levels (gen/AdvancedLevels.cpp) from start to exit.
-- The bot walks, jumps and presses keys: it's never moved, so a gap that can't be crossed or a
-- door that stays shut fails. It can't die, and whatever wakes up near it does.
-- Run: PT_PLAYER_PREFAB="Extras/Prefabs/Player/Modern Player.prefab"
--      playtest <project.tilky> "Advanced 1 - The Last Camp" <outDir> 9000 --lua AdvancedTest
-- Prints "EXTRAS <check> PASS|FAIL ..." lines; the last one is "EXTRAS done <passed>/<total>".

local req, player
local passed, total = 0, 0
local thread, wake, clock = nil, 0, 0
local var = Game.GetVariable
local jumpAt = nil     -- called while walking

local function check(name, ok, detail)
    total += 1
    if ok then passed += 1 end
    Debug.LogWarning("EXTRAS " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail == nil and "" or detail))
end
local function wait(seconds)
    wake = clock + seconds
    coroutine.yield()
end
local function keys(list, commands) req.name = "BOT:" .. (list or "") .. "|" .. (commands or "") end
local function press(key)
    keys(key)
    wait(0.12)
    keys("")
    wait(0.12)
end
local function shot(name)
    keys("", "SHOT=" .. name)
    wait(0.15)
    keys("")
end
local function at() return player.transform.position end
local function near(name, x, z)
    local best, distance = nil, 1e9
    for _, e in ipairs(Game.GetEntities()) do
        if e.name == name then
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
local function fly(name, seconds)
    local line = ""
    for _ = 1, seconds / 0.1 do
        local p, v = at(), player.rigidbody.velocity
        line ..= string.format("(%d %d %d v %d %d %d) ", p.x, p.y, p.z, v.x, v.y, v.z)
        wait(0.1)
    end
    Debug.LogWarning("EXTRAS path " .. name .. " " .. line)
end
local function paused() return GameTime.timeScale == 0 and var("MenuState") == 3 end
local function look(x, z, pitch)
    local p = at()
    player.camera.yaw = math.deg(math.atan2(x - p.x, z - p.z))
    player.camera.pitch = pitch or 0
end
local function kill(range)
    for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
        local p, q = e.transform.position, at()
        if e.monsterAI.state ~= MonsterAIState.Dead and (p.x - q.x) ^ 2 + (p.z - q.z) ^ 2 < range * range then
            Global.ApplyDamage(e, 5000, player)
        end
    end
end
-- Walks there in a straight line and stops there. `extra` may add keys: it gets the position.
local function go(x, z, close, extra)
    local best, stuck, line, ticks = 1e9, 0, "", 0
    close = close or 24
    while true do
        local p, v = at(), player.rigidbody.velocity
        local dx, dz = x - p.x, z - p.z
        local d = math.sqrt(dx * dx + dz * dz)
        local speed = math.sqrt(v.x * v.x + v.z * v.z)
        if d < close and speed < 50 and player.rigidbody.isGrounded then break end
        if d < best - 2 then best, stuck = d, 0 else stuck += 1 end
        if stuck > 110 then
            keys("")
            if extra ~= nil then Debug.LogWarning("EXTRAS path " .. line) end
            check("walks to " .. x .. ", " .. z, false, p)
            shot("stuck")
            -- On from where it should be, to see the rest too.
            player.transform.position = Vector3(x, Game.GetSectorAt(Vector3(x, 0, z)):GetFloor(1).floorHeight + 1, z)
            wait(0.3)
            return false
        end
        look(x, z)
        kill(380)
        ticks += 1
        if extra ~= nil and ticks % 3 == 0 then line ..= string.format("(%d %d %d v %d %d %d) ", p.x, p.y, p.z, v.x, v.y, v.z) end
        -- Friction takes about speed / 3.4 units to stop it.
        local towards = (v.x * dx + v.z * dz) / math.max(d, 1)
        local more = extra and extra(p) or ""
        if more == "stop" then break end
        local walk = d > close and (towards < 40 or d > towards / 3.4 or not player.rigidbody.isGrounded and v.y > -60)
        keys((walk and "W" or "") .. more)
        wait(0.03)
    end
    if extra ~= nil then Debug.LogWarning("EXTRAS path " .. line) end
    keys("")
    wait(0.1)
    return true
end
local function readOn(times)
    for _ = 1, times or 30 do
        if not paused() then break end
        press("E")
    end
    wait(0.3)
end
local function use(name, x, z, pitch)
    look(x, z, pitch)
    wait(0.1)
    press("E")
    for _ = 1, 4 do -- the companion may be in the way
        if paused() then break end
        wait(0.6)
        press("E")
    end
    check("use " .. name, paused())
end
local function doorHeight(x, z)
    local f = Game.GetSectorAt(Vector3(x, 0, z)):GetFloor(1)
    return f.ceilingHeight - f.floorHeight
end
local function code(digits)
    for i = 1, #digits do press(string.sub(digits, i, i)) end
    press("Enter")
    wait(1.5)
end
local function finish()
    Debug.LogWarning("EXTRAS done " .. passed .. "/" .. total)
    keys("", "DONE")
    wait(100)
end
-- The exit switch, the tally and the next level.
local function leave(x, z, nextLevel)
    shot("exit")
    look(x, z)
    wait(0.1)
    Global.AdvancedPassed, Global.AdvancedTotal, Global.AdvancedNext = passed, total, nextLevel
    press("E")
    wait(1)
    for _ = 1, 60 do
        Game.Signal("Menu Pick Next Level")
        wait(0.3)
    end
    check("leaves the level", false, Global.ExitLevel)
    finish()
end

local function One()
    wait(0.8)
    check("objective", text("Objective Line") == "- Talk to the sergeant", text("Objective Line"))
    check("mine shut", doorHeight(392, 336) < 1)
    shot("camp")
    go(-240, 160)
    use("Boris", -296, 160)
    readOn()
    wait(0.5)
    check("shotgun", var("HasShotgun") == 1, var("HasShotgun"))
    go(0, 200)
    go(0, 236)
    use("sergeant", 0, 288)
    wait(0.3)
    shot("sergeant")
    readOn()
    wait(1.5)
    check("mine opens", doorHeight(392, 336) > 80, doorHeight(392, 336))
    go(-120, 300)
    go(-120, 512)
    go(-256, 470)
    go(-256, 556, 20)
    use("camp terminal", -256, 592)
    wait(1.5)
    shot("terminal")
    press("Esc")
    readOn()
    check("coins", var("Money") >= 20, var("Money"))
    go(-256, 512)
    go(-100, 512)
    go(100, 336)
    go(480, 336)
    shot("mine")
    go(832, 336)
    go(832, 640)
    go(832, 740)
    shot("mine_hall")
    go(850, 960, 16)
    check("hideout shut", doorHeight(888, 576) < 1)
    use("code", 848, 1008, -15)
    readOn()
    wait(1.2)
    check("hideout opens", doorHeight(888, 576) > 80, doorHeight(888, 576))
    go(832, 740)
    go(832, 640)
    shot("hideout")
    go(832, 336)
    go(420, 336)
    go(112, 400)
    go(112, 596, 16)
    shot("gate")
    use("keypad", 112, 640)
    code("7302")
    check("gate opens", doorHeight(0, 648) > 100, doorHeight(0, 648))
    go(0, 600)
    go(0, 760)
    check("checkpoint", Game.HasSaveGame("autosave") and string.find(Game.GetSaveGame("autosave").title, "Last Camp") ~= nil)
    shot("pass")
    go(0, 1190)
    wait(0.8)
    go(0, 1470, 20)
    check("last objective", text("Objective Line") == "- Press the exit switch", text("Objective Line"))
    leave(0, 1504, "Advanced 2 - The Sludge Works")
end

local function Two()
    wait(0.8)
    shot("works")
    go(96, 176, 16)
    use("terminal", 128, 176)
    readOn()
    go(0, 170)
    local jumped = false
    go(0, 540, 40, function(p)
        if p.z > 238 and not jumped then jumped = true; return ",Space" end
        return ""
    end)
    check("one jump reaches island 1", at().y > -1 and at().z > 410, at())

    -- What if you fall? The steps have to lead back up.
    local before = var("Health")
    go(200, 640)
    wait(0.8)
    check("sludge below", at().y < -90, at())
    local health = var("Health")
    wait(1.3)
    check("sludge hurts", var("Health") < health, health .. " -> " .. var("Health"))
    shot("sludge")
    go(210, 370)
    go(-210, 370)
    go(-210, 290, 14)
    go(-100, 290, 14)
    go(-100, 200, 20)
    check("steps lead back", at().y > -1, at())
    go(0, 160)
    jumped = false
    go(0, 540, 40, function(p)
        if p.z > 238 and not jumped then jumped = true; return ",Space" end
        return ""
    end)
    go(0, 436, 12)
    -- Two jumps: the second at the top of the first.
    local state, since = 0, 0
    go(0, 1100, 30, function(p)
        since += 1
        if state == 0 and p.z > 625 then state, since = 1, 0; return ",Space" end
        if state == 1 and since > 6 then state = 2; return ",Space" end
        return ""
    end)
    check("double jump reaches island 2", at().y > -1 and at().z > 985, at())

    -- The same gap with one jump and a dash: from the other side, on the way back.
    go(0, 1374, 14)
    state, since = 0, 0
    local dashed = false
    go(0, 560, 40, function(p)
        since += 1
        dashed = dashed or p.z < 672 and p.z > 416 and player.rigidbody.isGrounded and p.y > -1
        if state == 0 and p.z < 1034 then state, since = 1, 0; return ",Space" end
        if state == 1 and since > 4 then state = 2; return ",Q" end
        if dashed then return "stop" end
        return ""
    end)
    check("jump and dash cross it too", dashed, at())
    player.rigidbody.velocity = Vector3(0, 0, 0)
    go(0, 436, 12)
    state, since = 0, 0
    go(0, 1100, 30, function(p)
        since += 1
        if state == 0 and p.z > 625 then state, since = 1, 0; return ",Space" end
        if state == 1 and since > 6 then state = 2; return ",Space" end
        return ""
    end)
    go(0, 1374, 14)
    local platform = near("Moving Platform")
    shot("platform")
    for _ = 1, 400 do
        if platform.transform.position.z < 1508 then break end
        wait(0.03)
    end
    go(0, 1504, 20)
    check("on the platform", at().y > -3, at())
    for _ = 1, 400 do
        if platform.transform.position.z > 1796 then break end
        wait(0.03)
    end
    go(0, 2004, 20)
    check("crosses the sludge", at().y > -1 and at().z > 1904, at())
    shot("landing")
    wait(3.5)
    check("climb objective", text("Objective Line") == "- Climb the shaft", text("Objective Line"))
    go(-192, 2044, 16)
    keys("W")
    look(-192, 2204)
    wait(0.6)
    check("vent needs a crouch", at().z < 2104, at())
    go(-192, 2274, 20, function(p) return p.z < 2254 and ",C" or "" end)
    check("crouches through", at().z > 2244, at())
    shot("shaft")
    -- The stash.
    go(-330, 2376, 16)
    go(-524, 2376, 16, function() return ",C" end)
    check("stash", at().x < -440 and var("Armor") >= 100, var("Armor"))
    go(-330, 2376, 16, function() return ",C" end)
    wait(0.4)
    go(-192, 2284, 16)
    look(-192, 2804)
    keys("W")
    fly("pad1", 0.5)
    keys("")
    fly("pad1", 1.6)
    check("first pad reaches the low ledge", at().y > 185, at())
    shot("ledge")
    go(-320, 2752, 20)
    look(300, 2752)
    keys("W")
    fly("pad2", 0.8)
    keys("")
    fly("pad2", 1.6)
    check("second pad reaches the high ledge", at().y > 380, at())
    go(300, 2564, 20)
    wait(3.5)
    check("last objective", text("Objective Line") == "- Break the window and leave", text("Objective Line"))
    go(330, 2552, 16)
    look(500, 2552)
    shot("window")
    for _ = 1, 6 do
        if near("Glass Pane") == nil then break end
        keys("LCtrl")
        wait(0.3)
        keys("")
        wait(0.6)
    end
    check("window breaks", near("Glass Pane") == nil)
    go(560, 2552)
    shot("office")
    go(686, 2552, 20)
    leave(720, 2552, "Advanced 3 - Blackout")
end

local function Three()
    wait(0.8)
    shot("airlock")
    check("lift shut", doorHeight(168, 128) < 1)
    go(-124, 176, 16)
    use("terminal", -160, 176)
    readOn()
    go(0, 200)
    go(0, 330)
    shot("dark_off")
    press("T")
    wait(0.2)
    shot("dark_on")
    check("flashlight", near("Flashlight") ~= nil and near("Flashlight").light.isActive)
    go(0, 528)
    go(-290, 528)
    wait(0.4)
    go(-588, 528, 20)
    look(-624, 528)
    wait(0.1)
    press("E")
    wait(0.5)
    check("monitor", text("Camera Name") ~= nil or not player.camera.isActive)
    shot("camera_archive")
    press("D")
    wait(0.3)
    shot("camera_generator")
    press("D")
    wait(0.3)
    shot("camera_hub")
    press("E")
    wait(0.4)
    check("leaves the monitor", player.camera.isActive)
    go(-290, 528)
    go(0, 528)
    go(0, 400)
    go(290, 528)
    wait(0.4)
    go(430, 528)
    go(430, 620)
    go(560, 620)
    go(560, 420)
    go(690, 420)
    go(690, 528, 12)
    shot("archive")
    use("code", 728, 528, -15)
    readOn()
    go(690, 420)
    go(560, 420)
    go(560, 620)
    go(430, 620)
    go(430, 528)
    go(290, 528)
    go(96, 700)
    go(96, 740, 16)
    check("generator shut", doorHeight(0, 792) < 1)
    use("keypad", 96, 784)
    code("3190")
    check("generator opens", doorHeight(0, 792) > 100, doorHeight(0, 792))
    go(0, 740)
    go(0, 960)
    shot("generator")
    go(0, 1084, 16)
    use("generator", 0, 1120)
    readOn()
    wait(1.6)
    check("lights on", Game.GetSectorAt(Vector3(0, 0, 330)).light.x > 150, Game.GetSectorAt(Vector3(0, 0, 330)).light)
    check("hidden panels open", doorHeight(-328, 720) > 80 and doorHeight(328, 756) > 80, doorHeight(-328, 720) .. ", " .. doorHeight(328, 756))
    check("lift opens", doorHeight(168, 128) > 80, doorHeight(168, 128))
    go(0, 960)
    go(0, 700)
    shot("hub_lit")
    check("companion alive", near("Companion") ~= nil and near("Companion").monsterAI.state ~= MonsterAIState.Dead)
    go(0, 310)
    wait(0.4)
    go(0, 128)
    go(366, 128, 20)
    check("last objective", text("Objective Line") == "- Get back to the lift", text("Objective Line"))
    leave(400, 128, "Advanced 4 - Proving Ground")
end

local function fight(waves, boss)
    local last = ""
    for _ = 1, 400 do
        wait(0.25)
        local label = text("Arena Text")
        if label ~= nil and label ~= last then
            last = label
            Debug.LogWarning("EXTRAS says " .. label)
        end
        if label == "Arena clear!" then break end
        local list = Game.FindEntitiesWithTag("Enemy")
        local alive = 0
        for _, e in ipairs(list) do if e.monsterAI.state ~= MonsterAIState.Dead then alive += 1 end end
        if alive > 0 then
            wait(1.6)
            -- Where they are has to be inside, and awake.
            for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
                if e.monsterAI.state ~= MonsterAIState.Dead and Game.GetSectorAt(e.transform.position) == nil then
                    check("monster inside", false, e.name)
                end
            end
            if boss and near("Boss Name") ~= nil then
                boss = false
                check("boss bar", text("Boss Name") == "Pain Lord", text("Boss Name"))
                shot("boss")
            end
            kill(5000)
        end
    end
    check("all waves", last == "Arena clear!", last)
end

local function Four()
    wait(0.8)
    shot("lobby")
    go(0, 192)
    go(-200, 192)
    go(-460, 192)
    wait(0.8)
    check("pit locks", doorHeight(-264, 192) < 1, doorHeight(-264, 192))
    shot("pit")
    fight(3)
    wait(1.5)
    check("pit opens", doorHeight(-264, 192) > 80)
    check("reward and gate open", doorHeight(264, 192) > 80 and doorHeight(0, 392) > 80)
    go(-200, 192)
    go(200, 192)
    go(320, 128)
    go(440, 128)
    go(440, 184)
    go(330, 184)
    go(330, 240)
    go(440, 240)
    check("prize money", var("Money") >= 100, var("Money"))
    shot("reward")
    go(320, 192)
    go(200, 192)
    go(170, 280, 16)
    use("shop", 200, 320)
    wait(1.2)
    press("E")
    wait(0.8)
    press("S")
    shot("shop")
    press("E")
    readOn()
    check("buys the minigun", var("HasMinigun") == 1, var("Money"))
    go(0, 300)
    go(0, 480)
    wait(1)
    check("ground locks", doorHeight(0, 392) < 1, doorHeight(0, 392))
    shot("ground")
    fight(5, true)
    wait(1)
    check("way out opens", doorHeight(0, 1560) > 80, doorHeight(0, 1560))
    -- A pad, a ledge, the bridge.
    go(-200, 880, 20)
    look(-600, 880)
    keys("W")
    fly("pad4", 0.5)
    keys("")
    fly("pad4", 1.5)
    check("pad reaches the ledge", at().y > 120, at())
    shot("ledge4")
    go(-590, 940)
    go(-530, 1024, 14)
    local bridge = near("Moving Platform")
    for _ = 1, 600 do
        if bridge.transform.position.x < -434 then break end
        wait(0.03)
    end
    go(-440, 1024, 14)
    for _ = 1, 600 do
        if bridge.transform.position.x > 434 or at().y < 100 then break end
        wait(0.03)
    end
    check("bridge carries", at().y > 120 and at().x > 380, at())
    shot("bridge")
    go(420, 1180)
    go(140, 1400)
    go(0, 1500)
    go(0, 1726, 20)
    look(0, 1760)
    wait(0.1)
    shot("end")
    press("E")
    wait(1.5)
    shot("victory")
    check("victory", UI.IsLayoutVisible("Victory"))
    check("no objective over it", near("Objective Line") == nil or near("Objective Line").uiText.color.w == 0)
    finish()
end

function Start()
    player = entity
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    req.name = "BOT:|"
    local level = Game.levelName
    if Global.AdvancedNext ~= nil then
        passed, total = Global.AdvancedPassed, Global.AdvancedTotal
        local wanted = Global.AdvancedNext
        thread = coroutine.create(function()
            wait(0.8)
            check("the next level is " .. wanted, level == wanted, level)
            check("weapons come along", var("HasPistol") == 1, var("Health"))
            finish()
        end)
        return
    end
    thread = coroutine.create(string.find(level, "1") and One or string.find(level, "2") and Two or string.find(level, "3") and Three or Four)
end

local real = 0
function Update()
    clock += GameTime.unscaledDeltaTime
    real += 1
    if var("Health") > 0 and not (string.find(Game.levelName, "2") and clock > 5 and at().y < -80) then Game.SetVariable("Health", 200) end
    if clock < wake or thread == nil or coroutine.status(thread) == "dead" then return end
    local ok, message = coroutine.resume(thread)
    if not ok then
        check("test script", false, message)
        thread = nil
        req.name = "BOT:|DONE"
    end
end
