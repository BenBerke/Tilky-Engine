-- Test only, never shipped: the Damage field on DoomMonster sets what every kind of
-- attack does, and 0 keeps Doom's rolls.
-- Run: playtest <project.tilky> "Prefab Gallery" <outDir> 9000 --lua EnemyDamageTest
-- Prints "EDTEST <check> PASS|FAIL ..." lines; the last one is "EDTEST done <passed>/<total>".

local SET = 7
-- name, distance, damage set, what one hit may do, hits wanted
local CASES = {
    { "Zombie", 150, SET, "bullet", 2 },
    { "Serpentipede", 45, SET, "claw", 2 },
    { "Serpentipede", 300, SET, "fireball", 2 },
    { "Deadflare", 250, SET, "charge", 2 },
    { "Assault Tripod", 400, SET, "rocket", 3, blast = true },
    { "Necromancer", 300, SET, "fire", 1 },
    { "Assault Tripod", 400, 0, "Doom rocket", 1, blast = true, doom = true },
    { "Serpentipede", 300, 0, "Doom fireball", 2, doom = true },
}

local case, t, monster, base = 0, 0, nil, nil
local hits, passed, total = {}, 0, 0

local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    Debug.LogWarning("EDTEST " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

local function Next()
    if monster ~= nil and monster.isValid then monster:Destroy() end
    case, t, hits = case + 1, 0, {}
    local c = CASES[case]
    if c == nil then
        Debug.LogWarning("EDTEST done " .. passed .. "/" .. total)
        return
    end
    entity.transform.position = base
    monster = Game.CreateEntity(Game.FindEntities(c[1])[1], base + Vector3(0, 0, c[2]), mathT.QuaternionFromEuler(0, 180, 0))
    monster.monsterAI.isActive = true
    if monster.pathfinder ~= nil then monster.pathfinder.isActive = true end
end

function FixedUpdate()
    t = t + 1
    if base == nil then
        if t < 10 then return end
        Global.GodMode = true
        local real = Global.ApplyDamage
        Global.ApplyDamage = function(target, amount, attacker, from)
            if monster ~= nil and attacker ~= nil and attacker.isValid and attacker.id == monster.id and target.id == entity.id then
                hits[#hits + 1] = { amount = amount, tic = t }
            end
            return real(target, amount, attacker, from)
        end
        base = Vector3(700, entity.transform.position.y, 1550)
        if entity.playerController ~= nil then entity.playerController.isActive = false end
        Next()
        return
    end
    local c = CASES[case]
    if c == nil then return end
    if t == 2 then
        monster:GetScript("DoomMonster").damage = c[3]
        monster.monsterAI:Wake(entity)
    end
    entity.transform.position = base
    -- A little longer after the last hit, so a second one from its blast is seen too.
    local last = hits[#hits]
    if (#hits >= c[5] and t - last.tic > 5) or t > 1500 then
        local ok, seen, same = #hits > 0, {}, false
        for i, h in ipairs(hits) do
            seen[i] = h.amount
            if i > 1 and h.tic - hits[i - 1].tic <= 2 then same = true end
            if c.doom then
                if not c.blast and (h.amount % 3 ~= 0 or h.amount > 24) then ok = false end
            elseif c.blast then
                if h.amount > SET then ok = false end
            elseif h.amount ~= SET then ok = false end
        end
        if c.blast and c.doom then ok = ok and same elseif c.blast then ok = ok and not same and hits[1].amount == SET end
        check(c[4], ok, table.concat(seen, " "))
        Next()
    end
end
