-- Test only, never shipped: checks the kit pieces made for playing Doom maps.
-- Needs a level staged by %TEMP%/wkf (wkf.exe stage <project.tilky>): Blank Base Level
-- with a Teleport Entity linedef 48 east of the player (to 64 west), a disabled
-- "Telefrag Zombie" on the landing spot, the Damage Floor 10 preset on the player's
-- floor with "Hurts Off"/"Hurts On" Lua Signals, and a disabled "Boss Test Zombie"
-- watched by a Boss Death prefab that signals "Exit Level".
-- Run: playtest <project.tilky> "Blank Base Level" <outDir> 6000 --lua WadKitTest
-- Prints "WADKIT <check> PASS|FAIL ..." lines; the last one is "WADKIT done <passed>/<total>".

local time = 0
local results = {}
local step = 1
local start, fogsBefore, healthMark

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("WADKIT " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    table.insert(results, ok)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Find(name) return Game.FindEntities(name)[1] end
local function Health() return Game.GetVariable("Health") end
local function Alive(e) return e ~= nil and e.isValid and e.monsterAI ~= nil and e.monsterAI.health > 0 end

local function CountFog()
    local n = 0
    for _, e in ipairs(Game.GetEntities()) do
        if e.isValid and string.find(e.name, "Teleport Fog", 1, true) then n = n + 1 end
    end
    return n
end

local steps = {
    -- Damage off first, so nothing else loses health.
    function()
        Game.Signal("Hurts Off")
        Global.GodMode = false
        start = entity.transform.position
        local z = Find("Telefrag Zombie")
        check("telefrag zombie found", z ~= nil)
        if z ~= nil then z.enabled = true end
        return true
    end,
    function() return time > 0.3 end,
    function()
        check("telefrag zombie alive before", Alive(Find("Telefrag Zombie")))
        fogsBefore = CountFog()
        return true
    end,
    -- Walk east over the line, a little each frame.
    function()
        local p = entity.transform.position
        if p.x < start.x - 30 then return true end -- teleported back west
        if time > 3 then
            check("teleported by the line", false, string.format("x %.1f (start %.1f)", p.x, start.x))
            return true
        end
        entity.transform.position = Vector3(p.x + 2, p.y, p.z)
        return false
    end,
    function()
        local p = entity.transform.position
        check("landed on the spot", math.abs(p.x - (start.x - 64)) < 2 and math.abs(p.z - start.z) < 2,
            string.format("%.1f %.1f, want %.1f %.1f", p.x, p.z, start.x - 64, start.z))
        check("teleport fog at both ends, once", CountFog() == fogsBefore + 2, CountFog() - fogsBefore .. " new")
        check("frozen after teleport", entity.hasPlayerController and not entity.playerController.isActive)
        return true
    end,
    function() return time > 0.2 end,
    function()
        local z = Find("Telefrag Zombie")
        check("telefragged", z == nil or not Alive(z), z ~= nil and z.isValid and ("health " .. z.monsterAI.health) or "gone")
        return true
    end,
    function() return time > 0.6 end,
    function()
        check("unfrozen after freezeTime", entity.hasPlayerController and entity.playerController.isActive)
        healthMark = Health()
        return true
    end,
    -- Hurts off: standing on Damage Floor 10 does nothing.
    function() return time > 2.0 end,
    function()
        check("no damage while Hurts is off", Health() == healthMark, healthMark .. " -> " .. Health())
        local s = Game.GetSectorAt(entity.transform.position)
        check("floor lacks Hurts", s ~= nil and not s:GetFloor(1):HasTag("Hurts"))
        Game.Signal("Hurts On")
        healthMark = Health()
        return true
    end,
    function() return time > 2.0 end,
    function()
        local s = Game.GetSectorAt(entity.transform.position)
        check("floor has Hurts again", s ~= nil and s:GetFloor(1):HasTag("Hurts"))
        local lost = healthMark - Health()
        -- 10 per 32 tics (0.914 s) over 2 s: 2 or 3 hits (armour may soak some)
        check("damage while Hurts is on", lost >= 10 and lost <= 30, healthMark .. " -> " .. Health())
        Game.Signal("Hurts Off")
        return true
    end,
    -- Boss Death: killing the last "Boss Test Zombie" fires Exit Level -> Intermission.
    function()
        check("no intermission yet", Game.GetVariable("MenuState") ~= 2)
        local z = Find("Boss Test Zombie")
        check("boss zombie found", z ~= nil)
        if z ~= nil then z.enabled = true end
        return true
    end,
    function() return time > 1.5 end, -- Boss Death looks again every second
    function()
        check("boss alive, no signal yet", Alive(Find("Boss Test Zombie")) and Game.GetVariable("MenuState") ~= 2)
        Global.ApplyDamage(Find("Boss Test Zombie"), 10000, entity)
        return true
    end,
    function()
        if Game.GetVariable("MenuState") == 2 then return true end
        if time > 3 then return true end
        return false
    end,
    function()
        local shown = Game.GetVariable("MenuState") == 2
        check("boss death shows the intermission", shown, "MenuState " .. tostring(Game.GetVariable("MenuState")))
        if not shown then
            -- Tells a Boss Death fault from an Intermission one.
            local z = Find("Boss Test Zombie")
            log("boss zombie after the kill:", z == nil and "gone" or (z.isValid and ("health " .. z.monsterAI.health .. " state " .. tostring(z.monsterAI.state)) or "invalid"))
            local watcher = Find("Boss Death")
            local s = watcher ~= nil and watcher:GetScript("BossDeath") or nil
            log("boss death script:", s ~= nil and s.isValid and (tostring(s.enemy) .. " / " .. tostring(s.signal)) or "missing")
            Game.Signal("Exit Level")
        end
        return true
    end,
    function() return time > 0.5 end,
    function()
        check("intermission shown after Exit Level", Game.GetVariable("MenuState") == 2, "MenuState " .. tostring(Game.GetVariable("MenuState")))
        return true
    end,
}

function Update()
    if step > #steps then return end
    time = time + GameTime.unscaledDeltaTime
    if steps[step]() then
        step = step + 1
        time = 0
        if step > #steps then
            local passed = 0
            for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
            log("done", passed .. "/" .. #results)
        end
    end
end
