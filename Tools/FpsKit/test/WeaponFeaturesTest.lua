-- Test only, never shipped: reloading, charging, alternate fire and aiming (Weapon.lua).
-- Run: PT_PLACE="Prefabs/Enemies/Pain Lord.prefab@0,300" playtest <project.tilky> "Blank Base Level" <outDir> 6000 --lua WeaponFeaturesTest
-- With the Modern Player: PT_PLAYER_PREFAB="Extras/Prefabs/Player/Modern Player.prefab" too, on "Extras Gallery".
-- Prints "FEATURES <check> PASS|FAIL ..." lines; the last one is "FEATURES done <passed>/<total>".

local req
local passed, total = 0, 0
local thread, wake, clock = nil, 0, 0
local shots = {}            -- what every shot was: weapon, power, spreadShare (Global.FeatureShots: a class has its own locals)
local hits = {}             -- the damage of every hit on something else
local var, set = Game.GetVariable, Game.SetVariable

class SpyBullets inherits BulletAttack
    override function Fire(eye)
        table.insert(Global.FeatureShots, { weapon = self.weapon.entity.name, power = self.power, spread = self.spreadShare })
        return super.Fire(eye)
    end
end

local function check(name, ok, detail)
    total += 1
    if ok then passed += 1 end
    Debug.LogWarning("FEATURES " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail == nil and "" or detail))
end
local function near(a, b, slack) return math.abs(a - b) <= (slack or 0.001) end
local function wait(seconds)
    wake = clock + seconds
    coroutine.yield()
end
local function keys(list, commands) req.name = "BOT:" .. (list or "") .. "|" .. (commands or "") end
local function hold(list, seconds)
    keys(list)
    wait(seconds)
    keys("")
end
local function weapon(name)
    for _, e in ipairs(Game.FindEntities(name)) do
        local script = e:GetScript("Weapon")
        if script.isValid then return script end
    end
end
local function pick(script, key)
    for _ = 1, 4 do
        if not script:IsDown() then return end -- not IsReady: it may be reloading
        hold(key, 0.06)
        wait(1.2)
    end
    check("weapon came up", not script:IsDown(), key)
end

