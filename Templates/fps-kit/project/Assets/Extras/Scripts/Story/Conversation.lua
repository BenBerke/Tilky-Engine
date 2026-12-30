-- Extras/Scripts/Story/Conversation.lua
--
-- ONE JOB: a talk with somebody, or a note to read. Press Use on its entity and a box
-- opens, the text types itself out, and the game waits until the talk is over.
--
-- Write the talk in Lines, one row for each thing said. A row that starts with one of
-- these signs does something instead of being said:
--
--   > Give me the key -> key    an answer the player can pick. Put them under each other.
--                               It goes on at the row "# key". Without "->" the talk ends.
--   # key                       a named place. A talk that runs into one ends there.
--   -> key                      goes on at "# key"
--   = key                       the next talk starts at "# key" instead of the top
--   + Medikit                   hands over the prefab with that name from Items
--   $ 25 -> poor                takes 25 Money, or goes to "# poor" if there isn't enough
--   ! Open Vault                sends the Lua Signal "Open Vault". Any entity, wall or
--                               sector can have a Lua Signal event with that name
--   @ Doctor                    changes the name above the text
--
-- The Interact Ray event on the prefab calls Talk.

@tooltip "The name above the text. Empty: none."
public string speaker = ""
@tooltip "A picture beside the text. Empty: none."
public Texture portrait = nil
@tooltip "The talk, one row for each thing said. Rows starting with > # -> = + $ ! or @ do something instead: see the top of Conversation.lua."
public string[] lines = {"..."}
@tooltip "Prefabs the talk can hand over with a row like \"+ Medikit\"."
public Entity[] items = {}
@tooltip "Shows the player's money during the talk."
public bool showMoney = false

@tooltip "Key that shows the next text. Enter and the left mouse button always do that too."
public Key nextKey = Key.E
@tooltip "Seconds between two letters as the text types itself out. 0: the whole text at once."
public number letterDelay = 0.025
@tooltip "Sound while the text types itself out. Empty: silent."
public string typingSound = "Sounds/FX/typing.wav"
@tooltip "Sound when the talk opens. Empty: silent."
public string openSound = ""
@tooltip "Color of the box: red, green, blue and opacity, each 0 to 1."
public Vector4 boxColor = Vector4(0.03, 0.04, 0.06, 0.88)
@tooltip "Color of the text: red, green, blue and opacity, each 0 to 1."
public Vector4 textColor = Vector4(1, 1, 1, 1)
@tooltip "Size of the letters. With bigger letters, lower Letters In Row."
public number textSize = 34
@tooltip "How many letters fit in one row before the text wraps. Lower it for a bigger Text Size."
public int lettersInRow = 37
@tooltip "Event variable that holds the player's money."
public string moneyVariable = "Money"

local shown = {}          -- the pieces on the screen
local textLabel = nil
local nameLabel = nil
local moneyLabel = nil
local at = 0              -- the row being said
local startLabel = nil    -- where the next talk starts
local full = ""           -- the whole text of this row
local letters = 0         -- how much of it is showing
local answers = nil       -- while the player picks: { text, goTo } each
local answerLabels = {}
local picked = 1
local open = false
local closing = false
local waitFrames = 0

local function FindLabel(name)
    for i, row in ipairs(lines) do
        if string.match(row, "^#%s*(.-)%s*$") == name then return i end
    end
    Debug.LogWarning("Conversation on " .. entity.name .. ": there is no row \"# " .. name .. "\"")
    return nil
end

-- "text -> label" in two parts.
local function Split(row)
    local text, label = string.match(row, "^(.-)%s*%->%s*(.-)%s*$")
    return string.match(text or row, "^%s*(.-)%s*$"), label
end

local function HandOver(name)
    for _, item in ipairs(items) do
        if item ~= nil and item.name == name then
            -- On the player's own spot, so it's picked up right away.
            local player = Screen.Player()
            if player ~= nil then Game.CreateEntity(item, player.transform.position) end
            return
        end
    end
    Debug.LogWarning("Conversation on " .. entity.name .. ": " .. name .. " isn't in Items")
end

local function ShowMoney()
    if moneyLabel ~= nil then moneyLabel.uiText.text = "$" .. math.floor(Game.GetVariable(moneyVariable)) end
end

local function Close()
    Screen.Clear(shown)
    Screen.Clear(answerLabels)
    shown, answerLabels, answers = {}, {}, nil
    textLabel, nameLabel, moneyLabel = nil, nil, nil
    -- The game goes on a frame later: the key that ends a talk mustn't start it again.
    closing = true
end

local function ShowPicked()
    for i, label in ipairs(answerLabels) do
        label.uiText.text = (i == picked and "> " or "  ") .. answers[i].text
        label.uiText.color = i == picked and Screen.YELLOW or Screen.GREY
    end
end

