-- Test only, never shipped: Doom's damage thrust (DoomMonster.lua's Thrust) and the
-- chainsaw rule (Global.NoDamagePush). Two imps, both hit for 50, one without the push.
-- Run: PT_PLACE="Prefabs/Enemies/Serpentipede.prefab@-120,300;Prefabs/Enemies/Serpentipede.prefab@120,300"
--      playtest <project.tilky> "Blank Base Level" <outDir> 120 --lua DamagePushTest
-- Prints "PUSHTEST ..." lines; the last is "PUSHTEST done N/M".
local frame = 0
local pushed, still = nil, nil
local startA, startB = nil, nil
local results = {}

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("PUSHTEST " .. table.concat(parts, " "))
end
local function check(name, ok, detail)
    results[#results + 1] = ok
    log(name, ok and "PASS" or "FAIL", detail or "")
end
local function away(e, start)
    local p, me = e.transform.position, entity.transform.position
    local d0 = math.sqrt((start.x - me.x) ^ 2 + (start.z - me.z) ^ 2)
    local d1 = math.sqrt((p.x - me.x) ^ 2 + (p.z - me.z) ^ 2)
    return d1 - d0
end

function Update()
    frame = frame + 1
    if frame == 2 then
        Global.GodMode = true
        local imps = {}
        for _, m in pairs(Global.DoomMonsters or {}) do
            if m.kind == "Imp" and m.entity.isValid then imps[#imps + 1] = m.entity end
        end
        log("imps", #imps)
        for _, e in ipairs(Game.GetEntities()) do
            if e:GetScript("Weapon").isValid then log("weapon entity", e.name) end
        end
        if #imps < 2 then check("two imps", false) return end
        pushed, still = imps[1], imps[2]
    end
    if frame == 30 and pushed ~= nil then
        startA, startB = pushed.transform.position, still.transform.position
        Global.ApplyDamage(pushed, 50, entity)
        local v = pushed.rigidbody.velocity
        log("velocity right after", v.x, v.z)
        Global.NoDamagePush = true
        Global.ApplyDamage(still, 50, entity)
        Global.NoDamagePush = false
    end
    if frame == 30 + 30 and pushed ~= nil then
        local a, b = away(pushed, startA), away(still, startB)
        log("moved away: pushed", a, "no push", b)
        check("hit shoves it back", a - b > 30, a - b)
        check("chainsaw rule: no shove", b < 10, b)
        local n = 0
        for _, ok in ipairs(results) do if ok then n = n + 1 end end
        log("done", n .. "/" .. #results)
    end
end
