# Talks and Shops

People stand in your level, and the player presses **E** to talk to them. The game stands still while they talk.

| Prefab in `Extras/Prefabs/People` | What it is |
|---|---|
| **Talking Marine** | A talk with answers to pick |
| **Shopkeeper** | Sells things for Money |
| **Wounded Marine** | Gives the player a shotgun, once |
| **Patrolling Marine** | Walks a round, and can be talked to |

The **Companion** is on [the fights page](Extras-Fights.md#the-companion).

## Keys during a talk

| Key | |
|---|---|
| **E**, **Enter** or left click | Shows the rest of the text, then goes on |
| **W** / **S**, the arrow keys or the mouse wheel | Choose an answer |
| **1** to **6** | Pick that answer right away |

## Write your first talk

1. Drag a **Talking Marine** into a room.
2. On its **Conversation** script, change **Speaker** to a name, or leave it empty for none.
3. Open **Lines** and remove what's there.
4. Click **+ Add** for each thing to say, and type one per row.
5. Press **P**, walk up and press **E**.

Rows are said from the top down. After the last one the talk ends.

## Answers

A row that starts with `>` is an answer. What comes after `->` is the **label** where the talk goes on, and a row that
starts with `#` is a label:

```
Do you need anything?
> Where is the exit? -> exit
> No, thanks.
# exit
North, behind the red door.
```

- An answer without `->` ends the talk.
- A talk that runs into a `#` row ends there. So each part stops by itself, and one never runs into the next.
- To go back to the question, give it a label too and jump there with a `->` row:

```
# start
What do you want to know?
> Who are you? -> who
> Nothing.
# who
I'm the engineer.
-> start
```

Keep it to six answers or fewer. The box has no room for more, and only the first six have a number key.

## Every kind of row

| Row | What it does |
|---|---|
| `Hello there.` | Says it |
| `> Yes -> yes` | An answer that goes on at `# yes` |
| `# yes` | A label |
| `-> yes` | Goes on at `# yes` |
| `= after` | From now on, talking to them starts at `# after` |
| `+ Medikit` | Hands over a prefab from **Items** |
| `$ 25 -> poor` | Takes 25 Money. With less than that, it takes nothing and goes on at `# poor`. |
| `! Open Vault` | Sends the Lua Signal `Open Vault` ([what's that?](README.md#how-the-parts-talk-to-each-other)) |
| `@ Doctor` | Changes the name above the text, for a talk between two people |

## Give something, once

Put the prefab into **Items**, and name it in a `+` row:

```
Take this. You need it more than I do.
+ Shotgun
= after
# after
Good luck out there.
```

`= after` is what makes it happen only once. Without it, the player gets a shotgun every time.

The name after `+` is the prefab's name, such as `Medikit` or `Ammo Box`. Use the ones that lie on the floor (`Prefabs/Pickups` and
`Prefabs/Weapons/Pickups`), not the ones in **In Hand**. The item lands on the player, who picks it up at once. If they can't use it, such as a
Medikit at full health, it stays on the floor.

## A shop

![The shop](../images/extras-shop.jpg)

A shop is a talk with prices. For each thing on sale you need an answer, and a label with a `$` row and a `+` row:

```
What will it be?
> Medikit, $25 -> medikit
> Nothing.
# medikit
$ 25 -> poor
+ Medikit
A pleasure.
# poor
Come back with more money.
```

1. Drag in a **Shopkeeper**.
2. Add what you sell to **Items**.
3. Change the answers and prices in **Lines**. The price in the answer is only text. The `$` row is what the player pays.
4. Give the player a way to earn. [Coins](Extras-Notes-And-Objectives.md#money) are $10 each.

**Show Money** puts the player's money in the corner of the box.

## A guard on patrol

The **Patrolling Marine** walks to each of the **Stops** on its **Patrol** script, and starts again after the last one.

Each stop is counted from where you put the guard: `200, 0, 0` is 200 units along the map's X, and `0, 0, 0` is
the starting place. **Wait At Stop** is how many seconds they stand there. Keep the way between two stops clear.

## All the settings

On the **Conversation** script:

| Field | What it does |
|---|---|
| **Speaker** | The name above the text |
| **Portrait** | A picture beside the text |
| **Lines** | The talk |
| **Items** | Prefabs that a `+` row may hand over |
| **Show Money** | Shows the player's money |
| **Next Key** | The key that goes on. **Enter** and left click always work too. |
| **Letter Delay** | Seconds for each letter. 0 shows everything at once. |
| **Typing Sound**, **Open Sound** | Leave empty for silence |
| **Box Color**, **Text Color**, **Text Size** | The look |
| **Letters In Row** | Where lines break. Lower it when you raise **Text Size**. |

## Make anything talk

The script isn't only for people. To make a statue talk:

1. Give it a **Collider**.
2. Add the script `Extras/Scripts/Story/Conversation`.
3. Add a **Receive Ray** event of the type **Interact**, for the player.
4. Let the event call a **Call Function** dispatch with the function `Talk`.

## If something goes wrong

| What you see | What to check |
|---|---|
| The talk ends too early | It ran into a `#` row, or a label is spelled differently. The console names a label it can't find. |
| Nothing is handed over | The prefab isn't in **Items**, or its name after `+` is different |
| They give it again and again | Add a `= label` row |
| Text runs out of the box | Split it over two rows, or lower **Letters In Row** |

---

Next: [Notes and objectives](Extras-Notes-And-Objectives.md)
