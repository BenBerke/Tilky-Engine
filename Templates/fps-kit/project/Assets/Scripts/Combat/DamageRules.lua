-- Scripts/Combat/DamageRules.lua
--
-- ONE JOB: decides how damage reaches whatever got hit.
--
-- It lives on the Player prefab and puts one function in the shared Global
-- table, so bullets, projectiles and explosions can all say:
--
--     Global.ApplyDamage(target, amount, attacker)
--
-- For a hit with more to say about it, see Hit.lua.
--
-- Why this is a script: dispatches can only take away a fixed number, and how
-- much a bullet does changes from shot to shot.
--
-- To make a new kind of thing shootable, you normally don't need to touch this
-- file: give the thing a Monster AI component and it can be hurt (that's how
-- the Barrel works, and it never chases anybody).

-- Doom's rule for bursting into pieces: a hit that takes a monster below minus its
-- starting health. 1 is Doom's. Lower bursts them more easily. See Fx.lua for the rest.
@tooltip "How much too much damage a killing hit must do to burst a monster into pieces, as a multiple of its starting health. 1: a monster with 60 health bursts if the hit takes it below -60. Lower: bursts more easily. Doom: 1."
public number gibOverkill = 1

local startingHealth = {}

-- Top level, not inside Start: this runs before any Start callback in the level.
-- `from` (optional): a Hit (see Hit.lua), or where the hit came from, which way it shoves
-- a Doom monster (an explosion's centre, a rocket's impact). Left out: from the attacker.
function Global.ApplyDamage(target, amount, attacker, from)
    if target == nil or not target.isValid or amount <= 0 then return end

    -- Enemies and barrels: the Monster AI subtracts the health. A kit enemy's
    -- DoomMonster script does the rest as Doom does: pain, and turning on the
    -- attacker (monster infighting comes from this). Anything else (a barrel)
    -- leaves that to its Monster AI.
    if target.monsterAI ~= nil then
        local health = target.monsterAI.health
        startingHealth[target.id] = startingHealth[target.id] or health
        local brain = target:GetScript("DoomMonster")
        if brain.isValid then brain:Damage(amount, attacker, from)
        else target.monsterAI:Hurt(attacker, amount) end

        -- Only what bleeds bursts, and only on the blow that killed it.
        if health > 0 and amount - health > startingHealth[target.id] * gibOverkill
           and target:HasTag("Bleeds") and Global.Fx ~= nil then
            Global.Fx.Gib(target)
        end
        return
    end

    -- The player: armour rules are in PlayerHealth.lua.
    local health = target:GetScript("PlayerHealth")
    if health.isValid then health:TakeDamage(amount) end
end
