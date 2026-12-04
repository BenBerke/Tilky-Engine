-- Test only, never shipped: wakes every monster in the level and watches them.
-- Run: playtest <project.tilky> "<level>" <outDir> 3000 --lua WakeAllCheck
-- (Test FPS's E1M1: PT_PLAYER_PREFAB=Doom/Prefabs/Player/Player.prefab).
-- Prints "WAKECHECK" lines: each monster's brain, which states it went through,
-- and the damage it did to the player (God mode keeps the player alive).

local tic = 0
local seen = {}     -- id -> { name, kind, states = {prefix=true} }
local hits = {}     -- attacker name -> list of amounts

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("WAKECHECK " .. table.concat(parts, " "))
end

function FixedUpdate()
    tic = tic + 1
    if tic == 5 then
        Global.GodMode = true
        local real = Global.ApplyDamage
        Global.ApplyDamage = function(target, amount, attacker)
            if target ~= nil and target.id == entity.id and attacker ~= nil then
                local list = hits[attacker.name] or {}
                list[#list + 1] = amount
                hits[attacker.name] = list
            end
            return real(target, amount, attacker)
        end
        for _, e in ipairs(Game.GetEntities()) do
            local brain = e.monsterAI ~= nil and e:GetScript("DoomMonster") or nil
            if brain ~= nil and brain.isValid then
                seen[e.id] = { e = e, name = e.name, kind = brain.kind, prefix = brain.soundPrefix, states = {} }
                e.monsterAI:Wake(entity)
            elseif e.monsterAI ~= nil then
                log("no brain:", e.name)
            end
        end
    end
    if tic > 5 then
        for _, m in pairs(seen) do
            if m.e.isValid then
                local s = m.e:GetScript("DoomMonster"):GetState()
                if s ~= nil then m.states[(string.gsub(s, "%d+$", ""))] = true end
            end
        end
    end
    if tic == 1200 then
        local count = 0
        for _, m in pairs(seen) do
            count = count + 1
            local names = {}
            for k in pairs(m.states) do names[#names + 1] = k end
            table.sort(names)
            log(m.name, "kind=" .. tostring(m.kind), "soundPrefix=" .. tostring(m.prefix), "states=" .. table.concat(names, ","))
        end
        for name, list in pairs(hits) do log("hit by", name, table.concat(list, " ")) end
        log("done", count, "monsters")
    end
end
