-- Test only, never shipped: holding fire keeps a weapon in its firing frames, as
-- Doom's A_ReFire does. The resting picture must never show between two shots, and
-- while walking the walking bob must not flash up between them either (the picture
-- stays centred while firing).
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 1200 --lua SawTest
-- Prints "SAWTEST <check> PASS|FAIL ..." lines; the last line is "SAWTEST done N/M".
--
-- The flash only happened when WeaponHolder's Update ran before the weapons' (the
-- order depends on where the engine puts the spawned weapon entities). To force that
-- order in a test copy, rename Weapon.lua's Update to `public function Tick()` and
-- WeaponHolder.lua's to a local HolderUpdate, then add an Update that calls
-- HolderUpdate() and then weapon:Tick() for each weapon. The old Weapon.lua fails
-- there (one resting frame per swing); the fixed one passes 9/9 in both orders.

local frame = 0
local results = {}
local req = nil
local cases = {
    { name = "Chainsaw", owned = "HasChainsaw", key = "1", ammo = nil },
    { name = "Minigun", owned = "HasMinigun", key = "4", ammo = "Bullets" },
    { name = "Pistol", owned = "HasPistol", key = "2", ammo = "Bullets" },
}
local index = 1
local stageStart = 0
local fireFrames, readyFlashes, sawFire = 0, 0, false
local minX, maxX = nil, nil

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("SAWTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Shown()
    local view = Global.WeaponView
    if view == nil or not view.isValid then return "" end
    return view.flipbook.flipbookFileName
end

function Update()
    frame = frame + 1
    if frame == 2 then
        req = Game.CreateEntity()
        req.name = "BOT:|"
        Global.GodMode = true
        for _, c in ipairs(cases) do Game.SetVariable(c.owned, 1) end
        Game.SetVariable("Bullets", 200)
        stageStart = 10
        return
    end
    if frame < 10 or index > #cases then return end

    local c = cases[index]
    local t = frame - stageStart
    local ready = "Animations/Weapons/" .. c.name .. " Ready.fpk"
    local fire = "Animations/Weapons/" .. c.name .. " Fire.fpk"
    if t == 0 then req.name = "BOT:" .. c.key .. "|" end      -- select it
    if t == 3 then req.name = "BOT:|" end
    -- Slot 1 holds the fist too: press again until this weapon is the one up.
    if t == 30 and Shown() ~= ready then req.name = "BOT:" .. c.key .. "|" end
    if t == 33 then req.name = "BOT:|" end
    if t == 59 then log(c.name, "up:", Shown()) end
    if t == 60 then
        req.name = "BOT:LCtrl,W|"                            -- hold fire for 3 seconds, walking
        fireFrames, readyFlashes, sawFire = 0, 0, false
        minX, maxX = nil, nil
    end
    if t == 150 then req.name = "BOT:LCtrl,S|" end            -- and back, so it keeps walking
    if t > 70 and t < 240 then
        local shown = Shown()
        if sawFire and shown == fire then
            local x = Global.WeaponView.uiTransform.position.x
            minX = math.min(minX or x, x)
            maxX = math.max(maxX or x, x)
        end
        if shown == fire then sawFire = true; fireFrames = fireFrames + 1 end
        if sawFire and shown == ready then readyFlashes = readyFlashes + 1 end
        if c.ammo ~= nil then Game.SetVariable(c.ammo, 200) end
    end
    if t == 240 then
        req.name = "BOT:|"
        check(c.name .. " fires", sawFire, fireFrames .. " firing frames")
        check(c.name .. " never rests while the trigger is held", readyFlashes == 0, readyFlashes .. " frames of the resting picture")
        check(c.name .. " stays centred while firing and walking", minX ~= nil and maxX - minX < 0.5,
              "x from " .. tostring(minX) .. " to " .. tostring(maxX))
    end
    if t == 300 then
        check(c.name .. " rests after the trigger is let go", Shown() == ready, Shown())
        index = index + 1
        stageStart = frame + 1
        if index > #cases then
            local passed = 0
            for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
            log("done " .. passed .. "/" .. #results)
            req.name = "BOT:|DONE"
        end
    end
end
