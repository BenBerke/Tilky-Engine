-- Scripts/Player/QuickActions.lua
--
-- ONE JOB: the two things you can do whatever gun you're holding: kick and throw a
-- grenade. They're drawn on the HUD's own Action View picture, and the weapon's picture
-- hides until they're over. You can't fire until then either.
--
-- Why this is a script: no dispatch can aim where the player is looking, or vary the
-- damage from one kick to the next.
--
-- Change the keys and numbers below in the inspector, on the Player prefab. To make
-- something kickable without hurting it, give it the Kickable tag and a Rigidbody:
-- that's how the Explosive Barrel works.
--
-- Untick Can Kick or Can Throw Grenades to play without them. With grenades off, the
-- HUD's grenade counter (the entities in GRENADE_HUD below) is hidden too.
--
-- It also lets the Use key reach a switch through a dead monster, or through anything with
-- the Ray Ignore tag. Everything in Prefabs/Decorations has that tag.

@tooltip "Untick to play without the kick."
public bool canKick = true
@tooltip "Untick to play without grenades. The HUD's grenade counter hides too."
public bool canThrowGrenades = true
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"
@tooltip "Key that kicks."
public Key kickKey = Key.F
@tooltip "Key that throws a grenade."
public Key grenadeKey = Key.G

-- Use through dead monsters and Ray Ignore things (see UseThroughThings below). Keep these the same as the
-- Player Controller's Use Key and Use Reach.
@tooltip "Key that uses something behind a dead monster. Keep it the same as the Player Controller's Use Key."
public Key useKey = Key.E
@tooltip "How far away you can use something behind a dead monster, in units. Keep it the same as the Player Controller's Use Reach."
public number useReach = 64
local useRayType = RayType.Interact -- the Player Controller's Use Ray Type

-- Kick.
@tooltip "The least damage a kick does."
public int kickDamageMin = 6
@tooltip "The most damage a kick does."
public int kickDamageMax = 14
@tooltip "Event variable that says if the player has Berserk. 0: no. Anything else: yes."
public string berserkVariable = "Berserk"
@tooltip "How many times the normal damage a kick does while the player has Berserk."
public number berserkMultiplier = 5
@tooltip "How far a kick reaches, in units."
public number kickRange = 96
@tooltip "How hard a kick shoves, in units per second."
public number kickForce = 680
@tooltip "How hard a kick shoves upward, in units per second."
public number kickLift = 120
@tooltip "Seconds before you can kick again."
public number kickTime = 0.5
@tooltip "Seconds between pressing the key and the kick hitting."
public number kickHitDelay = 0.14
@tooltip "Animation of the kick."
public FlipbookAsset kickFlipbook = nil
@tooltip "Seconds the kick's picture is shown."
public number kickFlipbookSeconds = 0.36
@tooltip "Sound of the kick itself."
public string kickSwingSound = "Sounds/FX/kick swing.wav"
@tooltip "Sound when the kick hits a wall or a thing."
public string kickHitSound = "Sounds/FX/kick hit.wav"
@tooltip "Sound when the kick hits something alive."
public string kickFleshSound = "Sounds/FX/blood hit.wav"
@tooltip "How many degrees the view jumps when the kick hits."
public number kickRecoil = 0.7
@tooltip "How hard the view shakes when the kick hits. 0: not at all."
public number kickShake = 0.5

-- Grenade.
@tooltip "Prefab of the thrown grenade."
public Entity grenadePrefab = nil
@tooltip "Event variable that holds how many grenades the player has."
public string ammoVariable = "Grenades"
@tooltip "How fast the grenade is thrown, in units per second."
public number throwSpeed = 680
@tooltip "How much the throw also goes upward, in units per second. Higher: a higher arc."
public number throwLift = 160
@tooltip "Seconds before you can throw again."
public number throwTime = 0.7
@tooltip "Seconds between pressing the key and the grenade leaving your hand."
public number throwReleaseDelay = 0.16
@tooltip "Animation of the throw."
public FlipbookAsset throwFlipbook = nil
@tooltip "Seconds the throw's picture is shown."
public number throwFlipbookSeconds = 0.42
@tooltip "Sound of the grenade leaving your hand."
public string throwSound = "Sounds/FX/grenade throw.wav"
@tooltip "Sound of pulling the pin, when the throw starts."
public string pinSound = "Sounds/FX/grenade pin.wav"
@tooltip "Sound when you have no grenades left."
public string noneSound = "Sounds/Player/no way.wav"

