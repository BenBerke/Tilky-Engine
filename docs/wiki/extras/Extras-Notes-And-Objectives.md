# Notes and Objectives

The prefabs on this page are in `Extras/Prefabs/Story`.

## Notes and terminals

A **Note** lies on the floor and a **Terminal** hangs on [a wall](README.md#hang-one-on-a-wall). The player presses **E** to read them.

Both use the same **Conversation** script as people do, so everything on [Talks and shops](Extras-Talks-And-Shops.md) works here too. A
terminal can have a menu:

```
WELCOME.
> Read the log -> log
> Open the gate -> gate
> Log out
# log
DAY 15: The gate is not stable.
# gate
! Open Gate
GATE OPENED.
```

Give the gate's sector a **Lua Signal** event with the name `Open Gate` that calls a **Door** dispatch, and the terminal opens it.

## Objectives

An **Objective** is one line in the top right corner that says what to do.

![An objective in the corner](../images/extras-objective.jpg)

1. Drag an **Objective** into the level. It's invisible in the game, so it can stand anywhere.
2. Write its **Text**, such as `Find the generator`.
3. Decide how it gets done:
   - **By going somewhere:** tick **Complete When Reached**, and put the Objective at that place. The player has to walk into
     its **Collider**, so make that as big as the doorway or the room.
   - **By anything else:** add a **Lua Signal** event to the Objective that calls its **Complete Objective** dispatch. The signal
     can come from a talk, a keypad, an arena or a crate.

A finished objective turns green, stays for 3 seconds and goes away.

### One after another

1. Drag in a second **Objective** and turn off its **Show At Start**.
2. On the first one, set **Next** to the second.

When the first is done, the second appears. If the player does the second one before it's shown, that works too: it's ticked
off at once and doesn't come back.

Several can be on the screen at the same time. They stand below each other.

| Field | What it does |
|---|---|
| **Text** | The line |
| **Show At Start** | Shows it when the level starts. Off: it waits for **Next** or for its **Show Objective** dispatch. |
| **Complete When Reached** | Done when the player walks into it. Only works while it's shown. |
| **Next** | The Objective that comes after it |
| **Complete Signal** | A Lua Signal it sends when it's done |
| **Done Seconds** | How long it stays after it's done |

## Money

**Coins** give the player $10. The amount is in the **Pick Up** dispatch that changes the variable `Money`. The dispatch next to it has the message, so
change both.

Money is an ordinary [event variable](../guide/11-How-The-Kit-Works.md). Any dispatch can add to it, such as one that pays the player when
an arena is finished.

Money goes back to 0 when the **Modern Player** dies or starts a new game. The classic **Player** doesn't know about money and keeps it. To
change that, add a **Pistol Start** dispatch to the Player that sets `Money` to 0.

---

Next: [Arenas, bosses and the companion](Extras-Fights.md)
