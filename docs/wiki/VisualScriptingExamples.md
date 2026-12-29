# Visual Scripting Examples

This page contains four small example [Visual Scripts](VisualScripting.md). For each one, create the variables in the **Variables** tab
first, then add the blocks.

## A coin

A spinning coin that the player can collect. When collected, it shows a message and disappears.

![The coin's blocks](images/visual-scripting-coin.png)

**Attach to:** an entity with a **Sprite** or **Model**, and a **Collider** with **Is Trigger** ticked.

| Variable | Type | Starts as | Public |
|---|---|---|---|
| `degreesPerSecond` | `number` | `90` | yes |
| `angle` | `number` | `0` | no |

- `On Update` runs every frame. Multiplying by `Delta Time` makes the speed per second, not per frame.
- `Quaternion From Euler` turns three angles into a rotation. The middle one turns the coin around, like a spinning top.
- `Other` is the entity that touched the coin. `Has Tag "Player"` ensures that monsters can't collect it.
- `Destroy` comes last because destroying the entity also removes the script.

The rotation isn't visible on sprites that always face the camera, so use a model for this example.

## An automatic door

A door that opens when the player approaches and closes when they leave. The door is a separate sector between two rooms, and is closed
when its ceiling is lowered to the floor.

![The door's blocks](images/visual-scripting-autodoor.png)

**Attach to:** the door's **sector**. Then pick the player as **Player** in the inspector.

| Variable | Type | Starts as | Public |
|---|---|---|---|
| `player` | `Entity` | | yes |
| `openDistance` | `number` | `64` | yes |
| `openHeight` | `number` | `128` | yes |
| `closedHeight` | `number` | `0` | yes |
| `speed` | `number` | `128` | yes |

- `Distance To Sector` is the distance between the player and the door. It is `0` while the player is in the doorway, so the door doesn't
  close on them.
- The two heights are the ceiling's open and closed positions. Set `closedHeight` to the height of the door's floor.
- The `1` is which floor of the sector to move. Only sectors with several floors have more.
- The `Collision` field stays empty. It sets what happens when the ceiling hits an entity, such as a monster in the doorway.

For ordinary doors you don't need a script: see [Doors](guide/06-Doors.md).

## Timed lamps

A floor switch that turns on several lamps, then turns them off again after 5 seconds.

![The lamps' blocks](images/visual-scripting-lamps.png)

**Attach to:** the switch, an entity with a **Collider** with **Is Trigger** ticked.

| Variable | Type | Starts as | Public |
|---|---|---|---|
| `lamps` | List of `Entity` | | yes |
| `seconds` | `number` | `5` | yes |

Make a few entities with a **Light**, and untick them in the inspector so they start off. On the switch, open **Lamps**, press
**+ Add** for each one and pick them.

`Enabled` turns a whole entity on or off, so this works for anything: platforms, monsters, particles.

## A price list

A function that looks up an item's price in a dictionary.

![The price list's blocks](images/visual-scripting-shop.png)

**Attach to:** any entity.

| Variable | Type | Public |
|---|---|---|
| `prices` | Dictionary, keys `string`, values `int` | yes |

1. Add the `function` block, name it `PriceOf`, and give it a parameter `item` of type `string`.
2. If the dictionary has the item, it returns the price. Otherwise, it returns `0`.
3. `On Start` tests the function. With a key `apple` and the value `5` under **Starts as**, the console says `An apple costs 5`.

Another script can ask for a price with `call PriceOf of script ... with "apple"`.
