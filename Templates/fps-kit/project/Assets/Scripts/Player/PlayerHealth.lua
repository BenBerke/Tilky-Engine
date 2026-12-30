-- Scripts/Player/PlayerHealth.lua
--
-- ONE JOB: takes damage away from the player, armour first.
--
-- Health, Armor and everything else the player carries are GLOBAL EVENT
-- VARIABLES (Project Settings > Event Variables), not script values. That way
-- the HUD shows them without any code, pickups change them with a plain Change
-- Variable dispatch, and they stay the same from level to level.
--
-- What happens when health reaches 0 isn't here either. Open the Player prefab:
-- its "Health <= 0" event plays the death sound, lowers the camera and calls the
-- death screen.
--
-- There are two ways to hurt the player:
--   1. From a script:  player:GetScript("PlayerHealth"):TakeDamage(20)
--   2. With no code at all, from any event:
--        - a Change Variable dispatch sets IncomingDamage to the amount,
--        - then the event calls the player's "Take Damage" dispatch.
--      That's how melee and bullet enemies, and toxic floors, do it.

@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"
@tooltip "Event variable that holds the player's armor."
public string armorVariable = "Armor"
@tooltip "Event variable that holds the kind of armor: 0 none, 1 green, 2 blue."
public string armorTypeVariable = "ArmorType"
@tooltip "Event variable that says how much damage the player's \"Take Damage\" dispatch does."
public string incomingVariable = "IncomingDamage"
@tooltip "Event variable that says if the player can't be hurt (the Invulnerability power-up). 0: can be hurt. Anything else: can't."
public string godModeVariable = "Invulnerable"    -- not 0: nothing hurts (the iddqd cheat sets Global.GodMode, see Cheats.lua)
@tooltip "Event variable that holds the skill level. On skill 1 the player only takes half the damage."
public string skillVariable = "Skill"

@tooltip "How much of each hit green armor takes for the player, 0 to 1. Doom: 0.333, a third."
public number greenArmorAbsorbs = 0.333
@tooltip "How much of each hit blue armor takes for the player, 0 to 1. Doom: 0.5, half."
public number blueArmorAbsorbs = 0.5

@tooltip "Sound when the player is hurt."
public string painSound = "Sounds/Player/pain.wav"
@tooltip "The pain sound plays at most once every this many seconds."
public number painSoundGap = 0.5

local lastPainSound = -100

-- Called by scripts. amount is how much the hit does before armour.
public function TakeDamage(amount)
    if Game.GetVariable(godModeVariable) ~= 0 or Global.GodMode then return end

    -- Doom's easiest skill: half of every hit, rounded down.
    if Game.GetVariable(skillVariable) == 1 then amount = math.floor(amount / 2) end
    if amount <= 0 then return end

    local health = Game.GetVariable(healthVariable)
    if health <= 0 then return end -- already dead

    -- Armour takes its share of the hit, for as long as it lasts.
    local armor = Game.GetVariable(armorVariable)
    local armorType = Game.GetVariable(armorTypeVariable)
    if armor > 0 and armorType > 0 then
        local share = armorType >= 2 and blueArmorAbsorbs or greenArmorAbsorbs
        local absorbed = math.min(math.floor(amount * share), armor)
        armor = armor - absorbed
        amount = amount - absorbed
        Game.SetVariable(armorVariable, armor)
        if armor <= 0 then Game.SetVariable(armorTypeVariable, 0) end
    end

    Game.SetVariable(healthVariable, math.max(0, health - amount))

    -- The HUD's red flash listens for this signal (Lua Signal event).
    Game.Signal("PlayerHurt", entity)
    if Global.ScreenBlood ~= nil then Global.ScreenBlood(amount) end

    if GameTime.time - lastPainSound >= painSoundGap then
        lastPainSound = GameTime.time
        Audio.Play2D(painSound)
    end
end

-- Called by the player's "Take Damage" dispatch (a Call Function dispatch), so
-- events can hurt the player without any code. See the top of this file.
function TakeIncomingDamage()
    TakeDamage(Game.GetVariable(incomingVariable))
end
