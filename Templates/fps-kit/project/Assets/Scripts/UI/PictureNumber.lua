-- Scripts/UI/PictureNumber.lua
--
-- ONE JOB: shows a variable's value using number pictures, like Doom's status bar.
--
-- Why this is a script: UI Text can show a variable by itself, but only in a font,
-- and Doom's numbers are shaded pictures. A dispatch can't pick a picture by digit.
--
-- HOW TO USE IT: place one UI image per digit and name them "<Digit Name> 1" for the
-- ones, "<Digit Name> 2" for the tens, and so on. Then fill in the fields below.
-- See "Health Number" in the HUD layout.

@tooltip "Event variable whose value is shown."
public string variable = "Health"
@tooltip "Start of the digit pictures' path. The digit and \".png\" are added to it."
public string digitPictures = "UI/Digits/Big "
@tooltip "Name of the digit images without their number: \"Health Digit\" finds \"Health Digit 1\" (the ones), \"Health Digit 2\" (the tens) and so on."
public string digitName = "Health Digit"
@tooltip "How many digit images there are."
public int digitCount = 3
@tooltip "Always shows at least this many digits. 2 shows 5 as 05."
public int minimumDigits = 1
@tooltip "A value under 0 shows nothing. Off: it shows 0."
public bool hideBelowZero = false

local digits = nil
local shownValue = nil

local function FindDigits()
    digits = {}
    for place = 1, digitCount do
        digits[place] = Game.FindEntity(digitName .. " " .. place)
    end
end

function Update()
    if digits == nil then FindDigits() end

    local value = Game.GetVariable(variable)
    local blank = hideBelowZero and value < 0
    value = blank and -1 or math.floor(math.max(0, value))
    if value == shownValue then return end
    shownValue = value

    for place, digit in pairs(digits) do
        local remaining = math.floor(value / 10 ^ (place - 1))
        if not blank and (remaining > 0 or place <= minimumDigits) then
            digit.uiSprite.textureIndex = digitPictures .. (remaining % 10) .. ".png"
            digit.uiSprite.isActive = true
        else
            digit.uiSprite.isActive = false
        end
    end
end
