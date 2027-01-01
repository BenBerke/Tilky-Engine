-- Scripts/Enemies/Monsters/ArchVile.lua
--
-- Doom's Arch-vile: sets you on fire, throws you in the air, and raises the dead.
-- Everything it doesn't say here it gets from the class it inherits.

local TICRATE = 35

-- Doom's P_RadiusAttack: full damage at the spot, 1 less per unit away (the
-- distance on the map, past the victim's radius); Cyberdemons and Masterminds
-- don't care. With `set`, that's the damage at the spot, over the same distance, and
-- `struck`, who was already hit for it, isn't hurt twice.
local function RadiusAttack(spot, damage, attacker, set, struck)
    for _, victim in ipairs(Game.OverlapSphere(spot, damage + 128)) do
        if victim.isValid and Doom.Alive(victim) and Doom.CanBeHurt(victim) then
            local info = Global.DoomMonsters[victim.id]
            if not (info and info.blastProof) then
                local p = victim.transform.position
                local dist = math.max(math.abs(p.x - spot.x), math.abs(p.z - spot.z)) - Doom.RadiusOf(victim)
                if dist < 0 then dist = 0 end
                local middle = Vector3(p.x, p.y + Doom.HeightOf(victim) * 0.5, p.z)
                if dist < damage and Game.LineOfSight(middle, spot) and Global.ApplyDamage ~= nil then
                    if set <= 0 then
                        Global.ApplyDamage(victim, math.floor(damage - dist), attacker)
                    elseif victim.id ~= struck.id then
                        Global.ApplyDamage(victim, math.ceil(set * (damage - dist) / damage), attacker)
                    end
                end
            end
        end
    end
end

