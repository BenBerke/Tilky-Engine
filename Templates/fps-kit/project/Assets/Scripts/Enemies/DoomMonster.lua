-- Scripts/Enemies/DoomMonster.lua
--
-- ONE JOB: makes a monster think exactly like its Doom counterpart.
--
-- Doom runs at 35 tics a second, and so does FixedUpdate in this project (Project
-- Settings > Scripting > Fixed Update Rate). So every FixedUpdate below is one Doom
-- tic, and the tables further down are Doom's own: which picture each state shows,
-- how many tics it lasts, what it does (Doom's A_ functions) and where it goes next.
-- Health, speeds, pain chances, reaction times, damage rolls, bullet spread, refire
-- chances, which monsters fight each other: all Doom's.
--
-- What the engine still does for it:
--   * the Monster AI component keeps its health, notices the player (sight and
--     sound, Doom's A_Look) and fires its Died event, which counts the kill;
--   * the Pathfinder does the walking (Doom's P_NewChaseDir and P_Move).
-- Everything else is here. The Monster AI's own attack and pain settings are off
-- on purpose in every kit enemy: this script decides.
--
-- To make your own monster: copy a kind in KINDS below, give it a new name, and set
-- Kind on the prefab's DoomMonster script. Its Flipbook must have one frame per
-- picture letter, named "A", "B", ... (see Animations/Enemies/<name>/Frames.fpk).
-- Other scripts can add kinds too, before the level starts: Global.DoomKinds[name] = {...}.
--
-- Skill levels (the Skill event variable, 1 to 5, from the main menu), as Doom's:
--   * Nightmare (5): no reaction time, so it can fire the moment it sees you; it can
--     fire in the middle of a walk; Demons and Spectres move, bite and flinch twice
--     as fast (their states marked fastStates); Imp, Cacodemon, Hell Knight and Baron
--     fireballs fly at fastMissileSpeed; and 12 seconds after it dies, a monster with
--     a Respawn Prefab may come back where it first stood, in a flash of fog.
--   * Which monsters are in the level at all is SkillFilter.lua's job (the Easy,
--     Normal and Hard tags).

public string kind = "Zombieman"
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
public string skillVariable = "Skill"  -- 5 is Nightmare: see "Skill levels" below

-- ── Doom's numbers ──────────────────────────────────────────────────────────

local MELEERANGE = 64
local MISSILERANGE = 32 * 64
local BASETHRESHOLD = 100
local SKULLSPEED = 20
local FATSPREAD = 90 / 8
local TICRATE = 35
local LOST_SOUL_LIMIT = 20

local function Snd(name) return "Sounds/" .. name .. ".wav" end

-- A state: { picture letter, tics (-1 = for ever), action or nil, next state }.
-- Sequences are written as lists and named <name>1, <name>2, ...
local function Seq(states, name, frames, nextName)
    for i, f in ipairs(frames) do
        local following = i < #frames and (name .. (i + 1)) or nextName
        states[name .. i] = { frame = f[1], tics = f[2], action = f[3], next = following, group = name }
    end
end

-- Zombieman, Shotgun Guy and Chaingunner share sounds.
local ZOMBIE_SIGHT = { Snd("Monsters/zombie sight 1"), Snd("Monsters/zombie sight 2"), Snd("Monsters/zombie sight 3") }
local ZOMBIE_DEATH = { Snd("Monsters/zombie death 1"), Snd("Monsters/zombie death 2"), Snd("Monsters/zombie death 3") }

-- Each kind is Doom's mobjinfo: health is on the Monster AI component (so it shows in
-- the inspector), everything else is here.
local KINDS = {}

-- Zombieman (POSS)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 4, "Chase" }, { "A", 4, "Chase" }, { "B", 4, "Chase" }, { "B", 4, "Chase" },
                    { "C", 4, "Chase" }, { "C", 4, "Chase" }, { "D", 4, "Chase" }, { "D", 4, "Chase" } }, "see1")
    Seq(s, "missile", { { "E", 10, "FaceTarget" }, { "F", 8, "PosAttack" }, { "E", 8 } }, "see1")
    Seq(s, "pain", { { "G", 3 }, { "G", 3, "Pain" } }, "see1")
    Seq(s, "death", { { "H", 5 }, { "I", 5, "Scream" }, { "J", 5, "Fall" }, { "K", 5 }, { "L", -1 } }, nil)
    Seq(s, "raise", { { "K", 5 }, { "J", 5 }, { "I", 5 }, { "H", 5 } }, "see1")
    KINDS.Zombieman = { states = s, speed = 8, radius = 20, mass = 100, painChance = 200, reactionTime = 8,
        missile = true, see = ZOMBIE_SIGHT, pain = Snd("Monsters/zombie pain"), death = ZOMBIE_DEATH,
        active = Snd("Monsters/zombie active"), shot = Snd("Weapons/pistol") }
end

-- Shotgun Guy (SPOS)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                    { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "E", 10, "FaceTarget" }, { "F", 10, "SPosAttack" }, { "E", 10 } }, "see1")
    Seq(s, "pain", { { "G", 3 }, { "G", 3, "Pain" } }, "see1")
    Seq(s, "death", { { "H", 5 }, { "I", 5, "Scream" }, { "J", 5, "Fall" }, { "K", 5 }, { "L", -1 } }, nil)
    Seq(s, "raise", { { "L", 5 }, { "K", 5 }, { "J", 5 }, { "I", 5 }, { "H", 5 } }, "see1")
    KINDS.ShotgunGuy = { states = s, speed = 8, radius = 20, mass = 100, painChance = 170, reactionTime = 8,
        missile = true, see = ZOMBIE_SIGHT, pain = Snd("Monsters/zombie pain"), death = ZOMBIE_DEATH,
        active = Snd("Monsters/zombie active"), shot = Snd("Weapons/shotgun") }
end

-- Chaingunner (CPOS)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                    { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "E", 10, "FaceTarget" }, { "F", 4, "CPosAttack" }, { "E", 4, "CPosAttack" }, { "F", 1, "CPosRefire" } }, "missile2")
    Seq(s, "pain", { { "G", 3 }, { "G", 3, "Pain" } }, "see1")
    Seq(s, "death", { { "H", 5 }, { "I", 5, "Scream" }, { "J", 5, "Fall" }, { "K", 5 }, { "L", 5 }, { "M", 5 }, { "N", -1 } }, nil)
    Seq(s, "raise", { { "N", 5 }, { "M", 5 }, { "L", 5 }, { "K", 5 }, { "J", 5 }, { "I", 5 }, { "H", 5 } }, "see1")
    KINDS.Chaingunner = { states = s, speed = 8, radius = 20, mass = 100, painChance = 170, reactionTime = 8,
        missile = true, see = ZOMBIE_SIGHT, pain = Snd("Monsters/zombie pain"), death = ZOMBIE_DEATH,
        active = Snd("Monsters/zombie active"), shot = Snd("Weapons/shotgun") }
end

-- Wolfenstein SS (SSWV)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                    { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "E", 10, "FaceTarget" }, { "F", 10, "FaceTarget" }, { "G", 4, "CPosAttack" },
                        { "F", 6, "FaceTarget" }, { "G", 4, "CPosAttack" }, { "F", 1, "CPosRefire" } }, "missile2")
    Seq(s, "pain", { { "H", 3 }, { "H", 3, "Pain" } }, "see1")
    Seq(s, "death", { { "I", 5 }, { "J", 5, "Scream" }, { "K", 5, "Fall" }, { "L", 5 }, { "M", -1 } }, nil)
    Seq(s, "raise", { { "M", 5 }, { "L", 5 }, { "K", 5 }, { "J", 5 }, { "I", 5 } }, "see1")
    KINDS.WolfensteinSS = { states = s, speed = 8, radius = 20, mass = 100, painChance = 170, reactionTime = 8,
        missile = true, see = { Snd("Monsters/sailor sight") }, pain = Snd("Monsters/zombie pain"),
        death = { Snd("Monsters/sailor death") }, active = Snd("Monsters/zombie active"), shot = Snd("Weapons/shotgun") }
end

-- Imp (TROO)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                    { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "E", 8, "FaceTarget" }, { "F", 8, "FaceTarget" }, { "G", 6, "TroopAttack" } }, "see1")
    Seq(s, "pain", { { "H", 2 }, { "H", 2, "Pain" } }, "see1")
    Seq(s, "death", { { "I", 8 }, { "J", 8, "Scream" }, { "K", 6 }, { "L", 6, "Fall" }, { "M", -1 } }, nil)
    Seq(s, "raise", { { "M", 8 }, { "L", 8 }, { "K", 6 }, { "J", 6 }, { "I", 6 } }, "see1")
    KINDS.Imp = { states = s, speed = 8, radius = 20, mass = 100, painChance = 200, reactionTime = 8,
        melee = "missile1", missile = true, missileSpeed = 10, fastMissileSpeed = 20, missileSound = Snd("World/fireball shoot"),
        see = { Snd("Monsters/serpentipede sight 1"), Snd("Monsters/serpentipede sight 2") }, pain = Snd("Monsters/zombie pain"),
        death = { Snd("Monsters/serpentipede death 1"), Snd("Monsters/serpentipede death 2") },
        active = Snd("Monsters/serpentipede active"), claw = Snd("Monsters/claw") }
