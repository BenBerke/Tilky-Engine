-- Test only, never shipped: the kit's Save Game / Load Game menus, autosave, F6,
-- F9, the overwrite question and Delete, pressing keys like a player.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 3000 --lua KitSaveTest
-- Prints "KITSAVE <check> PASS|FAIL ..." lines; the last is "KITSAVE done N/M".
-- A load puts this script's locals back as they were saved, so where the test is
-- up to is kept with Saving (outside saved games) and read again in OnLoadGame.

local FILE = "KitSaveTest"
local tic = 0
local step = 0
local waitUntil = 0
local req = nil

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("KITSAVE " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    local passed = Saving.HasKey(FILE, "passed") and Saving.LoadNumber(FILE, "passed") or 0
    local total = Saving.HasKey(FILE, "total") and Saving.LoadNumber(FILE, "total") or 0
    Saving.SaveNumber(FILE, "total", total + 1)
    if ok then Saving.SaveNumber(FILE, "passed", passed + 1) end
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function press(keys)
    req.name = "BOT:" .. keys .. "|"
end

local function shown(name)
    local e = Game.FindEntity(name)
    return e ~= nil and e.enabled
end

local function var(name) return Game.GetVariable(name) end

local function go(nextStep, frames)
    step = nextStep
    waitUntil = tic + (frames or 1)
end

function OnLoadGame()
    -- Carry on from the step written before the load.
    step = Saving.LoadNumber(FILE, "afterLoad")
    waitUntil = tic + 30
    req.name = "BOT:|"
    log("loaded, going on at step", step)
end

function Update()
    tic = tic + 1
    if req == nil then
        req = Game.CreateEntity()
        req.name = "BOT:|"
    end
    -- A key is pressed for one frame, then let go.
    if step ~= 100 then req.name = "BOT:|" end
    if tic < waitUntil then return end

    if step == 0 and tic > 90 then
        Saving.SaveNumber(FILE, "passed", 0)
        Saving.SaveNumber(FILE, "total", 0)
        local info = Game.GetSaveGame("autosave")
        check("autosave at level start", info ~= nil and info.title == "Outpost", info and info.title or "none")
        check("not paused", var("MenuState") == 0 and GameTime.timeScale == 1)
        press("F6")
        go(1, 20)
    elseif step == 1 then
        check("F6 opens the save menu", var("MenuState") == 1 and shown("Save Slot 1") and not shown("Resume"),
            "MenuState " .. var("MenuState"))
        local row = Game.FindEntity("Save Slot 1 Name")
        check("empty slot text", row ~= nil and row.uiText.text == "EMPTY SLOT", row and row.uiText.text)
        press("Enter") -- the skull starts on slot 1
        go(2, 30)
    elseif step == 2 then
        check("saved into slot 1", Game.HasSaveGame("slot1"))
        check("menu closed, game runs", var("MenuState") == 0 and GameTime.timeScale == 1 and not shown("Save Slot 1"),
            "MenuState " .. var("MenuState") .. " timeScale " .. GameTime.timeScale)
        check("quick save slot", Global.QuickSaveSlot == "slot1", tostring(Global.QuickSaveSlot))
        Saving.SaveNumber(FILE, "firstSaveTime", Game.GetSaveGame("slot1").time)
        Game.SetVariable("Health", 33)
        Game.SetVariable("Shells", 17)
        go(3, 70) -- a second later, so the overwrite has a newer time
    elseif step == 3 then
        press("F6")
        go(4, 20)
    elseif step == 4 then
        check("F6 asks to overwrite", shown("Overwrite Line 1") and var("MenuState") == 1, "MenuState " .. var("MenuState"))
        press("Y")
        go(5, 30)
    elseif step == 5 then
        local info = Game.GetSaveGame("slot1")
        check("overwritten", info ~= nil and info.time > Saving.LoadNumber(FILE, "firstSaveTime"))
        check("question gone, game runs", not shown("Overwrite Line 1") and var("MenuState") == 0 and GameTime.timeScale == 1)
        Game.SetVariable("Health", 7)
        Game.SetVariable("Shells", 1)
        Saving.SaveNumber(FILE, "afterLoad", 6)
        press("F9")
        go(99, 60)
    elseif step == 6 then
        check("F9 loaded slot 1", var("Health") == 33 and var("Shells") == 17, var("Health") .. " / " .. var("Shells"))
        check("loaded unpaused", var("MenuState") == 0 and GameTime.timeScale == 1 and not shown("Resume"))
        press("Esc")
        go(7, 20)
    elseif step == 7 then
        check("Esc pauses", var("MenuState") == 1 and shown("Resume"))
        press("Down")
        go(8, 5)
    elseif step == 8 then
        local sel = Global.MenuSelected and Global.MenuSelected["Pause Menu"]
        local e = sel and Game.GetEntity(sel)
        log("debug: after one Down", e and e.name or "nil")
        press("Down")
        go(9, 5)
    elseif step == 9 then
        press("Enter") -- Resume, Save Game, Load Game
        go(10, 20)
    elseif step == 10 then
        local sel = Global.MenuSelected and Global.MenuSelected["Pause Menu"]
        local e = sel and Game.GetEntity(sel)
        log("debug: pause selection", e and e.name or "nil", "options shown", shown("Options Title"), "restart shown", shown("Restart Level"),
            "MenuState", var("MenuState"))
        check("Load Game shows the load menu", shown("Load Slot Auto") and not shown("Resume"))
        local row = Game.FindEntity("Load Slot 1 Name")
        check("slot 1 row shows the level", row ~= nil and row.uiText.text == "OUTPOST", row and row.uiText.text)
        local auto = Game.FindEntity("Load Slot Auto Name")
        check("autosave row", auto ~= nil and auto.uiText.text == "AUTO: OUTPOST", auto and auto.uiText.text)
        Saving.SaveNumber(FILE, "afterLoad", 11)
        press("Enter") -- the skull starts on the autosave
        go(99, 60)
    elseif step == 11 then
        check("autosave loaded", var("Health") == 100, var("Health"))
        check("loaded unpaused again", var("MenuState") == 0 and GameTime.timeScale == 1 and not shown("Load Slot Auto"))
        press("Esc")
        go(12, 20)
    elseif step == 12 then
        press("Down")
        go(13, 5)
    elseif step == 13 then
        press("Down")
        go(14, 5)
    elseif step == 14 then
        press("Enter")
        go(15, 20)
    elseif step == 15 then
        press("Down") -- onto slot 1
        go(16, 10)
    elseif step == 16 then
        press("Delete")
        go(17, 10)
    elseif step == 17 then
        check("Delete removed slot 1", not Game.HasSaveGame("slot1"))
        local row = Game.FindEntity("Load Slot 1 Name")
        check("row shows empty", row ~= nil and row.uiText.text == "EMPTY SLOT", row and row.uiText.text)
        check("autosave kept", Game.HasSaveGame("autosave"))
        press("Esc")
        go(18, 20)
    elseif step == 18 then
        check("Esc closes it all", var("MenuState") == 0 and not shown("Load Slot Auto") and GameTime.timeScale == 1)
        Game.SetVariable("Health", 0)
        go(19, 5)
    elseif step == 19 then
        press("F6")
        go(20, 20)
    elseif step == 20 then
        check("dead: F6 saves nothing", not shown("Save Slot 1") and not Game.HasSaveGame("slot1"),
            "MenuState " .. var("MenuState") .. " Health " .. var("Health"))
        Global.QuickSaveSlot = "autosave"
        Saving.SaveNumber(FILE, "afterLoad", 21)
        press("F9")
        go(99, 60)
    elseif step == 21 then
        check("dead: F9 loads the quick save slot", var("Health") == 100 and var("MenuState") == 0, var("Health"))
        log("done", Saving.LoadNumber(FILE, "passed") .. "/" .. Saving.LoadNumber(FILE, "total"))
        req.name = "BOT:|DONE"
        step = 100
    end
end
