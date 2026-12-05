-- Test only, never shipped: the Invulnerability post shader (Powerups.lua).
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 400 --lua PostShaderTest
-- Screenshots: ps_before.png, ps_invuln.png (inverted grey, gun too, status bar not),
-- ps_half.png (strength 0.5), ps_after.png (normal again).
-- Prints "POSTTEST ..." lines; the last line is "POSTTEST done".

local tic = 0
local req
local shot = ""
local done = false
local shader = "Shaders/Invulnerability.glsl"

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("POSTTEST " .. table.concat(parts, " "))
end

function FixedUpdate()
    tic = tic + 1
    if tic == 2 then
        req = Game.CreateEntity()
        req.transform.position = Vector3(0, -20000, 0)
        Global.GodMode = true
        if entity.rigidbody ~= nil then entity.rigidbody.velocity = Vector3(0, 0, 0) end
    elseif tic == 40 then shot = "ps_before"
    elseif tic == 45 then shot = ""; Game.SetVariable("Invulnerable", 1); log("invulnerable on")
    elseif tic == 60 then shot = "ps_invuln"
    elseif tic == 65 then shot = ""; Renderer.SetShaderParam(shader, "strength", 0.5)
    elseif tic == 75 then shot = "ps_half"
    elseif tic == 80 then shot = ""; Game.SetVariable("Invulnerable", 0); log("invulnerable off")
    elseif tic == 95 then shot = "ps_after"
    elseif tic == 100 then shot = ""; Renderer.SetShaderParam(shader, "nope", 1); Renderer.AddPostShader("Shaders/Missing.glsl")
    elseif tic == 110 then
        Renderer.ClearPostShaders()
        log("done")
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
