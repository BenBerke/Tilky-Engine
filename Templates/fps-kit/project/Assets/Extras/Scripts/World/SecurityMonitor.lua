-- Extras/Scripts/World/SecurityMonitor.lua
--
-- ONE JOB: a screen that shows what the security cameras see. Use looks through the
-- first one, left and right (or A and D) change cameras, Use again leaves. The game keeps
-- running meanwhile, so getting hurt pulls the player out of it.

@tooltip "The Security Cameras it shows. Empty: every one in the level."
public Entity[] cameras = {}
@tooltip "What the screen calls the cameras, in the same order as Cameras."
public string[] names = {}
@tooltip "Sound when another camera is shown."
public string sound = "Sounds/World/radio.wav"

-- Scripts of the player that mustn't run while looking away.
local STOPPED = { "WeaponHolder", "ModernWeaponHolder", "QuickActions", "Dash" }
local LAYOUTS = { "HUD", "Third Person HUD" }

local player = nil
local view = nil          -- the camera the player sees through, to go back to
local at = 0
local list = {}
local shown = {}
local label = nil
local health = 0
local waitFrames = 0
local leaving = 0
local layoutsOff = {}
local stopped = {}

local function Look(index)
    at = (index - 1) % #list + 1
    list[at].camera.isActive = true
    label.uiText.text = names[at] or ("CAMERA " .. at)
    if sound ~= "" then Audio.Play2D(sound) end
end

local function Leave()
    for _, script in ipairs(stopped) do
        if script.isValid then script.enabled = true end
    end
    for _, name in ipairs(layoutsOff) do UI.SetLayoutVisible(name, true) end
    player.playerController.isActive = true
    view.isActive = true
    Screen.Clear(shown)
    shown, stopped, layoutsOff = {}, {}, {}
    player, view = nil, nil
end

-- The Interact Ray event calls this.
public function Watch()
    if player ~= nil or not Screen.CanPause() then return end
    list = {}
    for _, camera in ipairs(cameras) do
        if camera ~= nil and camera.isValid then table.insert(list, camera) end
    end
    if #cameras == 0 then
        for _, e in ipairs(Game.GetEntities()) do
            if e:HasScriptNamed("SecurityCamera") then table.insert(list, e) end
        end
    end
    if #list == 0 then
        Game.MessageBox.SetMessage("No signal.")
        return
    end

    player = Screen.Player()
    view = Aim.Camera(player)
    health = Game.GetVariable("Health")
    waitFrames, leaving = 2, 0
    for _, name in ipairs(STOPPED) do
        local script = player:GetScript(name)
        if script.isValid then
            script.enabled = false
            table.insert(stopped, script)
        end
    end
    for _, name in ipairs(LAYOUTS) do
        -- Asking about a layout this level doesn't use is an error.
        local used, visible = pcall(UI.IsLayoutVisible, name)
        if used and visible then
            UI.SetLayoutVisible(name, false)
            table.insert(layoutsOff, name)
        end
    end
    local body = player.rigidbody
    body.velocity = Vector3(0, body.velocity.y, 0)
    player.playerController.isActive = false

    label = Screen.Text("Camera Name", 0.03, 0.03, 0.6, 0.09, "", 40, Vector4(0.6, 1, 0.65, 1), 41)
    shown = { Screen.Box("Camera Tint", 0, 0, 1, 1, Vector4(0.1, 0.5, 0.2, 0.18), 40), label,
              Screen.Text("Camera Help", 0.2, 0.93, 0.8, 0.98, "A / D: other camera     E: leave", 28, Screen.WHITE, 41, UITextAlignX.Center) }
    Look(1)
end

function Update()
    if player == nil then return end
    if waitFrames > 0 then
        waitFrames -= 1
        return
    end
    if GameTime.timeScale == 0 then return end
    local now = Game.GetVariable("Health")
    if now < health then return Leave() end
    -- A frame later: the key that leaves mustn't press Use on this screen again.
    if leaving > 0 then
        leaving -= 1
        if leaving == 0 then Leave() end
        return
    end
    if Input.GetKeyDown(Key.E) then
        leaving = 1
        return
    end
    health = now
    if Input.GetKeyDown(Key.D) or Input.GetKeyDown(Key.Right) then Look(at + 1) end
    if Input.GetKeyDown(Key.A) or Input.GetKeyDown(Key.Left) then Look(at - 1) end
end
