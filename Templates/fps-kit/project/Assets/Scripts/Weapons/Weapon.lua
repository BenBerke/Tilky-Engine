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
--   The shot -> takes ammo, then rays (Bullets, Melee) or a spawned Projectile.

public enum(Bullets, Melee, Projectile) attackType = Bullets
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

local owner = nil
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

public function SetOwner(newOwner) owner = newOwner end
public function Raise() wanted = 1 end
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

-- Where a shot goes, in degrees: the view's own yaw and pitch, unless autoaim
-- found a monster.
local aimYaw = 0
local aimPitch = 0

-- A direction from the aim, turned by some degrees.
local function ViewDirection(yawOffset, pitchOffset)
    local yaw = mathT.DegToRad(aimYaw + yawOffset)
    local pitch = mathT.DegToRad(aimPitch + pitchOffset)
    return Vector3(math.sin(yaw) * math.cos(pitch), math.sin(pitch), math.cos(yaw) * math.cos(pitch))
end

-- The player's WeaponHolder, for its Auto Aim settings. Found once.
local foundHolder = nil
local function FindHolder()
    if foundHolder == nil or not foundHolder.isValid then foundHolder = owner:GetScript("WeaponHolder") end
    return foundHolder
end

-- Doom's autoaim (P_BulletSlope): look along the view on the map, then a little
-- to each side, for a monster that can be seen at any height. A shot then goes up
-- or down at it. Bullets keep the view's yaw, as in Doom; projectiles also turn
-- toward a monster found to the side. Nothing found: the view's own pitch.
local AUTOAIM_SIDE_ANGLE = 5.625 -- Doom's 1 << 26
local function AutoAim(eye, maxRange, turn)
    aimYaw = owner.camera.yaw
    aimPitch = owner.camera.pitch

    local holderScript = FindHolder()
    if not holderScript.isValid or not holderScript.autoAim then return end

    local reach = math.min(maxRange, holderScript.autoAimRange)
    for _, offset in ipairs({ 0, AUTOAIM_SIDE_ANGLE, -AUTOAIM_SIDE_ANGLE }) do
        local yaw = mathT.DegToRad(owner.camera.yaw + offset)
        local hit = Game.Raycast2D(eye, Vector3(math.sin(yaw), 0, math.cos(yaw)), reach, owner.id, true)
        -- Only monsters pull the aim: a barrel or a prop in the way doesn't.
        if hit ~= nil and hit.entity ~= nil and hit.entity.monsterAI ~= nil then
            aimPitch = math.deg(math.atan(hit.position.y - eye.y, hit.distance))
            if turn then aimYaw = owner.camera.yaw + offset end
            return
        end
    end
end

local function FireRay()
    local direction = ViewDirection(mathT.RandomF(-spread, spread), mathT.RandomF(-spread, spread) * verticalSpread)

    -- RayType.Bullet also fires any Receive Ray (Bullet) events, so a wall can be
    -- a shootable switch. Only things with a solid collider stop a shot.
    local eye = owner.camera:GetEyePosition()
    local hit = Game.Raycast(eye, direction, range, owner.id, true, RayType.Bullet)
    if hit == nil then return false end

    local bleeds = hit.entity ~= nil and hit.entity:HasTag("Bleeds")
    if hit.entity ~= nil and hit.entity.monsterAI ~= nil then
        local damage = mathT.Random(damageMin, damageMax)
        if Game.GetVariable("Berserk") ~= 0 then damage = damage * berserkMultiplier end
        -- Doom's chainsaw doesn't shove what it cuts (DoomMonster.lua's Thrust).
        Global.NoDamagePush = string.find(entity.name, "Chainsaw", 1, true) ~= nil
        Global.ApplyDamage(hit.entity, damage, owner)
        Global.NoDamagePush = false
    end

    -- Blood carries on the way the shot was going, so it stains what's behind.
    if Global.Fx ~= nil then
        if bleeds and Global.Fx.GoreOn() then
            Global.Fx.Blood(hit.position - direction, direction)
        elseif not bleeds then
            Global.Fx.BulletHit(eye, direction, hit)
        end
    end
    return true
end

local function FireProjectile()
    local direction = ViewDirection(0, 0)
    local eye = owner.camera:GetEyePosition()

    -- The shot starts a little ahead of the eye. Pressed against a wall (or a
    -- monster) that point is already past it, and the shot flew on from behind
    -- the wall: start it just short of whatever is in the way instead, so it
    -- hits that.
    local ahead = projectileStartAhead
    local blocked = Game.Raycast(eye, direction, ahead + 8, owner.id, true, RayType.Bullet)
    if blocked ~= nil then ahead = math.max(0, blocked.distance - 8) end

    local start = eye + direction * ahead
    local shot = Game.CreateEntity(projectilePrefab)
    shot.transform.position = start - Vector3(0, shot.boxSize.y * 0.5, 0)
    Global.LaunchOrders = Global.LaunchOrders or {}
    Global.LaunchOrders[shot.id] = { owner = owner, direction = direction }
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
    local eye = owner.camera:GetEyePosition()
    if flashLight > 0 and Global.Fx ~= nil then Global.Fx.Flash(eye, flashLight) end
    if casingPrefab ~= nil then
        local yaw = mathT.DegToRad(owner.camera.yaw)
        local forward = Vector3(math.sin(yaw), 0, math.cos(yaw))
        local right = Vector3(forward.z, 0, -forward.x)
        Game.EmitParticles(casingPrefab, eye + forward * casingOffset.z + right * casingOffset.x + Vector3(0, casingOffset.y, 0),
                           right + Vector3(0, 0.6, 0))
    end

    -- Every pellet shares one aim, as in Doom.
    AutoAim(eye, attackType == 2 and math.huge or range, attackType == 2)

    if attackType == 2 then
        FireProjectile()
    else
        local connected = false
        for _ = 1, pellets do connected = FireRay() or connected end
        if connected and hitSound ~= "" then Audio.Play2D(hitSound) end
    end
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
    local body = owner ~= nil and owner.rigidbody or nil
    if body ~= nil then
        -- Doom's bob grows with the square of the speed up to its cap, and its clock
        -- always runs. While firing the weapon sits in the centre, not bobbing.
        local velocity = body.velocity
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
