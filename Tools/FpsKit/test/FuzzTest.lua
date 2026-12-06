-- Test only, never shipped: the spectre fuzz (Shaders/Fuzz.glsl + the Stealth Worm's
-- Shader Mask 7 / Draw Only To Mask). Moves the gallery's Stealth Worm in front of the
-- player and takes screenshots.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 400 --lua FuzzTest
-- Screenshots: fz_none.png (no Fuzz shader: the worm is invisible),
-- fz_on.png (Fuzz: a darkened shimmer of the room), fz_dark.png (darkness 0.8).
-- The playtest harness doesn't load the project's default post shaders (the editor
-- and the exported game do), so this adds Fuzz itself, as the default list would.
-- Prints "FUZZTEST <check> PASS|FAIL ..." lines; the last line is "FUZZTEST done N/M".

local tic = 0
local results = {}
local req
local shot = ""
local done = false
local worm
local shader = "Shaders/Fuzz.glsl"

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("FUZZTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function PlaceWorm()
    if worm == nil or not worm.isValid then return end
    local forward = entity.transform.forward
    if entity.camera ~= nil then forward = entity.camera.forward end
    local flat = Vector3(forward.x, 0, forward.z)
    local length = math.sqrt(flat.x * flat.x + flat.z * flat.z)
    if length < 0.001 then flat = Vector3(0, 0, 1) else flat = Vector3(flat.x / length, 0, flat.z / length) end
    local p = entity.transform.position
    worm.transform.position = Vector3(p.x + flat.x * 110, p.y, p.z + flat.z * 110)
    if worm.rigidbody ~= nil then worm.rigidbody.velocity = Vector3(0, 0, 0) end
end

function FixedUpdate()
    tic = tic + 1
    if tic == 2 then
        req = Game.CreateEntity()
        req.transform.position = Vector3(0, -20000, 0)
        Global.GodMode = true
        if entity.rigidbody ~= nil then entity.rigidbody.velocity = Vector3(0, 0, 0) end
        worm = Game.FindEntity("Stealth Worm")
        check("gallery has a Stealth Worm", worm ~= nil)
        if worm ~= nil then
            check("worm is mask 7", worm.shaderMask == 7, worm.shaderMask)
            check("worm is Draw Only To Mask", worm.maskOnly == true)
        end
    end
    if tic >= 2 and tic < 120 then PlaceWorm() end

    if tic == 40 then shot = "fz_none"
    elseif tic == 45 then shot = ""; Renderer.AddPostShader(shader)
    elseif tic == 60 then shot = "fz_on"
    elseif tic == 65 then shot = ""; Renderer.SetShaderParam(shader, "darkness", 0.8)
    elseif tic == 80 then shot = "fz_dark"
    elseif tic == 85 then
        shot = ""
        Renderer.ClearPostShaders()
        local passed = 0
        for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
        log("done " .. passed .. "/" .. #results)
        done = true
    end
end

function Update()
    if req == nil then return end
    local commands = {}
    if shot ~= "" then commands[#commands + 1] = "SHOT=" .. shot end
    if done then commands[#commands + 1] = "DONE" end
    req.name = "BOT:|" .. table.concat(commands, ";")
end
