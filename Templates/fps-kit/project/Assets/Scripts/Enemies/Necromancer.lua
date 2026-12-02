-- Scripts/Enemies/Necromancer.lua
--
-- TWO JOBS, both Doom's Arch-vile:
--
-- 1. ITS ATTACK. When its Monster AI decides to attack, a fire lights up in front of
--    its target and follows it. If the Necromancer can still see the target when the
--    attack ends, the fire goes off: the target takes fireDamage, everything near the
--    fire takes up to blastDamage, and the target is thrown upward. Break line of
--    sight (step behind a wall) and nothing happens. Hurting it into pain stops it.
--
-- 2. BRINGING THE DEAD BACK. While it chases, it looks for a body within raiseReach.
--    A body counts if its prefab has a Raise Prefab (Corpse.lua), it wasn't blown to
--    pieces and nothing solid stands on it. The Necromancer stops, raises its arms,
--    and the body gets up as a new monster that goes after the Necromancer's target.
--    As in Doom, the new monster doesn't add to the level's total, so killing it again
--    can take your kills over 100%.
--
-- Why this is a script: dispatches can't follow a moving target or look for bodies.

public Entity firePrefab = nil
public number fireDamage = 20       -- to the target, when the fire goes off
public number blastDamage = 70      -- right at the fire, less further away
public number blastRadius = 70
public number throwUp = 348         -- upward speed given to the target, units per second
public number fireAfter = 0.29      -- seconds from deciding to attack to the fire appearing
public number blastAfter = 1.7      -- seconds from deciding to attack to the fire going off
public number raiseReach = 56       -- how close a body must be
public string healFlipbook = ""     -- arms up while a body gets up
public number healSeconds = 0.86
public string attackSound = ""
public string fireStartSound = ""
public string fireSound = ""
public string blastSound = ""
public string raiseSound = ""

local fire = nil         -- the fire entity while an attack is under way
local fireTarget = nil
local attack = 0         -- counts attacks, so a cancelled one's late steps do nothing
local busyUntil = 0      -- no raising while attacking or raising
local nextLook = 0
local clock = 0

local function Alive()
    return entity.isValid and entity.monsterAI.state ~= MonsterAIState.Dead
end

local function PutOutFire()
    if fire ~= nil and fire.isValid then fire:Destroy() end
    fire = nil
    fireTarget = nil
end

-- In front of the target, on the Necromancer's side, at its feet.
local function FireSpot(target)
    local at = target.transform.position
    local toMe = entity.transform.position - at
    toMe.y = 0
    if toMe.length > 0.01 then at = at + mathT.Vector3Normalize(toMe) * 24 end
    return at
end

-- An effect's picture is centred on its Transform, so lower it to stand on the spot.
local function PlaceFire(target)
    fire.transform.position = FireSpot(target) - Vector3(0, fire.transform.scale.z * 0.5, 0)
end

local function StartFire(which, target)
    if which ~= attack or not Alive() or target == nil or not target.isValid then return end
    if firePrefab == nil then return end
    fire = Game.CreateEntity(firePrefab)
    if fire == nil then return end
    fireTarget = target
    PlaceFire(target)
    if fireStartSound ~= "" then Audio.PlayAt(fireStartSound, target.transform.position) end
end

local function Blast(which, target)
    if which ~= attack then return end
    local at = fire ~= nil and fire.isValid and FireSpot(target) or nil
    PutOutFire()
    if not Alive() or target == nil or not target.isValid or at == nil then return end

    local eye = entity.transform.position + Vector3(0, 48, 0)
    if not Game.LineOfSight(eye, target.transform.position + Vector3(0, 32, 0)) then return end

    if blastSound ~= "" then Audio.PlayAt(blastSound, at) end
    Global.ApplyDamage(target, fireDamage, entity)
    local body = target.rigidbody
    if body ~= nil and not body.isStatic then body.velocity = body.velocity + Vector3(0, throwUp, 0) end

    -- Doom's radius attack: full damage at the fire, none at blastRadius.
    local centre = at + Vector3(0, 16, 0)
    for _, victim in ipairs(Game.OverlapSphere(centre, blastRadius)) do
        if victim.id ~= entity.id and not victim.collider.isTrigger then
            local aim = victim.transform.position + Vector3(0, 24, 0)
            if Game.LineOfSight(centre, aim) then
                local closeness = math.max(0, 1 - (aim - centre).length / blastRadius)
                Global.ApplyDamage(victim, math.floor(blastDamage * closeness), entity)
            end
        end
    end
    if Global.Fx ~= nil then Global.Fx.Blast(centre, blastRadius) end
