-- Extras/Scripts/Fights/BossBar.lua
--
-- ONE JOB: a monster's name and health across the top of the screen, from the moment it
-- wakes up until it dies. Put the Boss Health Bar prefab next to a monster, or add this
-- script to a monster itself.

@tooltip "The name above the bar. Empty: the monster's own name."
public string title = ""
@tooltip "Whose health the bar shows. Empty: this entity, or else the nearest monster."
public Entity monster = nil
@tooltip "How near a monster must be to be found, in units. Only used when Monster is empty."
public number findWithin = 256
@tooltip "The bar stays hidden until the monster wakes up."
public bool onlyWhenAwake = true
@tooltip "Color of the bar: red, green, blue and opacity, each 0 to 1."
public Vector4 barColor = Vector4(0.75, 0.08, 0.05, 1)

local pieces = nil
local fill = nil
local full = 0
local target = nil
local gone = 0

local function FindMonster()
    if monster ~= nil and monster.isValid then return monster end
    if entity.monsterAI ~= nil then return entity end
    local best, bestDistance = nil, findWithin
    for _, other in ipairs(Game.FindEntitiesWithTag("Enemy")) do
        if other.monsterAI ~= nil then
            local distance = entity.transform:DistanceTo(other)
            if distance < bestDistance then best, bestDistance = other, distance end
        end
    end
    return best
end

-- The Arena uses this for its last wave.
public function Watch(e)
    target = e
    full = 0
end

local function Hide()
    if pieces ~= nil then Screen.Clear(pieces) end
    pieces, fill = nil, nil
end

local function Show()
    local name = title ~= "" and title or target.name
    fill = Screen.Box("Boss Health", 0.253, 0.088, 0.747, 0.107, barColor, 21)
    pieces = {
        Screen.Box("Boss Bar", 0.25, 0.083, 0.75, 0.112, Vector4(0, 0, 0, 0.75), 20),
        fill,
        Screen.Text("Boss Name", 0.25, 0.04, 0.75, 0.08, name, 32, Screen.WHITE, 21, UITextAlignX.Center),
    }
    pieces[3].uiText.shadow = true
end

function Update()
    if target == nil then
        target = FindMonster()
        if target == nil then return end
    end
    if not target.isValid or target.monsterAI == nil then return Hide() end

    local ai = target.monsterAI
    if full <= 0 then full = math.max(1, ai.health) end
    local dead = ai.state == MonsterAIState.Dead or ai.health <= 0
    if dead then
        gone += GameTime.deltaTime
        if gone > 1.5 then return Hide() end
    else
        gone = 0
        if pieces == nil and (not onlyWhenAwake or ai.state ~= MonsterAIState.Idle) then Show() end
    end
    if fill ~= nil then
        local share = math.max(0, math.min(1, ai.health / full))
        fill.uiTransform.anchorMax = Vector2(0.253 + 0.494 * share, 0.107)
    end
end

function OnDestroy()
    Hide()
end
