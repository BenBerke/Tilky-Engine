# 9. Components, Events and Dispatches

This page shows what's inside the things you've been placing, and how to connect them to each other without code.

## Components: what a thing is

An entity is a list of **components**, and each component gives it one ability.

| Component | What it adds |
|---|---|
| **Transform** | A position, rotation and scale |
| **Sprite** | A picture |
| **Flipbook** | Animation for that picture |
| **Collider** | A body that takes up space |
| **Rigidbody** | Gravity and movement |
| **Monster AI** | Health, and senses that notice the player |
| **Pathfinder** | Walking around obstacles |
| **Player Controller** | Keyboard and mouse control |
| **Camera** | The view the game is seen through |
| **Custom Script** | A piece of code |

Double-click **Prefabs/Enemies/Zombie** to see one. A candle is only a Transform and a Sprite. A Zombie has more
components, but it's the same kind of thing.

**Add Component** at the bottom of the inspector adds one, and the **⋮** on a component removes it.

The **Is Trigger** setting on a Collider is worth knowing. When it's off, things bump into the entity. When it's on, they
pass through, but the entity notices. Pickups and walk-over triggers have it on.

## Events and dispatches: what a thing does

**An event is something that happens. A dispatch is something to do about it.**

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

## Connecting two things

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

## Doing things in order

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
