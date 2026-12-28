-- Test only, never shipped: the Player Controller's 3rd person view, facing and animations.
-- Needs the level ThirdPersonLevel.cpp makes, with this as its extra player script.
-- Run: playtest <project.tilky> "Third Person Test" <outDir> 3000 --lua ThirdPersonTest
-- Prints "TPTEST <check> PASS|FAIL ..." lines; the last one is "TPTEST done <passed>/<total>".

local req, passed, total = nil, 0, 0
local step, time = 1, 0

local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    Debug.LogWarning("TPTEST " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

local function Ask(keys, command) req.name = "BOT:" .. (keys or "") .. "|" .. (command or "") end
local function Player() return entity.playerController end
local function Eye() return entity.camera:GetEyePosition() end
local function Head() return entity.transform.position + Vector3(0, Player().eyeHeight + Player().cameraHeight, 0) end
local function Back() return mathT.Vector3Distance(Eye(), Head()) end
local function Speed() local v = entity.rigidbody.velocity return math.sqrt(v.x * v.x + v.z * v.z) end
local function BodyYaw()
    local f = entity.transform.forward
    return math.deg(math.atan2(f.x, f.z)) % 360
end
local function Off(a, b) return math.abs((a - b + 180) % 360 - 180) end
local function Shows(name) check("shows " .. name, entity.flipbook.current == name, entity.flipbook.current) end
local function Put(x, y, z, yaw, pitch)
    entity.transform.position = Vector3(x, y, z)
    entity.rigidbody.velocity = Vector3(0, 0, 0)
    entity.camera.yaw, entity.camera.pitch = yaw or 0, pitch or 0
end

-- { seconds, what to do first, the keys held, what to check at the end }
local steps = {
    { 0.6, function() Put(0, 0, -300) end, "", function()
        Shows("Idle")
        check("camera distance", math.abs(Back() - 128) < 1, Back())
        check("camera behind", Eye().z < entity.transform.position.z - 100, Eye().z)
    end },
    { 0.3, nil, "|SHOT=tp_idle" },
    { 0.4, nil, "W,LShift", function() Shows("Walk") end },
    { 0.5, nil, "W|SHOT=tp_run", function() Shows("Run") end },
    { 1.5, function() Put(0, 0, -300) end, "", function() Shows("Idle") end },
    { 0.4, nil, "LCtrl|SHOT=tp_crouch", function() Shows("Crouch") end },
    { 0.4, nil, "LCtrl,W", function() Shows("Crouch Walk") end },
    { 1.2, function() Put(0, 0, -300) end, "" },
    { 0.12, nil, "Space", function() Shows("Jump") end },
    { 0.2, nil, "", function() Shows("Fall") end },
    { 0.5, nil, "", function() Shows("Idle") end },
    { 0.1, nil, "E,W", function() Shows("Interact") end },
    { 0.2, nil, "W", function() Shows("Interact") end },
    { 0.4, nil, "W", function() Shows("Run") end },
    { 0.2, function() entity.flipbook:Play("Attack", true) end, "W,E", function() Shows("Attack") end },
    { 0.6, nil, "W", function() Shows("Run") end },

    -- Facing the camera.
    { 1.0, function() Put(0, 0, 0, 90) end, "" },
    { 0.4, nil, "A", function()
        check("faces the camera sidestepping", Off(BodyYaw(), 90) < 1, BodyYaw())
        check("steps left (-z)", entity.rigidbody.velocity.z < -100, entity.rigidbody.velocity.z)
    end },
    { 0.3, function() Put(0, 0, 0, 90) end, "|LOOK=10,0", function()
        check("body turned with the mouse", Off(BodyYaw(), 90) > 20 and Off(BodyYaw(), entity.camera.yaw) < 6, BodyYaw())
    end },

    -- Facing the movement: left of a view along +z is +x.
    { 1.0, function() Player().bodyFacing = PlayerBodyFacing.Movement end, "" },
    { 0.6, function() Put(0, 0, -100, 0) end, "A|SHOT=tp_left", function()
        check("faces left", Off(BodyYaw(), 90) < 1, BodyYaw())
        check("as fast sideways", math.abs(Speed() - Player().runningSpeed * (1 - math.exp(-3.445 * 0.6))) < 30, Speed())
    end },
    { 0.8, function() Put(0, 0, -100, 0) end, "S|SHOT=tp_towards", function() check("faces the camera walking back", Off(BodyYaw(), 180) < 1, BodyYaw()) end },
    { 0.3, function() Put(0, 0, 0, 0) end, "|LOOK=10,0", function() check("mouse circles a standing body", Off(BodyYaw(), 180) < 1, BodyYaw()) end },
    { 1.2, function() Put(0, 0, -300, 0) end, "W,D", function() check("diagonal isn't faster", Speed() < Player().runningSpeed + 1, Speed()) end },
    { 0.05, function() Player().bodyFacing = PlayerBodyFacing.Camera end, "" },

    -- Walls.
    { 0.6, function() Put(200, 0, -470, 0) end, "|SHOT=tp_wall", function()
        check("wall behind pulls it in", Back() < 45 and Eye().z > -512, Back())
        check("sees its player", Game.LineOfSight(Eye(), Head()))
    end },
    { 0.05, function() Put(200, 0, -300, 0) end, "", function() check("eases back out", Back() > 40 and Back() < 120, Back()) end },
    { 1.0, nil, "", function() check("all the way", math.abs(Back() - 128) < 2, Back()) end },
    { 0.5, function() Put(-430, 0, 0, 0) entity.camera.pitch = 89 end, "", function() check("stays above the floor", Eye().y > 0, Eye().y) end },
    { 0.5, function() Put(0, 0, 0, 0) entity.camera.pitch = -80 end, "", function() check("under the ceiling", Eye().y < 256 and Eye().y > 100, Eye().y) end },
    { 0.5, function() Put(0, 0, -800, 90) end, "|SHOT=tp_corridor", function() check("corridor", math.abs(Eye().x) < 48, Eye().x) end },
    { 0.6, function() Put(640, 0, 0, 90) end, "LCtrl|SHOT=tp_tunnel", function()
        check("tunnel", Eye().y < 40 and math.abs(Eye().z) < 32, Eye().y)
    end },

    -- The use ray and Camera:Raycast start at the player.
    { 0.6, function() Player().shoulderOffset = 24 Put(200, 0, 460, 0) end, "|SHOT=tp_switch", function()
        check("shoulder to the right", Eye().x < 200 - 20, Eye().x)
        local hit = entity.camera:Raycast(4000)
        check("ray from the player", hit ~= nil and hit.distance < 60, hit and hit.distance)
    end },
    { 0.3, function() Player().shoulderOffset = 0 entity.camera.pitch = -15 end, "E" },
    { 0.5, nil, "|SHOT=tp_switched", function()
        local plate = Game.FindEntity("Switch").sprite.northTextureFileName
        check("use pressed the switch", string.find(plate, " On.png", 1, true) ~= nil, plate)
    end },

    -- 1st person.
    { 0.5, function() Player().view = PlayerView.FirstPerson Put(0, 0, 0, 0) end, "|SHOT=tp_first", function()
        check("eye", mathT.Vector3Distance(Eye(), entity.transform.position + Vector3(0, 41, 0)) < 1, Eye().y)
        check("hides its body", Player().hideOwnBody)
    end },
    { 0.5, nil, "W", function() Shows("Run") end },
    { 0.3, function() Player().idleAnimation = "nope" Player().walkAnimation = "" end, "", function()
        check("animation names", Player().idleAnimation == "Idle" and Player().walkAnimation == "", Player().idleAnimation)
    end },
    { 0.4, function() Player().isActive = false end, "W", function() Shows("Idle") end },
}

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Ask()
end

local begun, keys, shot = false, "", nil
function Update()
    local s = steps[step]
    if s == nil then return end
    if not begun then
        begun, time = true, 0
        if s[2] then s[2]() end
        shot = nil
        local bar = string.find(s[3], "|", 1, true)
        keys = bar and string.sub(s[3], 1, bar - 1) or s[3]
        local command = bar and string.sub(s[3], bar + 1) or ""
        if string.sub(command, 1, 5) == "SHOT=" then shot, command = command, "" end
        Ask(keys, command)
        return
    end
    time = time + GameTime.deltaTime
    -- The picture shows the end of the step, not its first frame.
    if shot and time > s[1] * 0.7 then Ask(keys, shot) shot = nil end
    if time < s[1] then return end
    if s[4] then s[4]() end
    step, begun = step + 1, false
    if steps[step] == nil then
        Debug.LogWarning("TPTEST done " .. passed .. "/" .. total)
        Ask("", "DONE")
    end
end
