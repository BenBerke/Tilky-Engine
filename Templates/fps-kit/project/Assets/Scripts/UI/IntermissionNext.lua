-- Scripts/UI/IntermissionNext.lua
--
-- ONE JOB: leaves the Intermission for the right level. The "Next Level" button's
-- Go dispatch calls GoOn(): the level the exit asked for (see
-- Scripts/Level Logic/LevelExit.lua), or else the next level in Project Settings >
-- Levels.

public function GoOn()
    local name = Global.ExitLevel
    Global.ExitLevel = nil
    if name ~= nil and name ~= "" then Game.LoadLevel(name) else Game.LoadNextLevel() end
end
