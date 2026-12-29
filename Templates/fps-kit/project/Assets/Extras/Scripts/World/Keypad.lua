-- Extras/Scripts/World/Keypad.lua
--
-- ONE JOB: a keypad on a wall. The right Code opens its Door and sends its Lua Signal.
-- Hide the code in a Note somewhere. Type with the number keys, Backspace takes one away,
-- Enter tries it, E or Escape leaves. The Interact Ray event on the prefab calls Open.

public string code = "1234"
public Sector door = nil                 -- a closed sector (its ceiling on its floor). It opens like a door
public number doorSpeed = 140
public string openSignal = "Keypad Opened"
public string hint = "Enter the code"
public string typeSound = "Sounds/FX/typing.wav"
public string wrongSound = "Sounds/Player/no way.wav"
public string rightSound = "Sounds/World/switch on.wav"
public Texture openPicture = nil         -- what it looks like once it's open

local DIGITS = { [0] = { Key.Alpha0, Key.Keypad0 }, { Key.Alpha1, Key.Keypad1 }, { Key.Alpha2, Key.Keypad2 },
                 { Key.Alpha3, Key.Keypad3 }, { Key.Alpha4, Key.Keypad4 }, { Key.Alpha5, Key.Keypad5 }, { Key.Alpha6, Key.Keypad6 },
                 { Key.Alpha7, Key.Keypad7 }, { Key.Alpha8, Key.Keypad8 }, { Key.Alpha9, Key.Keypad9 } }

local shown = {}
local display, title = nil, nil
local typed = ""
local open, closing, unlocked = false, false, false
local waitFrames = 0

local function Show()
    display.uiText.text = typed .. string.rep("_", math.max(0, #code - #typed))
end

local function OpenDoor()
    if door == nil or not door.isValid then return end
    -- As Doom's doors: up to 4 below the lowest ceiling beside it.
    local height = math.huge
    for i = 1, door.neighborCount do
        height = math.min(height, door:GetNeighbor(i):GetFloor(1).ceilingHeight)
    end
    if height < math.huge then door:MoveCeilingTo(1, height - 4, doorSpeed) end
    Audio.PlayAt("Sounds/World/door open.wav", entity.transform.position)
end

local function Close()
    Screen.Clear(shown)
    shown = {}
    closing = true
end

public function Open()
    if open then return end
    if unlocked then
        Game.MessageBox.SetMessage("It's already open.")
        return
    end
    if not Screen.CanPause() then return end
    open, typed, waitFrames = true, "", 2
    Screen.Pause()
    title = Screen.Text("Keypad Title", 0.3, 0.36, 0.7, 0.41, hint, 34, Screen.WHITE, 61, UITextAlignX.Center)
    display = Screen.Text("Keypad Display", 0.3, 0.44, 0.7, 0.54, "", 72, Vector4(0.4, 1, 0.45, 1), 61, UITextAlignX.Center)
    shown = { Screen.Box("Keypad Box", 0.3, 0.33, 0.7, 0.62, Screen.BOX, 60), title, display,
              Screen.Text("Keypad Help", 0.3, 0.565, 0.7, 0.61, "Enter: try     E: leave", 26, Screen.GREY, 61, UITextAlignX.Center) }
    Show()
end

local function Try()
    if typed == code then
        unlocked = true
        if rightSound ~= "" then Audio.Play2D(rightSound) end
        if openPicture ~= nil and openPicture ~= "" and entity.hasSprite then entity.sprite:SetTextureFileName(1, openPicture) end
        OpenDoor()
        if openSignal ~= "" then Game.Signal(openSignal, entity) end
        Close()
    else
        typed = ""
        title.uiText.text = "Wrong code"
        title.uiText.color = Vector4(1, 0.35, 0.3, 1)
        if wrongSound ~= "" then Audio.Play2D(wrongSound) end
        Show()
    end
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
    if Input.GetKeyDown(Key.E) or Input.GetKeyDown(Key.Escape) then return Close() end
    if Input.GetKeyDown(Key.Backspace) then
        typed = string.sub(typed, 1, -2)
        Show()
    end
    for digit = 0, 9 do
        for _, key in ipairs(DIGITS[digit]) do
            if Input.GetKeyDown(key) and #typed < #code then
                typed ..= tostring(digit)
                if typeSound ~= "" then Audio.Play2D(typeSound) end
                Show()
            end
        end
    end
    if Input.GetKeyDown(Key.Enter) or Input.GetKeyDown(Key.KeypadEnter) then Try() end
end
