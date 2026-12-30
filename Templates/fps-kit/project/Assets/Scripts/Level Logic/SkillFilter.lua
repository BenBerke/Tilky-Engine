-- Scripts/Level Logic/SkillFilter.lua
--
-- ONE JOB: removes what doesn't belong in this skill level, the moment a level starts,
-- as Doom never spawns a thing whose skill box isn't ticked.
--
-- HOW TO MARK THINGS: give a placed monster, item or anything else one or more of the
-- tags Easy, Normal and Hard.
--   - No skill tag at all: it's there on every skill (most things).
--   - Hard only: it's there on Ultra-Violence and Nightmare, gone on the others.
--   - Normal and Hard: gone on the two easy skills.
-- Tagging all three is the same as tagging none.
--
-- The skill is the Skill event variable, 1 to 5, set by the main menu's skill list:
--   1, 2  Easy      (1 also halves the player's damage and doubles ammo pickups)
--   3     Normal    (the default: what pressing Play in the editor gives)
--   4, 5  Hard      (5 is Nightmare: double ammo, fast monsters that come back)
--
-- It lives on the Player prefab, so every level gets it without placing anything.
-- Only things placed in the level are checked: what's spawned later (drops, a Pain
-- Elemental's skulls, a Boss Spitter's monsters) never carries skill tags.

@tooltip "Event variable that holds the skill level, 1 (easiest) to 5 (Nightmare)."
public string skillVariable = "Skill"
@tooltip "Things with this tag are there on skills 1 and 2."
public string easyTag = "Easy"
@tooltip "Things with this tag are there on skill 3."
public string normalTag = "Normal"
@tooltip "Things with this tag are there on skills 4 and 5."
public string hardTag = "Hard"

-- The tag of the three that skill number `skill` keeps.
-- 0 (a project without the variable) counts as Normal.
local function TagFor(skill)
    if skill >= 1 and skill <= 2 then return easyTag end
    if skill <= 3 then return normalTag end
    return hardTag
end

function Start()
    local keep = TagFor(Game.GetVariable(skillVariable))

    -- Everything with any skill tag, once each.
    local marked = {}
    for _, tag in ipairs({ easyTag, normalTag, hardTag }) do
        for _, thing in ipairs(Game.FindEntitiesWithTag(tag)) do marked[thing.id] = thing end
    end

    for id, thing in pairs(marked) do
        if thing.isValid and id ~= entity.id and not thing:HasTag(keep) then
            -- Off at once, so it does nothing more this frame, then gone at the frame's end.
            thing.enabled = false
            if Global.DoomMonsters ~= nil then Global.DoomMonsters[id] = nil end
            thing:Destroy()
        end
    end
end
