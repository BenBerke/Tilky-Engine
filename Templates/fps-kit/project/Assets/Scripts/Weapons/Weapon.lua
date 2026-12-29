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

public enum(Bullets, Melee, Projectile) attackType = Bullets
public string customAttack = ""     -- a class of your own instead of Attack Type (see Attacks.lua)
public int slot = 1                 -- which number key picks it
public string ownedVariable = ""    -- 1 = the player has it. Empty: always has it
public string ammoVariable = ""     -- Empty: needs no ammo
public int ammoPerShot = 1
public bool useAsFallback = true    -- may be picked automatically when ammo runs out

public number shotDelay = 0.1       -- seconds from the trigger to the shot
public number fireTime = 0.5        -- seconds before it can fire again
public FlipbookAsset readyFlipbook = nil
public FlipbookAsset fireFlipbook = nil
public string triggerSound = ""     -- played when the trigger is pulled (a charge-up)
public string fireSound = ""        -- played when the shot goes off
public string hitSound = ""         -- Melee only, played when it connects

-- Bullets and Melee.
public int pellets = 1
public number spread = 0            -- degrees either side of the crosshair
public number verticalSpread = 0    -- share of Spread that also goes up and down. Doom's: 0, its bullets only spread sideways
public int damageMin = 5
public int damageMax = 15
public number range = 8000
public number berserkMultiplier = 1 -- damage multiplier while Berserk isn't 0
public string berserkVariable = "Berserk"
public bool pushes = true           -- shoves the monsters it hits, as in Doom. Its chainsaw doesn't

-- Projectile.
public Entity projectilePrefab = nil
public number projectileStartAhead = 24 -- how far in front of the eye the shot starts

-- How it looks while moving.
-- Doom moves a weapon 6 pixels a tic over 96 of its 200 pixels: 16 tics (0.457 s)
-- down, then 16 up, so a whole swap takes 0.914 s.
public number raiseTime = 0.457     -- seconds to come up or go down
public number lowerDistance = 0.48  -- how far it sinks, as a share of the Weapon View's height (Doom: 96 of 200)
-- Doom's sway: the weapon swings side to side and dips at the middle of each swing,
-- 16 Doom pixels each way at full speed, one full swing every 64 tics.
public number bobAmount = 0.08      -- how far it dips, as a share of the Weapon View's height
public number bobSpeed = 3.44       -- radians a second: Doom's one swing per 64 tics
public number fullBobAtSpeed = 280  -- moving this fast sways the full amount (Doom: 8 units a tic)

-- How it feels to fire. All 0 for a quiet weapon.
public number recoil = 0            -- degrees the view jumps up
public number shake = 0             -- how hard the view shakes
public number spriteKick = 0        -- how far the picture jumps down, as a share of its height
public number flashLight = 0        -- how much brighter the room gets for a moment
public number spriteKickRecovery = 7 -- how fast the picture comes back up after Sprite Kick
public Entity casingPrefab = nil    -- thrown out to the right with each shot
public Vector3 casingOffset = Vector3(10, -10, 20) -- where casings come out: right, up, forward of the eye

-- The picture the 3rd person HUD shows while this weapon is up (WeaponIcon.lua). Empty: none.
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

-- ── Used by WeaponHolder.lua ────────────────────────────────────────────────

public function SetOwner(newOwner)
    owner = newOwner
    thirdPerson = Aim.IsThirdPerson(owner)
    local script = owner:GetScript("ThirdPersonBody")
    body = script.isValid and script or nil
end
public function Raise()
    wanted = 1
    Global.WeaponIconPicture = iconPicture
end
-- Like Doom, a weapon only starts going down once its shot is over.
public function Lower() wanted = 0 end
-- At once, even in the middle of a shot: Doom drops the weapon when the player dies.
public function Drop() wanted = 0; cooldown = 0 end
public function IsDown() return holder <= 0 end

-- Up, staying up, and not in the middle of a shot.
public function IsReady() return holder >= 1 and wanted >= 1 and cooldown <= 0 end

