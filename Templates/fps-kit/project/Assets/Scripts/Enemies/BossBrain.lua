-- Scripts/Enemies/BossBrain.lua
--
-- ONE JOB: the Boss Brain's show. It flinches and screams at every hit, and when it
-- dies it bursts into explosions for a few seconds. They are only pictures: they
-- hurt nobody.
--
-- The rest is in the prefab, so you can see and change it: its Monster AI has the
-- health, and its Died event ends the level (Show on the Intermission, a few
-- seconds later). Boss Spitters (BossSpitter.lua) stop when no Boss Brain is left.

@tooltip "Prefab of the explosions while it dies. They hurt nobody."
public Entity explosionPrefab = nil
@tooltip "Seconds it keeps bursting."
public number explosionSeconds = 3.2
@tooltip "How far from its middle the bursts go, in units."
public number spread = 160
@tooltip "Animation when it's hit. Empty: none."
public string painFlipbook = ""
@tooltip "Sound when it's hit. Empty: silent."
public string painSound = ""
@tooltip "Sound of the bursts. Empty: silent."
public string burstSound = ""

local bursting = 0

local function Burst()
    if not entity.isValid or bursting <= 0 then return end
    bursting = bursting - 1

    local base = entity.transform.position
    local offset = Vector3((math.random() * 2 - 1) * spread, math.random() * spread, (math.random() * 2 - 1) * spread)
    if explosionPrefab ~= nil then Game.CreateEntity(explosionPrefab, base + offset) end
    if burstSound ~= "" and bursting % 3 == 0 then Audio.PlayAt(burstSound, base + offset) end
    Invoke(Burst, 0.1)
end

function OnPain(attacker)
    if entity.monsterAI.state == MonsterAIState.Dead then return end
    if painFlipbook ~= "" then entity.flipbook:Play(painFlipbook, true) end
    if painSound ~= "" then Audio.PlayAt(painSound, entity.transform.position) end
end

function OnDeath(attacker)
    entity.collider.isTrigger = true
    bursting = math.floor(explosionSeconds / 0.1)
    Burst()
end
