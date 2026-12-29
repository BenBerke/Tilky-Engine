-- Test only, never shipped: Doom's skill levels in the kit.
-- Run: playtest <project.tilky> "Main Menu" <outDir> 6000 --menulua SkillTest
-- (on a fresh copy of the template; the harness puts this on the Main Menu and the Player).
--   1. Main menu: New Game -> skill list -> Nightmare asks -> N goes back -> Back ->
--      Select Level -> arrows/keys through the levels -> Level 2 -> skills -> Back ->
--      levels -> Left to Level 1 -> Nightmare -> Y.
--   2. Level 1 on skills 5, 1, 3 and 4: which tagged things stay, kill totals, half
--      damage on 1, double ammo on 1 and 5.
--   3. Prefab Gallery on Nightmare: a dead Zombie comes back where it stood, Demons run
--      at half tics, Imp fireballs fly at 20 a tic, cheats are off (idchoppers).
-- Prints "SKILLTEST <check> PASS|FAIL ..." lines; the last one is "SKILLTEST done N/M".

local req = nil
local queue = {}
local waitLeft = 0
local holding = nil
local holdLeft = 0
local frame = 0

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("SKILLTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    Global.SkillTestResults = Global.SkillTestResults or {}
    table.insert(Global.SkillTestResults, ok and true or false)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function V(name) return Game.GetVariable(name) end

-- The first entity with this name, in the level or a UI layout.
local function E(name)
    local found = Game.FindEntities(name)
    if found ~= nil and #found > 0 then return found[1] end
    for _, tag in ipairs({ "Skill Menu", "Nightmare Question", "Main Items", "Level List", "Level Arrows" }) do
        for _, e in ipairs(Game.FindEntitiesWithTag(tag)) do
            if e.name == name then return e end
        end
    end
    return nil
end

local function Enabled(name)
    local e = E(name)
    return e ~= nil and e.enabled
end

local function Then(fn) table.insert(queue, { run = fn }) end
local function Wait(frames) table.insert(queue, { wait = frames }) end
local function Press(key) table.insert(queue, { press = key }) end
local function Type(text)
    for i = 1, #text do Press(string.upper(text:sub(i, i))) end
end

local function Finish()
    local passed, total = 0, 0
    for _, ok in ipairs(Global.SkillTestResults or {}) do
        total = total + 1
        if ok then passed = passed + 1 end
    end
    log("done", passed .. "/" .. total)
    Global.SkillTest = "done"
    req.name = "BOT:|DONE"
end

local function Count(tag)
    local n = 0
    for _, e in ipairs(Game.FindEntitiesWithTag(tag)) do
        if e.isValid then n = n + 1 end
    end
    return n
end

local function LivingEnemies()
    local n = 0
    for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
        if e.isValid and e.monsterAI ~= nil and e.monsterAI.state ~= MonsterAIState.Dead then n = n + 1 end
    end
    return n
end

-- ── 1. The main menu ──

local function PlanMenu()
    Wait(5)
    Then(function()
        check("menu start", Enabled("New Game") and not Enabled("Skill 3"), tostring(Enabled("New Game")) .. " " .. tostring(Enabled("Skill 3")))
        Game.Signal("Menu Pick New Game")
    end)
    Wait(5)
    Then(function()
        check("new game shows skills", Enabled("Skill 1") and Enabled("Skill 5") and Enabled("Choose Skill Title") and not Enabled("New Game"))
        local cursor = E("Skill Menu Cursor")
        local three = E("Skill 3")
        local cy = cursor and (cursor.uiTransform.anchorMin.y + cursor.uiTransform.anchorMax.y) * 0.5 or -1
        local ty = three and (three.uiTransform.anchorMin.y + three.uiTransform.anchorMax.y) * 0.5 or -2
        check("skull starts on skill 3", math.abs(cy - ty) < 0.01, cy .. " " .. ty)
        req.name = "BOT:|SHOT=skill_list"
    end)
    Wait(3)
    Then(function()
        req.name = "BOT:|"
        Game.Signal("Menu Pick Skill 5")
    end)
    Wait(5)
    Then(function()
        check("nightmare asks", Enabled("Nightmare Line 1") and Enabled("Nightmare Line 4") and not Enabled("Skill 3"))
        req.name = "BOT:|SHOT=nightmare_question"
    end)
    Press("N")
    Wait(5)
    Then(function()
        check("N goes back", Enabled("Skill 3") and not Enabled("Nightmare Line 1"))
        check("still in menu", Game.levelName == "Main Menu", Game.levelName)
        Game.Signal("Menu Pick Skill Back")
    end)
    Wait(5)
    Then(function()
        check("back to main", Enabled("New Game") and not Enabled("Skill 3"))
        Game.Signal("Menu Pick Select Level")
    end)
    Wait(5)
    local function Shows(name, count)
        local label, counter = E("Level Name"), E("Level Count")
        local text = (label and label.uiText.text or "?") .. " | " .. (counter and counter.uiText.text or "?")
        return text == name .. " | " .. count, text
    end
    Then(function()
        check("level picker shown", Enabled("Level Choice") and Enabled("Previous Level") and Enabled("Next Level")
            and Enabled("Back") and not Enabled("New Game"))
        local ok, text = Shows("OUTPOST", "1 / 8")
        check("picker starts on level 1, examples hidden", ok, text)
        req.name = "BOT:|SHOT=level_list"
    end)
    Wait(3)
    Then(function()
        req.name = "BOT:|"
        Game.Signal("Menu Pick Next Level")
    end)
    Wait(3)
    Then(function() local ok, text = Shows("KEYS", "2 / 8"); check("right arrow", ok, text) end)
    Press("Left")
    Wait(3)
    Then(function() local ok, text = Shows("OUTPOST", "1 / 8"); check("Left key", ok, text) end)
    Press("Left")
    Wait(3)
    Then(function()
        local ok, text = Shows("ADVANCED 4 - PROVING GROUND", "8 / 8")
        check("Left wraps to the last", ok, text)
        req.name = "BOT:|SHOT=level_list_tripod"
    end)
    Wait(3)
    Then(function() req.name = "BOT:|" end)
    Press("Right")
    Wait(3)
    Press("Right")
    Wait(3)
    Then(function()
        local ok, text = Shows("KEYS", "2 / 8")
        check("Right key wraps forward", ok, text)
        Game.Signal("Menu Pick Level Choice")
    end)
    Wait(5)
    Then(function()
        check("level leads to skills", Enabled("Skill 3") and not Enabled("Level Choice") and not Enabled("Next Level"))
        Game.Signal("Menu Pick Skill Back")
    end)
    Wait(5)
    Then(function()
        local ok, text = Shows("KEYS", "2 / 8")
        check("back to levels", Enabled("Level Choice") and Enabled("Next Level") and not Enabled("Skill 3")
            and not Enabled("New Game") and ok, text)
    end)
    Press("Left")
    Wait(3)
    Then(function() Game.Signal("Menu Pick Level Choice") end)
    Wait(5)
    Then(function() Game.Signal("Menu Pick Skill 5") end)
    Wait(5)
    Then(function() Global.SkillTest = "nightmare" end)
    Press("Y")
    Wait(30)
    Then(function()
        check("Y starts the game", false, "still in " .. Game.levelName)
        Finish()
    end)
end

-- ── 2. Level 1 on each skill ──

-- Puts the player on the level's clip and returns how many bullets it gave.
local function PlanClip(expected, label)
    local before = 0
    Then(function()
        Game.SetVariable("Bullets", 50)
        before = V("Bullets")
        local clip = E("Clip")
        if clip == nil then
            check(label, false, "no clip")
            return
        end
        entity.transform.position = clip.transform.position
    end)
    Wait(20)
    Then(function()
        local got = V("Bullets") - before
        check(label, got == expected, "got " .. got .. ", want " .. expected)
    end)
end

local function PlanHurt(amount, expected, label)
    Then(function()
        local god = Global.GodMode
        Global.GodMode = false
        Game.SetVariable("Invulnerable", 0)
        Game.SetVariable("Health", 100)
        Game.SetVariable("Armor", 0)
        entity:GetScript("PlayerHealth"):TakeDamage(amount)
        local lost = 100 - V("Health")
        Global.GodMode = god
        Game.SetVariable("Health", 100)
        check(label, lost == expected, "lost " .. lost .. ", want " .. expected)
    end)
end

local function PlanTotals(label)
    Wait(20)
    Then(function()
        check(label .. " kill total", V("TotalKills") == LivingEnemies(), V("TotalKills") .. " vs " .. LivingEnemies())
    end)
end

local function Next(stage, skill, level)
    Then(function()
        Global.SkillTest = stage
        Game.SetVariable("Skill", skill)
        if level ~= nil then Game.LoadLevel(level) else Game.RestartLevel() end
    end)
    Wait(60)
end

local function PlanLevel(stage)
    Wait(10)
    Then(function()
        Global.GodMode = true
        if entity.playerController ~= nil then entity.playerController.isActive = false end
    end)
    if stage == "nightmare" then
        Then(function()
            check("nightmare level", Game.levelName == "Level 1 - Outpost" and V("Skill") == 5, Game.levelName .. " skill " .. V("Skill"))
            check("nightmare things", Count("Easy") == 0 and Count("Hard") == 2 and Count("Normal") == 1,
                  "easy " .. Count("Easy") .. " normal " .. Count("Normal") .. " hard " .. Count("Hard"))
        end)
        PlanTotals("nightmare")
        PlanHurt(10, 10, "nightmare full damage")
        PlanClip(20, "nightmare double ammo")
        Next("easy", 1)
    elseif stage == "easy" then
        Then(function()
            check("easy things", Count("Easy") == 1 and Count("Hard") == 0 and Count("Normal") == 0,
                  "easy " .. Count("Easy") .. " normal " .. Count("Normal") .. " hard " .. Count("Hard"))
            local medikit = E("Medikit")
            check("easy medikit kept", medikit ~= nil and medikit:HasTag("Easy") or #Game.FindEntitiesWithTag("Easy") == 1)
        end)
        PlanTotals("easy")
        PlanHurt(10, 5, "easy half damage")
        PlanHurt(7, 3, "easy half rounds down")
        PlanClip(20, "easy double ammo")
        Next("normal", 3)
    elseif stage == "normal" then
        Then(function()
            check("normal things", Count("Easy") == 0 and Count("Hard") == 1 and Count("Normal") == 1,
                  "easy " .. Count("Easy") .. " normal " .. Count("Normal") .. " hard " .. Count("Hard"))
        end)
        PlanTotals("normal")
        PlanHurt(10, 10, "normal full damage")
        PlanClip(10, "normal plain ammo")
        Next("hard", 4)
    elseif stage == "hard" then
        Then(function()
            check("hard things", Count("Easy") == 0 and Count("Hard") == 2 and Count("Normal") == 1,
                  "easy " .. Count("Easy") .. " normal " .. Count("Normal") .. " hard " .. Count("Hard"))
        end)
        PlanTotals("hard")
        PlanClip(10, "hard plain ammo")
        Next("gallery", 5, "Prefab Gallery")
    end
end

-- ── 3. Nightmare monsters in the Prefab Gallery ──

local function Spawn(name, dx, dz)
    local model = Game.FindEntities(name)[1]
    local p = entity.transform.position
    local e = Game.CreateEntity(model, Vector3(p.x + dx, p.y, p.z + dz))
    if e ~= nil and e.monsterAI ~= nil then e.monsterAI.isActive = true end
    return e
end

local function PlanGallery()
    local zombie, zombieAt, known, kills, demon, imp, fireballs = nil, nil, {}, 0, nil, nil, {}
    local demonMaxTics, demonSeen, fastestShot = 0, 0, 0
    local realRandom = math.random
    Wait(10)
    Then(function()
        Global.GodMode = true
        if entity.playerController ~= nil then entity.playerController.isActive = false end
        local p = entity.transform.position
        entity.transform.position = Vector3(700, p.y, 1550)
        for _, e in ipairs(Game.FindEntities("Zombie")) do known[e.id] = true end
        zombie = Spawn("Zombie", -150, 250)
        zombieAt = zombie.transform.position
        kills = V("TotalKills")
    end)
    Wait(10)
    Then(function()
        check("zombie counted", V("TotalKills") == kills + 1, kills .. " -> " .. V("TotalKills"))
        kills = V("TotalKills")
        Global.ApplyDamage(zombie, 1000, entity)
        -- Every P_Random a 0 from here on: the respawn roll (5 in 256) always passes.
        math.random = function(a, b) if a == nil then return 0 end return a end
    end)
    -- 12 seconds, then up to 32 tics more.
    Wait(60 * 12 - 60)
    Then(function()
        check("not back before 12 s", zombie.isValid, "corpse gone early")
    end)
    -- Watched frame by frame: the fog only lasts a moment.
    local fogSeen, backAtFrame, backAt = 0, nil, nil
    for i = 1, 240 do
        Then(function()
            local fogs = #Game.FindEntities("Teleport Fog")
            if fogs > fogSeen then fogSeen = fogs end
            if backAtFrame == nil and not zombie.isValid then
                backAtFrame = i
                for _, e in ipairs(Game.FindEntities("Zombie")) do
                    if not known[e.id] then backAt = e.transform.position end
                end
            end
        end)
        Wait(1)
    end
    Then(function()
        math.random = realRandom
        local back = nil
        for _, e in ipairs(Game.FindEntities("Zombie")) do
            if not known[e.id] and e.id ~= zombie.id then back = e end
        end
        check("corpse removed", not zombie.isValid, "after " .. tostring(backAtFrame) .. " more frames")
        check("zombie came back", back ~= nil)
        if back ~= nil then
            local p = backAt or back.transform.position
            local d = math.sqrt((p.x - zombieAt.x) ^ 2 + (p.z - zombieAt.z) ^ 2)
            check("back where it stood", d < 8, "off by " .. d) -- it may take one step before this sees it
            check("back alive", back.monsterAI.state ~= MonsterAIState.Dead)
        end
        check("fog at both ends", fogSeen >= 2, fogSeen)
    end)
    Wait(20)
    Then(function()
        check("respawn not counted again", V("TotalKills") == kills, kills .. " -> " .. V("TotalKills"))
        demon = Spawn("Flesh Worm", 150, 250)
        imp = Spawn("Serpentipede", -150, 400)
        for _, e in ipairs(Game.FindEntities("Fireball")) do fireballs[e.id] = true end
    end)
    Wait(2)
    Then(function()
        demon.monsterAI:Wake(entity)
        imp.monsterAI:Wake(entity)
    end)
    for _ = 1, 240 do
        Then(function()
            if demon.isValid then
                local name, tics = demon:GetScript("DoomMonster"):GetState()
                if name ~= nil and string.sub(name, 1, 3) == "see" then
                    demonSeen = demonSeen + 1
                    if tics > demonMaxTics then demonMaxTics = tics end
                end
            end
            -- Projectile.lua moves the transform: speed from one frame to the next.
            for _, shot in ipairs(Game.FindEntities("Fireball")) do
                if fireballs[shot.id] ~= true then
                    local p = shot.transform.position
                    local first = fireballs[shot.id]
                    if first == nil then
                        fireballs[shot.id] = { x = p.x, z = p.z, time = GameTime.time }
                    elseif GameTime.time - first.time > 0.1 then
                        -- Averaged from where it was first seen.
                        local speed = math.sqrt((p.x - first.x) ^ 2 + (p.z - first.z) ^ 2) / (GameTime.time - first.time)
                        if speed > fastestShot then fastestShot = speed end
                    end
                end
            end
        end)
        Wait(1)
    end
    Then(function()
        check("demon fast", demonSeen > 0 and demonMaxTics == 1, "seen " .. demonSeen .. " max tics " .. demonMaxTics)
        check("imp fireball fast", fastestShot > 650 and fastestShot < 750, "speed " .. fastestShot)
        Game.SetVariable("HasChainsaw", 0)
        if entity.playerController ~= nil then entity.playerController.isActive = true end
    end)
    Type("idchoppers")
    Wait(5)
    Then(function()
        check("no cheats on nightmare", V("HasChainsaw") == 0, V("HasChainsaw"))
        Finish()
    end)
end

-- ── The clock ──

function Start()
    req = Game.CreateEntity()
    req.name = "BOT:|"
    local stage = Global.SkillTest
    if stage == "done" then
        req.name = "BOT:|DONE"
        return
    end
    if Game.levelName == "Main Menu" then
        PlanMenu()
    elseif stage == "gallery" then
        PlanGallery()
    elseif stage ~= nil then
        PlanLevel(stage)
    end
end

function Update()
    frame = frame + 1
    if req == nil or not req.isValid then return end
    if holding ~= nil then
        holdLeft = holdLeft - 1
        if holdLeft <= 0 then
            holding = nil
            req.name = "BOT:|"
            waitLeft = 1 -- a frame with nothing held, so the next press is a new key-down
        end
        return
    end
    if waitLeft > 0 then
        waitLeft = waitLeft - 1
        return
    end
    local step = table.remove(queue, 1)
    if step == nil then return end
    if step.wait then waitLeft = step.wait - 1
    elseif step.press then
        holding = step.press
        holdLeft = 1
        req.name = "BOT:" .. step.press .. "|"
    elseif step.run then step.run() end
end
