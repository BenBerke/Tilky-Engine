-- Test only, never shipped: the message box's typewriter effect.
-- Run: playtest <project.tilky> "Blank Base Level" <outDir> 3000 --lua TypewriterTest
-- Prints "TYPETEST <check> PASS|FAIL ..." lines; the last is "TYPETEST done <passed>/<total>".
-- To go faster, run copies side by side with PART = 1..PARTS: each does its share of the steps.
-- Screenshots: typing-1 and typing-2 (same box, more text), typing-3 (all of it).

local PART, PARTS = 1, 1

local req
local passed, total = 0, 0
local frame = 0
local steps = {}
local step = 1
local clock = 0
local box = Game.MessageBox

local function log(text) Debug.LogWarning("TYPETEST " .. text) end

local function check(name, ok, detail)
    total += 1
    if ok then passed += 1 end
    log(name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

local function near(a, b, slack) return math.abs(a - b) <= (slack or 0.06) end

-- Letters 0.02, spaces 0.02, no pauses, silent, one message at a time.
local function Plain()
    box.Reset()
    box.Clear()
    box.stack = false
    box.typewriter = true
    box.letterDelay = 0.02
    box.spaceDelay = 0.02
    box.sentencePause = 0
    box.commaPause = 0
    box.typingSound = ""
    box.fadeIn = 0
    box.fadeOut = 0
end

local function Shown() return #box.GetMessages() > 0 end

-- Shows `text` and checks how long it types and then stays.
local function Times(name, setup, text, duration, typing, slack)
    local typedAt
    table.insert(steps, function(first)
        if first then
            Plain()
            setup()
            box.SetMessage(text, nil, duration)
            typedAt = nil
            if typing > 0 then check(name .. " typing at once", box.IsTyping()) end
            check(name .. " whole text", box.GetMessages()[1] == text)
            return false
        end
        if typedAt == nil and not box.IsTyping() then
            typedAt = clock
            check(name .. " typing time", near(clock, typing, slack), clock .. " want " .. typing)
        end
        if not Shown() then
            check(name .. " stays after", typedAt ~= nil and near(clock - typedAt, duration), clock - (typedAt or 0))
            return true
        end
        return clock > 20
    end)
end

local function Plan()
    -- 20 letters, 19 waits between them.
    Times("letters", function() end, "abcdefghijklmnopqrst", 0.5, 19 * 0.02)
    Times("off", function() box.typewriter = false end, "abcdefghijklmnopqrst", 0.5, 0)
    Times("space delay", function() box.spaceDelay = 0.3 end, "a b c", 0.3, 2 * 0.02 + 2 * 0.3)
    Times("sentence", function() box.sentencePause = 0.4 end, "ab. cd! ef", 0.3, 9 * 0.02 + 0.8)
    Times("dots once", function() box.sentencePause = 0.4 end, "ab... cd", 0.3, 7 * 0.02 + 0.4)
    Times("number", function() box.sentencePause = 0.4 end, "3.5 1.2.3 x", 0.3, 10 * 0.02)
    Times("quote", function() box.sentencePause = 0.4 end, "\"Stop!\" he", 0.3, 9 * 0.02 + 0.4)
    Times("end", function() box.sentencePause = 0.4 end, "abc.", 0.3, 3 * 0.02)
    Times("comma", function() box.commaPause = 0.3 box.sentencePause = 0.7 end, "ab, cd; ef", 0.3, 9 * 0.02 + 0.6)
    Times("utf8", function() box.letterDelay = 0.1 end, "şğüöçı", 0.3, 5 * 0.1)
    Times("all at once", function() box.letterDelay = 0 box.spaceDelay = 0 end, "Every letter in one frame", 0.3, 0.017)

    -- FinishTyping: all of it, and the duration starts then.
    table.insert(steps, function(first)
        if first then
            Plain()
            box.letterDelay = 1
            box.SetMessage("A very slow line", nil, 0.5)
            return false
        end
        if clock < 1.5 then return false end
        if box.IsTyping() then
            check("still up while typing", Shown())
            box.FinishTyping()
            check("finish", not box.IsTyping() and Shown())
            return false
        end
        if Shown() then return false end
        check("duration from finish", near(clock, 2.0), clock)
        return true
    end)

    -- Nothing on screen: both are harmless.
    table.insert(steps, function()
        box.Clear()
        box.FinishTyping()
        check("nothing typing", not box.IsTyping())
        return true
    end)

    -- Values are kept in range, wrong types refused.
    table.insert(steps, function()
        Plain()
        box.letterDelay = -1
        box.typingSoundInterval = 0
        box.typingSoundPitchVariation = 5
        check("clamped", box.letterDelay == 0 and box.typingSoundInterval == 1 and near(box.typingSoundPitchVariation, 0.9, 0.001))
        check("wrong type", not pcall(function() (box :: any).typewriter = "yes" end))
        return true
    end)

    -- A sound that doesn't exist logs an error each time it's asked for: the
    -- log is counted from outside. 12 letters, one sound every 4 = 3.
    table.insert(steps, function(first)
        if first then
            Plain()
            box.letterDelay = 0.05
            box.typingSound = "missing_typing_sound.wav"
            box.typingSoundInterval = 4
            box.SetMessage("abcd efgh ijkl", nil, 0.2)
            return false
        end
        return not Shown()
    end)

    -- Half and more of a wrapped, centred line in a box, with real sound.
    table.insert(steps, function(first)
        if first then
            Plain()
            box.anchor = MessageAnchor.Center
            box.offset = Vector2(0, 0)
            box.wrapWidth = 700
            box.background = true
            box.shadow = true
            box.outline = true
            box.typingSound = "Sounds/FX/grenade pin.wav"
            box.SetMessage("You're finally awake. I was starting to worry...\nThe gate is locked, and the key is somewhere below.", nil, 1)
            return false
        end
        if clock > 0.6 and clock < 0.7 then req.name = "BOT:|SHOT=typing-1" end
        if clock > 1.4 and clock < 1.5 then req.name = "BOT:|SHOT=typing-2" end
        if clock > 2.6 and clock < 2.7 then req.name = "BOT:|SHOT=typing-3" end
        return clock > 2.8
    end)
end

function Start()
    req = Game.CreateEntity("BOT:")
    Plan()
    local all = steps
    steps = {}
    for i, run in ipairs(all) do
        if (i - PART) % PARTS == 0 then table.insert(steps, run) end
    end
end

local first = true
function Update()
    frame += 1
    if frame < 30 then return end
    local run = steps[step]
    if run == nil then
        log("done " .. passed .. "/" .. total)
        req.name = "BOT:|DONE"
        return
    end
    if first then clock = 0 else clock += GameTime.deltaTime end
    local finished = run(first)
    first = false
    if finished then
        step += 1
        first = true
    end
end
