-- Test only, never shipped: the NPC prefab. Use makes it talk in the Dialogue message template.
-- Run: PT_PLACE="Prefabs/NPCs/NPC.prefab@0,48" playtest <project.tilky> "Blank Base Level" <outDir> 1200 --lua NpcTest
-- (3rd person too: the 3rd person level, with PT_PLAYER_PREFAB="Prefabs/Player/Third Person Player.prefab")
-- Screenshots: npc_before, npc_typing, npc_done.
-- Prints "NPCTEST <check> PASS|FAIL ..." lines; the last one is "NPCTEST done <passed>/<total>".

local req
local clock, step, typedAt = 0, 0, nil
local passed, total = 0, 0
local box = Game.MessageBox

local function check(name, ok, detail)
    total += 1
    if ok then passed += 1 end
    Debug.LogWarning("NPCTEST " .. name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    req.name = "BOT:|"
end

function Update()
    clock += GameTime.deltaTime
    if step == 0 and clock > 1 then
        check("quiet before Use", #box.GetMessages() == 0)
        req.name = "BOT:|SHOT=npc_before"
        step = 1
    elseif step == 1 and clock > 1.3 then
        req.name = "BOT:E|"
        step = 2
    elseif step == 2 and clock > 1.5 then
        req.name = "BOT:|"
        check("talks", #box.GetMessages() == 1, box.GetMessages()[1])
        check("types", box.IsTyping())
        step = 3
    elseif step == 3 and clock > 3 then
        req.name = "BOT:|SHOT=npc_typing"
        step = 4
    elseif step == 4 and not box.IsTyping() then
        typedAt = clock
        check("typing takes a few seconds", clock > 3.5 and clock < 8, clock)
        req.name = "BOT:|SHOT=npc_done"
        step = 5
    elseif step == 5 and #box.GetMessages() == 0 then
        check("goes away", math.abs(clock - typedAt - 4) < 0.3, clock - typedAt)
        req.name = "BOT:E|"
        step = 6
        clock = 0
    elseif step == 6 and clock > 0.2 then
        check("talks again", #box.GetMessages() == 1)
        Debug.LogWarning("NPCTEST done " .. passed .. "/" .. total)
        step = 7
    end
end
