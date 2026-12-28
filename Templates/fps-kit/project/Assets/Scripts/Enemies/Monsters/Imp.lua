-- Scripts/Enemies/Monsters/Imp.lua
--
-- Doom's Imp: claws up close, throws a fireball from afar.
-- Everything it doesn't say here it gets from the class it inherits.

class Imp inherits Monster
    number painChance = 200
    string melee = "missile1"       -- the same swing, up close or not: TroopAttack picks
    bool missile = true
    number fastMissileSpeed = 20
    string missileSound = Monster.Sound("World/fireball shoot")
    string claw = Monster.Sound("Monsters/claw")
    table see = { Monster.Sound("Monsters/serpentipede sight 1"), Monster.Sound("Monsters/serpentipede sight 2") }
    table death = { Monster.Sound("Monsters/serpentipede death 1"), Monster.Sound("Monsters/serpentipede death 2") }
    string pain = Monster.Sound("Monsters/zombie pain")
    string active = Monster.Sound("Monsters/serpentipede active")

    function TroopAttack()
        if self.target == nil then return end
        self:FaceTarget()
        if self:CheckMeleeRange() then
            self:PlaySound(self.claw)
            self:Melee((Doom.Random() % 8 + 1) * 3)
            return
        end
        self:SpawnMissile()
    end
end

Imp.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" }, next = "see1" },
    missile = { { "E", 8, "FaceTarget" }, { "F", 8, "FaceTarget" }, { "G", 6, "TroopAttack" }, next = "see1" },
    pain = { { "H", 2 }, { "H", 2, "Pain" }, next = "see1" },
    death = { { "I", 8 }, { "J", 8, "Scream" }, { "K", 6 }, { "L", 6, "Fall" }, { "M", -1 } },
    raise = { { "M", 8 }, { "L", 8 }, { "K", 6 }, { "J", 6 }, { "I", 6 }, next = "see1" },
})

Monster.kinds.Imp = function() return new Imp() end