public function HasAmmo()
    return ammoVariable == "" or Game.GetVariable(ammoVariable) >= ammoPerShot
end

public function TryFire()
    if not IsReady() or not HasAmmo() then return end

    cooldown = fireTime
    shotTimer = shotDelay
    if triggerSound ~= "" then Audio.Play2D(triggerSound) end

    local view = FindView()
    if view ~= nil and fireFlipbook ~= "" then view:PlayFlipbook(fireFlipbook) end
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

local function Shoot()
    if ammoVariable ~= "" then
        Game.SetVariable(ammoVariable, Game.GetVariable(ammoVariable) - ammoPerShot)
    end
    if fireSound ~= "" then Audio.Play2D(fireSound) end

    -- Monsters that can hear this come looking for the player.
    Game.NoiseAlert(owner)

    -- How it feels.
    kickBack = 1
    if recoil > 0 and Global.KickView ~= nil then Global.KickView(recoil) end
    if shake > 0 and Global.ShakeView ~= nil then Global.ShakeView(shake) end
    if body ~= nil then body:ShowAttack(ATTACK_TYPES[attackType] == "Melee") end
    local eye = Aim.Eye(owner, thirdPerson)
    if flashLight > 0 and Global.Fx ~= nil then Global.Fx.Flash(eye, flashLight) end
    if casingPrefab ~= nil then
        local yaw = mathT.DegToRad(owner.camera.yaw)
        local forward = Vector3(math.sin(yaw), 0, math.cos(yaw))
        local right = Vector3(forward.z, 0, -forward.x)
        Game.EmitParticles(casingPrefab, eye + forward * casingOffset.z + right * casingOffset.x + Vector3(0, casingOffset.y, 0),
                           right + Vector3(0, 0.6, 0))
    end

    local connected = FindAttack():Fire(eye)
    if connected and hitSound ~= "" then Audio.Play2D(hitSound) end
end

-- ── Each frame ──────────────────────────────────────────────────────────────

function Update()
    local dt = GameTime.deltaTime

    -- Up and down. Going down waits for the shot to finish.
    local step = raiseTime > 0 and dt / raiseTime or 1
    if wanted > holder then holder = math.min(wanted, holder + step)
    elseif cooldown <= 0 then holder = math.max(wanted, holder - step) end

    cooldown = cooldown - dt
    kickBack = math.max(0, kickBack - dt * spriteKickRecovery)
    if shotTimer >= 0 then
        shotTimer = shotTimer - dt
        -- A kick or a throw that started first cancels the shot: no bullet, no ammo used.
        if shotTimer < 0 and owner ~= nil and not Global.FiringBlocked then Shoot() end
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
    local resting = not firing and not wasFiring
    wasFiring = firing
    if resting and readyFlipbook ~= "" and not view:IsShowingFlipbook(readyFlipbook) then
        view:PlayFlipbook(readyFlipbook)
    end

    -- Sink while lowered, sway while walking. UI positions are in pixels, so
    -- everything is measured against the size the picture currently has.
    local size = view:GetSize()
    local offset = Vector2(0, ((1 - holder) * lowerDistance + kickBack * spriteKick) * size.y)
    local rigidbody = owner ~= nil and owner.rigidbody or nil
    if rigidbody ~= nil then
        -- Doom's bob grows with the square of the speed up to its cap, and its clock
        -- always runs. While firing the weapon sits in the centre, not bobbing.
        local velocity = rigidbody.velocity
        local share = (velocity.x * velocity.x + velocity.z * velocity.z) / (fullBobAtSpeed * fullBobAtSpeed)
        local amount = bobAmount * size.y * math.min(share, 1)
        bobTime = bobTime + dt * bobSpeed
        if resting then
            -- Doom's pixels are narrower than tall (320 x 200 on a 4:3 screen).
            bobOffset = Vector2(math.cos(bobTime) * amount * (200 / 240), math.abs(math.sin(bobTime)) * amount)
        else
            bobOffset = Vector2(0, 0)
        end
        offset = offset + bobOffset
    end
    view:ShowAt(offset)
end
