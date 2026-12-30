-- Scripts/UI/MenuCursor.lua
--
-- ONE JOB: the blinking skull beside a menu, as in Doom. The mouse moves it by
-- hovering, the Up and Down keys move it too, and Enter picks what it points at.
--
-- Why this is a script: buttons have no keyboard control, and no dispatch can keep
-- one picture lined up with whichever button is under the cursor.
--
-- HOW TO USE IT: put this on a picture, and give that picture and the menu's buttons
-- the same tag, named in Menu Tag. Enter fires the Lua Signal "Menu Pick <button name>",
-- so a button needs a Lua Signal event with that name as well as its click event.
-- The selected button's entity ID is kept in Global.MenuSelected[Menu Tag].

@tooltip "Tag that this picture and all of the menu's buttons have."
public string menuTag = "Pause Menu"
@tooltip "Sound of moving to another button."
public string moveSound = "Sounds/World/lift stop.wav"
@tooltip "First picture of the blinking skull."
public string pictureOne = "UI/Pictures/M_SKULL1.png"
@tooltip "Second picture of the blinking skull."
public string pictureTwo = "UI/Pictures/M_SKULL2.png"
@tooltip "Space between the skull and the button, as a share of the screen's width."
public number gap = 0.008

@tooltip "Seconds between the two pictures. Doom: 0.229 (8 tics)."
public number blinkSeconds = 0.229
@tooltip "The button it starts on, counted from the top."
public int startItem = 1
@tooltip "Enter does nothing in the frame the menu appears, so the Enter that opened it doesn't also pick something."
public bool ignoreOpeningEnter = false

local items = nil
local selected = 1
local blink = 0
local showingFirst = true
local justShown = false

-- The menu's enabled buttons, top to bottom.
local function FindItems()
    items = {}
    for _, candidate in ipairs(Game.FindEntitiesWithTag(menuTag)) do
        if candidate.hasUIButton then table.insert(items, candidate) end
    end
    table.sort(items, function(a, b) return a.uiTransform.anchorMin.y < b.uiTransform.anchorMin.y end)
end

function Start()
    selected = math.max(1, startItem)
end

function OnEnable()
    justShown = true
end

local function Select(index)
    if index ~= selected then Audio.Play2D(moveSound) end
    selected = index
end

function Update()
    if items == nil then FindItems() end
    if #items == 0 then return end
    if selected > #items then selected = 1 end

    for index, item in ipairs(items) do
        if item.uiButton.isHovered then Select(index) end
    end
    if Input.GetKeyDown(Key.Down) then Select(selected % #items + 1) end
    if Input.GetKeyDown(Key.Up) then Select((selected - 2) % #items + 1) end
    if Input.GetKeyDown(Key.Enter) and not (ignoreOpeningEnter and justShown) then Game.Signal("Menu Pick " .. items[selected].name) end
    justShown = false

    -- Which button is selected, for scripts that act on it (SaveSlot.lua's Delete key).
    Global.MenuSelected = Global.MenuSelected or {}
    Global.MenuSelected[menuTag] = items[selected].id

    -- Beside the selected button, keeping the skull's own size.
    local own = entity.uiTransform
    local width = own.anchorMax.x - own.anchorMin.x
    local height = own.anchorMax.y - own.anchorMin.y
    local target = items[selected].uiTransform
    local x = target.anchorMin.x - gap - width
    local y = (target.anchorMin.y + target.anchorMax.y - height) * 0.5
    own.anchorMin = Vector2(x, y)
    own.anchorMax = Vector2(x + width, y + height)

    blink = blink + GameTime.unscaledDeltaTime
    if blink >= blinkSeconds then
        blink = 0
        showingFirst = not showingFirst
        entity.uiSprite.textureIndex = showingFirst and pictureOne or pictureTwo
    end
end
