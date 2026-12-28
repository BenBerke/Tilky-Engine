-- Scripts/Enemies/Monsters/Revenant.lua
--
-- Doom's Revenant: punches up close, fires a missile that may follow you.
-- Everything it doesn't say here it gets from the class it inherits.

class Revenant inherits Monster
    number speed = 10
    number mass = 500
    number painChance = 100
    string melee = "melee1"
    bool missile = true
    number minMissileRange = 196
    bool halveRange = true
    string missileSound = Monster.Sound("Monsters/hangman shoot")
    string swing = Monster.Sound("Monsters/hangman swing")
    string punch = Monster.Sound("Monsters/hangman punch")
    table see = { Monster.Sound("Monsters/hangman sight") }
    table death = { Monster.Sound("Monsters/hangman death") }
    string pain = Monster.Sound("Monsters/zombie pain")
    string active = Monster.Sound("Monsters/hangman active")

    function SkelWhoosh()
        if self.target == nil then return end
        self:FaceTarget()
        self:PlaySound(self.swing)
    end

    function SkelFist()
        if self.target == nil then return end
        self:FaceTarget()
        if self:CheckMeleeRange() then
            self:PlaySound(self.punch)
            self:Melee((Doom.Random() % 10 + 1) * 6)
        end
    end

    -- From its shoulders.
    function SkelMissile()
        if self.target == nil then return end
        self:FaceTarget()
        self:SpawnMissile(0, 16, 1)
    end
end

Revenant.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 2, "Chase" }, { "A", 2, "Chase" }, { "B", 2, "Chase" }, { "B", 2, "Chase" },
            { "C", 2, "Chase" }, { "C", 2, "Chase" }, { "D", 2, "Chase" }, { "D", 2, "Chase" },
            { "E", 2, "Chase" }, { "E", 2, "Chase" }, { "F", 2, "Chase" }, { "F", 2, "Chase" }, next = "see1" },
    melee = { { "G", 0, "FaceTarget" }, { "G", 6, "SkelWhoosh" }, { "H", 6, "FaceTarget" },
              { "I", 6, "SkelFist" }, next = "see1" },
    missile = { { "J", 0, "FaceTarget" }, { "J", 10, "SkelMissile" }, { "K", 10, "FaceTarget" }, next = "see1" },
    pain = { { "L", 5 }, { "L", 5, "Pain" }, next = "see1" },
    death = { { "L", 7 }, { "M", 7 }, { "N", 7, "Scream" }, { "O", 7, "Fall" }, { "P", 7 }, { "Q", -1 } },
    raise = { { "Q", 5 }, { "P", 5 }, { "O", 5 }, { "N", 5 }, { "M", 5 }, { "L", 5 }, next = "see1" },
})

Monster.kinds.Revenant = function() return new Revenant() end
