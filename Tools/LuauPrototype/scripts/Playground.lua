-- Yours to change. Runs in today's Lua and in Luau, one after the other.
-- Bound in the prototype:
--   entity: id, isValid, name, transform, boxSize, HasTag(tag), Destroy()
--   entity.transform: position, scale, forward, isValid, AddPosition(v), DistanceTo(v)
--   Vector3, mathT.Vector3Normalize, mathT.DegToRad, GameTime.deltaTime,
--   Game.Raycast, RayType.Bullet, Global, and Luau's own libraries.
public number speed = 20

local frame = 0

function Start()
    print("entity", entity.id, "starts at", entity.transform.position)
end

function Update()
    frame = frame + 1
    entity.transform.position = entity.transform.position + Vector3(0, 0, 1) * speed * GameTime.deltaTime
    if frame % 100 == 0 then print("frame", frame, entity.transform.position) end
end
