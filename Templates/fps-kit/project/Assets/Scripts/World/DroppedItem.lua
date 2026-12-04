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

public bool backToFloor = true

local GRAVITY = 1           -- units per tic, per tic
local FRICTION = 0.90625    -- Doom's FRICTION (0xE800 / 0x10000)
local STOPSPEED = 1 / 16    -- Doom's STOPSPEED: slower than this stops
local MAXSTEP = 24          -- the highest step it can slide up, as in P_TryMove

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
    velocityX = Random2() / 256
    velocityZ = Random2() / 256
    velocityY = 5 + math.random(0, 255) / 64
end

function FixedUpdate()
    local p = entity.transform.position

    -- Sideways (Doom's P_XYMovement): stop at walls and at steps too high to slide up.
    if velocityX ~= 0 or velocityZ ~= 0 then
        local to = Vector3(p.x + velocityX, p.y, p.z + velocityZ)
        local floorThere = FloorAt(to)
        local lift = Vector3(0, 4, 0)
        if floorThere == nil or floorThere > p.y + MAXSTEP or not Game.LineOfSight(p + lift, to + lift) then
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
        local height = entity.transform.scale.z
        if p.y + height > ceiling then
            p = Vector3(p.x, ceiling - height, p.z)
            if velocityY > 0 then velocityY = 0 end
        end
        if p.y <= floor then
            p = Vector3(p.x, floor, p.z)
            velocityY = 0
            landed = true
        else
            velocityY = velocityY - GRAVITY
        end
    else
        -- On the floor: friction.
        velocityX = velocityX * FRICTION
        velocityZ = velocityZ * FRICTION
        if math.abs(velocityX) < STOPSPEED and math.abs(velocityZ) < STOPSPEED then
            velocityX, velocityZ = 0, 0
        end
    end
    entity.transform.position = p

    if landed and velocityX == 0 and velocityZ == 0 then
        if backToFloor then entity.transform.heightMode = HeightMode.Floor end
        entity:GetScript("DroppedItem").enabled = false -- done
    end
end
