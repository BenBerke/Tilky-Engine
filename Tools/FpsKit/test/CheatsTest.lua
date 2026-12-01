-- Test only, never shipped: types every cheat in Scripts/Player/Cheats.lua and checks it.
-- Run: playtest <project.tilky> "Level 1 - Outpost" <outDir> 3000 --cheats
-- (the harness adds this script to the player). Prints "CHEATTEST <check> PASS|FAIL ..."
-- lines; the last one is "CHEATTEST done <passed>/<total>".

local req
local queue = {}      -- what's still to do: { type = "text" } / { hold = key, frames = n } / { run = fn }
local pressing = nil  -- the letter held this frame
local gap = false     -- a frame with nothing held, so the next press is a new key-down
local holdLeft = 0
local results = {}

local function log(...)
    local parts = {}
    for i, v in ipairs({ ... }) do parts[i] = tostring(v) end
    Debug.LogWarning("CHEATTEST " .. table.concat(parts, " "))
end

local function check(name, ok, detail)
    if Global.CheatTestResults == nil then Global.CheatTestResults = {} end
    table.insert(Global.CheatTestResults, ok)
    log(name, ok and "PASS" or "FAIL", detail or "")
end

local function V(name) return Game.GetVariable(name) end

local function LastMessage()
    local messages = Game.MessageBox.GetMessages()
    return messages[1] or ""
end

local function HasMessage(text)
    for _, message in ipairs(Game.MessageBox.GetMessages()) do
        if message == text then return true end
    end
    return false
end

local function Type(text) table.insert(queue, { text = text }) end
local function Hold(key, frames) table.insert(queue, { hold = key, frames = frames }) end
local function Then(fn) table.insert(queue, { run = fn }) end

local function Finish()
    local passed, total = 0, 0
    for _, ok in ipairs(Global.CheatTestResults or {}) do
        total = total + 1
        if ok then passed = passed + 1 end
    end
    log("done", passed .. "/" .. total)
    req.name = "BOT:|DONE"
end

local startY = 0

