-- Scripts/Combat/Hit.lua
--
-- ONE JOB: everything there is to know about one hit, in one object.
--
-- For a plain hit you don't need it:
--     Global.ApplyDamage(target, 20, entity)
--
-- When there is more to say, make a Hit, change it, and deal it:
--     local hit = new Hit(20, entity)
--     hit.push = false            -- doesn't shove, like Doom's chainsaw
--     hit.from = explosionCentre  -- shoves away from here, not from the attacker
--     hit:Deal(target)
--
-- It only holds a class, so it isn't attached to anything. DamageRules.lua decides what
-- a hit does.

class Hit
    number amount = 0
    Entity attacker       -- who did it; nil for a crusher or a floor
    any from              -- where it came from, a Vector3 (Doom's inflictor). nil: from the attacker
    bool push = true      -- shoves a Doom monster

    function Hit(amount, attacker, from)
        self.amount = amount
        self.attacker = attacker
        self.from = from
    end

    -- The Hit goes along as the last argument, so a script that replaces
    -- Global.ApplyDamage sees every hit too.
    function Deal(target)
        if Global.ApplyDamage ~= nil then Global.ApplyDamage(target, self.amount, self.attacker, self) end
    end
end

-- The Hit behind Global.ApplyDamage's arguments. `how` is a Hit, a position it came from, or nil.
function Hit.Of(amount, attacker, how)
    if type(how) == "table" and getmetatable(how) == Hit then return how end
    return new Hit(amount, attacker, how)
end
