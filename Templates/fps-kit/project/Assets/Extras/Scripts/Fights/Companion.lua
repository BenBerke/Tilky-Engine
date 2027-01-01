-- Extras/Scripts/Fights/Companion.lua
--
-- ONE JOB: a friend who follows the player and shoots at monsters that are awake.
-- Press Use on them to make them wait, and again to make them follow.
-- Their Health is on the Monster AI component, which is there only so they can be hurt:
-- monsters shoot back at them.

@tooltip "How far they can see monsters, in units."
public number seeRange = 1200
@tooltip "Seconds between two shots."
public number shotTime = 0.6
@tooltip "The least damage one shot does."
public int damageMin = 5
@tooltip "The most damage one shot does."
public int damageMax = 15
@tooltip "How inaccurate they are: how many degrees to the left or right a shot can miss."
public number spread = 4
@tooltip "When they are further from the player than this and out of sight, they teleport to the player. In units."
public number catchUpDistance = 1600
@tooltip "Health they get back each second while they aren't fighting."
public number healPerSecond = 4
@tooltip "Sound of a shot."
public string shotSound = "Sounds/Weapons/pistol.wav"
@tooltip "Shown when you tell them to wait."
public string waitText = "I'll wait here."
@tooltip "Shown when you tell them to follow."
public string followText = "Right behind you."
@tooltip "Animation while standing."
public FlipbookAsset standFlipbook = nil
@tooltip "Animation while walking."
public FlipbookAsset walkFlipbook = nil
@tooltip "Animation while shooting."
public FlipbookAsset shootFlipbook = nil
@tooltip "Animation when they die."
public FlipbookAsset dieFlipbook = nil

local waiting = false
local target = nil
local cooldown = 0.5
local lookLeft = 0
local restLeft = 0
local shootLeft = 0
local fullHealth = 100
local showing = nil
local dead = false

local function Show(book, restart)
    if book == nil or book == "" or (showing == book and not restart) then return end
    showing = book
    entity.flipbook:Play(book, true)
end

local function Eye(e)
    return e.transform.position + Vector3(0, Doom.HeightOf(e) * 0.7, 0)
end

local function CanShoot(e)
    if e == nil or not e.isValid or e.id == entity.id or e.monsterAI == nil then return false end
    local state = e.monsterAI.state
    if state == MonsterAIState.Dead or state == MonsterAIState.Idle then return false end
    return entity.transform:DistanceTo(e) <= seeRange and Game.LineOfSight(Eye(entity), Eye(e))
end

local function FindTarget()
    if CanShoot(target) then return target end
    local best, bestDistance = nil, seeRange
    for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do
        if CanShoot(e) then
            local distance = entity.transform:DistanceTo(e)
            if distance < bestDistance then best, bestDistance = e, distance end
        end
    end
    return best
end

local function FaceTo(e)
    local a, b = entity.transform.position, e.transform.position
    entity.transform.rotation = mathT.QuaternionFromEuler(0, Doom.YawOf(b.x - a.x, b.z - a.z), 0)
end

local function Shoot()
    local eye = Eye(entity)
    local way = Eye(target) - eye
    local flat = math.sqrt(way.x * way.x + way.z * way.z)
    local yaw = math.deg(math.atan2(way.x, way.z)) + mathT.RandomF(-spread, spread)
    local direction = Aim.Direction(yaw, math.deg(math.atan2(way.y, flat)))
    local hit = Game.Raycast(eye, direction, seeRange + 200, entity.id, true, RayType.Bullet)
    -- Not through the player.
    if hit ~= nil and hit.entity ~= nil and hit.entity.hasPlayerController then return end

    FaceTo(target)
    Show(shootFlipbook, true)
    shootLeft = 0.3
    Audio.PlayAt(shotSound, entity.transform.position)
    if hit == nil then return end
    if hit.entity ~= nil and hit.entity.monsterAI ~= nil then
        local blow = new Hit(mathT.Random(damageMin, damageMax), entity)
        blow:Deal(hit.entity)
        if Global.Fx ~= nil and hit.entity.isValid and hit.entity:HasTag("Bleeds") and Global.Fx.GoreOn() then
            Global.Fx.Blood(hit.position - direction, direction)
        end
    elseif Global.Fx ~= nil then
        Global.Fx.BulletHit(eye, direction, hit)
    end
end

-- The Interact Ray event calls this.
public function ToggleWait()
    if dead then return end
    waiting = not waiting
    Game.MessageBox.SetMessage(entity.name .. ": " .. (waiting and waitText or followText))
end

-- The Monster Died event calls this.
public function Die()
    if dead then return end
    dead = true
    entity.pathfinder:Stop()
    entity.pathfinder.isActive = false
    for _, collider in ipairs(entity:GetComponents(Component.Collider)) do collider.isActive = false end
    Show(dieFlipbook, true)
    Audio.PlayAt("Sounds/Player/death.wav", entity.transform.position)
end

function Start()
    fullHealth = entity.monsterAI.health
    Show(standFlipbook)
end

function Update()
    if dead then return end
    local dt = GameTime.deltaTime
    if dt <= 0 then return end
    local player = Screen.Player()
    if player == nil then return end
    local pf, ai = entity.pathfinder, entity.monsterAI

    cooldown -= dt
    lookLeft -= dt
    shootLeft -= dt
    restLeft -= dt
    if lookLeft <= 0 then
        lookLeft = 0.2
        target = FindTarget()
    end

    if target ~= nil and target.isValid then
        restLeft = 3
        pf:Pause(0.25)
        if cooldown <= 0 then
            cooldown = shotTime * mathT.RandomF(0.8, 1.3)
            Shoot()
        elseif shootLeft <= 0 then
            FaceTo(target)
            Show(standFlipbook)
        end
        return
    end

    if restLeft <= 0 and ai.health < fullHealth then ai.health = math.min(fullHealth, ai.health + healPerSecond * dt) end

    local distance = entity.transform:DistanceTo(player)
    if waiting or distance < pf.range then
        pf:Pause(0.25)
        Show(standFlipbook)
        return
    end
    if distance > catchUpDistance and player.rigidbody.isGrounded and not Game.LineOfSight(Eye(entity), Eye(player)) then
        local behind = player.transform.position - Aim.Direction(Aim.Camera(player).yaw, 0) * 64
        if not Doom.IsBlocked(behind, 20, 56, 120, entity) and Game.LineOfSight(Eye(player), behind + Vector3(0, 40, 0)) then
            entity.transform.position = behind
        end
    end
    pf:SetTarget(player)
    Show(pf.isMoving and walkFlipbook or standFlipbook)
end
