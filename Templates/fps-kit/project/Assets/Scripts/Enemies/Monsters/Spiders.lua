-- Scripts/Enemies/Monsters/Spiders.lua
--
-- Doom's Arachnotron and Spider Mastermind: once they start firing, they don't let go.
-- Everything it doesn't say here it gets from the class it inherits.

class Arachnotron inherits Monster
    number speed = 12
    number mass = 600
    number painChance = 128
    string seeState = "sight1"      -- it stands still for a moment first
    bool missile = true
    number missileSpeed = 25
    string missileSound = Monster.Sound("Weapons/plasma")
    string walk = Monster.Sound("Monsters/spider walk")
    table see = { Monster.Sound("Monsters/spider sight") }
    table death = { Monster.Sound("Monsters/spider death") }
    string pain = Monster.Sound("Monsters/worm pain")
    string active = Monster.Sound("Monsters/spider active")

    function BabyMetal() self:PlaySound(self.walk) self:Chase() end
    function BspiAttack() self:FireMissile() end
    function SpidRefire() self:Refire(10) end
end

-- Fires the Shotgun Guy's three pellets, fast.
class SpiderMastermind inherits ShotgunGuy
    number speed = 12
    number mass = 1000
    number painChance = 40
    bool halveRange = true
    bool boss = true
    bool blastProof = true
    string metal = Monster.Sound("World/metal step")
    table see = { Monster.Sound("Monsters/large spider sight") }
    table death = { Monster.Sound("Monsters/large spider death") }
    string pain = Monster.Sound("Monsters/worm pain")
    string active = Monster.Sound("Monsters/worm active")

    function Metal() self:PlaySound(self.metal) self:Chase() end
    function SpidRefire() self:Refire(10) end
end

Arachnotron.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    sight = { { "A", 20 }, next = "see1" },
    see = { { "A", 3, "BabyMetal" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "BabyMetal" }, { "D", 3, "Chase" },
            { "E", 3, "Chase" }, { "E", 3, "Chase" }, { "F", 3, "Chase" }, { "F", 3, "Chase" }, next = "see1" },
    missile = { { "A", 20, "FaceTarget" }, { "G", 4, "BspiAttack" }, { "H", 4 }, { "H", 4, "SpidRefire" }, next = "missile2" },
    pain = { { "I", 3 }, { "I", 3, "Pain" }, next = "see1" },
    death = { { "J", 20, "Scream" }, { "K", 7, "Fall" }, { "L", 7 }, { "M", 7 }, { "N", 7 }, { "O", 7 },
              { "P", -1 } },
    raise = { { "P", 5 }, { "O", 5 }, { "N", 5 }, { "M", 5 }, { "L", 5 }, { "K", 5 }, { "J", 5 }, next = "see1" },
})

SpiderMastermind.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Metal" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Metal" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" },
            { "E", 3, "Metal" }, { "E", 3, "Chase" }, { "F", 3, "Chase" }, { "F", 3, "Chase" }, next = "see1" },
    missile = { { "A", 20, "FaceTarget" }, { "G", 4, "SPosAttack" }, { "H", 4, "SPosAttack" },
                { "H", 1, "SpidRefire" }, next = "missile2" },
    pain = { { "I", 3 }, { "I", 3, "Pain" }, next = "see1" },
    death = { { "J", 20, "Scream" }, { "K", 10, "Fall" }, { "L", 10 }, { "M", 10 }, { "N", 10 }, { "O", 10 },
              { "P", 10 }, { "Q", 10 }, { "R", 10 }, { "S", 30 }, { "S", -1 } },
})

Monster.kinds.Arachnotron = function() return new Arachnotron() end
Monster.kinds.SpiderMastermind = function() return new SpiderMastermind() end
