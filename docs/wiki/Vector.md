# Vector2, Vector3, Vector4

Vectors are small groups of numbers. The engine uses them for positions, directions, sizes and
colours.

| Type | Fields | Used for |
|---|---|---|
| `Vector2` | `x`, `y` | Map positions (`.y` is the world `z`), screen positions, UI sizes. |
| `Vector3` | `x`, `y`, `z` | World positions, velocities, scales, directions. Also a sector's `light` (`0..255`). |
| `Vector4` | `x`, `y`, `z`, `w` | Colours (red, green, blue, alpha, `0..1`) and the Transform's rotation quaternion. |

---

## Making one

```lua
local a = Vector2(3, 4)
local b = Vector3(0, 10, 0)
local red = Vector4(1, 0, 0, 1)
local zero = Vector3()          -- all zeros
```

Pass every component or none. (`Vector3(1, 2)` gives a `z` of 0; the other two raise an error.)

---

## Fields and properties

| Name | Vector2 | Vector3 | Vector4 | |
|---|:---:|:---:|:---:|---|
| `x`, `y` | ✓ | ✓ | ✓ | read/write, but read-only on a `Vector3` in a variable ([why](#vectors-in-variables)) |
| `z` | | ✓ | ✓ | the same |
| `w` | | | ✓ | read/write |
| `length` | ✓ | ✓ | | read-only. Length of the vector. |
| `lengthSquared` | ✓ | ✓ | | read-only. Cheaper than `length`; fine for comparing distances. |
| `normalized` | ✓ | ✓ | | read-only. A copy with length 1. A zero vector stays zero. |

```lua
local toPlayer = player.transform.position - entity.transform.position
if toPlayer.length < 64 then
    local dir = toPlayer.normalized
end
```

---

## Operators

| Expression | Result |
|---|---|
| `a + b`, `a - b` | Added or subtracted per component. |
| `a * b`, `a / b` | Multiplied or divided per component. |
| `v * 2`, `2 * v` | Every component times a number. |
| `v / 2` | Every component divided by a number. `2 / v` only works with a `Vector3`. |
| `-v` | Every component negated. |
| `a == b` | `true` if every component is exactly equal. |
| `tostring(v)` | Text like `Vector3(1, 2, 3)`. `Debug.Print(v)` does this for you. |

Both sides must be the same type: `Vector3 + Vector2` is an error.

`==` compares exactly, so two positions that came out of maths are rarely equal. Compare the
distance instead: `(a - b).length < 0.01`.

---

## Changing one component

Setting `x`, `y`, `z` or `w` straight on a component's vector property changes the component:

```lua
entity.transform.position.y = 50        -- moves the entity
entity.rigidbody.velocity.y = 0         -- stops falling
entity.sprite.color.w = 0.5             -- half transparent
```

The same goes for colours, velocities and every other writable vector property. Read-only ones
such as `camera.forward` raise an error instead.

## Vectors in variables

A `Vector3` is a **value**, like a number. That makes it very fast, and it means one in a variable
can't be changed one component at a time. Make a new one:

```lua
local start = entity.transform.position
start = Vector3(start.x, 50, start.z)   -- `start.y = 50` is an error
entity.transform.position = start       -- now the entity moves
```

A vector inside a table or a component can be changed directly: `points[1].y = 50` and
`entity.transform.position.y += 10` both work. The engine rewrites `<something>.<name>.x = value`
when it loads your script, so that it puts a whole new vector there.

`Vector2` and `Vector4` in a variable can be changed (`size.x = 10`). What you get from a component
is your own copy, so that changes nothing else until you assign it back.

---

## More vector maths

Dot and cross products, distances, angles, rotation, reflection, `MoveTowards`, `Lerp` and more
are in [`mathT`](mathT.md#vector2):

```lua
local d = mathT.Vector3Distance(a, b)
local facing = mathT.Vector2ToAngle(Vector2(dir.x, dir.z))
local pos = mathT.Vector3MoveTowards(pos, target, speed * GameTime.deltaTime)
```
