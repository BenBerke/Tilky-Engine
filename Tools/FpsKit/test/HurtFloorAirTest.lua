-- Test only, never shipped: a damaging floor hurts a player who stands on it, and
-- not one who is in the air over it.
-- Run: playtest <project.tilky> "Level 2 - Keys" <outDir> 3000 --lua HurtFloorAirTest
--      (also "Advanced 2 - The Sludge Works", whose floor isn't linked to a preset, with
--      PT_PLAYER_PREFAB="Extras/Prefabs/Player/Modern Player.prefab")
-- Prints "HURTAIR <check> PASS|FAIL ..." lines; the last one is "HURTAIR done <passed>/<total>".

local time, step, passed, total = 0, 1, 0, 0
local pool, mark

local function log(text) Debug.LogWarning("HURTAIR " .. text) end
local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    log(name .. (ok and " PASS " or " FAIL ") .. detail)
end
local function Health() return Game.GetVariable("Health") end

-- Over the middle of the pool, `up` units above its floor.
local function Hold(up)
    entity.transform.position = Vector3(pool.x, pool.y + up, pool.z)
    entity.rigidbody.velocity = Vector3(0, 0, 0)
end

local steps = {
    function()
        if time < 0.5 then return false end
        -- Points to try: Level 2's Toxic Pool, then Advanced 2's Sludge.
        for _, p in ipairs({ Vector3(0, 0, 288), Vector3(200, 0, 700) }) do
            local s = Game.GetSectorAt(p)
            if s ~= nil and s:GetFloor(1):HasTag("Hurts") then
                pool = Vector3(p.x, s:GetFloor(1).floorHeight, p.z)
            end
        end
        check("pool found", pool ~= nil, tostring(pool))
        if pool == nil then step = 99 return false end
        -- No monsters: only the floor may hurt.
        for _, e in ipairs(Game.GetEntities()) do
            if e.isValid and e.monsterAI ~= nil then e.enabled = false end
        end
        return true
    end,
    function() -- shots already in the air
        Hold(60)
        mark = Health()
        return time > 1.5
    end,
    function()
        Hold(60)
        return time > 3.2
    end,
    function()
        local s = Game.GetSectorAt(entity.transform.position)
        check("in the air over it", s ~= nil and s:GetFloor(1):HasTag("Hurts") and not entity.rigidbody.isGrounded,
            tostring(entity.transform.position))
        check("no damage in the air", Health() == mark, mark .. " -> " .. Health())
        return true
    end,
    function() return time > 3.2 end, -- falls in and stands there
    function()
        check("standing in it", entity.rigidbody.isGrounded, tostring(entity.transform.position))
        check("damage on the floor", Health() < mark, mark .. " -> " .. Health())
        return true
    end,
}

function Update()
    if step > #steps then
        if step < 1000 then log("done " .. passed .. "/" .. total) step = 1000 end
        return
    end
    time = time + GameTime.deltaTime
    if steps[step]() then step = step + 1 time = 0 end
end