-- The HUD entities that show grenades, hidden while Can Throw Grenades is off.
local GRENADE_HUD = { "Grenade Icon", "Grenades Number", "Grenades Digit 1", "Grenades Digit 2" }
local grenadeHudShown = nil

local thirdPerson = false   -- the player is seen from outside, so aim from its eye (see Aim.lua)

local kickWait = 0
local kickLands = -1
local throwWait = 0
local throwLeaves = -1
local actionLeft = 0

local function ShowAction(flipbook, seconds)
    actionLeft = seconds
    Global.FiringBlocked = true

    -- In 3rd person the body does it instead of a picture on the HUD.
    if thirdPerson then
        local body = entity:GetScript("ThirdPersonBody")
        if body.isValid then body:ShowAttack(true) end
    end

    local view = Global.ActionView
    if view == nil or not view.isValid or flipbook == nil then return end
    local script = view:GetScript("ActionView")
    if script.isValid then script:Play(flipbook, seconds) end

    local weaponView = Global.WeaponView
    if weaponView == nil or not weaponView.isValid then return end
    local weaponScript = weaponView:GetScript("WeaponView")
    if weaponScript.isValid then weaponScript:HideFor(seconds) end
end

-- Straight ahead first, then a little to each side and lower, because a kick is wider
-- than a bullet and what you're kicking is usually below your eye.
local KICK_FAN = { { 0, 0 }, { -14, 0 }, { 14, 0 }, { 0, -16 }, { -14, -16 }, { 14, -16 } }

local function FindKickTarget(eye)
    local yaw, pitch = Aim.Look(entity, eye, thirdPerson)
    local wallHit = nil
    for index, angles in ipairs(KICK_FAN) do
        local direction = Aim.Direction(yaw + angles[1], pitch + angles[2])
        -- Only the straight one counts as a shot, for shootable switches.
        local rayType = index == 1 and RayType.Bullet or RayType.General
        local hit = Game.Raycast(eye, direction, kickRange, entity.id, true, rayType)
        if hit ~= nil then
            if hit.entity ~= nil then return hit, direction end
            wallHit = wallHit or { hit = hit, direction = direction }
        end
    end
    if wallHit ~= nil then return wallHit.hit, wallHit.direction end
    return nil, nil
end

local function LandKick()
    local eye = Aim.Eye(entity, thirdPerson)
    local hit, direction = FindKickTarget(eye)

    Game.NoiseAlert(entity)
    if hit == nil then return end

    if Global.KickView ~= nil then Global.KickView(kickRecoil) end
    if Global.ShakeView ~= nil then Global.ShakeView(kickShake) end

    local target = hit.entity
    if target == nil then
        Audio.Play2D(kickHitSound, 0.7)
        if Global.Fx ~= nil then Global.Fx.BulletHit(eye, direction, hit) end
        return
    end

    local kickable = target:HasTag("Kickable")
    local body = target.rigidbody
    if body ~= nil then
        -- A kickable thing stands still until something kicks it.
        if kickable then body.isStatic = false end
        if not body.isStatic then
            local flat = Vector3(direction.x, 0, direction.z)
            local shove = mathT.Vector3Normalize(flat) * kickForce + Vector3(0, kickLift, 0)
            body.velocity = body.velocity + shove
        end
    end

    if kickable then
        Audio.Play2D(kickHitSound)
        return
    end

    local damage = mathT.Random(kickDamageMin, kickDamageMax)
    if Game.GetVariable(berserkVariable) ~= 0 then damage = damage * berserkMultiplier end
    Global.ApplyDamage(target, damage, entity)

    if target:HasTag("Bleeds") then
        Audio.Play2D(kickFleshSound)
        if Global.Fx ~= nil then Global.Fx.Blood(hit.position - direction * 4, direction, 0.6) end
    else
        Audio.Play2D(kickHitSound)
    end
end

local function ThrowGrenade()
    if grenadePrefab == nil then return end

    local eye = Aim.Eye(entity, thirdPerson)
    local direction = Aim.Direction(Aim.Look(entity, eye, thirdPerson))
    local grenade = Game.CreateEntity(grenadePrefab)
    Aim.PutCentreAt(grenade, eye + direction * 20)
    Spawn.Give(grenade, {
        owner = entity,
        velocity = direction * throwSpeed + Vector3(0, throwLift, 0) + entity.rigidbody.velocity * 0.5,
    })
    Game.SetVariable(ammoVariable, Game.GetVariable(ammoVariable) - 1)
    Audio.Play2D(throwSound)