end

-- Demon (SARG) and Spectre (the same, but hard to see)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 2, "Chase" }, { "A", 2, "Chase" }, { "B", 2, "Chase" }, { "B", 2, "Chase" },
                    { "C", 2, "Chase" }, { "C", 2, "Chase" }, { "D", 2, "Chase" }, { "D", 2, "Chase" } }, "see1")
    Seq(s, "melee", { { "E", 8, "FaceTarget" }, { "F", 8, "FaceTarget" }, { "G", 8, "SargAttack" } }, "see1")
    Seq(s, "pain", { { "H", 2 }, { "H", 2, "Pain" } }, "see1")
    Seq(s, "death", { { "I", 8 }, { "J", 8, "Scream" }, { "K", 4 }, { "L", 4, "Fall" }, { "M", 4 }, { "N", -1 } }, nil)
    Seq(s, "raise", { { "N", 5 }, { "M", 5 }, { "L", 5 }, { "K", 5 }, { "J", 5 }, { "I", 5 } }, "see1")
    KINDS.Demon = { states = s, speed = 10, radius = 30, mass = 400, painChance = 180, reactionTime = 8,
        melee = "melee1", attackSound = Snd("Monsters/worm attack"),
        fastStates = { see = true, melee = true, pain = true }, -- Doom's S_SARG_RUN1 to S_SARG_PAIN2
        see = { Snd("Monsters/worm sight") }, pain = Snd("Monsters/worm pain"), death = { Snd("Monsters/worm death") },
        active = Snd("Monsters/worm active") }
    KINDS.Spectre = {}
    for k, v in pairs(KINDS.Demon) do KINDS.Spectre[k] = v end
    KINDS.Spectre.shadow = true
end

-- Lost Soul (SKUL)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 6, "Chase" }, { "B", 6, "Chase" } }, "see1")
    Seq(s, "missile", { { "C", 10, "FaceTarget" }, { "D", 4, "SkullAttack" }, { "C", 4 }, { "D", 4 } }, "missile3")
    Seq(s, "pain", { { "E", 3 }, { "E", 3, "Pain" } }, "see1")
    Seq(s, "death", { { "F", 6 }, { "G", 6, "Scream" }, { "H", 6 }, { "I", 6, "Fall" }, { "J", 6 }, { "K", 6 } }, "remove")
    KINDS.LostSoul = { states = s, speed = 8, radius = 16, mass = 50, painChance = 256, reactionTime = 8,
        missile = true, flies = true, halveRange = true, damage = 3, attackSound = Snd("Monsters/deadflare attack"),
        pain = Snd("Monsters/worm pain"), death = { Snd("Monsters/deadflare death") }, active = Snd("Monsters/worm active") }
end

-- Cacodemon (HEAD)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "B", 5, "FaceTarget" }, { "C", 5, "FaceTarget" }, { "D", 5, "HeadAttack" } }, "see1")
    Seq(s, "pain", { { "E", 3 }, { "E", 3, "Pain" }, { "F", 6 } }, "see1")
    Seq(s, "death", { { "G", 8 }, { "H", 8, "Scream" }, { "I", 8 }, { "J", 8 }, { "K", 8, "Fall" }, { "L", -1 } }, nil)
    Seq(s, "raise", { { "L", 8 }, { "K", 8 }, { "J", 8 }, { "I", 8 }, { "H", 8 }, { "G", 8 } }, "see1")
    KINDS.Cacodemon = { states = s, speed = 8, radius = 31, mass = 400, painChance = 128, reactionTime = 8,
        missile = true, flies = true, missileSpeed = 10, fastMissileSpeed = 20, missileSound = Snd("World/fireball shoot"),
        see = { Snd("Monsters/trilobite sight") }, pain = Snd("Monsters/worm pain"), death = { Snd("Monsters/trilobite death") },
        active = Snd("Monsters/worm active") }
end

-- Baron of Hell (BOSS) and Hell Knight (BOS2): their fireballs don't hurt each other.
do
    local function Bruiser(sight, death)
        local s = {}
        Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
        Seq(s, "see", { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                        { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" } }, "see1")
        Seq(s, "missile", { { "E", 8, "FaceTarget" }, { "F", 8, "FaceTarget" }, { "G", 8, "BruisAttack" } }, "see1")
        Seq(s, "pain", { { "H", 2 }, { "H", 2, "Pain" } }, "see1")
        Seq(s, "death", { { "I", 8 }, { "J", 8, "Scream" }, { "K", 8 }, { "L", 8, "Fall" }, { "M", 8 }, { "N", 8 }, { "O", -1 } }, nil)
        Seq(s, "raise", { { "O", 8 }, { "N", 8 }, { "M", 8 }, { "L", 8 }, { "K", 8 }, { "J", 8 }, { "I", 8 } }, "see1")
        return { states = s, speed = 8, radius = 24, mass = 1000, painChance = 50, reactionTime = 8,
            melee = "missile1", missile = true, species = "Bruiser", missileSpeed = 15, fastMissileSpeed = 20, missileSound = Snd("World/fireball shoot"),
            see = { Snd(sight) }, pain = Snd("Monsters/worm pain"), death = { Snd(death) },
            active = Snd("Monsters/worm active"), claw = Snd("Monsters/claw") }
    end
    KINDS.BaronOfHell = Bruiser("Monsters/pain lord sight", "Monsters/pain lord death")
    KINDS.HellKnight = Bruiser("Monsters/pain bringer sight", "Monsters/pain bringer death")
end

-- Revenant (SKEL)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 2, "Chase" }, { "A", 2, "Chase" }, { "B", 2, "Chase" }, { "B", 2, "Chase" },
                    { "C", 2, "Chase" }, { "C", 2, "Chase" }, { "D", 2, "Chase" }, { "D", 2, "Chase" },
                    { "E", 2, "Chase" }, { "E", 2, "Chase" }, { "F", 2, "Chase" }, { "F", 2, "Chase" } }, "see1")
    Seq(s, "melee", { { "G", 0, "FaceTarget" }, { "G", 6, "SkelWhoosh" }, { "H", 6, "FaceTarget" }, { "I", 6, "SkelFist" } }, "see1")
    Seq(s, "missile", { { "J", 0, "FaceTarget" }, { "J", 10, "SkelMissile" }, { "K", 10, "FaceTarget" } }, "see1")
    Seq(s, "pain", { { "L", 5 }, { "L", 5, "Pain" } }, "see1")
    Seq(s, "death", { { "L", 7 }, { "M", 7 }, { "N", 7, "Scream" }, { "O", 7, "Fall" }, { "P", 7 }, { "Q", -1 } }, nil)
    Seq(s, "raise", { { "Q", 5 }, { "P", 5 }, { "O", 5 }, { "N", 5 }, { "M", 5 }, { "L", 5 } }, "see1")
    KINDS.Revenant = { states = s, speed = 10, radius = 20, mass = 500, painChance = 100, reactionTime = 8,
        melee = "melee1", missile = true, minMissileRange = 196, halveRange = true, missileSpeed = 10, missileSound = Snd("Monsters/hangman shoot"),
        see = { Snd("Monsters/hangman sight") }, pain = Snd("Monsters/zombie pain"), death = { Snd("Monsters/hangman death") },
        active = Snd("Monsters/hangman active"), swing = Snd("Monsters/hangman swing"), punch = Snd("Monsters/hangman punch") }
end

