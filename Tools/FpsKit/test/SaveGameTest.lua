-- Test only, never shipped: Game.SaveGame / Game.LoadGame round trip.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 900 --lua SaveGameTest
-- Saves, changes everything it saved, loads, and checks it all came back:
-- variables, the player's place, this script's locals and Global (shared
-- table identity too), an Invoke, a spawned and a destroyed entity, and
-- OnSaveGame's data. Then saves again into "sgt2" for the harness to compare.
-- Prints "SAVETEST <check> PASS|FAIL ..." lines; the last is "SAVETEST done N/M".

local tic = 0
local phase = "start"
local results = {}
local counter = 0
local shared = nil
local savedPos = nil
local savedCount = 0
local pinged = 0
local pingHandle = nil

-- Never assigned again, so Luau gives every function its own copy of these.
local kept = { n = 0 }
local stamp = math.random()
local actions = {
    Bump = function() kept.n = kept.n + 1 end,
    Stamp = function() return stamp end,
}

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("SAVETEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    results[#results + 1] = ok and true or false
    log(name, ok and "PASS" or "FAIL", detail or "")
end

function Ping()
    pinged = pinged + 1
end

function OnSaveGame(data)
    data.marker = "hi"
    data.self = entity
end

function OnLoadGame(data)
    phase = "check"
    check("on load data", data.marker == "hi" and data.self ~= nil and data.self.id == entity.id, tostring(data.marker))
end

function Update()
    tic = tic + 1

    if phase == "start" and tic == 40 then
        Game.SetVariable("Health", 57)
        Game.SetVariable("Bullets", 123)
        counter = 5
        shared = { a = 1, list = { 1, 2, 3 }, v = Vector3(1, 2, 3) }
        Global.SaveTestShared = shared
        Global.SaveTestStamp = stamp
        kept.n = 7
        pingHandle = Invoke(Ping, 2)

        local spawned = Game.CreateEntity(false, Vector3(0, 0, 0))
        spawned.name = "SaveTestSpawned"

        -- Something the level had, gone before the save.
        local victim = nil
        for _, e in ipairs(Game.GetEntities()) do
            if e.id ~= entity.id and e.name ~= "SaveTestSpawned" and e:HasTag("Pickup") then victim = e break end
        end
        if victim ~= nil then
            Global.SaveTestVictim = victim.id
            victim:Destroy()
        end

        savedPos = entity.transform.position
        phase = "save"
    elseif phase == "save" then
        -- A frame after the destroy, so it is gone.
        savedCount = #Game.GetEntities()
        savedPos = entity.transform.position
        Game.SaveGame("sgt1", "Save test")
        phase = "saved"
    elseif phase == "saved" then
        check("has save", Game.HasSaveGame("sgt1"))
        local info = Game.GetSaveGame("sgt1")
        check("info", info ~= nil and info.title == "Save test" and info.level == Game.levelName,
            info and (info.title .. " / " .. info.level .. " / " .. info.date) or "nil")

        -- Change all of it.
        Game.SetVariable("Health", 10)
        Game.SetVariable("Bullets", 1)
        counter = 99
        shared.a = 2
        kept.n = 50
        Global.SaveTestShared = nil
        CancelInvoke(pingHandle)
        entity.transform.position = savedPos + Vector3(64, 0, 0)
        Game.CreateEntity(false, Vector3(0, 0, 0)).name = "AfterSave"

        check("load queued", Game.LoadGame("sgt1") == true)
        check("missing slot", Game.LoadGame("no such slot") == false)
        phase = "loading"
    elseif phase == "loading" then
        check("loaded", false, "still loading a frame after LoadGame")
        phase = "done"
    elseif phase == "check" then
        check("health", Game.GetVariable("Health") == 57, Game.GetVariable("Health"))
        check("bullets", Game.GetVariable("Bullets") == 123, Game.GetVariable("Bullets"))
        check("local counter", counter == 5, counter)
        check("shared table", shared ~= nil and shared.a == 1 and #shared.list == 3, shared and shared.a)
        check("vector in table", shared ~= nil and shared.v.y == 2)
        check("global identity", Global.SaveTestShared == shared)
        check("copied local table", kept.n == 7, kept.n)
        actions.Bump()
        check("copied local is one table", kept.n == 8, kept.n)
        check("copied local number", stamp == Global.SaveTestStamp and actions.Stamp() == stamp, tostring(stamp))
        check("invoke", IsInvoking(pingHandle))
        local p = entity.transform.position
        check("position", (p - savedPos).length < 1, tostring(p) .. " vs " .. tostring(savedPos))
        check("spawned kept", Game.FindEntity("SaveTestSpawned") ~= nil)
        check("after-save gone", Game.FindEntity("AfterSave") == nil)
        check("destroyed stays gone", Global.SaveTestVictim == nil or Game.GetEntity(Global.SaveTestVictim) == nil,
            tostring(Global.SaveTestVictim))
        check("entity count", #Game.GetEntities() == savedCount, #Game.GetEntities() .. " vs " .. savedCount)
        Game.SaveGame("sgt2", "Save test")
        phase = "resaved"
    elseif phase == "resaved" then
        check("list", #Game.GetSaveGames() >= 2, #Game.GetSaveGames())
        phase = "wait"
        tic = 0
    elseif phase == "wait" and tic > 180 then
        check("invoke fired", pinged == 1, pinged)
        local passed = 0
        for _, ok in ipairs(results) do if ok then passed = passed + 1 end end
        log("done", passed .. "/" .. #results)
        phase = "done"
    end
end
