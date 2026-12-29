-- Test only, never shipped: checks the kit's classes (Monster, Attack, Hit, Spawn, Aim).
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 4000 --lua KitClassesTest
-- (copy it into Assets/Scripts/Test first). The last line is "CLASSTEST done N/M".

class TestImp inherits Imp
    number painChance = 0
    int swings = 0

    override function TroopAttack()
        self.swings = self.swings + 1
        super.TroopAttack()
    end
end
Monster.kinds.TestImp = function() return new TestImp() end

class TestAttack inherits ProjectileAttack
    override function Fire(eye)
        self:AutoAim(eye, math.huge, true)
        self:Launch(eye, -5)
        self:Launch(eye, 5)
        return false
    end
end
Attack.kinds.TestAttack = function() return new TestAttack() end

local frame, results, base = 0, {}, nil
local early, custom, tabled, wrong, realImp
local shotsBefore, most = 0, 0

local function log(...)
    local p = {}
    for i, v in ipairs({ ... }) do p[i] = tostring(v) end
    Debug.LogWarning("CLASSTEST " .. table.concat(p, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Put(name, dx, dz)
    local e = Game.CreateEntity(Game.FindEntities(name)[1], Vector3(base.x + dx, base.y, base.z + dz), mathT.QuaternionFromEuler(0, 180, 0))
    e.monsterAI.isActive = true
    e.pathfinder.isActive = true
    return e
end

local function State(e) return (e:GetScript("DoomMonster"):GetState()) end

local function Held(name)
    for _, e in ipairs(Game.GetEntities()) do
        local weapon = e:GetScript("Weapon")
        if weapon.isValid and e.name == name then return weapon end
    end
    return nil
end

local function Shots()
    local count = 0
    for _, e in ipairs(Game.GetEntities()) do
        if e:GetScript("Projectile").isValid then count = count + 1 end
    end
    return count
end

-- A kind made the way older versions of the kit did: a plain table.
local function OldKind()
    local states = {}
    local function add(name, frames, following)
        for i, f in ipairs(frames) do
            states[name .. i] = { frame = f[1], tics = f[2], action = f[3], next = i < #frames and name .. (i + 1) or following, group = name }
        end
    end
    add("spawn", { { "A", 10, "Look" } }, "spawn1")
    add("see", { { "A", 3, "Chase" }, { "B", 3, "Chase" } }, "see1")
    add("missile", { { "E", 4, "FaceTarget" }, { "G", 4, "TroopAttack" } }, "see1")
    add("death", { { "I", 8, "Scream" }, { "M", -1 } }, nil)
    return { states = states, speed = 8, mass = 100, painChance = 0, reactionTime = 0, melee = "missile1",
             missile = true, missileSpeed = 10, claw = "Sounds/Monsters/claw.wav" }
end

function Update()
    frame = frame + 1
    if frame == 30 then
        base = entity.transform.position
        Global.GodMode = true
        early = Put("Serpentipede", 0, 200)

        -- A script added by hand can be reached before its Start, unlike a new entity's.
        local barrel = Game.CreateEntity(Game.FindEntities("Explosive Barrel")[1], Vector3(base.x + 200, base.y, base.z + 200))
        barrel.monsterAI.isActive = true
        local brain = barrel:AddComponent("Scripts/Enemies/DoomMonster")
        brain.kind = "Zombieman"
        local health = barrel.monsterAI.health
        brain:Damage(5, entity)
        check("a hit before its Start hurts it", barrel.monsterAI.health == health - 5 and brain:GetState() ~= nil, barrel.monsterAI.health)
        barrel:Destroy()
    end
    -- Kind is read as it starts, a frame after it's made, so what "Imp" means is changed
    -- around that moment.
    if frame == 32 then
        realImp = Monster.kinds.Imp
        Monster.kinds.Imp = Monster.kinds.TestImp
        custom = Put("Serpentipede", -100, 45)
    end
    if frame == 34 then
        Monster.kinds.Imp = realImp
        Global.DoomKinds = Global.DoomKinds or {}
        Global.DoomKinds.Imp = OldKind()
        tabled = Put("Serpentipede", 60, 130)
    end
    if frame == 36 then
        Global.DoomKinds.Imp = nil
        Monster.kinds.Imp = nil
        wrong = Put("Serpentipede", 160, 200)
    end
    if frame == 38 then Monster.kinds.Imp = realImp end
    if base == nil then return end
    entity.transform.position = base
    entity.rigidbody:Stop()

    if frame == 40 then
        check("the one hit early is thinking", State(early) ~= nil, State(early))
        check("a class of your own", getmetatable(Global.DoomMonsters[custom.id]) == TestImp)
        check("an old table still works", State(tabled) ~= nil and Global.DoomMonsters[tabled.id].states.see3 == nil, State(tabled))
        check("an unknown kind doesn't break", Global.DoomMonsters[wrong.id] == nil)
        check("same species", Global.SameSpecies(early, custom) and not Global.SameSpecies(early, Game.FindEntities("Zombie")[1]))
        for _, e in ipairs({ custom, tabled }) do e.monsterAI:Wake(entity) end
    end
    if frame == 300 then
        local swings = Global.DoomMonsters[custom.id].swings
        check("its own method runs", swings > 0, swings)
        Global.ApplyDamage(tabled, 1000, entity)
        Global.ApplyDamage(custom, 1000, entity)
        check("both die", custom.monsterAI.state == MonsterAIState.Dead and tabled.monsterAI.state == MonsterAIState.Dead)
        early:Destroy()

        -- Orders left the way older scripts do.
        local shot = Game.CreateEntity(Game.FindEntities("Serpentipede")[1]:GetScript("DoomMonster").projectilePrefab, base + Vector3(0, 30, 60))
        Global.LaunchOrders = { [shot.id] = { owner = entity, direction = Vector3(0, 0, 1) } }
    end
    if frame == 303 then
        check("orders left the old way are taken", next(Global.LaunchOrders) == nil)
        check("a destroyed monster leaves the list", Global.DoomMonsters[early.id] == nil)
        check("the chainsaw doesn't push", Held("Chainsaw").pushes == false)
        check("the pistol does", Held("Pistol").pushes == true)
        Held("Rocket Launcher").customAttack = "TestAttack"
        Game.SetVariable("Rockets", 50)
        Game.SetVariable("HasRocketLauncher", 1) -- and the player switches to it
    end
    if frame == 419 then shotsBefore = Shots() end
    if frame == 420 then Held("Rocket Launcher"):TryFire() end
    if frame > 420 then most = math.max(most, Shots()) end
    if frame == 480 then
        check("an attack of your own", most - shotsBefore == 2, most - shotsBefore)
        local waiting = 0
        for _ in pairs(Global.SpawnOrders or {}) do waiting = waiting + 1 end
        check("no orders pile up", waiting <= 4, waiting)

        local good = 0
        for _, ok in ipairs(results) do if ok then good = good + 1 end end
        log("done " .. good .. "/" .. #results)
        Game.Quit()
    end
end
