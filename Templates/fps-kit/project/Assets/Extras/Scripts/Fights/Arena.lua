-- Extras/Scripts/Fights/Arena.lua
--
-- ONE JOB: a locked fight. When the player walks into its Collider (or something calls
-- its "Start Arena" dispatch), the Doors close and the waves come, each one when the last
-- is dead. After the last wave the doors open again and it sends a Lua Signal.
--
-- Fill the waves with enemy prefabs from Prefabs/Enemies. An empty wave is skipped.

@tooltip "Enemy prefabs of the first wave, one row per monster. Empty: the wave is skipped."
public Entity[] wave1 = {}
@tooltip "Enemy prefabs of the second wave. It comes when the wave before it is dead. Empty: skipped."
public Entity[] wave2 = {}
@tooltip "Enemy prefabs of the third wave. It comes when the wave before it is dead. Empty: skipped."
public Entity[] wave3 = {}
@tooltip "Enemy prefabs of the fourth wave. It comes when the wave before it is dead. Empty: skipped."
public Entity[] wave4 = {}
@tooltip "Enemy prefabs of the fifth wave. It comes when the wave before it is dead. Empty: skipped."
public Entity[] wave5 = {}

@tooltip "Open doorways that shut like doors when the fight starts, and open again after the last wave."
public Sector[] doors = {}
@tooltip "How fast the doors move, in units per second."
public number doorSpeed = 280
@tooltip "Where the monsters appear. Empty: around the middle, Spawn Radius away."
public Entity[] spawnPoints = {}
@tooltip "How far from the middle the monsters appear, in units. Only used without Spawn Points."
public number spawnRadius = 256
@tooltip "Seconds between two monsters of a wave."
public number spawnDelay = 0.35
@tooltip "Seconds before each wave."
public number waveDelay = 2
@tooltip "The last wave's first monster gets a health bar at the top of the screen."
public bool lastWaveIsBoss = false
@tooltip "Prefab of the effect the monsters appear in. Empty: none."
public Entity fog = nil
@tooltip "Lua Signal sent when the last wave is dead."
public string finishedSignal = "Arena Finished"
@tooltip "Sound the doors make. Empty: silent."
public string doorSound = "Sounds/World/fast door close.wav"

local state = "waiting"                  -- waiting, pause, spawning, fighting, finished
local waves = {}
local wave = 0
local queue = {}
local alive = {}
local timer = 0
local openHeights = {}
local label = nil
local labelLeft = 0
local spot = 0

local function Say(text)
    if label ~= nil and label.isValid then label:Destroy() end
    label = Screen.Text("Arena Text", 0.2, 0.2, 0.8, 0.28, text, 56, Screen.YELLOW, 22, UITextAlignX.Center)
    label.uiText.shadow = true
    labelLeft = 2
end

local function MoveDoors(close)
    for i, door in ipairs(doors) do
        if door ~= nil and door.isValid then
            local floor = door:GetFloor(1)
            if close then openHeights[i] = floor.ceilingHeight end
            local height = close and floor.floorHeight or openHeights[i]
            if height ~= nil then door:MoveCeilingTo(1, height, doorSpeed) end
        end
    end
    if #doors > 0 and doorSound ~= "" then Audio.Play2D(doorSound) end
end

-- A free place for something this wide: a spawn point, or round the middle.
local function FindSpot(prefab)
    local radius, height = math.max(16, Doom.RadiusOf(prefab)), math.max(56, Doom.HeightOf(prefab))
    local middle = entity.transform.position
    local tries = #spawnPoints > 0 and #spawnPoints or 16
    local fallback = nil
    for _ = 1, tries do
        spot += 1
        local at = nil
        if #spawnPoints > 0 then
            local point = spawnPoints[(spot - 1) % #spawnPoints + 1]
            at = point ~= nil and point.isValid and point.transform.position or nil
        else
            -- 5 / 16 of a turn each time, so they come from all sides.
            local turn = spot * 5 / 16 * math.pi * 2
            at = middle + Vector3(math.sin(turn), 0, math.cos(turn)) * spawnRadius
            -- Not behind a wall, nor half inside one.
            local reach = (at - middle).normalized * (radius + 8)
            if not Game.LineOfSight(middle + Vector3(0, 32, 0), at + reach + Vector3(0, 32, 0)) then at = nil end
        end
        if at ~= nil then
            local sector = Game.GetSectorAt(at)
            if sector ~= nil then at = Vector3(at.x, sector:GetFloorHeightAt(at), at.z) end
            fallback = fallback or at
            if not Doom.IsBlocked(at, radius, height, radius + 96, entity) then return at end
        end
    end
    return fallback or middle
end

local function SpawnOne()
    local prefab = table.remove(queue, 1)
    local at = FindSpot(prefab)
    local yaw = 0
    local player = Screen.Player()
    if player ~= nil then
        local p = player.transform.position
        yaw = Doom.YawOf(p.x - at.x, p.z - at.z)
    end
    local monster = Game.CreateEntity(prefab, at, mathT.QuaternionFromEuler(0, yaw, 0))
    Spawn.Give(monster, { why = "wake" })
    if fog ~= nil then Game.CreateEntity(fog, at) end
    table.insert(alive, monster)
    if lastWaveIsBoss and wave == #waves and #alive == 1 then
        local bar = entity:GetScript("BossBar")
        if bar.isValid then bar:Watch(monster) end
    end
end

local function NextWave()
    wave += 1
    if wave > #waves then
        state = "finished"
        MoveDoors(false)
        Say("Arena clear!")
        Audio.Play2D("Sounds/Items/powerup pickup.wav")
        if finishedSignal ~= "" then Game.Signal(finishedSignal, entity) end
        return
    end
    state = "pause"
    timer = waveDelay
    alive = {}
    queue = {}
    for _, prefab in ipairs(waves[wave]) do
        if prefab ~= nil then table.insert(queue, prefab) end
    end
    Say(wave == #waves and "Last wave" or "Wave " .. wave .. " of " .. #waves)
end

public function StartArena()
    if state ~= "waiting" then return end
    waves = {}
    for _, list in ipairs({ wave1, wave2, wave3, wave4, wave5 }) do
        if #list > 0 then table.insert(waves, list) end
    end
    if #waves == 0 then
        Debug.LogWarning("Arena on " .. entity.name .. ": every wave is empty")
        return
    end
    MoveDoors(true)
    NextWave()
end

function OnTriggerEnter(other)
    if other.hasPlayerController then StartArena() end
end

function Update()
    local dt = GameTime.deltaTime
    if label ~= nil then
        labelLeft -= dt
        if labelLeft <= 0 then
            if label.isValid then label:Destroy() end
            label = nil
        end
    end
    if state == "waiting" or state == "finished" then return end

    timer -= dt
    if state == "pause" then
        if timer <= 0 then state = "spawning" end
    elseif state == "spawning" then
        if #queue == 0 then
            state = "fighting"
        elseif timer <= 0 then
            SpawnOne()
            timer = spawnDelay
        end
    elseif timer <= 0 then
        timer = 0.25
        for _, monster in ipairs(alive) do
            if monster.isValid and monster.monsterAI ~= nil and monster.monsterAI.state ~= MonsterAIState.Dead then return end
        end
        NextWave()
    end
end
