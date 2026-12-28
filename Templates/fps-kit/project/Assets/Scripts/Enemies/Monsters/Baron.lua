-- Scripts/Enemies/Monsters/Baron.lua
--
-- Doom's Baron of Hell and Hell Knight. They count as one species, so their fireballs
-- don't hurt each other.
-- Everything it doesn't say here it gets from the class it inherits.

class BaronOfHell inherits Monster
    string species = "Bruiser"
    number mass = 1000
    number painChance = 50
    string melee = "missile1"
    bool missile = true
    number missileSpeed = 15
    number fastMissileSpeed = 20
    string missileSound = Monster.Sound("World/fireball shoot")
    string claw = Monster.Sound("Monsters/claw")
    table see = { Monster.Sound("Monsters/pain lord sight") }
    table death = { Monster.Sound("Monsters/pain lord death") }
    string pain = Monster.Sound("Monsters/worm pain")
    string active = Monster.Sound("Monsters/worm active")

    -- Unlike the Imp's, it doesn't turn to its target first.
    function BruisAttack()
        if self.target == nil then return end
        if self:CheckMeleeRange() then
            self:PlaySound(self.claw)
            self:Melee((Doom.Random() % 8 + 1) * 10)
            return
        end
        self:SpawnMissile()
    end
end

-- The same with half the health (on its Monster AI) and its own voice.
class HellKnight inherits BaronOfHell
    table see = { Monster.Sound("Monsters/pain bringer sight") }
    table death = { Monster.Sound("Monsters/pain bringer death") }
end

BaronOfHell.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" }, next = "see1" },
    missile = { { "E", 8, "FaceTarget" }, { "F", 8, "FaceTarget" }, { "G", 8, "BruisAttack" }, next = "see1" },
    pain = { { "H", 2 }, { "H", 2, "Pain" }, next = "see1" },
    death = { { "I", 8 }, { "J", 8, "Scream" }, { "K", 8 }, { "L", 8, "Fall" }, { "M", 8 }, { "N", 8 },
              { "O", -1 } },
    raise = { { "O", 8 }, { "N", 8 }, { "M", 8 }, { "L", 8 }, { "K", 8 }, { "J", 8 }, { "I", 8 }, next = "see1" },
})

Monster.kinds.BaronOfHell = function() return new BaronOfHell() end
Monster.kinds.HellKnight = function() return new HellKnight() end
