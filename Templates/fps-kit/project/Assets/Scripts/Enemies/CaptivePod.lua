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
-- Its pain and death pictures and timing are Doom's Commander Keen, played by its
-- DoomMonster script. That script calls KeenDie near the end of the death, as Doom's
-- A_KeenDie does, so the signal comes then. The dead pod stays hanging, out of the
-- way of shots.

@tooltip "Lua Signal sent when the last pod with this same signal is dead. Pods with another name count separately."
public string signal = "Captive Pods Freed"

local lastAttacker = nil

function Start()
    Global.CaptivePods = Global.CaptivePods or {}
    Global.CaptivePods[entity.id] = { pod = entity, signal = signal }
end

function OnDeath(attacker)
    entity.collider.isTrigger = true
    lastAttacker = attacker
end

-- Doom's A_KeenDie: once no pod of this group is alive any more, the signal.
public function KeenDie()
    for id, entry in pairs(Global.CaptivePods or {}) do
        local pod = entry.pod
        if pod == nil or not pod.isValid then
            Global.CaptivePods[id] = nil
        elseif id ~= entity.id and entry.signal == signal and pod.monsterAI.state ~= MonsterAIState.Dead then
            return -- another of this group still lives
        end
    end
    Game.Signal(signal, lastAttacker)
end