end

-- A dead monster or a Ray Ignore thing in front of a switch. The Player Controller's own Use
-- ray stops at the first entity with a collider, so behind one of these that has one, the
-- switch never hears it. Doom's use goes through them, so when one comes first,
-- everything like it in the way is moved aside for a moment and the same Use ray goes on
-- from where the Player Controller's stopped. When none is in the way this does nothing:
-- the Player Controller's ray already did it.
local function IsCorpse(other)
    return other ~= nil and other.monsterAI ~= nil and other.collider ~= nil and other.collider.isTrigger
end

local function UsePassesThrough(other)
    return other ~= nil and (other:HasTag("Ray Ignore") or IsCorpse(other))
end

local OUT_OF_THE_WAY = Vector3(0, -1000000, 0)

-- The Player Controller's own Use ray, without firing anything. Like that one it needs a
-- collider to hit, so it can't stop at a Camera Entity. In 3rd person it starts beside the
-- player, not at the camera, and only the camera knows where that is.
local function UseRay()
    local camera = Aim.Camera(entity)
    if thirdPerson then return camera:Raycast(useReach, true, RayType.General) end
    return Game.Raycast(camera:GetEyePosition(), Aim.View(camera), useReach, entity.id, true, RayType.General)
end

local function UseThroughThings()
    local controller = entity.playerController
    if controller == nil or not controller.isActive then return end

    local direction = Aim.View(Aim.Camera(entity))
    -- Looks without firing anything: where the Player Controller's ray stopped.
    local hit = UseRay()
    if hit == nil or not UsePassesThrough(hit.entity) then return end
    local from, left = hit.position, useReach - hit.distance

    -- Everything like it from there on, moved aside until the ray has gone by.
    local moved = {}
    for _ = 1, 16 do
        if hit == nil or not UsePassesThrough(hit.entity) then break end
        local thing = hit.entity
        table.insert(moved, { thing = thing, position = thing.transform.position })
        thing.transform.position = thing.transform.position + OUT_OF_THE_WAY
        hit = left > 0 and Game.Raycast(from, direction, left, entity.id, false, RayType.General) or nil
    end

    -- With the player as the ignored entity, so it's the instigator, like the real one.
    if left > 0 then Game.Raycast(from, direction, left, entity.id, false, useRayType) end

    for i = #moved, 1, -1 do moved[i].thing.transform.position = moved[i].position end
end

-- Checked every frame, so a script can turn grenades on and off while the game runs.
local function ShowGrenadeHud(show)
    if show == grenadeHudShown then return end
    grenadeHudShown = show
    for _, name in ipairs(GRENADE_HUD) do
        local hud = Game.FindEntity(name)
        if hud ~= nil and hud.isValid then hud.enabled = show end
    end
end

function Start()
    thirdPerson = Aim.IsThirdPerson(entity)
end

function Update()
    local dt = GameTime.deltaTime
    ShowGrenadeHud(canThrowGrenades)
    kickWait = kickWait - dt
    throwWait = throwWait - dt
    actionLeft = actionLeft - dt
    Global.FiringBlocked = actionLeft > 0

    -- What's already under way finishes, unless you've died.
    local alive = Game.GetVariable(healthVariable) > 0
    if kickLands >= 0 then
        kickLands = kickLands - dt
        if kickLands < 0 and alive then LandKick() end
    end
    if throwLeaves >= 0 then
        throwLeaves = throwLeaves - dt
        if throwLeaves < 0 and alive then ThrowGrenade() end
    end

    if GameTime.timeScale == 0 or not alive then return end

    if Input.GetKeyDown(useKey) then UseThroughThings() end

    if canKick and Input.GetKeyDown(kickKey) and kickWait <= 0 then
        kickWait = kickTime
        kickLands = kickHitDelay
        Audio.Play2D(kickSwingSound)
        ShowAction(kickFlipbook, kickFlipbookSeconds)
    end

    if canThrowGrenades and Input.GetKeyDown(grenadeKey) and throwWait <= 0 then
        if Game.GetVariable(ammoVariable) > 0 then
            throwWait = throwTime
            throwLeaves = throwReleaseDelay
            Audio.Play2D(pinSound)
            ShowAction(throwFlipbook, throwFlipbookSeconds)
        else
            throwWait = 0.4
            Audio.Play2D(noneSound)
        end
    end
end
