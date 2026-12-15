-- Test only, never shipped: checks DoomMonster.lua against Doom's rules.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 9000 --doommonsters
-- (the harness adds this script to the player). Copy it into Assets/Scripts/Test first.
-- Prints "DOOMTEST <check> PASS|FAIL ..." lines; the last line is "DOOMTEST done N/M".

local tic = 0
local step = 1
local stepTic = 0
local results = {}
local damage = {}      -- every Global.ApplyDamage call: { target, amount, attacker, tic }
local signals = {}
local notes = {}

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("DOOMTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Brain(e) return e:GetScript("DoomMonster") end
local function StateOf(e)
    local s, t, target = Brain(e):GetState()
    return s or "?", t, target
end

local base = nil   -- where the player stands for the tests

-- A live copy of the gallery's monster (the gallery's own ones are switched off).
local function Spawn(name, dx, dz, faceYaw)
    local model = Game.FindEntities(name)[1]
    if model == nil then
        log("no", name, "in the gallery")
        return nil
    end
    local at = Vector3(base.x + dx, base.y, base.z + dz)
    local e = Game.CreateEntity(model, at, mathT.QuaternionFromEuler(0, faceYaw or 180, 0))
    e.monsterAI.isActive = true
    if e.pathfinder ~= nil then e.pathfinder.isActive = true end
    return e
end

local function Remove(list)
    for _, e in ipairs(list) do if e ~= nil and e.isValid then e:Destroy() end end
end

