-- Scripts/Enemies/BossSpitter.lua
--
-- ONE JOB: Doom's monster spawner for the Boss Brain level. It is invisible. It
-- looks for the player every 10 tics; once it sees them it calls out, waits 181
-- tics, then throws a Spawn Cube every 150 tics at the next Boss Target in the
-- level (they take turns), and each cube turns into a random monster where it lands
-- (BossCube.lua). It stops when no Boss Brain is alive. All of that is Doom's
-- A_Look, A_BrainAwake and A_BrainSpit, counted in tics: FixedUpdate runs at Doom's
-- 35 tics a second.
--
-- To use it: put a Boss Brain where the player can shoot it, a Boss Spitter where
-- the cubes should come from, and Boss Targets where monsters should appear.
--
-- The chances are Doom's: out of 256, 50 Serpentipede, 40 Flesh Worm, 30 Stealth
-- Worm, 10 Matribite, 30 Trilobite, 2 Necromancer, 10 Hangman, 20 Technospider,
-- 30 Combat Slug, 24 Pain Bringer and 10 Pain Lord. Change a chance to 0 to leave
-- that monster out.

public Entity cubePrefab = nil
public int wakeTics = 181           -- tics from seeing the player to the first cube
public int spitTics = 150           -- tics between cubes
public int lookTics = 10            -- tics between looks while waiting
public number sightRange = 6000     -- how far it can see the player from
public string wakeSound = ""        -- heard everywhere when it wakes
public string spitSound = ""
public string skillVariable = "Skill"  -- on the two easy skills it only spits every other time, as Doom's does

public Entity monster1 = nil
public int chance1 = 50
public Entity monster2 = nil
public int chance2 = 40
public Entity monster3 = nil
public int chance3 = 30
public Entity monster4 = nil
public int chance4 = 10
public Entity monster5 = nil
public int chance5 = 30
public Entity monster6 = nil
public int chance6 = 2
public Entity monster7 = nil
public int chance7 = 10
public Entity monster8 = nil
public int chance8 = 20
public Entity monster9 = nil
public int chance9 = 30
public Entity monster10 = nil
public int chance10 = 24
public Entity monster11 = nil
public int chance11 = 10

local awake = false
local wait = 0
local nextTarget = 1

local function PickMonster()
    local monsters = { monster1, monster2, monster3, monster4, monster5, monster6, monster7, monster8, monster9, monster10, monster11 }
    local chances = { chance1, chance2, chance3, chance4, chance5, chance6, chance7, chance8, chance9, chance10, chance11 }
    local total = 0
    for i = 1, #chances do
        if monsters[i] ~= nil then total = total + math.max(0, chances[i]) end
    end
    if total <= 0 then return nil end
    local roll = math.random() * total
    for i = 1, #chances do
        if monsters[i] ~= nil and chances[i] > 0 then
            roll = roll - chances[i]
            if roll < 0 then return monsters[i] end
        end
    end
    return nil
end

local function BrainAlive()
    for _, brain in ipairs(Game.FindEntitiesWithTag("Boss Brain")) do
        if brain.monsterAI ~= nil and brain.monsterAI.state ~= MonsterAIState.Dead then return true end
    end
    return false
end

local easy = false

local function Spit()
    -- Doom's A_BrainSpit: on skills 1 and 2, every other turn does nothing.
    easy = not easy
    local skill = Game.GetVariable(skillVariable)
    if skill >= 1 and skill <= 2 and not easy then return end

    local targets = Game.FindEntitiesWithTag("Boss Target")
    if #targets == 0 or cubePrefab == nil then return end
    table.sort(targets, function(a, b) return a.id < b.id end)
    if nextTarget > #targets then nextTarget = 1 end
    local target = targets[nextTarget]
    nextTarget = nextTarget + 1

    local monster = PickMonster()
    if monster == nil then return end
    local cube = Game.CreateEntity(cubePrefab, entity.transform.position)
    Global.CubeOrders = Global.CubeOrders or {}
    Global.CubeOrders[cube.id] = { to = target.transform.position, monster = monster }
    if spitSound ~= "" then Audio.PlayAt(spitSound, entity.transform.position) end
end

-- One Doom tic.
function FixedUpdate()
    wait = wait - 1
    if wait > 0 then return end

    if not awake then
        wait = lookTics
        local player = Game.FindNearestWithTag("Player", entity, sightRange)
        if player == nil then return end
        local from = entity.transform.position
        if not Game.LineOfSight(from, player.transform.position + Vector3(0, 40, 0)) then return end
        awake = true
        -- Doom plays it at full volume, everywhere.
        if wakeSound ~= "" then Audio.Play2D(wakeSound) end
        wait = wakeTics
        return
    end

    wait = spitTics
    if BrainAlive() then Spit() end
end
