-- Test only, never shipped: checks weapon switching runs at Doom's speed.
-- Doom lowers and raises 6 pixels a tic over 96 pixels: 16 tics (0.457 s) down and
-- 16 up. A switch asked for during a shot waits for the shot to end, and dying drops
-- the weapon at once.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 2000 --weaponswitch
-- Prints "SWITCHTEST <check> PASS|FAIL ..." lines; the last one is "SWITCHTEST done <passed>/<total>".

local DOWN = 16 / 35   -- Doom: 96 pixels at 6 a tic
local SLACK = 0.04     -- the harness runs 60 frames a second

local req
local time = 0
local phase = "setup"
local results = {}
local pistol, shotgun, first, firstName
local downAt, readyAt, shellsBefore

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("SWITCHTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    table.insert(results, ok)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function near(value, expected) return value ~= nil and math.abs(value - expected) <= SLACK end

local function WeaponScript(name)
    -- The gallery's pickups share the weapons' names.
    for _, e in ipairs(Game.FindEntities(name)) do
        local s = e:GetScript("Weapon")
        if s.isValid then return s end
    end
    return nil
end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Game.SetVariable("HasPistol", 1)
    Game.SetVariable("Bullets", 50)
    Game.SetVariable("HasShotgun", 0)
    Game.SetVariable("HasSuperShotgun", 0)
    Game.SetVariable("Shells", 0)
    Game.SetVariable("Health", 100000) -- nothing in the gallery may kill the player early
end

function Update()
    time = time + GameTime.deltaTime
    local keys = ""

    if phase == "setup" then
        pistol, shotgun = WeaponScript("Pistol"), WeaponScript("Shotgun")
        first = nil
        for _, e in ipairs(Game.GetEntities()) do
            local s = e:GetScript("Weapon")
            if s.isValid and s:IsReady() then first, firstName = s, e.name end
        end
        if time > 5 then
            local names = {}
            for _, e in ipairs(Game.GetEntities()) do
                local s = e:GetScript("Weapon")
                if s.isValid then
                    table.insert(names, e.name .. "(down " .. tostring(s:IsDown()) .. " ready " .. tostring(s:IsReady())
                                 .. " owned " .. tostring(s.ownedVariable) .. "=" .. tostring(Game.GetVariable(s.ownedVariable)) .. ")")
                end
            end
            check("found the Pistol and Shotgun", false, "weapons: " .. table.concat(names, ", ")
                  .. " pistol ready " .. tostring(pistol ~= nil and pistol:IsReady()))
            phase = "end"
        elseif pistol ~= nil and shotgun ~= nil and first ~= nil and time > 1 then
            log("starting from", firstName)
            -- Picking up a new gun switches to it, as in Doom.
            Game.SetVariable("Shells", 20)
            Game.SetVariable("HasShotgun", 1)
            phase = "switch"
            time = 0
        end
    elseif phase == "switch" then
        if downAt == nil and first:IsDown() then downAt = time end
        if readyAt == nil and shotgun:IsReady() then readyAt = time end
        if readyAt ~= nil then
            check("old weapon down after 16 tics (0.457 s)", near(downAt, DOWN), tostring(downAt))
            check("new weapon up after 32 tics (0.914 s)", near(readyAt, 2 * DOWN), tostring(readyAt))
            shellsBefore = Game.GetVariable("Shells")
            downAt = nil
            phase = "midshot"
            time = 0
        elseif time > 3 then
            check("switch finished", false, "down " .. tostring(downAt) .. " ready " .. tostring(readyAt))
            phase = "end"
        end
    elseif phase == "midshot" then
        -- Fire one shell, then ask for the pistol while the shotgun is still pumping.
        if time < 0.05 then keys = "Fire" end
        if time > 0.15 and time < 0.2 then keys = "2" end
        if downAt == nil and shotgun:IsDown() then downAt = time end
        if downAt ~= nil or time > 4 then
            local fireTime = shotgun.fireTime
            check("one shot only", shellsBefore - Game.GetVariable("Shells") == 1,
                  shellsBefore .. " -> " .. Game.GetVariable("Shells"))
            -- The shot starts on the second frame (a mouse button takes one more than a key), so the shotgun goes down a shot plus 16 tics later.
            check("switch asked mid-shot waits for the shot (fireTime + 0.457 s)",
                  near(downAt, fireTime + DOWN + 2 / 60), tostring(downAt) .. " expected " .. (fireTime + DOWN))
            phase = "toPistol"
            time = 0
        end
    elseif phase == "toPistol" then
        if pistol:IsReady() then
            -- Fire, then die in the middle of the shot: the pistol drops at once.
            phase = "death"
            time = 0
            downAt = nil
        elseif time > 3 then
            check("pistol came back up", false)
            phase = "end"
        end
    elseif phase == "death" then
        if time < 0.05 then keys = "Fire" end
        if time >= 0.1 and Game.GetVariable("Health") > 0 then Game.SetVariable("Health", 0) end
        if downAt == nil and pistol:IsDown() then downAt = time end
        if downAt ~= nil or time > 3 then
            check("dying mid-shot drops the weapon in 16 tics", near(downAt, 0.1 + DOWN + 1 / 60), tostring(downAt))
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
