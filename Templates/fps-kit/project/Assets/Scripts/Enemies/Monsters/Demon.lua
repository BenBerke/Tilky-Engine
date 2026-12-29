-- Scripts/Enemies/Monsters/Demon.lua
--
-- Doom's Demon, which runs up and bites, and the Spectre, a Demon that's hard to see.
-- Everything it doesn't say here it gets from the class it inherits.

class Demon inherits Monster
    number speed = 10
    number mass = 400
    number painChance = 180
    string melee = "melee1"
    string attackSound = Monster.Sound("Monsters/worm attack")
    table see = { Monster.Sound("Monsters/worm sight") }
    table death = { Monster.Sound("Monsters/worm death") }
    string pain = Monster.Sound("Monsters/worm pain")
    string active = Monster.Sound("Monsters/worm active")

    function SargAttack()
        if self.target == nil then return end
        self:FaceTarget()
        if self:CheckMeleeRange() then self:Melee((Doom.Random() % 10 + 1) * 4) end
    end
end

class Spectre inherits Demon
    bool shadow = true
end

Demon.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 2, "Chase" }, { "A", 2, "Chase" }, { "B", 2, "Chase" }, { "B", 2, "Chase" },
            { "C", 2, "Chase" }, { "C", 2, "Chase" }, { "D", 2, "Chase" }, { "D", 2, "Chase" }, next = "see1" },
    melee = { { "E", 8, "FaceTarget" }, { "F", 8, "FaceTarget" }, { "G", 8, "SargAttack" }, next = "see1" },
    pain = { { "H", 2 }, { "H", 2, "Pain" }, next = "see1" },
    death = { { "I", 8 }, { "J", 8, "Scream" }, { "K", 4 }, { "L", 4, "Fall" }, { "M", 4 }, { "N", -1 } },
    raise = { { "N", 5 }, { "M", 5 }, { "L", 5 }, { "K", 5 }, { "J", 5 }, { "I", 5 }, next = "see1" },
})

-- Twice as fast on Nightmare: Doom's S_SARG_RUN1 to S_SARG_PAIN2.
Demon.fastStates = { see = true, melee = true, pain = true }

Monster.kinds.Demon = function() return new Demon() end
Monster.kinds.Spectre = function() return new Spectre() end
