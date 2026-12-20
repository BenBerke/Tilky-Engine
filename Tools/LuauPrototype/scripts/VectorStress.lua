-- 20000 particles' worth of Vector3 maths a frame. Compare the times.
local COUNT = 20000

function Update()
    local position, velocity = Vector3(0, 0, 0), Vector3(1, 2, 3)
    local gravity = Vector3(0, -9.8, 0)
    local dt = GameTime.deltaTime
    for i = 1, COUNT do
        velocity = velocity + gravity * dt
        position = position + velocity * dt
        if position.y < 0 then velocity = Vector3(velocity.x, -velocity.y, velocity.z) * 0.9 end
    end
    Global.result = position
end
