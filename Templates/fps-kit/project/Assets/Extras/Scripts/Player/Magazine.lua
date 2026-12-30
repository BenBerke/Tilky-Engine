-- Extras/Scripts/Player/Magazine.lua
--
-- THE OLD WAY to make a weapon reload, kept for weapons that already use it. For a new one,
-- set Magazine Size on its Weapon script instead: that needs no extra variable or script, and
-- works with every player.
--
-- ONE JOB: makes a weapon reload. Add it to a weapon prefab next to Weapon.lua, and give
-- Weapon.lua's Ammo Variable a variable of its own, such as Magazine: that is what the
-- weapon shoots and the big ammo number shows. Reloading fills it from Reserve Variable.
-- Needs the Modern Player: its ModernWeaponHolder.lua does the reloading.

@tooltip "Shots in a full magazine."
public int size = 12
@tooltip "Event variable that holds the ammo the player carries. Reloading fills the magazine from it."
public string reserveVariable = "Bullets"
@tooltip "Seconds a reload takes. The gun goes down and comes back up."
public number reloadTime = 1.3
@tooltip "Key that reloads."
public Key reloadKey = Key.R
@tooltip "Sound when the reload starts."
public string reloadSound = "Sounds/Weapons/super shotgun open.wav"
@tooltip "Sound when the reload is done."
public string doneSound = "Sounds/Weapons/super shotgun close.wav"

local function Variable()
    return entity:GetScript("Weapon").ammoVariable
end

public function CanReload()
    return Game.GetVariable(Variable()) < size and Game.GetVariable(reserveVariable) > 0
end

public function Fill()
    local loaded = Game.GetVariable(Variable())
    local take = math.min(size - loaded, Game.GetVariable(reserveVariable))
    Game.SetVariable(reserveVariable, Game.GetVariable(reserveVariable) - take)
    Game.SetVariable(Variable(), loaded + take)
    if doneSound ~= "" then Audio.Play2D(doneSound) end
end
