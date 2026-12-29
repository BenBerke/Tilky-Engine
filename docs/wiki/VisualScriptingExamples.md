# Visual Scripting Examples

Four small [Visual Scripts](VisualScripting.md) to build yourself. Make the variables first, in the **Variables** tab, then the
blocks.

## A coin

It spins. When the player touches it, a message shows and the coin is gone.

![The coin's blocks](images/visual-scripting-coin.png)

**Attach to:** an entity with a **Sprite** or **Model**, and a **Collider** with **Is Trigger** ticked.

| Variable | Type | Starts as | Public |
|---|---|---|---|
| `degreesPerSecond` | `number` | `90` | yes |
| `angle` | `number` | `0` | no |

- `On Update` runs every frame. Multiplying by `Delta Time` makes the speed per second, not per frame.
- `Quaternion From Euler` turns three angles into a rotation. The middle one turns the coin around, like a spinning top.
- `Other` is what touched the coin. `Has Tag "Player"` makes sure a monster can't take it.
- `Destroy` comes last, because the script goes with its entity.

A sprite that always faces the camera doesn't show the spinning. A model does.

## An automatic door

A door that opens when the player comes close and closes when they leave. The door is a sector of its own, between two rooms:
closed when its ceiling is down at the floor.

![The door's blocks](images/visual-scripting-autodoor.png)

**Attach to:** the door's **sector**. Then pick the player as **Player** in the inspector.

| Variable | Type | Starts as | Public |
|---|---|---|---|
| `player` | `Entity` | | yes |
| `openDistance` | `number` | `64` | yes |
| `openHeight` | `number` | `128` | yes |
| `closedHeight` | `number` | `0` | yes |
| `speed` | `number` | `128` | yes |

- `Distance To Sector` is how far the player is from the door. It is `0` while they stand in the doorway, so the door doesn't close
  on them.
- The two heights are where the ceiling goes. Set `closedHeight` to the height of the door's floor.
- The `1` is which floor of the sector to move. Only sectors with several floors have more.
- The `Collision` field stays empty. It sets what happens when the ceiling hits somebody, such as a monster in the doorway.

For ordinary doors you don't need a script: see [Doors](guide/06-Doors.md).

## Timed lamps

Step on a switch and several lamps go on, then off again after 5 seconds.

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

A function that looks up what something costs, with a dictionary filled in the inspector.

![The price list's blocks](images/visual-scripting-shop.png)

**Attach to:** any entity.

| Variable | Type | Public |
|---|---|---|
| `prices` | Dictionary, keys `string`, values `int` | yes |

1. Add the `function` block, name it `PriceOf`, and give it a parameter `item` of type `string`.
2. If the dictionary has the item, it returns its price and stops there. Otherwise it goes on and returns `0`.
3. `On Start` tries it out: with a key `apple` and the value `5` in the inspector, the console says `An apple costs 5`.

Another script can ask for a price with `call PriceOf of script ... with "apple"`.
