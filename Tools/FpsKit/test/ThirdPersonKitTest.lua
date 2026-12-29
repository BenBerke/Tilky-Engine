-- Test only, never shipped: the kit's Third Person Player and Third Person HUD.
-- Run: PT_PLAYER_PREFAB="Prefabs/Player/Third Person Player.prefab"
--      PT_PLACE="Prefabs/Enemies/Zombie.prefab@0,400;Prefabs/Hazards/Explosive Barrel.prefab@-300,500"
--      playtest <project.tilky> "Third Person Blank Base Level" <outDir> 4000 --lua ThirdPersonKitTest
-- Prints "TPKIT <check> PASS|FAIL ..." lines; the last one is "TPKIT done <passed>/<total>".

local req, passed, total = nil, 0, 0
local step, time = 1, 0
local zombie, barrel, pinned = nil, nil, nil
local known, shot = {}, nil

local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    Debug.LogWarning("TPKIT " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

local function Ask(keys, command) req.name = "BOT:" .. (keys or "") .. "|" .. (command or "") end
local function Feet() return entity.transform.position end
local function Body() return entity.flipbook.current end
local function Put(x, y, z, yaw, pitch)
    entity.transform.position = Vector3(x, y, z)
    entity.rigidbody.velocity = Vector3(0, 0, 0)
    entity.camera.yaw, entity.camera.pitch = yaw or 0, pitch or 0
end
-- Turns the camera until its middle is on `point`. The camera moves as it turns.
local function AimAt(point)
    for _ = 1, 20 do
        local way = point - entity.camera:GetEyePosition()
        entity.camera.yaw = math.deg(math.atan(way.x, way.z)) % 360
        entity.camera.pitch = math.deg(math.atan(way.y, math.sqrt(way.x * way.x + way.z * way.z)))
    end
end
local function Middle(e) return e.transform.position + Vector3(0, 28, 0) end
-- Heals the zombie and keeps it there, so only what is tested changes its health.
local before = 0
local function Pin(x, z)
    pinned = Vector3(x, 0, z)
    zombie.transform.position = pinned
    zombie.monsterAI.health = 5000
    before = 5000
end
local function Hurt() return before - zombie.monsterAI.health end
local function Hud(name) return Game.FindEntity(name) end
local function Icon() return Hud("Weapon Icon").uiSprite end

local steps = {
    { 1.2, nil, "", function()
        check("3rd person", entity.playerController.view == PlayerView.ThirdPerson)
        check("camera behind", entity.camera:GetEyePosition().z < Feet().z - 90, entity.camera:GetEyePosition().z - Feet().z)
        check("stands", Body() == "Idle", Body())
        check("no hands", Hud("Action View") == nil and Hud("Weapon View") == nil)
        local size = Hud("Weapon Sounds (No Picture)").uiTransform.resolvedSize
        check("weapon picture has no size", size.x == 0 and size.y == 0, size.x)
        check("pistol icon", Icon().isActive and Icon().textureIndex == "Sprites/Pickups/Pistol/A.png", Icon().textureIndex)
        check("status bar still there", Hud("Status Bar") ~= nil and Hud("Face") ~= nil)
        check("found the zombie and the barrel", zombie ~= nil and barrel ~= nil)
    end },
    { 0.4, nil, "|SHOT=tpk_idle" },

    -- What the crosshair is on is what a shot from the body hits, from many places and angles.
    { 0.1, function() pinned = Vector3(450, 0, 60) end, "" },
    { 0.1, function()
        local worst, tried = 0, 0
        for _, place in ipairs({ { 0, 500 }, { -350, 200 }, { 300, 850 }, { 460, 500 } }) do
            for yaw = 0, 345, 15 do
                for _, pitch in ipairs({ -40, -12, 0, 8, 30 }) do
                    Put(place[1], 0, place[2], yaw, pitch)
                    local eye = Aim.Eye(entity, true)
                    local target = entity.camera:Raycast(8000, true, RayType.General)
                    -- Closer than Aim.lua's nearest point it aims past it on purpose.
                    if target ~= nil and target.distance > 100 then
                        local lookYaw, lookPitch = Aim.Look(entity, eye, true)
                        local hit = Game.Raycast(eye, Aim.Direction(lookYaw, lookPitch), 8000, entity.id, true, RayType.General)
                        local off = hit and mathT.Vector3Distance(hit.position, target.position) or 9999
                        tried = tried + 1
                        worst = math.max(worst, off)
                    end
                end
            end
        end
        check("shots land on the crosshair", tried > 200 and worst < 3, "worst " .. worst .. " of " .. tried)
    end, "" },

    -- The pistol.
    { 0.3, function() Put(0, 0, 400) Pin(60, 560) AimAt(Middle(zombie)) end, "" },
    { 0.25, nil, "LCtrl", function() check("shows the shot", Body() == "Attack", Body()) end },
    { 0.3, nil, "LCtrl|SHOT=tpk_fire" },
    { 0.8, nil, "", function()
        check("pistol hits what it's aimed at", Hurt() > 0, Hurt())
        check("stands again", Body() == "Idle", Body())
    end },

    -- The fist and the kick reach from the body, not from the camera.
    { 1.4, function() Pin(0, 448) AimAt(Middle(zombie)) end, "1", function()
        check("no icon for the fist", not Icon().isActive)
    end },
    { 0.4, function() before = zombie.monsterAI.health end, "LCtrl", function() check("melee has no muzzle flash", Body() == "Melee", Body()) end },
    { 0.8, nil, "", function() check("fist reaches", Hurt() > 0, Hurt()) end },
    { 0.1, function() Pin(0, 460) AimAt(Middle(zombie)) end, "F" },
    { 0.7, nil, "", function() check("kick reaches", Hurt() > 0, Hurt()) end },
    { 0.1, function()
        Pin(450, 60)
        barrel.transform.position = Vector3(0, 0, 470)
        Put(0, 0, 400, 0, -10)
    end, "F" },
    { 0.4, nil, "", function() check("kick shoves a barrel", barrel.transform.position.z > 490, barrel.transform.position.z) end },
    { 0.1, function() barrel.transform.position = Vector3(-450, 0, 60) barrel.rigidbody.velocity = Vector3(0, 0, 0) end, "" },

    -- A rocket starts at the body.
    { 1.6, function()
        Put(0, 0, 300)
        Pin(80, 650)
        AimAt(Middle(zombie))
        Game.SetVariable("Rockets", 10)
        Game.SetVariable("HasRocketLauncher", 1)
    end, "", function() check("rocket launcher icon", Icon().textureIndex == "Sprites/Pickups/Rocket Launcher/A.png", Icon().textureIndex) end },
    { 0.1, function()
        AimAt(Middle(zombie))
        for _, e in ipairs(Game.GetEntities()) do known[e.id] = true end
        shot = "watch"
    end, "LCtrl" },
    { 1.4, nil, "", function()
        local ok = type(shot) ~= "string"
        check("rocket starts in front of the body", ok and shot.z > 300 and shot.z < 380 and math.abs(shot.x) < 30, ok and shot.z or "none")
        check("rocket hits what it's aimed at", Hurt() > 0, Hurt())
    end },

    -- A grenade leaves the body too.
    { 0.1, function()
        Pin(450, 60)
        Put(0, 0, 300)
        for _, e in ipairs(Game.GetEntities()) do known[e.id] = true end
        shot = "watch"
    end, "G" },
    { 0.5, nil, "|SHOT=tpk_grenade", function()
        local ok = type(shot) ~= "string"
        check("grenade starts in front of the body", ok and shot.z > 300 and shot.z < 380, ok and shot.z or "none")
    end },

    -- The Super Shotgun's reload still runs, for its sounds.
    { 1.6, function() Game.SetVariable("Shells", 20) Game.SetVariable("HasSuperShotgun", 1) end, "" },
    { 0.5, nil, "LCtrl", function()
        local file = Hud("Weapon Sounds (No Picture)").flipbook.flipbookFileName
        check("super shotgun frames run", tostring(file) == "Animations/Weapons/Super Shotgun Fire.fpk", file)
    end },
    { 1.6, nil, "" },

    -- Moving, pain, powerups, teleporting, dying.
    { 0.5, function() Put(-200, 0, 300) end, "W|SHOT=tpk_run", function() check("runs", Body() == "Run", Body()) end },
    { 0.5, function() Put(0, 0, 500) end, "D|SHOT=tpk_strafe" },
    { 0.15, function() Global.GodMode = false entity:GetScript("PlayerHealth"):TakeDamage(10) end, "", function()
        check("shows pain", Body() == "Pain", Body())
    end },
    { 0.4, function() Game.SetVariable("Invisible", 1) end, "|SHOT=tpk_invisible", function()
        check("body turns invisible", entity.shaderMask ~= 0 and entity.maskOnly, entity.shaderMask)
    end },
    { 0.3, function() Game.SetVariable("Invisible", 0) end, "", function() check("and back", entity.shaderMask == 0 and not entity.maskOnly) end },
    { 0.3, function() entity:GetScript("Teleported").OnTeleport(Vector3(0, 0, 200)) end, "W", function()
        local v = entity.rigidbody.velocity
        check("held after a teleport", math.abs(v.x) + math.abs(v.z) < 1, v.z)
        check("camera stays behind", entity.playerController.isActive and entity.camera:GetEyePosition().z < Feet().z - 60)
    end },
    { 0.8, nil, "W", function() check("walks on", entity.rigidbody.velocity.z > 100, entity.rigidbody.velocity.z) end },
    { 0.5, function() Put(300, 0, 60) end, "|SHOT=tpk_wall" },
    { 0.4, function() Put(0, 0, 400) entity:GetScript("PlayerHealth"):TakeDamage(5000) end, "", function() check("dies", Body() == "Death", Body()) end },
    -- The Death Screen pauses the game 1.2 seconds after dying.
    { 0.65, nil, "W|SHOT=tpk_dead", function()
        check("lies dead with a key held", Body() == "Dead", Body())
        check("camera still outside", mathT.Vector3Distance(entity.camera:GetEyePosition(), Feet()) > 90)
    end },
}

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Ask()
    Global.GodMode = true
end

local begun, keys, picture = false, "", nil
function Update()
    if zombie == nil then
        for _, e in ipairs(Game.GetEntities()) do
            if e.name == "Zombie" then zombie = e elseif e.name == "Explosive Barrel" then barrel = e end
        end
        if zombie ~= nil then Pin(450, 60) end
    end
    if pinned ~= nil then
        zombie.transform.position = pinned
        zombie.rigidbody.velocity = Vector3(0, 0, 0)
    end
    if shot == "watch" then
        for _, e in ipairs(Game.GetEntities()) do
            if not known[e.id] and (e:GetScript("Projectile").isValid or e:GetScript("Grenade").isValid) then shot = e.transform.position end
        end
    end

    local s = steps[step]
    if s == nil then return end
    if not begun then
        begun, time = true, 0
        if s[2] then s[2]() end
        local bar = string.find(s[3], "|", 1, true)
        keys = bar and string.sub(s[3], 1, bar - 1) or s[3]
        picture = bar and string.sub(s[3], bar + 1) or nil
        Ask(keys)
        return
    end
    time = time + GameTime.deltaTime
    if picture and time > s[1] * 0.8 then Ask(keys, picture) picture = nil end
    if time < s[1] then return end
    if s[4] then s[4]() end
    step, begun = step + 1, false
    if steps[step] == nil then
        Debug.LogWarning("TPKIT done " .. passed .. "/" .. total)
        Ask("", "DONE")
    end
end