-- Mancubus (FATT)
do local s = {}
    Seq(s, "spawn", { { "A", 15, "Look" }, { "B", 15, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 4, "Chase" }, { "A", 4, "Chase" }, { "B", 4, "Chase" }, { "B", 4, "Chase" },
                    { "C", 4, "Chase" }, { "C", 4, "Chase" }, { "D", 4, "Chase" }, { "D", 4, "Chase" },
                    { "E", 4, "Chase" }, { "E", 4, "Chase" }, { "F", 4, "Chase" }, { "F", 4, "Chase" } }, "see1")
    Seq(s, "missile", { { "G", 20, "FatRaise" }, { "H", 10, "FatAttack1" }, { "I", 5, "FaceTarget" }, { "G", 5, "FaceTarget" },
                        { "H", 10, "FatAttack2" }, { "I", 5, "FaceTarget" }, { "G", 5, "FaceTarget" },
                        { "H", 10, "FatAttack3" }, { "I", 5, "FaceTarget" }, { "G", 5, "FaceTarget" } }, "see1")
    Seq(s, "pain", { { "J", 3 }, { "J", 3, "Pain" } }, "see1")
    Seq(s, "death", { { "K", 6 }, { "L", 6, "Scream" }, { "M", 6, "Fall" }, { "N", 6 }, { "O", 6 }, { "P", 6 },
                      { "Q", 6 }, { "R", 6 }, { "S", 6 }, { "T", -1 } }, nil)
    Seq(s, "raise", { { "R", 5 }, { "Q", 5 }, { "P", 5 }, { "O", 5 }, { "N", 5 }, { "M", 5 }, { "L", 5 }, { "K", 5 } }, "see1")
    KINDS.Mancubus = { states = s, speed = 8, radius = 48, mass = 1000, painChance = 80, reactionTime = 8,
        missile = true, missileSpeed = 20, missileSound = Snd("World/fireball shoot"), raiseArms = Snd("Monsters/slug shoot"),
        see = { Snd("Monsters/slug sight") }, pain = Snd("Monsters/slug pain"), death = { Snd("Monsters/slug death") },
        active = Snd("Monsters/zombie active") }
end

-- Arachnotron (BSPI)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "sight", { { "A", 20 } }, "see1")
    Seq(s, "see", { { "A", 3, "BabyMetal" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                    { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "BabyMetal" }, { "D", 3, "Chase" },
                    { "E", 3, "Chase" }, { "E", 3, "Chase" }, { "F", 3, "Chase" }, { "F", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "A", 20, "FaceTarget" }, { "G", 4, "BspiAttack" }, { "H", 4 }, { "H", 4, "SpidRefire" } }, "missile2")
    Seq(s, "pain", { { "I", 3 }, { "I", 3, "Pain" } }, "see1")
    Seq(s, "death", { { "J", 20, "Scream" }, { "K", 7, "Fall" }, { "L", 7 }, { "M", 7 }, { "N", 7 }, { "O", 7 }, { "P", -1 } }, nil)
    Seq(s, "raise", { { "P", 5 }, { "O", 5 }, { "N", 5 }, { "M", 5 }, { "L", 5 }, { "K", 5 }, { "J", 5 } }, "see1")
    KINDS.Arachnotron = { states = s, seeState = "sight1", speed = 12, radius = 64, mass = 600, painChance = 128, reactionTime = 8,
        missile = true, missileSpeed = 25, missileSound = Snd("Weapons/plasma"), walk = Snd("Monsters/spider walk"),
        see = { Snd("Monsters/spider sight") }, pain = Snd("Monsters/worm pain"), death = { Snd("Monsters/spider death") },
        active = Snd("Monsters/spider active") }
end

-- Cyberdemon (CYBR)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 3, "Hoof" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                    { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Metal" }, { "D", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "E", 6, "FaceTarget" }, { "F", 12, "CyberAttack" }, { "E", 12, "FaceTarget" },
                        { "F", 12, "CyberAttack" }, { "E", 12, "FaceTarget" }, { "F", 12, "CyberAttack" } }, "see1")
    Seq(s, "pain", { { "G", 10, "Pain" } }, "see1")
    Seq(s, "death", { { "H", 10 }, { "I", 10, "Scream" }, { "J", 10 }, { "K", 10 }, { "L", 10 }, { "M", 10, "Fall" },
                      { "N", 10 }, { "O", 10 }, { "P", 30 }, { "P", -1 } }, nil)
    KINDS.Cyberdemon = { states = s, speed = 16, radius = 40, mass = 1000, painChance = 20, reactionTime = 8,
        missile = true, halveRange = true, cap160 = true, boss = true, blastProof = true, missileSpeed = 20, missileSound = Snd("Weapons/rocket launcher"),
        hoof = Snd("Monsters/tripod hoof"), metal = Snd("World/metal step"),
        see = { Snd("Monsters/tripod sight") }, pain = Snd("Monsters/worm pain"), death = { Snd("Monsters/tripod death") },
        active = Snd("Monsters/worm active") }
end

-- Spider Mastermind (SPID)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 3, "Metal" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                    { "C", 3, "Metal" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" },
                    { "E", 3, "Metal" }, { "E", 3, "Chase" }, { "F", 3, "Chase" }, { "F", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "A", 20, "FaceTarget" }, { "G", 4, "SPosAttack" }, { "H", 4, "SPosAttack" }, { "H", 1, "SpidRefire" } }, "missile2")
    Seq(s, "pain", { { "I", 3 }, { "I", 3, "Pain" } }, "see1")
    Seq(s, "death", { { "J", 20, "Scream" }, { "K", 10, "Fall" }, { "L", 10 }, { "M", 10 }, { "N", 10 }, { "O", 10 },
                      { "P", 10 }, { "Q", 10 }, { "R", 10 }, { "S", 30 }, { "S", -1 } }, nil)
    KINDS.SpiderMastermind = { states = s, speed = 12, radius = 128, mass = 1000, painChance = 40, reactionTime = 8,
        missile = true, halveRange = true, boss = true, blastProof = true, shot = Snd("Weapons/shotgun"),
        metal = Snd("World/metal step"),
        see = { Snd("Monsters/large spider sight") }, pain = Snd("Monsters/worm pain"), death = { Snd("Monsters/large spider death") },
        active = Snd("Monsters/worm active") }
end

-- Pain Elemental (PAIN)
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
                    { "C", 3, "Chase" }, { "C", 3, "Chase" } }, "see1")
    Seq(s, "missile", { { "D", 5, "FaceTarget" }, { "E", 5, "FaceTarget" }, { "F", 5, "FaceTarget" }, { "F", 0, "PainAttack" } }, "see1")
    Seq(s, "pain", { { "G", 6 }, { "G", 6, "Pain" } }, "see1")
    Seq(s, "death", { { "H", 8 }, { "I", 8, "Scream" }, { "J", 8 }, { "K", 8 }, { "L", 8, "PainDie" }, { "M", 8 } }, "remove")
    Seq(s, "raise", { { "M", 8 }, { "L", 8 }, { "K", 8 }, { "J", 8 }, { "I", 8 }, { "H", 8 } }, "see1")
    KINDS.PainElemental = { states = s, speed = 8, radius = 31, mass = 400, painChance = 128, reactionTime = 8,
        missile = true, flies = true,
        see = { Snd("Monsters/matribite sight") }, pain = Snd("Monsters/matribite pain"), death = { Snd("Monsters/matribite death") },
        active = Snd("Monsters/worm active") }
end

-- Arch-vile (VILE). Its heal pictures are Doom's [ \ ], called 1 2 3 here.
do local s = {}
    Seq(s, "spawn", { { "A", 10, "Look" }, { "B", 10, "Look" } }, "spawn1")
    Seq(s, "see", { { "A", 2, "VileChase" }, { "A", 2, "VileChase" }, { "B", 2, "VileChase" }, { "B", 2, "VileChase" },
                    { "C", 2, "VileChase" }, { "C", 2, "VileChase" }, { "D", 2, "VileChase" }, { "D", 2, "VileChase" },
                    { "E", 2, "VileChase" }, { "E", 2, "VileChase" }, { "F", 2, "VileChase" }, { "F", 2, "VileChase" } }, "see1")
    Seq(s, "missile", { { "G", 0, "VileStart" }, { "G", 10, "FaceTarget" }, { "H", 8, "VileTarget" }, { "I", 8, "FaceTarget" },
                        { "J", 8, "FaceTarget" }, { "K", 8, "FaceTarget" }, { "L", 8, "FaceTarget" }, { "M", 8, "FaceTarget" },
                        { "N", 8, "FaceTarget" }, { "O", 8, "VileAttack" }, { "P", 20 } }, "see1")
    Seq(s, "heal", { { "1", 10 }, { "2", 10 }, { "3", 10 } }, "see1")
    Seq(s, "pain", { { "Q", 5 }, { "Q", 5, "Pain" } }, "see1")
    Seq(s, "death", { { "Q", 7 }, { "R", 7, "Scream" }, { "S", 7, "Fall" }, { "T", 7 }, { "U", 7 }, { "V", 7 },
                      { "W", 7 }, { "X", 7 }, { "Y", 7 }, { "Z", -1 } }, nil)
    KINDS.ArchVile = { states = s, speed = 15, radius = 20, mass = 500, painChance = 10, reactionTime = 8,
        missile = true, maxMissileRange = 14 * 64, isVile = true,
        attackSound = Snd("Monsters/necromancer attack"), fireStart = Snd("World/fire start"), fireCrackle = Snd("World/fire"),
        blast = Snd("World/barrel explode"), raiseSound = Snd("Player/gib"),
        see = { Snd("Monsters/necromancer sight") }, pain = Snd("Monsters/necromancer pain"), death = { Snd("Monsters/necromancer death") },
        active = Snd("Monsters/necromancer active") }
