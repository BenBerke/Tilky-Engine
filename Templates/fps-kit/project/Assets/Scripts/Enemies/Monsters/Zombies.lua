-- Scripts/Enemies/Monsters/Zombies.lua
--
-- The four with guns: Doom's Zombieman, Shotgun Guy, Chaingunner and Wolfenstein SS.
-- Everything it doesn't say here it gets from the class it inherits.

class Zombieman inherits Monster
    number painChance = 200
    bool missile = true
    table see = { Monster.Sound("Monsters/zombie sight 1"), Monster.Sound("Monsters/zombie sight 2"), Monster.Sound("Monsters/zombie sight 3") }
    table death = { Monster.Sound("Monsters/zombie death 1"), Monster.Sound("Monsters/zombie death 2"), Monster.Sound("Monsters/zombie death 3") }
    string pain = Monster.Sound("Monsters/zombie pain")
    string active = Monster.Sound("Monsters/zombie active")
    string shot = Monster.Sound("Weapons/pistol")

    function PosAttack()
        if self.target == nil then return end
        self:FaceTarget()
        self:PlaySound(self.shot)
        self:Bullet()
    end
end

class ShotgunGuy inherits Zombieman
    number painChance = 170
    string shot = Monster.Sound("Weapons/shotgun")

    -- Three pellets.
    function SPosAttack()
        if self.target == nil then return end
        self:PlaySound(self.shot)
        self:FaceTarget()
        for _ = 1, 3 do self:Bullet() end
    end
end

class Chaingunner inherits Zombieman
    number painChance = 170
    string shot = Monster.Sound("Weapons/shotgun")

    function CPosAttack()
        if self.target == nil then return end
        self:PlaySound(self.shot)
        self:FaceTarget()
        self:Bullet()
    end

    function CPosRefire() self:Refire(40) end
end

-- Fires like the Chaingunner.
class WolfensteinSS inherits Chaingunner
    table see = { Monster.Sound("Monsters/sailor sight") }
    table death = { Monster.Sound("Monsters/sailor death") }
end

Zombieman.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 4, "Chase" }, { "A", 4, "Chase" }, { "B", 4, "Chase" }, { "B", 4, "Chase" },
            { "C", 4, "Chase" }, { "C", 4, "Chase" }, { "D", 4, "Chase" }, { "D", 4, "Chase" }, next = "see1" },
    missile = { { "E", 10, "FaceTarget" }, { "F", 8, "PosAttack" }, { "E", 8 }, next = "see1" },
    pain = { { "G", 3 }, { "G", 3, "Pain" }, next = "see1" },
    death = { { "H", 5 }, { "I", 5, "Scream" }, { "J", 5, "Fall" }, { "K", 5 }, { "L", -1 } },
    raise = { { "K", 5 }, { "J", 5 }, { "I", 5 }, { "H", 5 }, next = "see1" },
})

ShotgunGuy.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" }, next = "see1" },
    missile = { { "E", 10, "FaceTarget" }, { "F", 10, "SPosAttack" }, { "E", 10 }, next = "see1" },
    pain = { { "G", 3 }, { "G", 3, "Pain" }, next = "see1" },
    death = { { "H", 5 }, { "I", 5, "Scream" }, { "J", 5, "Fall" }, { "K", 5 }, { "L", -1 } },
    raise = { { "L", 5 }, { "K", 5 }, { "J", 5 }, { "I", 5 }, { "H", 5 }, next = "see1" },
})

Chaingunner.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" }, next = "see1" },
    missile = { { "E", 10, "FaceTarget" }, { "F", 4, "CPosAttack" }, { "E", 4, "CPosAttack" },
                { "F", 1, "CPosRefire" }, next = "missile2" },
    pain = { { "G", 3 }, { "G", 3, "Pain" }, next = "see1" },
    death = { { "H", 5 }, { "I", 5, "Scream" }, { "J", 5, "Fall" }, { "K", 5 }, { "L", 5 }, { "M", 5 },
              { "N", -1 } },
    raise = { { "N", 5 }, { "M", 5 }, { "L", 5 }, { "K", 5 }, { "J", 5 }, { "I", 5 }, { "H", 5 }, next = "see1" },
})

WolfensteinSS.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Chase" }, { "C", 3, "Chase" }, { "D", 3, "Chase" }, { "D", 3, "Chase" }, next = "see1" },
    missile = { { "E", 10, "FaceTarget" }, { "F", 10, "FaceTarget" }, { "G", 4, "CPosAttack" },
                { "F", 6, "FaceTarget" }, { "G", 4, "CPosAttack" }, { "F", 1, "CPosRefire" }, next = "missile2" },
    pain = { { "H", 3 }, { "H", 3, "Pain" }, next = "see1" },
    death = { { "I", 5 }, { "J", 5, "Scream" }, { "K", 5, "Fall" }, { "L", 5 }, { "M", -1 } },
    raise = { { "M", 5 }, { "L", 5 }, { "K", 5 }, { "J", 5 }, { "I", 5 }, next = "see1" },
})

Monster.kinds.Zombieman = function() return new Zombieman() end
Monster.kinds.ShotgunGuy = function() return new ShotgunGuy() end
Monster.kinds.Chaingunner = function() return new Chaingunner() end
Monster.kinds.WolfensteinSS = function() return new WolfensteinSS() end
