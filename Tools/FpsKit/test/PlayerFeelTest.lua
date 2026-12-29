-- Test only, never shipped: the Player Controller's jump, crouch and view effect fields.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 6000 --lua PlayerFeelTest
-- Prints "PFTEST <check> PASS|FAIL ..." lines; the last one is "PFTEST done <passed>/<total>".

local req, pc, body, cam
local results = {}
local home, homeYaw, sector, floorY, ceiling, baseSpeed
local index, frame = 1, 0
local m = {}          -- what the running step measured

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("PFTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    table.insert(results, ok and true or false)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function near(a, b, slack) return math.abs(a - b) <= slack end
local function dot(a, b) return a.x * b.x + a.y * b.y + a.z * b.z end

-- The drawn view, read back through the screen: roll and pitch away from the aim, and the fov.
local function View()
    local _, mid = cam:ScreenToRay(0.5, 0.5)
    local _, top = cam:ScreenToRay(0.5, 0)
    local yaw = math.rad(cam.yaw)
    local right = Vector3(-math.cos(yaw), 0, math.sin(yaw))
    local up = top - mid * dot(top, mid)
    local length = math.sqrt(dot(up, up))
    return {
        roll = math.deg(math.asin(dot(up, right) / length)),
        pitch = math.deg(math.asin(mid.y)) - cam.pitch,
        fov = 2 * math.deg(math.acos(math.min(1, dot(top, mid)))),
    }
end

local function Reset()
    for _, name in ipairs({ "strafeTilt", "turnTilt", "sideBob", "fallTilt", "fallSway", "landingKick", "runFov",
                            "canCrouch", "toggleCrouch", "variableJumpHeight", "viewBob", "alwaysRun" }) do pc[name] = false end
    pc.airJumps = 0
    pc.speed = baseSpeed
    pc.crouchTime = 0.17
    sector:GetFloor(1).ceilingHeight = 5000
    entity.transform.position = home
    body:Stop()
    cam.yaw, cam.pitch = homeYaw, 0
    m = { maxY = -1e9, maxRoll = -1e9, minRoll = 1e9, maxPitch = -1e9, minPitch = 1e9, maxFov = 0 }
end

local function Track()
    local v = View()
    m.view = v
    m.maxY = math.max(m.maxY, entity.transform.position.y - floorY)
    m.maxRoll, m.minRoll = math.max(m.maxRoll, v.roll), math.min(m.minRoll, v.roll)
    m.maxPitch, m.minPitch = math.max(m.maxPitch, v.pitch), math.min(m.minPitch, v.pitch)
    m.maxFov = math.max(m.maxFov, v.fov)
end

local function Lift(height) entity.transform.position = home + Vector3(0, height, 0) end
local function Rise() return entity.transform.position.y - floorY end
-- Is there anything of the player's at this height? A ray across the body.
local function BodyAt(height)
    local from = entity.transform.position + Vector3(0, height, 0)
    local hit = Game.Raycast(from + Vector3(60, 0, 0), Vector3(-1, 0, 0), 60, -1, true, RayType.General)
    return hit ~= nil and hit.entity ~= nil and hit.entity.id == entity.id
end

local strafeHeld, header

-- { name, frames, setup(), keys(frame) -> keys[, commands], finish() }
local steps = {
    { "off", 40, function() end, function(f) return f < 20 and "W,D" or "" end, function()
        check("everything off: no roll, pitch or fov", m.maxRoll < 0.02 and m.minRoll > -0.02 and m.maxPitch < 0.02 and m.minPitch > -0.02 and near(m.maxFov, cam.fov, 0.05),
            m.maxRoll .. " " .. m.minPitch .. " " .. m.maxFov)
    end },
    { "strafe right", 30, function() pc.strafeTilt = true pc.strafeTiltAmount = 5 end, function() return "D" end, function()
        check("strafing right leans right", m.view.roll > 2.5 and m.view.roll <= 5.01, m.view.roll)
        check("the aim stays level", cam.pitch == 0 and cam.yaw == homeYaw and near(cam.forward.y, 0, 1e-4))
    end },
    { "strafe left", 30, function() pc.strafeTilt = true pc.strafeTiltAmount = 5 end, function() return "A" end, function()
        check("strafing left leans left", m.view.roll < -2.5 and m.view.roll >= -5.01, m.view.roll)
    end },
    { "strafe let go", 120, function() pc.strafeTilt = true end, function(f) return f < 20 and "A" or "" end, function()
        check("the lean goes away after stopping", near(m.view.roll, 0, 0.05), m.view.roll)
    end },
    { "turn", 30, function() pc.turnTilt = true pc.turnTiltAmount = 4 pc.sensitivityX = 0.5 end, function() return "", "LOOK=6,0" end, function()
        -- 6 units * 0.5 degrees * 60 frames = 180 degrees a second: half of full.
        check("turning right leans right, by the turn rate", near(m.view.roll, 2, 0.2), m.view.roll)
    end },
    { "fall tilt", 90, function() pc.fallTilt = true pc.fallTiltAmount = 10 Lift(900) end, function() return "" end, function()
        check("falling tips the view down", m.minPitch < -7 and m.minPitch >= -10.01, m.minPitch)
        check("fall tilt leaves the aim alone", cam.pitch == 0)
    end },
    { "jump tilt", 12, function() pc.fallTilt = true pc.fallTiltAmount = 10 end, function(f) return f < 3 and "Space" or "" end, function()
        check("rising tips the view up", m.maxPitch > 1, m.maxPitch)
    end },
    { "fall sway", 70, function() pc.fallSway = true pc.fallSwayAmount = 6 Lift(900) end, function() return "" end, function()
        check("falling sways both ways", m.maxRoll > 0.5 and m.minRoll < -0.5 and m.maxRoll <= 6.01, m.minRoll .. ".." .. m.maxRoll)
    end },
    { "landing kick", 120, function() pc.landingKick = true pc.landingKickAmount = 6 Lift(300) end, function() return "" end, function()
        -- 300 down is past 600 units a second: the full amount.
        check("a hard landing nods by the amount", near(m.minPitch, -6, 0.3), m.minPitch)
        check("the nod never overshoots upward and settles", m.maxPitch < 0.02 and near(m.view.pitch, 0, 0.05), m.maxPitch)
    end },
    { "soft landing", 60, function() pc.landingKick = true Lift(1) end, function() return "" end, function()
        check("a tiny drop doesn't nod", m.minPitch > -0.05, m.minPitch)
    end },
    { "run fov", 40, function() pc.runFov = true pc.runFovAmount = 12 end, function() return "W,LShift" end, function()
        check("running widens the view", m.maxFov > cam.fov + 4 and m.maxFov <= cam.fov + 12.05, m.maxFov .. " from " .. cam.fov)
    end },
    { "settle", 10, function() end, function() return "" end, function() end },
    { "walk fov", 30, function() pc.runFov = true end, function() return "W" end, function()
        check("walking doesn't", near(m.maxFov, cam.fov, 0.05), m.maxFov)
    end },
    { "jump", 60, function() end, function(f) return f < 40 and "Space" or "" end, function()
        m.full = m.maxY
        check("plain jump height", near(m.maxY, 32, 4), m.maxY)
    end },
    { "no air jump", 60, function() end, function(f) return (f < 3 or (f > 12 and f < 15)) and "Space" or "" end, function()
        check("no second jump by default", m.maxY < 36, m.maxY)
    end },
    { "air jump", 80, function() pc.airJumps = 1 pc.airJumpPower = 280 end,
      function(f) return (f < 3 or (f > 12 and f < 15) or (f > 24 and f < 27)) and "Space" or "" end, function()
        check("one air jump, not two", m.maxY > 45 and m.maxY < 68, m.maxY)
    end },
    { "short jump", 60, function() pc.variableJumpHeight = true pc.shortJumpMultiplier = 0.3 end, function(f) return f < 3 and "Space" or "" end, function()
        check("letting go early jumps lower", m.maxY > 5 and m.maxY < 24, m.maxY)
    end },
    { "held jump", 60, function() pc.variableJumpHeight = true end, function(f) return f < 40 and "Space" or "" end, function()
        check("holding jumps full height", near(m.maxY, 32, 4), m.maxY)
    end },
    { "crouch off", 20, function() end, function() return "LCtrl" end, function()
        check("crouch key does nothing by default", not pc.isCrouching and near(cam:GetEyePosition().y - floorY, pc.eyeHeight, 0.1))
    end },
    { "crouch", 30, function() pc.canCrouch = true end, function() return "LCtrl" end, function()
        check("crouched eye height", pc.isCrouching and near(cam:GetEyePosition().y - floorY, pc.eyeHeight * 0.5, 0.1), cam:GetEyePosition().y - floorY)
        check("crouched feet on the floor", near(Rise(), 0, 0.1), Rise())
        check("collider is shorter", BodyAt(20) and not BodyAt(45), tostring(BodyAt(20)) .. " " .. tostring(BodyAt(45)))
        check("collider.scale is untouched", entity.collider.scale.y > 50, entity.collider.scale.y)
        sector:GetFloor(1).ceilingHeight = floorY + 40
        m.keep = true
    end },
    { "low ceiling", 40, nil, function() return "" end, function()
        check("stays down under a low ceiling", pc.isCrouching and near(Rise(), 0, 0.1) and not BodyAt(45), cam:GetEyePosition().y - floorY)
        sector:GetFloor(1).ceilingHeight = 5000
        m.keep = true
    end },
    { "room again", 30, nil, function() return "" end, function()
        check("stands up once there is room", not pc.isCrouching and BodyAt(45) and near(cam:GetEyePosition().y - floorY, pc.eyeHeight, 0.1))
    end },
    { "crouch walk", 90, function() pc.canCrouch = true pc.speed = 100 pc.crouchSpeed = 50 end, function() return "LCtrl,W" end, function()
        local v = body.velocity
        local speed = math.sqrt(v.x * v.x + v.z * v.z)
        check("moves at Crouch Speed", near(speed, 50, 3), speed)
    end },
    { "settle", 30, function() end, function() return "" end, function() end },
    { "toggle", 40, function() pc.canCrouch = true pc.toggleCrouch = true end, function(f) return f < 3 and "LCtrl" or "" end, function()
        check("toggle: one press stays down", pc.isCrouching)
        m.keep = true
    end },
    { "toggle back", 40, nil, function(f) return f < 3 and "LCtrl" or "" end, function()
        check("toggle: the next stands up", not pc.isCrouching)
    end },
    { "side bob", 60, function() pc.sideBob = true pc.sideBobAmount = 6 end, function() return "W", "SHOT=sidebob" end, function()
        check("side bob doesn't move the eye scripts use", near(cam:GetEyePosition().x, entity.transform.position.x, 0.001))
    end },
    { "shot level", 20, function() end, function(f) return "", f == 10 and "SHOT=level" or "" end, function() end },
    { "shot lean", 40, function() pc.strafeTilt = true pc.strafeTiltAmount = 15 end, function(f) return "D", f == 30 and "SHOT=lean" or "" end, function() end },
    { "header", 30, function() pc.canCrouch = true if header then sector:GetFloor(1).ceilingHeight = ceiling end end, function() return "LCtrl" end, function()
        m.keep = true
        if not header then return end
        header.sector:GetFloor(1).ceilingHeight = floorY + 40
        entity.transform.position = header.spot
        body:Stop()
    end },
    { "under header", 30, nil, function() return "" end, function()
        if not header then check("found a doorway", false) return end
        local p = entity.transform.position
        check("stays down with a door frame overhead", pc.isCrouching and near(p.x, header.spot.x, 0.5) and near(p.z, header.spot.z, 0.5),
            p.x - header.spot.x .. " " .. p.z - header.spot.z)
        header.sector:GetFloor(1).ceilingHeight = header.ceiling
        m.keep = true
    end },
    { "header gone", 30, nil, function() return "" end, function()
        check("stands up when the frame lifts", not pc.isCrouching)
    end },
}

-- Another sector with the same floor next to this one, and a spot on this side, 5 from its edge.
local function FindHeader()
    for angle = 0, 350, 5 do
        local d = Vector3(math.cos(math.rad(angle)), 0, math.sin(math.rad(angle)))
        local clear = Game.Raycast(home + Vector3(0, 30, 0), d, 2000, entity.id, false, RayType.General)
        local reach = clear and clear.distance or 2000
        for s = 10, reach - 40, 1 do
            local other = Game.GetSectorAt(home + d * s)
            if other ~= nil and other.id ~= sector.id then
                if near(other:GetFloorHeightAt(home + d * s, 1), floorY, 0.5) and other.floorCount == 1 then
                    return { sector = other, spot = home + d * (s - 5), ceiling = other:GetFloor(1).ceilingHeight }
                end
                break
            end
        end
    end
end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Game.SetVariable("Health", 100000)
    pc, body, cam = entity.playerController, entity.rigidbody, entity.camera
end

local ready = 0
function Update()
    ready = ready + 1
    if ready < 30 then return end

    if ready == 30 then
        for _, e in ipairs(Game.GetEntities()) do
            if e.id ~= entity.id and e.id ~= req.id and e.collider ~= nil and e.collider.isValid then e:Destroy() end
        end
        home, homeYaw, baseSpeed = entity.transform.position, cam.yaw, pc.speed
        sector = Game.GetSectorAt(home)
        floorY = sector:GetFloorHeightAt(home, 1)
        ceiling = sector:GetFloor(1).ceilingHeight
        header = FindHeader()
        log("start", home.x, home.y, home.z, "floor", floorY, "ceiling", ceiling, "doorway", header ~= nil)
        check("defaults", pc.airJumps == 0 and not pc.canCrouch and not pc.strafeTilt and not pc.runFov and pc.fullFallSpeed == 600 and pc.crouchTime > 0.16)
        return
    end

    local step = steps[index]
    if step == nil then
        local passed = 0
        for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
        log("done", passed .. "/" .. #results)
        req.name = "BOT:|DONE"
        return
    end

    if frame == 0 then
        if not m.keep then Reset() end
        m.keep = false
        if step[3] then step[3]() end
    end
    frame = frame + 1
    if frame > 1 then Track() end

    if frame > step[2] then
        step[5]()
        index, frame = index + 1, 0
        req.name = "BOT:|"
        return
    end

    local keys, commands = step[4](frame)
    req.name = "BOT:" .. keys .. "|" .. (commands or "")
end
