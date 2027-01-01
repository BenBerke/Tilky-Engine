-- Scripts/Enemies/Monsters/LostSoul.lua
--
-- Doom's Lost Soul: flies at you and bites whatever it hits.
-- Everything it doesn't say here it gets from the class it inherits.

local SKULLSPEED = 20 -- units a tic
local TICRATE = 35

class LostSoul inherits Monster
    number mass = 50
    number painChance = 256
    bool missile = true             -- its "missile" is itself
    bool halveRange = true
    number damage = 3               -- its bite does 1 to 8 times this
    string attackSound = Monster.Sound("Monsters/deadflare attack")
    table death = { Monster.Sound("Monsters/deadflare death") }
    string pain = Monster.Sound("Monsters/worm pain")
    string active = Monster.Sound("Monsters/worm active")

    bool flying = false             -- charging
    any velocity                    -- units per tic
    bool stopped = false            -- it slammed into something last tic
    any lastPosition
    number lastTime = 0
    number frames = 0               -- frames measured since the charge began

    function SkullAttack()
        if self.target ~= nil then self:Charge(self.target) end
    end

    function Charge(at)
        if at == nil or not at.isValid then return end
        local entity = self.entity
        self.flying = true
        self.stopped = false
        self:PlaySound(self.attackSound)
        self.target = at
        self:FaceTarget()
        local me, t = entity.transform.position, at.transform.position
        local flat = Doom.Forward(self.angle)
        local ticsAway = math.max(1, math.floor(Doom.Distance(t.x - me.x, t.z - me.z) / SKULLSPEED))
        local climb = (t.y + Doom.HeightOf(at) * 0.5 - me.y) / ticsAway
        self.velocity = Vector3(flat.x * SKULLSPEED, climb, flat.z * SKULLSPEED)
        self.lastPosition = nil
        self.lastTime = GameTime.time
        self.frames = 0
        if entity.pathfinder ~= nil then entity.pathfinder:Stop() end
        self.walking = nil
        if entity.rigidbody ~= nil then entity.rigidbody.velocity = self.velocity * TICRATE end
    end

    function StopCharge()
        local entity = self.entity
        self.flying = false
        self.velocity = nil
        if entity.rigidbody ~= nil then entity.rigidbody:Stop() end
        if entity.pathfinder ~= nil and not self.dead then entity.pathfinder:Resume() end
        self.walking = nil
    end

    override function MoveTic()
        if not self.flying then return end
        local entity = self.entity
        local body = entity.rigidbody
        if body == nil then return end

        if self.stopped then
            self:StopCharge()
            self:SetState("spawn1")
            return
        end

        local me = entity.transform.position
        local height = Doom.HeightOf(entity)
        local velocity = self.velocity
        local ahead = me + Vector3(velocity.x, height * 0.5, velocity.z)

        -- Something solid in the way: it bites it (if it can be hurt) and stops.
        for _, other in ipairs(Game.OverlapSphere(ahead, Doom.RadiusOf(entity))) do
            if other.id ~= entity.id and other.collider ~= nil and not other.collider.isTrigger then
                if Doom.Alive(other) and Doom.CanBeHurt(other) and Global.ApplyDamage ~= nil then
                    Global.ApplyDamage(other, self:HitFor((Doom.Random() % 8 + 1) * self.damage), entity)
                end
                self:StopCharge()
                self:SetState("spawn1")
                return
            end
        end

        -- A wall stopped it: Doom notices on the next tic. (Measured over the time that
        -- really went by: physics runs once a frame, not once a tic.)
        -- The first frame doesn't count: a Lost Soul made this frame isn't moved by
        -- physics until the next one.
        local last = self.lastPosition
        local elapsed = GameTime.time - self.lastTime
        if last ~= nil and elapsed > 0 then
            local moved = math.sqrt((me.x - last.x) ^ 2 + (me.z - last.z) ^ 2)
            self.frames = self.frames + 1
            if self.frames > 1 and moved < SKULLSPEED * TICRATE * elapsed * 0.5 then
                self.stopped = true
                body:Stop()
                return
            end
        end
        if elapsed > 0 or last == nil then
            self.lastPosition = me
            self.lastTime = GameTime.time
        end

        -- Floors and ceilings bounce it.
        local sector = Game.GetSectorAt(me)
        if sector ~= nil then
            -- The floor it flies in (floor 1 is the lowest; a room over a room has more).
            local floorIndex = sector:GetFloorIndexAt(me)
            local floor = sector:GetFloorHeightAt(me, floorIndex)
            local ceiling = sector:GetCeilingHeightAt(me, floorIndex)
            if (me.y <= floor + 0.5 and velocity.y < 0) or (me.y + height >= ceiling - 0.5 and velocity.y > 0) then
                velocity = Vector3(velocity.x, -velocity.y, velocity.z)
                self.velocity = velocity
            end
        end
        body.velocity = velocity * TICRATE
    end

    -- The charge moves it, not the Pathfinder.
    override function SetWalking(on)
        if not self.flying then super.SetWalking(on) end
    end

    -- A hit stops the charge, though it doesn't flinch in the middle of one.
    override function Damage(hit)
        if self.flying and not self.dead and hit.amount > 0 and self.entity.rigidbody ~= nil then
            self.velocity = Vector3(0, 0, 0)
            self.entity.rigidbody:Stop()
            self.stopped = true
        end
        super.Damage(hit)
    end

    override function CanFlinch() return not self.flying end

    override function Killed()
        if self.flying then self:StopCharge() end
    end

    -- One a Pain Elemental spat out charges at once (or dies, with no room).
    override function Appear(orders)
        if orders.why ~= "skull" then
            super.Appear(orders)
            return
        end
        self:SetState("spawn1")
        if orders.kill then
            self:Damage(new Hit(10000, orders.owner))
        else
            self:Charge(orders.target)
        end
    end
end

LostSoul.states = Monster.States({
    spawn = { { "A", 10, "Look" }, { "B", 10, "Look" }, next = "spawn1" },
    see = { { "A", 6, "Chase" }, { "B", 6, "Chase" }, next = "see1" },
    missile = { { "C", 10, "FaceTarget" }, { "D", 4, "SkullAttack" }, { "C", 4 }, { "D", 4 }, next = "missile3" },
    pain = { { "E", 3 }, { "E", 3, "Pain" }, next = "see1" },
    death = { { "F", 6 }, { "G", 6, "Scream" }, { "H", 6 }, { "I", 6, "Fall" }, { "J", 6 }, { "K", 6 }, next = "remove" },
})

Monster.kinds.LostSoul = function() return new LostSoul() end
