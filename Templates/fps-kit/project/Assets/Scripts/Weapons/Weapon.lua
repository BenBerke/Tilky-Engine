-- Scripts/Weapons/Weapon.lua
--
-- ONE JOB: one weapon, firing and moving. Every prefab in
-- Prefabs/Weapons/In Hand runs this same script with different numbers, so a new
-- weapon is a duplicated prefab with new values in the inspector, not new code.
--
-- Why this is a script: no dispatch can fire a ray with random spread.
--
-- WeaponHolder.lua (on the player) decides when this weapon is up and when to
-- fire. The picture is the HUD's one Weapon View image (WeaponView.lua), which
-- shows whichever weapon is up. This script does the rest:
--   TryFire  -> plays Fire Flipbook, and after Shot Delay fires the shot.
--   The shot -> takes ammo, then Attacks.lua fires rays (Bullets, Melee) or a Projectile.
--
-- Reloading, charging, alternate fire and aiming are here too, all off to begin with.
-- Each has one field that turns it on: Magazine Size, Charge Time, Alt Fire and Aim Zoom.

@tooltip "Bullets: hits at once, wherever you point. Melee: the same but for close range, and plays the Hit Sound. Projectile: throws the Projectile Prefab, which has to fly there."
public enum(Bullets, Melee, Projectile) attackType = Bullets
@tooltip "Name of an attack class of your own, used instead of Attack Type (see Attacks.lua). Empty: none."
public string customAttack = ""
@tooltip "The number key that picks this weapon."
public int slot = 1
@tooltip "Event variable that says if the player has this weapon. 0: no. Anything else: yes. Empty: the player always has it."
public string ownedVariable = ""
@tooltip "Event variable that holds this weapon's ammo. Empty: it needs no ammo."
public string ammoVariable = ""
@tooltip "Ammo one shot takes."
public int ammoPerShot = 1
@tooltip "The game may switch to this weapon by itself when another one runs out of ammo."
public bool useAsFallback = true

-- Reloading. The ammo variable still holds everything the player has: a magazine is how
-- much of that can be fired before stopping to reload.
@tooltip "How many shots you can fire before you have to reload. 0: never reloads."
public int magazineSize = 0
@tooltip "Seconds a reload takes. You can't fire until it's done."
public number reloadTime = 1.4
@tooltip "Sound when the reload starts."
public string reloadSound = "Sounds/Weapons/super shotgun open.wav"
@tooltip "Sound when the reload is done."
public string reloadDoneSound = "Sounds/Weapons/super shotgun close.wav"
@tooltip "Animation of the reload. Empty: the weapon just drops out of view and comes back up."
public FlipbookAsset reloadFlipbook = nil

-- Charging: hold fire to charge, let go to shoot. A tap is a normal shot.
@tooltip "Seconds you hold fire to charge a shot fully. It fires when you let go. 0: no charging, it fires as soon as you press."
public number chargeTime = 0
@tooltip "How many times the normal damage a fully charged shot does."
public number chargeDamage = 3
@tooltip "How much the weapon shakes on the screen at full charge, as a share of its height. 0: not at all."
public number chargeTremble = 0.012
@tooltip "Sound when it starts charging. Empty: silent."
public string chargeSound = ""
@tooltip "Sound at full charge. Empty: silent."
public string chargedSound = ""

-- Alternate Fire (right mouse button): a weapon prefab whose shot this one also has. It uses that
-- prefab's attack, damage, ammo, timing, sounds and Fire Flipbook. Nothing else of it is used.
@tooltip "What the right mouse button fires. Pick another weapon prefab: this weapon then also has that one's shot, with its damage, ammo, timing, sounds and Fire Flipbook. Empty: no Alt Fire."
public Entity altFire = nil

