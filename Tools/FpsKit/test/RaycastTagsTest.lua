-- Test only, never shipped: requiredTags and ignoredTags of Game.Raycast, Game.Raycast2D and Camera:Raycast.
-- Run: playtest <project.tilky> "Blank Base Level" <outDir> 200 --lua RaycastTagsTest
-- Prints "RAYTAGS <check> PASS|FAIL ..." lines; the last is "RAYTAGS done N/M".

local passed, total = 0, 0

local function check(name: string, ok: any, detail: any?)
    total += 1
    if ok then passed += 1 end
    Debug.LogWarning(`RAYTAGS {name} {if ok then "PASS" else "FAIL"} {tostring(detail)}`)
end

local function Target(name: string, at, tags: { string })
    local target = Game.CreateEntity(false, at)
    target.name = name
    target.transform.scale = Vector3(0.1, 0.1, 0.1)
    target:AddComponent(Component.Collider)
    for _, tag in tags do target:AddTag(tag) end
    return target
end

local function Run()
    local eye = entity.camera:GetEyePosition()
    local yaw = math.rad(entity.camera.yaw)
    entity.camera.pitch = 0
    local forward = Vector3(math.sin(yaw), 0, math.cos(yaw))
    local low = Vector3(0, 3, 0)

    -- In a row in front of the eye, nearest first.
    Target("Plain", eye + forward * 24 - low, {})
    Target("Enemy", eye + forward * 34 - low, { "Enemy" })
    Target("Both", eye + forward * 44 - low, { "Enemy", "Pickup" })

    local rays = {
        ["Raycast"] = function(collider, required, ignored)
            return Game.Raycast(eye, forward, 60, entity.id, collider, nil, required, ignored)
        end,
        ["Raycast2D"] = function(collider, required, ignored)
            return Game.Raycast2D(eye, forward, 60, entity.id, collider, nil, required, ignored)
        end,
        ["Camera"] = function(collider, required, ignored)
            return entity.camera:Raycast(60, collider, nil, required, ignored)
        end,
    }

    for name, ray in rays do
        for _, collider in { true, false } do
            local function expect(what: string, wanted: string, required, ignored)
                local hit = ray(collider, required, ignored)
                local got = if hit ~= nil and hit.entity ~= nil then hit.entity.name else "none"
                check(`{name} {if collider then "collider" else "box"}: {what}`, got == wanted, got)
            end

            expect("no lists", "Plain")
            expect("empty lists", "Plain", {}, {})
            expect("required", "Enemy", { "Enemy" })
            expect("required, all of them", "Both", { "Enemy", "Pickup" })
            expect("ignored", "Plain", nil, { "Enemy" })
            expect("required and ignored", "Enemy", { "Enemy" }, { "Pickup" })
            expect("ignored, any of them", "none", { "Pickup" }, { "Bleeds", "Enemy" })
            expect("in both lists", "none", { "Enemy" }, { "Enemy" })
            expect("unknown required", "none", { "No Such Tag" })
            expect("unknown ignored", "Plain", nil, { "No Such Tag" })
        end

        for what, wrong in { ["a string"] = "Enemy", ["a number in the list"] = { 5 }, ["names as keys"] = { Enemy = true } } do
            local ok, message = pcall(ray, true, wrong)
            check(`{name}: {what} is an error`, not ok and string.find(tostring(message), "list of strings expected", 1, true) ~= nil, message)
        end
    end

    -- Without the new arguments, and walls still stop a filtered ray.
    local hit = Game.Raycast(eye, forward, 60, entity.id, true)
    check("old call", hit ~= nil and hit.entity ~= nil and hit.entity.name == "Plain")
    hit = Game.Raycast(eye, Vector3(0, -1, 0), 5000, entity.id, true, RayType.General, { "Enemy" })
    check("floor still hit", hit ~= nil and hit.type == "SectorFloor", hit and hit.type)
end

function Start()
    Invoke(function()
        local ok, message = pcall(Run)
        if not ok then check("stopped", false, message) end
        Debug.LogWarning(`RAYTAGS done {passed}/{total}`)
    end, 0.2)
end
