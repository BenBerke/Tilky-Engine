-- Test only, never shipped: what the engine's Luau does, seen from a script.
-- Run: playtest <project.tilky> "Blank Base Level" <outDir> 200 --lua LuauTest
-- Prints "LUAUTEST <check> PASS|FAIL ..." lines; the last is "LUAUTEST done N/M".

public number speed = 4
public Vector3 aim = Vector3(1, 2, 3)

type Item = { name: string, count: number }

abstract class Shape
    string label = "shape"
    table tags = {}

    function Shape(label)
        self.label = label
    end

    abstract function Area()

    function Describe()
        return `{self.label} {self:Area()}`
    end
end

class Square inherits Shape
    number side = 1

    function Square(side)
        super("square")
        self.side = side
    end

    override function Area()
        return if self.side > 0 then self.side * self.side else 0
    end

    function __tostring()
        return "Square " .. self.side
    end

    function __add(other)
        return new Square(self.side + other.side)
    end
end

class Plain
    number n = 1
end

local passed, total = 0, 0
local log: { string } = {}

local function check(name: string, ok: any, detail: any?)
    total += 1
    if ok then passed += 1 end
    Debug.LogWarning(`LUAUTEST {name} {if ok then "PASS" else "FAIL"} {tostring(detail)}`)
end

-- The error fn raises, or "no error".
local function failure(fn): string
    local ok, message = pcall(fn)
    return if ok then "no error" else tostring(message)
end

local function fails(name: string, part: string, fn)
    local message = failure(fn)
    check(name, string.find(message, part, 1, true) ~= nil, message)
end

public function Double(value: number): number
    return value * 2
end

local function Syntax()
    local items: { Item } = { { name = "a", count = 1 }, { name = "b", count = 2 } }
    local sum = 0
    for _, item in items do
        if item.name == "a" then continue end
        sum += item.count
    end
    check("continue and +=", sum == 2, sum)

    local nested = if sum == 1 then "one" elseif sum == 2 then if speed == 4 then "two" else "?" else "many"
    check("if as a value", nested == "two", nested)

    local text = `{sum} and {Double(21)}`
    check("text with values", text == "2 and 42", text)
    check("integer division", 7 // 2 == 3)
    check("whole numbers print whole", tostring(10 / 2) == "5", tostring(10 / 2))
    check("largest whole number", mathT.MaxInteger == 2 ^ 53 - 1 and mathT.MinInteger == -mathT.MaxInteger, mathT.MaxInteger)
    check("bit32", bit32.band(6, 3) == 2)
    check("atan with two arguments", math.abs(math.atan(1, -1) - math.pi * 0.75) < 1e-9, math.atan(1, -1))
end

local function Vectors()
    check("public field", speed == 4 and aim == Vector3(1, 2, 3), aim)

    local v = Vector3(3, 0, 4)
    check("length", v.length == 5 and v.lengthSquared == 25, v.length)
    check("normalized", (v.normalized - Vector3(0.6, 0, 0.8)).length < 1e-6, v.normalized)
    check("operators", v * 2 - v / 2 + Vector3(1, 1, 1) == Vector3(5.5, 1, 7) and -v == Vector3(-3, 0, -4))
    check("number * vector", 2 * v == v * 2)
    check("tostring", tostring(v) == "Vector3(3, 0, 4)", tostring(v))
    check("empty", Vector3() == Vector3(0, 0, 0))
    check("as a table key", ({ [Vector3(1, 2, 3)] = true })[aim])
    fails("a variable's vector is a value", "can't change 'x' of a Vector3", function() v.x = 1 end)

    local transform = entity.transform
    local before = transform.position
    transform.position.y = before.y + 8
    check("write one axis", transform.position == before + Vector3(0, 8, 0), transform.position)
    transform.position.y -= 8
    check("-= on one axis", transform.position == before, transform.position)
    check("the copy did not change", before == transform.position)

    local list = { Vector3(1, 1, 1), Vector2(1, 1) }
    local at = 1
    list[at].z = 9
    list[at].x += 1
    check("vector in a list", list[1] == Vector3(2, 1, 9), list[1])
    list[2].y = 5
    check("Vector2 in a list", list[2] == Vector2(1, 5), list[2])
    local holder = { place = Vector3(1, 2, 3) }
    holder.place.x, holder.place.y = 7, 8
    check("two at once", holder.place == Vector3(7, 8, 3), holder.place)
    fails("no such axis", "Vector3 has no 'w'", function() holder.place.w = 1 end)

    local two = Vector2(1, 2) * 3
    two.x = 10
    check("Vector2", two == Vector2(10, 6) and two.length > 11, two)
    check("Vector4", (Vector4(1, 2, 3, 4) / 2).w == 2)
end

local function Objects()
    check("same object", entity == Game.GetEntity(entity.id) and entity.transform == entity.transform)
    check("typeof", typeof(entity) == "Entity" and typeof(aim) == "Vector3", typeof(entity))
    check("unknown member is nil", entity.noSuchThing == nil)
    local key = "name"
    check("key made at run time", entity["na" .. "me"] == entity.name and entity[key] == entity.name)
    local hasTag = entity.HasTag
    check("function as a value", hasTag(entity, "Player") == entity:HasTag("Player"))

    local copy = entity:AddComponent("Test/LuauTest") -- its own copy of this very script
    check("another script's function", copy:Double(4) == 8)
    check("another script's field", copy.speed == 4)
    copy.speed = 11
    check("fields are per copy", copy.speed == 11 and speed == 4, speed)
    copy.enabled = false
end

local function Classes()
    local square = new Square(3)
    check("class", square:Describe() == "square 9", square:Describe())
    check("metamethods", tostring(square + new Square(1)) == "Square 4", tostring(square + new Square(1)))
    check("tostring of an object", string.find(tostring(new Plain()), "^Plain: 0x") ~= nil, tostring(new Plain()))
    check("fields are per object", new Square(1).tags ~= new Square(1).tags)
    fails("abstract class", "is abstract", function()
        local name = "Shape"
        return __new(name)
    end)
end

local function Errors()
    fails("wrong argument type", "string", function() entity:HasTag({}) end)
    fails("where it happened", "LuauTest.lua:", function() entity:HasTag({}) end)
    fails("read-only member", "read-only", function() entity.transform.forward = aim end)
    fails("read-only axis", "LuauTest.lua:", function() entity.transform.forward.x = 1 end)
    fails("unknown member", "has no 'sped'", function() entity.rigidbody.sped = 1 end)
    fails("unknown function", "has no function 'Explode'", function() entity:Explode() end)
    check("no way out", io == nil and os == nil and loadstring == nil and require == nil and getfenv == nil and debug == nil)
end

function Start()
    if Global.LuauTestRan then return end -- the copy Objects() makes
    Global.LuauTestRan = true
    for _, part in { Syntax, Vectors, Objects, Classes, Errors } do
        local ok, message = pcall(part)
        if not ok then check("a part stopped", false, message) end
    end

    Invoke(function()
        Debug.LogWarning(`LUAUTEST done {passed}/{total}`)
    end, 0)
end
