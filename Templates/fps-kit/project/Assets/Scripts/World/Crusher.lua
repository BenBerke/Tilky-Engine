-- Scripts/World/Crusher.lua
--
-- ONE JOB: a Doom crusher. Usually the ceiling comes down to just above the floor,
-- squashes whatever is under it, and goes back up. RaiseFloorAndCrush instead lifts
-- the floor up to just under the ceiling, squashing whatever stands on it.
--
-- It is a SECTOR script. The Crusher preset (Presets) puts it on a sector together
-- with one dispatch per function below, on the sector's floor 1:
--
--     Start Crusher    -> StartCrusher()    down and up, for ever (Doom's crushers)
--     Stop Crusher     -> StopCrusher()     freezes where it is; Start Crusher carries on
--     Crush Once       -> CrushOnce()       one trip down and back up, then it waits at the top
--     Lower And Crush  -> LowerAndCrush()   comes down and stays down
--     Raise Crusher    -> RaiseCrusher()    goes back up and waits there
--     Raise Floor And Crush -> RaiseFloorAndCrush()  the FLOOR rises to `lip` under the
--                                                    ceiling and stays up (Doom's 55/56/65/94)
--
-- To work a crusher from a switch: give the crusher's floor 1 a tag of its own (say
-- "Crusher 1") and have the switch call the dispatch "Start Crusher" on Tagged
-- "Crusher 1". Each of those dispatches is a Call Lua Function dispatch that runs
-- the function of the same name here. Change the numbers below on the sector's
-- script (sector inspector, Scripts) to make one crusher faster, quieter and so on.
--
-- The rules are Doom's (P_ChangeSector):
--   * Something that no longer fits under the ceiling takes `damage` every
--     `damageInterval` seconds while the ceiling moves, and bleeds.
--   * While it squeezes something, the ceiling slows down to speed / crushSlowdown
--     until it reaches the bottom (Doom's normal crushers. Fast ones: crushSlowdown 1).
--   * A corpse that no longer fits (a quarter of its height, Doom's) bursts into gibs.
--   * An item a monster dropped that no longer fits is destroyed.
--   * It never stops for anything: the ceiling goes through bodies, the floor keeps
--     them standing. The view stays 4 units under the ceiling (the engine does that).
--
-- The top is where the ceiling was when the level started. A rising floor crushes by
-- the same rules, but never slows down (Doom's floors don't).

@tooltip "Which floor of the sector crushes. 1 is the bottom one."
public int floorIndex = 1
@tooltip "The gap it leaves above the floor when it's all the way down, in units. Doom: 8."
public number lip = 8
@tooltip "How fast it comes down, in units per second. Doom: 35, fast crushers 70."
public number downSpeed = 35
@tooltip "How fast it goes up, in units per second. Doom: 35, fast crushers 70."
public number upSpeed = 35
@tooltip "How fast the floor rises when Raise Floor And Crush is called, in units per second. Doom: 35."
public number floorSpeed = 35
@tooltip "How many times slower it moves while it squeezes something. 1: never slows down. Doom: 8, fast crushers 1."
public number crushSlowdown = 8
@tooltip "Starts crushing as soon as the level starts."
public bool startOnLevelStart = false

@tooltip "Damage of each hit to everything it squeezes. Doom: 10."
public number damage = 10
@tooltip "Seconds between two hits. Doom: 0.1143 (4 tics)."
public number damageInterval = 0.1143
@tooltip "Squeezed corpses burst into pieces. Needs the Gore setting on."
public bool gibCorpses = true
@tooltip "Squeezed items that monsters dropped are destroyed."
public bool destroyDroppedItems = true

@tooltip "Sound played over and over while it moves. Empty: silent."
public string moveSound = "Sounds/World/floor move.wav"
@tooltip "Seconds between two of those sounds. Doom: 0.2286 (8 tics)."
public number moveSoundInterval = 0.2286
@tooltip "Sound at the top and the bottom. Empty: silent. Doom's silent crushers use Sounds/World/lift stop.wav."
public string endSound = ""
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"

-- What it is doing.
local IDLE, DOWN, UP = 0, -1, 1
local direction = IDLE
local stopped = false        -- frozen by StopCrusher (Doom's "in stasis")
local loop = false           -- turn round at the top and come down again
local stayDown = false       -- LowerAndCrush: done at the bottom
local slowed = false         -- squeezed something on this trip down
local floorRising = false    -- RaiseFloorAndCrush is under way

local topHeight = nil
local damageClock = 0
local soundClock = 0
local gibbed = {}            -- corpses already burst, by entity id

local function Floor()
    return sector:GetFloor(floorIndex)
end

local function BottomHeight()
    return Floor().floorHeight + lip
end

local function MoveSpeed()
    if direction == UP then return upSpeed end
    if slowed and crushSlowdown > 1 then return downSpeed / crushSlowdown end
    return downSpeed
end

-- Sends the ceiling on its way. Called again whenever the speed changes.
local function Go()
    topHeight = topHeight or Floor().ceilingHeight -- a dispatch can come before Start
    local target = direction == DOWN and BottomHeight() or topHeight
    sector:MoveCeilingTo(floorIndex, target, MoveSpeed(), SectorCollision.ForceMove)
end

-- Holds the ceiling where it is (a move to where it already is ends at once).
local function Hold()
    sector:MoveCeilingTo(floorIndex, Floor().ceilingHeight, 1, SectorCollision.ForceMove)
end

local function SetOff(newDirection, keepLooping, stay)
    direction = newDirection
    loop = keepLooping
    stayDown = stay
    stopped = false
    slowed = false
    Go()
end

local function Centre()
    local c = sector:GetCenter()
    return Vector3(c.x, Floor().ceilingHeight, c.y)
end

local function PlaySound(sound)
    if sound ~= nil and sound ~= "" then Audio.PlayAt(sound, Centre()) end
end

-- ── The functions the preset's dispatches call ──

-- Doom's crushers: down and up for ever. Carries on from where StopCrusher froze it.
public function StartCrusher()
    if stopped then
        stopped = false
        loop = true
        stayDown = false
        Go()
        return
    end
    if direction ~= IDLE and loop then return end -- already crushing
    SetOff(direction == UP and UP or DOWN, true, false)
end

-- Freezes it where it is. Start Crusher carries on the way it was going.
public function StopCrusher()
    if direction == IDLE or stopped then return end
    stopped = true
    Hold()
end

-- One trip down and back up, then it waits at the top.
public function CrushOnce()
    SetOff(DOWN, false, false)
end

-- Comes down and stays down (Doom's "lower and crush").
public function LowerAndCrush()
    SetOff(DOWN, false, true)
end

-- Goes back up and waits there.
public function RaiseCrusher()
    SetOff(UP, false, false)
end

-- The floor comes up to `lip` under the ceiling, crushing, and stays there
-- (Doom's "raise floor to 8 below ceiling and crush"). The ceiling crusher is
-- left alone.
public function RaiseFloorAndCrush()
    local target = Floor().ceilingHeight - lip
    if Floor().floorHeight >= target then return end
    floorRising = true
    sector:MoveFloorTo(floorIndex, target, floorSpeed, SectorCollision.ForceMove)
end

-- ── Squashing ──

local function HeightOf(e)
    local c = e.collider
    if c == nil then return e.boxSize.y end
    local s = e.transform.scale
    if c.type == ColliderType.Box then return c.scale.y * math.abs(s.y) end
    local radius = c.scale.x * math.abs(s.x)
    if c.type == ColliderType.Sphere then return radius * 2 end
    return math.max(c.scale.y * math.abs(s.y), radius * 2)
end

local function IsPlayer(e)
    return e:GetScript("PlayerHealth").isValid
end

local function IsDead(e)
    if e.monsterAI ~= nil then return e.monsterAI.health <= 0 end
    if IsPlayer(e) then return Game.GetVariable(healthVariable) <= 0 end
    return false
end

local function Hurt(e)
    if Global.ApplyDamage ~= nil then
        Global.ApplyDamage(e, damage, nil)
    elseif e.monsterAI ~= nil then
        e.monsterAI:Hurt(nil, damage)
    else
        local health = e:GetScript("PlayerHealth")
        if health.isValid then health:TakeDamage(damage) end
    end

    -- Doom sprays blood off the squeezed body, every which way.
    if Global.Fx ~= nil and (e:HasTag("Bleeds") or IsPlayer(e)) then
        local p = e.transform.position
        local spray = Vector3(mathT.RandomF(-1, 1), 1, mathT.RandomF(-1, 1))
        Global.Fx.Blood(Vector3(p.x, p.y + HeightOf(e) * 0.5, p.z), spray, 1)
    end
end

-- Looks at everything on the crushing floor. Returns true if anything alive is
-- squeezed; hurts it too when `hurt` is true.
local function Squeeze(hurt)
    local squeezing = false

    for _, e in ipairs(sector:GetEntities()) do
        if e.isValid and e.enabled then
            local p = e.transform.position
            if sector:GetFloorIndexAt(p) == floorIndex then
                local room = sector:GetCeilingHeightAt(p, floorIndex) - sector:GetFloorHeightAt(p, floorIndex)
                local dead = IsDead(e)
                -- Doom quarters a body's height when it dies.
                local height = dead and HeightOf(e) * 0.25 or HeightOf(e)

                if room < height then
                    if dead then
                        if gibCorpses and not gibbed[e.id] and Global.Fx ~= nil then
                            gibbed[e.id] = true
                            Global.Fx.Gib(e)
                        end
                    elseif destroyDroppedItems and e:HasScriptNamed("DroppedItem") then
                        e:Destroy()
                    elseif e.monsterAI ~= nil or IsPlayer(e) then
                        squeezing = true
                        if hurt then Hurt(e) end
                    end
                end
            end
        end
    end

    return squeezing
end

-- ── Running ──

function Start()
    topHeight = Floor().ceilingHeight
    if startOnLevelStart then StartCrusher() end
end

-- The rising floor's tic: crushes while it moves, done when it stops.
local function FloorTic(hurt)
    Squeeze(hurt)
    if not sector:IsFloorMoving(floorIndex) then
        floorRising = false
        PlaySound(endSound)
    end
end

function FixedUpdate()
    local ceilingCrushing = direction ~= IDLE and not stopped
    if not ceilingCrushing and not floorRising then return end
    local dt = GameTime.fixedDeltaTime

    damageClock = damageClock + dt
    local hurt = damageClock >= damageInterval
    if hurt then damageClock = damageClock - damageInterval end

    soundClock = soundClock + dt
    if soundClock >= moveSoundInterval then
        soundClock = 0
        PlaySound(moveSound)
    end

    if floorRising then
        FloorTic(hurt and not ceilingCrushing) -- one hit per tic when both move
    end
    if not ceilingCrushing then return end

    local squeezing = Squeeze(hurt)

    if direction == DOWN and squeezing and not slowed and crushSlowdown > 1 then
        slowed = true
        Go()
        return
    end

    if sector:IsCeilingMoving(floorIndex) then return end

    -- Got there.
    PlaySound(endSound)
    if direction == DOWN then
        slowed = false
        if stayDown then
            direction = IDLE
        else
            direction = UP
            Go()
        end
    elseif loop then
        direction = DOWN
        Go()
    else
        direction = IDLE
    end
end