class ArchVile inherits Monster
    number speed = 15
    number mass = 500
    number painChance = 10
    bool missile = true
    number maxMissileRange = 896    -- 14 * 64
    bool isVile = true
    string attackSound = Monster.Sound("Monsters/necromancer attack")
    string fireStart = Monster.Sound("World/fire start")
    string fireCrackle = Monster.Sound("World/fire")
    string blast = Monster.Sound("World/barrel explode")
    string raiseSound = Monster.Sound("Player/gib")
    table see = { Monster.Sound("Monsters/necromancer sight") }
    table death = { Monster.Sound("Monsters/necromancer death") }
    string pain = Monster.Sound("Monsters/necromancer pain")
    string active = Monster.Sound("Monsters/necromancer active")

    Entity fire                     -- while it burns
    Entity fireVictim
    number fireTics = 0

    -- ── The fire ──

    function RemoveFire()
        if self.fire ~= nil and self.fire.isValid then self.fire:Destroy() end
        self.fire = nil
        self.fireVictim = nil
    end

    -- Doom's A_Fire: the fire sits 24 in front of its victim while the Arch-vile sees it.
    function FireTic()
        local fire, victim = self.fire, self.fireVictim
        if fire == nil then return end
        self.fireTics = self.fireTics + 1
        local tics = self.fireTics
        if not fire.isValid or tics >= 60 then
            self:RemoveFire()
            return
        end
        if tics == 8 or tics == 36 or tics == 48 then
            self:PlaySound(self.fireCrackle, false, fire.transform.position)
        end
        if victim == nil or not victim.isValid or not self:CheckSight(victim) then return end
        local p = victim.transform.position
        local f = victim.transform.forward
        local flat = mathT.Vector3Normalize(Vector3(f.x, 0, f.z))
        Aim.PutCentreAt(fire, Vector3(p.x + flat.x * 24, p.y, p.z + flat.z * 24))
    end

    override function Tic()
        self:FireTic()
        super.Tic()
    end

    function VileStart() self:PlaySound(self.attackSound) end

    function VileTarget()
        local target, prefab = self.target, self.script.firePrefab
        if target == nil then return end
        self:FaceTarget()
        self:RemoveFire()
        if prefab == nil then return end
        self.fire = Game.CreateEntity(prefab, target.transform.position)
        if self.fire == nil then return end
        self.fireVictim = target
        self:PlaySound(self.fireStart, false, target.transform.position)
        self.fireTics = -1
        self:FireTic()
    end

    function VileAttack()
        local target, entity = self.target, self.entity
        if target == nil then return end
        self:FaceTarget()
        if not self:CheckSight(target) then return end
        self:PlaySound(self.blast)
        if Global.ApplyDamage ~= nil then Global.ApplyDamage(target, self:HitFor(20), entity) end

        -- Thrown up: 1000 / its mass, units per tic.
        local body = target.rigidbody
        if body ~= nil and not body.isStatic then
            local info = Global.DoomMonsters[target.id]
            local mass = info and info.mass or 100
            body.velocity = body.velocity + Vector3(0, 1000 / mass * TICRATE, 0)
        end

        if self.fire == nil or not self.fire.isValid then return end
        local p = target.transform.position
        local flat = Doom.Forward(self.angle)
        local spot = Vector3(p.x - flat.x * 24, p.y, p.z - flat.z * 24)
        Aim.PutCentreAt(self.fire, spot)
        RadiusAttack(spot, 70, entity, self.script.damage, target)
        if Global.Fx ~= nil then Global.Fx.Blast(spot + Vector3(0, 16, 0), 70) end
    end

    -- ── Raising the dead ──

    -- Doom's A_VileChase: a finished corpse next to where it is about to step gets up.
    function VileChase()
        local entity = self.entity
        local pf = entity.pathfinder
        local dir = pf ~= nil and pf.moveDirection or Vector3(0, 0, 0)
        if (dir.x ~= 0 or dir.z ~= 0) and Global.DoomCorpses ~= nil then
            local me = entity.transform.position
            local tryX = me.x + self.speed * dir.x
            local tryZ = me.z + self.speed * dir.z
            local myRadius = Doom.RadiusOf(entity)
            for id, corpse in pairs(Global.DoomCorpses) do
                local body = corpse.entity
                if not body.isValid then
                    Global.DoomCorpses[id] = nil
                else
                    local p = body.transform.position
                    local radius = Doom.RadiusOf(body)
                    -- Room for it to stand up is checked at its full height, as in Doom.
                    if math.abs(p.x - tryX) <= radius + myRadius and math.abs(p.z - tryZ) <= radius + myRadius
                       and not Doom.IsBlocked(p, radius, Doom.HeightOf(body), radius, body) then
                        self:Raise(corpse)
                        return
                    end
                end
            end
        end
        self:Chase()
    end

    -- `corpse` is the dead monster's own object.
    function Raise(corpse)
        local body = corpse.entity
        local position, rotation = body.transform.position, body.transform.rotation
        local keep = self.target
        self.target = body
        self:FaceTarget()
        self.target = keep
        self:SetState("heal1")
        self:PlaySound(self.raiseSound, false, position)
        corpse:ComeBack(corpse.script.raisePrefab, position, rotation, "raise")
    end
end

ArchVile.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 2, "VileChase" }, { "A", 2, "VileChase" }, { "B", 2, "VileChase" },
            { "B", 2, "VileChase" }, { "C", 2, "VileChase" }, { "C", 2, "VileChase" },
            { "D", 2, "VileChase" }, { "D", 2, "VileChase" }, { "E", 2, "VileChase" },
            { "E", 2, "VileChase" }, { "F", 2, "VileChase" }, { "F", 2, "VileChase" }, next = "see1" },
    missile = { { "G", 0, "VileStart" }, { "G", 10, "FaceTarget" }, { "H", 8, "VileTarget" },
                { "I", 8, "FaceTarget" }, { "J", 8, "FaceTarget" }, { "K", 8, "FaceTarget" },
                { "L", 8, "FaceTarget" }, { "M", 8, "FaceTarget" }, { "N", 8, "FaceTarget" },
                { "O", 8, "VileAttack" }, { "P", 20 }, next = "see1" },
    heal = { { "1", 10 }, { "2", 10 }, { "3", 10 }, next = "see1" },
    pain = { { "Q", 5 }, { "Q", 5, "Pain" }, next = "see1" },
    death = { { "Q", 7 }, { "R", 7, "Scream" }, { "S", 7, "Fall" }, { "T", 7 }, { "U", 7 }, { "V", 7 },
              { "W", 7 }, { "X", 7 }, { "Y", 7 }, { "Z", -1 } },
})

Monster.kinds.ArchVile = function() return new ArchVile() end