-- Aiming (right mouse button, on a weapon with no Alt Fire).
@tooltip "How much closer things look while you hold the right mouse button. 1.5: 1.5 times closer. 0: this weapon can't aim. Does nothing if Alt Fire is set, because that uses the same button."
public number aimZoom = 0
@tooltip "How much of the Spread is left while aiming, 0 to 1. 0: perfectly accurate. 1: aiming doesn't help."
public number aimSpread = 0.3
@tooltip "How fast you walk while aiming, 0 to 1. 0.6: at 60% of your normal speed. 1: not slowed down."
public number aimMoveSpeed = 0.6
@tooltip "Seconds the view takes to zoom in when you aim, and to zoom back out."
public number aimTime = 0.15

@tooltip "Seconds between pulling the trigger and the shot going off."
public number shotDelay = 0.1
@tooltip "Seconds between two shots. Lower: fires faster."
public number fireTime = 0.5
@tooltip "Animation while the weapon is in your hands and not firing."
public FlipbookAsset readyFlipbook = nil
@tooltip "Animation of firing."
public FlipbookAsset fireFlipbook = nil
@tooltip "Sound when the trigger is pulled, before the shot. Empty: silent."
public string triggerSound = ""
@tooltip "Sound when the shot goes off. Empty: silent."
public string fireSound = ""
@tooltip "Melee only: sound when it hits. Empty: silent."
public string hitSound = ""

-- Bullets and Melee.
@tooltip "How many bullets one shot fires. Shotguns fire several."
public int pellets = 1
@tooltip "How inaccurate it is: how many degrees to the left or right a bullet can go off the crosshair. 0: always straight."
public number spread = 0
@tooltip "How much of the Spread also goes up and down, 0 to 1. 0: only left and right, as in Doom. 1: as much as left and right."
public number verticalSpread = 0
@tooltip "The least damage one bullet does."
public int damageMin = 5
@tooltip "The most damage one bullet does."
public int damageMax = 15
@tooltip "How far it reaches, in units."
public number range = 8000
@tooltip "How many times the normal damage it does while the player has Berserk. 1: no difference."
public number berserkMultiplier = 1
@tooltip "Event variable that says if the player has Berserk. 0: no. Anything else: yes."
public string berserkVariable = "Berserk"
@tooltip "Hits push monsters back. In Doom every weapon but the chainsaw does this."
public bool pushes = true

-- Projectile.
@tooltip "Projectile only: the prefab it fires."
public Entity projectilePrefab = nil
@tooltip "Projectile only: how far in front of the eye the shot starts, in units."
public number projectileStartAhead = 24

-- How it looks while moving.
-- Doom moves a weapon 6 pixels a tic over 96 of its 200 pixels: 16 tics (0.457 s)
-- down, then 16 up, so a whole swap takes 0.914 s.
@tooltip "Seconds the weapon takes to come up when you switch to it, and to go down when you switch away. Doom: 0.457 (16 tics)."
public number raiseTime = 0.457
@tooltip "How far down the weapon moves when it's put away, as a share of the Weapon View's height. Doom: 0.48."
public number lowerDistance = 0.48
-- Doom's sway: the weapon swings side to side and dips at the middle of each swing,
-- 16 Doom pixels each way at full speed, one full swing every 64 tics.
@tooltip "How far the weapon swings from side to side while you walk, as a share of the Weapon View's height. 0: not at all."
public number bobAmount = 0.08
@tooltip "How fast the weapon swings while you walk. Higher is faster. In radians per second. Doom: 3.44, one swing in 64 tics."
public number bobSpeed = 3.44
@tooltip "How fast you have to move for the full swing, in units per second. Slower than this, it swings less. Doom: 280."
public number fullBobAtSpeed = 280

-- How it feels to fire. All 0 for a quiet weapon.
@tooltip "Degrees the view jumps up with each shot. 0: none."
public number recoil = 0
@tooltip "How hard each shot shakes the view. 0: not at all."
public number shake = 0
@tooltip "How far the weapon's picture jumps down with each shot, as a share of its height. 0: not at all."
public number spriteKick = 0
@tooltip "How much brighter the room gets for a moment with each shot. 0: not at all."
public number flashLight = 0
@tooltip "How fast the weapon's picture comes back up after that jump. Higher is faster."
public number spriteKickRecovery = 7
@tooltip "Particle prefab of the casing thrown out with each shot. Empty: none."
public Entity casingPrefab = nil
@tooltip "Where casings come out, counted from the eye: right, up and forward, in units."
public Vector3 casingOffset = Vector3(10, -10, 20)

