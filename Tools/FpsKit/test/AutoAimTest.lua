-- Test only, never shipped: WeaponHolder's Auto Aim checkbox (Doom autoaim via Game.Raycast2D).
-- A frozen monster stands ahead on the floor while the player looks up 40 degrees:
-- with Auto Aim on the pistol still hits it, with it off the shot goes over its head.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 2000 --lua AutoAimTest
-- Prints "AATEST <check> PASS|FAIL ..." lines; the last one is "AATEST done <passed>/<total>".

local req
local time = 0
local phase = "setup"
local results = {}
local target
local holder
local hits = 0
local shotsBefore = 0

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("AATEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    table.insert(results, ok)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Freeze(e)
    e.monsterAI.isActive = false
    if e.pathfinder ~= nil then e.pathfinder.isActive = false end
    if e.rigidbody ~= nil then e.rigidbody:Stop() end
end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Game.SetVariable("HasPistol", 1)
    Game.SetVariable("Bullets", 200)
    Game.SetVariable("Health", 100000)
end

-- Each round: set the checkbox and pitch, fire once, count the hits.
local rounds = {
    { name = "on, looking up 40", autoAim = true, pitch = 40, expectHit = true },
    { name = "off, looking up 40", autoAim = false, pitch = 40, expectHit = false },
    { name = "off, looking level", autoAim = false, pitch = 0, expectHit = true },
    { name = "on, looking down 40", autoAim = true, pitch = -40, expectHit = true },
}
local round = 1

function Update()
    time = time + GameTime.deltaTime
    local keys = ""
    local p = entity.transform.position

    if phase == "setup" and time > 0.5 then
        holder = entity:GetScript("WeaponHolder")
        check("holder found", holder.isValid)
        check("Auto Aim off by default", holder.autoAim == false, tostring(holder.autoAim))
        check("range is Doom's 1024", holder.autoAimRange == 1024, tostring(holder.autoAimRange))

        local list = {}
        for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
            if e.monsterAI ~= nil and e.monsterAI.health > 0 then table.insert(list, e) end
        end
        table.sort(list, function(x, y) return x.monsterAI.health > y.monsterAI.health end)
        target = list[1]
        for i, e in ipairs(list) do if e ~= target then e:Destroy() end end
        Freeze(target)
        target.transform.position = Vector3(p.x, p.y, p.z + 160)
        log("target", target.name, "hp", target.monsterAI.health)

        local real = Global.ApplyDamage
        Global.ApplyDamage = function(victim, amount, attacker)
            if victim ~= nil and victim.isValid and victim.id == target.id then hits = hits + 1 end
            real(victim, amount, attacker)
        end
        phase = "round"
        time = 0
    elseif phase == "round" then
        local r = rounds[round]
        Freeze(target)
        target.monsterAI.health = 100000
        holder.autoAim = r.autoAim
        entity.camera.yaw = 0
        entity.camera.pitch = r.pitch
        if time < 0.05 then shotsBefore = hits end
        if time > 0.3 and time < 0.4 then keys = "LCtrl" end
        if time > 1.5 then
            local got = hits - shotsBefore
            if r.expectHit then check(r.name .. ": hit", got > 0, got .. " hits")
            else check(r.name .. ": missed", got == 0, got .. " hits") end
            round = round + 1
            time = 0
            if round > #rounds then phase = "end" end
        end
    elseif phase == "end" then
        local passed = 0
        for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
        log("done", passed .. "/" .. #results)
        req.name = "BOT:|DONE"
        return
    end

    req.name = "BOT:" .. keys .. "|"
end
