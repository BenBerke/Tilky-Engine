-- Scripts/Enemies/DoomMonster.lua
--
-- ONE JOB: puts a monster's brain on an enemy. The brain is a class in
-- Scripts/Enemies/Monsters, which thinks exactly like its Doom counterpart: Kind picks
-- which one. This script passes on what happens to the enemy, and holds what you can
-- change in the inspector.
--
-- To change how a monster behaves, open its class (Kind "Imp" is Monsters/Imp.lua). To
-- make your own, see the top of Monsters/Monster.lua.

public string kind = "Zombieman"       -- which monster: a name in Monster.kinds
public Entity projectilePrefab = nil   -- what its missile attack fires
public Entity raisePrefab = nil        -- what an Arch-vile turns its body back into (its own prefab)
public Entity skullPrefab = nil        -- Pain Elemental: the Lost Soul it spits
public Entity firePrefab = nil         -- Arch-vile: the fire it lights under its target
public Entity dropPrefab = nil         -- what it drops when it dies (a Zombie's clip); it hops up and falls
public number dropHeight = 16          -- how far above its feet the drop appears (ZDoom: 32)
public number dropTossUp = 5           -- units a tic the drop starts upward, at least (ZDoom's)
public number dropTossUpRandom = 4     -- plus up to this much more, at random (ZDoom's)
public number dropTossSideways = 1     -- up to this many units a tic sideways, either way (ZDoom's; 0 = straight up)
public string soundPrefix = ""         -- put before every sound path: "Doom/" plays Doom/Sounds/... instead of Sounds/...
public Entity respawnPrefab = nil      -- Nightmare: what comes back where it first stood (its own prefab; empty = never comes back)
public Entity fogPrefab = nil          -- Nightmare: the flash where the body was and where it comes back
public string skillVariable = "Skill"  -- 5 is Nightmare: see "Skill levels" in Monsters/Monster.lua

-- Every Doom monster in the level, by entity ID, so they can find each other. Each one is
-- a Monster object.
Global.DoomMonsters = Global.DoomMonsters or {}

-- Doom's rule for missiles: one kind never hurts its own kind (Barons and Knights
-- count as one). Projectile.lua asks this.
function Global.SameSpecies(a, b)
    local ma = a ~= nil and Global.DoomMonsters[a.id]
    local mb = b ~= nil and Global.DoomMonsters[b.id]
    if not ma or not mb then return false end
    return ma.species == mb.species
end

local brain = nil

-- Kinds made for older versions of the kit: a table of numbers and states in
-- Global.DoomKinds[name]. It can use any action the kit's own monsters have.
local function FromTable(def)
    local uses = {}
    for _, state in pairs(def.states) do
        if state.action ~= nil then uses[state.action] = true end
    end
    local made
    if uses.SkullAttack then made = new LostSoul()
    elseif uses.VileChase or uses.VileTarget then made = new ArchVile()
    elseif uses.PainAttack or uses.PainDie then made = new PainElemental()
    else made = new Monster() end

    for action in pairs(uses) do
        if made[action] == nil then
            for _, make in pairs(Monster.kinds) do
                made[action] = make()[action]
                if made[action] ~= nil then break end
            end
        end
    end
    for key, value in pairs(def) do made[key] = value end
    return made
end

-- Its brain, made the first time anything needs it. That's normally Start, but something
-- can hurt a monster in the moment between it appearing and its Start.
local function Brain()
    if brain ~= nil then return brain end

    local def = Global.DoomKinds and Global.DoomKinds[kind]
    local make = Monster.kinds[kind]
    if def ~= nil then brain = FromTable(def)
    elseif make ~= nil then brain = make()
    else
        Debug.Print("DoomMonster: unknown kind '" .. tostring(kind) .. "' on " .. entity.name)
        return nil
    end
    brain:Begin(entity, entity:GetScript("DoomMonster"), kind)
    return brain
end

-- ── Used by other scripts ───────────────────────────────────────────────────

-- Called through Global.ApplyDamage (DamageRules.lua). `from` is optional: a Hit, or
-- where the hit came from, if not from the attacker.
public function Damage(amount, source, from)
    local mine = Brain()
    if mine ~= nil then mine:Damage(Hit.Of(amount, source, from)) end
end

-- For other scripts and tests: the state it is in (e.g. "see3"), the tics left in
-- it, who it is after, and a number that goes up on every change of state.
public function GetState()
    if brain == nil then return nil, 0, nil, 0 end
    return brain.stateName, brain.tics, brain.target, brain.stateSerial
end

-- ── Callbacks ───────────────────────────────────────────────────────────────

function Start()
    Brain()
end

function FixedUpdate()
    if brain ~= nil then brain:Tic() end
end

function OnTargetSpotted(spotted)
    if brain ~= nil then brain:Spotted(spotted) end
end

function OnTargetLost()
    if brain ~= nil then brain.target = nil end
end

function OnDeath(attacker)
    local mine = Brain()
    if mine ~= nil then mine:Die() end
end

function OnDestroy()
    if brain ~= nil and Global.DoomMonsters[entity.id] == brain then Global.DoomMonsters[entity.id] = nil end
end
