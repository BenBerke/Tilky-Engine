-- Test only, never shipped: fires the SKAG 1337 at frozen monsters and checks it works
-- like Doom's BFG: 30 tic charge, ball hits what's ahead, the spray comes from the
-- player across 90 degrees, nothing outside that fan is hurt (no splash).
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 2000 --skag
-- Prints "SKAGTEST <check> PASS|FAIL ..." lines; the last one is "SKAGTEST done <passed>/<total>".

local req
local time = 0
local phase = "setup"
local results = {}
local A, B, C, D
local hp = {}
local cellsBefore, triggerTime, shotTime
local dealt = {}   -- target id -> damage it was sent (frozen monsters ignore Hurt, so count the calls)
local hits = {}    -- target id -> how many hits
local amounts = {} -- target id -> every amount, in order (the ball's comes first)

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("SKAGTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    table.insert(results, ok)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Health(e) return (e ~= nil and e.isValid) and e.monsterAI.health or 0 end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Game.SetVariable("HasSKAG", 1)
    Game.SetVariable("Cells", 200)
    Game.SetVariable("Health", 100000) -- the player must survive the gallery
end

-- Monsters, biggest health first, so the side ones survive and can be measured.
local function Monsters()
    local list = {}
    for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
        if e.monsterAI ~= nil and e.monsterAI.health > 0 then table.insert(list, e) end
    end
    table.sort(list, function(x, y) return x.monsterAI.health > y.monsterAI.health end)
    return list
end

local function Freeze(e)
    e.monsterAI.isActive = false
    if e.pathfinder ~= nil then e.pathfinder.isActive = false end
    if e.rigidbody ~= nil then e.rigidbody:Stop() end
end

function Update()
    time = time + GameTime.deltaTime
    local keys = ""
    local p = entity.transform.position
    local fwd = Vector3(0, 0, 1)
    local right = Vector3(1, 0, 0)

    if phase == "setup" and time > 0.5 then
        local list = Monsters()
        log("monsters", #list)
        -- Keep four, put the rest far away so nothing else is in the way.
        B, C, D, A = list[1], list[2], list[3], list[#list]
        for i, e in ipairs(list) do
            if e ~= A and e ~= B and e ~= C and e ~= D then e:Destroy() end
        end
        entity.camera.yaw = 0
        entity.camera.pitch = 0
        local at = function(e, offset)
            Freeze(e)
            e.transform.position = Vector3(p.x + offset.x, p.y, p.z + offset.z)
        end
        -- Ahead, but off the ball's centre line by its radius + 6: a point would miss
        -- it, Doom's 13 radius ball clips it.
        local aRadius = A.collider.scale.x * A.transform.scale.x
        if A.collider.type == ColliderType.Box then aRadius = A.collider.scale.x * A.transform.scale.x * 0.5 end
        log("A radius", aRadius)
        at(A, fwd * 300 + right * (aRadius + 6))
        at(B, Vector3(math.sin(mathT.DegToRad(30)), 0, math.cos(mathT.DegToRad(30))) * 250) -- 30 degrees off
        at(C, fwd * -200)                                 -- behind
        at(D, fwd * 300 + right * 340)                    -- by the burst, 49 degrees off the aim
        phase = "aim"
        time = 0
    elseif phase == "aim" then
        for _, e in ipairs({ A, B, C, D }) do Freeze(e) end
        if time > 0.2 and time < 0.3 then keys = "7" end
        if time > 2.5 then
            local eye = entity.camera:GetEyePosition()
            for name, e in pairs({ A = A, B = B, C = C, D = D }) do
                hp[name] = Health(e)
                local q = e.transform.position
                log(name, e.name, "hp", hp[name], "at", q.x - p.x, q.z - p.z, "sight", Game.LineOfSight(eye, q + Vector3(0, 30, 0)))
            end
            cellsBefore = Game.GetVariable("Cells")
            local real = Global.ApplyDamage
            Global.ApplyDamage = function(target, amount, attacker)
                if target ~= nil and target.isValid then
                    dealt[target.id] = (dealt[target.id] or 0) + amount
                    hits[target.id] = (hits[target.id] or 0) + 1
                    amounts[target.id] = amounts[target.id] or {}
                    table.insert(amounts[target.id], amount)
                end
                real(target, amount, attacker)
            end
            phase = "fire"
            time = 0
            triggerTime = 0
        end
    elseif phase == "fire" then
        for _, e in ipairs({ A, B, C, D }) do if e.isValid then Freeze(e) end end
        if time < 0.1 then keys = "LCtrl" end
        if shotTime == nil and Game.GetVariable("Cells") < cellsBefore then shotTime = time end
        if time > 3.0 then
            local got = {}
            for name, e in pairs({ A = A, B = B, C = C, D = D }) do
                got[name] = dealt[e.id] or 0
                log(name, "took", got[name], "in", hits[e.id] or 0, "hits")
            end
            check("used 40 cells", cellsBefore - Game.GetVariable("Cells") == 40, cellsBefore .. " -> " .. Game.GetVariable("Cells"))
            check("shot went off after Doom's 30 tic charge", shotTime ~= nil and math.abs(shotTime - 30 / 35) < 0.05, tostring(shotTime))
            check("A (ahead) was hurt", got.A > 0)
            local first = amounts[A.id] and amounts[A.id][1] or 0
            check("the ball clipped A with its edge, for a multiple of 100 (100-800)",
                  first >= 100 and first <= 800 and first % 100 == 0, tostring(first))
            check("B (30 degrees off, only the spray reaches it) was hurt", got.B > 0)
            check("C (behind) untouched", got.C == 0)
            check("D (by the burst but outside the fan: no splash) untouched", got.D == 0)
            phase = "end"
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
