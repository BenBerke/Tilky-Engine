-- Extras/Scripts/World/Breakable.lua
--
-- ONE JOB: something that breaks when it is shot, punched, kicked or blown up. How much it
-- takes is Health on its Monster AI component, which is there only so it can be hurt.

public Entity[] drops = {}               -- prefabs that may fall out. One of them, at random
public number dropChance = 100           -- percent
public Entity debris = nil               -- a particle prefab
public number debrisHeight = 24
public string sound = "Sounds/FX/kick hit.wav"
public string brokenSignal = ""          -- a Lua Signal sent when it breaks

-- The Monster Died event calls this.
public function Break()
    local at = entity.transform.position
    if debris ~= nil then Game.EmitParticles(debris, at + Vector3(0, debrisHeight, 0), Vector3(0, 1, 0)) end
    if sound ~= "" then Audio.PlayAt(sound, at) end
    if #drops > 0 and mathT.RandomF(0, 100) < dropChance then
        local drop = drops[math.random(1, #drops)]
        if drop ~= nil then Game.CreateEntity(drop, at) end
    end
    if brokenSignal ~= "" then Game.Signal(brokenSignal, entity) end
    entity:Destroy()
end
