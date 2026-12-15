-- Test only, never shipped: a barrel's blast shoves away from the blast, not from the
-- player (ApplyDamage's `from`), and a killing blow slides the body (Corpse.lua's Slide).
-- Run: PT_PLACE="Prefabs/Enemies/Serpentipede.prefab@120,150;Prefabs/Enemies/Serpentipede.prefab@200,300;Prefabs/Hazards/Explosive Barrel.prefab@160,150"
--      playtest <project.tilky> "Blank Base Level" <outDir> 150 --lua BlastPushTest
-- (Spots such as -200,300 are off the map in Blank Base Level.) Last line "PUSHTEST done N/M".
local frame = 0
local A, B = nil, nil
local startA, startB = nil, nil
local results = {}

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("PUSHTEST " .. table.concat(parts, " "))
end
local function check(name, ok, detail)
    results[#results + 1] = ok
    log(name, ok and "PASS" or "FAIL", detail or "")
end

function Update()
    frame = frame + 1
    if frame == 2 then
        Global.GodMode = true
        local imps = {}
        for _, m in pairs(Global.DoomMonsters or {}) do
            if m.kind == "Imp" and m.entity.isValid then imps[#imps + 1] = m.entity end
        end
        table.sort(imps, function(a, b) return a.transform.position.x < b.transform.position.x end)
        log("imps", #imps)
        A, B = imps[1], imps[2]
    end
    if frame == 30 and A ~= nil then
        startA, startB = A.transform.position, B.transform.position
        -- The barrel PT_PLACE put 40 units to A's +X side is shot from the player (far off in -Z).
        local barrel = nil
        for _, e in ipairs(Game.GetEntities()) do
            if e.name == "Explosive Barrel" then barrel = e end
        end
        log("barrel", barrel ~= nil)
        if barrel ~= nil then Global.ApplyDamage(barrel, 100, entity) end
        -- B is killed by one hit from the player.
        Global.ApplyDamage(B, 100, entity)
    end
    if frame > 30 and frame < 70 and A ~= nil and frame % 4 == 0 then
        local p = A.transform.position
        local cs = Global.CorpseSlides and Global.CorpseSlides[A.id]
        log("f", frame, "A", p.x, p.y, p.z, "hp", A.monsterAI.health, "sector", Game.GetSectorAt(p) ~= nil,
            "slide", cs and (cs.x .. "," .. cs.z) or "-", "vel", A.rigidbody.velocity.x, A.rigidbody.velocity.z)
    end
    if frame == 70 and A ~= nil then
        local p = A.transform.position
        log("A health", A.monsterAI.health, "dx", p.x - startA.x, "dz", p.z - startA.z)
    end
    if frame == 90 and A ~= nil then
        local pa, pb = A.transform.position, B.transform.position
        local ax, az = pa.x - startA.x, pa.z - startA.z
        local bz = pb.z - startB.z
        log("A moved", ax, az, "B moved", pb.x - startB.x, bz, "B dead", B.monsterAI.state == MonsterAIState.Dead)
        check("blast shoves away from the blast (-X)", ax < -15 and math.abs(az) < math.abs(ax), ax .. "," .. az)
        check("killing blow slides the body away", B.monsterAI.state == MonsterAIState.Dead and bz > 30, bz)
        local n = 0
        for _, ok in ipairs(results) do if ok then n = n + 1 end end
        log("done", n .. "/" .. #results)
    end
end
