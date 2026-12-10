-- Test only, never shipped: Load Game from the main menu, and the autosave when the
-- next level starts. Needs a saved game in the "autosave" slot of Level 1 (copy one in).
-- Run: playtest <project.tilky> "Main Menu" <outDir> 3000 --menulua MenuSaveTest
-- Prints "MENUSAVE <check> PASS|FAIL ..." lines; the last is "MENUSAVE done N/M".

local FILE = "MenuSaveTest"
local tic = 0
local step = 0
local waitUntil = 0
local req = nil

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("MENUSAVE " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    local passed = Saving.HasKey(FILE, "passed") and Saving.LoadNumber(FILE, "passed") or 0
    local total = Saving.HasKey(FILE, "total") and Saving.LoadNumber(FILE, "total") or 0
    Saving.SaveNumber(FILE, "total", total + 1)
    if ok then Saving.SaveNumber(FILE, "passed", passed + 1) end
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function press(keys) req.name = "BOT:" .. keys .. "|" end
local function shown(name)
    local e = Game.FindEntity(name)
    return e ~= nil and e.enabled
end
local function go(nextStep, frames)
    step = nextStep
    waitUntil = tic + (frames or 1)
end

function OnLoadGame()
    step = 10
    waitUntil = tic + 30
end

function Update()
    tic = tic + 1
    if req == nil then
        req = Game.CreateEntity()
        req.name = "BOT:|"
    end
    if step ~= 100 then req.name = "BOT:|" end
    if tic < waitUntil then return end

    if Game.levelName == "Main Menu" then
        if step == 0 and tic > 60 then
            Saving.SaveNumber(FILE, "passed", 0)
            Saving.SaveNumber(FILE, "total", 0)
            check("main menu has Load Game", shown("Load Game"))
            press("Down")
            go(1, 5)
        elseif step == 1 then
            press("Down")
            go(2, 5)
        elseif step == 2 then
            press("Enter") -- New Game, Select Level, Load Game
            go(3, 20)
        elseif step == 3 then
            check("load list shown", shown("Load Slot Auto") and not shown("New Game"))
            local auto = Game.FindEntity("Load Slot Auto Name")
            check("autosave row", auto ~= nil and auto.uiText.text == "AUTO: OUTPOST", auto and auto.uiText.text)
            check("no save menu here", Game.FindEntity("Save Slot 1") == nil)
            press("Enter")
            go(4, 60)
        elseif step == 4 then
            check("loaded from the main menu", false, "still in the main menu")
            step = 100
        end
        return
    end

    -- In the game, from the save.
    if step == 10 then
        check("loaded level 1", Game.levelName == "Level 1 - Outpost", Game.levelName)
        check("playing", Game.GetVariable("MenuState") == 0 and GameTime.timeScale == 1)
        check("player in the game", Game.FindEntity("Player") ~= nil)
        Saving.SaveNumber(FILE, "levelSwitch", 1)
        Game.LoadNextLevel()
        go(11, 1)
    elseif Saving.HasKey(FILE, "levelSwitch") and Game.levelName ~= "Level 1 - Outpost" and step ~= 100 then
        if step ~= 12 then
            go(12, 120)
            return
        end
        local info = Game.GetSaveGame("autosave")
        check("autosave on the next level", info ~= nil and info.level == Game.levelName and info.title == "Keys",
            info and (info.level .. " / " .. info.title) or "none")
        log("done", Saving.LoadNumber(FILE, "passed") .. "/" .. Saving.LoadNumber(FILE, "total"))
        req.name = "BOT:|DONE"
        step = 100
    end
end
