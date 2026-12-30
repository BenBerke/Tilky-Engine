-- Scripts/Player/ThirdPersonBody.lua
--
-- ONE JOB: the player's body, seen from outside: it shows attacking, pain and dying.
-- Standing, walking, running, jumping and falling are the Player Controller's own
-- Animation fields, which need no script.
--
-- Every name below is a row of the Flipbook component's list on the Third Person Player
-- prefab. To use your own art, change the flipbooks in that list and leave the names.
--
-- Weapon.lua and QuickActions.lua call ShowAttack. Pain and death come from the Health
-- variable, so anything that hurts the player shows here.

@tooltip "Row of the Flipbook list played when the player shoots."
public string attackAnimation = "Attack"
@tooltip "Row of the Flipbook list played for fists, the chainsaw, kicks and throws. It should have no muzzle flash."
public string meleeAnimation = "Melee"
@tooltip "Row of the Flipbook list played when the player is hurt."
public string painAnimation = "Pain"
@tooltip "Row of the Flipbook list played when the player dies."
public string deathAnimation = "Death"
@tooltip "Row of the Flipbook list shown after the death animation, while the body lies there."
public string deadAnimation = "Dead"
@tooltip "Event variable that holds the player's health."
public string healthVariable = "Health"

-- The Player Controller's animation fields. Dying points them all at Dead Animation, so
-- a key held down can't make a body walk.
local MOVES = { "idleAnimation", "walkAnimation", "runAnimation", "crouchAnimation", "crouchWalkAnimation",
                "jumpAnimation", "fallAnimation", "interactAnimation" }

local lastHealth = nil
local livingMoves = nil -- the fields as they were, while dead

public function ShowAttack(melee)
    if livingMoves ~= nil then return end
    entity.flipbook:Play(melee and meleeAnimation or attackAnimation, true)
end

local function Die()
    local controller = entity.playerController
    livingMoves = {}
    for _, name in ipairs(MOVES) do
        livingMoves[name] = controller[name]
        controller[name] = deadAnimation
    end
    entity.flipbook:Play(deathAnimation, true)
end

local function Revive()
    local controller = entity.playerController
    for name, animation in pairs(livingMoves) do controller[name] = animation end
    livingMoves = nil
end

function Update()
    local health = Game.GetVariable(healthVariable)
    if lastHealth ~= nil then
        if health <= 0 then
            if livingMoves == nil then Die() end
        elseif livingMoves ~= nil then
            Revive()
        elseif health < lastHealth then
            entity.flipbook:Play(painAnimation, true)
        end
    end
    lastHealth = health
end
