-- Test only, never shipped: the Partial Invisibility, Vision Goggles and Computer Map
-- pickups. Walks the player onto each gallery copy and checks what it did.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 1500 --lua PowerupsTest
-- Screenshots: pw_before.png, pw_goggles.png (green + fullbright, fuzzy weapon), pw_after.png.
-- Prints "POWERTEST <check> PASS|FAIL ..." lines; the last line is "POWERTEST done N/M".

local tic = 0
local results = {}
local req
local shot = ""
local done = false
local startPos

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("POWERTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function near(a, b) return a ~= nil and math.abs(a - b) < 0.01 end

local function Walls()
    -- Same walk as Powerups.lua: entities' sectors, then neighbours.
    local found, list, queue = {}, {}, {}
    local function Visit(s)
        if s == nil or not s.isValid or found[s.id] then return end
        found[s.id] = true
        queue[#queue + 1] = s
    end
    for _, e in ipairs(Game.GetEntities()) do
        if e.transform ~= nil then Visit(Game.GetSectorAt(e.transform.position)) end
    end
    local head = 1
    while head <= #queue do
        local s = queue[head]
        head = head + 1
        for i = 1, s.neighborCount do Visit(s:GetNeighbor(i)) end
        for i = 1, s.wallCount do list[#list + 1] = s:GetWall(i) end
    end
    return list
end

local function CountSeen()
    local seen, total, secret = 0, 0, 0
    for _, w in ipairs(Walls()) do
        total = total + 1
        if w.automapSecret then secret = secret + 1 end
        if w.automapSeen then seen = seen + 1 end
    end
    return seen, total, secret
end

local pickups = {}
local function StandOn(name)
    local p = Game.FindEntities(name)[1]
    pickups[name] = p
    if p == nil then check(name .. " exists", false) return end
    local at = p.transform.position
    entity.transform.position = Vector3(at.x, entity.transform.position.y, at.z)
    if entity.rigidbody ~= nil then entity.rigidbody.velocity = Vector3(0, 0, 0) end
end

local function Gone(name)
    local p = pickups[name]
    return p ~= nil and not p.isValid
end

function FixedUpdate()
    tic = tic + 1
    if tic == 2 then
        req = Game.CreateEntity()
        req.transform.position = Vector3(0, -20000, 0)
        Global.GodMode = true
        startPos = entity.transform.position
        Game.SetVariable("Health", 100)
        if entity.playerController ~= nil then entity.playerController.isActive = false end
    elseif tic == 10 then
        check("Invisible starts 0", Game.GetVariable("Invisible") == 0)
        check("LightAmp starts 0", Game.GetVariable("LightAmp") == 0)
        local view = Global.WeaponView
        check("weapon solid", view ~= nil and near(view.uiSprite.color.w, 1), view and view.uiSprite.color.w)
        shot = "pw_before"
    elseif tic == 20 then
        shot = ""
        StandOn("Partial Invisibility")
    elseif tic == 40 then
        check("invisibility picked up", Gone("Partial Invisibility"))
        check("Invisible = 1", Game.GetVariable("Invisible") == 1)
        local view = Global.WeaponView
        -- The fuzz (Shaders/Partial Invisibility.glsl): the weapon is only in the
        -- shader mask (8), not painted; its colour stays solid.
        check("weapon fuzzy (mask 8, mask only)", view ~= nil and view.shaderMask == 8 and view.maskOnly,
              view and (tostring(view.shaderMask) .. " " .. tostring(view.maskOnly)))
        check("weapon colour stays solid", view ~= nil and near(view.uiSprite.color.w, 1), view and view.uiSprite.color.w)
        local action = Global.ActionView
        check("action view fuzzy too", action == nil or (action.shaderMask == 8 and action.maskOnly))
        StandOn("Vision Goggles")
    elseif tic == 60 then
        check("goggles picked up", Gone("Vision Goggles"))
        check("LightAmp = 1", Game.GetVariable("LightAmp") == 1)
        local tint = Game.FindEntity("Vision Goggles Tint")
        check("green tint on", tint ~= nil and near(tint.uiSprite.color.w, 0.14), tint and tint.uiSprite.color.w)
        for _, w in ipairs(Walls()) do w.automapSeen = false end
        StandOn("Computer Map")
    elseif tic == 66 then
        -- back to where the "before" shot was taken, for the goggles shot
        entity.transform.position = startPos
    elseif tic == 80 then
        check("map picked up", Gone("Computer Map"))
        local seen, total = CountSeen()
        local powerups = entity:GetScript("Powerups")
        check("HasMap", powerups.isValid and powerups:HasMap())
        check("map reveals every wall", seen == total, "seen " .. seen .. " of " .. total)
        powerups:HideMap()
        seen = CountSeen()
        check("HideMap takes back what it showed", not powerups:HasMap() and seen < total, "seen " .. seen .. " of " .. total)

        -- In one tick, so the renderer's seen pass can't mark anything in between.
        local walls = Walls()
        for _, w in ipairs(walls) do w.automapSeen = false end
        walls[1].automapSecret = true
        powerups:RevealMap()
        local seenNow, totalNow, secret = CountSeen()
        check("secret wall stays hidden", not walls[1].automapSeen and seenNow == totalNow - 1 and secret == 1,
              "seen " .. seenNow .. " of " .. totalNow)
        powerups:HideMap()
        check("HideMap clears all it set", CountSeen() == 0)
        walls[1].automapSecret = false
        powerups:RevealMap()
        shot = "pw_goggles"
    elseif tic == 90 then
        shot = ""
        -- What the End dispatches do.
        Game.SetVariable("Invisible", 0)
        Game.SetVariable("LightAmp", 0)
    elseif tic == 100 then
        local view = Global.WeaponView
        check("weapon solid again", view ~= nil and near(view.uiSprite.color.w, 1), view and view.uiSprite.color.w)
        check("weapon out of the mask", view ~= nil and view.shaderMask == 0 and not view.maskOnly,
              view and (tostring(view.shaderMask) .. " " .. tostring(view.maskOnly)))
        local worm = Game.FindEntity("Stealth Worm")
        check("Stealth Worm is mask 7, mask only", worm ~= nil and worm.shaderMask == 7 and worm.maskOnly,
              worm and (tostring(worm.shaderMask) .. " " .. tostring(worm.maskOnly)))
        local tint = Game.FindEntity("Vision Goggles Tint")
        check("green tint off", tint ~= nil and near(tint.uiSprite.color.w, 0), tint and tint.uiSprite.color.w)
        shot = "pw_after"
    elseif tic == 110 then
        local passed = 0
        for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
        log("done", passed .. "/" .. #results)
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
