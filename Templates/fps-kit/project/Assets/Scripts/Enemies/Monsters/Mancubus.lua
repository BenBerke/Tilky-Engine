-- Scripts/Enemies/Monsters/Mancubus.lua
--
-- Doom's Mancubus: three pairs of fireballs, spread so that dodging one walks into another.
-- Everything it doesn't say here it gets from the class it inherits.

local FATSPREAD = 90 / 8 -- degrees

class Mancubus inherits Monster
    number mass = 1000
    number painChance = 80
    bool missile = true
    number missileSpeed = 20
    string missileSound = Monster.Sound("World/fireball shoot")
    string raiseArms = Monster.Sound("Monsters/slug shoot")
    table see = { Monster.Sound("Monsters/slug sight") }
    table death = { Monster.Sound("Monsters/slug death") }
    string pain = Monster.Sound("Monsters/slug pain")
    string active = Monster.Sound("Monsters/zombie active")

    function FatRaise()
        self:FaceTarget()
        self:PlaySound(self.raiseArms)
    end

    -- Doom turns the opposite way to this engine's yaw, so its +spread is -spread here.
    function FatAttack1()
        self:FaceTarget()
        self:SetAngle(self.angle - FATSPREAD)
        self:SpawnMissile()
        self:SpawnMissile(-FATSPREAD)
    end

    function FatAttack2()
        self:FaceTarget()
        self:SetAngle(self.angle + FATSPREAD)
        self:SpawnMissile()
        self:SpawnMissile(FATSPREAD * 2)
    end

    function FatAttack3()
        self:FaceTarget()
        self:SpawnMissile(FATSPREAD / 2)
        self:SpawnMissile(-FATSPREAD / 2)
    end
end

Mancubus.states = Monster.States({
    spawn = { { "A", 15, "Look" }, { "B", 15, "Look" }, next = "spawn1" },
    see = { { "A", 4, "Chase" }, { "A", 4, "Chase" }, { "B", 4, "Chase" }, { "B", 4, "Chase" },
            { "C", 4, "Chase" }, { "C", 4, "Chase" }, { "D", 4, "Chase" }, { "D", 4, "Chase" },
            { "E", 4, "Chase" }, { "E", 4, "Chase" }, { "F", 4, "Chase" }, { "F", 4, "Chase" }, next = "see1" },
    missile = { { "G", 20, "FatRaise" }, { "H", 10, "FatAttack1" }, { "I", 5, "FaceTarget" },
                { "G", 5, "FaceTarget" }, { "H", 10, "FatAttack2" }, { "I", 5, "FaceTarget" },
                { "G", 5, "FaceTarget" }, { "H", 10, "FatAttack3" }, { "I", 5, "FaceTarget" },
                { "G", 5, "FaceTarget" }, next = "see1" },
    pain = { { "J", 3 }, { "J", 3, "Pain" }, next = "see1" },
    death = { { "K", 6 }, { "L", 6, "Scream" }, { "M", 6, "Fall" }, { "N", 6 }, { "O", 6 }, { "P", 6 },
              { "Q", 6 }, { "R", 6 }, { "S", 6 }, { "T", -1 } },
    raise = { { "R", 5 }, { "Q", 5 }, { "P", 5 }, { "O", 5 }, { "N", 5 }, { "M", 5 }, { "L", 5 }, { "K", 5 }, next = "see1" },
})

Monster.kinds.Mancubus = function() return new Mancubus() end
