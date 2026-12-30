-- Scripts/Level Logic/Teleported.lua
--
-- ONE JOB: Doom's rules for a player or monster that a Teleport dispatch just moved
-- (Teleport, Teleport Entities Inside or a wall/linedef's Teleport Entity). The
-- engine calls OnTeleport(from) after the move; this script then does what Doom's
-- EV_Teleport and P_TeleportMove do:
--
--   * Telefrag: the PLAYER kills every monster (or other player) it lands on.
--   * A MONSTER can't land on anything alive: its teleport fails and it stays where
--     it was. Except when monstersTelefrag is on (Doom's MAP30, the boss level),
--     then monsters telefrag too.
--   * A teleport fog appears where it left and just in front of where it landed.
--   * The player can't move for a moment (Doom: 18 tics).
--
-- "Landing on" is Doom's test: seen from above, the two bodies' squares overlap,
-- whatever their heights. Corpses and decorations never count.
--
-- The kit's Player prefab and every enemy prefab carry this script. The kit's
-- Teleport Trigger prefab (Teleporter.lua) moves the player by itself and does
-- not come through here.

@tooltip "A monster that teleports onto something alive kills it, as on Doom's MAP30. Off: it can't teleport there while something alive is in the way."
public bool monstersTelefrag = false
@tooltip "Seconds the player can't move after a teleport. Doom: 0.514 (18 tics)."
public number freezeTime = 0.514
@tooltip "Prefab of the flash at both ends. Empty: none."
public Entity fogPrefab = nil
@tooltip "How far in front of the landing spot its flash appears, in units. Doom: 20."
public number fogAhead = 20
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"

local frozenFor = 0
local thirdPerson = false
local heldSpeeds = nil -- 3rd person only: the speeds to give back

-- The 3rd person camera needs its Player Controller to stay active, so there the player
-- is held by taking the speeds away instead.
local SPEEDS = { "speed", "runningSpeed", "strafeSpeed", "runningStrafeSpeed", "jumpPower" }

local function Hold()
    local controller = entity.playerController
    if not thirdPerson then
        controller.isActive = false
        return
    end
    if heldSpeeds ~= nil then return end
    heldSpeeds = {}
    for _, name in ipairs(SPEEDS) do
        heldSpeeds[name] = controller[name]
        controller[name] = 0
    end
    entity.rigidbody.velocity = Vector3(0, 0, 0)
end

local function LetGo()
    local controller = entity.playerController
    if not thirdPerson then
        controller.isActive = true
        return
    end
    -- Dead players keep the 0s that dying set.
    if heldSpeeds ~= nil and Game.GetVariable(healthVariable) > 0 then
        for name, value in pairs(heldSpeeds) do controller[name] = value end
    end
    heldSpeeds = nil
end

local function IsPlayer(e)
    return e:GetScript("PlayerHealth").isValid
end

local function IsAlive(e)
    if not e.isValid or not e.enabled then return false end
    if e.monsterAI ~= nil then return e.monsterAI.health > 0 and e.monsterAI.state ~= MonsterAIState.Dead end
    if IsPlayer(e) then return Game.GetVariable(healthVariable) > 0 end
    return false
end

-- Half the width of the body seen from above (a capsule's radius, half a box).
local function HalfWidth(e)
    local c = e.collider
    if c == nil then return 0 end
    local s = e.transform.scale
    if c.type == ColliderType.Box then return math.max(c.scale.x * math.abs(s.x), c.scale.z * math.abs(s.z)) * 0.5 end
    return c.scale.x * math.abs(s.x)
end

-- Everything alive whose square overlaps ours, wherever it is in height.
local function LandedOn()
    local me = entity.transform.position
    local mine = HalfWidth(entity)
    local found = {}
    for _, e in ipairs(Game.GetEntities()) do
        if e.id ~= entity.id and e.hasCollider and not e.collider.isTrigger and IsAlive(e) then
            local p = e.transform.position
            local reach = mine + HalfWidth(e)
            if math.abs(p.x - me.x) < reach and math.abs(p.z - me.z) < reach then
                table.insert(found, e)
            end
        end
    end
    return found
end

local function Fog(position)
    if fogPrefab ~= nil then Game.CreateEntity(fogPrefab, position) end
end

function OnTeleport(from)
    local player = IsPlayer(entity)
    local victims = LandedOn()

    if not player and not monstersTelefrag and #victims > 0 then
        -- Doom: P_TeleportMove fails, the monster never left.
        entity.transform.position = from
        return
    end

    for _, victim in ipairs(victims) do
        if Global.ApplyDamage ~= nil then Global.ApplyDamage(victim, 10000, entity)
        elseif victim.monsterAI ~= nil then victim.monsterAI:Hurt(entity, 10000) end
    end

    Fog(from)
    local forward = entity.transform.forward
    local landed = entity.transform.position
    Fog(Vector3(landed.x + forward.x * fogAhead, landed.y, landed.z + forward.z * fogAhead))

    if player and freezeTime > 0 and entity.hasPlayerController then
        Hold()
        frozenFor = freezeTime
    end
end

function Start()
    thirdPerson = entity.hasPlayerController and Aim.IsThirdPerson(entity)
end

function Update()
    if frozenFor <= 0 then return end
    frozenFor = frozenFor - GameTime.deltaTime
    if frozenFor <= 0 and entity.hasPlayerController then LetGo() end
end
