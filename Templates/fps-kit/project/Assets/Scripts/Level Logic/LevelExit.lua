-- Scripts/Level Logic/LevelExit.lua
--
-- ONE JOB: says which level comes after the Intermission when this exit is used.
--
-- The Exit Switch, Exit Trigger, Secret Exit Switch and Secret Exit Trigger prefabs
-- carry it. Leave `level` empty to go on to the next level in Project Settings >
-- Levels, or type a level's name (as in that list, e.g. "E1M9") to go there instead:
-- that is how a secret exit leads to a secret level, and how a secret level leads
-- back (Doom's E1M9 goes on to E1M4).
--
-- The prefab's own dispatch calls Exit() just before it shows the Intermission.
-- The Intermission's "Next Level" button then goes there (Scripts/UI/IntermissionNext.lua).
-- Something else can end the level the same way from Lua:
--
--     Global.ExitLevel = "E1M9"     -- or nil for the next listed level
--     Game.Signal("Exit Level")     -- shows the Intermission

@tooltip "Name of the level to go to, as in Project Settings > Levels. Empty: the next one in that list."
public string level = ""

public function Exit()
    Global.ExitLevel = level ~= "" and level or nil
end
