-- Scripts/UI/SaveGames.lua
--
-- ONE JOB: saving and loading the game outside the menu rows: the autosave when a
-- level starts, F6 (quick save) and F9 (quick load), the "overwrite?" question,
-- and the save itself once the menu has closed.
--
-- Why this is a script: a save holds the whole game as it is, so it waits until the
-- menu is closed and the game runs again, or loading it would come back paused.
--
-- It sits on the always-enabled Save Control entity in the Pause Menu layout (and,
-- with Main Menu ticked, in the Main Menu layout, where only loading works). It talks
-- to the layout with Lua Signals, which the Pause Control entity turns into showing
-- and hiding menus:
--   "Open Save Menu", "Open Load Menu"  F6 or F9 with no quick save slot yet
--   "Quick Save Ask"                    F6 over the last slot: pause and ask
--   "Overwrite Done", "Overwrite Back"  the question's Y and N
--   "Save Menu Done"                    a row picked an empty slot (SaveSlot.lua)
-- Global.SaveFlow holds what is going on: ask = the slot the question is about,
-- quick = it came from F6, pending = the slot to save into once the game runs.

@tooltip "Tick this in the main menu, where there is no game to save: only loading works, with no autosave or quick save."
public bool mainMenu = false
@tooltip "Saves into the Autosave Slot when a level starts."
public bool autosave = true
@tooltip "Name of the save the autosave goes into."
public string autosaveSlot = "autosave"
@tooltip "Text shown after saving."
public string savedMessage = "Game saved."
@tooltip "Text shown when the player tries to save while dead."
public string deadMessage = "You can't save if you aren't playing!"
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"

local autosavePending = false
local askedSlot = nil
local askFrames = 0

-- "Level 1 - Outpost" is saved as "Outpost", as the level list shows it.
local function Title()
    return (string.gsub(Game.levelName, "^Level %d+ %- ", ""))
end

local function Alive()
    return Game.GetVariable(healthVariable) > 0
end

local function Playing()
    return Game.GetVariable("MenuState") == 0 and GameTime.timeScale > 0
end

local function Flow()
    Global.SaveFlow = Global.SaveFlow or {}
    return Global.SaveFlow
end

local function Save(slot)
    Game.SaveGame(slot, Title())
    Global.SaveSlotChanges = (Global.SaveSlotChanges or 0) + 1
end

function Start()
    autosavePending = autosave and not mainMenu
end

-- The layout carries on into the next level, so this is its level start too.
function OnLevelLoaded()
    autosavePending = autosave and not mainMenu
end

function Update()
    local flow = Flow()

    -- The question: Y saves, N goes back. Escape closes the whole menu.
    if flow.ask ~= askedSlot then
        askedSlot = flow.ask
        askFrames = 0
    end
    if flow.ask ~= nil then
        askFrames = askFrames + 1
        -- The pause menu opens a frame or two after asking.
        if Game.GetVariable("MenuState") == 0 and askFrames > 10 then
            flow.ask = nil
        elseif Input.GetKeyDown(Key.Y) then
            flow.pending = flow.ask
            flow.ask = nil
            Game.Signal("Overwrite Done")
        elseif Input.GetKeyDown(Key.N) then
            local quick = flow.quick
            flow.ask = nil
            Game.Signal(quick and "Overwrite Done" or "Overwrite Back")
        end
        return
    end

    -- Saved once the game runs again, so loading it carries on unpaused.
    if flow.pending ~= nil and Playing() then
        local slot = flow.pending
        flow.pending = nil
        Global.QuickSaveSlot = slot
        Save(slot)
        Game.MessageBox.SetMessage(savedMessage)
    end

    if autosavePending and Playing() and Alive() then
        autosavePending = false
        Save(autosaveSlot)
    end

    if not mainMenu and Input.GetKeyDown(Key.F6) and Game.GetVariable("MenuState") == 0 then
        if not Alive() then
            Game.MessageBox.SetMessage(deadMessage)
        elseif Global.QuickSaveSlot ~= nil and Game.HasSaveGame(Global.QuickSaveSlot) then
            flow.ask = Global.QuickSaveSlot
            flow.quick = true
            Game.Signal("Quick Save Ask")
        else
            Game.Signal("Open Save Menu")
        end
    end

    if Input.GetKeyDown(Key.F9) then
        if Global.QuickSaveSlot ~= nil and Game.HasSaveGame(Global.QuickSaveSlot) then
            Game.LoadGame(Global.QuickSaveSlot)
        elseif not mainMenu and Game.GetVariable("MenuState") == 0 then
            Game.Signal("Open Load Menu")
        end
    end
end
