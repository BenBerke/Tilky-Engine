-- Extras/Scripts/Player/ModernWeaponHolder.lua
--
-- ONE JOB: which weapon is in the player's hands, for the Modern Player. It does what the
-- classic Scripts/Weapons/WeaponHolder.lua does, and also: the mouse wheel changes weapons,
-- and a bar shows the ones you have while you change.
-- The weapons are the same prefabs, so any weapon works with both.

@tooltip "Weapon prefabs from Prefabs/Weapons/In Hand, weakest first."
public Entity[] weapons = {}
@tooltip "A second key for the right mouse button. It fires the weapon's Alt Fire, or aims if the weapon has an Aim Zoom instead."
public Key alternateFireKey = Key.LCtrl
@tooltip "Key that reloads weapons with a Magazine Size."
public Key reloadKey = Key.R
@tooltip "The mouse wheel changes weapons."
public bool mouseWheel = true
@tooltip "Shows a bar with all the weapons you have when you switch weapons."
public bool weaponBar = true
@tooltip "Seconds the bar stays on the screen after you switch."
public number barSeconds = 1.4
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"
@tooltip "Event variable the HUD's big ammo number shows. This script writes it."
public string shownAmmoVariable = "CurrentAmmo"
@tooltip "Event variable for the ammo you still carry but haven't loaded, shown above the big number. This script writes it. -1: the weapon never reloads, so nothing is shown."
public string spareAmmoVariable = "SpareAmmo"

local SLOT_KEYS = { Key.Alpha1, Key.Alpha2, Key.Alpha3, Key.Alpha4, Key.Alpha5,
                    Key.Alpha6, Key.Alpha7, Key.Alpha8, Key.Alpha9 }

local spawned = {}
local held = {}          -- every weapon: { script, entity, owned (its variable), had, magazine }
local current = nil
local pending = nil
local started = false
local waitForRelease = true
local reloading = 0      -- seconds left of a Magazine.lua reload, 0 when it isn't
local bar = nil          -- the bar's pieces
local barLeft = 0

local function Owns(weapon)
    return weapon.owned == "" or Game.GetVariable(weapon.owned) ~= 0
end

local function HasAnyAmmo(weapon)
    return weapon.script:HasAmmo() or (weapon.magazine ~= nil and weapon.magazine:CanReload())
end

local function HideBar()
    if bar ~= nil then Screen.Clear(bar) end
    bar = nil
end

local function ShowBar(chosen)
    if not weaponBar then return end
    HideBar()
    bar = {}
    local own = {}
    for _, weapon in ipairs(held) do
        if Owns(weapon) then table.insert(own, weapon) end
    end
    local width = 0.075
    local x = 0.5 - #own * width / 2
    for _, weapon in ipairs(own) do
        local up = weapon == chosen
        local color = up and Vector4(0.75, 0.55, 0.1, 0.75) or Vector4(0, 0, 0, 0.55)
        table.insert(bar, Screen.Box("Weapon", x + 0.002, 0.71, x + width - 0.002, 0.8, color, 30))
        local icon = weapon.script.iconPicture
        if icon ~= "" then
            table.insert(bar, Screen.Box("Weapon Icon", x + 0.01, 0.735, x + width - 0.01, 0.795, Screen.WHITE, 31, icon))
        else
            table.insert(bar, Screen.Text("Weapon Name", x + 0.004, 0.75, x + width - 0.004, 0.79, weapon.entity.name, 24, Screen.WHITE, 31, UITextAlignX.Center))
        end
        table.insert(bar, Screen.Text("Weapon Slot", x + 0.006, 0.713, x + width, 0.74, tostring(math.floor(weapon.script.slot)), 22,
                                      up and Screen.WHITE or Screen.GREY, 32))
        x += width
    end
    barLeft = barSeconds
end

local function SwitchTo(weapon, quiet)
    if weapon == nil then return end
    if not quiet then ShowBar(weapon) end
    if weapon == current and pending == nil and reloading <= 0 then return end
    if weapon == current and reloading > 0 then return end
    reloading = 0
    pending = weapon
    if current ~= nil then current.script:Lower() end
end

