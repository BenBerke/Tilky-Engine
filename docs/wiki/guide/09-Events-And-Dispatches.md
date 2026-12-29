# 9. Components, Events and Dispatches

This page explains how the objects in your level are built, and how to connect them without writing code.

## Components

An entity is a list of **components**, and each component gives it one ability.

| Component | What it adds |
|---|---|
| **Transform** | A position, rotation and scale |
| **Sprite** | A 2D image |
| **Flipbook** | Sprite animations |
| **Collider** | A shape used for collisions |
| **Rigidbody** | Gravity and movement |
| **Monster AI** | Health, and senses that notice the player |
| **Pathfinder** | Walking around obstacles |
| **Player Controller** | Keyboard and mouse control |
| **Camera** | The view the game is seen through |
| **Custom Script** | Behaviour written in code |

A candle only needs a Transform and a Sprite, while an enemy uses many more components. Double-click **Prefabs/Enemies/Zombie** to
see an example.

**Add Component** at the bottom of the inspector adds one, and the **⋮** on a component removes it.

Colliders have an important setting called **Is Trigger**. When it's off, the entity is solid. When it's on, other entities can pass
through it, but the contact is still detected. Pickups and walk-over triggers use this.

## Events and dispatches

**An event detects that something has happened. A dispatch is an action that runs in response.**

```
   EVENT                             DISPATCH
   The player touched me      --->   Add 10 to Health
   The player pressed Use     --->   Open this door
   The boss died              --->   Open the exit gate
```

Entities, walls, linedefs, sector floors and the level itself can have both. You'll find them in the inspector.

Open **Prefabs/Pickups/Health/Medikit** to see how they fit together. It has a **Collide** event:

| Setting | Value | Meaning |
|---|---|---|
| **Filter Tags** | `Player` | Only the player sets it off |
| **Condition** | `Health` less than 100 | Nothing happens at full health |
| **Max Triggers** | 1 | It only works once |
| **Call** | **Pick Up** on this entity | Run the dispatches named Pick Up |

Below it are the dispatches named **Pick Up**. They add 25 to `Health`, play a sound, show a message and destroy the
medikit. Several dispatches can share a name, and calling the name runs them all.

## Add an event and a dispatch, step by step

This example makes a door open when the player walks into a room. You need a room and, next to it, a thin sector whose ceiling is at the same
height as its floor. That's the closed door.

**First, add the dispatch to the object that should do something.** Here, that's the door:

1. Press **R** for Sector Mode and right-click the door's sector. Type `My Door` in **Name**, so you can find it in lists.
2. In the inspector, open **Floor 1**, then **Dispatches**. On an entity or a wall, **Dispatches** is directly in the inspector.
3. Click **Add dispatch...** and choose **Door**. It's added with the name `Door`. You can type another name in **Name**.
4. Set **Door Type** to **Open and Stay**.

**Then, add the event to the object that notices something.** Here, that's the room:

5. Right-click the room's sector. Open **Floor 1**, then **Events**.
6. Click **Add event...** and choose **Entity Enter**.
7. Set the filter to **Include**, then add `Player` to **Filter Tags**. Only the player sets off the event now. Otherwise, enemies could open
   the door too.
8. Set **Tag** to **(no tag)**. New events are linked to the first event tag in the project, so without this step the event would also trigger
   everything that uses that tag.
9. Click **+ Add Direct Call**. In **Call**, choose **A specific sector...**, then pick `My Door` from the list below it or click **Pick** and click
   the door on the map.
10. In **Dispatch**, choose `Door`. The text below it should say **1 dispatch will run**. If it says **(missing)**, the target has no dispatch
    with that name.

Press **P** and walk into the room.

### What to choose in Call

| **Call** | Runs dispatches on |
|---|---|
| **This entity**, **This floor**, **This wall** | The object that has the event |
| **A specific entity...**, **sector...**, **wall...**, **linedef...** | One object that you pick |
| The entity that set off the event. The text depends on the event, such as **the entity that entered**. | Whatever caused the event, usually the player or an enemy |
| **everything tagged...** | Every entity and floor with the tag you choose |

