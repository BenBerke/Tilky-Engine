-- Scripts/Enemies/DoomMonster.lua
--
-- ONE JOB: puts a monster's brain on an enemy. The brain is a class in
-- Scripts/Enemies/Monsters, which thinks exactly like its Doom counterpart: Kind picks
-- which one. This script passes on what happens to the enemy, and holds what you can
-- change in the inspector.
--
-- To change how a monster behaves, open its class (Kind "Imp" is Monsters/Imp.lua). To
-- make your own, see the top of Monsters/Monster.lua.

@tooltip "Which monster this is: a name from Monster.kinds, such as \"Zombieman\" or \"Imp\". It decides how it thinks and attacks."
public string kind = "Zombieman"
@tooltip "How much each of its bullets, bites, missiles and blasts hurts. A blast hurts less further away. 0: Doom's own random damage for this monster."
public number damage = 0
@tooltip "What its missile attack fires."
public Entity projectilePrefab = nil
@tooltip "This monster's own prefab, used when an Arch-vile brings it back to life. Empty: an Arch-vile can't bring it back."
public Entity raisePrefab = nil
@tooltip "Pain Elemental only: the Lost Soul it spits."
public Entity skullPrefab = nil
@tooltip "Arch-vile only: the fire it lights under its target."
public Entity firePrefab = nil
@tooltip "What it drops when it dies, such as a clip. Empty: nothing."
public Entity dropPrefab = nil
@tooltip "How far above its feet the drop appears, in units."
public number dropHeight = 16
@tooltip "How fast the drop hops up at least, in units per tic (35 tics are a second)."
public number dropTossUp = 5
@tooltip "A random extra on top of Drop Toss Up, from 0 to this. 0: every drop hops the same."
public number dropTossUpRandom = 4
@tooltip "How fast the drop can fly sideways at most, in units per tic. 0: straight up."
public number dropTossSideways = 1
@tooltip "Folder to take this monster's sounds from. \"Doom/\" plays Doom/Sounds/... instead of Sounds/... Empty: the normal sounds."
public string soundPrefix = ""
@tooltip "This monster's own prefab, used on Nightmare, where dead monsters come back at the place they started. Empty: it never comes back."
public Entity respawnPrefab = nil
@tooltip "Nightmare only: prefab of the flash when it comes back, shown at its body and at the place it started."
public Entity fogPrefab = nil
@tooltip "Event variable that holds the skill level. 5 is Nightmare: monsters are faster and come back."
public string skillVariable = "Skill"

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
