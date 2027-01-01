-- Scripts/Combat/Explosion.lua
--
-- ONE JOB: hurts and shoves everything near it the moment it appears, more the closer
-- it is, and shakes the view. The burn marks and debris are in Fx.lua. The picture, the
-- sound and removing it afterwards are done by the prefab's own Flipbook and events.
--
-- With Wait For Frame Event on, it goes off when its flipbook reaches a frame whose
-- Event Function is Explode, not the moment it appears. Doom's barrel works that way:
-- the barrel swells for 15 tics and the blast comes with the big fireball.
--
-- Why this is a script: dispatches can't find what's nearby or vary the damage
-- with distance.

@tooltip "How far it reaches, in units."
public number radius = 128
@tooltip "Damage to something right at the center. It gets less with distance."
public number damage = 128
@tooltip "How hard it throws something at the center, in units per second."
public number knockback = 340
@tooltip "How much it also throws things upward, as a share of Knockback. 0: no extra upward throw."
public number lift = 0.45
@tooltip "How hard it shakes the view up close. 0: not at all."
public number shakeStrength = 1
@tooltip "How far away the shake is felt, as a multiple of the Radius. 4: up to 4 times the Radius away."
public number shakeReach = 4
@tooltip "Waits to explode until its flipbook reaches the frame whose Event Function is Explode. Off: explodes as soon as it appears."
public bool waitForFrameEvent = false

local power = 1 -- damage multiplier: more than 1 for a charged shot
local alreadyHurt = nil -- who the shot itself hit, if its monster has a Damage set: not hurt twice

local function Blast(attacker)
    local centre = Aim.Centre(entity)

    for _, victim in ipairs(Game.OverlapSphere(centre, radius)) do
        local aim = victim.transform.position + Vector3(0, 24, 0)
        -- Walls and shut doors shelter whatever is behind them. Triggers (pickups,
        -- switches) and corpses have nothing to hurt.
        if victim.id ~= entity.id and not victim.collider.isTrigger and Game.LineOfSight(centre, aim) then
            local away = (aim - centre).length
            local closeness = math.max(0, 1 - away / radius)
            if alreadyHurt == nil or not alreadyHurt.isValid or victim.id ~= alreadyHurt.id then
                new Hit(math.floor(damage * power * closeness), attacker, centre):Deal(victim)
            end

            -- A static body stays put, whatever hits it. A Doom monster has already
            -- been shoved away from the centre by the damage, as in Doom (no lift).
            local body = victim.rigidbody
            local doomMonster = Global.DoomMonsters ~= nil and Global.DoomMonsters[victim.id] ~= nil
            if body ~= nil and not body.isStatic and away > 0 and not doomMonster then
                local throw = (aim - centre) * (knockback * closeness / away)
                body.velocity = body.velocity + throw + Vector3(0, knockback * closeness * lift, 0)
            end
        end
    end
end

local attacker = nil
local exploded = false

-- Called at once, or by the flipbook's Explode frame event (not public: frame events
-- call it without the hidden handle).
function Explode()
    if exploded then return end
    exploded = true
    Blast(attacker)

    local centre = Aim.Centre(entity)
    if Global.Fx ~= nil then Global.Fx.Blast(centre, radius) end

    -- Felt by whichever player is nearest.
    local viewer = Game.FindNearestWithTag("Player", centre)
    if viewer ~= nil and Global.ShakeView ~= nil then
        local reach = radius * shakeReach
        local away = (viewer.transform.position - centre).length
        if away < reach then Global.ShakeView(shakeStrength * (1 - away / reach)) end
    end
end

-- A rocket leaves its owner here, so monsters know who to blame.
function Start()
    local orders = Spawn.Take(entity)
    attacker = orders and orders.owner
    power = orders and orders.power or 1
    if orders ~= nil and orders.damage ~= nil then
        damage = orders.damage
        alreadyHurt = orders.hurt
    end
    if not waitForFrameEvent then Explode() end
end
