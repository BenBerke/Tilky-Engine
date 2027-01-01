-- Scripts/Player/Cheats.lua
--
-- ONE JOB: Doom's cheat codes. Type one while playing, no Enter needed:
--
--   iddqd                  god mode on/off (and full health)
--   idkfa                  every weapon, full ammo, blue armour and all three keys
--   idfa                   the same without the keys
--   idclip, idspispopd,
--   idnoclip               noclip on/off: fly through walls and monsters
--                          (Space goes up, C goes down)
--   idbehold               lists the power-ups below
--   idbeholdv              invulnerability on/off
--   idbeholds              berserk on/off
--   idbeholdr              radiation suit on/off
--   idbeholdi              partial invisibility on/off
--   idbeholdl              vision goggles on/off
--   idbeholda              computer map on/off
--   idchoppers             a chainsaw
--   idclev + two digits    go to that map, e.g. idclev02 (the Map fields below)
--   idmus + two digits     play that track of this level's music list
--   idmypos                where you are and which way you face
--
-- Cheats always work while you test in the editor. In an exported game they
-- only work if Cheats In Exported Game is ticked (Game.isExported tells which).
--
-- On Nightmare (Skill 5) only idclev works, as in Doom, unless Cheats On Nightmare
-- is ticked.
--
-- God mode and noclip stay on from level to level, as in Doom. God mode is its
-- own switch (Global.GodMode), separate from the Invulnerable power-up, so the
-- power-up running out doesn't turn it off.

@tooltip "The cheat codes also work in the exported game. In the editor they always work."
public bool cheatsInExportedGame = false
@tooltip "All cheats work on Nightmare too. Off: only idclev does, as in Doom."
public bool cheatsOnNightmare = false
@tooltip "Event variable that holds the skill level, 1 (easiest) to 5 (Nightmare)."
public string skillVariable = "Skill"

@tooltip "Key that flies up with noclip on."
public Key flyUpKey = Key.Space
@tooltip "Key that flies down with noclip on."
public Key flyDownKey = Key.C
@tooltip "How fast noclip goes up and down, in units per second."
public number flySpeed = 480

-- The level each idclev number goes to. Empty: no such map.
@tooltip "Name of the level that typing idclev01 goes to. Empty: that code goes nowhere."
public string map1 = "Level 1 - Outpost"
@tooltip "Name of the level that typing idclev02 goes to. Empty: that code goes nowhere."
public string map2 = "Level 2 - Keys"
@tooltip "Name of the level that typing idclev03 goes to. Empty: that code goes nowhere."
public string map3 = "Level 3 - Courtyard"
@tooltip "Name of the level that typing idclev04 goes to. Empty: that code goes nowhere."
public string map4 = "Level 4 - The Tripod"
@tooltip "Name of the level that typing idclev05 goes to. Empty: that code goes nowhere."
public string map5 = ""
@tooltip "Name of the level that typing idclev06 goes to. Empty: that code goes nowhere."
public string map6 = ""
@tooltip "Name of the level that typing idclev07 goes to. Empty: that code goes nowhere."
public string map7 = ""
@tooltip "Name of the level that typing idclev08 goes to. Empty: that code goes nowhere."
public string map8 = ""
@tooltip "Name of the level that typing idclev09 goes to. Empty: that code goes nowhere."
public string map9 = ""

-- What a cheat leaves the player with.
@tooltip "Armor that idkfa and idfa give."
public int cheatArmor = 200
@tooltip "Seconds that idbeholdv lasts."
public number invulnerabilitySeconds = 30
@tooltip "Seconds that idbeholdr lasts."
public number radiationSuitSeconds = 60
@tooltip "Seconds that idbeholdi lasts."
public number invisibilitySeconds = 60
@tooltip "Seconds that idbeholdl lasts."
public number visionGogglesSeconds = 120
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"
@tooltip "Event variable that says if the player has Berserk. 0: no. Anything else: yes."
public string berserkVariable = "Berserk"

local MAX_TYPED = 16

local WEAPONS = { "HasFist", "HasPistol", "HasChainsaw", "HasShotgun", "HasSuperShotgun", "HasMinigun",
                  "HasRocketLauncher", "HasPlasmaRifle", "HasSKAG" }
local AMMO = { "Bullets", "Shells", "Rockets", "Cells", "Grenades" }
local KEYS = { "Red", "Blue", "Yellow" }

