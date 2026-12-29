-- Extras/Scripts/Player/Magazine.lua
--
-- ONE JOB: makes a weapon reload. Add it to a weapon prefab next to Weapon.lua, and give
-- Weapon.lua's Ammo Variable a variable of its own, such as Magazine: that is what the
-- weapon shoots and the big ammo number shows. Reloading fills it from Reserve Variable.
-- Needs the Modern Player: its ModernWeaponHolder.lua does the reloading.

public int size = 12                     -- shots in a full magazine
public string reserveVariable = "Bullets"
public number reloadTime = 1.3           -- seconds. The gun goes down and comes back up
public Key reloadKey = Key.R
public string reloadSound = "Sounds/Weapons/super shotgun open.wav"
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
