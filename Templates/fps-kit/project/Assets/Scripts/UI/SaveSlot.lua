-- Scripts/UI/SaveSlot.lua
--
-- ONE JOB: one row of the Save Game or Load Game menu. It shows what is saved in
-- its slot (the level and when) or "Empty Slot", and picking it saves or loads.
--
-- Why this is a script: what a row shows comes from the save files, which a layout
-- can't read, and saving over a filled slot asks first.
--
-- The menus are in the Pause Menu and Main Menu layouts. Each row is a button with
-- this script: its Go dispatch calls Pick. Two Text entities, named in Name Label and
-- Date Label, show the words; the script writes and places them inside the row.
--   * Mode "save": an empty slot saves at once; a filled one fires the Lua Signal
--     "Overwrite Ask", and SaveGames.lua waits for Y or N.
--   * Mode "load": loads the slot, if anything is saved there.
--   * Delete, while the menu's skull is on this row, deletes what is saved in it.
-- The saving itself, once the menu has closed, is SaveGames.lua's.

@tooltip "Name of the save this row is for."
public string slot = "slot1"
@tooltip "\"save\" or \"load\": what picking this row does."
public string mode = "load"
@tooltip "The menu's tag, the same as on its MenuCursor."
public string menuTag = "Load Menu"
@tooltip "Name of the Text entity that shows the level's name."
public string nameLabel = ""
@tooltip "Name of the Text entity that shows when it was saved."
public string dateLabel = ""
@tooltip "Put before the name, such as \"AUTO: \" on the autosave row."
public string prefix = ""
@tooltip "Size of the words."
public number fontSize = 43.2          -- Classic HUD at 43.2: letters 8 of Doom's pixels tall
@tooltip "Space left and right of the words, as a share of the screen's width."
public number margin = 0.006
@tooltip "Sound of deleting a save."
public string deleteSound = "Sounds/World/fast door close.wav"
@tooltip "Sound when there is nothing to load."
public string emptySound = "Sounds/Player/no way.wav"

@tooltip "Color of the name when something is saved: red, green, blue and opacity, each 0 to 1."
public Vector4 filledColor = Vector4(0.86, 0.1, 0.1, 1)
@tooltip "Color of the words on an empty slot: red, green, blue and opacity, each 0 to 1."
public Vector4 emptyColor = Vector4(0.45, 0.45, 0.45, 1)
@tooltip "Color of the date: red, green, blue and opacity, each 0 to 1."
public Vector4 dateColor = Vector4(0.7, 0.7, 0.7, 1)

-- Classic HUD.ttf is 8 pixels tall at font size 43.2 on the kit's 320 x 200 screen,
-- which fills 0.75 of a 16:9 window's width. Text starts 8 pixels (at 1080 high) in.
local FONT_BASE = 43.2
local PADDING_Y = 8 / 1080
local PADDING_X = PADDING_Y * 9 / 16

local name = nil
local date = nil
local seenChanges = -1
local refreshTimer = 0

-- Width of `text` in Fonts/Classic HUD.ttf at FONT_BASE, as a share of the screen.
-- The glyph widths are Tools/FpsKit/letters.py's, as in LevelSelect.lua.
local function TextWidth(text, size)
    local width = 0
    for i = 1, #text do
        local c = string.upper(string.sub(text, i, i))
        if c == " " then
            width = width + 5
        else
            local w = 6
            if c == "I" or c == "1" or c == "-" then w = 4
            elseif c == "M" or c == "N" or c == "W" or c == "%" then w = 7
            elseif c == "." or c == "," or c == "!" or c == "'" or c == ":" then w = 2
            elseif c == "(" or c == ")" then w = 3 end
            width = width + w + 2
        end
    end
    return math.max(0, width - 2) * 1.2 * size / FONT_BASE * 0.75 / 320
end

-- Writes `text` on `target` with its left edge at x, centred on the row's height,
-- shrunk to fit maxWidth. Returns how wide it ended up.
local function Place(target, text, x, maxWidth, color)
    local size = fontSize
    local width = TextWidth(text, size)
    if width > maxWidth and width > 0 then
        size = size * maxWidth / width
        width = maxWidth
    end
    local box = entity.uiTransform
    local height = 8 * size / FONT_BASE / 200
    local y = (box.anchorMin.y + box.anchorMax.y - height) * 0.5
    target.uiText.text = text
    target.uiText.fontSize = size
    target.uiText.color = color
    target.uiTransform.anchorMin = Vector2(x - PADDING_X, y - PADDING_Y)
    target.uiTransform.anchorMax = Vector2(x - PADDING_X, y - PADDING_Y)
    return width
end

local function Refresh()
    seenChanges = Global.SaveSlotChanges or 0
    refreshTimer = 0
    if name == nil then name = Game.FindEntity(nameLabel) end
    if date == nil and dateLabel ~= "" then date = Game.FindEntity(dateLabel) end
    if name == nil then return end

    local box = entity.uiTransform
    local left = box.anchorMin.x + margin
    local right = box.anchorMax.x - margin
    local info = Game.GetSaveGame(slot)

    local dateWidth = 0
    if date ~= nil then
        -- "2026-12-10 14:05" shows as "12-10 14:05".
        local when = info ~= nil and string.sub(info.date, 6) or ""
        dateWidth = TextWidth(when, fontSize)
        Place(date, when, right - dateWidth, dateWidth, dateColor)
    end

    local text = info ~= nil and string.upper(prefix .. info.title) or string.upper(prefix) .. "EMPTY SLOT"
    local room = right - left - (dateWidth > 0 and dateWidth + margin * 2 or 0)
    Place(name, text, left, math.max(0.01, room), info ~= nil and filledColor or emptyColor)
end

function OnEnable()
    Refresh()
end

function Start()
    Refresh()
end

function Pick()
    if mode == "save" then
        Global.SaveFlow = Global.SaveFlow or {}
        if Game.HasSaveGame(slot) then
            Global.SaveFlow.ask = slot
            Global.SaveFlow.quick = false
            Game.Signal("Overwrite Ask")
        else
            Global.SaveFlow.pending = slot
            Game.Signal("Save Menu Done")
        end
        return
    end

    if not Game.LoadGame(slot) then Audio.Play2D(emptySound) end
end

function Update()
    -- Another row deleted its save, or a save was made: every row shows it.
    refreshTimer = refreshTimer + GameTime.unscaledDeltaTime
    if (Global.SaveSlotChanges or 0) ~= seenChanges or refreshTimer > 1 then Refresh() end

    local selected = Global.MenuSelected and Global.MenuSelected[menuTag]
    if selected == entity.id and Input.GetKeyDown(Key.Delete) and Game.HasSaveGame(slot) then
        Game.DeleteSaveGame(slot)
        if Global.QuickSaveSlot == slot then Global.QuickSaveSlot = nil end
        Audio.Play2D(deleteSound)
        Global.SaveSlotChanges = (Global.SaveSlotChanges or 0) + 1
    end
end