local function Ask(first)
    answers = {}
    local i = first
    while lines[i] ~= nil and string.sub(lines[i], 1, 1) == ">" do
        local text, label = Split(string.sub(lines[i], 2))
        table.insert(answers, { text = text, goTo = label })
        i += 1
    end
    picked = 1
    local top = 0.565 - #answers * 0.052
    -- As wide as the longest answer.
    local longest = 0
    for _, answer in ipairs(answers) do longest = math.max(longest, #answer.text) end
    local left = math.max(0.1, 0.86 - (longest + 2) * 0.0182 * textSize / 34)
    table.insert(shown, Screen.Box("Answers", left, top - 0.015, 0.9, 0.57, boxColor, 60))
    for row = 1, #answers do
        local y = top + (row - 1) * 0.052
        answerLabels[row] = Screen.Text("Answer " .. row, left + 0.02, y, 0.89, y + 0.05, "", textSize, Screen.GREY, 61)
    end
    ShowPicked()
end

local function Say(text)
    full = Screen.Wrap(text, lettersInRow)
    letters = letterDelay <= 0 and #full or 0
    if textLabel ~= nil then textLabel.uiText.text = letterDelay <= 0 and full or "" end
end

-- Runs the rows from `from` on, up to the next one the player has to read or answer.
local function Run(from)
    local i = from
    for _ = 1, 200 do -- a talk that only jumps in circles has to stop somewhere
        local row = i ~= nil and lines[i] or nil
        if row == nil then return Close() end
        local sign, rest = string.sub(row, 1, 1), string.sub(row, 2)

        if string.sub(row, 1, 2) == "->" then
            local _, label = Split(row)
            i = FindLabel(label)
            if i ~= nil then i += 1 end
        elseif sign == "#" then
            return Close()
        elseif sign == "=" then
            startLabel = string.match(rest, "^%s*(.-)%s*$")
            i += 1
        elseif sign == "+" then
            HandOver(string.match(rest, "^%s*(.-)%s*$"))
            i += 1
        elseif sign == "!" then
            Game.Signal(string.match(rest, "^%s*(.-)%s*$"), entity)
            i += 1
        elseif sign == "@" then
            if nameLabel ~= nil then nameLabel.uiText.text = string.match(rest, "^%s*(.-)%s*$") end
            i += 1
        elseif sign == "$" then
            local price, label = Split(rest)
            local cost = tonumber(price) or 0
            local money = Game.GetVariable(moneyVariable)
            if money >= cost then
                Game.SetVariable(moneyVariable, money - cost)
                ShowMoney()
                i += 1
            else
                i = label ~= nil and FindLabel(label) or nil
                if i ~= nil then i += 1 end
            end
        elseif sign == ">" then
            at = i
            return Ask(i)
        else
            at = i
            return Say(row)
        end
    end
    Close()
end

public function Talk()
    if open or not Screen.CanPause() then return end
    open = true
    waitFrames = 2 -- the press that opened it isn't the one that turns the page
    Screen.Pause()
    if openSound ~= "" then Audio.Play2D(openSound) end

    local left = 0.1
    table.insert(shown, Screen.Box("Talk Box", 0.1, 0.585, 0.9, 0.825, boxColor, 60))
    if portrait ~= nil and portrait ~= "" then
        table.insert(shown, Screen.Box("Portrait", 0.11, 0.6, 0.2, 0.81, Screen.WHITE, 61, portrait))
        left = 0.2
    end
    nameLabel = Screen.Text("Speaker", left + 0.02, 0.6, 0.75, 0.64, speaker, textSize, Screen.YELLOW, 61)
    textLabel = Screen.Text("Talk Text", left + 0.02, speaker ~= "" and 0.65 or 0.61, 0.885, 0.8, "", textSize, textColor, 61)
    table.insert(shown, nameLabel)
    table.insert(shown, textLabel)
    if showMoney then
        moneyLabel = Screen.Text("Money", 0.7, 0.6, 0.885, 0.64, "", textSize, Screen.YELLOW, 61, UITextAlignX.Right)
        table.insert(shown, moneyLabel)
        ShowMoney()
    end

    local first = startLabel ~= nil and FindLabel(startLabel) or 0
    Run(first + 1)
end

function Update()
    if closing then
        closing, open = false, false
        Screen.Resume()
        return
    end
    if not open then return end
    if waitFrames > 0 then
        waitFrames -= 1
        return
    end

    -- Typing. Real time, because the game stands still.
    if letters < #full then
        local before = math.floor(letters)
        letters = math.min(#full, letters + GameTime.unscaledDeltaTime / letterDelay)
        local now = math.floor(letters)
        if now ~= before then
            textLabel.uiText.text = string.sub(full, 1, now)
            if typingSound ~= "" and math.floor(now / 3) ~= math.floor(before / 3) then Audio.Play2D(typingSound, 0.5) end
        end
    end

    local go = Input.GetKeyDown(nextKey) or Input.GetKeyDown(Key.Enter) or Input.GetMouseButtonDown(Input.MouseLeft)
    if letters < #full then
        if go then
            letters = #full
            textLabel.uiText.text = full
        end
        return
    end

    -- Answers come up together with the last thing said.
    if answers == nil and lines[at + 1] ~= nil and string.sub(lines[at + 1], 1, 1) == ">" then
        at += 1
        Ask(at)
        return
    end
    if answers == nil then
        if go then Run(at + 1) end
        return
    end

    local before = picked
    if Input.GetKeyDown(Key.Down) or Input.GetKeyDown(Key.S) or Input.GetMouseScroll() < 0 then picked = picked % #answers + 1 end
    if Input.GetKeyDown(Key.Up) or Input.GetKeyDown(Key.W) or Input.GetMouseScroll() > 0 then picked = (picked - 2) % #answers + 1 end
    local digits = { Key.Alpha1, Key.Alpha2, Key.Alpha3, Key.Alpha4, Key.Alpha5, Key.Alpha6 }
    for i, key in ipairs(digits) do
        if i <= #answers and Input.GetKeyDown(key) then
            picked = i
            go = true
        end
    end
    if picked ~= before then ShowPicked() end
    if go then
        local goTo = answers[picked].goTo
        Screen.Clear(answerLabels)
        shown[#shown]:Destroy() -- the box behind the answers was made last
        table.remove(shown)
        answers, answerLabels = nil, {}
        if goTo == nil then return Close() end
        local label = FindLabel(goTo)
        Run(label ~= nil and label + 1 or nil)
    end
end
