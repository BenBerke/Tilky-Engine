-- Scripts/Enemies/BossCube.lua
--
-- ONE JOB: flies a Spawn Cube from a Boss Spitter to its Boss Target, straight
-- through walls as in Doom, and turns it into a monster there with a flash of
-- teleport fog. The monster goes straight after the nearest player.
--
-- The Boss Spitter leaves its orders with it (see Combat/Spawn.lua):
--     Spawn.Give(cube, { to = position, monster = prefab })
-- As in Doom, the monster doesn't add to the level's total of monsters.

@tooltip "How fast the cube flies, in units per second."
public number speed = 350
@tooltip "Prefab of the flash the monster appears in."
public Entity fogPrefab = nil
@tooltip "Sound when the cube sets off. Empty: silent."
public string flySound = ""
@tooltip "Sound when the monster appears. Empty: silent."
public string arriveSound = ""

local orders = nil
local hum = 0

function Start()
    orders = Spawn.Take(entity)
    if orders == nil then entity:Destroy() end
end

local function Arrive()
    local at = orders.to
    if fogPrefab ~= nil then
        local fog = Game.CreateEntity(fogPrefab)
        if fog ~= nil then fog.transform.position = at - Vector3(0, fog.boxSize.y * 0.5, 0) end
    end
    if arriveSound ~= "" then Audio.PlayAt(arriveSound, at) end

    local monster = Game.CreateEntity(orders.monster, at)
    if monster ~= nil then
        Spawn.Give(monster, { why = "wake" })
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
