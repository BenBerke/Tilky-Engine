-- Test only, never shipped: an enemy's drop hops up and falls, as in source ports.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 1500 --lua DropTest
-- In another level (Test FPS's E1M1) it kills the first Zombie and Shotgun Zombie
-- already in the map instead of spawning copies near the player.
-- Prints "DROPTEST <check> PASS|FAIL ..." lines; the last line is "DROPTEST done N/M".

local tic = 0
local results = {}
local cases = {}   -- { name, enemy, item, start, peak, floor, landTic, path }

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("DROPTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function Spawn(name, dx, dz)
    local model = Game.FindEntities(name)[1]
    local p = entity.transform.position
    local e = Game.CreateEntity(model, Vector3(p.x + dx, p.y, p.z + dz))
    e.monsterAI.isActive = true -- the gallery's own are switched off
    return e
end

-- The newest entity with this name that isn't the gallery's own.
local function Newest(name, known)
    for _, e in ipairs(Game.FindEntities(name)) do
        if not known[e.id] then return e end
    end
    return nil
end

function FixedUpdate()
    tic = tic + 1
    if tic == 2 then
        Global.GodMode = true
        if entity.playerController ~= nil then entity.playerController.isActive = false end
        local gallery = Game.levelName == "Prefab Gallery"
        if gallery then
            local p = entity.transform.position
            entity.transform.position = Vector3(700, p.y, 1550)
        end
        cases = {
            { name = "Zombie", drop = "Clip", dx = -150, dz = 200 },
            { name = "Shotgun Zombie", drop = "Shotgun", dx = 150, dz = 200 },
        }
        for _, c in ipairs(cases) do
            c.known = {}
            for _, e in ipairs(Game.FindEntities(c.drop)) do c.known[e.id] = true end
            if gallery then c.enemy = Spawn(c.name, c.dx, c.dz) else c.enemy = Game.FindEntities(c.name)[1] end
        end
    end
    if tic == 10 then
        for _, c in ipairs(cases) do
            c.diedAt = c.enemy.transform.position
            Global.ApplyDamage(c.enemy, 1000, entity)
        end
    end
    if tic > 10 then
        for _, c in ipairs(cases) do
            if c.item == nil then
                c.item = Newest(c.drop, c.known)
                if c.item ~= nil then
                    c.start = c.item.transform.position
                    local sector = Game.GetSectorAt(c.start)
                    c.floor = sector:GetFloorHeightAt(c.start)
                    c.peak = c.start.y
                    c.firstTic = tic
                    c.heights = {}
                end
            elseif c.item.isValid and c.landTic == nil then
                local y = c.item.transform.position.y
                c.heights[#c.heights + 1] = string.format("%.0f", y - c.floor)
                if y > c.peak then c.peak = y end
                if y <= c.floor + 0.01 and tic > c.firstTic + 1 then c.landTic = tic end
            end
        end
    end
    if tic == 200 then
        for _, c in ipairs(cases) do
            if c.item == nil then
                check(c.name .. " drops a " .. c.drop, false, "nothing dropped")
            else
                check(c.name .. " drops a " .. c.drop, true)
                check(c.drop .. " starts 16 up", math.abs(c.start.y - c.diedAt.y - 16) < 0.5,
                      string.format("%.1f above where it died", c.start.y - c.diedAt.y))
                local hop = c.peak - c.start.y
                -- 5 to 9 units a tic, 1 less each tic: it climbs 5 to 45 more.
                check(c.drop .. " hops up", hop >= 4.9 and hop <= 46, string.format("%.1f higher", hop))
                check(c.drop .. " lands", c.landTic ~= nil, c.landTic and ((c.landTic - c.firstTic) .. " tics in the air") or "never")
                local p = c.item.transform.position
                local moved = math.sqrt((p.x - c.start.x) ^ 2 + (p.z - c.start.z) ^ 2)
                check(c.drop .. " slides only a little", moved <= 40, string.format("%.1f units", moved))
                check(c.drop .. " is on Height Mode Floor again", c.item.transform.heightMode == HeightMode.Floor,
                      tostring(c.item.transform.heightMode))
                log(c.drop, "heights above the floor by tic:", table.concat(c.heights, " ", 1, math.min(#c.heights, 40)))
            end
        end
        local passed = 0
        for _, r in ipairs(results) do if r then passed = passed + 1 end end
        log("done", passed .. "/" .. #results)
    end
end
