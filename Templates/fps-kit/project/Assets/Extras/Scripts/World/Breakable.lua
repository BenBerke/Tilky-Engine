-- Extras/Scripts/World/Breakable.lua
--
-- ONE JOB: something that breaks when it is shot, punched, kicked or blown up. How much it
-- takes is Health on its Monster AI component, which is there only so it can be hurt.

@tooltip "Prefabs that may fall out when it breaks: one of them, at random."
public Entity[] drops = {}
@tooltip "Chance that something falls out, in percent."
public number dropChance = 100
@tooltip "Particle prefab shown when it breaks. Empty: none."
public Entity debris = nil
@tooltip "How high above its feet the debris comes from, in units."
public number debrisHeight = 24
@tooltip "Sound when it breaks."
public string sound = "Sounds/FX/kick hit.wav"
@tooltip "Lua Signal sent when it breaks. Empty: none."
public string brokenSignal = ""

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
