-- Scripts/Enemies/Monsters/PainElemental.lua
--
-- Doom's Pain Elemental: spits Lost Souls, and three more when it dies.
-- Everything it doesn't say here it gets from the class it inherits.

local LOST_SOUL_LIMIT = 20

local function CountLostSouls()
    local count = 0
    for _, m in pairs(Global.DoomMonsters) do
        if m.kind == "LostSoul" and m.entity.isValid and m.entity.monsterAI.state ~= MonsterAIState.Dead then count = count + 1 end
    end
    return count
end

class PainElemental inherits Monster
    number mass = 400
    number painChance = 128
    bool missile = true
    table see = { Monster.Sound("Monsters/matribite sight") }
    table death = { Monster.Sound("Monsters/matribite death") }
    string pain = Monster.Sound("Monsters/matribite pain")
    string active = Monster.Sound("Monsters/worm active")

    function ShootSkull(yaw)
        local prefab, entity = self.script.skullPrefab, self.entity
        if prefab == nil then return end
        if CountLostSouls() > LOST_SOUL_LIMIT then return end

        local me = entity.transform.position
        local prestep = 4 + 3 * (Doom.RadiusOf(entity) + 16) / 2
        local flat = Doom.Forward(yaw)
        local spot = Vector3(me.x + flat.x * prestep, me.y + 8, me.z + flat.z * prestep)
        local fromCentre = me + Vector3(0, Doom.HeightOf(entity) * 0.5, 0)
        local spotCentre = spot + Vector3(0, 28, 0)

        -- Doom's P_TryMove from here to there: no wall in between and room to float.
        local blocked = Game.GetSectorAt(spot) == nil or not Game.LineOfSight(fromCentre, spotCentre)
        if not blocked then
            for _, other in ipairs(Game.OverlapSphere(spotCentre, 16)) do
                if other.id ~= entity.id and other.collider ~= nil and not other.collider.isTrigger then blocked = true end
            end
        end

        local skull = Game.CreateEntity(prefab, spot)
        if skull == nil then return end
        Spawn.Give(skull, { why = "skull", owner = entity, target = self.target, kill = blocked })
    end

    function PainAttack()
        if self.target == nil then return end
        self:FaceTarget()
        self:ShootSkull(self.angle)
    end

    function PainDie()
        self:ShootSkull(self.angle + 90)
        self:ShootSkull(self.angle + 180)
        self:ShootSkull(self.angle + 270)
    end
end

PainElemental.states = Monster.States({
    spawn = { { "A", 10, "Look" }, next = "spawn1" },
    see = { { "A", 3, "Chase" }, { "A", 3, "Chase" }, { "B", 3, "Chase" }, { "B", 3, "Chase" },
            { "C", 3, "Chase" }, { "C", 3, "Chase" }, next = "see1" },
    missile = { { "D", 5, "FaceTarget" }, { "E", 5, "FaceTarget" }, { "F", 5, "FaceTarget" },
                { "F", 0, "PainAttack" }, next = "see1" },
    pain = { { "G", 6 }, { "G", 6, "Pain" }, next = "see1" },
    death = { { "H", 8 }, { "I", 8, "Scream" }, { "J", 8 }, { "K", 8 }, { "L", 8, "PainDie" }, { "M", 8 }, next = "remove" },
    raise = { { "M", 8 }, { "L", 8 }, { "K", 8 }, { "J", 8 }, { "I", 8 }, { "H", 8 }, next = "see1" },
})

Monster.kinds.PainElemental = function() return new PainElemental() end