-- The picture the 3rd person HUD shows while this weapon is up (WeaponIcon.lua). Empty: none.
@tooltip "Picture the 3rd person HUD shows while this weapon is up. Empty: none."
public string iconPicture = ""

local owner = nil
local thirdPerson = false -- the player is seen from outside
local body = nil          -- its ThirdPersonBody.lua script, if it has one
local holder = 0        -- 0 = down, 1 = up
local wanted = 0        -- which way it's heading
local cooldown = 0
local shotTimer = -1    -- seconds until the queued shot, below 0 when there's none
local bobTime = 0
local bobOffset = Vector2(0, 0) -- back to the centre while firing
local showing = false   -- is this the weapon on the Weapon View?
local kickBack = 0      -- how far the picture is jumped down, 0 to 1 of spriteKick
local wasFiring = false -- the cooldown was still running last frame
local kickSize = 0      -- spriteKick of the shot that jumped it down
local loaded = nil      -- ammo in the magazine. nil: full, as every weapon starts
local reloadLeft = 0    -- seconds until it's reloaded, 0 when it isn't reloading
local charge = 0        -- seconds it has been charging, 0 when it isn't
local power = 1         -- damage multiplier of the queued shot
local altEntity = nil   -- the spawned Alt Fire prefab
local altQueued = false -- the queued shot is Alt Fire's
local aiming = false
local aimed = 0         -- 0 = not aiming, 1 = fully
local zoom = nil        -- the player's zoomed view (Zoom.lua), once it has aimed

-- The HUD's Weapon View script. Nil if this level has no HUD: the weapon still
-- works, it just can't be seen. Kept between frames: GetScript is one of the
-- slowest calls a script can make, and the view rarely changes.
local foundViewEntity = nil
local foundView = nil
local function FindView()
    local viewEntity = Global.WeaponView
    if viewEntity == nil or not viewEntity.isValid then return nil end
    if viewEntity ~= foundViewEntity or foundView == nil or not foundView.isValid then
        foundViewEntity = viewEntity
        local view = viewEntity:GetScript("WeaponView")
        foundView = view.isValid and view or nil
    end
    return foundView
end

local function IsSet(flipbook) return flipbook ~= nil and flipbook ~= "" end

-- ── Ammo ────────────────────────────────────────────────────────────────────

-- Everything the player has for this weapon.
local function TotalAmmo()
    return ammoVariable == "" and math.huge or Game.GetVariable(ammoVariable)
end

local function FullMagazine() return math.max(magazineSize, ammoPerShot) end

-- What can be fired before reloading. Another weapon with the same ammo may have used
-- some of what was loaded.
local function LoadedAmmo()
    if magazineSize <= 0 then return TotalAmmo() end
    return math.min(loaded or FullMagazine(), TotalAmmo())
end

local function TakeAmmo(variable, amount)
    if magazineSize > 0 and variable == ammoVariable then loaded = LoadedAmmo() - amount end
    if variable ~= "" then Game.SetVariable(variable, Game.GetVariable(variable) - amount) end
end

-- The Weapon script of Alt Fire. Nil without one, and until it's running.
local function FindAlt()
    if altEntity == nil or not altEntity.isValid then return nil end
    local script = altEntity:GetScript("Weapon")
    return script.isValid and script or nil
end

-- ── Used by WeaponHolder.lua ────────────────────────────────────────────────

-- Whose weapon this is. Alt Fire's weapon gets this one alone, so it can't have an
-- alternate fire of its own.
public function SetShooter(newOwner)
    owner = newOwner
    thirdPerson = Aim.IsThirdPerson(owner)
    local script = owner:GetScript("ThirdPersonBody")
    body = script.isValid and script or nil
end
public function SetOwner(newOwner)
    SetShooter(newOwner)
    if altFire ~= nil then altEntity = Game.CreateEntity(altFire) end
end
public function Raise()
    wanted = 1
    Global.WeaponIconPicture = iconPicture
