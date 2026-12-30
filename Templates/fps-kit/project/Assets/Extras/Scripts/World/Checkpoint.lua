-- Extras/Scripts/World/Checkpoint.lua
--
-- ONE JOB: saves the game when the player walks past it, once. It saves into the kit's
-- own Autosave slot, so it's in the Load Game menu.

@tooltip "Save slot it saves into. \"autosave\" is the Load Game menu's Autosave row."
public string slot = "autosave"
@tooltip "Text shown when the game is saved."
public string message = "Checkpoint"
@tooltip "Sound when the game is saved."
public string sound = "Sounds/Items/powerup pickup.wav"
@tooltip "What it looks like after it was used. Empty: it doesn't change."
public Texture usedPicture = nil

local used = false

function OnTriggerEnter(other)
    if used or not other.hasPlayerController or Game.GetVariable("Health") <= 0 then return end
    used = true -- before saving, so a loaded game doesn't save here again
    if entity.hasLight then entity.light.isActive = true end
    if usedPicture ~= nil and usedPicture ~= "" then entity.sprite:SetTextureFileName(1, usedPicture) end
    Game.SaveGame(slot, "Checkpoint - " .. Game.levelName)
    Game.MessageBox.SetMessage(message)
    if sound ~= "" then Audio.Play2D(sound) end
end