end

function OnMissileReady(target)
    attack = attack + 1
    PutOutFire()
    busyUntil = clock + blastAfter + 0.3
    if attackSound ~= "" then Audio.PlayAt(attackSound, entity.transform.position) end
    Invoke(StartFire, fireAfter, attack, target)
    Invoke(Blast, blastAfter, attack, target)
end

function OnPain(attacker)
    attack = attack + 1
    PutOutFire()
    busyUntil = 0
end

function OnDeath(attacker)
    attack = attack + 1
    PutOutFire()
end

-- ── Bringing the dead back ──

local function RoomFor(body)
    local spot = body.transform.position + Vector3(0, 28, 0)
    for _, other in ipairs(Game.OverlapSphere(spot, 20)) do
        if other.id ~= body.id and other.id ~= entity.id and not other.collider.isTrigger then return false end
    end
    return true
end

local function FindBody()
    if Global.Corpses == nil then return nil end
    local mine = entity.transform.position
    for id, corpse in pairs(Global.Corpses) do
        local body = corpse.body
        if body == nil or not body.isValid or body.monsterAI == nil or body.monsterAI.state ~= MonsterAIState.Dead then
            Global.Corpses[id] = nil
        elseif body.sprite == nil or body.sprite.isActive then -- blown to pieces: nothing left to raise
            local away = body.transform.position - mine
            away.y = 0
            if away.length <= raiseReach and RoomFor(body) then return id, corpse end
        end
    end
    return nil
end

local function DoneHealing()
    if not Alive() then return end
    entity.monsterAI.isActive = true
    entity.pathfinder.isActive = true
    entity.flipbook:Play(entity.monsterAI.walkFlipbook, true)
end

local function Raise(id, corpse)
    Global.Corpses[id] = nil
    local body = corpse.body
    local position, rotation = body.transform.position, body.transform.rotation

    entity.monsterAI.isActive = false
    entity.pathfinder.isActive = false
    if healFlipbook ~= "" then entity.flipbook:Play(healFlipbook, true) end
    if raiseSound ~= "" then Audio.PlayAt(raiseSound, position) end
    busyUntil = clock + healSeconds
    Invoke(DoneHealing, healSeconds)

    body:Destroy()
    local risen = Game.CreateEntity(corpse.prefab, position, rotation)
    if risen == nil then return end
    Global.RaiseOrders = Global.RaiseOrders or {}
    Global.RaiseOrders[risen.id] = { target = entity.monsterAI.target }
    -- It counted toward the total once already; its Count Me adds it again a moment from now.
    Game.SetVariable("TotalKills", Game.GetVariable("TotalKills") - 1)
end

function Update()
    clock = clock + GameTime.deltaTime

    -- The fire sticks to its target.
    if fire ~= nil then
        if fire.isValid and fireTarget ~= nil and fireTarget.isValid then
            PlaceFire(fireTarget)
            if fireSound ~= "" and math.random() < GameTime.deltaTime * 2 then Audio.PlayAt(fireSound, fire.transform.position) end
        else
            PutOutFire()
        end
    end

    if not Alive() or entity.monsterAI.state ~= MonsterAIState.Chasing then return end
    if clock < busyUntil or clock < nextLook then return end
    nextLook = clock + 0.1

    local id, corpse = FindBody()
    if id ~= nil then Raise(id, corpse) end
end
