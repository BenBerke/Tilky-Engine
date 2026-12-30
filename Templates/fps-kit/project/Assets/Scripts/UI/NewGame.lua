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

@tooltip "For a ChooseLevel button: the level to start. Empty: the next one after this menu."
public string levelName = ""
@tooltip "For a ChooseSkill button and the question: the skill to start with, 1 to 5."
public int skill = 3
@tooltip "The skill button asks \"are you sure?\" first."
public bool askFirst = false
@tooltip "This is the \"are you sure?\" question: it reads the Y and N keys."
public bool isQuestion = false
@tooltip "Escape goes back while this is shown."
public bool escapeGoesBack = false

@tooltip "Event variable the picked skill is written to, 1 to 5."
public string skillVariable = "Skill"
@tooltip "Lua Signal that shows the question."
public string askSignal = "Nightmare Ask"
@tooltip "Lua Signal sent when the question is answered with no."
public string cancelSignal = "Nightmare Cancel"
@tooltip "Lua Signal for going back to the main menu, when New Game led here."
public string backToMainSignal = "Skill Back To Main"
@tooltip "Lua Signal for going back to the level list, when Select Level led here."
public string backToLevelsSignal = "Skill Back To Levels"
@tooltip "Event variable that holds the player's health. Set to 0, so the Player starts fresh."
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
