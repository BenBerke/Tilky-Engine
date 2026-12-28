-- Scripts/UI/NewGame.lua
--
-- ONE JOB: starts a new game at the skill picked in the main menu, as Doom's
-- New Game -> Choose Skill Level does.
--
-- Why this is a script: New Game and every level in Select Level lead to the same
-- skill list, and the skill list has to remember which of them led there.
--
-- The main menu uses it in four places, each calling one function with a Call
-- Function dispatch:
--   * New Game and each level button: ChooseLevel. Level Name says which level
--     (empty: the first one after the main menu). Then the button shows the skills.
--   * Each skill button: ChooseSkill. Skill is its number, 1 to 5. Ask First (the
--     Nightmare one) fires the Lua Signal in Ask Signal instead of starting, and
--     the main menu's Skill Control shows the "are you sure?" question.
--   * The question itself (Is Question ticked): Y starts at its Skill; N, Space or
--     Escape fire Cancel Signal, which goes back to the skills.
--   * The skill list's Back button: GoBack. It (and Escape, with Escape Goes Back)
--     fires Back To Main Signal or Back To Levels Signal, whichever led here.
--
-- A new game is a pistol start: Health 0 makes the Player prefab start fresh.

public string levelName = ""        -- ChooseLevel: the level to start; empty = the next one after this menu
public int skill = 3                -- ChooseSkill, and the question: 1 to 5
public bool askFirst = false        -- ChooseSkill asks "are you sure?" first (Nightmare)
public bool isQuestion = false      -- this is the question: it reads Y and N
public bool escapeGoesBack = false  -- Escape does what GoBack does, while this is shown

public string skillVariable = "Skill"
public string askSignal = "Nightmare Ask"
public string cancelSignal = "Nightmare Cancel"
public string backToMainSignal = "Skill Back To Main"
public string backToLevelsSignal = "Skill Back To Levels"
public string healthVariable = "Health"

local function StartGame()
    Game.SetVariable(skillVariable, skill)
    Game.SetVariable(healthVariable, 0)
    local level = Global.NewGameLevel
    Global.NewGameLevel = nil
    if level ~= nil and level ~= "" then Game.LoadLevel(level) else Game.LoadNextLevel() end
end

function ChooseLevel()
    Global.NewGameLevel = levelName
end

function ChooseSkill()
    if askFirst then
        Game.Signal(askSignal)
        return
    end
    StartGame()
end

function GoBack()
    local fromLevels = Global.NewGameLevel ~= nil and Global.NewGameLevel ~= ""
    Game.Signal(fromLevels and backToLevelsSignal or backToMainSignal)
end

function Update()
    if isQuestion then
        if Input.GetKeyDown(Key.Y) then
            StartGame()
        elseif Input.GetKeyDown(Key.N) or Input.GetKeyDown(Key.Space) or Input.GetKeyDown(Key.Escape) then
            Game.Signal(cancelSignal)
        end
        return
    end
    if escapeGoesBack and Input.GetKeyDown(Key.Escape) then GoBack() end
end
