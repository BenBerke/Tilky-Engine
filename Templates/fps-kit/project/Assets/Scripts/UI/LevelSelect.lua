-- Scripts/UI/LevelSelect.lua
--
-- ONE JOB: the main menu's Select Level row. It shows one level's name at a time,
-- with an arrow on each side, and picking the name leads to the skill list.
--
-- Why this is a script: the levels come from Project Settings > Levels through
-- Game.Levels(), so a level you add to that list shows up here without touching the
-- menu. A layout alone can only hold one button per level, made by hand.
--
-- The main menu's Level Choice button has this script and the tag "Level Picker":
--   * The arrow buttons call its "Previous" and "Next" dispatches (Call Function
--     PreviousLevel / NextLevel). The Left and Right keys do the same.
--   * Clicking the name (or Enter on it) calls ChooseLevel, which tells NewGame.lua
--     which level to start, then the button shows the skill list.
--
-- This button spans the whole row, arrows included, so the skull sits left of them.
-- The name is drawn by the Text entity named in Name Label, centred on this button
-- between the arrows and made smaller when it doesn't fit. Count Label, if set, shows
-- "2 / 4" under it.

@tooltip "Name of the Text entity that shows the level's name."
public string nameLabel = "Level Name"
@tooltip "Name of the Text entity that shows \"2 / 4\". Empty: none."
public string countLabel = "Level Count"
@tooltip "Names of levels to keep out of the list, split by commas."
public string hiddenLevels = "Blank Base Level, Third Person Blank Base Level, Prefab Gallery, Gateway Showcase"
@tooltip "Shows only the last part of a name: \"Level 1 - Outpost\" becomes \"OUTPOST\"."
public bool shortNames = true
@tooltip "The right arrow on the last level goes back to the first."
public bool wrapAround = true
@tooltip "Size of the level's name. A name that doesn't fit gets smaller by itself."
public number fontSize = 64.8            -- Classic HUD at 64.8: letters 12 of Doom's pixels tall
@tooltip "Size of the \"2 / 4\" under the name."
public number countFontSize = 43.2
@tooltip "Room kept for each arrow at the row's ends, as a share of the screen's width."
public number arrowSpace = 0.05
@tooltip "Sound of changing the level."
public string moveSound = "Sounds/World/lift stop.wav"

@tooltip "Color of the name: red, green, blue and opacity, each 0 to 1."
public Vector4 normalColor = Vector4(0.86, 0.1, 0.1, 1)
@tooltip "Color of the name under the mouse: red, green, blue and opacity, each 0 to 1."
public Vector4 hoverColor = Vector4(1, 0.45, 0.35, 1)

-- Classic HUD.ttf is 8 pixels tall at font size 43.2 on the kit's 320 x 200 screen,
-- which fills 0.75 of a 16:9 window's width. Text starts 8 pixels (at 1080 high) in.
local FONT_BASE = 43.2
local PADDING_Y = 8 / 1080
local PADDING_X = PADDING_Y * 9 / 16

local levels = {}
local current = 1
local label = nil
local counter = nil

local function Trim(text)
    return (string.gsub(text, "^%s*(.-)%s*$", "%1"))
end

local function IsHidden(name)
    for part in string.gmatch(hiddenLevels, "[^,]+") do
        if Trim(part) == name then return true end
    end
    return false
end

-- Width of `text` in Fonts/Classic HUD.ttf at FONT_BASE, in Doom's pixels. The glyph
-- widths are Tools/FpsKit/letters.py's: 2 pixels after each, 5 for a space, and a
-- font pixel is 1.2 Doom pixels across.
local function TextWidth(text)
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
    return math.max(0, width - 2) * 1.2
end

local function Shown(name)
    if shortNames then name = string.gsub(name, "^Level %d+ %- ", "") end
    return string.upper(name)
end

-- Puts `text` on `target`, centred on x = centreX with its top at `top`, shrunk to fit maxWidth.
local function Place(target, text, size, centreX, top, maxWidth)
    local width = TextWidth(text) * size / FONT_BASE * 0.75 / 320
    if width > maxWidth then
        size = size * maxWidth / width
        width = maxWidth
    end
    local x = centreX - width * 0.5 - PADDING_X
    local y = top - PADDING_Y
    target.uiText.text = text
    target.uiText.fontSize = size
    target.uiTransform.anchorMin = Vector2(x, y)
    target.uiTransform.anchorMax = Vector2(x, y)
    return 8 * size / FONT_BASE / 200 -- its height
end

local function Refresh()
    if label == nil then return end
    local level = levels[current]
    local text = level and Shown(level.name) or "NO LEVELS"

    local box = entity.uiTransform
    local centreX = (box.anchorMin.x + box.anchorMax.x) * 0.5
    local maxWidth = math.max(0.01, box.anchorMax.x - box.anchorMin.x - arrowSpace * 2)
    local nameHeight = 8 * fontSize / FONT_BASE / 200
    local top = (box.anchorMin.y + box.anchorMax.y - nameHeight) * 0.5
    Place(label, text, fontSize, centreX, top, maxWidth)

    if counter ~= nil then
        local count = (#levels > 0) and (current .. " / " .. #levels) or ""
        Place(counter, count, countFontSize, centreX, box.anchorMax.y + 0.02, maxWidth)
    end
end

function Start()
    for _, level in ipairs(Game.Levels()) do
        if not level.isCurrent and not IsHidden(level.name) then table.insert(levels, level) end
    end
    -- Back on the menu after playing: start on the level picked last time.
    for index, level in ipairs(levels) do
        if level.name == Global.LastChosenLevel then current = index end
    end
    label = Game.FindEntity(nameLabel)
    if countLabel ~= "" then counter = Game.FindEntity(countLabel) end
    Refresh()
end

local function Move(step)
    if #levels < 2 then return end
    local nextIndex = current + step
    if wrapAround then
        nextIndex = (nextIndex - 1) % #levels + 1
    else
        nextIndex = math.max(1, math.min(#levels, nextIndex))
    end
    if nextIndex == current then return end
    current = nextIndex
    Audio.Play2D(moveSound)
    Refresh()
end

function NextLevel() Move(1) end
function PreviousLevel() Move(-1) end

function ChooseLevel()
    local level = levels[current]
    if level == nil then return end
    Global.LastChosenLevel = level.name
    Global.NewGameLevel = level.name
end

function Update()
    if Input.GetKeyDown(Key.Right) then Move(1) end
    if Input.GetKeyDown(Key.Left) then Move(-1) end
    if label ~= nil then
        label.uiText.color = entity.uiButton.isHovered and hoverColor or normalColor
    end
end
