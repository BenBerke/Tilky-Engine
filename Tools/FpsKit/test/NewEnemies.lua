-- Test only, never shipped: checks the 2026-12-01 enemies in the Prefab Gallery.
-- OUT OF DATE since 2026-12-04: it tests the old Monster AI wiring (Necromancer.lua,
-- Global.Corpses). The kit's enemies now use DoomMonster.lua: see DoomMonsterTest.lua (--doommonsters).
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 6000 --newenemies
-- (the harness adds a Boss Spitter and two Boss Targets, and this script to the player).
-- Prints "NEWENEMY <check> PASS|FAIL ..." lines; the last line is "NEWENEMY done".

local req
local t = 0
local step = 1
local stepStart = 0
local results = {}
local signals = {}
local notes = {}

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("NEWENEMY " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function V(name) return Game.GetVariable(name) end

local function Find(name)
    local list = Game.FindEntities(name)
    return list[1]
end

local function Living(name)
    local n = 0
    for _, e in ipairs(Game.FindEntities(name)) do
        if e.monsterAI ~= nil and e.monsterAI.state ~= MonsterAIState.Dead then n = n + 1 end
    end
    return n
end

local function Place(e, x, z)
    local p = e.transform.position
    e.transform.position = Vector3(x * 4, p.y, z * 4) -- the points are in the kit's old quarter-Doom units
end

local function Wake(e)
    e.monsterAI.isActive = true
    if e.pathfinder ~= nil then e.pathfinder.isActive = true end
    e.monsterAI:Wake(entity)
end

local function Shot(name) req.name = "BOT:|SHOT=" .. name end

local zombie, vile, sailor, pod, brain, spitter
local healthBefore, totalBefore, zombiesBefore

local STEPS = {
    -- 1. Setup: keep the player alive and still, find the gallery's monsters.
    function()
        local real = Game.Signal
        Game.Signal = function(name, instigator)
            signals[#signals + 1] = name
            real(name, instigator)
        end
        zombie, vile, sailor = Find("Zombie"), Find("Necromancer"), Find("Sailor")
        pod, brain = Find("Captive Pod"), Find("Boss Brain")
        spitter = Find("Boss Spitter")
        if spitter ~= nil then spitter.enabled = false end -- its monsters would spoil the other checks
        check("found new prefabs", zombie and vile and sailor and pod and brain and true or false,
              tostring(zombie) .. " " .. tostring(vile) .. " " .. tostring(sailor) .. " " .. tostring(pod) .. " " .. tostring(brain))
        if entity.playerController ~= nil then entity.playerController.isActive = false end
        Game.SetVariable("Health", 100)
        return true
    end,

    -- 2. Raising: kill a zombie (no overkill, so it isn't gibbed) next to the Necromancer.
    function()
        Place(entity, 0, 150)
        Place(zombie, 100, 230)
        Place(vile, 100, 240)
        zombiesBefore = Living("Zombie")
        zombie.monsterAI.isActive = true -- the gallery switches every Monster AI off, and an off one ignores damage
        Global.ApplyDamage(zombie, 20, entity)
        totalBefore = V("TotalKills")
        return true
    end,
    function() return t - stepStart > 0.3 end,
    function()
        check("zombie died and is listed as a corpse", zombie.monsterAI.state == MonsterAIState.Dead and Global.Corpses ~= nil
              and Global.Corpses[zombie.id] ~= nil, "state " .. tostring(zombie.monsterAI.state))
        vile.monsterAI.reactionTime = 30 -- raise first, attack later
        Wake(vile)
        return true
    end,
    function()
        if Living("Zombie") >= zombiesBefore then return true end
        return t - stepStart > 4
    end,
    function()
        check("necromancer raised the zombie", Living("Zombie") >= zombiesBefore, "living zombies " .. Living("Zombie") .. " want " .. zombiesBefore)
        check("old body removed", not zombie.isValid)
        Shot("ne_raise")
        return true
    end,
    function() return t - stepStart > 2.5 end,
    function()
        check("kill total unchanged by raising", V("TotalKills") == totalBefore, V("TotalKills") .. " vs " .. totalBefore)
        local risen = Find("Zombie")
        check("risen zombie is up and active", risen ~= nil and risen.monsterAI.isActive and risen.monsterAI.state ~= MonsterAIState.Dead)
        -- Calm everything but the Necromancer, then let it attack.
        for _, e in ipairs(Game.FindEntities("Zombie")) do if e.monsterAI then e.monsterAI.isActive = false; e.pathfinder.isActive = false end end
        Game.SetVariable("Health", 100)
        healthBefore = V("Health")
        vile.monsterAI.reactionTime = 0
        vile.monsterAI.missileDistanceScale = 0.01
        Place(vile, 0, 230)
        Global.ApplyDamage(vile, 1, entity) -- a hit ends the reaction wait set above
        return true
    end,

    -- 3. Necromancer attack: the fire appears, then the player is hurt.
    function()
        if Find("Necromancer Fire") ~= nil then
            notes.fire = true
            Shot("ne_fire")
        end
        notes.tick = (notes.tick or 0) + GameTime.deltaTime
        if notes.tick > 1 then
            notes.tick = 0
            local ai = vile.monsterAI
            log("vile", "state", ai.state, "active", ai.isActive, "path", vile.pathfinder.isActive, "sees", ai.canSeeTarget,
                "target", ai.target and ai.target.name or "nil", "hasMissile", ai.hasMissile,
                "dist", (vile.transform.position - entity.transform.position).length, "flipbook", vile.flipbook:GetFrame())
        end
        if V("Health") < healthBefore then return true end
        return t - stepStart > 8
    end,
    function()
        check("necromancer fire appeared", notes.fire == true)
        check("necromancer attack hurt the player", V("Health") < healthBefore, "health " .. V("Health") .. " from " .. healthBefore)
        Global.ApplyDamage(vile, 2000, entity)
        Game.SetVariable("Health", 100)
        return true
    end,
    function() return t - stepStart > 0.5 end,
    function()
        check("necromancer died", vile.monsterAI.state == MonsterAIState.Dead)
        check("fire went out", Find("Necromancer Fire") == nil)
        healthBefore = V("Health")
        Place(sailor, 0, 220)
        sailor.monsterAI.reactionTime = 0
        sailor.monsterAI.missileDistanceScale = 0.01
        Wake(sailor)
        return true
    end,

    -- 4. Sailor shoots.
    function()
        if V("Health") < healthBefore then return true end
        return t - stepStart > 8
    end,
    function()
        check("sailor shot the player", V("Health") < healthBefore, "health " .. V("Health") .. " from " .. healthBefore)
        notes.clips = #Game.FindEntities("Clip")
        Global.ApplyDamage(sailor, 50, entity)
        Game.SetVariable("Health", 100)
        return true
    end,
    function() return t - stepStart > 1.2 end,
    function()
        check("sailor died and dropped a clip", sailor.monsterAI.state == MonsterAIState.Dead and #Game.FindEntities("Clip") > notes.clips)
        notes.podY = pod.transform.position.y
        Shot("ne_pod_before")
        pod.monsterAI.isActive = true
        Global.ApplyDamage(pod, 100, entity)
        return true
    end,

    -- 5. Captive Pod: the last one's death fires the signal; it stays up.
    function() return t - stepStart > 2.2 end,
    function()
        local got = false
        for _, s in ipairs(signals) do if s == "Captive Pods Freed" then got = true end end
        check("captive pod died", pod.monsterAI.state == MonsterAIState.Dead)
        check("Captive Pods Freed signal fired", got)
        check("dead pod still hangs", math.abs(pod.transform.position.y - notes.podY) < 2, notes.podY .. " -> " .. pod.transform.position.y)
        Shot("ne_pod_after")
        -- 6. Boss: stand where the Spitter can see you.
        Place(entity, 0, 380)
        check("boss spitter placed", spitter ~= nil)
        if spitter ~= nil then spitter.enabled = true end
        notes.cubes = 0
        notes.immortal = true
        notes.livingBefore = 0
        for _, e in ipairs(Game.GetEntities()) do
            if e.monsterAI ~= nil and e.monsterAI.state ~= MonsterAIState.Dead then notes.livingBefore = notes.livingBefore + 1 end
        end
        return true
    end,
    function()
        if Find("Spawn Cube") ~= nil then notes.cubes = 1 end
        return t - stepStart > 11
    end,
    function()
        check("spitter threw a cube", notes.cubes == 1)
        local living = 0
        for _, e in ipairs(Game.GetEntities()) do
            if e.monsterAI ~= nil and e.monsterAI.state ~= MonsterAIState.Dead then living = living + 1 end
        end
        check("cubes became monsters", living > notes.livingBefore, "living monsters " .. notes.livingBefore .. " -> " .. living)
        Shot("ne_boss_monsters")
        Game.SetVariable("Health", 100)
        brain.monsterAI.isActive = true
        Global.ApplyDamage(brain, 250, entity)
        return true
    end,
    function()
        if Find("Brain Explosion") ~= nil then notes.boom = true end
        return t - stepStart > 1.0
    end,
    function()
        check("brain died", brain.monsterAI.state == MonsterAIState.Dead)
        check("brain explosions", notes.boom == true)
        Shot("ne_brain_dying")
        log("menu state before intermission", V("MenuState"))
        Game.SetVariable("Health", 1000)
        return true
    end,
    function() return t - stepStart > 4.0 end,
    function()
        Shot("ne_brain_dead")
        check("intermission shown after the brain died", V("MenuState") == 2, "MenuState " .. V("MenuState"))
        return true
    end,
    function() return t - stepStart > 0.3 end,
    function()
        local fails = 0
        for _, ok in ipairs(results) do if not ok then fails = fails + 1 end end
        notes.immortal = false
        log("done", #results - fails, "passed", fails, "failed")
        req.name = "BOT:|DONE"
        return true
    end,
}

function Start()
    req = Game.CreateEntity()
    req.name = "BOT:|"
end

function Update()
    -- Scaled time, except while a menu pauses the game.
    t = t + (GameTime.timeScale > 0 and GameTime.deltaTime or GameTime.unscaledDeltaTime)
    if t < 0.5 then return end
    if entity.playerController ~= nil and step > 1 then entity.playerController.isActive = false end
    if notes.immortal then Game.SetVariable("Health", 100) end
    local fn = STEPS[step]
    if fn == nil then return end
    if fn() then
        step = step + 1
        stepStart = t
    end
end
