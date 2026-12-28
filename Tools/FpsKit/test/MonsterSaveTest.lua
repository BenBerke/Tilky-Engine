-- Test only, never shipped: saves in the middle of a fight, loads, and checks that every
-- monster's brain carries on: a charging Lost Soul, an Arch-vile that raises a body, a
-- walking Imp, a missile in the air.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 6000 --lua MonsterSaveTest
-- (copy it into Assets/Scripts/Test first). The last line is "MSAVE done N/M".

local tic, base = 0, nil
local vile, imp, soul, bodies, shot = nil, nil, nil, {}, nil
local results, saved, afterLoad, raised = {}, nil, -1, nil

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    Debug.LogWarning("MSAVE " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end
-- What a script can hold of a prefab, in a local and in a table.
local heldPrefab, heldTransform, heldInTable, heldName, heldScale = nil, nil, nil, nil, nil
local function Brain(e) return e:GetScript("DoomMonster") end
local function Put(name, dx, dz)
    local e = Game.CreateEntity(Game.FindEntities(name)[1], Vector3(base.x + dx, base.y, base.z + dz), mathT.QuaternionFromEuler(0, 180, 0))
    e.monsterAI.isActive = true
    e.pathfinder.isActive = true
    return e
end

function OnLoadGame() afterLoad = 0 end

function FixedUpdate()
    tic = tic + 1
    if tic < 20 then return end
    if tic == 20 then
        base = entity.transform.position
        Global.GodMode = true
        for _, e in ipairs(Game.GetEntities()) do
            if e.monsterAI ~= nil and e.monsterAI.isActive then e:Destroy() end
        end
        for i, n in ipairs({ "Zombie", "Serpentipede", "Zombie", "Shotgun Zombie" }) do bodies[i] = Put(n, -90 + 60 * (i - 1), 170) end
    end
    entity.transform.position = base
    entity.rigidbody:Stop()

    if tic == 26 then
        for _, b in ipairs(bodies) do Global.ApplyDamage(b, 1 + b.monsterAI.health, entity) end
    end
    if tic == 90 then
        vile = Put("Necromancer", 0, 260)
        imp = Put("Serpentipede", 150, 260)
        soul = Put("Deadflare", -200, 330)
    end
    if tic == 94 then
        for _, e in ipairs({ vile, imp, soul }) do e.monsterAI:Wake(entity) end
    end
    -- In the middle of a charge.
    if saved == nil and tic > 100 and (Global.DoomMonsters[soul.id].flying or tic > 700) then
        check("saved while it charges", Global.DoomMonsters[soul.id].flying, tic)
        saved = { soul = (Brain(soul):GetState()), vile = (Brain(vile):GetState()), corpses = 0 }
        for _ in pairs(Global.DoomCorpses or {}) do saved.corpses = saved.corpses + 1 end
        local projectile = Brain(imp).projectilePrefab
        shot = Game.CreateEntity(projectile, base + Vector3(60, 30, 100))
        Spawn.Give(shot, { owner = imp, direction = Vector3(0, 0, 1) })
        heldPrefab = projectile
        heldTransform = Brain(imp).raisePrefab.transform
        heldInTable = { prefab = Brain(imp).raisePrefab, body = imp }
        heldName, heldScale = projectile.name, heldTransform.scale.x
        Game.SaveGame("msave", "Monsters")
        Game.LoadGame("msave")
    end

    if afterLoad < 0 then return end
    afterLoad = afterLoad + 1
    if afterLoad == 1 then
        local m = Global.DoomMonsters[soul.id]
        check("still a LostSoul", m ~= nil and getmetatable(m) == LostSoul)
        check("still an ArchVile", getmetatable(Global.DoomMonsters[vile.id]) == ArchVile)
        check("the brain knows its body", m ~= nil and m.entity.id == soul.id and m.script.isValid)
        check("the charge goes on", m ~= nil and (m.flying or m.stopped or m.stateName ~= nil), m and m.stateName)
        local corpses = 0
        for _ in pairs(Global.DoomCorpses or {}) do corpses = corpses + 1 end
        check("a prefab field is still that prefab", Brain(imp).projectilePrefab.name == heldName, Brain(imp).projectilePrefab.name)
        check("so is one in a local", heldPrefab.name == heldName, heldPrefab.name)
        check("so is one in a table", heldInTable.prefab.name == "Serpentipede", heldInTable.prefab.name)
        check("a prefab's Transform too", heldTransform.isValid and heldTransform.scale.x == heldScale)
        check("an entity in the level still is", heldInTable.body.id == imp.id and heldInTable.body.name == imp.name)
        local made = Game.CreateEntity(heldPrefab, base)
        check("it makes the right thing", made.name == heldName, made.name)
        made:Destroy()
        check("the bodies are remembered", corpses == saved.corpses and corpses > 0, corpses)
    end
    if afterLoad == 5 then
        for i, e in ipairs({ vile, imp, soul }) do saved[i] = select(4, Brain(e):GetState()) end
    end
    if afterLoad == 100 then
        for i, e in ipairs({ vile, imp, soul }) do
            local state, _, _, serial = Brain(e):GetState()
            check(e.name .. " goes on thinking", serial > saved[i] + 5, state)
        end
        check("the missile flew off", not shot.isValid or shot.transform.position.z > base.z + 300)
        Global.ApplyDamage(imp, 1000, entity)
    end
    if afterLoad == 170 then check("a monster dies after a load", imp.monsterAI.state == MonsterAIState.Dead and Brain(imp):GetState() == "death5", Brain(imp):GetState()) end
    -- Whether it walks past a body is chance, so it's told to raise one.
    if afterLoad == 180 and raised == nil then
        for _, corpse in pairs(Global.DoomCorpses) do
            if corpse.entity.isValid then Global.DoomMonsters[vile.id]:Raise(corpse) break end
        end
    end
    if afterLoad > 100 and raised == nil then
        for _, e in ipairs(Game.GetEntities()) do
            local brain = Brain(e)
            if brain.isValid and e.monsterAI.isActive then
                local state = brain:GetState()
                if state ~= nil and state:sub(1, 5) == "raise" then
                    raised = true
                    check("it raises the right monster after a load", e.name == "Zombie" or e.name == "Serpentipede" or e.name == "Shotgun Zombie", e.name)
                end
            end
        end
    end
    if afterLoad == 200 then
        if not raised then check("it raises a body after a load", false) end
        local good = 0
        for _, ok in ipairs(results) do if ok then good = good + 1 end end
        Debug.LogWarning("MSAVE done " .. good .. "/" .. #results)
        Game.DeleteSaveGame("msave")
        Game.Quit()
    end
end
