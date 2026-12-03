-- Test only, never shipped: fires a rocket while pressed against a wall and checks it
-- explodes on the player's side (the player takes splash damage and is pushed back),
-- not behind the wall.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 2000 --rocketwall
-- Prints "ROCKETTEST <check> PASS|FAIL ..." lines; the last one is "ROCKETTEST done <passed>/<total>".

local req
local time = 0
local phase = "find"
local wallDir = nil
local healthBefore = 0
local posBefore = nil
local firedAt = 0
local results = {}

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("ROCKETTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    table.insert(results, ok)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Eye() return entity.camera:GetEyePosition() end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Game.SetVariable("HasRocketLauncher", 1)
    Game.SetVariable("Rockets", 50)
end

-- A plain wall (no entity) in reach, straight ahead at some yaw.
local function FindWall()
    for yaw = 0, 350, 10 do
        local r = mathT.DegToRad(yaw)
        local dir = Vector3(math.sin(r), 0, math.cos(r))
        local hit = Game.Raycast(Eye(), dir, 300, entity.id, true, RayType.Bullet)
        if hit ~= nil and hit.entity == nil and hit.distance > 40 then return yaw, dir, hit end
    end
end

function Update()
    local dt = GameTime.deltaTime
    time = time + dt
    local keys = ""

    if phase == "find" and time > 0.5 then
        local yaw, dir, hit = FindWall()
        if yaw == nil then
            check("found a wall", false)
            phase = "end"
        else
            -- Hug it: the body's edge (radius 16) just off the wall.
            local move = hit.distance - 16.5
            entity.transform.position = entity.transform.position + dir * move
            entity.camera.yaw = yaw
            entity.camera.pitch = 0
            entity.rigidbody:Stop()
            wallDir = dir
            log("hugging wall at yaw", yaw, "moved", move)
            phase = "settle"
            time = 0
        end
    elseif phase == "settle" then
        -- Slot 5 is the rocket launcher; then give it time to come up.
        if time > 0.2 and time < 0.3 then keys = "5" end
        if time > 2.5 then
            local hit = Game.Raycast(Eye(), wallDir, 100, entity.id, true, RayType.Bullet)
            log("wall now", hit and hit.distance or "none", "ahead of the eye; weapon", Game.GetVariable("CurrentAmmo"))
            healthBefore = Game.GetVariable("Health")
            posBefore = entity.transform.position
            phase = "fire"
            time = 0
        end
    elseif phase == "fire" then
        if time < 0.3 then keys = "LCtrl" end
        if time > 1.0 then
            local health = Game.GetVariable("Health")
            local pos = entity.transform.position
            local pushed = (posBefore - pos)
            local back = pushed.x * wallDir.x + pushed.z * wallDir.z
            log("health", healthBefore, "->", health, "pushed back", back, "rockets left", Game.GetVariable("Rockets"))
            check("rocket fired", Game.GetVariable("Rockets") < 50)
            check("blast hurt the player (on this side of the wall)", health < healthBefore,
                  healthBefore .. " -> " .. health)
            check("blast pushed the player away from the wall", back > 4, tostring(back))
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