local function NextInSlot(slot)
    local afterCurrent, first, passed = nil, nil, false
    for _, weapon in ipairs(held) do
        if weapon == current then passed = true end
        if weapon.script.slot == slot and Owns(weapon) then
            first = first or weapon
            if passed and weapon ~= current and afterCurrent == nil then afterCurrent = weapon end
        end
    end
    return afterCurrent or first
end

local function Beside(way)
    local from = pending or current
    local own, at = {}, 1
    for _, weapon in ipairs(held) do
        if Owns(weapon) then
            table.insert(own, weapon)
            if weapon == from then at = #own end
        end
    end
    return own[(at - 1 + way) % #own + 1]
end

local function Best()
    local best = nil
    for _, weapon in ipairs(held) do
        if weapon.script.useAsFallback and Owns(weapon) and HasAnyAmmo(weapon) then best = weapon end
    end
    return best
end

local function Reload()
    reloading = current.magazine.reloadTime
    current.script:Lower()
    if current.magazine.reloadSound ~= "" then Audio.Play2D(current.magazine.reloadSound) end
end

function Start()
    for _, prefab in ipairs(weapons) do
        if prefab ~= nil then table.insert(spawned, Game.CreateEntity(prefab)) end
    end
end

function Update()
    if not started then
        -- A weapon's scripts start the frame after it is made.
        for _, e in ipairs(spawned) do
            if not e:GetScript("Weapon").isValid then return end
        end
        started = true
        for _, e in ipairs(spawned) do
            local script, magazine = e:GetScript("Weapon"), e:GetScript("Magazine")
            local weapon = { script = script, entity = e, owned = script.ownedVariable, magazine = magazine.isValid and magazine or nil }
            weapon.had = Owns(weapon)
            script:SetOwner(entity)
            table.insert(held, weapon)
        end
        SwitchTo(Best(), true)
    end

    if bar ~= nil then
        barLeft -= GameTime.unscaledDeltaTime
        if barLeft <= 0 then HideBar() end
    end

    local dead = Game.GetVariable(healthVariable) <= 0
    if GameTime.timeScale == 0 or dead then
        waitForRelease = true
        if current ~= nil then
            if dead then current.script:Drop() else current.script:Cancel() end
        end
        return
    end

    for _, weapon in ipairs(held) do
        local owns = Owns(weapon)
        if owns and not weapon.had then
            SwitchTo(weapon)
            Global.FaceGrin = true -- Face.lua: a new gun deserves a grin
        end
        weapon.had = owns
    end

    for slot, key in ipairs(SLOT_KEYS) do
        if Input.GetKeyDown(key) then SwitchTo(NextInSlot(slot)) end
    end
    local scroll = mouseWheel and Input.GetMouseScroll() or 0
    if scroll ~= 0 then SwitchTo(Beside(scroll > 0 and -1 or 1)) end

    if pending ~= nil and (current == nil or current.script:IsDown()) then
        current = pending
        pending = nil
        current.script:Raise()
    end
    if current == nil then return end

    -- Weapons from before Magazine Size, with a Magazine.lua of their own.
    if reloading > 0 then
        reloading -= GameTime.deltaTime
        if reloading <= 0 then
            reloading = 0
            current.magazine:Fill()
            current.script:Raise()
        end
    elseif current.magazine ~= nil and pending == nil and current.script:IsReady() and current.magazine:CanReload()
           and (Input.GetKeyDown(current.magazine.reloadKey) or not current.script:HasAmmo()) then
        Reload()
    end

    local shown, spare = current.script:AmmoToShow()
    Game.SetVariable(shownAmmoVariable, shown)
    if spareAmmoVariable ~= "" then Game.SetVariable(spareAmmoVariable, spare) end

    local fire = Input.GetMouseButton(Input.MouseLeft)
    local alt = Input.GetMouseButton(Input.MouseRight) or Input.GetKey(alternateFireKey)
    if not fire and not alt then waitForRelease = false end
    if pending ~= nil or reloading > 0 or Global.FiringBlocked then
        current.script:Cancel()
    elseif not waitForRelease then
        current.script:Control(fire, alt, Input.GetKeyDown(reloadKey))
        if fire and current.script:IsReady() and not current.script:HasAmmo() then SwitchTo(Best()) end
    end
end
