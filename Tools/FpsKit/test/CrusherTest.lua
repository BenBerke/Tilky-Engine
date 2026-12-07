-- Test only, never shipped: checks the Crusher preset (Scripts/World/Crusher.lua).
-- Needs a level staged by %TEMP%/crush (crush.exe stage <project.tilky>): Blank Base
-- Level with the Crusher preset on the player's room, Lua Signal events named like
-- its dispatches, and two disabled Zombies and a disabled dropped Stimpack.
-- Run: playtest <project.tilky> "Blank Base Level" <outDir> 9000 --lua CrusherTest
-- Prints "CRUSHTEST <check> PASS|FAIL ..." lines; the last one is "CRUSHTEST done <passed>/<total>".
-- Doom's numbers: 35 units/s, 1/8 of it while squeezing, stops 8 above the floor,
-- 10 damage every 4 tics (87.5 a second).

-- The room's own heights, read at the start: TOP is its ceiling, BOTTOM its floor + 8.
local TOP, BOTTOM, PLAYER_HEIGHT = nil, nil, 56

local req
local time = 0
local results = {}
local step = 1
local sector
local mark = {}

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("CRUSHTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    table.insert(results, ok)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function near(value, expected, slack) return value ~= nil and math.abs(value - expected) <= slack end
local function Ceiling() return sector:GetFloor(1).ceilingHeight end
local function Floor() return sector:GetFloor(1).floorHeight end
local function Health() return Game.GetVariable("Health") end
local function Find(name) return Game.FindEntities(name)[1] end

-- Each step runs every frame until it returns true; `time` restarts for the next.
local steps = {
    function()
        sector = Game.GetSectorAt(entity.transform.position)
        check("crusher sector found", sector ~= nil)
        TOP, BOTTOM = Ceiling(), sector:GetFloor(1).floorHeight + 8
        log("room", "top", TOP, "bottom", BOTTOM)
        -- Longest trips, with time to spare: all the way down (slow for the last
        -- PLAYER_HEIGHT) or all the way up.
        mark.downLimit = (TOP - BOTTOM) / 35 + PLAYER_HEIGHT / (35 / 8) + 5
        mark.upLimit = (TOP - BOTTOM) / 35 + 5
        Game.SetVariable("Health", 100000)
        Game.Signal("Start Crusher")
        return true
    end,
    function()
        -- Short rooms squeeze the player within a second: measure early.
        if time >= 0.1 and mark.c0 == nil then mark.c0 = Ceiling() end
        if time < 0.6 then return false end
        local rate = (mark.c0 - Ceiling()) / 0.5
        check("comes down at 35 a second", near(rate, 35, 2), rate)
        return true
    end,
    function() return Ceiling() - sector:GetFloor(1).floorHeight < PLAYER_HEIGHT - 2 end,
    function()
        if mark.c1 == nil then mark.c1, mark.h1 = Ceiling(), Health() end
        if time < 2 then return false end
        local rate = (mark.c1 - Ceiling()) / time
        local hurt = (mark.h1 - Health()) / time
        check("squeezing the player slows it to 1/8", near(rate, 35 / 8, 0.8), rate)
        check("the player takes about 87.5 a second", near(hurt, 87.5, 15), hurt)
        mark.min = Ceiling()
        return true
    end,
    function()
        local c = Ceiling()
        if c < mark.min then mark.min = c; return false end
        if c > mark.min + 1 then
            check("stops 8 above the floor", near(mark.min, BOTTOM, 0.6), mark.min)
            return true
        end
        return time > mark.downLimit
    end,
    function()
        if mark.c2 == nil and time > 0.1 then mark.c2 = Ceiling() end
        if time < 0.6 then return false end
        local rate = (Ceiling() - mark.c2) / 0.5
        check("goes back up at 35 a second", near(rate, 35, 2), rate)
        mark.max = Ceiling()
        return true
    end,
    function()
        local c = Ceiling()
        if c > mark.max then mark.max = c; return false end
        if c < mark.max - 1 then
            check("turns round at the top and comes down again", near(mark.max, TOP, 0.6), mark.max)
            return true
        end
        return time > mark.upLimit
    end,
    function()
        if time < 0.5 then return false end
        Game.Signal("Stop Crusher")
        mark.c3, mark.h3 = Ceiling(), Health()
        return true
    end,
    function()
        if time < 2 then return false end
        check("Stop Crusher freezes it", near(Ceiling(), mark.c3, 0.05), mark.c3 .. " -> " .. Ceiling())
        Game.Signal("Start Crusher")
        mark.c4 = Ceiling()
        -- Still squeezing the player (a short room): it carries on at the slow speed.
        mark.speed4 = mark.c4 - sector:GetFloor(1).floorHeight < PLAYER_HEIGHT and 35 / 8 or 35
        return true
    end,
    function()
        if time < 0.5 then return false end
        local rate = (mark.c4 - Ceiling()) / time
        check("Start Crusher carries on down", near(rate, mark.speed4, mark.speed4 * 0.1), rate .. " want " .. mark.speed4)
        Game.Signal("Raise Crusher")
        return true
    end,
    function()
        if Ceiling() >= TOP - 0.01 and mark.top == nil then mark.top = time end
        if mark.top ~= nil and time > mark.top + 2 then
            check("Raise Crusher goes up and stays", near(Ceiling(), TOP, 0.01), Ceiling())
            return true
        end
        if time > mark.upLimit then check("Raise Crusher goes up and stays", false, Ceiling()); return true end
        return false
    end,
    function()
        -- Something to squash: a corpse, a live zombie, a dropped item.
        for _, name in ipairs({ "Crush Zombie A", "Crush Zombie B", "Crush Item" }) do
            local e = Find(name)
            if e ~= nil then e.enabled = true end
        end
        return true
    end,
    function()
        if time < 0.5 then return false end
        local a = Find("Crush Zombie A")
        a:GetScript("DoomMonster"):Damage(1000, nil)
        Game.SetVariable("Health", 100000)
        Game.Signal("Lower And Crush")
        mark.bottom = nil
        return true
    end,
    function()
        if mark.bottom == nil and Ceiling() <= BOTTOM + 0.01 then mark.bottom = time end
        if mark.bottom ~= nil and time > mark.bottom + 2 then
            check("Lower And Crush stays down", near(Ceiling(), BOTTOM, 0.01), Ceiling())
            local a, b, item = Find("Crush Zombie A"), Find("Crush Zombie B"), Find("Crush Item")
            check("the live zombie was crushed to death", b ~= nil and b.monsterAI.health <= 0, b and b.monsterAI.health)
            check("the corpse burst", a ~= nil and a.sprite ~= nil and not a.sprite.isActive, a and a.sprite and tostring(a.sprite.isActive))
            check("the crushed zombie's corpse burst too", b ~= nil and b.sprite ~= nil and not b.sprite.isActive)
            local why = ""
            if item ~= nil and item.isValid then
                local inside = false
                for _, e in ipairs(sector:GetEntities()) do if e.id == item.id then inside = true end end
                local c = item.collider
                why = "pos " .. tostring(item.transform.position) .. " scale " .. tostring(item.transform.scale)
                      .. " collider " .. (c and (tostring(c.type) .. " " .. tostring(c.scale)) or "none")
                      .. " inSector " .. tostring(inside) .. " dropped " .. tostring(item:GetScript("DroppedItem").isValid)
                      .. " floor " .. tostring(sector:GetFloorIndexAt(item.transform.position))
            end
            check("the dropped item was destroyed", item == nil or not item.isValid, why)
            check("the player survived (health set high)", Health() > 0, Health())
            Game.Signal("Crush Once")
            mark.top = nil
            return true
        end
        if time > mark.downLimit then check("Lower And Crush reaches the bottom", false, Ceiling()); return true end
        return false
    end,
    function()
        if Ceiling() >= TOP - 0.01 and mark.top == nil then mark.top = time end
        if mark.top ~= nil and time > mark.top + 2 then
            check("Crush Once goes back up and waits at the top", near(Ceiling(), TOP, 0.01), Ceiling())
            Game.SetVariable("Health", 100000)
            mark.floorStart = Floor()
            Game.Signal("Raise Floor And Crush")
            mark.raised = nil
            return true
        end
        if time > mark.downLimit + mark.upLimit then check("Crush Once comes back up", false, Ceiling()); return true end
        return false
    end,
    -- Doom's floor crushers (55/56/65/94): the floor rises to 8 under the ceiling.
    function()
        if mark.raised == nil and Floor() >= TOP - 8 - 0.01 then mark.raised = time end
        if mark.raised ~= nil and time > mark.raised + 1 then
            check("Raise Floor And Crush stops 8 under the ceiling", near(Floor(), TOP - 8, 0.01), Floor())
            check("the ceiling stayed put", near(Ceiling(), TOP, 0.01), Ceiling())
            check("the floor squeezed the player", Health() < 100000, Health())
            return true
        end
        if time > (TOP - mark.floorStart) / 35 * 3 + 2 then
            check("Raise Floor And Crush reaches the top", false, Floor())
            return true
        end
        return false
    end,
}

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
end

function Update()
    time = time + GameTime.deltaTime
    local command = ""

    if step <= #steps then
        if steps[step]() then
            step = step + 1
            time = 0
        end
        -- A picture of the view while the ceiling is down on the player.
        if sector ~= nil and Ceiling() < 20 and not mark.shot then
            mark.shot = true
            command = "SHOT=squeezed"
        end
    else
        local passed = 0
        for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
        log("done", passed .. "/" .. #results)
        req.name = "BOT:|DONE"
        return
    end

    req.name = "BOT:|" .. command
end