end
-- Stops charging and aiming, without a shot: a kick, a menu, another weapon.
public function Cancel()
    charge = 0
    aiming = false
end
-- Like Doom, a weapon only starts going down once its shot is over. An unfinished
-- reload is lost.
public function Lower()
    wanted = 0
    reloadLeft = 0
    Cancel()
end
-- At once, even in the middle of a shot: Doom drops the weapon when the player dies.
public function Drop() Lower(); cooldown = 0 end
-- The next weapon waits for the view to be back to normal too.
public function IsDown() return holder <= 0 and aimed <= 0 end

-- Up, staying up, and not in the middle of a shot or a reload.
public function IsReady() return holder >= 1 and wanted >= 1 and cooldown <= 0 and reloadLeft <= 0 end

-- Loaded or not: false means it's time for another weapon.
public function HasAmmo() return TotalAmmo() >= ammoPerShot end

-- The two numbers on the HUD: what's loaded, and what's left to load. The second is -1
-- for a weapon that doesn't reload.
public function AmmoToShow()
    local total = TotalAmmo()
    if magazineSize <= 0 then return total < math.huge and total or 0, -1 end
    local inside = LoadedAmmo()
    return inside, total < math.huge and total - inside or -1
end

-- Starts a shot with this weapon's own timing and picture, or with those of Alt Fire.
local function QueueShot(shot, damageMultiplier)
    cooldown = shot.fireTime
    shotTimer = shot.shotDelay
    power = damageMultiplier
    if shot.triggerSound ~= "" then Audio.Play2D(shot.triggerSound) end

    local view = FindView()
    local flipbook = IsSet(shot.fireFlipbook) and shot.fireFlipbook or fireFlipbook
    if view ~= nil and IsSet(flipbook) then view:PlayFlipbook(flipbook) end
end

local function Fire(damageMultiplier)
    altQueued = false
    QueueShot({ fireTime = fireTime, shotDelay = shotDelay, triggerSound = triggerSound, fireFlipbook = fireFlipbook }, damageMultiplier)
end

public function TryFire()
    if IsReady() and LoadedAmmo() >= ammoPerShot then Fire(1) end
end

public function Reload()
    if magazineSize <= 0 or not IsReady() or shotTimer >= 0 then return end
    local after = math.min(FullMagazine(), TotalAmmo())
    if after <= LoadedAmmo() or after < ammoPerShot then return end

    Cancel()
    reloadLeft = math.max(reloadTime, 0.01)
    if reloadSound ~= "" then Audio.Play2D(reloadSound) end
    local view = FindView()
    if view ~= nil and IsSet(reloadFlipbook) then view:PlayFlipbook(reloadFlipbook) end
end

-- Fires Alt Fire's shot, or reloads first if the magazine holds too little for it.
local function TryAltFire()
    local alt = FindAlt()
    if alt == nil or not IsReady() then return end
    local need, fromHere = alt.ammoPerShot, alt.ammoVariable == ammoVariable
    if fromHere then
        if LoadedAmmo() < need then
            if need <= FullMagazine() and TotalAmmo() >= need then Reload() end
            return
        end
    elseif not alt:HasAmmo() then
        return
    end
    charge = 0
    altQueued = true
    QueueShot(alt, 1)
end

local function Charge(held)
    if held then
        if charge <= 0 and chargeSound ~= "" then Audio.Play2D(chargeSound) end
        local before = charge
        charge = math.min(chargeTime, charge + GameTime.deltaTime)
        if before < chargeTime and charge >= chargeTime and chargedSound ~= "" then Audio.Play2D(chargedSound) end
    elseif charge > 0 then
        local share = charge / chargeTime
        charge = 0
        -- Someone else's shot can't have used the ammo, but a script might have.
        if LoadedAmmo() >= ammoPerShot then Fire(1 + (chargeDamage - 1) * share) end
    end
end

