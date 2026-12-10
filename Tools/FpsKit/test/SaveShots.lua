-- Test only, never shipped: screenshots of the save menus, to look at by eye.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 1500 --lua SaveShots
-- Writes save_pause, save_list, save_question, save_load; from the Main Menu, main_menu and main_load.

local tic = 0
local step = 0
local waitUntil = 0
local req = nil

-- Each row: keys to press, then a screenshot name (or nil), then frames to wait.
local SCRIPT = {
    { "", nil, 90 },
    { "F6", nil, 30 },              -- nothing saved yet: opens the save list
    { "Enter", nil, 60 },           -- save into slot 1
    { "Esc", "save_pause", 30 },
    { "Down", nil, 10 },
    { "Enter", "save_list", 30 },   -- Save Game
    { "Enter", "save_question", 30 }, -- slot 1 is filled: the question
    { "N", nil, 20 },
    { "Esc", nil, 20 },             -- back out of everything
    { "Esc", nil, 20 },
    { "Down", nil, 10 },            -- the skull is still on Save Game
    { "Enter", "save_load", 30 },   -- Load Game
}

-- Started in the Main Menu instead (playtest ... "Main Menu" ... --menulua SaveShots).
local MAIN_MENU = {
    { "", "main_menu", 90 },
    { "Down", nil, 10 },
    { "Down", nil, 10 },
    { "Enter", "main_load", 30 },   -- Load Game
}

local pendingShot = nil

function Update()
    tic = tic + 1
    if req == nil then
        req = Game.CreateEntity()
        req.name = "BOT:|"
    end
    req.name = "BOT:|"
    if pendingShot and tic >= waitUntil - 10 then
        req.name = "BOT:|SHOT=" .. pendingShot
        pendingShot = nil
    end
    if tic < waitUntil then return end

    step = step + 1
    local row = (Game.levelName == "Main Menu" and MAIN_MENU or SCRIPT)[step]
    if row == nil then
        Debug.LogWarning("SAVESHOTS done")
        req.name = "BOT:|DONE"
        return
    end
    req.name = "BOT:" .. row[1] .. "|"
    pendingShot = row[2]
    waitUntil = tic + row[3]
end
