-- Scripts/Enemies/FireProjectile.lua
--
-- ONE JOB: makes an enemy fire projectiles, for enemies you build from the engine's own
-- Monster AI. None of the kit's enemies use it: their brain is DoomMonster.lua.
--
-- The enemy's Monster AI decides WHEN to attack and calls OnMissileReady. This
-- script turns that into shots.

@tooltip "What it fires."
public Entity projectilePrefab = nil
@tooltip "How many it fires at once, spread out like a fan."
public int shots = 1
@tooltip "Degrees between two shots next to each other, when it fires several at once."
public number fanDegrees = 0
@tooltip "Seconds between deciding to fire and the shot. Set it to match the animation."
public number delay = 0.3
@tooltip "How high above its feet the shot starts, in units."
public number muzzleHeight = 32
@tooltip "Sound of the shot. Empty: silent."
public string fireSound = ""

local function Fire(target)
    -- It may have died or lost its target while winding up.
    if not entity.isValid or entity.monsterAI.state == MonsterAIState.Dead then return end
    if target == nil or not target.isValid then return end

    local start = entity.transform.position + Vector3(0, muzzleHeight, 0)
    local aim = target.transform.position + Vector3(0, muzzleHeight * 0.75, 0)
    local toTarget = mathT.Vector3Normalize(aim - start)

    if fireSound ~= "" then Audio.PlayAt(fireSound, start) end

    for i = 1, shots do
        -- Fan the shots out evenly around the direction to the target.
        local angle = (i - (shots + 1) * 0.5) * fanDegrees
        local direction = mathT.QuaternionRotate(mathT.QuaternionAngleAxis(Vector3(0, 1, 0), angle), toTarget)

        local shot = Game.CreateEntity(projectilePrefab)
        Aim.PutCentreAt(shot, start + direction * 16)
        Spawn.Give(shot, { owner = entity, direction = direction, target = target })
    end
end

function OnMissileReady(target)
    Invoke(Fire, delay, target)
end
