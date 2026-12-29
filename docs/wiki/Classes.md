# Classes

A class describes a kind of object: the fields each object has and the methods it can run. You
make as many objects of it as you like with `new`, and one class can **inherit** another and change
parts of it. Classes in Tilky work like they do in Java:

```lua
-- Weapon.lua
class Weapon
    string name = "Weapon"
    int damage = 10
    int ammo = 6

    function Weapon(name, damage)       -- the constructor has the class's name
        self.name = name
        self.damage = damage
    end

    function Fire()
        if self.ammo <= 0 then return 0 end
        self.ammo = self.ammo - 1
        return self.damage
    end
end
```

```lua
-- Shotgun.lua
class Shotgun inherits Weapon
    int pellets = 7

    function Shotgun()
        super("Shotgun", 5)             -- Weapon's constructor
    end

    function Fire()                     -- replaces Weapon's Fire for shotguns
        return super.Fire() * self.pellets
    end
end
```

```lua
-- Player.lua, attached to the player
local gun = nil

function Start()
    gun = new Shotgun()
end

function Update()
    if Input.GetKeyDown(Key.F) then
        Debug.Print(gun.name .. " hits for " .. gun:Fire())
    end
end
```

The Test FPS project has two working sets:

- `Assets/Scripts/Class Examples`: attach `ClassDemo.lua` to the player, then press **Q** to dash
  and **R** to scan for monsters.
- The **OOP Showcase** level, with its scripts in `Assets/Scripts/OOP Showcase`. It uses every
  feature on this page: walk onto the coloured pads (jump, mega jump, lights, health and armour
  dispensers) and press **I** for a report.

## Classes in scripts

Any script can declare classes at its top level, next to its `public` fields and callbacks such as
`Start` and `Update`, and be attached as usual. A script that only holds classes doesn't need to be
attached at all.

```lua
-- Turret.lua, attached to turrets
public number bulletSpeed = 300

class Bullet
    number speed = 100

    function Bullet(speed)
        self.speed = speed
    end
end

function Start()
    local bullet = new Bullet(bulletSpeed)
end
```

- **Every script can use its classes by name**, from any folder. You don't need to import anything.
- **Classes are made once**, when the game starts (in the editor: when you press Play). Each script
  with a class runs one extra time on its own to make them, with no `entity` or `sector`, parents'
  scripts first. So keep code that uses `entity` or `sector` inside functions such as `Start`.
  Attaching the script to many entities doesn't make its classes again.
- **Class methods see the file, not an attached copy.** They use the file's own `local`s and
  `public` fields' defaults from that one extra run, not the values of the entity the script is
  attached to. Pass what a method needs as an argument, or keep it in a field.

A file's code outside its classes (helper functions, constants, `local` variables) is shared by
every object of those classes, like a `static` field in Java:

```lua
local made = 0 -- counts every Weapon ever made

class Weapon
    function Weapon()
        made = made + 1
    end
end

-- A function on the class itself, called as Weapon.Count().
function Weapon.Count()
    return made
end
```

In the editor, a script with classes you change runs again the next time you press Play or a level loads.
Classes keep their identity when that happens, so objects made before it get the new methods.

## Fields

