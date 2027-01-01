-- Scripts/Enemies/Monsters/Monster.lua
--
-- ONE JOB: what every Doom monster has in common. Each monster is a class that inherits
-- this one and says how it differs: see Imp.lua for a short one. DoomMonster.lua, the
-- script on the enemy prefabs, makes the one its Kind field names and runs it.
--
-- Doom runs at 35 tics a second, and so does FixedUpdate in this project (Project
-- Settings > Scripting > Fixed Update Rate). So every Tic below is one Doom tic, and
-- each monster's states are Doom's own: which picture each one shows, how many tics it
-- lasts, what it does (Doom's A_ functions, methods with the same names here) and where
-- it goes next. Speeds, pain chances, reaction times, damage rolls, bullet spread, refire
-- chances, which monsters fight each other: all Doom's.
--
-- What the engine still does for it:
--   * the Monster AI component keeps its health, notices the player (sight and
--     sound, Doom's A_Look) and fires its Died event, which counts the kill;
--   * the Pathfinder does the walking (Doom's P_NewChaseDir and P_Move).
-- Everything else is here. The Monster AI's own attack and pain settings are off
-- on purpose in every kit enemy: this decides.
--
-- TO MAKE YOUR OWN MONSTER, make a script like this one, anywhere in Assets/Scripts:
--
--     class ToughImp inherits Imp
--         number painChance = 40          -- hardly ever flinches
--         number missileSpeed = 15
--     end
--     Monster.kinds.ToughImp = function() return new ToughImp() end
--
-- Then duplicate the Serpentipede prefab and type ToughImp in its DoomMonster's Kind.
-- Its Flipbook must have one frame per picture letter its states use, named "A", "B", ...
-- (see Animations/Enemies/<name>/Frames.fpk).
--
-- Skill levels (the Skill event variable, 1 to 5, from the main menu), as Doom's:
--   * Nightmare (5): no reaction time, so it can fire the moment it sees you; it can
--     fire in the middle of a walk; Demons and Spectres move, bite and flinch twice
--     as fast (their fastStates); Imp, Cacodemon, Hell Knight and Baron fireballs fly at
--     fastMissileSpeed; and 12 seconds after it dies, a monster with a Respawn Prefab
--     may come back where it first stood, in a flash of fog.
--   * Which monsters are in the level at all is SkillFilter.lua's job (the Easy,
--     Normal and Hard tags).

local MELEERANGE = 64
local MISSILERANGE = 32 * 64
local BASETHRESHOLD = 100
local TICRATE = 35
local MAXMOVE = 30         -- Doom's speed limit, units a tic
local FRICTION = 0.90625

class Monster
    -- ── What makes a monster what it is: Doom's mobjinfo. Change these in your class. ──
    -- Its health is on the Monster AI component, so it shows in the inspector.

    number speed = 8              -- units per walking step
    number mass = 100             -- heavy ones are shoved less
    number painChance = 0         -- out of 256: how often a hit makes it flinch
    number reactionTime = 8       -- steps before it may fire at someone it just noticed

    string melee = ""             -- the state it bites or claws in, such as "melee1". Empty: it can't
    bool missile = false          -- it attacks from afar, in its missile states
    number missileSpeed = 10      -- units a tic
    number fastMissileSpeed = 0   -- the same on Nightmare. 0: no faster
    number minMissileRange = 0    -- it holds its fire closer than this (0: never)
    number maxMissileRange = 0    -- and further than this (0: never)
    bool halveRange = false       -- fires more often from afar
    bool cap160 = false           -- and the Cyberdemon even more

    string seeState = "see1"      -- where it goes when it notices someone
    string species = ""           -- its missiles don't hurt its own species. Empty: its kind
    bool boss = false             -- its sight and death sounds are heard everywhere
    bool blastProof = false       -- explosions don't hurt it
    bool shadow = false           -- hard to see: others miss it more
    bool isVile = false           -- nobody turns on it, and it turns on anyone at once
    bool hangs = false            -- never shoved, never turns on anyone

    table see = {}                -- sounds for noticing someone, one at random
    table death = {}              -- sounds for dying, one at random
    string pain = ""
    string active = ""            -- now and then while it walks
    string attackSound = ""       -- as it starts to bite or charge
    string missileSound = ""
    string shot = ""              -- its gun
    string claw = ""

    -- ── This one, right now ──

    Entity entity
    Behaviour script              -- its DoomMonster script: the prefabs and numbers in the inspector
    string kind = ""
    any stateName                 -- such as "see3"
    int stateSerial = 0           -- goes up on every state change, so an action can tell it changed state
    number tics = 0
    number angle = 0              -- which way it faces, in degrees (transform rotation Y)
    Entity target
    number threshold = 0          -- tics it still sticks to its target for
    number reactiontime = 0
    bool justHit = false
    bool justAttacked = false
    any walking
    bool dead = false
    bool raising = false          -- getting up after an Arch-vile's heal
    bool nightmare = false        -- skill 5: Doom's fast monsters and respawning
    bool vanished = false         -- went to Doom's S_NULL: no body left to come back
    number standMoveCount = 0     -- Doom's movecount while the Pathfinder stands still
    number corpseTics = 0         -- tics since its body came to rest (Doom counts movecount up)
    number levelTic = 0           -- tics since it started: Doom tries respawns only every 32nd
    number slideX = 0             -- the shove it's under, units a second
    number slideZ = 0
    any spawnPosition             -- where it first stood, and which way it faced: Nightmare brings it back there
    any spawnRotation

    -- ── Starting ──

    function Begin(entity, script, kind)
        self.entity = entity
        self.script = script
        self.kind = kind
        if self.species == "" then self.species = kind end

        local r = entity.transform.rotation
        local euler = mathT.QuaternionToEuler(r)
        self.angle = euler.y
        if math.abs(euler.x) > 90 then self.angle = 180 - self.angle end -- QuaternionToEuler keeps Y in -90..90

        self.nightmare = Game.GetVariable(script.skillVariable) >= 5

        -- Where it first stood. A monster brought back (Arch-vile, Nightmare) keeps the first one's.
        local orders = Spawn.Take(entity) or {}
        if orders.damage ~= nil then script.damage = orders.damage end
        self.spawnPosition = orders.spawnPosition or entity.transform.position
        self.spawnRotation = orders.spawnRotation or entity.transform.rotation

        Global.DoomMonsters[entity.id] = self

        -- Doom's P_SpawnMobj: no reaction time on Nightmare.
        self.reactiontime = self.nightmare and 0 or self.reactionTime
        if entity.hasFlipbook then entity.flipbook:Pause() end

        local pf = entity.pathfinder
        if pf ~= nil then
            -- Doom moves `speed` units per A_Chase; this walks the same distance smoothly.
            local runTics = self.states.see1 and math.max(1, self.states.see1.tics) or 3
            pf.speed = self.speed * TICRATE / runTics
            pf.chaseStep = runTics / TICRATE
            pf.facing = PathfinderFacing.None
        end

        self:Appear(orders)
    end

    -- The first thing it does. `orders.why` says how it got here (nil: it was in the level).
    function Appear(orders)
        if orders.why == "raise" then
            -- A body an Arch-vile brought back: it gets up, then looks all around.
            self.raising = true
            self:SetState("raise1")
            return
        end

        -- Back on Nightmare: Doom gives it 18 tics before it can attack.
        if orders.why == "respawn" then self.reactiontime = 18 end

        self:SetState("spawn1")
        -- From a Boss Spitter's cube: it looks all around, as A_SpawnFly does.
        if orders.why == "wake" and self:LookForPlayers(true) then self:SetState(self.seeState) end
    end

    -- ── States ──

    -- Doom's P_SetMobjState: runs the state's action on entering it, and goes straight
    -- through states of 0 tics.
    function SetState(name)
        local entity = self.entity
        repeat
            if name == nil then
                -- Doom's S_NULL: nothing more to show (Lost Souls and Pain Elementals vanish).
                self.tics = -1
                self.vanished = true
                return
            end
            if name == "remove" then
                Global.DoomMonsters[entity.id] = nil
                entity:Destroy()
                self.tics = -1
                return
            end
            local st = self.states[name]
            if self.raising and string.sub(name, 1, 5) ~= "raise" then
                -- Up again. Doom clears its target: its first A_Chase looks all around.
                self.raising = false
                self.target = nil
            end
            self.stateName = name
            self.stateSerial = self.stateSerial + 1
            local tics = st.tics
            -- Nightmare halves the tics of the fast states (Demons'), as Doom's G_InitNew does.
            if self.nightmare and tics > 0 and self.fastStates[st.group] then tics = math.floor(tics / 2) end
            self.tics = tics
            if entity.hasFlipbook and (not entity.hasSprite or entity.sprite.isActive) then entity.flipbook:SetFrame(st.frame) end
            self:SetWalking(Monster.walkingActions[st.action] == true)
            if st.action ~= nil then
                local serial = self.stateSerial
                self[st.action](self)
                -- The action changed the state (A_Chase deciding to attack) or removed it.
                if self.stateSerial ~= serial or not entity.isValid then return end
            end
            name = st.next
        until self.tics ~= 0
    end

    function InState(prefix)
        local name = self.stateName
        return name ~= nil and string.sub(name, 1, #prefix) == prefix
    end

    -- Walks only in states that chase (Doom moves a monster only in A_Chase).
    function SetWalking(on)
        local pf = self.entity.pathfinder
        if pf == nil or self.walking == on then return end
        self.walking = on
        pf:Pause(on and 0 or 1000000000)
    end

    -- One Doom tic.
    function Tic()
        self.levelTic = self.levelTic + 1

        if self.dead and self.tics == -1 then
            self:CorpseTic()
            return
        end

        -- The shove fades as the Pathfinder's does: Doom's friction, once a tic.
        if self.slideX ~= 0 or self.slideZ ~= 0 then
            local x, z = self.slideX * FRICTION, self.slideZ * FRICTION
            if x * x + z * z < 1 then x, z = 0, 0 end
            self.slideX, self.slideZ = x, z
        end

        self:MoveTic()
        if not self.entity.isValid then return end

        if self.target ~= nil and not self.target.isValid then self.target = nil end

        -- Doom's P_MobjThinker: count the state's tics down, then go to the next one.
        if self.tics ~= -1 then
            self.tics = self.tics - 1
            if self.tics <= 0 then self:SetState(self.states[self.stateName].next) end
        end
    end

    -- For a monster that moves by itself (the Lost Soul's charge): runs before the
    -- state clock each tic, like Doom's P_XYMovement / P_ZMovement.
    function MoveTic() end

    -- ── Senses ──

    function SetTarget(e, wakeEngine)
        self.target = e
        if e == nil then return end
        local entity = self.entity
        if entity.pathfinder ~= nil then entity.pathfinder:SetTarget(e) end
        if wakeEngine ~= false and entity.monsterAI.target ~= e then entity.monsterAI:Wake(e) end
    end

    function SetAngle(yaw)
        self.angle = yaw % 360
        self.entity.transform.rotation = mathT.QuaternionFromEuler(0, self.angle, 0)
    end

    function DistanceTo(e)
        local a, b = self.entity.transform.position, e.transform.position
        return Doom.Distance(b.x - a.x, b.z - a.z)
    end

    -- Doom's P_CheckSight: walls, floors and ceilings block it, monsters don't. From
    -- three quarters up this monster to anywhere on the other.
    function CheckSight(e)
        if e == nil or not e.isValid then return false end
        local a, b = self.entity.transform.position, e.transform.position
        local eye = Vector3(a.x, a.y + Doom.HeightOf(self.entity) * 0.75, a.z)
        local h = Doom.HeightOf(e)
        if Game.LineOfSight(eye, Vector3(b.x, b.y + h * 0.5, b.z)) then return true end
        if Game.LineOfSight(eye, Vector3(b.x, b.y + h * 0.95, b.z)) then return true end
        return Game.LineOfSight(eye, Vector3(b.x, b.y + math.min(4, h), b.z))
    end

    -- Doom's P_LookForPlayers. allAround: sees behind it too.
    function LookForPlayers(allAround)
        for _, player in ipairs(Game.FindEntitiesWithTag("Player")) do
            if Doom.Alive(player) and self:CheckSight(player) then
                local ok = true
                if not allAround then
                    local p, me = player.transform.position, self.entity.transform.position
                    local toYaw = Doom.YawOf(p.x - me.x, p.z - me.z)
                    local off = math.abs((toYaw - self.angle + 180) % 360 - 180)
                    if off > 90 and Doom.Distance(p.x - me.x, p.z - me.z) > MELEERANGE then ok = false end
                end
                if ok then
                    self:SetTarget(player)
                    return true
                end
            end
        end
        return false
    end

    function CheckMeleeRange()
        local target = self.target
        if not Doom.Alive(target) then return false end
        if self:DistanceTo(target) >= MELEERANGE - 20 + Doom.RadiusOf(target) then return false end
        return self:CheckSight(target)
    end

    function CheckMissileRange()
        if not self:CheckSight(self.target) then return false end
        if self.justHit then
            self.justHit = false
            return true
        end
        if self.reactiontime > 0 then return false end

        local dist = self:DistanceTo(self.target) - 64
        if self.melee == "" then dist = dist - 128 end
        if self.maxMissileRange > 0 and dist > self.maxMissileRange then return false end
        if self.minMissileRange > 0 and dist < self.minMissileRange then return false end
        if self.halveRange then dist = dist / 2 end
        dist = math.floor(dist)
        if dist > 200 then dist = 200 end
        if self.cap160 and dist > 160 then dist = 160 end
        return Doom.Random() >= dist
    end

    -- The Monster AI noticed someone (Doom's A_Look succeeding).
    function Spotted(spotted)
        if self.dead or not self:InState("spawn") or self.states.see1 == nil then return end
        if not Doom.Alive(spotted) then
            self.entity.monsterAI:Sleep()
            return
        end
        self:SetTarget(spotted, false)
        self:PlayOneOf(self.see, self.boss)
        self:SetState(self.seeState)
    end

    -- ── Sounds ──

    function PlaySound(sound, everywhere, at)
        if sound == nil or sound == "" then return end
        sound = self.script.soundPrefix .. sound
        if everywhere then Audio.Play2D(sound) else Audio.PlayAt(sound, at or self.entity.transform.position) end
    end

    function PlayOneOf(list, everywhere)
        if #list == 0 then return end
        self:PlaySound(list[Doom.Random() % #list + 1], everywhere)
    end

    -- ── Doom's A_ functions: what states do ──

    function Look()
        -- The Monster AI component listens and looks (Spotted above).
        self.threshold = 0

        -- Someone woke its Monster AI without it noticing (a script's Wake before this
        -- one started, say): that counts as seeing them.
        local ai = self.entity.monsterAI
        if ai.state == MonsterAIState.Chasing and ai.target ~= nil then self:Spotted(ai.target) end
    end

    -- Turns 45 degrees toward the way the Pathfinder walks, as A_Chase does.
    function TurnTowardWalk()
        local pf = self.entity.pathfinder
        if pf == nil then return end
        local dir = pf.moveDirection
        if dir.x == 0 and dir.z == 0 then return end
        local moveYaw = math.floor(Doom.YawOf(dir.x, dir.z) / 45 + 0.5) * 45
        local snapped = math.floor(self.angle / 45 + 0.0001) * 45
        local delta = (snapped - moveYaw + 180) % 360 - 180
        if delta > 0 then snapped = snapped - 45 elseif delta < 0 then snapped = snapped + 45 end
        self:SetAngle(snapped)
    end

    function Chase()
        if self.reactiontime > 0 then self.reactiontime = self.reactiontime - 1 end

        if self.threshold > 0 then
            if not Doom.Alive(self.target) then self.threshold = 0 else self.threshold = self.threshold - 1 end
        end

        self:TurnTowardWalk()

        local entity = self.entity
        if not Doom.Alive(self.target) then
            if self:LookForPlayers(true) then return end
            self.target = nil
            if entity.monsterAI.state ~= MonsterAIState.Idle then entity.monsterAI:Sleep() end
            self:SetState("spawn1")
            return
        end

        local pf = entity.pathfinder
        if self.justAttacked then
            self.justAttacked = false
            -- Nightmare keeps walking the same way, so it can fire again sooner.
            if not self.nightmare and pf ~= nil then pf:PickNewDirection() end
            return
        end

        if self.melee ~= "" and self:CheckMeleeRange() then
            self:PlaySound(self.attackSound)
            self:SetState(self.melee)
            return
        end

        if self.missile then
            -- Doom won't fire while movecount > 0: in the middle of a walk.
            local midStride
            local dir = pf ~= nil and pf.moveDirection or Vector3(0, 0, 0)
            if pf ~= nil and dir.x == 0 and dir.z == 0 then
                -- Standing (pressed against its target, say), so the Pathfinder's step
                -- timer is still. Doom's P_Move fails every tic then, and P_NewChaseDir
                -- rolls a new movecount of 0 to 15 each time.
                midStride = self.standMoveCount ~= 0
                self.standMoveCount = Doom.Random() % 16
            else
                midStride = pf ~= nil and pf.holdTimeLeft > pf.chaseStep + 0.0001
            end
            -- Nightmare fires mid-walk too.
            if (self.nightmare or not midStride) and self:CheckMissileRange() then
                self:SetState("missile1")
                self.justAttacked = true
                return
            end
        end

        if self.active ~= "" and Doom.Random() < 3 then self:PlaySound(self.active) end
    end

    function FaceTarget()
        local target = self.target
        if target == nil or not target.isValid then return end
        local p, me = target.transform.position, self.entity.transform.position
        local yaw = Doom.YawOf(p.x - me.x, p.z - me.z)
        local other = Global.DoomMonsters[target.id]
        if other ~= nil and other.shadow then yaw = yaw + (Doom.Random() - Doom.Random()) * (360 / 2048) end
        self:SetAngle(yaw)
    end

    function Pain() self:PlaySound(self.pain) end

    function Scream()
        local sprite = self.entity.sprite
        if sprite ~= nil and not sprite.isActive then return end -- blown to pieces: Fx.lua made its noise
        self:PlayOneOf(self.death, self.boss)
    end

    function Fall()
        -- Not solid any more: Corpse.lua already took care of it when it died.
    end

    -- ── What attacks are made of ──

    -- What a hit does: the Damage in the inspector, or Doom's `roll` if that's 0.
    function HitFor(roll)
        local set = self.script.damage
        return set > 0 and set or roll
    end

    -- Hitscan, Doom's P_LineAttack: from half its height + 8, aimed up or down at the
    -- target, spread sideways at random. A bullet does 3 to 15,
    -- unless the inspector's Damage says otherwise.
    function Bullet()
        local damage = self:HitFor((Doom.Random() % 5 + 1) * 3)
        local target, entity = self.target, self.entity
        if target == nil or not target.isValid then return end
        local me = entity.transform.position
        local from = Vector3(me.x, me.y + Doom.HeightOf(entity) * 0.5 + 8, me.z)
        local yaw = self.angle + (Doom.Random() - Doom.Random()) * (360 / 4096)
        local flat = Doom.Forward(yaw)
        local t = target.transform.position
        local aim = Vector3(t.x, t.y + Doom.HeightOf(target) * 0.5, t.z)
        local horizontal = Doom.Distance(aim.x - from.x, aim.z - from.z)
        local slope = horizontal > 0 and (aim.y - from.y) / horizontal or 0
        local direction = mathT.Vector3Normalize(Vector3(flat.x, slope, flat.z))
        local hit = Game.Raycast(from, direction, MISSILERANGE, entity.id, true, RayType.Bullet)
        if hit == nil then return end
        if Global.Fx ~= nil then Global.Fx.BulletHit(from, direction, hit) end
        if hit.entity ~= nil and Global.ApplyDamage ~= nil then Global.ApplyDamage(hit.entity, damage, entity) end
    end

    -- Keeps firing until it loses its target: `chance` in 256 not to check.
    function Refire(chance)
        self:FaceTarget()
        if Doom.Random() < chance then return end
        if not Doom.Alive(self.target) or not self:CheckSight(self.target) then self:SetState(self.seeState) end
    end

    function Melee(damage)
        if Global.ApplyDamage ~= nil then Global.ApplyDamage(self.target, self:HitFor(damage), self.entity) end
    end

    -- Doom's P_SpawnMissile: from 32 above its feet (plus `raise`), straight at the
    -- target's feet height difference, `turn` degrees off the line to it.
    function SpawnMissile(turn, raise, extraTics)
        local prefab, target, entity = self.script.projectilePrefab, self.target, self.entity
        if prefab == nil or target == nil or not target.isValid then return end
        local me, t = entity.transform.position, target.transform.position
        local yaw = Doom.YawOf(t.x - me.x, t.z - me.z) + (turn or 0)
        local other = Global.DoomMonsters[target.id]
        if other ~= nil and other.shadow then yaw = yaw + (Doom.Random() - Doom.Random()) * (360 / 4096) end

        local shot = Game.CreateEntity(prefab)
        if shot == nil then return end
        local perTic = self.nightmare and self.fastMissileSpeed > 0 and self.fastMissileSpeed or self.missileSpeed
        local speed = perTic * TICRATE
        local ticsAway = math.max(1, math.floor(Doom.Distance(t.x - me.x, t.z - me.z) / perTic))
        local climb = (t.y - me.y) / ticsAway * TICRATE
        local flat = Doom.Forward(yaw)
        local velocity = Vector3(flat.x * speed, climb, flat.z * speed)

        -- Doom starts it half a tic along (P_CheckMissileSpawn), the Revenant's a tic more.
        local ahead = 0.5 + (extraTics or 0)
        local start = Vector3(me.x, me.y + 32 + (raise or 0), me.z) + velocity * (ahead / TICRATE)
        Aim.PutCentreAt(shot, start)
        local set = self.script.damage
        Spawn.Give(shot, { owner = entity, direction = velocity, velocity = velocity, target = target,
                           damage = set > 0 and set or nil })
        self:PlaySound(self.missileSound)
    end

    -- Faces its target and fires one missile, for the plain missile throwers.
    function FireMissile()
        if self.target == nil then return end
        self:FaceTarget()
        self:SpawnMissile()
    end

    -- ── Being hurt and dying ──

    -- Doom's thrust in P_DamageMobj: every hit shoves it straight away from whoever did
    -- it, damage x 100 / 8 / mass units a tic, so even a hit it doesn't flinch from
    -- moves it. The Pathfinder keeps the shove on top of its walking and slows it down
    -- with Doom's friction. No shove from a hit with push off (the chainsaw), as in Doom,
    -- or from things with no attacker (crushers, floors). The shove is also kept here
    -- (slideX/Z, fading with Doom's friction each tic), so a killing blow hands it to the
    -- body: Corpse.lua slides it along (Doom's corpses keep their momentum).
    function Thrust(hit)
        if not hit.push then return end
        local entity, amount, from = self.entity, hit.amount, hit.from
        if from == nil then
            local attacker = hit.attacker
            if attacker == nil or not attacker.isValid or attacker.id == entity.id then return end
            from = attacker.transform.position
        end
        local body = entity.rigidbody
        if body == nil or body.isStatic or self.hangs then return end
        local me = entity.transform.position
        local dx, dz = me.x - from.x, me.z - from.z
        local length = math.sqrt(dx * dx + dz * dz)
        if length <= 0 then return end
        local perTic = amount * 100 / 8 / self.mass
        -- Doom: a killing blow from well below sometimes topples it forwards instead.
        if amount < 40 and amount > entity.monsterAI.health and me.y - from.y > 64 and Doom.Random() % 2 == 1 then
            perTic = -perTic * 4
        end
        local pushX, pushZ = dx / length * perTic * TICRATE, dz / length * perTic * TICRATE
        local limit = MAXMOVE * TICRATE
        local v = body.velocity
        local vx, vz = v.x + pushX, v.z + pushZ
        local speed = math.sqrt(vx * vx + vz * vz)
        if speed > limit then vx, vz = vx / speed * limit, vz / speed * limit end
        body.velocity = Vector3(vx, v.y, vz)

        local x, z = self.slideX + pushX, self.slideZ + pushZ
        speed = math.sqrt(x * x + z * z)
        if speed > limit then x, z = x / speed * limit, z / speed * limit end
        self.slideX, self.slideZ = x, z
    end

    function CanFlinch() return self.states.pain1 ~= nil end

    -- Doom's P_DamageMobj. `hit` is a Hit (Scripts/Combat/Hit.lua).
    function Damage(hit)
        if self.dead or hit.amount <= 0 then return end
        self:Thrust(hit)

        local entity, attacker = self.entity, hit.attacker
        entity.monsterAI:Hurt(attacker, hit.amount)
        if entity.monsterAI.state == MonsterAIState.Dead then return end -- Die takes it from here

        if Doom.Random() < self.painChance and self:CanFlinch() then
            self.justHit = true
            self:SetState("pain1")
        end

        self.reactiontime = 0
        if self:TurnsOn(attacker) then
            self:SetTarget(attacker)
            self.threshold = BASETHRESHOLD
            if self:InState("spawn") and self.states.see1 ~= nil then self:SetState(self.seeState) end
        end
    end

    -- Whether it goes after whoever just hurt it. This is what makes monsters fight each other.
    function TurnsOn(attacker)
        if self.hangs or (self.threshold ~= 0 and not self.isVile) then return false end
        if attacker == nil or not attacker.isValid or attacker.id == self.entity.id then return false end
        local other = Global.DoomMonsters[attacker.id]
        return not (other ~= nil and other.isVile) and Doom.Alive(attacker)
    end

    -- For a monster that has something to stop doing when it dies. It still stands there.
    function Killed() end

    function Die()
        if self.dead then return end
        self.dead = true
        self:Killed()
        self.walking = nil
        self.target = nil

        -- The body keeps the shove it had (the killing blow's included): Corpse.lua slides it.
        if self.slideX ~= 0 or self.slideZ ~= 0 then
            local corpse = self.entity:GetScript("Corpse")
            if corpse.isValid then corpse:Shove(self.slideX, self.slideZ) end
            self.slideX, self.slideZ = 0, 0
        end
        self:SetState("death1")
        -- Doom shortens the first death picture by up to 3 tics at random.
        if self.tics > 0 then self.tics = math.max(1, self.tics - (Doom.Random() % 4)) end
        self:Drop()
    end

    -- Its drop (Doom's P_KillMobj), tossed the way source ports do: it starts Drop Height
    -- units up and Scripts/World/DroppedItem.lua makes it hop and fall.
    function Drop()
        local script = self.script
        local prefab = script.dropPrefab
        if prefab == nil then return end
        local p = self.entity.transform.position
        local item = Game.CreateEntity(prefab, Vector3(p.x, p.y + script.dropHeight, p.z))
        if item == nil then return end
        -- Free now, or Height Mode would pull it to the floor before the toss starts.
        local backToFloor = item.transform.heightMode == HeightMode.Floor
        item.transform.heightMode = HeightMode.Free
        local toss = item:AddComponent("Scripts/World/DroppedItem")
        toss.backToFloor = backToFloor
        toss.tossUp = script.dropTossUp
        toss.tossUpRandom = script.dropTossUpRandom
        toss.tossSideways = script.dropTossSideways
    end

    -- ── The body ──

    function CorpseTic()
        -- Nightmare: Doom's P_MobjThinker tries every 32 tics, after 12 seconds, at 5 in 256.
        if self.nightmare and not self.vanished and self.script.respawnPrefab ~= nil then
            self.corpseTics = self.corpseTics + 1
            if self.corpseTics >= 12 * TICRATE and self.levelTic % 32 == 0 and Doom.Random() <= 4 then
                self:NightmareRespawn()
                return
            end
        end
        -- A finished corpse: an Arch-vile can raise it.
        local id = self.entity.id
        Global.DoomCorpses = Global.DoomCorpses or {}
        if Global.DoomCorpses[id] == nil and self.states.raise1 ~= nil and self.script.raisePrefab ~= nil then
            Global.DoomCorpses[id] = self
        end
    end

    -- Takes the body away and puts `prefab` in its place, with orders. It doesn't count
    -- toward the level's monsters again, though its Count Me adds it.
    function ComeBack(prefab, position, rotation, why)
        local id = self.entity.id
        Global.DoomMonsters[id] = nil
        if Global.DoomCorpses ~= nil then Global.DoomCorpses[id] = nil end
        self.entity:Destroy()

        local risen = Game.CreateEntity(prefab, position, rotation)
        if risen == nil then return nil end
        Spawn.Give(risen, { why = why, spawnPosition = self.spawnPosition, spawnRotation = self.spawnRotation,
                            damage = self.script.damage })
        Game.SetVariable("TotalKills", Game.GetVariable("TotalKills") - 1)
        return risen
    end

    -- Doom's P_NightmareRespawn: if nothing solid stands where it first stood, a flash
    -- where the body lies and another there, the body goes and a new monster appears.
    function NightmareRespawn()
        local entity, script, spot = self.entity, self.script, self.spawnPosition
        if spot == nil or Game.GetSectorAt(spot) == nil then return end

        local radius, height = Doom.RadiusOf(entity), Doom.HeightOf(entity)
        if Doom.IsBlocked(spot, radius, height, math.max(radius, height * 0.5) + 64, entity) then return end

        for _, at in ipairs({ entity.transform.position, spot }) do
            if script.fogPrefab ~= nil then Game.CreateEntity(script.fogPrefab, at) end
            self:PlaySound("Sounds/World/teleport.wav", false, at)
        end

        local ambush = entity.monsterAI ~= nil and entity.monsterAI.ambush
        local risen = self:ComeBack(script.respawnPrefab, spot, self.spawnRotation, "respawn")
        if risen ~= nil and risen.monsterAI ~= nil then risen.monsterAI.ambush = ambush end
    end
end

-- ── Shared by every monster ─────────────────────────────────────────────────

-- Every Kind the DoomMonster script knows, and how to make one.
Monster.kinds = {}

-- The actions that walk (Doom moves a monster only in A_Chase and what calls it).
-- Add yours if you write a new one.
Monster.walkingActions = { Chase = true, VileChase = true, Hoof = true, Metal = true, BabyMetal = true }

-- The sequences whose tics Nightmare halves. Only Doom's Demons have any.
Monster.fastStates = {}

-- A monster's states. Each sequence is a list of { picture letter, tics (-1 = for ever),
-- action (a method's name) or nothing }, and `next` is the state after its last one:
-- "see1" is the first of "see". Without `next` it ends there. "remove" takes the
-- monster out of the level.
--
-- Every monster needs spawn and death, and missile if it has `missile`. A monster that
-- walks needs see, one that flinches needs pain, one an Arch-vile can raise needs raise.
function Monster.States(sequences)
    local states = {}
    for name, frames in pairs(sequences) do
        for i, f in ipairs(frames) do
            local following = i < #frames and (name .. (i + 1)) or frames.next
            states[name .. i] = { frame = f[1], tics = f[2], action = f[3], next = following, group = name }
        end
    end
    return states
end
Monster.states = {}

function Monster.Sound(name) return "Sounds/" .. name .. ".wav" end
