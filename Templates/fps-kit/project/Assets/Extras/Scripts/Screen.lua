-- Extras/Scripts/Screen.lua
--
-- ONE JOB: the small tools the Extras use to put boxes, text and pictures on the
-- screen. Nothing needs setting up: a prefab that talks makes its own box, so it works
-- in any level you drop it into, and takes it away again.
--
-- Places on the screen are shares of it: 0, 0 is the top left, 1, 1 the bottom right.

class Screen
end

Screen.BOX = Vector4(0.03, 0.04, 0.06, 0.88)
Screen.WHITE = Vector4(1, 1, 1, 1)
Screen.YELLOW = Vector4(1, 0.82, 0.25, 1)
Screen.GREY = Vector4(0.62, 0.62, 0.66, 1)
Screen.FONT = "Fonts/Classic Dialogue.ttf"

function Screen.Make(name, left, top, right, bottom)
    local e = Game.CreateEntity(true)
    e.name = name
    local place = e.uiTransform or e:AddComponent(Component.UITransform)
    place.anchorMin = Vector2(left, top)
    place.anchorMax = Vector2(right, bottom)
    place.pivot = Vector2(0, 0)
    return e
end

-- A flat box, or a picture when `texture` is given.
function Screen.Box(name, left, top, right, bottom, color, order, texture)
    local e = Screen.Make(name, left, top, right, bottom)
    local sprite = e.uiSprite or e:AddComponent(Component.UISprite)
    sprite.color = color or Screen.WHITE
    sprite.drawOrder = order or 50
    if texture ~= nil and texture ~= "" then
        sprite.textureIndex = texture
        sprite.keepAspect = true
    end
    return e
end

function Screen.Text(name, left, top, right, bottom, text, size, color, order, alignX)
    local e = Screen.Make(name, left, top, right, bottom)
    local label = e.uiText or e:AddComponent(Component.UIText)
    label.font = Screen.FONT
    label.fontSize = size or 34
    label.color = color or Screen.WHITE
    label.drawOrder = order or 51
    label.alignX = alignX or UITextAlignX.Left
    label.alignY = UITextAlignY.Top
    label.wordWrap = true
    label.text = text or ""
    return e
end

-- Takes away every entity in the list.
function Screen.Clear(list)
    for _, e in pairs(list) do
        if e ~= nil and e.isValid then e:Destroy() end
    end
end

-- Breaks a text into lines of at most `letters` letters, so a word doesn't jump to
-- the next line while it is being typed out.
function Screen.Wrap(text, letters)
    local lines, line = {}, ""
    for word in string.gmatch(text, "%S+") do
        if line == "" then line = word
        elseif #line + 1 + #word <= letters then line = line .. " " .. word
        else
            table.insert(lines, line)
            line = word
        end
    end
    table.insert(lines, line)
    return table.concat(lines, "\n")
end

-- Stops the game for a talk or a keypad. MenuState is what the kit's menus look at, so
-- the pause menu and quick saving stay away until Screen.Resume.
function Screen.CanPause()
    return Game.GetVariable("MenuState") == 0 and GameTime.timeScale > 0 and Game.GetVariable("Health") > 0
end

function Screen.Pause()
    Game.SetVariable("MenuState", 3)
    GameTime.timeScale = 0
end

function Screen.Resume()
    Game.SetVariable("MenuState", 0)
    GameTime.timeScale = 1
end

-- Which way an entity faces, in degrees. QuaternionToEuler alone keeps it in -90..90.
function Screen.Yaw(e)
    local euler = mathT.QuaternionToEuler(e.transform.rotation)
    return math.abs(euler.x) > 90 and 180 - euler.y or euler.y
end

function Screen.Player()
    for _, player in ipairs(Game.FindEntitiesWithTag("Player")) do
        if player.hasPlayerController then return player end
    end
    return nil
end
