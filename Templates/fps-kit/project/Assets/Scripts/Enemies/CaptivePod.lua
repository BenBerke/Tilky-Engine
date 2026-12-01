-- Scripts/Enemies/CaptivePod.lua
--
-- ONE JOB: when the last Captive Pod in the level dies, fires the Lua Signal
-- "Captive Pods Freed" (Doom opened the door tagged 666 when every Keen died).
--
-- To use it: hang pods anywhere, then give whatever should react (a door's floor,
-- a lift, a wall) a Lua Signal event named Captive Pods Freed and a dispatch, such
-- as Make Door's Open. Pods with a different signal name count separately, so one
-- level can have several groups.
--
-- It also makes the pod flinch (it has no walk flipbook to go back to) and leaves
-- the dead pod hanging where it was, out of the way of shots.

public string signal = "Captive Pods Freed"
public string painFlipbook = ""

function Start()
    Global.CaptivePods = Global.CaptivePods or {}
    Global.CaptivePods[entity.id] = { pod = entity, signal = signal }
end

function OnPain(attacker)
    if painFlipbook ~= "" and entity.monsterAI.state ~= MonsterAIState.Dead then entity.flipbook:Play(painFlipbook, true) end
end

function OnDeath(attacker)
    entity.collider.isTrigger = true

    for id, entry in pairs(Global.CaptivePods or {}) do
        local pod = entry.pod
        if pod == nil or not pod.isValid then
            Global.CaptivePods[id] = nil
        elseif id ~= entity.id and entry.signal == signal and pod.monsterAI.state ~= MonsterAIState.Dead then
            return -- another of this group still lives
        end
    end
    Game.Signal(signal, attacker)
end
