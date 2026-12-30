-- Extras/Scripts/World/AutomaticDoor.lua
--
-- ONE JOB: a door that opens by itself when the player comes near, and shuts behind them.
-- Draw the door as a closed sector (its ceiling on its floor) and put this prefab inside it.
-- Its Collider is how near.

@tooltip "The sector that opens. Empty: the sector this stands in."
public Sector door = nil
@tooltip "How fast the door moves, in units per second."
public number speed = 280
@tooltip "Seconds it stays open after everyone left."
public number stayOpen = 1.5
@tooltip "Sound when it opens."
public string openSound = "Sounds/World/fast door open.wav"
@tooltip "Sound when it shuts."
public string closeSound = "Sounds/World/fast door close.wav"

local open = false
local left = 0
local shut = 0

local function Find()
    if door == nil then door = Game.GetSectorAt(entity.transform.position) end
    return door
end

function OnTrigger(other)
    if not other.hasPlayerController or Find() == nil then return end
    left = stayOpen
    if open then return end
    open = true
    -- As Doom's doors: up to 4 below the lowest ceiling beside it.
    local height = math.huge
    for i = 1, door.neighborCount do height = math.min(height, door:GetNeighbor(i):GetFloor(1).ceilingHeight) end
    shut = door:GetFloor(1).floorHeight
    door:MoveCeilingTo(1, height - 4, speed)
    if openSound ~= "" then Audio.PlayAt(openSound, entity.transform.position) end
end

function Update()
    if not open then return end
    left -= GameTime.deltaTime
    if left > 0 or door:CountEntities() > 1 then return end -- never on somebody. This is one of them
    open = false
    door:MoveCeilingTo(1, shut, speed)
    if closeSound ~= "" then Audio.PlayAt(closeSound, entity.transform.position) end
end
