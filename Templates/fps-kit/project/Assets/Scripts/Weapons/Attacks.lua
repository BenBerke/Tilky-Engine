-- Scripts/Weapons/Attacks.lua
--
-- ONE JOB: what comes out of a weapon when it goes off. Weapon.lua does the rest (the
-- timing, the ammo, the picture, the sounds, the kick), then calls Fire here.
--
-- You don't need this for a new gun: duplicate a prefab in Prefabs/Weapons/In Hand and
-- change its numbers. For a gun that does something new, make a class like these in a
-- script of your own, and type its name in the weapon's Custom Attack:
--
--     class TwinRockets inherits ProjectileAttack
--         override function Fire(eye)
--             self:AutoAim(eye, math.huge, true)
--             self:Launch(eye, -5)       -- degrees to the side
--             self:Launch(eye, 5)
--             return false
--         end
--     end
--     Attack.kinds.TwinRockets = function() return new TwinRockets() end
--
-- self.weapon is the Weapon script, so self.weapon.range is its Range in the inspector.
-- self.owner is the player.
--
-- It only holds classes, so it isn't attached to anything.

local AUTOAIM_SIDE_ANGLE = 5.625 -- degrees. Doom's 1 << 26

abstract class Attack
    Entity owner
    Behaviour weapon
    bool thirdPerson = false -- the player is seen in 3rd person (see Aim.lua)

    number power = 1         -- damage multiplier: more than 1 for a charged shot
    number spreadShare = 1   -- share of the weapon's Spread: less than 1 while aiming

    -- Where the shot goes, in degrees. AutoAim sets both.
    number yaw = 0
    number pitch = 0

    -- One shot, from the player's eye. True if it hit something.
    abstract function Fire(eye)

    -- Aims where the player looks, or at a monster if Auto Aim is ticked on the player's
    -- WeaponHolder.
    --
    -- Doom's autoaim (P_BulletSlope): look along the view on the map, then a little
    -- to each side, for a monster that can be seen at any height. A shot then goes up
    -- or down at it. Bullets keep the view's yaw, as in Doom; with `turn`, projectiles
    -- also turn toward a monster found to the side. Nothing found: the view's own pitch.
    function AutoAim(eye, maxRange, turn)
        local owner = self.owner
        local lookYaw, lookPitch = Aim.Look(owner, eye, self.thirdPerson)
        self.yaw = lookYaw
        self.pitch = lookPitch

        local holder = owner:GetScript("WeaponHolder")
        if not holder.isValid or not holder.autoAim then return end

        local reach = math.min(maxRange, holder.autoAimRange)
        for _, offset in ipairs({ 0, AUTOAIM_SIDE_ANGLE, -AUTOAIM_SIDE_ANGLE }) do
            local yaw = lookYaw + offset
            local hit = Game.Raycast2D(eye, Aim.Direction(yaw, 0), reach, owner.id, true)
            -- Only monsters pull the aim: a barrel or a prop in the way doesn't.
            if hit ~= nil and hit.entity ~= nil and hit.entity.monsterAI ~= nil then
                self.pitch = math.deg(math.atan(hit.position.y - eye.y, hit.distance))
                if turn then self.yaw = yaw end
                return
            end
        end
    end
end

class BulletAttack inherits Attack
    override function Fire(eye)
        local weapon = self.weapon
        -- Every pellet shares one aim, as in Doom.
        self:AutoAim(eye, weapon.range, false)
        local connected = false
        for _ = 1, weapon.pellets do connected = self:Ray(eye) or connected end
        return connected
    end

    -- One bullet, or one swing.
    function Ray(eye)
        local weapon, owner = self.weapon, self.owner
        local spread = weapon.spread * self.spreadShare
        local yaw = self.yaw + mathT.RandomF(-spread, spread)
        local direction = Aim.Direction(yaw, self.pitch + mathT.RandomF(-spread, spread) * weapon.verticalSpread)

        -- RayType.Bullet also fires any Receive Ray (Bullet) events, so a wall can be
        -- a shootable switch. Only things with a solid collider stop a shot.
        local hit = Game.Raycast(eye, direction, weapon.range, owner.id, true, RayType.Bullet)
        if hit == nil then return false end

        local target = hit.entity
        local bleeds = target ~= nil and target:HasTag("Bleeds")
        if target ~= nil and target.monsterAI ~= nil then
            local damage = mathT.Random(weapon.damageMin, weapon.damageMax)
            if Game.GetVariable(weapon.berserkVariable) ~= 0 then damage = damage * weapon.berserkMultiplier end
            if self.power ~= 1 then damage = math.floor(damage * self.power + 0.5) end
            local blow = new Hit(damage, owner)
            blow.push = weapon.pushes
            blow:Deal(target)
        end

        -- Blood carries on the way the shot was going, so it stains what's behind.
        if Global.Fx ~= nil then
            if bleeds and Global.Fx.GoreOn() then
                Global.Fx.Blood(hit.position - direction, direction)
            elseif not bleeds then
                Global.Fx.BulletHit(eye, direction, hit)
            end
        end
        return true
    end
end

-- A bullet that only reaches as far as the weapon's Range. The Weapon plays its Hit Sound.
class MeleeAttack inherits BulletAttack
end

class ProjectileAttack inherits Attack
    override function Fire(eye)
        self:AutoAim(eye, math.huge, true)
        self:Launch(eye, 0)
        return false
    end

    -- One projectile, `turn` degrees to the side of the aim.
    function Launch(eye, turn)
        local weapon, owner = self.weapon, self.owner
        local direction = Aim.Direction(self.yaw + turn, self.pitch)

        -- The shot starts a little ahead of the eye. Pressed against a wall (or a
        -- monster) that point is already past it, and the shot flew on from behind
        -- the wall: start it just short of whatever is in the way instead, so it
        -- hits that.
        local ahead = weapon.projectileStartAhead
        local blocked = Game.Raycast(eye, direction, ahead + 8, owner.id, true, RayType.Bullet)
        if blocked ~= nil then ahead = math.max(0, blocked.distance - 8) end

        local shot = Game.CreateEntity(weapon.projectilePrefab)
        Aim.PutCentreAt(shot, eye + direction * ahead)
        Spawn.Give(shot, { owner = owner, direction = direction, power = self.power })
    end
end

-- The names Attack Type and Custom Attack know, and how to make one.
Attack.kinds = {
    Bullets = function() return new BulletAttack() end,
    Melee = function() return new MeleeAttack() end,
    Projectile = function() return new ProjectileAttack() end,
}
