-- Scripts/UI/WeaponIcon.lua
--
-- ONE JOB: shows which weapon is up, as a small picture. The 3rd person HUD needs it
-- because there are no hands on the screen, and the player's own picture always holds
-- the same gun.
--
-- The picture is each weapon's Icon Picture, on its prefab in Prefabs/Weapons/In Hand. A
-- weapon without one, like the Fist, shows nothing.

local shown = nil

function Update()
    local picture = Global.WeaponIconPicture or ""
    if picture == shown then return end
    shown = picture

    local sprite = entity.uiSprite
    sprite.isActive = picture ~= ""
    if picture ~= "" then sprite.textureIndex = picture end
end
