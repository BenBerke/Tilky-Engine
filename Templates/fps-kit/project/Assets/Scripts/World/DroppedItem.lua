-- Scripts/World/DroppedItem.lua
--
-- ONE JOB: an item a monster drops hops up and falls back down.
--
-- This is the toss the ZDoom family of source ports gives dropped items (P_TossItem):
-- straight up at 5 to 9 units a tic, a nudge of up to 1 unit a tic sideways, then
-- Doom's gravity (1 unit a tic, every tic) brings it down. On the floor, Doom's
-- friction slows the nudge to a stop. (The original Doom just put the item on the
-- floor.)
--
-- DoomMonster.lua adds this script to what it drops. FixedUpdate runs 35 times a
-- second in this project, so each call is one Doom tic. While it flies, the item's
-- Height Mode is Free; once it has landed and stopped, it goes back to Floor (or
-- stays Free, with Back To Floor off).

@tooltip "Its Height Mode goes back to Floor once it has landed and stopped. Off: it stays Free."
public bool backToFloor = true
-- The toss. DoomMonster.lua sets these from its own Drop fields when it adds this script.
@tooltip "The least speed it hops up with, in units per tic (35 tics are a second). A monster's drop uses the monster's Drop Toss Up."
public number tossUp = 5
@tooltip "Up to this much is added to Toss Up, at random."
public number tossUpRandom = 4
@tooltip "It also moves sideways at up to this speed, in units per tic."
public number tossSideways = 1

-- Doom's physics, per tic.
@tooltip "Upward speed it loses each tic, in units per tic. Doom: 1."
public number gravity = 1
@tooltip "How much of its sideways speed it keeps each tic on the floor, 0 to 1. Doom: 0.90625."
public number friction = 0.90625
@tooltip "Slower than this on the floor, it stops. In units per tic. Doom: 0.0625."
public number stopSpeed = 0.0625
@tooltip "The highest step it can slide up, in units. Doom: 24."
public number maxStep = 24

local velocityX, velocityZ, velocityY = 0, 0, 0
local landed = false

-- ZDoom's Random2(): -255 to 255, more often near 0.
local function Random2() return math.random(0, 255) - math.random(0, 255) end

local function FloorAt(p)
    local sector = Game.GetSectorAt(p)
    if sector == nil then return nil end
    local floor = sector:GetFloorIndexAt(p)
    return sector:GetFloorHeightAt(p, floor), sector:GetCeilingHeightAt(p, floor)
end

function Start()
    entity.transform.heightMode = HeightMode.Free
    velocityX = Random2() / 256 * tossSideways
    velocityZ = Random2() / 256 * tossSideways
    velocityY = tossUp + math.random(0, 255) / 256 * tossUpRandom
end

function FixedUpdate()
    local p = entity.transform.position

    -- Sideways (Doom's P_XYMovement): stop at walls and at steps too high to slide up.
    if velocityX ~= 0 or velocityZ ~= 0 then
        local to = Vector3(p.x + velocityX, p.y, p.z + velocityZ)
        local floorThere = FloorAt(to)
        local lift = Vector3(0, 4, 0)
        if floorThere == nil or floorThere > p.y + maxStep or not Game.LineOfSight(p + lift, to + lift) then
            velocityX, velocityZ = 0, 0
        else
            p = to
        end
    end

    -- Up and down (Doom's P_ZMovement).
    local floor, ceiling = FloorAt(p)
    if floor == nil then floor, ceiling = p.y, p.y + 1000000 end
    if not landed then
        p = Vector3(p.x, p.y + velocityY, p.z)
        local height = entity.boxSize.y
        if p.y + height > ceiling then
            p = Vector3(p.x, ceiling - height, p.z)
            if velocityY > 0 then velocityY = 0 end
        end
        if p.y <= floor then
            p = Vector3(p.x, floor, p.z)
            velocityY = 0
            landed = true
        else
            velocityY = velocityY - gravity
        end
    else
        -- On the floor: friction.
        velocityX = velocityX * friction
        velocityZ = velocityZ * friction
        if math.abs(velocityX) < stopSpeed and math.abs(velocityZ) < stopSpeed then
            velocityX, velocityZ = 0, 0
        end
    end
    entity.transform.position = p

    if landed and velocityX == 0 and velocityZ == 0 then
        if backToFloor then entity.transform.heightMode = HeightMode.Floor end
        entity:GetScript("DroppedItem").enabled = false -- done
    end
end
