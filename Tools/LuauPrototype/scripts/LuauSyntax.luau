-- Syntax Lua 5.4 doesn't have, so this only runs in Luau. Types are accepted
-- but NOT checked: the type checker isn't in the prototype.
type Waypoint = { at: Vector3, wait: number }

local start: Vector3 = entity.transform.position
local route: { Waypoint } = {
    { at = start + Vector3(20, 0, 0), wait = 0.5 },
    { at = start, wait = 0.25 },
}
local index: number, waiting: number = 1, 0

local function step(from: Vector3, to: Vector3, most: number): Vector3
    local way = to - from
    return if way.length <= most then to else from + way.normalized * most
end

function Update()
    local dt = GameTime.deltaTime
    if waiting > 0 then
        waiting -= dt
        return
    end
    local goal = route[index]
    entity.transform.position = step(entity.transform.position, goal.at, 30 * dt)
    if entity.transform.position == goal.at then
        print(`reached waypoint {index}, waiting {goal.wait}s`)
        waiting = goal.wait
        index = index % #route + 1
    end
end
