# World Objects

The prefabs on this page are in `Extras/Prefabs/World`.

## Crates and glass

A **Crate** and a **Glass Pane** break when they're shot, hit or blown up.

| Setting | Where |
|---|---|
| How much they take | **Health** on the **Monster AI** component. The crate has 20 and the glass 5. |
| What falls out | **Drops**. One of them, at random. |
| How often | **Drop Chance**, in percent |
| Set something off | **Broken Signal** sends a Lua Signal |

The Monster AI component is only there so they can be hurt. They don't think or move.

To fill a window, put a Glass Pane in it and set its **Scale**. At a scale of 1 it's 64 by 64 units. A crate is 48 on each side.

## Keypad

The player types a code with the number keys and presses **Enter**.

1. Draw the door as a thin sector between two rooms, and set its **Ceiling Height** to its **Floor Height** so it's shut. Don't use **Make Door**, or
   the player can open it by hand.
2. Hang a **Keypad** [on the wall](README.md#hang-one-on-a-wall) next to it.
3. Set its **Code**. Only digits work.
4. Set **Door** to the door's sector.
5. Tell the player the code somewhere, such as in a [Note](Extras-Notes-And-Objectives.md#notes-and-terminals).

It doesn't have to be a door. Leave **Door** empty, and let something listen for its **Open Signal**.

## Automatic Door

A door that opens when the player comes near and shuts behind them.

1. Draw a shut door sector, as for the Keypad.
2. Drag an **Automatic Door** inside it.

It finds its sector by itself. Its **Collider** is how near the player has to come, **Speed** is how fast it moves and **Stay Open** is how
long it waits. It never shuts on somebody.

## Checkpoint

Saves the game when the player walks past, once. The save goes into the **Autosave** slot, so it's in the Load Game menu.

Put checkpoints in doorways, where nobody can miss them, and before a fight rather than in the middle of one.

## Jump Pad

Throws whoever steps on it into the air, enemies too.

| **Up** | About how high |
|---|---|
| 600 | 145 units |
| 750 | 230 units |
| 900 | 330 units |

**Forward** pushes as well, the way the pad is turned. Make the ceiling high enough, and give the landing place some room, because the player slides
on a little after landing.

## Moving Platform

Goes back and forth, and carries whoever stands on it. It's 128 by 128 units.

1. Drag it to where it starts. Turn **Snap to Floor** off if it starts above the floor.
2. Set **Move** to where it goes, counted from there. `0, 0, 256` is 256 units along the map's Z, and `0, 128, 0` is
   a lift.
3. **Seconds** is the time for one way, and **Wait** is the pause at each end.

To let the player start it, turn off **Moves At Start** and call its **Start Platform** dispatch from a switch. With **Only Once** it goes
there and stays, like a bridge. **Stop Platform** stops it.

## Security cameras

![Looking through a security camera](../images/extras-camera.jpg)

1. Drag in a **Security Camera**, turn **Snap to Floor** off, and raise it to just below the ceiling.
2. Turn it to aim it. **Pitch** on its **Camera** component tilts it down.
3. Hang a **Security Monitor** [on a wall](README.md#hang-one-on-a-wall) somewhere else.

Press **E** on the monitor to look. **A** and **D** change cameras, and **E** leaves. The game goes on meanwhile, and the player is
thrown out when they get hurt.

A monitor shows every camera in the level. To choose them, add them to its **Cameras**, and write what each one is called into
**Names** in the same order. On the camera, **Turn** is how far it swings and **Seconds** is how long a swing takes.

Light the rooms the cameras look at. A dark room is only a dark picture.

---

Next: [The Modern Player](Extras-Modern-Player.md)
