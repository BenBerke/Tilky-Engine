-- Scripts/Enemies/Monsters/Cyberdemon.lua
--
-- Doom's Cyberdemon: three rockets at a time, and explosions don't hurt it.
-- Everything it doesn't say here it gets from the class it inherits.

class Cyberdemon inherits Monster
    number speed = 16
    number mass = 1000
    number painChance = 20
    bool missile = true
    bool halveRange = true
    bool cap160 = true
    bool boss = true
    bool blastProof = true
    number missileSpeed = 20
    string missileSound = Monster.Sound("Weapons/rocket launcher")
    string hoof = Monster.Sound("Monsters/tripod hoof")
    string metal = Monster.Sound("World/metal step")
    table see = { Monster.Sound("Monsters/tripod sight") }
    table death = { Monster.Sound("Monsters/tripod death") }
    string pain = Monster.Sound("Monsters/worm pain")
    string active = Monster.Sound("Monsters/worm active")

    function Hoof() self:PlaySound(self.hoof) self:Chase() end
    function Metal() self:PlaySound(self.metal) self:Chase() end
    function CyberAttack() self:FireMissile() end
end

Cyberdemon.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Hoof" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Metal" }, { "D", 3, "Chase" }, next = "see1" },
    missile = { { "E", 6, "FaceTarget" }, { "F", 12, "CyberAttack" }, { "E", 12, "FaceTarget" },
                { "F", 12, "CyberAttack" }, { "E", 12, "FaceTarget" }, { "F", 12, "CyberAttack" }, next = "see1" },
    pain = { { "G", 10, "Pain" }, next = "see1" },
    death = { { "H", 10 }, { "I", 10, "Scream" }, { "J", 10 }, { "K", 10 }, { "L", 10 }, { "M", 10, "Fall" },
              { "N", 10 }, { "O", 10 }, { "P", 30 }, { "P", -1 } },
})

Monster.kinds.Cyberdemon = function() return new Cyberdemon() end