local function Plan()
    Then(function()
        check("isEditor", Game.isEditor == true and Game.isExported == false,
              tostring(Game.isEditor) .. " " .. tostring(Game.isExported))
        local ok = pcall(function() Game.isEditor = false end)
        check("isEditor read-only", not ok)
    end)

    Type("iddqd")
    Then(function()
        check("iddqd on", Global.GodMode == true and HasMessage("Degreelessness Mode On"), LastMessage())
        entity:GetScript("PlayerHealth"):TakeDamage(50)
        check("iddqd blocks damage", V("Health") == 100, V("Health"))
    end)
    Type("iddqd")
    Then(function()
        check("iddqd off", not Global.GodMode and HasMessage("Degreelessness Mode Off"), LastMessage())
        entity:GetScript("PlayerHealth"):TakeDamage(10)
        check("damage after iddqd off", V("Health") < 100, V("Health"))
    end)

    -- A wrong letter in the middle: the cheat has to be typed again.
    Type("idxfa")
    Then(function() check("mistyped does nothing", V("HasSKAG") == 0, V("HasSKAG")) end)

    Type("idfa")
    Then(function()
        check("idfa weapons", V("HasSKAG") == 1 and V("HasRocketLauncher") == 1 and V("HasChainsaw") == 1)
        check("idfa ammo", V("Bullets") == 400 and V("Shells") == 100 and V("Cells") == 600 and V("Grenades") >= 39,
              V("Bullets") .. " " .. V("Shells") .. " " .. V("Cells") .. " " .. V("Grenades"))
        check("idfa armour", V("Armor") == 200 and V("ArmorType") == 2)
        check("idfa no keys", V("HasRedKey") == 0 and not entity:HasTag("RedKey"))
        check("idfa message", HasMessage("Ammo (no keys) Added"), LastMessage())
    end)

    Type("idkfa")
    Then(function()
        check("idkfa keys", V("HasRedKey") == 1 and V("HasBlueKey") == 1 and V("HasYellowKey") == 1)
        check("idkfa key tags", entity:HasTag("RedKey") and entity:HasTag("BlueKey") and entity:HasTag("YellowKey"))
        check("idkfa backpack not doubled twice", V("MaxBullets") == 400, V("MaxBullets"))
        check("idkfa message", HasMessage("Very Happy Ammo Added"), LastMessage())
    end)

    Type("idbehold")
    Then(function() check("idbehold menu", HasMessage("inVuln, Str, Inviso, Rad, Allmap, or Lite-amp"), LastMessage()) end)
    Type("v")
    Then(function() check("idbeholdv on", V("Invulnerable") == 1 and HasMessage("Power-up Toggled")) end)
    Type("idbeholdv")
    Then(function() check("idbeholdv off", V("Invulnerable") == 0) end)
    Type("idbeholds")
    Then(function() check("idbeholds", V("Berserk") == 1) end)
    Type("idbeholdr")
    Then(function() check("idbeholdr", V("RadSuit") == 1) end)
    Type("idbeholdi")
    Then(function() check("idbeholdi not here", HasMessage("Not in this game"), LastMessage()) end)

    Then(function() Game.SetVariable("HasChainsaw", 0) end)
    Type("idchoppers")
    Then(function() check("idchoppers", V("HasChainsaw") == 1 and HasMessage("... doesn't suck - GM"), LastMessage()) end)

    Type("idmypos")
    Then(function() check("idmypos", LastMessage():sub(1, 4) == "ang=", LastMessage()) end)

    Type("idmus99")
    Then(function() check("idmus bad track", HasMessage("IMPOSSIBLE SELECTION"), LastMessage()) end)

    Type("idclev77")
    Then(function() check("idclev no map", HasMessage("No such map"), LastMessage()) end)

    for _, code in ipairs({ "idclip", "idspispopd", "idnoclip" }) do
        Type(code)
        Then(function()
            check(code .. " on", Global.Noclip == true and entity.collider.isTrigger and entity.rigidbody.gravityScale == 0,
                  tostring(entity.collider.isTrigger) .. " " .. entity.rigidbody.gravityScale)
            startY = entity.transform.position.y
        end)
        Hold("Space", 30)
        Then(function()
            check(code .. " flies up", entity.transform.position.y > startY + 5, startY .. " -> " .. entity.transform.position.y)
        end)
        Type(code)
        Then(function()
            check(code .. " off", not Global.Noclip and not entity.collider.isTrigger and entity.rigidbody.gravityScale ~= 0)
        end)
    end

    -- Last: god mode and noclip on, then a level change. The next level's copy
    -- of this script picks up from Global.CheatTestAfterWarp.
    Type("iddqd")
    Type("idclip")
    Then(function() Global.CheatTestAfterWarp = true end)
    Type("idclev02")
end

function Start()
    req = Game.CreateEntity()
    req.name = "BOT:|"

    if Global.CheatTestAfterWarp then
        Global.CheatTestAfterWarp = false
        Then(function() end)
        Then(function()
            check("idclev02", Game.levelName == "Level 2 - Keys", Game.levelName)
            check("god mode carried", Global.GodMode == true)
            check("noclip carried", entity.collider.isTrigger == true and entity.rigidbody.gravityScale == 0)
            Finish()
        end)
        return
    end

    -- Let the level settle before typing.
    for _ = 1, 30 do Then(function() end) end
    Plan()
end

function Update()
    if req == nil then return end

    if gap then
        gap = false
        req.name = "BOT:|"
        return
    end

    if holdLeft > 0 then
        holdLeft = holdLeft - 1
        if holdLeft == 0 then req.name = "BOT:|" end
        return
    end

    local step = queue[1]
    if step == nil then return end

    if step.text ~= nil then
        if step.text == "" then
            table.remove(queue, 1)
            return
        end
        local letter = step.text:sub(1, 1)
        step.text = step.text:sub(2)
        req.name = "BOT:" .. string.upper(letter) .. "|"
        gap = true
        return
    end

    table.remove(queue, 1)
    if step.hold ~= nil then
        req.name = "BOT:" .. step.hold .. "|"
        holdLeft = step.frames
    else
        step.run()
    end
end
