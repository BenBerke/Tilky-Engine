# 17 - Level Flow

Scripts that tie a level together: getting from A to B, saving progress, and unlocking the exit.
They communicate through the shared `Global` table, as described in
[05_doors.md](05_doors.md#switch-and-channel-door).

---

## Teleporter

**Attach to:** a pad Entity. Set `destination` to another Entity, either a plain marker or
another teleporter for a two-way pair.

```lua
-- Scripts/Flow/Teleporter.lua (entity script)
public Entity player = nil
public Entity destination = nil
public number radius = 32

local function Teleport()
    -- Positions are measured at the feet, so the player lands where the destination stands.
    local d = destination.transform.position
    player.transform.position = Vector3(d.x, d.y, d.z)

    local rb = player.rigidbody
    if rb ~= nil then rb.velocity = Vector3(0, 0, 0) end

    -- Tell the pad we arrived at not to send us straight back.
    Global.teleportArrival = destination.id
end

function Update()
    if player == nil or destination == nil or not player.isValid or not destination.isValid then return end

    local p = player.transform.position
    local me = entity.transform.position
    local dx, dz = p.x - me.x, p.z - me.z
    local inside = math.sqrt(dx * dx + dz * dz) <= radius

    -- We are the pad the player just arrived at: stay quiet until they step off it.
    if Global.teleportArrival == entity.id then
        if not inside then Global.teleportArrival = nil end
        return
    end

    if inside then Teleport() end
end
```

**Notes**

- Without the `teleportArrival` handshake, two linked pads would bounce the player between them
  forever.
- The destination's `y` is used as-is, so put the marker on the floor you want the player to
  arrive on.

---

## Checkpoints and a kill plane

Two scripts. Touching a **checkpoint** remembers where the player was. The **kill plane** puts the
player back at the last checkpoint (or where they started) if they fall out of the world.

### Checkpoint

**Attach to:** a marker Entity.

```lua
-- Scripts/Flow/Checkpoint.lua (entity script)
public Entity player = nil
public number radius = 48

local reached = false

function Update()
    if reached or player == nil or not player.isValid then return end

    local p = player.transform.position
    local me = entity.transform.position
    local dx, dz = p.x - me.x, p.z - me.z

    if math.sqrt(dx * dx + dz * dz) <= radius then
        reached = true
        Global.checkpoint = p   -- the player's own position, so respawn heights are consistent
        Debug.Print("Checkpoint reached")
    end
end
```

### Kill plane

**Attach to:** the player.

```lua
-- Scripts/Flow/KillPlane.lua (entity script)
public number killHeight = -1000

local transform, rb
local startPosition

function Start()
    transform = entity.transform
    rb = entity.rigidbody
    startPosition = transform.position
end

function Update()
    if transform.position.y >= killHeight then return end

    transform.position = Global.checkpoint or startPosition
    if rb ~= nil then rb.velocity = Vector3(0, 0, 0) end

    Debug.Print("You fell out of the world")
end
```

---

## Kill counter that unlocks the exit

Enemies report their deaths to a counter, and the counter turns on a channel when enough have
fallen. Any [ChannelDoor](05_doors.md#switch-and-channel-door) on that channel then opens.

### The counter

**Attach to:** a manager Entity.

```lua
-- Scripts/Flow/KillCounter.lua (entity script)
public int killsRequired = 3
public string channel = "exit"

-- Called by an enemy's Health script (its "Death Listener" field points at this script).
public function OnEnemyDied(who)
    Global.kills = (Global.kills or 0) + 1
    Debug.Print(who.name .. " down (" .. Global.kills .. "/" .. killsRequired .. ")")

    if Global.kills >= killsRequired then
        Global.channels = Global.channels or {}
        Global.channels[channel] = true
        Debug.Print("The way out is open")
    end
end
```

**Setup:** on every enemy's `Health` script, drag the manager's `KillCounter` script into the
**Death Listener** field ([10_health_and_damage.md](10_health_and_damage.md)).

---

## Level exit

**Attach to:** an exit marker Entity.

Loads another level when the player reaches it. It can also require a channel to be on first, for
example the `exit` channel the kill counter above turns on.

`Game.LoadLevel` switches at the end of the frame, so the script stops checking once it has asked
(`loading`). The `Global` table carries over to the next level, and so do
entities with **Persist Between Levels** ticked. See
[Game.LoadLevel](../wiki/Game.md#loadlevel).

```lua
-- Scripts/Flow/LevelExit.lua (entity script)
public Entity player = nil
public string nextLevel = ""
public string requiredChannel = ""
public number radius = 48

local loading = false

function Update()
    if loading or player == nil or not player.isValid or nextLevel == "" then return end

    if requiredChannel ~= "" then
        local unlocked = Global.channels ~= nil and Global.channels[requiredChannel] == true
        if not unlocked then return end
    end

    local p = player.transform.position
    local me = entity.transform.position
    local dx, dz = p.x - me.x, p.z - me.z

    if math.sqrt(dx * dx + dz * dz) <= radius then
        loading = true
        Debug.Print("Loading " .. nextLevel .. "...")
        Game.LoadLevel(nextLevel)
    end
end
```
