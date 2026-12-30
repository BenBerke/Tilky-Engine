-- Scripts/Player/Powerups.lua
--
-- ONE JOB: what four of Doom's power-ups do that events can't.
--
--   Invulnerability        while Invulnerable isn't 0, the view is drawn in
--                          inverted grey (the invulnerabilityShader post shader).
--                          The weapon gets it too; the status bar doesn't.
--   Partial Invisibility   while Invisible isn't 0, the weapon in your hands
--                          turns into Doom's fuzz (the invisibilityShader post
--                          shader). Nothing else changes: monsters still see
--                          and aim at you normally.
--   Vision Goggles         while LightAmp isn't 0, every sector is drawn at full
--                          light (Renderer.SetFullbright). The green tint is the
--                          HUD layout's "Vision Goggles Tint" image.
--   Computer Map           RevealMap() marks every wall as seen, so the automap
--                          (Tab) shows the whole level. Walls ticked Secret on
--                          the automap stay hidden, as in Doom. Lasts until the
--                          level ends.
--
-- The pickups and their timers are events: Invulnerable, Invisible and LightAmp are switched
-- on and off by the player's "Get ..." and "End ..." dispatches, and the Computer
-- Map pickup calls the player's "Get Computer Map" dispatch, which calls RevealMap.

@tooltip "Event variable that says if Invulnerability is on. 0: off. Anything else: on."
public string invulnerableVariable = "Invulnerable"
@tooltip "Post shader for the view during Invulnerability: Shaders/Invulnerability.glsl."
public Shader invulnerabilityShader
@tooltip "Event variable that says if Partial Invisibility is on. 0: off. Anything else: on."
public string invisibleVariable = "Invisible"
@tooltip "Post shader for the weapon during Partial Invisibility: Shaders/Partial Invisibility.glsl."
public Shader invisibilityShader
@tooltip "The weapon's Shader Mask while invisible. Must be the same as the shader's mask."
public int invisibleMask = 8
@tooltip "Event variable that says if the Vision Goggles are on. 0: off. Anything else: on."
public string lightAmpVariable = "LightAmp"
@tooltip "How solid the weapon looks while invisible, 0 to 1. Only used if Invisibility Shader is empty."
public number invisibleAlpha = 0.5

local thirdPerson = false  -- the player's body is seen, so it's what turns invisible
local revealedWalls = nil  -- walls RevealMap marked that weren't seen yet, so HideMap can undo it
local wasLightAmp = nil    -- nil: not checked yet this level
local wasInvulnerable = false -- the shader is on (every level starts without it)
local wasFuzzy = false        -- the invisibility shader is on (the same)

-- ── The computer map ────────────────────────────────────────────────────────

-- Every sector that can be reached from an entity's sector through neighbours.
-- Lua can't list a level's sectors, so this starts from every entity (the player,
-- monsters, items, teleport destinations), which finds the closed-off ones too.
local function AllSectors()
    local found = {}
    local list = {}
    local queue = {}
    local function Visit(sector)
        if sector == nil or not sector.isValid or found[sector.id] then return end
        found[sector.id] = true
        list[#list + 1] = sector
        queue[#queue + 1] = sector
    end

    for _, other in ipairs(Game.GetEntities()) do
        if other.transform ~= nil then Visit(Game.GetSectorAt(other.transform.position)) end
    end
    local head = 1
    while head <= #queue do
        local sector = queue[head]
        head = head + 1
        for i = 1, sector.neighborCount do Visit(sector:GetNeighbor(i)) end
    end
    return list
end

public function RevealMap()
    if revealedWalls ~= nil then return end
    revealedWalls = {}
    for _, sector in ipairs(AllSectors()) do
        for i = 1, sector.wallCount do
            local wall = sector:GetWall(i)
            if not wall.automapSecret and not wall.automapSeen then
                wall.automapSeen = true
                revealedWalls[#revealedWalls + 1] = wall
            end
        end
    end
end

-- Takes back what RevealMap showed; walls really seen since stay. The idbeholda cheat.
public function HideMap()
    if revealedWalls == nil then return end
    for _, wall in ipairs(revealedWalls) do
        if wall.isValid then wall.automapSeen = false end
    end
    revealedWalls = nil
end

public function HasMap()
    return revealedWalls ~= nil
end

-- ── Callbacks ───────────────────────────────────────────────────────────────

local function SetAlpha(view, alpha)
    if view == nil or not view.isValid then return end
    local sprite = view.uiSprite or view.sprite
    if sprite == nil then return end
    local color = sprite.color
    if color.w ~= alpha then sprite.color = Vector4(color.x, color.y, color.z, alpha) end
end

-- Puts a HUD view in the shader mask (fuzzy = true) or back out of it. Draw Only
-- To Mask leaves the weapon unpainted, so the shader shows the room behind it.
-- Back out always means mask 0, so a level change in the middle can't leave it on.
local function SetFuzzy(view, fuzzy)
    if view == nil or not view.isValid then return end
    local mask = fuzzy and invisibleMask or 0
    if view.shaderMask ~= mask then view.shaderMask = mask end
    if view.maskOnly ~= fuzzy then view.maskOnly = fuzzy end
end

local function HasShader(shader)
    return shader ~= nil and shader ~= ""
end

function Start()
    thirdPerson = Aim.IsThirdPerson(entity)

    -- Fullbright belongs to the session, not the level: if the goggles were on when
    -- the last level ended, turn it off (Update turns it back on if they still are).
    if Global.GogglesFullbright then
        Renderer.SetFullbright(false)
        Global.GogglesFullbright = false
    end
end

function Update()
    -- Partial Invisibility: the fuzz shader if there is one, half see-through if not.
    -- Set every frame (it only writes on a change), as the HUD views can be new
    -- after a level change.
    local invisible = Game.GetVariable(invisibleVariable) ~= 0
    local fuzzy = invisible and HasShader(invisibilityShader)
    local alpha = (invisible and not fuzzy) and invisibleAlpha or 1
    SetAlpha(Global.WeaponView, alpha)
    SetAlpha(Global.ActionView, alpha)
    SetFuzzy(Global.WeaponView, fuzzy)
    SetFuzzy(Global.ActionView, fuzzy)
    if thirdPerson then
        SetAlpha(entity, alpha)
        SetFuzzy(entity, fuzzy)
    end

    -- Every level starts with the project's post shaders, so wasFuzzy starts false too.
    if fuzzy ~= wasFuzzy then
        wasFuzzy = fuzzy
        if fuzzy then
            Renderer.AddPostShader(invisibilityShader)
            Renderer.SetShaderParam(invisibilityShader, "mask", invisibleMask)
        else
            Renderer.RemovePostShader(invisibilityShader)
        end
    end

    local lightAmp = Game.GetVariable(lightAmpVariable) ~= 0
    if lightAmp ~= wasLightAmp then
        wasLightAmp = lightAmp
        -- Only switch it off if the goggles switched it on, so the runtime editor's
        -- own Fullbright toggle isn't undone at every level start.
        if lightAmp or Global.GogglesFullbright then Renderer.SetFullbright(lightAmp) end
        Global.GogglesFullbright = lightAmp
    end

    local invulnerable = Game.GetVariable(invulnerableVariable) ~= 0
    if invulnerable ~= wasInvulnerable then
        wasInvulnerable = invulnerable
        if invulnerable then
            Renderer.AddPostShader(invulnerabilityShader)
        else
            Renderer.RemovePostShader(invulnerabilityShader)
        end
    end
end
