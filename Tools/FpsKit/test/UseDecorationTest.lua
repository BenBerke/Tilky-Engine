-- Test only, never shipped: the Use key reaches a switch through a Ray Ignore thing in
-- front of it (QuickActions.lua UseThroughThings), and still not through an Explosive Barrel.
-- The things come from PT_PLACE (they start away from the switch):
-- PT_PLACE="Prefabs/Decorations/Dead Player.prefab@0,30;Prefabs/Decorations/Dead Zombie.prefab@0,30;Prefabs/Decorations/Impaled.prefab@0,30;Prefabs/Decorations/Short Red Torch.prefab@0,30;Prefabs/Hazards/Explosive Barrel.prefab@0,30"
-- Run: playtest <project.tilky> "Level 2 - Keys" <outDir> 3000 --lua UseDecorationTest
-- Prints "UDTEST <check> PASS|FAIL ..." lines; the last one is "UDTEST done <passed>/<total>".

local CASES = {
    { name = "Dead Player", through = true },
    { name = "Dead Zombie", through = true },
    { name = "Impaled", through = true },
    { name = "Short Red Torch", through = true },
    { name = "Explosive Barrel", through = false },
}

local req, switch, thing, spot, off
local time, phase, index = 0, "setup", 1
local passed, total = 0, 0

local function log(text) Debug.LogWarning("UDTEST " .. text) end

local function check(name, ok, detail)
    total = total + 1
    if ok then passed = passed + 1 end
    log(name .. (ok and " PASS " or " FAIL ") .. tostring(detail or ""))
end

local function IsOn() return string.find(switch.sprite.northTextureFileName, " On.png", 1, true) ~= nil end

local function Aim()
    local eye = entity.camera:GetEyePosition()
    local yaw, pitch = math.rad(entity.camera.yaw), math.rad(entity.camera.pitch)
    return eye, Vector3(math.sin(yaw) * math.cos(pitch), math.sin(pitch), math.cos(yaw) * math.cos(pitch))
end

local function FirstHit()
    local eye, direction = Aim()
    local hit = Game.Raycast(eye, direction, 64, entity.id, false, RayType.General)
    return hit and hit.entity
end

-- In front of the switch, looking down at its lower part, so low things are in the way.
local function StandBefore()
    local s = switch.transform.position
    for _, d in ipairs({ { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } }) do
        local p = Vector3(s.x + d[1] * 50, s.y, s.z + d[2] * 50)
        local sector = Game.GetSectorAt(p)
        if sector ~= nil then
            entity.transform.position = Vector3(p.x, sector:GetFloorHeightAt(p, sector:GetFloorIndexAt(p)), p.z)
            entity.rigidbody:Stop()
            entity.camera.yaw = math.deg(math.atan2(-d[1], -d[2]))
            entity.camera.pitch = -35
            local first = FirstHit()
            if first ~= nil and first.id == switch.id then return true end
        end
    end
    return false
end

function Start()
    req = Game.CreateEntity()
    req.transform.position = Vector3(0, -20000, 0)
    Game.SetVariable("Health", 100000)
end

function Update()
    time = time + GameTime.deltaTime
    local keys = ""
    local case = CASES[index]

    if phase == "setup" and time > 0.5 then
        for _, e in ipairs(Game.FindEntitiesWithTag("Enemy")) do e:Destroy() end
        for _, e in ipairs(Game.GetEntities()) do
            if e.sprite ~= nil and string.find(e.sprite.northTextureFileName, "Panel Lever Off.png", 1, true) then switch = e end
        end
        off = switch.sprite.northTextureFileName
        check("can stand before the switch", StandBefore())
        phase, time = "place", 0
    elseif phase == "place" and time > 0.3 then
        for slot = 0, 7 do switch.sprite:SetTextureFileName(slot, off) end
        local s, p = switch.transform.position, entity.transform.position
        -- A wall beside the switch may have moved the player, so aim from where they are.
        entity.camera.yaw = math.deg(math.atan2(s.x - p.x, s.z - p.z))
        thing = Game.FindEntity(case.name)
        -- Not nearer the player: a solid one would push the player out of reach.
        thing.transform.position = Vector3(p.x + (s.x - p.x) * 0.75, p.y, p.z + (s.z - p.z) * 0.75)
        phase, time = "look", 0
    elseif phase == "look" and time > 0.5 then
        local first = FirstHit()
        check(case.name .. ": in the way, switch off", first ~= nil and first.id == thing.id and not IsOn(),
            (first and first.name or "nothing") .. ", switch " .. switch.transform:DistanceTo2D(entity) .. " away")
        spot = thing.transform.position
        phase, time = "press", 0
    elseif phase == "press" then
        if time > 0.1 and time < 0.14 then keys = "E" end
        if time > 0.8 then
            check(case.name .. (case.through and ": switch on through it" or ": still blocks"), IsOn() == case.through)
            check(case.name .. ": still where it was", mathT.Vector3Distance(thing.transform.position, spot) < 0.01)
            thing:Destroy()
            StandBefore()
            index = index + 1
            phase, time = CASES[index] and "place" or "end", 0
        end
    elseif phase == "end" then
        log("done " .. passed .. "/" .. total)
        req.name = "BOT:|DONE"
        phase = "over"
    end

    if phase ~= "over" then req.name = "BOT:" .. keys .. "|" end
end