end

-- Commander Keen (KEEN): hangs there. Its death opens the way once every one is dead.
do local s = {}
    Seq(s, "spawn", { { "A", -1 } }, nil)
    Seq(s, "pain", { { "M", 4 }, { "M", 8, "Pain" } }, "spawn1")
    Seq(s, "death", { { "A", 6 }, { "B", 6 }, { "C", 6, "Scream" }, { "D", 6 }, { "E", 6 }, { "F", 6 }, { "G", 6 },
                      { "H", 6 }, { "I", 6 }, { "J", 6 }, { "K", 6, "KeenDie" }, { "L", -1 } }, nil)
    KINDS.CommanderKeen = { states = s, speed = 0, radius = 16, mass = 10000000, painChance = 256, reactionTime = 8,
        hangs = true, pain = Snd("Monsters/captive pod pain"), death = { Snd("Monsters/captive pod death") } }
end

Global.DoomKinds = Global.DoomKinds or {}
for name, def in pairs(KINDS) do
    if Global.DoomKinds[name] == nil then Global.DoomKinds[name] = def end
end

-- Every Doom monster in the level, by entity id, so they can find each other.
Global.DoomMonsters = Global.DoomMonsters or {}

-- Doom's rule for missiles: one kind never hurts its own kind (Barons and Knights
-- count as one). Projectile.lua asks this.
function Global.SameSpecies(a, b)
    local ma = a ~= nil and Global.DoomMonsters[a.id]
    local mb = b ~= nil and Global.DoomMonsters[b.id]
    if not ma or not mb then return false end
    return ma.species == mb.species
end

-- ── This monster ────────────────────────────────────────────────────────────

local def = nil
local stateName = nil
local state = nil
local stateSerial = 0      -- goes up on every state change, so an action can tell it changed state
local raising = false      -- getting up after an Arch-vile's heal
local tics = 0
local angle = 0            -- which way it faces, in degrees (transform rotation Y)
local target = nil
local threshold = 0
local reactiontime = 0
local justHit = false
local justAttacked = false
local walking = nil
local dead = false
local skullFly = false     -- a Lost Soul's charge
local skullVelocity = nil  -- units per tic
local lastPosition = nil
local lastTime = 0
local skullFrames = 0     -- frames measured since the charge began
local standMoveCount = 0  -- Doom's movecount while the Pathfinder stands still
local stoppedFlying = false
local fire = nil           -- Arch-vile: its fire, while it burns
local fireTics = 0
local fireVictim = nil
local nightmare = false    -- skill 5: Doom's fast monsters and respawning
local vanished = false     -- went to Doom's S_NULL: no body left to come back
local corpseTics = 0       -- tics since its body came to rest (Doom counts movecount up)
local levelTic = 0         -- tics since it started: Doom tries respawns only every 32nd
local spawnPosition = nil  -- where it first stood, and which way it faced: Nightmare brings it back there
local spawnRotation = nil

-- Doom's P_Random.
local function P_Random() return math.random(0, 255) end

-- A player's PlayerHealth script and its healthVariable, by entity ID, so Alive
-- doesn't call GetScript (one of the slowest calls) every tic.
local playerHealths = {}

local function Alive(e)
    if e == nil or not e.isValid or not e.enabled then return false end
    local ai = e.monsterAI
    if ai ~= nil then return ai.state ~= MonsterAIState.Dead end
    local known = playerHealths[e.id]
    if known == nil or not known.script.isValid then
        local health = e:GetScript("PlayerHealth")
        if not health.isValid then return true end
        known = { script = health, variable = health.healthVariable or "Health" }
        playerHealths[e.id] = known
    end
    return Game.GetVariable(known.variable) > 0
end

local function RadiusOf(e)
    local c = e.collider
    if c == nil then return 0 end
    return c.scale.x * e.transform.scale.x
end

local function HeightOf(e)
    local c = e.collider
    if c == nil then return 0 end
    return math.max(c.scale.y * e.transform.scale.y, RadiusOf(e) * 2)
end

-- Doom's P_AproxDistance.
local function AproxDistance(dx, dz)
    dx, dz = math.abs(dx), math.abs(dz)
    return dx + dz - math.min(dx, dz) * 0.5
end

local function DistanceTo(e)
    local a, b = entity.transform.position, e.transform.position
    return AproxDistance(b.x - a.x, b.z - a.z)
end

-- Yaw in degrees for a direction on the map (rotation Y 0 faces +Z, 90 faces +X).
local function YawOf(dx, dz) return math.deg(math.atan(dx, dz)) end

local function Forward(yaw)
    local r = math.rad(yaw)
    return Vector3(math.sin(r), 0, math.cos(r))
end

local function SetAngle(yaw)
    angle = yaw % 360
    entity.transform.rotation = mathT.QuaternionFromEuler(0, angle, 0)
end

-- Doom's P_CheckSight: walls, floors and ceilings block it, monsters don't. From
-- three quarters up this monster to anywhere on the other.
local function CheckSight(e)
    if e == nil or not e.isValid then return false end
    local a, b = entity.transform.position, e.transform.position
    local eye = Vector3(a.x, a.y + HeightOf(entity) * 0.75, a.z)
    local h = HeightOf(e)
    if Game.LineOfSight(eye, Vector3(b.x, b.y + h * 0.5, b.z)) then return true end
    if Game.LineOfSight(eye, Vector3(b.x, b.y + h * 0.95, b.z)) then return true end
    return Game.LineOfSight(eye, Vector3(b.x, b.y + math.min(4, h), b.z))
end

local function PlaySound(sound, everywhere, at)
    if sound == nil or sound == "" then return end
    sound = soundPrefix .. sound
    if everywhere then Audio.Play2D(sound) else Audio.PlayAt(sound, at or entity.transform.position) end
end

