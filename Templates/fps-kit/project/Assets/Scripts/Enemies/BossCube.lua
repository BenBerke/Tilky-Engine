-- Scripts/Enemies/BossCube.lua
--
-- ONE JOB: flies a Spawn Cube from a Boss Spitter to its Boss Target, straight
-- through walls as in Doom, and turns it into a monster there with a flash of
-- teleport fog. The monster goes straight after the nearest player.
--
-- The Boss Spitter leaves its orders in a shared table, because a new entity's
-- scripts don't start until the next frame:
--     Global.CubeOrders[cube.id] = { to = position, monster = prefab }
-- As in Doom, the monster doesn't add to the level's total of monsters.

public number speed = 87.5
public Entity fogPrefab = nil
public string flySound = ""
public string arriveSound = ""

local orders = nil
local hum = 0

function Start()
    orders = Global.CubeOrders and Global.CubeOrders[entity.id]
    if orders == nil then
        entity:Destroy()
        return
    end
    Global.CubeOrders[entity.id] = nil
end

local function Arrive()
    local at = orders.to
    if fogPrefab ~= nil then
        local fog = Game.CreateEntity(fogPrefab)
        if fog ~= nil then fog.transform.position = at - Vector3(0, fog.transform.scale.z * 0.5, 0) end
    end
    if arriveSound ~= "" then Audio.PlayAt(arriveSound, at) end

    local monster = Game.CreateEntity(orders.monster, at)
    if monster ~= nil then
        Global.WakeOrders = Global.WakeOrders or {}
        Global.WakeOrders[monster.id] = { target = Game.FindNearestWithTag("Player", at) }
        -- Its Count Me adds it to the total a moment from now; Doom's spawned monsters don't count.
        Game.SetVariable("TotalKills", Game.GetVariable("TotalKills") - 1)
    end
    entity:Destroy()
end

function Update()
    if orders == nil then return end

    hum = hum - GameTime.deltaTime
    if hum <= 0 then
        hum = 0.5
        if flySound ~= "" then Audio.PlayAt(flySound, entity.transform.position) end
    end

    local to = orders.to - entity.transform.position
    local step = speed * GameTime.deltaTime
    if to.length <= step then
        Arrive()
        return
    end
    entity.transform.position = entity.transform.position + mathT.Vector3Normalize(to) * step
end
