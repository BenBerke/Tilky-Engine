-- Gives every projectile of the benchmark its orders, as Weapon.lua would.
-- The projectiles are the `count` entities after this one.
public int count = 0
public Entity targetEntity = nil

function Start()
    Global.LaunchOrders = {}
    for i = 1, count do
        local angle = i * 2.399963
        Global.LaunchOrders[entity.id + i] = {
            owner = entity,
            target = targetEntity,
            direction = Vector3(math.sin(angle), 0, math.cos(angle)),
        }
    end
end