-- What the player's hands are doing, every frame this weapon is the one in them: is fire
-- held, is the right button (Alt Fire or aiming) held, was reload pressed.
public function Control(fireHeld, altHeld, reloadPressed)
    aiming = altHeld and altFire == nil and aimZoom > 1 and wanted >= 1 and reloadLeft <= 0
    if not IsReady() then return end

    if magazineSize > 0 and (reloadPressed or LoadedAmmo() < ammoPerShot) then
        Reload()
        if reloadLeft > 0 then return end
    end
    if altHeld and altFire ~= nil then
        TryAltFire()
        if not IsReady() then return end
    end
    if LoadedAmmo() < ammoPerShot then return end
    if chargeTime > 0 then
        Charge(fireHeld)
    elseif fireHeld then
        Fire(1)
    end
end

-- ── The shot ────────────────────────────────────────────────────────────────

-- What Custom Attack or Attack Type names, from Attacks.lua. Made at the first shot, and
-- again if a script changes either field.
local ATTACK_TYPES = { [0] = "Bullets", [1] = "Melee", [2] = "Projectile" }
local attack = nil
local attackName = nil
local function FindAttack()
    local name = customAttack ~= "" and customAttack or ATTACK_TYPES[attackType]
    if attack == nil or name ~= attackName then
        attackName = name
        local make = Attack.kinds[name]
        if make == nil then
            Debug.Print("Weapon: no attack is called '" .. name .. "' on " .. entity.name)
            make = Attack.kinds[ATTACK_TYPES[attackType]]
        end
        attack = make()
        attack.weapon = entity:GetScript("Weapon")
    end
    attack.owner = owner
    attack.thirdPerson = thirdPerson
    return attack
end

-- The shot itself, without its ammo or the picture's jump. `damageMultiplier` is more
-- than 1 for a charged shot, and `spreadShare` less than 1 while aiming.
public function Shoot(damageMultiplier, spreadShare)
    if fireSound ~= "" then Audio.Play2D(fireSound) end

    -- Monsters that can hear this come looking for the player.
    Game.NoiseAlert(owner)

    -- How it feels.
    if recoil > 0 and Global.KickView ~= nil then Global.KickView(recoil) end
    if shake > 0 and Global.ShakeView ~= nil then Global.ShakeView(shake) end
    if body ~= nil then body:ShowAttack(ATTACK_TYPES[attackType] == "Melee") end
    local eye = Aim.Eye(owner, thirdPerson)
    if flashLight > 0 and Global.Fx ~= nil then Global.Fx.Flash(eye, flashLight * damageMultiplier) end
    if casingPrefab ~= nil then
        local yaw = mathT.DegToRad(Aim.Camera(owner).yaw)
        local forward = Vector3(math.sin(yaw), 0, math.cos(yaw))
        local right = Vector3(forward.z, 0, -forward.x)
        Game.EmitParticles(casingPrefab, eye + forward * casingOffset.z + right * casingOffset.x + Vector3(0, casingOffset.y, 0),
                           right + Vector3(0, 0.6, 0))
    end

    local shot = FindAttack()
    shot.power = damageMultiplier
    shot.spreadShare = spreadShare
    local connected = shot:Fire(eye)
    if connected and hitSound ~= "" then Audio.Play2D(hitSound) end
end

-- The queued shot goes off: this weapon's own, or Alt Fire's.
local function LetGo()
    kickBack = 1
    local alt = altQueued and FindAlt() or nil
    if alt ~= nil then
        kickSize = alt.spriteKick
        TakeAmmo(alt.ammoVariable, alt.ammoPerShot)
        alt:SetShooter(owner)
        alt:Shoot(1, 1)
    else
        kickSize = spriteKick
        TakeAmmo(ammoVariable, ammoPerShot)
        Shoot(power, 1 - (1 - aimSpread) * aimed)
    end
end

-- Eases the view in and out. Nothing here runs for a weapon that never aims.
local function UpdateAim(dt)
    if owner == nil or (not aiming and aimed <= 0) then return end
    local step = aimTime > 0 and dt / aimTime or 1
    aimed = aiming and math.min(1, aimed + step) or math.max(0, aimed - step)
    if zoom == nil then zoom = new Zoom(owner) end
    zoom:Set(1 + (aimZoom - 1) * aimed, 1 - (1 - aimMoveSpeed) * aimed)
