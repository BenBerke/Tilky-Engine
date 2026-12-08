-- Test only, never shipped: QuickActions' Can Kick and Can Throw Grenades checkboxes.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 1500 --lua QuickActionsTest
-- Prints "QATEST <check> PASS|FAIL ..." lines; the last one is "QATEST done <passed>/<total>".

local HUD = { "Grenade Icon", "Grenades Number", "Grenades Digit 1", "Grenades Digit 2" }

local req
local queue = {}     -- { hold = key, frames = n } / { wait = n } / { run = fn }
local holdLeft = 0
local waitLeft = 0
local results = {}
local qa

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("QATEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Hold(key, frames) table.insert(queue, { hold = key, frames = frames }) end
local function Wait(frames) table.insert(queue, { wait = frames }) end
local function Then(fn) table.insert(queue, { run = fn }) end

local function HudState()
    local shown, off, missing = 0, 0, 0
    for _, name in ipairs(HUD) do
        local e = Game.FindEntity(name)
        if e == nil or not e.isValid then missing = missing + 1
        elseif e.enabled then shown = shown + 1
        else off = off + 1 end
    end
    return shown, off, missing
end

local grenadesBefore = 0

local function Plan()
    Wait(30)
    Then(function()
        qa = entity:GetScript("QuickActions")
        check("script found", qa.isValid)
        check("defaults on", qa.canKick == true and qa.canThrowGrenades == true,
              tostring(qa.canKick) .. " " .. tostring(qa.canThrowGrenades))
        local shown, off, missing = HudState()
        check("hud shown", shown == 4 and missing == 0, shown .. " shown " .. off .. " hidden " .. missing .. " missing")
        Game.SetVariable("Grenades", 2)
        grenadesBefore = 2
    end)

    -- Grenades on: G throws one.
    Hold("G", 2)
    Wait(60)
    Then(function()
        check("throws when on", Game.GetVariable("Grenades") == grenadesBefore - 1, Game.GetVariable("Grenades"))
        grenadesBefore = Game.GetVariable("Grenades")
        qa.canThrowGrenades = false
    end)
    Wait(3)
    Then(function()
        local shown, off, missing = HudState()
        check("hud off when off", off == 4, shown .. " shown " .. off .. " hidden " .. missing .. " missing")
    end)

    -- Grenades off: G does nothing.
    Hold("G", 2)
    Wait(60)
    Then(function()
        check("no throw when off", Game.GetVariable("Grenades") == grenadesBefore, Game.GetVariable("Grenades"))
        qa.canThrowGrenades = true
    end)
    Wait(3)
    Then(function()
        local shown = HudState()
        check("hud back when on", shown == 4, shown .. " shown")
    end)

    -- Kick on: F blocks firing while the boot swings.
    Hold("F", 2)
    Wait(3)
    Then(function()
        check("kicks when on", Global.FiringBlocked == true, tostring(Global.FiringBlocked))
        qa.canKick = false
    end)
    Wait(60)
    Hold("F", 2)
    Wait(3)
    Then(function()
        check("no kick when off", Global.FiringBlocked ~= true, tostring(Global.FiringBlocked))
    end)

    Then(function()
        local passed = 0
        for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
        log("done", passed .. "/" .. #results)
        req.name = "BOT:|DONE"
    end)
end

function Start()
    req = Game.CreateEntity()
    req.name = "BOT:|"
    Plan()
end

function Update()
    if req == nil then return end

    if holdLeft > 0 then
        holdLeft = holdLeft - 1
        if holdLeft == 0 then req.name = "BOT:|" end
        return
    end
    if waitLeft > 0 then
        waitLeft = waitLeft - 1
        return
    end

    local step = table.remove(queue, 1)
    if step == nil then return end
    if step.hold ~= nil then
        req.name = "BOT:" .. step.hold .. "|"
        holdLeft = step.frames
    elseif step.wait ~= nil then
        waitLeft = step.wait
    else
        step.run()
    end
end
