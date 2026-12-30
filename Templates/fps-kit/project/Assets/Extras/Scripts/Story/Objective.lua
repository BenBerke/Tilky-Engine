-- Extras/Scripts/Story/Objective.lua
--
-- ONE JOB: one thing the player has to do, as a line in the top right corner.
--
-- Put an Objective in the level and write its Text. Show it with Show At Start, or call
-- its "Show Objective" dispatch from any event. "Complete Objective" ticks it off, and
-- then shows Next, so a row of them makes a story. With Complete When Reached the player
-- only has to walk into it: make its Collider as big as the place.

@tooltip "What the player has to do, as shown on the screen."
public string text = "Find the way out"
@tooltip "Shows this objective when the level starts. Off: it waits for its \"Show Objective\" dispatch."
public bool showAtStart = true
@tooltip "Walking into this entity's Collider completes the objective."
public bool completeWhenReached = false
@tooltip "Another Objective, shown when this one is done."
public Entity next = nil
@tooltip "Lua Signal sent when it's done. Empty: none."
public string completeSignal = ""
@tooltip "Sound when the objective appears."
public string newSound = "Sounds/World/radio.wav"
@tooltip "Sound when it's done."
public string doneSound = "Sounds/Items/powerup pickup.wav"
@tooltip "Seconds it stays on the screen with a tick after it's done."
public number doneSeconds = 3

local state = "waiting"                  -- waiting, shown, done
local line = nil
local left = 0

local function List()
    Global.Objectives = Global.Objectives or {}
    return Global.Objectives
end

local function Leave()
    if line ~= nil and line.isValid then line:Destroy() end
    line = nil
    for i, e in ipairs(List()) do
        if e == entity then
            table.remove(List(), i)
            return
        end
    end
end

public function ShowObjective()
    if state ~= "waiting" then return end
    state = "shown"
    table.insert(List(), entity)
    line = Screen.Text("Objective Line", 0.45, 0.13, 0.985, 0.175, "- " .. text, 30, Screen.WHITE, 20, UITextAlignX.Right)
    line.uiText.shadow = true
    if newSound ~= "" then Audio.Play2D(newSound) end
end

public function CompleteObjective()
    if state == "done" then return end
    if state == "waiting" then ShowObjective() end
    state = "done"
    left = doneSeconds
    line.uiText.text = "Done: " .. text
    line.uiText.color = Vector4(0.45, 1, 0.45, 1)
    if doneSound ~= "" then Audio.Play2D(doneSound) end
    if completeSignal ~= "" then Game.Signal(completeSignal, entity) end
end

function Start()
    -- The last level's are gone.
    local list = List()
    for i = #list, 1, -1 do
        if not list[i].isValid then table.remove(list, i) end
    end
end

local started = false
function Update()
    if not started then
        started = true
        if showAtStart and state == "waiting" then ShowObjective() end
    end
    if state == "done" and line ~= nil then
        left -= GameTime.deltaTime
        if left <= 0 then
            Leave()
            if next ~= nil and next.isValid then next:GetScript("Objective"):ShowObjective() end
        end
    end
    if line == nil then return end
    -- MenuState 2: died, won, or the level is over. Nothing goes over those screens.
    local over = Game.GetVariable("MenuState") == 2
    local color = line.uiText.color
    line.uiText.color = Vector4(color.x, color.y, color.z, over and 0 or 1)
    line.uiText.shadow = not over
    for i, e in ipairs(List()) do
        if e == entity then
            line.uiTransform.anchorMin = Vector2(0.45, 0.13 + (i - 1) * 0.045)
            line.uiTransform.anchorMax = Vector2(0.985, 0.175 + (i - 1) * 0.045)
        end
    end
end

function OnTriggerEnter(other)
    if completeWhenReached and state == "shown" and other.hasPlayerController then CompleteObjective() end
end