end

local function UpdateReload(dt)
    if reloadLeft <= 0 or Global.FiringBlocked then return end -- a kick or a throw holds it up
    reloadLeft = reloadLeft - dt
    if reloadLeft > 0 then return end
    reloadLeft = 0
    loaded = math.min(FullMagazine(), TotalAmmo())
    if reloadDoneSound ~= "" then Audio.Play2D(reloadDoneSound) end
end

-- ── Each frame ──────────────────────────────────────────────────────────────

function Update()
    local dt = GameTime.deltaTime

    UpdateReload(dt)
    UpdateAim(dt)

    -- Up and down. Going down waits for the shot to finish. Reloading without a flipbook
    -- goes down as well, and comes back in time to be up when it's done.
    local step = raiseTime > 0 and dt / raiseTime or 1
    local height = wanted
    if reloadLeft > (1 - holder) * raiseTime and not IsSet(reloadFlipbook) then height = 0 end
    if height > holder then holder = math.min(height, holder + step)
    elseif cooldown <= 0 then holder = math.max(height, holder - step) end

    cooldown = cooldown - dt
    kickBack = math.max(0, kickBack - dt * spriteKickRecovery)
    if shotTimer >= 0 then
        shotTimer = shotTimer - dt
        -- A kick or a throw that started first cancels the shot: no bullet, no ammo used.
        if shotTimer < 0 and owner ~= nil and not Global.FiringBlocked then LetGo() end
    end

    -- Only the weapon that's up touches the picture. WeaponHolder lowers one
    -- completely before it raises the next, so they never overlap.
    local isUp = holder > 0
    if not isUp and not showing then return end
    showing = isUp

    local view = FindView()
    if view == nil then return end

    -- A menu or a lowered weapon means nothing is drawn.
    if not isUp or GameTime.timeScale <= 0 then
        view:Hide()
        return
    end

    -- Resting: back to the resting frame and the walking bob once the firing
    -- frames are done (this is also what puts this weapon's picture up as it
    -- starts to rise). It waits one frame after a shot ends: WeaponHolder refires
    -- a held trigger then, and going straight from the last firing frame into
    -- the next shot, as Doom's A_ReFire does, keeps the resting picture and the
    -- bob from flashing up between shots.
    local firing = cooldown > 0
    local resting = not firing and not wasFiring and (reloadLeft <= 0 or not IsSet(reloadFlipbook))
    wasFiring = firing
    if resting and readyFlipbook ~= "" and not view:IsShowingFlipbook(readyFlipbook) then
        view:PlayFlipbook(readyFlipbook)
    end

    -- Sink while lowered, sway while walking. UI positions are in pixels, so
    -- everything is measured against the size the picture currently has.
    local size = view:GetSize()
    local offset = Vector2(0, ((1 - holder) * lowerDistance + kickBack * kickSize) * size.y)
    local rigidbody = owner ~= nil and owner.rigidbody or nil
    if rigidbody ~= nil then
        -- Doom's bob grows with the square of the speed up to its cap, and its clock
        -- always runs. While firing the weapon sits in the centre, not bobbing.
        local velocity = rigidbody.velocity
        local share = (velocity.x * velocity.x + velocity.z * velocity.z) / (fullBobAtSpeed * fullBobAtSpeed)
        local amount = bobAmount * size.y * math.min(share, 1) * (1 - aimed)
        bobTime = bobTime + dt * bobSpeed
        if resting then
            -- Doom's pixels are narrower than tall (320 x 200 on a 4:3 screen).
            bobOffset = Vector2(math.cos(bobTime) * amount * (200 / 240), math.abs(math.sin(bobTime)) * amount)
        else
            bobOffset = Vector2(0, 0)
        end
        offset = offset + bobOffset
    end
    if charge > 0 then
        local tremble = chargeTremble * size.y * charge / chargeTime
        offset = offset + Vector2(mathT.RandomF(-tremble, tremble), mathT.RandomF(0, tremble))
    end
    view:ShowAt(offset)
end