local function DamageFrom(attacker, since)
    local out = {}
    for _, d in ipairs(damage) do
        if d.attacker ~= nil and attacker ~= nil and d.attacker.id == attacker.id and d.tic >= since then out[#out + 1] = d end
    end
    return out
end

local zombie, imps, baron, knight, mancubus, vile, corpse, pod, pe
local missileStart, seeAfter

local STEPS = {
    -- 1. Setup
    function()
        Global.GodMode = true
        local real = Global.ApplyDamage
        Global.ApplyDamage = function(target, amount, attacker)
            damage[#damage + 1] = { target = target, amount = amount, attacker = attacker, tic = tic }
            return real(target, amount, attacker)
        end
        -- Count what gets spawned (a slug can be made and gone within one tic).
        notes.spawned = {}
        local realCreate = Game.CreateEntity
        Game.CreateEntity = function(model, ...)
            local e = realCreate(model, ...)
            if e ~= nil and type(model) ~= "boolean" and model ~= nil and model.name ~= nil then
                notes.spawned[model.name] = (notes.spawned[model.name] or 0) + 1
            end
            return e
        end
        local realSignal = Game.Signal
        Game.Signal = function(name, instigator)
            signals[#signals + 1] = { name = name, tic = tic }
            return realSignal(name, instigator)
        end
        local p = entity.transform.position
        base = Vector3(700, p.y, 1550)
        entity.transform.position = base
        if entity.playerController ~= nil then entity.playerController.isActive = false end
        check("fixedDeltaTime is 1/35", math.abs(GameTime.fixedDeltaTime - 1 / 35) < 1e-6, tostring(GameTime.fixedDeltaTime))
        return true
    end,

    -- 2. A Zombieman notices the player in front of it and starts chasing.
    function(t)
        if t == 1 then zombie = Spawn("Zombie", 0, 200, 180) end
        if t < 3 then return false end
        local s = StateOf(zombie)
        if string.sub(s, 1, 3) == "see" or string.sub(s, 1, 7) == "missile" then
            check("zombie wakes on sight", true, "after " .. t .. " tics, state " .. s)
            return true
        end
        if t > 80 then check("zombie wakes on sight", false, "state " .. s); return true end
        return false
    end,

    -- 3. Its attack lasts Doom's 10 + 8 + 8 tics and its bullets do 3..15 in steps of 3.
    function(t)
        local s = StateOf(zombie)
        if missileStart == nil and s == "missile1" then missileStart = tic end
        if missileStart ~= nil and seeAfter == nil and s == "see1" then seeAfter = tic - missileStart end
        if seeAfter ~= nil then
            check("zombie attack is 26 tics", seeAfter == 26, tostring(seeAfter))
            return true
        end
        if t > 900 then check("zombie attack is 26 tics", false, "never attacked, state " .. s); return true end
        return false
    end,
    function(t)
        local hits = DamageFrom(zombie, 0)
        local s, _, tg = StateOf(zombie)
        if s == "missile2" and notes.lastShotState ~= tic - 1 then notes.shots = (notes.shots or 0) + 1 end
        if s == "missile2" then notes.lastShotState = tic end
        -- Doom's spread misses often: wait for a few hits.
        if #hits < 3 and t < 2000 then return false end
        if #hits == 0 then
            local zp, me = zombie.transform.position, entity.transform.position
            log("zombie never hit:", (notes.shots or 0), "shots, state", s, "target", tg and tg.name or "nil",
                string.format("zombie at %.0f %.0f %.0f, me at %.0f %.0f %.0f", zp.x - base.x, zp.y, zp.z - base.z, me.x - base.x, me.y, me.z - base.z))
        end
        local ok = #hits > 0
        local seen = {}
        for _, d in ipairs(hits) do
            if d.amount % 3 ~= 0 or d.amount < 3 or d.amount > 15 then ok = false end
            seen[#seen + 1] = d.amount
        end
        check("zombie bullets roll (1d5) x 3", ok, #hits .. " hits: " .. table.concat(seen, " "))
        Remove({ zombie })
        return true
    end,

    -- 4. Pain chance: a Baron (50 of 256) flinches about a fifth of the time.
    function(t)
        if t == 1 then baron = Spawn("Pain Lord", -600, 300, 0); return false end
        if t < 3 then return false end
        local pains = 0
        for _ = 1, 400 do
            local _, _, _, before = Brain(baron):GetState()
            Global.ApplyDamage(baron, 1, entity)
            local s, _, _, after = Brain(baron):GetState()
            if s == "pain1" and after ~= before then pains = pains + 1 end
        end
        notes.pains = pains
        check("baron pain chance ~50/256", pains > 45 and pains < 115, pains .. " of 400 (expect ~78)")
        return true
    end,

    -- 5. Infighting: a monster hurt by another turns on it, and keeps that target for a while.
    function(t)
        if t == 1 then
            imps = { Spawn("Serpentipede", -800, 500, 90), Spawn("Serpentipede", -400, 500, 270) }
            knight = Spawn("Pain Bringer", -900, 300, 0)
            return false
        end
        if t < 3 then return false end
        Global.ApplyDamage(imps[1], 1, imps[2])
        local _, _, target = StateOf(imps[1])
        check("imp turns on the imp that hurt it", target ~= nil and target.id == imps[2].id, target and target.name or "nil")
        Global.ApplyDamage(imps[1], 1, baron)
        _, _, target = StateOf(imps[1])
        check("threshold keeps its target", target ~= nil and target.id == imps[2].id, target and target.name or "nil")
        check("imps are one species", Global.SameSpecies(imps[1], imps[2]))
        check("barons and knights are one species", Global.SameSpecies(baron, knight))
        check("an imp and a baron aren't", not Global.SameSpecies(imps[1], baron))
        Remove({ baron, knight })
        Remove(imps)
        return true
    end,

    -- 6. A Mancubus volley is 6 shots: 2, 2 and 2.
    function(t)
        if t == 1 then
            mancubus = Spawn("Combat Slug", 0, 450, 180)
            return false
        end
        local s = StateOf(mancubus)
        if s == "missile1" and notes.volleyStart == nil then notes.volleyStart = tic; notes.slugsAt = notes.spawned["Slug Ball"] or 0 end
        if notes.volleyStart ~= nil then notes.slugs = (notes.spawned["Slug Ball"] or 0) - notes.slugsAt end
        if notes.volleyStart ~= nil and s == "see1" then
            check("mancubus fires 6 in a volley", notes.slugs == 6, tostring(notes.slugs))
            check("mancubus volley is 80 tics", tic - notes.volleyStart == 80, tostring(tic - notes.volleyStart))
            Remove({ mancubus })
            return true
        end
        if t > 1500 then check("mancubus fires 6 in a volley", false, "never attacked, state " .. s); Remove({ mancubus }); return true end
        return false
    end,

    -- 7. Missile damage: fireballs hit for (1d8) x 3.
    function(t)
        if t == 1 then imps = { Spawn("Serpentipede", 200, 350, 200) }; notes.impSince = tic; notes.balls = 0; notes.lastBalls = 0; return false end
        local balls = #Game.FindEntities("Fireball")
        if balls > notes.lastBalls then notes.balls = notes.balls + balls - notes.lastBalls end
        notes.lastBalls = balls
        local hits = DamageFrom(imps[1], notes.impSince)
        local onPlayer = {}
        for _, d in ipairs(hits) do if d.target.id == entity.id then onPlayer[#onPlayer + 1] = d.amount end end
        if #onPlayer >= 3 or t > 1500 then
            local ok = #onPlayer > 0
            for _, a in ipairs(onPlayer) do if a % 3 ~= 0 or a < 3 or a > 24 then ok = false end end
            check("imp fireballs roll (1d8) x 3", ok, #onPlayer .. " hits of " .. notes.balls .. " fireballs in " .. t .. " tics: " .. table.concat(onPlayer, " "))
            Remove(imps)
            return true
        end
        return false
    end,

    -- 8. Commander Keen: the signal comes with A_KeenDie, 60 tics into the death.
    function(t)
        if t == 1 then
            pod = Spawn("Captive Pod", 400, 300, 0)
            -- Every other pod in the level must be dead for the signal.
            for _, other in ipairs(Game.FindEntities("Captive Pod")) do
                if other.id ~= pod.id then
                    other.monsterAI.isActive = true
                    Global.ApplyDamage(other, 1000, entity)
                end
            end
            return false
        end
        if t == 120 then
            notes.podDied = tic
            Global.ApplyDamage(pod, 1000, entity)
            return false
        end
        if t < 120 then return false end
        local got = nil
        for _, s in ipairs(signals) do if s.name == "Captive Pods Freed" and s.tic >= notes.podDied then got = s.tic - notes.podDied end end
        if got ~= nil or t > 300 then
            -- 57-60 in Doom; one tic either way depends on which script runs first in a tic.
            check("captive pods freed ~57-60 tics after the last death", got ~= nil and got >= 56 and got <= 61, tostring(got))
            return true
        end
        return false
    end,

    -- 9. Arch-vile raises a finished corpse on its way to the player.
    function(t)
        if t == 1 then
            entity.transform.position = base -- blasts may have pushed the player
            corpse = Spawn("Zombie", 0, 200, 0)
            notes.zombiesBefore = #Game.FindEntities("Zombie")
            return false
        end
        if t == 3 then Global.ApplyDamage(corpse, 20, entity); return false end
        if t < 40 then return false end
        if t == 40 then
            check("zombie corpse is listed for raising", Global.DoomCorpses ~= nil and Global.DoomCorpses[corpse.id] ~= nil)
            -- The vile stands just beyond the body (not touching it, which would leave no
            -- room to stand up), so its first step south toward the player reaches it.
            -- Measured from where the body came to rest: the killing blow slides it.
            entity.transform.position = base
            local rest = corpse.transform.position
            vile = Spawn("Necromancer", rest.x - base.x, rest.z - base.z + 50, 180)
            notes.vileSince = tic
            vile.monsterAI:Wake(entity)
            return false
        end
        local s = StateOf(vile)
        if s == "heal1" and notes.healed == nil then notes.healed = tic end
        if notes.healed ~= nil and tic - notes.healed > 40 then
            local risen = nil
            for _, z in ipairs(Game.FindEntities("Zombie")) do
                if z.monsterAI.isActive and z.monsterAI.state ~= MonsterAIState.Dead and z.id ~= corpse.id then risen = z end
            end
            check("arch-vile raised the zombie", risen ~= nil and not corpse.isValid)
            if risen ~= nil then
                local rs = StateOf(risen)
                check("risen zombie got up and is thinking", string.sub(rs, 1, 5) ~= "raise", rs)
            end
            notes.vileDone = true
            return true
        end
        if t > 2000 then check("arch-vile raised the zombie", false, "vile state " .. s); return true end
        return false
    end,

    -- 10. Arch-vile attack: 20 to the target, then a blast (God mode keeps health).
    function(t)
        if not vile.isValid then check("arch-vile attack", false, "vile gone"); return true end
        local hits = DamageFrom(vile, notes.vileSince)
        local direct = false
        -- Its target may be a monster that hurt it, so any 20-point hit counts.
        for _, d in ipairs(hits) do if d.amount == 20 then direct = true end end
        if direct or t > 2500 then
            check("arch-vile hits its target for 20", direct, #hits .. " damage calls")
            return true
        end
        return false
    end,

    -- 11. Pain Elemental spits Lost Souls that charge at 20 units a tic. One spat
    -- into a blocked spot dies at once, as in Doom: then the next one is checked.
    function(t)
        if t == 1 then
            Remove({ vile })
            for _, z in ipairs(Game.FindEntities("Zombie")) do if z.monsterAI.isActive then z:Destroy() end end
            entity.transform.position = base
            pe = Spawn("Matribite", -200, 450, 180)
            notes.seenSouls = {}
            notes.blockedSouls = 0
            return false
        end
        for _, d in ipairs(Game.FindEntities("Deadflare")) do
            if d.monsterAI.isActive and notes.seenSouls[d.id] == nil then notes.seenSouls[d.id] = { soul = d, tic = tic } end
        end
        for id, seen in pairs(notes.seenSouls) do
            if not seen.done and tic - seen.tic >= 4 then
                seen.done = true
                local soul = seen.soul
                local hit = #DamageFrom(soul, seen.tic) > 0
                if soul.isValid and soul.monsterAI.state == MonsterAIState.Dead and not hit then
                    notes.blockedSouls = notes.blockedSouls + 1
                else
                    local flat = 0
                    if soul.isValid and soul.rigidbody ~= nil then
                        local v = soul.rigidbody.velocity
                        flat = math.sqrt(v.x * v.x + v.z * v.z)
                    end
                    check("pain elemental spits a lost soul", true, notes.blockedSouls .. " spat into blocked spots first")
                    local detail = string.format("%.1f units/s", flat)
                    if soul.isValid then
                        local sp = soul.transform.position
                        local pp = pe.transform.position
                        detail = detail .. string.format(", state %s, ai %s, %.0f from the pain elemental, %.0f from me, spawned %d tics ago",
                            StateOf(soul), tostring(soul.monsterAI.state), mathT.Vector3Distance(sp, pp), mathT.Vector3Distance(sp, entity.transform.position), tic - seen.tic)
                    end
                    check("lost soul charges at Doom's 20 units a tic", math.abs(flat - 700) < 40 or hit, detail)
                    return true
                end
            end
        end
        if t > 2500 then
            check("pain elemental spits a lost soul", false, "state " .. StateOf(pe) .. ", " .. notes.blockedSouls .. " blocked")
            return true
        end
        return false
    end,
}

function FixedUpdate()
    tic = tic + 1
    if step > #STEPS then return end
    stepTic = stepTic + 1
    local ok, finished = pcall(STEPS[step], stepTic)
    if not ok then
        check("step " .. step .. " ran", false, tostring(finished))
        finished = true
    end
    if finished then
        step = step + 1
        stepTic = 0
        if step > #STEPS then
            local passed = 0
            for _, r in ipairs(results) do if r then passed = passed + 1 end end
            log("done", passed .. "/" .. #results)
        end
    end
end