-- The keys that can be part of a cheat, and the letter each one types.
local LETTERS = {}
for code = string.byte("a"), string.byte("z") do
    local letter = string.char(code)
    LETTERS[#LETTERS + 1] = { key = Key[string.upper(letter)], text = letter }
end
for digit = 0, 9 do
    LETTERS[#LETTERS + 1] = { key = Key["Alpha" .. digit], text = tostring(digit) }
end

local typed = ""
local invulnerabilityLeft = 0
local radiationSuitLeft = 0
local invisibilityLeft = 0
local visionGogglesLeft = 0
local flyingSetUp = false
local savedJumpPower = 0
local savedGravityScale = 1

local function Say(text)
    Game.MessageBox.SetMessage(text)
end

local function Allowed()
    return Game.isEditor or cheatsInExportedGame
end

-- ── Noclip ──────────────────────────────────────────────────────────────────

-- A trigger collider goes through walls, floors and other bodies but still
-- picks things up. Gravity and the jump are switched off so the player floats.
local function StartFlying()
    if flyingSetUp then return end
    flyingSetUp = true

    if entity.collider ~= nil then entity.collider.isTrigger = true end
    if entity.rigidbody ~= nil then
        savedGravityScale = entity.rigidbody.gravityScale
        entity.rigidbody.gravityScale = 0
        entity.rigidbody.velocity = Vector3(entity.rigidbody.velocity.x, 0, entity.rigidbody.velocity.z)
    end
    if entity.playerController ~= nil then
        savedJumpPower = entity.playerController.jumpPower
        entity.playerController.jumpPower = 0
    end
end

local function StopFlying()
    if not flyingSetUp then return end
    flyingSetUp = false

    if entity.collider ~= nil then entity.collider.isTrigger = false end
    if entity.rigidbody ~= nil then entity.rigidbody.gravityScale = savedGravityScale end
    -- Dead players keep their jump at 0 (the Die dispatch).
    if entity.playerController ~= nil and Game.GetVariable(healthVariable) > 0 then
        entity.playerController.jumpPower = savedJumpPower
    end
end

local function Fly()
    if entity.rigidbody == nil then return end

    local up = 0
    if GameTime.timeScale > 0 then
        if Input.GetKey(flyUpKey) then up = up + 1 end
        if Input.GetKey(flyDownKey) then up = up - 1 end
    end

    local velocity = entity.rigidbody.velocity
    entity.rigidbody.velocity = Vector3(velocity.x, up * flySpeed, velocity.z)
end

-- ── The cheats ──────────────────────────────────────────────────────────────

local function GiveWeaponsAndAmmo()
    for _, name in ipairs(WEAPONS) do Game.SetVariable(name, 1) end

    -- A backpack doubles what you can carry, as in Doom.
    if Game.GetVariable("HasBackpack") == 0 then
        Game.SetVariable("HasBackpack", 1)
        for _, name in ipairs(AMMO) do
            Game.SetVariable("Max" .. name, Game.GetVariable("Max" .. name) * 2)
        end
    end
    for _, name in ipairs(AMMO) do Game.SetVariable(name, Game.GetVariable("Max" .. name)) end

    Game.SetVariable("Armor", cheatArmor)
    Game.SetVariable("ArmorType", 2)
end

local function GiveKeys()
    for _, color in ipairs(KEYS) do
        Game.SetVariable("Has" .. color .. "Key", 1)
        -- Locked doors check the tag, not the variable.
        entity:AddTag(color .. "Key")
    end
end

local function ToggleGodMode()
    Global.GodMode = not Global.GodMode
    if Global.GodMode then
        if Game.GetVariable(healthVariable) > 0 then Game.SetVariable(healthVariable, 100) end
        Say("Degreelessness Mode On")
    else
        Say("Degreelessness Mode Off")
    end
end

local function ToggleNoclip()
    Global.Noclip = not Global.Noclip
    if Global.Noclip then
        StartFlying()
        Say("No Clipping Mode ON")
    else
        StopFlying()
        Say("No Clipping Mode OFF")
    end
end

local function TogglePowerUp(letter)
    if letter == "v" then
        if Game.GetVariable("Invulnerable") ~= 0 then
            Game.SetVariable("Invulnerable", 0)
            invulnerabilityLeft = 0
        else
            Game.SetVariable("Invulnerable", 1)
            invulnerabilityLeft = invulnerabilitySeconds
        end
    elseif letter == "s" then
        if Game.GetVariable(berserkVariable) ~= 0 then
            Game.SetVariable(berserkVariable, 0)
        else
            Game.SetVariable(berserkVariable, 1)
            if Game.GetVariable(healthVariable) > 0 and Game.GetVariable(healthVariable) < 100 then Game.SetVariable(healthVariable, 100) end
        end
    elseif letter == "r" then
        if Game.GetVariable("RadSuit") ~= 0 then
            Game.SetVariable("RadSuit", 0)
            radiationSuitLeft = 0
        else
            Game.SetVariable("RadSuit", 1)
            radiationSuitLeft = radiationSuitSeconds
        end
    elseif letter == "i" then
        if Game.GetVariable("Invisible") ~= 0 then
            Game.SetVariable("Invisible", 0)
            invisibilityLeft = 0
        else
            Game.SetVariable("Invisible", 1)
            invisibilityLeft = invisibilitySeconds
        end
    elseif letter == "l" then
        if Game.GetVariable("LightAmp") ~= 0 then
            Game.SetVariable("LightAmp", 0)
            visionGogglesLeft = 0
        else
            Game.SetVariable("LightAmp", 1)
            visionGogglesLeft = visionGogglesSeconds
        end
    elseif letter == "a" then
        local powerups = entity:GetScript("Powerups")
        if not powerups.isValid then
            Say("Not in this game")
            return
        end
        if powerups:HasMap() then powerups:HideMap() else powerups:RevealMap() end
    else
        Say("Not in this game")
        return
    end
    Say("Power-up Toggled")
end

local function ChangeLevel(number)
    local maps = { map1, map2, map3, map4, map5, map6, map7, map8, map9 }
    local name = maps[number]
    if name == nil or name == "" then
        Say("No such map")
        return
    end
    if not pcall(Game.LoadLevel, name) then
        Say("No level called " .. name)
        return
    end
    Say("Changing Level...")
end

local function ChangeMusic(number)
    if number < 1 or not pcall(Music.SwitchToIndex, number) then
        Say("IMPOSSIBLE SELECTION")
        return
    end
    Say("Music Change")
end

local function ShowPosition()
    local position = entity.transform.position
    local camera = Aim.Camera(entity)
    local angle = camera ~= nil and camera.yaw or 0
    Say(string.format("ang=%d; x,y,z=(%d, %d, %d)", math.floor(angle), math.floor(position.x),
                      math.floor(position.y), math.floor(position.z)))
end

-- Each cheat: what is typed, and what it does. Checked against the end of what
-- was typed, so a mistyped letter just means typing the cheat again.
local CHEATS = {
    { "iddqd", ToggleGodMode },
    { "idkfa", function() GiveWeaponsAndAmmo() GiveKeys() Say("Very Happy Ammo Added") end },
    { "idfa", function() GiveWeaponsAndAmmo() Say("Ammo (no keys) Added") end },
    { "idspispopd", ToggleNoclip },
    { "idnoclip", ToggleNoclip },
    { "idclip", ToggleNoclip },
    { "idchoppers", function() Game.SetVariable("HasChainsaw", 1) Say("... doesn't suck - GM") end },
    { "idmypos", ShowPosition },
}

local function EndsWith(text, ending)
    return #text >= #ending and text:sub(-#ending) == ending
end

local function CheckTyped()
    -- Two digits after idclev or idmus.
    local level = typed:match("idclev(%d%d)$")
    if level ~= nil then
        typed = ""
        ChangeLevel(tonumber(level))
        return
    end
    -- Doom checks idclev on every skill, the rest only below Nightmare.
    if not cheatsOnNightmare and Game.GetVariable(skillVariable) >= 5 then return end

    local track = typed:match("idmus(%d%d)$")
    if track ~= nil then
        typed = ""
        ChangeMusic(tonumber(track))
        return
    end

    -- idbehold, then one letter.
    local power = typed:match("idbehold(%a)$")
    if power ~= nil then
        typed = ""
        TogglePowerUp(power)
        return
    end

    for _, cheat in ipairs(CHEATS) do
        if EndsWith(typed, cheat[1]) then
            typed = ""
            cheat[2]()
            return
        end
    end

    if EndsWith(typed, "idbehold") then
        Say("inVuln, Str, Inviso, Rad, Allmap, or Lite-amp")
    end
end

-- ── Callbacks ───────────────────────────────────────────────────────────────

function Start()
    -- Noclip carries over from the last level.
    if Global.Noclip and Allowed() then StartFlying() end
end

function Update()
    local dt = GameTime.deltaTime

    -- The power-ups a cheat turned on run out like picked-up ones.
    if invulnerabilityLeft > 0 then
        invulnerabilityLeft = invulnerabilityLeft - dt
        if invulnerabilityLeft <= 0 then Game.SetVariable("Invulnerable", 0) end
    end
    if radiationSuitLeft > 0 then
        radiationSuitLeft = radiationSuitLeft - dt
        if radiationSuitLeft <= 0 then Game.SetVariable("RadSuit", 0) end
    end
    if invisibilityLeft > 0 then
        invisibilityLeft = invisibilityLeft - dt
        if invisibilityLeft <= 0 then Game.SetVariable("Invisible", 0) end
    end
    if visionGogglesLeft > 0 then
        visionGogglesLeft = visionGogglesLeft - dt
        if visionGogglesLeft <= 0 then Game.SetVariable("LightAmp", 0) end
    end

    if flyingSetUp then Fly() end

    -- Typing only counts while playing: not in a menu, not dead.
    if not Allowed() or GameTime.timeScale == 0 or Game.GetVariable(healthVariable) <= 0 then return end

    -- One call when nothing was pressed, instead of one per letter.
    if Input.GetAnyKeyDown() == nil then return end
    for _, letter in ipairs(LETTERS) do
        if Input.GetKeyDown(letter.key) then
            typed = (typed .. letter.text):sub(-MAX_TYPED)
            CheckTyped()
        end
    end
end
