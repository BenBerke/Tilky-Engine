-- Scripts/UI/TextScreen.lua
--
-- ONE JOB: Doom's story text between episodes and chapters (the "finale" screens):
-- text typed out a letter at a time over a background picture, then on to a level.
--
-- To use it: make a level with a camera, tick the "Text Screen" UI layout in its
-- World Settings, and drop the Text Screen prefab (Prefabs/Level Logic) into it. Type
-- the story in `text` on the prefab (\n starts a new line), pick a `background`
-- picture, and name the `level` to go to afterwards (empty = the next level in
-- Project Settings > Levels). Then point an exit at this level (see
-- Scripts/Level Logic/LevelExit.lua).
--
-- As in Doom: a key or click shows the rest of the text at once; once it is all
-- there, a key or click goes on. With `autoContinue` on (Doom 2's text screens) it
-- also goes on by itself a while after the last letter.

@tooltip "The story. \\n starts a new line."
public string text = "Write the story here."
@tooltip "Picture behind the text."
public string background = "UI/Pictures/BOSSBACK.png"
@tooltip "Name of the level to go to afterwards, as in Project Settings > Levels. Empty: the next one in that list."
public string level = ""
@tooltip "Seconds per letter. Doom: 0.0857 (3 tics)."
public number letterTime = 0.0857
@tooltip "Keys and clicks do nothing for this many seconds. Doom: 1.43 (50 tics)."
public number skipAfter = 1.43
@tooltip "Goes on by itself after the last letter. Wait After sets how many seconds later."
public bool autoContinue = false
@tooltip "Seconds from the last letter to going on by itself. Only used with Auto Continue. Doom: 7.14 (250 tics)."
public number waitAfter = 7.14

local clock = 0
local textLabel = nil
local leaving = false

local function Tagged(tag)
    local found = Game.FindEntitiesWithTag(tag)
    return found[1]
end

local function TypingTime()
    return #text * letterTime
end

local function GoOn()
    if leaving then return end
    leaving = true
    if level ~= "" then Game.LoadLevel(level) else Game.LoadNextLevel() end
end

function Start()
    -- Typed in the inspector, a new line is the two characters \ and n.
    text = string.gsub(text, "\\n", "\n")

    local picture = Tagged("Text Screen Background")
    if picture ~= nil and picture.hasUISprite then picture.uiSprite.textureIndex = background end
    textLabel = Tagged("Text Screen Text")
    if textLabel ~= nil and textLabel.hasUIText then textLabel.uiText.text = "" end
end

function Update()
    clock = clock + GameTime.deltaTime

    if textLabel ~= nil and textLabel.hasUIText then
        local shown = math.min(#text, math.floor(clock / letterTime))
        textLabel.uiText.text = string.sub(text, 1, shown)
    end

    local pressed = Input.GetAnyKeyDown() ~= nil or Input.GetMouseButtonDown(1)
    if pressed and clock >= skipAfter then
        if clock < TypingTime() then clock = TypingTime() else GoOn() end
    end

    if autoContinue and clock >= TypingTime() + waitAfter then GoOn() end
end