local function Test()
    wait(1.2)
    -- Not in Start: DamageRules.lua sets it there.
    local deal = Global.ApplyDamage
    Global.ApplyDamage = function(target, amount, attacker, how)
        if target.id ~= entity.id then table.insert(hits, amount) end
        if deal ~= nil and target.id ~= entity.id then return deal(target, amount, attacker, how) end
    end
    local holder = entity:GetScript("WeaponHolder")
    local modern = not holder.isValid
    local controller, camera = entity.playerController, entity.camera
    Game.FindEntity("Pain Lord").monsterAI.health = 100000
    local pistol, shotgun, rocket = weapon("Pistol"), weapon("Shotgun"), weapon("Rocket Launcher")
    set("HasShotgun", 1)
    set("HasRocketLauncher", 1)
    wait(2.5)
    set("Bullets", 50); set("Shells", 20); set("Rockets", 20)
    for _ = 1, 3 do if pistol:IsReady() then break end; hold("2", 0.06); wait(1.2) end
    pick(pistol, "2")

    -- Off by default.
    check("no spare number", var("SpareAmmo") == -1 and var("CurrentAmmo") == 50, var("SpareAmmo"))
    hold("Fire", 0.1); wait(0.8)
    check("a plain shot", var("Bullets") == 49 and #shots == 1 and shots[1].power == 1 and shots[1].spread == 1, var("Bullets"))
    hold("R", 0.1); wait(0.1)
    check("nothing to reload", pistol:IsReady())
    local fov = camera.fov
    Global.FeaturesFov = fov
    hold("AltFire", 0.5)
    check("right button does nothing", #shots == 1 and camera.fov == fov)
    keys("Fire,LCtrl", "SHOT=wf_plain"); wait(0.1); keys(""); wait(0.8)
    check("fires with both held", #shots == 2)
    hold("LCtrl", 0.3); wait(0.3)
    check("Left Ctrl alone doesn't fire", #shots == 2)

    -- Reloading.
    set("Bullets", 20)
    pistol.magazineSize = 8
    wait(0.1)
    check("starts loaded", var("CurrentAmmo") == 8 and var("SpareAmmo") == 12, var("CurrentAmmo") .. "/" .. var("SpareAmmo"))
    hold("Fire", 1.0); wait(0.5)
    local fired = 20 - var("Bullets")
    check("fires from the magazine", fired >= 2 and var("CurrentAmmo") == 8 - fired and var("SpareAmmo") == 12, fired)
    keys("", "SHOT=wf_magazine"); wait(0.1)
    hold("R", 0.05); wait(0.6)
    keys("", "SHOT=wf_reloading"); wait(0.05)
    check("reload takes time", var("CurrentAmmo") == 8 - fired and not pistol:IsReady())
    hold("Fire", 0.2)
    check("can't fire while reloading", var("Bullets") == 20 - fired)
    wait(0.8)
    check("reloaded", var("CurrentAmmo") == 8 and var("SpareAmmo") == 12 - fired and pistol:IsReady() and var("Bullets") == 20 - fired, var("CurrentAmmo"))
    hold("R", 0.05); wait(0.1)
    check("a full magazine doesn't reload", pistol:IsReady())
    hold("Fire", 0.05); wait(0.6)
    hold("R", 0.05); wait(0.3); hold("3", 0.05); wait(1.6)
    check("changing weapon", shotgun:IsReady())
    pick(pistol, "2")
    check("an unfinished reload is lost", var("CurrentAmmo") == 7, var("CurrentAmmo"))
    hold("R", 0.05); wait(0.2); hold("F", 0.05); wait(1.05)
    check("a kick holds the reload up", not pistol:IsReady())
    wait(0.8)
    check("then it finishes", pistol:IsReady() and var("CurrentAmmo") == 8, var("CurrentAmmo"))
    keys("Fire")
    local reloads, was = 0, true
    for _ = 1, 200 do
        wait(0.1)
        local empty = var("CurrentAmmo") == 0
        if empty and not was then reloads += 1 end
        was = empty
        if shotgun:IsReady() or rocket:IsReady() then break end
    end
    keys("")
    check("holding fire uses every bullet", var("Bullets") == 0 and reloads >= 2, var("Bullets") .. " left, emptied " .. reloads)
    wait(1.5)
    check("then another weapon comes up", not pistol:IsReady() and var("SpareAmmo") == -1, var("SpareAmmo"))
    set("Bullets", 5)
    pick(pistol, "2")
    wait(2)
    check("a last few bullets", var("CurrentAmmo") == 5 and var("SpareAmmo") == 0, var("CurrentAmmo") .. "/" .. var("SpareAmmo"))
    pistol.magazineSize = 0
    set("Bullets", 50)

    -- Charging.
    pistol.chargeTime = 1
    wait(0.1)
    local before = #shots
    hold("Fire", 0.05); wait(0.6)
    check("a tap fires", #shots == before + 1 and shots[#shots].power < 1.3, shots[#shots].power)
    keys("Fire"); wait(1.3)
    check("holding doesn't", #shots == before + 1)
    keys(""); wait(0.6)
    check("letting go does, at full charge", #shots == before + 2 and near(shots[#shots].power, 3), shots[#shots].power)
    hold("Fire", 0.5); wait(0.6)
    check("half a charge", near(shots[#shots].power, 2, 0.15), shots[#shots].power)
    before = #shots
    keys("Fire"); wait(0.5); keys("Fire,F"); wait(0.1); keys(""); wait(0.9)
    check("a kick cancels it", #shots == before, #shots - before)
    keys("Fire"); wait(0.5); keys("Fire,3"); wait(0.05); keys(""); wait(1.5)
    check("changing weapon cancels it", #shots == before)
    pistol.chargeTime = 0

    -- A charged rocket: its explosion is stronger too.
    pick(rocket, "5")
    rocket.chargeTime = 0.5
    rocket.chargeDamage = 4
    local target = Game.FindEntity("Pain Lord")
    hits = {}
    camera.pitch = 0
    set("Health", 100)
    local rockets = var("Rockets")
    keys("Fire"); wait(0.8)
    -- Only now, or it walks away while the rocket charges. On the crosshair: in 3rd person the camera looks past the player's shoulder.
    local back = Aim.IsThirdPerson(entity)
    local spot = (back and camera:GetEyePosition() or entity.transform.position) + Aim.Direction(camera.yaw, 0) * (back and 350 or 200)
    target.transform.position = Vector3(spot.x, entity.transform.position.y, spot.z)
    keys(""); wait(2)
    local most = 0
    for _, amount in ipairs(hits) do most = math.max(most, amount) end
    check("a charged rocket hits harder", most > 160, most .. " in " .. #hits .. " hits, rockets " .. rockets .. " to " .. var("Rockets"))
    rocket.chargeTime = 0

    -- Alternate fire: the super shotgun's shot, on the shotgun.
    if not modern then
        local super = nil
        for i = 1, 12 do
            local prefab = holder["weapon" .. i]
            if prefab ~= nil and prefab.name == "Super Shotgun" then super = prefab end
        end
        shotgun.altFire = super
        shotgun:SetOwner(entity)
        shotgun.magazineSize = 3
        set("Shells", 20)
        pick(shotgun, "3")
        before = #shots
        hold("AltFire", 0.1)
        keys("", "SHOT=wf_alt"); wait(1.9)
        check("alternate fire", #shots == before + 1 and shots[#shots].weapon == "Super Shotgun" and var("Shells") == 18, shots[#shots].weapon .. " " .. var("Shells"))
        check("from the same magazine", var("CurrentAmmo") == 1, var("CurrentAmmo"))
        hold("LCtrl", 0.1); wait(1.7)
        check("reloads when there's too little", #shots == before + 1 and var("CurrentAmmo") == 3, var("CurrentAmmo"))
        hold("Fire", 0.1); wait(1.3)
        check("normal fire still works", #shots == before + 2 and shots[#shots].weapon == "Shotgun" and var("Shells") == 17, shots[#shots].weapon)
        hold("LCtrl", 0.1); wait(1.9)
        check("Left Ctrl is alternate fire too", #shots == before + 3 and shots[#shots].weapon == "Super Shotgun")
    end

    -- Aiming.
    pick(pistol, "2")
    pistol.aimZoom = 2
    pistol.aimSpread = 0.25
    local speed, sensitivity = controller.speed, controller.sensitivityX
    keys("AltFire"); wait(0.4)
    local closer = math.deg(2 * math.atan(math.tan(math.rad(fov) / 2) / 2))
    check("aiming zooms in", near(camera.fov, closer, 0.01), fov .. " -> " .. camera.fov)
    check("and slows down", near(controller.speed, speed * 0.6, 0.01) and near(controller.sensitivityX, sensitivity / 2, 0.0001))
    keys("AltFire,Fire", "SHOT=wf_aim"); wait(0.1); keys("AltFire"); wait(0.6)
    check("shoots straighter", near(shots[#shots].spread, 0.25), shots[#shots].spread)
    keys("AltFire,3"); wait(0.05); keys(""); wait(1.5)
    check("changing weapon stops it", camera.fov == fov and controller.speed == speed and controller.sensitivityX == sensitivity, camera.fov)
    pick(pistol, "2")
    keys("AltFire"); wait(0.4)
    Game.SaveGame("featurestest", "Test")
    wait(0.4)
    check("still aiming", camera.fov < fov)
    keys(""); wait(0.4)
    check("letting go stops it", camera.fov == fov and controller.speed == speed)
    keys("AltFire"); wait(0.3)
    set("Health", 0)
    wait(1)
    check("dying stops it", camera.fov == fov, camera.fov)

    Game.LoadGame("featurestest")
    wait(100)
end

-- The saved game was made while aiming: letting go must still put the view back.
local loadedAt = nil
function OnLoadGame() loadedAt = clock end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    req.name = "BOT:|"
    set("Health", 100)
    Global.FeatureShots = shots
    Attack.kinds.Bullets = function() return new SpyBullets() end
    thread = coroutine.create(Test)
end

function Update()
    clock += GameTime.unscaledDeltaTime
    if loadedAt ~= nil then
        keys("")
        if clock > loadedAt + 1 then
            check("a game saved while aiming", near(entity.camera.fov, Global.FeaturesFov or 90), entity.camera.fov)
            Debug.LogWarning("FEATURES done " .. passed .. "/" .. total)
            Game.DeleteSaveGame("featurestest")
            keys("", "DONE")
            loadedAt = 1e9
        end
        return
    end
    if clock < wake or thread == nil or coroutine.status(thread) == "dead" then return end
    local ok, message = coroutine.resume(thread)
    if not ok then
        check("test script", false, message)
        thread = nil
        req.name = "BOT:|DONE"
    end
end
