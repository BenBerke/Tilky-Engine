-- Scripts/Level Logic/BossDeath.lua
--
-- ONE JOB: when every enemy of one kind in the level is dead, fires a Lua Signal.
-- Doom's A_BossDeath: on E1M8 the last Baron's death lowers the floor tagged 666,
-- on MAP07 the last Mancubus lowers 666 and the last Arachnotron raises 667, and
-- the bosses of E2M8, E3M8 and E4M6/E4M8 end the episode.
--
-- To use it: drop the Boss Death prefab (Prefabs/Level Logic) anywhere in the level,
-- type the enemy's prefab name in `enemy` (as it shows in the Hierarchy, e.g.
-- "Pain Lord") and give whatever should react a Lua Signal event named like
-- `signal`, with a dispatch (a floor's Move to Height, a door's Open...). Use one
-- Boss Death per kind of enemy.
--
-- To end the level instead, set `signal` to "Exit Level": the Intermission listens
-- for that one.
--
-- As in Doom it only fires while the player is alive, and only if the level had at
-- least one such enemy. It fires once.

@tooltip "Name of the enemies that have to die, as in the Hierarchy: their prefab's name."
public string enemy = "Pain Lord"
@tooltip "Lua Signal sent when the last one is dead. \"Exit Level\" ends the level."
public string signal = "Boss Death"
@tooltip "Seconds between the last death and the signal."
public number delay = 0
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"

local fired = false
local waiting = -1
local watched = {}       -- the enemies of that kind, looked up again now and then
local hadOne = false     -- the level had at least one (a gibbed corpse is gone, it still counts)
local lookAgain = 0      -- seconds until the next look (new ones: raised, respawned)

local function LookUp()
    watched = {}
    for _, e in ipairs(Game.GetEntities()) do
        if e.isValid and e.name == enemy and e.monsterAI ~= nil then
            table.insert(watched, e)
            hadOne = true
        end
    end
end

local function AllDead()
    for _, e in ipairs(watched) do
        if e.isValid and e.monsterAI ~= nil and e.monsterAI.state ~= MonsterAIState.Dead and e.monsterAI.health > 0 then
            return false
        end
    end
    return hadOne
end

function FixedUpdate()
    if fired then return end

    lookAgain = lookAgain - GameTime.fixedDeltaTime
    if lookAgain <= 0 then
        LookUp()
        lookAgain = 1
    end

    if waiting >= 0 then
        waiting = waiting - GameTime.fixedDeltaTime
        if waiting < 0 then
            fired = true
            Game.Signal(signal)
        end
        return
    end

    if Game.GetVariable(healthVariable) > 0 and AllDead() then waiting = math.max(delay, 0) end
end
