-- Test only, never shipped: lists the level's monsters after the level starts.
-- Run: playtest <project.tilky> "<level>" <outDir> 200 --lua EnemyCheck
-- Prints "ENEMYCHECK <name> brain=<kind or NONE> book=<flipbook> state=<brain state>"
-- for each entity with a Monster AI, then "ENEMYCHECK done <with brain>/<all>".

local tic = 0

function FixedUpdate()
    tic = tic + 1
    if tic ~= 20 then return end
    local all, withBrain = 0, 0
    for _, e in ipairs(Game.GetEntities()) do
        if e.monsterAI ~= nil then
            all = all + 1
            local brain = e:GetScript("DoomMonster")
            local book = e.hasFlipbook and e.flipbook.flipbookFileName or "-"
            if brain.isValid then
                withBrain = withBrain + 1
                local state = brain:GetState()
                Debug.LogWarning("ENEMYCHECK " .. e.name .. " brain=" .. tostring(brain.kind) .. " book=" .. tostring(book) .. " state=" .. tostring(state))
            else
                Debug.LogWarning("ENEMYCHECK " .. e.name .. " brain=NONE book=" .. tostring(book))
            end
        end
    end
    Debug.LogWarning("ENEMYCHECK done " .. withBrain .. "/" .. all)
end
