-- Test only, never shipped: the Use key reaches a switch through a corpse lying in front of it
-- (QuickActions.lua UseThroughCorpses).
-- A dead monster lies between the player and Level 2's lever switch: one press of Use
-- must still turn the switch on.
-- Run: playtest <project.tilky> "Level 2 - Keys" <outDir> 3000 --lua UseCorpseTest
-- Prints "UCTEST <check> PASS|FAIL ..." lines; the last one is "UCTEST done <passed>/<total>".

local req
local time = 0
local phase = "setup"
local results = {}
local switches = {}
local current
local corpse
local placed = false
local corpseSpot

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("UCTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    table.insert(results, ok)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function IsOn(sw) return string.find(sw.sprite.northTextureFileName, " On.png", 1, true) ~= nil end

-- The player 60 in front of the switch, looking at it. The switch faces the way its
-- wall faces, so try the four sides and keep the one whose ray hits the switch.
local function StandBefore(sw)
    local s = sw.transform.position
    for _, d in ipairs({ { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } }) do
        local p = Vector3(s.x + d[1] * 56, s.y, s.z + d[2] * 56)
        local sector = Game.GetSectorAt(p)
        if sector ~= nil then
            p = Vector3(p.x, sector:GetFloorHeightAt(p, sector:GetFloorIndexAt(p)), p.z)
            entity.transform.position = p
            entity.rigidbody:Stop()
            local yaw = math.deg(math.atan(-d[1], -d[2]))
            entity.camera.yaw = yaw
            entity.camera.pitch = 0
            local eye = Vector3(p.x, p.y + 41, p.z)
            local hit = Game.Raycast(eye, Vector3(-d[1], 0, -d[2]), 100, entity.id, false, RayType.General)
            if hit ~= nil and hit.entity ~= nil and hit.entity.id == sw.id then return d end
        end
    end
    return nil
end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Game.SetVariable("Health", 100000)
end

function Update()
    time = time + GameTime.deltaTime
    local keys = ""

    if phase == "setup" and time > 0.5 then
        for _, e in ipairs(Game.GetEntities()) do
            if e.sprite ~= nil and e.sprite.isValid and string.find(e.sprite.northTextureFileName, "Panel Lever Off.png", 1, true) then
                table.insert(switches, e)
            end
        end
        log("switches", #switches)
        for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
            if e.monsterAI ~= nil and e.monsterAI.health > 0 and e.monsterAI.health < 100 then corpse = e break end
        end
        for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
            if corpse ~= nil and e.id ~= corpse.id then e:Destroy() end
        end
        check("found a switch and a monster", #switches >= 1 and corpse ~= nil, tostring(corpse and corpse.name))
        phase = "kill"
        time = 0
    elseif phase == "kill" then
        current = switches[1]
        if corpse.transform.position.y > -1e9 and not placed then
            placed = true
            local d = StandBefore(current)
            check("corpse: can stand before switch", d ~= nil)
            local s = current.transform.position
            local p = entity.transform.position
            corpse.monsterAI.isActive = true
            corpse.transform.position = Vector3((s.x + p.x) / 2, p.y, (s.z + p.z) / 2)
            Global.ApplyDamage(corpse, corpse.monsterAI.health, entity)
        elseif time > 4 then
            local s = current.transform.position
            local p = entity.transform.position
            local eye = Vector3(p.x, p.y + 41, p.z)
            local dir = Vector3(s.x - p.x, 0, s.z - p.z)
            local hit = Game.Raycast(eye, mathT.Vector3Normalize(dir), 100, entity.id, false, RayType.General)
            local first = hit and hit.entity and hit.entity.name or "nothing"
            check("corpse: ray hits the corpse first", hit ~= nil and hit.entity ~= nil and hit.entity.id == corpse.id,
                first .. " trigger=" .. tostring(corpse.collider and corpse.collider.isTrigger))
            check("corpse: switch still off", not IsOn(current))
            corpseSpot = corpse.transform.position
            phase = "press"
            time = 0
        end
    elseif phase == "press" then
        if time > 0.1 and time < 0.14 then keys = "E"
        elseif time > 1.0 then
            check("corpse: switch on through the body", IsOn(current), current.sprite.northTextureFileName)
            local back = corpse.transform.position
            check("corpse: body back where it lay", mathT.Vector3Distance(back, corpseSpot) < 0.01,
                tostring(back.x) .. " " .. tostring(back.y) .. " " .. tostring(back.z))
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
