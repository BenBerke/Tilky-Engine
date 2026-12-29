-- Scripts/Enemies/Monsters/Cacodemon.lua
--
-- Doom's Cacodemon: floats, bites up close, spits a ball from afar.
-- Everything it doesn't say here it gets from the class it inherits.

class Cacodemon inherits Monster
    number mass = 400
    number painChance = 128
    bool missile = true
    number fastMissileSpeed = 20
    string missileSound = Monster.Sound("World/fireball shoot")
    table see = { Monster.Sound("Monsters/trilobite sight") }
    table death = { Monster.Sound("Monsters/trilobite death") }
    string pain = Monster.Sound("Monsters/worm pain")
    string active = Monster.Sound("Monsters/worm active")

    function HeadAttack()
        if self.target == nil then return end
        self:FaceTarget()
        if self:CheckMeleeRange() then
            self:Melee((Doom.Random() % 6 + 1) * 10)
            return
        end
        self:SpawnMissile()
    end
end

Cacodemon.states = Monster.States({
    spawn = { { "A", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Chase" }, next = "see1" },
    missile = { { "B", 5, "FaceTarget" }, { "C", 5, "FaceTarget" }, { "D", 5, "HeadAttack" }, next = "see1" },
    pain = { { "E", 3 }, { "E", 3, "Pain" }, { "F", 6 }, next = "see1" },
    death = { { "G", 8 }, { "H", 8, "Scream" }, { "I", 8 }, { "J", 8 }, { "K", 8, "Fall" }, { "L", -1 } },
    raise = { { "L", 8 }, { "K", 8 }, { "J", 8 }, { "I", 8 }, { "H", 8 }, { "G", 8 }, next = "see1" },
})

Monster.kinds.Cacodemon = function() return new Cacodemon() end