A field is declared with a type, a name and a default, just like a
[public field](Script.md#public-fields) but without `public`. **Every class field is public**:
any script holding the object can read and change it.

```lua
class Enemy
    number health = 100
    string name = "Imp"
    bool angry = false
    Vector3 home                      -- no default: Vector3(0, 0, 0)
    table loot = {"Clip", "Stimpack"} -- each Enemy gets its own table
    Entity target                     -- no default: nil
    Weapon weapon                     -- an object of another class: nil until you set it
end
```

**Every object gets its own copy of every field**, set before the constructor runs. A table
default like `{}` is made again for each object, so two enemies never share one loot list.

The default is **the rest of the line**, and it can be any expression. A table or a function
written inline may run on over several lines:

```lua
class Spawner
    number delay = math.random(2, 5)          -- worked out for each object
    table waves = {
        {count = 3, type = "Imp"},
        {count = 1, type = "Demon"},
    }
    Weapon weapon = new Weapon("Pistol", 5)   -- each Spawner gets its own Weapon
end
```

With no default, a field starts as:

| Type | Starts as |
|---|---|
| `int`, `integer`, `number`, `float`, `Key` | `0` |
| `bool`, `boolean` | `false` |
| `string` | `""` |
| `Vector2`, `Vector3`, `Vector4` | a zero vector, a new one for each object |
| `T[]`, `Dictionary<K, V>` ([lists and dictionaries](Script.md#lists-and-dictionaries)) | an empty one, a new one for each object |
| anything else | `nil` |

The type can be any [public field type](Script.md#types), `table`, `any`, or the name of a class.
For a plain value (a number, a string, `true`, `false`) the type is checked: `int count = "five"` is
an error. Anything else isn't checked; the type is there to tell you and other scripts what the
field holds. `enum(...)` fields aren't supported in classes: use `int`.

Methods can add more fields to `self` at any time, like any Lua table.

## The constructor

The constructor is the method named after the class. `new` makes the object, gives it its fields
and then calls the constructor with the arguments you passed:

```lua
class Door
    string name = "Door"
    bool locked = false

    function Door(name, locked)
        self.name = name
        self.locked = locked
    end
end

local door = new Door("Blue Door", true)
```

A class without a constructor needs no arguments: `new Door()`. Passing arguments to one is an
error, because nothing would read them.

## Methods

Inside a class, `function Name(...)` declares a method. `self` is the object the method was called
on; don't list it in the parameters. Call methods with `:`:

```lua
class Counter
    int count = 0

    function Add(amount)
        self.count = self.count + amount
        return self
    end

    function Reset()
        self.count = 0
    end
end

local c = new Counter()
c:Add(2):Add(3)   -- c.count is 5
c:Reset()
```

Reach the object's own fields and methods through `self` (`self.count`, `self:Reset()`). A bare
`count` would be a global variable, not the field.

A class can also define Lua metamethods such as `__tostring`, `__eq`, `__lt`, `__le`, `__add`,
`__sub`, `__mul`, `__div`, `__unm`, `__concat` or `__len`. Subclasses inherit them:

```lua
class Money
    int amount = 0

    function Money(amount)
        self.amount = amount
    end

    function __add(other)
        return new Money(self.amount + other.amount)
    end

    function __tostring()
        return "$" .. self.amount
    end
end

Debug.Print(tostring(new Money(5) + new Money(10))) -- $15
```

Other names that start with `__` are reserved.

## Inheritance

`class Child inherits Parent` gives `Child` every field and method of `Parent`. `Child` can add its
own and **override** (replace) any of `Parent`'s by declaring one with the same name. One class
inherits at most one other, and the chain can go on: `Bare inherits Shotgun inherits Weapon`.

### super(...) calls the parent's constructor

Inside a constructor, `super(...)` calls the parent's constructor on this object:

```lua
class Shotgun inherits Weapon
    function Shotgun(name)
        super(name, 5)
        self.ammo = 2       -- after Weapon's constructor has run
    end
end
```

As in Java, **a constructor that doesn't call `super(...)` calls `super()` first**, with no
arguments. A class without a constructor does the same for `new`. Call `super(...)` first in your
constructor, so the parent sets the object up before you change it. `super(...)` anywhere else
than a constructor is an error.

### super.Method(...) calls the parent's version

`super.Name(...)` calls the parent's `Name` on this object. It's how an override adds to the
parent's method instead of replacing it:

```lua
class Boss inherits Enemy
    function TakeDamage(amount)
        super.TakeDamage(amount / 2)    -- Enemy's TakeDamage, on this boss
        if self.health < 50 then self.angry = true end
    end
end
```

`super:Name(...)` means the same. `super` on its own, or `super.field` without a call, is an error.

### Abstract classes

An `abstract class` is only there to be inherited: `new` on it is an error. It can have
**abstract functions**, written with no body and no `end`. Every class that inherits it must write
them, unless it is abstract too:

```lua
abstract class Gadget
    string name = "Gadget"

    abstract function Activate(player)  -- no body, no end

    function TryActivate(player)        -- an ordinary method can call it
        self:Activate(player)
    end
end

class JumpPad inherits Gadget
    function Activate(player)           -- writes Gadget's abstract function
        player.rigidbody:AddVelocity(Vector3(0, 500, 0))
    end
end
```

`new Gadget()` fails with **Gadget is abstract**. A class that inherits `Gadget` without writing
`Activate` is reported when the classes load (see [Errors](#errors)). An abstract class can still
have fields, a constructor and ordinary methods, and its constructor runs through `super(...)`.

### override

`override` before a method says it replaces a parent's method. It's optional, like Java's
`@Override`: a method overrides its parent's with or without it. When you write it, it's checked,
so a typo such as `override function Activte()` is reported instead of quietly adding a new method:

```lua
class MegaJumpPad inherits JumpPad
    override function Activate(player)
        super.Activate(player)
    end
end
```

### Checking an object's class

`getmetatable(object)` is the class it was made from:

```lua
if getmetatable(thing) == Shotgun then ... end
```

`tostring(object)` gives the class's name (`Shotgun: 0x...`) unless the class has a `__tostring`.

## What class code can see

Class code runs in the script that declares it (its one extra run), not in the script that called it. It can use the whole Lua
API (`Game`, `Input`, `Vector3`, ...), `Global`, other classes and its own file's locals. It
**can't** see the `entity` or `sector` of the script that called it, its variables, or `Invoke`.
Pass what a method needs as an argument:

```lua
class Dash
    function Use(user)                    -- user: the Entity to push
        user.rigidbody:AddImpulse(user.transform.forward * 600)
    end
end

-- in a script attached to the player:
dash:Use(entity)
```

## Saving and loading

Objects are saved with the rest of a script's state (see [Saving and Loading](SavingAndLoading.md))
and **keep their class** when the game loads: their methods work straight away. A field holding an
anonymous function can't be saved, like anywhere else. The `local` variables a class's methods use
aren't saved; they start over from the script's own code.

## Errors

These are reported as you type in the script editor, and in the inspector:

| Mistake | Message |
|---|---|
| `public number x` inside a class | every class field and method is public already |
| A statement other than a field or method inside a class | only fields and methods can be inside a class |
| `function self.Fire()` or `function Weapon:Fire()` inside a class | no '.' or ':', self is there already |
| `function Fire(self)` | 'self' is already there in a method |
| Two members with the same name | the class already has a member called ... |
| Two constructors | a class can only have one |
| `super(...)` outside the constructor | it can only be used in the constructor |
| `super` in a class that inherits nothing | there's no super(...) to call |
| `class Entity`, `class print`, ... | reserved name |
| `abstract function` in a class that isn't abstract | the class must be abstract too |
| `abstract function` with a body | it can't have a body |
| `abstract` or `override` on the constructor | a constructor can't be ... |
| `override` in a class that inherits nothing | it has nothing to override |
| `new X()` with `abstract class X` in the same script | X is abstract |

When you press Play or the game starts, after every script with a class ran (a parent class is usually
in another file, so these can't be checked as you type):

- A class that doesn't write an abstract function it inherits: **it must write abstract function
  ... or be declared abstract**.
- `override function F` when no parent class has an `F`: **F is marked override, but no class
  ... inherits has a F**.

And while the game runs:

- `new X()` on an abstract class: **X is abstract**.
- `new Nope()`: **there is no class Nope**.
- `class A inherits Nope`: **there is no class Nope**.
- The same class name in two scripts: the first script (by path) wins, and the other is reported.

## Old scripts keep working

`class`, `inherits`, `new`, `super`, `abstract` and `override` only have their meaning in exactly
these shapes: `class Name` (or `abstract class Name`) at the top level of a script, `new Name(...)`
with both words on one line, `super` inside a class's methods, and `abstract function` /
`override function` inside a class. A script that
uses them as ordinary names (`local new = 5`, `t.class`, `{super = 1}`) works as before.