local function PickSound(list)
    if list == nil or #list == 0 then return nil end
    return list[P_Random() % #list + 1]
end

local function Pathfinder() return entity.pathfinder end

-- Walks only in states that chase (Doom moves a monster only in A_Chase).
local function SetWalking(on)
    local pf = Pathfinder()
    if pf == nil or skullFly then return end
    if walking == on then return end
    walking = on
    pf:Pause(on and 0 or 1000000000)
end

local function SetTarget(e, wakeEngine)
    target = e
    if e == nil then return end
    if entity.pathfinder ~= nil then entity.pathfinder:SetTarget(e) end
    if wakeEngine ~= false and entity.monsterAI.target ~= e then entity.monsterAI:Wake(e) end
end

local Actions = {}

-- Doom's P_SetMobjState: runs the state's action on entering it, and goes straight
-- through states of 0 tics.
local function SetState(name)
    repeat
        if name == nil then
            -- Doom's S_NULL: nothing more to show (Lost Souls and Pain Elementals vanish).
            tics = -1
            vanished = true
            return
        end
        if name == "remove" then
            Global.DoomMonsters[entity.id] = nil
            entity:Destroy()
            tics = -1
            return
        end
        local st = def.states[name]
        if raising and string.sub(name, 1, 5) ~= "raise" then
            -- Up again. Doom clears its target: its first A_Chase looks all around.
            raising = false
            target = nil
        end
        stateName = name
        state = st
        stateSerial = stateSerial + 1
        tics = st.tics
        -- Nightmare halves the tics of the fast states (Demons'), as Doom's G_InitNew does.
        if nightmare and tics > 0 and def.fastStates ~= nil and def.fastStates[st.group] then tics = math.floor(tics / 2) end
        if entity.hasFlipbook and (not entity.hasSprite or entity.sprite.isActive) then entity.flipbook:SetFrame(st.frame) end
        SetWalking(st.action == "Chase" or st.action == "VileChase" or st.action == "Hoof"
                   or st.action == "Metal" or st.action == "BabyMetal")
        if st.action ~= nil then
            local serial = stateSerial
            Actions[st.action]()
            -- The action changed the state (A_Chase deciding to attack) or removed it.
            if stateSerial ~= serial or not entity.isValid then return end
        end
        name = st.next
    until tics ~= 0
end

local function InState(prefix)
    return stateName ~= nil and string.sub(stateName, 1, #prefix) == prefix
end

-- Doom's P_LookForPlayers. allAround: sees behind it too.
local function LookForPlayers(allAround)
    for _, player in ipairs(Game.FindEntitiesWithTag("Player")) do
        if Alive(player) and CheckSight(player) then
            local ok = true
            if not allAround then
                local p, me = player.transform.position, entity.transform.position
                local toYaw = YawOf(p.x - me.x, p.z - me.z)
                local off = math.abs((toYaw - angle + 180) % 360 - 180)
                if off > 90 and AproxDistance(p.x - me.x, p.z - me.z) > MELEERANGE then ok = false end
            end
            if ok then
                SetTarget(player)
                return true
            end
        end
    end
    return false
end

-- ── Doom's checks ──

local function CheckMeleeRange()
    if not Alive(target) then return false end
    if DistanceTo(target) >= MELEERANGE - 20 + RadiusOf(target) then return false end
    return CheckSight(target)
end

local function CheckMissileRange()
    if not CheckSight(target) then return false end
    if justHit then
        justHit = false
        return true
    end
    if reactiontime > 0 then return false end

    local dist = DistanceTo(target) - 64
    if def.melee == nil then dist = dist - 128 end
    if def.maxMissileRange ~= nil and dist > def.maxMissileRange then return false end
    if def.minMissileRange ~= nil and dist < def.minMissileRange then return false end
    if def.halveRange then dist = dist / 2 end
    dist = math.floor(dist)
    if dist > 200 then dist = 200 end
    if def.cap160 and dist > 160 then dist = 160 end
    return P_Random() >= dist
end

-- ── Doom's A_ functions ──

local Spotted -- below

function Actions.Look()
    -- The Monster AI component listens and looks (OnTargetSpotted below).
    threshold = 0

    -- Someone woke its Monster AI without it noticing (a script's Wake before this
    -- one started, say): that counts as seeing them.
    local ai = entity.monsterAI
    if ai.state == MonsterAIState.Chasing and ai.target ~= nil then Spotted(ai.target) end
end

-- Turns 45 degrees toward the way the Pathfinder walks, as A_Chase does.
local function TurnTowardWalk()
    local pf = Pathfinder()
    if pf == nil then return end
    local dir = pf.moveDirection
    if dir.x == 0 and dir.z == 0 then return end
    local moveYaw = math.floor(YawOf(dir.x, dir.z) / 45 + 0.5) * 45
    local snapped = math.floor(angle / 45 + 0.0001) * 45
    local delta = (snapped - moveYaw + 180) % 360 - 180
    if delta > 0 then snapped = snapped - 45 elseif delta < 0 then snapped = snapped + 45 end
    SetAngle(snapped)
end

function Actions.Chase()
    if reactiontime > 0 then reactiontime = reactiontime - 1 end

    if threshold > 0 then
        if not Alive(target) then threshold = 0 else threshold = threshold - 1 end
    end

    TurnTowardWalk()

    if not Alive(target) then
        if LookForPlayers(true) then return end
        target = nil
        if entity.monsterAI.state ~= MonsterAIState.Idle then entity.monsterAI:Sleep() end
        SetState("spawn1")
        return
    end

    if justAttacked then
        justAttacked = false
        -- Nightmare keeps walking the same way, so it can fire again sooner.
        if not nightmare and Pathfinder() ~= nil then Pathfinder():PickNewDirection() end
        return
    end

    if def.melee ~= nil and CheckMeleeRange() then
        PlaySound(def.attackSound)
        SetState(def.melee)
        return
    end

    if def.missile then
        -- Doom won't fire while movecount > 0: in the middle of a walk.
        local pf = Pathfinder()
        local midStride
        local dir = pf ~= nil and pf.moveDirection or Vector3(0, 0, 0)
        if pf ~= nil and dir.x == 0 and dir.z == 0 then
            -- Standing (pressed against its target, say), so the Pathfinder's step
            -- timer is still. Doom's P_Move fails every tic then, and P_NewChaseDir
            -- rolls a new movecount of 0 to 15 each time.
            midStride = standMoveCount ~= 0
            standMoveCount = P_Random() % 16
        else
            midStride = pf ~= nil and pf.holdTimeLeft > pf.chaseStep + 0.0001
        end
        -- Nightmare fires mid-walk too.
        if (nightmare or not midStride) and CheckMissileRange() then
            SetState("missile1")
            justAttacked = true
            return
        end
    end

    if def.active ~= nil and P_Random() < 3 then PlaySound(def.active) end
end

function Actions.FaceTarget()
    if target == nil or not target.isValid then return end
    local p, me = target.transform.position, entity.transform.position
    local yaw = YawOf(p.x - me.x, p.z - me.z)
    local other = Global.DoomMonsters[target.id]
    if other ~= nil and other.shadow then yaw = yaw + (P_Random() - P_Random()) * (360 / 2048) end
    SetAngle(yaw)
end

function Actions.Pain() PlaySound(def.pain) end

function Actions.Scream()
    if entity.sprite ~= nil and not entity.sprite.isActive then return end -- blown to pieces: Fx.lua made its noise
    PlaySound(PickSound(def.death), def.boss)
end

function Actions.Fall()
    -- Not solid any more: Corpse.lua already took care of it when it died.
end

-- Hitscan, Doom's P_LineAttack: from half its height + 8, aimed up or down at the
-- target, `spread` degrees either way at random.
local function Bullet(spreadShift, damage)
    if target == nil or not target.isValid then return end
    local me = entity.transform.position
    local from = Vector3(me.x, me.y + HeightOf(entity) * 0.5 + 8, me.z)
    local yaw = angle + (P_Random() - P_Random()) * (360 / 4096) * spreadShift
    local flat = Forward(yaw)
    local t = target.transform.position
    local aim = Vector3(t.x, t.y + HeightOf(target) * 0.5, t.z)
    local horizontal = AproxDistance(aim.x - from.x, aim.z - from.z)
    local slope = horizontal > 0 and (aim.y - from.y) / horizontal or 0
    local direction = mathT.Vector3Normalize(Vector3(flat.x, slope, flat.z))
    local hit = Game.Raycast(from, direction, MISSILERANGE, entity.id, true, RayType.Bullet)
    if hit == nil then return end
    if Global.Fx ~= nil then Global.Fx.BulletHit(from, direction, hit) end
    if hit.entity ~= nil and Global.ApplyDamage ~= nil then Global.ApplyDamage(hit.entity, damage, entity) end
end

function Actions.PosAttack()
    if target == nil then return end
    Actions.FaceTarget()
    PlaySound(def.shot)
    Bullet(1, (P_Random() % 5 + 1) * 3)
end

function Actions.SPosAttack()
    if target == nil then return end
    PlaySound(def.shot)
    Actions.FaceTarget()
    for _ = 1, 3 do Bullet(1, (P_Random() % 5 + 1) * 3) end
end

function Actions.CPosAttack()
    if target == nil then return end
    PlaySound(def.shot)
    Actions.FaceTarget()
    Bullet(1, (P_Random() % 5 + 1) * 3)
end

local function Refire(chance)
    Actions.FaceTarget()
    if P_Random() < chance then return end
    if not Alive(target) or not CheckSight(target) then SetState(def.seeState or "see1") end
end

function Actions.CPosRefire() Refire(40) end
function Actions.SpidRefire() Refire(10) end

local function Melee(damage)
    if Global.ApplyDamage ~= nil then Global.ApplyDamage(target, damage, entity) end
end

-- Doom's P_SpawnMissile: from 32 above its feet (plus `raise`), straight at the
-- target's feet height difference, `turn` degrees off the line to it.
local function SpawnMissile(turn, raise, extraTics)
    if projectilePrefab == nil or target == nil or not target.isValid then return end
    local me, t = entity.transform.position, target.transform.position
    local yaw = YawOf(t.x - me.x, t.z - me.z) + (turn or 0)
    local other = Global.DoomMonsters[target.id]
    if other ~= nil and other.shadow then yaw = yaw + (P_Random() - P_Random()) * (360 / 4096) end

    local shot = Game.CreateEntity(projectilePrefab)
    if shot == nil then return end
    local perTic = (nightmare and def.fastMissileSpeed) or def.missileSpeed or 10
    local speed = perTic * TICRATE
    local ticsAway = math.max(1, math.floor(AproxDistance(t.x - me.x, t.z - me.z) / perTic))
    local climb = (t.y - me.y) / ticsAway * TICRATE
    local flat = Forward(yaw)
    local velocity = Vector3(flat.x * speed, climb, flat.z * speed)

    -- Doom starts it half a tic along (P_CheckMissileSpawn), the Revenant's a tic more.
    local ahead = 0.5 + (extraTics or 0)
    local start = Vector3(me.x, me.y + 32 + (raise or 0), me.z) + velocity * (ahead / TICRATE)
    shot.transform.position = start - Vector3(0, shot.boxSize.y * 0.5, 0)
    Global.LaunchOrders = Global.LaunchOrders or {}
    Global.LaunchOrders[shot.id] = { owner = entity, direction = velocity, velocity = velocity, target = target }
    PlaySound(def.missileSound)
end

function Actions.TroopAttack()
    if target == nil then return end
    Actions.FaceTarget()
    if CheckMeleeRange() then
        PlaySound(def.claw)
        Melee((P_Random() % 8 + 1) * 3)
        return
    end
    SpawnMissile()
end

function Actions.SargAttack()
    if target == nil then return end
    Actions.FaceTarget()
    if CheckMeleeRange() then Melee((P_Random() % 10 + 1) * 4) end
end

function Actions.HeadAttack()
    if target == nil then return end
    Actions.FaceTarget()
    if CheckMeleeRange() then
        Melee((P_Random() % 6 + 1) * 10)
        return
    end
    SpawnMissile()
end

function Actions.BruisAttack()
    if target == nil then return end
    if CheckMeleeRange() then
        PlaySound(def.claw)
        Melee((P_Random() % 8 + 1) * 10)
        return
    end
    SpawnMissile()
end

function Actions.SkelWhoosh()
    if target == nil then return end
    Actions.FaceTarget()
    PlaySound(def.swing)
end

function Actions.SkelFist()
    if target == nil then return end
    Actions.FaceTarget()
    if CheckMeleeRange() then
        PlaySound(def.punch)
        Melee((P_Random() % 10 + 1) * 6)
    end
end

function Actions.SkelMissile()
    if target == nil then return end
    Actions.FaceTarget()
    SpawnMissile(0, 16, 1)
end

function Actions.FatRaise()
    Actions.FaceTarget()
    PlaySound(def.raiseArms)
end

-- Doom turns the opposite way to this engine's yaw, so its +spread is -spread here.
function Actions.FatAttack1()
    Actions.FaceTarget()
    SetAngle(angle - FATSPREAD)
    SpawnMissile()
    SpawnMissile(-FATSPREAD)
end

function Actions.FatAttack2()
    Actions.FaceTarget()
    SetAngle(angle + FATSPREAD)
    SpawnMissile()
    SpawnMissile(FATSPREAD * 2)
end

function Actions.FatAttack3()
    Actions.FaceTarget()
    SpawnMissile(FATSPREAD / 2)
    SpawnMissile(-FATSPREAD / 2)
end

function Actions.BspiAttack()
    if target == nil then return end
    Actions.FaceTarget()
    SpawnMissile()
end

function Actions.CyberAttack()
    if target == nil then return end
    Actions.FaceTarget()
    SpawnMissile()
end

function Actions.Hoof() PlaySound(def.hoof) Actions.Chase() end
function Actions.Metal() PlaySound(def.metal) Actions.Chase() end
function Actions.BabyMetal() PlaySound(def.walk) Actions.Chase() end

-- ── Lost Soul: the charge ──

local function StartSkullFly(at)
    if at == nil or not at.isValid then return end
    skullFly = true
    stoppedFlying = false
    PlaySound(def.attackSound)
    target = at
    Actions.FaceTarget()
    local me, t = entity.transform.position, at.transform.position
    local flat = Forward(angle)
    local ticsAway = math.max(1, math.floor(AproxDistance(t.x - me.x, t.z - me.z) / SKULLSPEED))
    local climb = (t.y + HeightOf(at) * 0.5 - me.y) / ticsAway
    skullVelocity = Vector3(flat.x * SKULLSPEED, climb, flat.z * SKULLSPEED)
    lastPosition = nil
    lastTime = GameTime.time
    skullFrames = 0
    if entity.pathfinder ~= nil then entity.pathfinder:Stop() end
    walking = nil
    if entity.rigidbody ~= nil then entity.rigidbody.velocity = skullVelocity * TICRATE end
end

local function EndSkullFly()
    skullFly = false
    skullVelocity = nil
    if entity.rigidbody ~= nil then entity.rigidbody:Stop() end
    if entity.pathfinder ~= nil and not dead then entity.pathfinder:Resume() end
    walking = nil
end

function Actions.SkullAttack()
    if target == nil then return end
    StartSkullFly(target)
end

-- Runs before the state clock each tic, like Doom's P_XYMovement / P_ZMovement.
local function SkullFlyTic()
    if not skullFly then return end
    local body = entity.rigidbody
    if body == nil then return end

    if stoppedFlying then
        -- It slammed into something last tic.
        EndSkullFly()
        SetState("spawn1")
        return
    end

    local me = entity.transform.position
    local centre = me + Vector3(0, HeightOf(entity) * 0.5, 0)
    local radius = RadiusOf(entity)
    local ahead = centre + Vector3(skullVelocity.x, 0, skullVelocity.z)

    -- Something solid in the way: it bites it (if it can be hurt) and stops.
    for _, other in ipairs(Game.OverlapSphere(ahead, radius)) do
        if other.id ~= entity.id and other.collider ~= nil and not other.collider.isTrigger then
            if Alive(other) and (other.monsterAI ~= nil or other:GetScript("PlayerHealth").isValid) and Global.ApplyDamage ~= nil then
                Global.ApplyDamage(other, (P_Random() % 8 + 1) * def.damage, entity)
            end
            EndSkullFly()
            SetState("spawn1")
            return
        end
    end

    -- A wall stopped it: Doom notices on the next tic. (Measured over the time that
    -- really went by: physics runs once a frame, not once a tic.)
    -- The first frame doesn't count: a Lost Soul made this frame isn't moved by
    -- physics until the next one.
    local elapsed = GameTime.time - lastTime
    if lastPosition ~= nil and elapsed > 0 then
        local moved = math.sqrt((me.x - lastPosition.x) ^ 2 + (me.z - lastPosition.z) ^ 2)
        skullFrames = skullFrames + 1
        if skullFrames > 1 and moved < SKULLSPEED * TICRATE * elapsed * 0.5 then
            stoppedFlying = true
            body:Stop()
            return
        end
    end
    if elapsed > 0 or lastPosition == nil then
        lastPosition = me
        lastTime = GameTime.time
    end

    -- Floors and ceilings bounce it.
    local sector = Game.GetSectorAt(me)
    if sector ~= nil then
        -- The floor it flies in (floor 1 is the lowest; a room over a room has more).
        local floorIndex = sector:GetFloorIndexAt(me)
        local floor = sector:GetFloorHeightAt(me, floorIndex)
        local ceiling = sector:GetCeilingHeightAt(me, floorIndex)
        if (me.y <= floor + 0.5 and skullVelocity.y < 0) or (me.y + HeightOf(entity) >= ceiling - 0.5 and skullVelocity.y > 0) then
            skullVelocity = Vector3(skullVelocity.x, -skullVelocity.y, skullVelocity.z)
        end
    end
    body.velocity = skullVelocity * TICRATE
end

-- ── Pain Elemental ──

local function CountLostSouls()
    local count = 0
    for id, m in pairs(Global.DoomMonsters) do
        if m.kind == "LostSoul" and m.entity.isValid and m.entity.monsterAI.state ~= MonsterAIState.Dead then count = count + 1 end
    end
    return count
end

local function PainShootSkull(yaw)
    if skullPrefab == nil then return end
    if CountLostSouls() > LOST_SOUL_LIMIT then return end

    local me = entity.transform.position
    local prestep = 4 + 3 * (RadiusOf(entity) + 16) / 2
    local flat = Forward(yaw)
    local spot = Vector3(me.x + flat.x * prestep, me.y + 8, me.z + flat.z * prestep)
    local fromCentre = me + Vector3(0, HeightOf(entity) * 0.5, 0)
    local spotCentre = spot + Vector3(0, 28, 0)

    -- Doom's P_TryMove from here to there: no wall in between and room to float.
    local blocked = Game.GetSectorAt(spot) == nil or not Game.LineOfSight(fromCentre, spotCentre)
    if not blocked then
        for _, other in ipairs(Game.OverlapSphere(spotCentre, 16)) do
            if other.id ~= entity.id and other.collider ~= nil and not other.collider.isTrigger then blocked = true end
        end
    end

    local skull = Game.CreateEntity(skullPrefab, spot)
    if skull == nil then return end
    Global.SkullOrders = Global.SkullOrders or {}
    Global.SkullOrders[skull.id] = { owner = entity, target = target, kill = blocked }
end

function Actions.PainAttack()
    if target == nil then return end
    Actions.FaceTarget()
    PainShootSkull(angle)
end

function Actions.PainDie()
    PainShootSkull(angle + 90)
    PainShootSkull(angle + 180)
    PainShootSkull(angle + 270)
end

-- ── Arch-vile ──

local function RemoveFire()
    if fire ~= nil and fire.isValid then fire:Destroy() end
    fire = nil
    fireVictim = nil
end

-- Doom's A_Fire: the fire sits 24 in front of its victim while the Arch-vile sees it.
local function FireTic()
    if fire == nil then return end
    fireTics = fireTics + 1
    if not fire.isValid or fireTics >= 60 then
        RemoveFire()
        return
    end
    if fireTics == 8 or fireTics == 36 or fireTics == 48 then
        PlaySound(def.fireCrackle, false, fire.transform.position)
    end
    if fireVictim == nil or not fireVictim.isValid or not CheckSight(fireVictim) then return end
    local p = fireVictim.transform.position
    local f = fireVictim.transform.forward
    local flat = mathT.Vector3Normalize(Vector3(f.x, 0, f.z))
    fire.transform.position = Vector3(p.x + flat.x * 24, p.y - fire.boxSize.y * 0.5, p.z + flat.z * 24)
end

function Actions.VileStart() PlaySound(def.attackSound) end

function Actions.VileTarget()
    if target == nil then return end
    Actions.FaceTarget()
    RemoveFire()
    if firePrefab == nil then return end
    fire = Game.CreateEntity(firePrefab, target.transform.position)
    if fire == nil then return end
    fireVictim = target
    PlaySound(def.fireStart, false, target.transform.position)
    fireTics = -1
    FireTic()
end

-- Doom's P_RadiusAttack: full damage at the spot, 1 less per unit away (the
-- distance on the map, past the victim's radius); Cyberdemons and Masterminds
-- don't care.
local function RadiusAttack(spot, damage)
    for _, victim in ipairs(Game.OverlapSphere(spot, damage + 128)) do
        if victim.isValid and Alive(victim) and (victim.monsterAI ~= nil or victim:GetScript("PlayerHealth").isValid) then
            local info = Global.DoomMonsters[victim.id]
            if not (info and info.blastProof) then
                local p = victim.transform.position
                local dist = math.max(math.abs(p.x - spot.x), math.abs(p.z - spot.z)) - RadiusOf(victim)
                if dist < 0 then dist = 0 end
                local middle = Vector3(p.x, p.y + HeightOf(victim) * 0.5, p.z)
                if dist < damage and Game.LineOfSight(middle, spot) and Global.ApplyDamage ~= nil then
                    Global.ApplyDamage(victim, math.floor(damage - dist), entity)
                end
            end
        end
    end
end

function Actions.VileAttack()
    if target == nil then return end
    Actions.FaceTarget()
    if not CheckSight(target) then return end
    PlaySound(def.blast)
    if Global.ApplyDamage ~= nil then Global.ApplyDamage(target, 20, entity) end

    -- Thrown up: 1000 / its mass, units per tic.
    local body = target.rigidbody
    if body ~= nil and not body.isStatic then
        local info = Global.DoomMonsters[target.id]
        local mass = info and info.mass or 100
        body.velocity = body.velocity + Vector3(0, 1000 / mass * TICRATE, 0)
    end

    if fire == nil or not fire.isValid then return end
    local p = target.transform.position
    local flat = Forward(angle)
    local spot = Vector3(p.x - flat.x * 24, p.y, p.z - flat.z * 24)
    fire.transform.position = spot - Vector3(0, fire.boxSize.y * 0.5, 0)
    RadiusAttack(spot, 70)
    if Global.Fx ~= nil then Global.Fx.Blast(spot + Vector3(0, 16, 0), 70) end
end

-- Doom's A_VileChase: a finished corpse next to where it is about to step gets up.
function Actions.VileChase()
    local pf = Pathfinder()
    local dir = pf ~= nil and pf.moveDirection or Vector3(0, 0, 0)
    if (dir.x ~= 0 or dir.z ~= 0) and Global.DoomCorpses ~= nil then
        local me = entity.transform.position
        local tryX = me.x + def.speed * dir.x
        local tryZ = me.z + def.speed * dir.z
        for id, corpse in pairs(Global.DoomCorpses) do
            local body = corpse.body
            if body == nil or not body.isValid then
                Global.DoomCorpses[id] = nil
            else
                local p = body.transform.position
                local maxDist = corpse.radius + RadiusOf(entity)
                if math.abs(p.x - tryX) <= maxDist and math.abs(p.z - tryZ) <= maxDist then
                    -- Room for it to stand up (Doom checks at its full height).
                    local room = true
                    for _, other in ipairs(Game.OverlapSphere(p + Vector3(0, corpse.height * 0.5, 0), corpse.radius)) do
                        if other.id ~= body.id and other.collider ~= nil and not other.collider.isTrigger then
                            local q = other.transform.position
                            local reach = corpse.radius + RadiusOf(other)
                            if math.abs(q.x - p.x) < reach and math.abs(q.z - p.z) < reach then room = false end
                        end
                    end
                    if room then
                        local keep = target
                        target = body
                        Actions.FaceTarget()
                        target = keep
                        SetState("heal1")
                        PlaySound(def.raiseSound, false, p)

                        Global.DoomCorpses[id] = nil
                        local info = Global.DoomMonsters[body.id]
                        Global.DoomMonsters[body.id] = nil
                        local rotation = body.transform.rotation
                        body:Destroy()
                        local risen = Game.CreateEntity(corpse.prefab, p, rotation)
                        if risen ~= nil then
                            Global.RaiseOrders = Global.RaiseOrders or {}
                            Global.RaiseOrders[risen.id] = { from = entity, spawnPosition = info and info.spawnPosition,
                                                             spawnRotation = info and info.spawnRotation }
                            -- It counted toward the total once already; its Count Me adds it again.
                            Game.SetVariable("TotalKills", Game.GetVariable("TotalKills") - 1)
                        end
                        return
                    end
                end
            end
        end
    end
    Actions.Chase()
end

-- ── Commander Keen ──

function Actions.KeenDie()
    local pod = entity:GetScript("CaptivePod")
    if pod.isValid then pod:KeenDie() end
end

-- ── Being hurt and dying ──

-- Doom's thrust in P_DamageMobj: every hit shoves it straight away from whoever did
-- it, damage x 100 / 8 / mass units a tic, so even a hit it doesn't flinch from
-- moves it. The Pathfinder keeps the shove on top of its walking and slows it down
-- with Doom's friction. No shove from the chainsaw (Global.NoDamagePush, set by
-- Weapon.lua), as in Doom, or from things with no attacker (crushers, floors).
-- `from` is where the hit came from (Doom's inflictor: an explosion's centre, the
-- spot a rocket struck); without it, the attacker.
-- The shove is also kept here (slideX/Z, fading with Doom's friction each tic), so
-- a killing blow hands it to the body: Corpse.lua slides it along (Doom's corpses
-- keep their momentum).
local MAXMOVE = 30 -- Doom's speed limit, units a tic
local FRICTION = 0.90625
local slideX, slideZ = 0, 0
local function Thrust(amount, source, from)
    if Global.NoDamagePush then return end
    if from == nil then
        if source == nil or not source.isValid or source.id == entity.id then return end
        from = source.transform.position
    end
    local body = entity.rigidbody
    if body == nil or body.isStatic or def.hangs then return end
    local me = entity.transform.position
    local dx, dz = me.x - from.x, me.z - from.z
    local length = math.sqrt(dx * dx + dz * dz)
    if length <= 0 then return end
    local perTic = amount * 100 / 8 / (def.mass or 100)
    -- Doom: a killing blow from well below sometimes topples it forwards instead.
    if amount < 40 and amount > entity.monsterAI.health and me.y - from.y > 64 and P_Random() % 2 == 1 then
        perTic = -perTic * 4
    end
    local pushX, pushZ = dx / length * perTic * TICRATE, dz / length * perTic * TICRATE
    local limit = MAXMOVE * TICRATE
    local v = body.velocity
    local vx, vz = v.x + pushX, v.z + pushZ
    local speed = math.sqrt(vx * vx + vz * vz)
    if speed > limit then vx, vz = vx / speed * limit, vz / speed * limit end
    body.velocity = Vector3(vx, v.y, vz)

    slideX, slideZ = slideX + pushX, slideZ + pushZ
    speed = math.sqrt(slideX * slideX + slideZ * slideZ)
    if speed > limit then slideX, slideZ = slideX / speed * limit, slideZ / speed * limit end
end

-- Doom's P_DamageMobj.
local function DoDamage(amount, source, from)
    if dead or amount <= 0 then return end

    if skullFly and entity.rigidbody ~= nil then
        skullVelocity = Vector3(0, 0, 0)
        entity.rigidbody:Stop()
        stoppedFlying = true
    end

    Thrust(amount, source, from)

    entity.monsterAI:Hurt(source, amount)
    if entity.monsterAI.state == MonsterAIState.Dead then return end -- OnDeath takes it from here

    if P_Random() < def.painChance and not skullFly and def.states.pain1 ~= nil then
        justHit = true
        SetState("pain1")
    end

    reactiontime = 0

    local sourceInfo = source ~= nil and Global.DoomMonsters[source.id]
    if (threshold == 0 or def.isVile) and source ~= nil and source.isValid and source.id ~= entity.id
       and not (sourceInfo and sourceInfo.isVile) and Alive(source) and not def.hangs then
        SetTarget(source)
        threshold = BASETHRESHOLD
        if InState("spawn") and def.states.see1 ~= nil then SetState(def.seeState or "see1") end
    end
end

-- ── Nightmare: coming back ──

-- Doom's P_NightmareRespawn: if nothing solid stands where it first stood, a flash
-- where the body lies and another there, the body goes and a new monster appears.
local function NightmareRespawn()
    local spot = spawnPosition
    if spot == nil or Game.GetSectorAt(spot) == nil then return end

    -- Doom's P_CheckPosition: the spot must be free (things block at any height).
    local radius = RadiusOf(entity)
    local height = HeightOf(entity)
    for _, other in ipairs(Game.OverlapSphere(spot + Vector3(0, height * 0.5, 0), math.max(radius, height * 0.5) + 64)) do
        if other.id ~= entity.id and other.collider ~= nil and not other.collider.isTrigger then
            local q = other.transform.position
            local reach = radius + RadiusOf(other)
            if math.abs(q.x - spot.x) < reach and math.abs(q.z - spot.z) < reach then return end
        end
    end

    local here = entity.transform.position
    for _, at in ipairs({ here, spot }) do
        if fogPrefab ~= nil then Game.CreateEntity(fogPrefab, at) end
        PlaySound(Snd("World/teleport"), false, at)
    end

    local risen = Game.CreateEntity(respawnPrefab, spot, spawnRotation)
    if risen ~= nil then
        Global.RespawnOrders = Global.RespawnOrders or {}
        Global.RespawnOrders[risen.id] = { spawnPosition = spot, spawnRotation = spawnRotation }
        if risen.monsterAI ~= nil and entity.monsterAI ~= nil then risen.monsterAI.ambush = entity.monsterAI.ambush end
        -- Doom doesn't count it toward the level's monsters again; its Count Me would.
        Game.SetVariable("TotalKills", Game.GetVariable("TotalKills") - 1)
    end

    if Global.DoomCorpses ~= nil then Global.DoomCorpses[entity.id] = nil end
    Global.DoomMonsters[entity.id] = nil
    entity:Destroy()
end

-- Called through Global.ApplyDamage (DamageRules.lua). `from` is optional: where
-- the hit came from, if not from the attacker.
public function Damage(amount, source, from)
    DoDamage(amount, source, from)
end

-- For other scripts and tests: the state it is in (e.g. "see3"), the tics left in
-- it, who it is after, and a number that goes up on every change of state.
public function GetState()
    return stateName, tics, target, stateSerial
end

function OnDeath(attacker)
    if dead then return end
    dead = true
    if skullFly then EndSkullFly() end
    walking = nil
    target = nil

    -- The body keeps the shove it had (the killing blow's included): Corpse.lua slides it.
    if slideX ~= 0 or slideZ ~= 0 then
        Global.CorpseSlides = Global.CorpseSlides or {}
        Global.CorpseSlides[entity.id] = { x = slideX, z = slideZ }
        slideX, slideZ = 0, 0
    end
    SetState("death1")
    -- Doom shortens the first death picture by up to 3 tics at random.
    if tics > 0 then tics = math.max(1, tics - (P_Random() % 4)) end

    -- Its drop (Doom's P_KillMobj), tossed the way source ports do: it starts Drop Height
    -- units up and Scripts/World/DroppedItem.lua makes it hop and fall.
    if dropPrefab ~= nil then
        local p = entity.transform.position
        local item = Game.CreateEntity(dropPrefab, Vector3(p.x, p.y + dropHeight, p.z))
        if item ~= nil then
            -- Free now, or Height Mode would pull it to the floor before the toss starts.
            local backToFloor = item.transform.heightMode == HeightMode.Floor
            item.transform.heightMode = HeightMode.Free
            local toss = item:AddComponent("Scripts/World/DroppedItem")
            toss.backToFloor = backToFloor
            toss.tossUp = dropTossUp
            toss.tossUpRandom = dropTossUpRandom
            toss.tossSideways = dropTossSideways
        end
    end
end

-- The Monster AI noticed someone (Doom's A_Look succeeding).
Spotted = function(spotted)
    if def == nil or dead or not InState("spawn") or def.states.see1 == nil then return end
    if not Alive(spotted) then
        entity.monsterAI:Sleep()
        return
    end
    SetTarget(spotted, false)
    PlaySound(PickSound(def.see), def.boss)
    SetState(def.seeState or "see1")
end

function OnTargetSpotted(spotted)
    Spotted(spotted)
end

function OnTargetLost()
    target = nil
end

-- ── Start and the clock ──

function Start()
    def = Global.DoomKinds[kind]
    if def == nil then
        Debug.Print("DoomMonster: unknown kind '" .. tostring(kind) .. "' on " .. entity.name)
        return
    end

    local r = entity.transform.rotation
    local euler = mathT.QuaternionToEuler(r)
    angle = euler.y
    if math.abs(euler.x) > 90 then angle = 180 - angle end -- QuaternionToEuler keeps Y in -90..90

    nightmare = Game.GetVariable(skillVariable) >= 5

    -- Where it first stood. A monster brought back (Arch-vile, Nightmare) keeps the first one's.
    local raise = Global.RaiseOrders and Global.RaiseOrders[entity.id]
    local respawned = Global.RespawnOrders and Global.RespawnOrders[entity.id]
    local carried = raise or respawned
    spawnPosition = (carried and carried.spawnPosition) or entity.transform.position
    spawnRotation = (carried and carried.spawnRotation) or entity.transform.rotation

    Global.DoomMonsters[entity.id] = { entity = entity, kind = kind, species = def.species or kind,
        shadow = def.shadow, isVile = def.isVile, mass = def.mass, blastProof = def.blastProof,
        spawnPosition = spawnPosition, spawnRotation = spawnRotation }

    -- Doom's P_SpawnMobj: no reaction time on Nightmare.
    reactiontime = nightmare and 0 or def.reactionTime
    if entity.hasFlipbook then entity.flipbook:Pause() end

    local pf = Pathfinder()
    if pf ~= nil then
        -- Doom moves `speed` units per A_Chase; this walks the same distance smoothly.
        local runTics = def.states.see1 and math.max(1, def.states.see1.tics) or 3
        pf.speed = def.speed * TICRATE / runTics
        pf.chaseStep = runTics / TICRATE
        pf.facing = PathfinderFacing.None
    end

    -- Back on Nightmare: Doom gives it 18 tics before it can attack.
    if respawned ~= nil then
        Global.RespawnOrders[entity.id] = nil
        reactiontime = 18
    end

    -- A body an Arch-vile brought back: it gets up, then looks all around.
    if raise ~= nil then
        Global.RaiseOrders[entity.id] = nil
        raising = true
        SetState("raise1")
        return
    end

    -- A Lost Soul a Pain Elemental spat out: it charges at once (or dies, with no room).
    local skull = Global.SkullOrders and Global.SkullOrders[entity.id]
    if skull ~= nil then
        Global.SkullOrders[entity.id] = nil
        SetState("spawn1")
        if skull.kill then
            DoDamage(10000, skull.owner)
        else
            target = skull.target
            StartSkullFly(skull.target)
        end
        return
    end

    -- A monster from a Boss Spitter's cube: it looks all around, as A_SpawnFly does.
    local wake = Global.WakeOrders and Global.WakeOrders[entity.id]
    if wake ~= nil then
        Global.WakeOrders[entity.id] = nil
        SetState("spawn1")
        if LookForPlayers(true) then SetState(def.seeState or "see1") end
        return
    end

    SetState("spawn1")
end

-- One Doom tic.
function FixedUpdate()
    if def == nil then return end

    if fire ~= nil then FireTic() end
    levelTic = levelTic + 1

    if dead and tics == -1 then
        -- Nightmare: Doom's P_MobjThinker tries every 32 tics, after 12 seconds, at 5 in 256.
        if nightmare and respawnPrefab ~= nil and not vanished then
            corpseTics = corpseTics + 1
            if corpseTics >= 12 * TICRATE and levelTic % 32 == 0 and P_Random() <= 4 then
                NightmareRespawn()
                return
            end
        end
        -- A finished corpse: an Arch-vile can raise it.
        if raisePrefab ~= nil and def.states.raise1 ~= nil then
            Global.DoomCorpses = Global.DoomCorpses or {}
            if Global.DoomCorpses[entity.id] == nil then
                Global.DoomCorpses[entity.id] = { body = entity, prefab = raisePrefab, radius = RadiusOf(entity), height = HeightOf(entity) }
            end
        end
        return
    end

    -- The shove fades as the Pathfinder's does: Doom's friction, once a tic.
    if slideX ~= 0 or slideZ ~= 0 then
        slideX, slideZ = slideX * FRICTION, slideZ * FRICTION
        if slideX * slideX + slideZ * slideZ < 1 then slideX, slideZ = 0, 0 end
    end

    SkullFlyTic()
    if not entity.isValid then return end

    if target ~= nil and not target.isValid then target = nil end

    -- Doom's P_MobjThinker: count the state's tics down, then go to the next one.
    if tics ~= -1 then
        tics = tics - 1
        if tics <= 0 then SetState(state.next) end
    end
end
