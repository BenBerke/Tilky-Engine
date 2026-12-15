-- Test only, never shipped: firing the Super Shotgun plays its open, load and close
-- sounds (frame events on Super Shotgun Fire.fpk calling WeaponView.lua's PlayFrameSound).
-- Run: playtest <project.tilky> "Blank Base Level" <outDir> 220 --lua SsgSoundTest
-- Last line "SSGTEST done N/4".
local frame = 0
local req = nil
local heard = {}
local original = nil

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("SSGTEST " .. table.concat(parts, " "))
end

local function Shown()
    local view = Global.WeaponView
    if view == nil or not view.isValid then return "" end
    return view.flipbook.flipbookFileName
end

function Update()
    frame = frame + 1
    if frame == 2 then
        original = Audio.Play2D
        Audio.Play2D = function(sound, ...)
            heard[#heard + 1] = { sound = sound, frame = frame }
            return original(sound, ...)
        end
        req = Game.CreateEntity()
        req.name = "BOT:|"
        Global.GodMode = true
        Game.SetVariable("HasSuperShotgun", 1)
        Game.SetVariable("Shells", 20)
    end
    if frame == 10 then req.name = "BOT:3|" end
    if frame == 13 then req.name = "BOT:|" end
    if frame == 40 and Shown() ~= "Animations/Weapons/Super Shotgun Ready.fpk" then req.name = "BOT:3|" end
    if frame == 43 then req.name = "BOT:|" end
    if frame == 80 then log("up:", Shown()); heard = {}; req.name = "BOT:LCtrl|" end
    if frame == 84 then req.name = "BOT:|" end
    if frame == 200 then
        local got = {}
        for _, h in ipairs(heard) do log("heard", h.frame, h.sound); got[h.sound] = true end
        local n = 0
        for _, s in ipairs({ "super shotgun.wav", "super shotgun open.wav", "super shotgun load.wav", "super shotgun close.wav" }) do
            local ok = got["Sounds/Weapons/" .. s] == true
            if ok then n = n + 1 end
            log(s, ok and "PASS" or "FAIL")
        end
        log("done", n .. "/4")
    end
end