Use **+ Add Direct Call** again to make the same event call something else as well.

### React to a Lua Signal

Scripts can send a named message to the whole level, called a **Lua Signal**. Many of the kit's prefabs do this. For example, **Boss Death** sends
`Boss Death` when the last enemy of a kind dies. To react to one:

1. Add the dispatch to the object that should do something, as above.
2. On the same object, add a **Lua Signal** event.
3. Type the signal's name in **Signal Name**, exactly as it's sent.
4. Set **Tag** to **(no tag)** and click **+ Add Direct Call**. Leave **Call** on **This entity** or **This floor**, and choose the **Dispatch**.

## Connecting events to dispatches

An event can reach a dispatch in two ways.

**By name.** The event calls a dispatch on a target you choose: this entity, the **instigator** (whoever set the event off), one
particular thing in the level, or everything with a certain tag. The Medikit works this way. Use **+ Add Direct Call**.

**By event tag.** The event sends on a tag, such as `Switch 1`, and every dispatch with that tag runs, wherever it is. It works
like a radio channel. Use this to connect things across a level.

You make new event tags in **Project Settings > Event Tags**.

## Try it: a switch that opens a door

1. Drag **Prefabs/Level Logic/Switch** into a room. Click **Snap to Wall** in its inspector and right-click a wall. It already
   sends on the tag `Switch 1` when the player presses it.
2. Draw a thin sector between two rooms, as on [page 6](06-Doors.md), but don't use Make Door.
3. Set its **Ceiling Height** to the same value as its **Floor Height**, so it starts shut.
4. Under **Floor 1**, open **Dispatches** and add a **Door**.
5. Set **Door Type** to **Open and Stay**, and **Tag** to `Switch 1`.

Press **P** and use the switch. For a second switch and door, make a new event tag and set it on both.

## Try it: a monster that appears

1. In Entity Mode (**E**), place an enemy, right-click it and untick **Enabled** at the top of the inspector. It's now missing from the game until
   something enables it.
2. Add an **Enable** dispatch to it, with its **Tag** set to `Trigger 1`.
3. Drag a **Walk Over Trigger** from **Prefabs/Level Logic** into a doorway. It sends on `Trigger 1`.

Walk through the doorway and the monster appears. The trap in Level 3 uses a trigger to open three doors at once.

## Recipe: start a crusher with a switch

1. Put the **Crusher** preset on a sector, and leave **Start On Level Start** off.
2. Under **Floor 1 > Dispatches**, find **Start Crusher** and set its **Tag** to `Switch 1`.
3. Place a **Switch**.

The preset has more dispatches you can use in the same way:

| Dispatch | What it does |
|---|---|
| **Start Crusher** | Goes down and up until it's stopped |
| **Stop Crusher** | Stops where it is |
| **Crush Once** | One trip down and back up |
| **Lower And Crush** | Goes down and stays there |
| **Raise Crusher** | Goes back up and stays there |
| **Raise Floor And Crush** | Raises the floor towards the ceiling instead |

## Variables

A **variable** is a number with a name. The kit keeps `Health`, `Bullets`, `HasRedKey` and everything like them in variables
that last from level to level. You'll find them in **Project Settings > Global Event Variables**.

- An event's **Condition** can check one.
- A **Set Variable** dispatch can set one, or add to it.
- A UI text can show one on the screen.

## Running dispatches in sequence

Click **+ Add Next Dispatch** on a dispatch to run another one after it. You choose what to call, how long to wait and when to go on:
**Always**, only if a **Variable** has a certain value, by **Chance**, or only if something **Has Tag**.

Here's a spawner that sends a Zombie every 10 seconds until `WavesLeft` runs out, then opens a door:

```
   Spawn Wave:   Spawn Prefab (Zombie)
   Spawn Wave:   Set Variable, WavesLeft, subtract 1
                   next: "Spawn Wave" after 10 seconds, if WavesLeft > 0
                   next: "Open Door",                   if WavesLeft = 0
```

[Page 16](16-More-Engine-Features.md) lists every event and dispatch.

---

Next: [Finish your game](10-Finish-Your-Game.md)
