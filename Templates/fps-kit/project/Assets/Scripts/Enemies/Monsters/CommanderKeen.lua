-- Scripts/Enemies/Monsters/CommanderKeen.lua
--
-- Doom's Commander Keen: hangs there. Its death opens the way once every one is dead.
-- Everything it doesn't say here it gets from the class it inherits.

class CommanderKeen inherits Monster
    number speed = 0
    number mass = 10000000
    number painChance = 256
    bool hangs = true
    table death = { Monster.Sound("Monsters/captive pod death") }
    string pain = Monster.Sound("Monsters/captive pod pain")

    function KeenDie()
        local pod = self.entity:GetScript("CaptivePod")
        if pod.isValid then pod:KeenDie() end
    end
end

CommanderKeen.states = Monster.States({
    spawn = { { "A", -1 } },
    pain = { { "M", 4 }, { "M", 8, "Pain" }, next = "spawn1" },
    death = { { "A", 6 }, { "B", 6 }, { "C", 6, "Scream" }, { "D", 6 }, { "E", 6 }, { "F", 6 }, { "G", 6 },
              { "H", 6 }, { "I", 6 }, { "J", 6 }, { "K", 6, "KeenDie" }, { "L", -1 } },
})

Monster.kinds.CommanderKeen = function() return new CommanderKeen() end
