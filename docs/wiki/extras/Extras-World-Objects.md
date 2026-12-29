# World Objects

The prefabs on this page are in `Extras/Prefabs/World`.

## Crates and glass

**Crates** and **Glass Panes** break when they are shot, hit or caught in an explosion. Drag one into a room to use it.

### Choose what a crate drops

1. Press **E** for Entity Mode and right-click the crate.
2. On its **Breakable** script, open **Drops**. It already contains bullets, shells and a Stimpack.
3. To add an item, click **+ Add** and drag a prefab from `Prefabs/Pickups` onto the new row. When the crate breaks, one item from the list is
   chosen at random.
4. Set **Drop Chance** to how often it drops something, as a percentage. The default is 60 for crates. At 100, it always drops an item.

### Trigger something when it breaks

1. On the **Breakable** script, type a name in **Broken Signal**, such as `Crate Broken`.
2. Give the object that should react a **Lua Signal** event with the same name. For a door, follow
   [Make a door open when a signal is sent](README.md#make-a-door-open-when-a-signal-is-sent).

### Fit glass into a window

1. Draw the window as a thin sector between two rooms, with its floor raised and its ceiling lowered.
2. Drag a **Glass Pane** into it. Rotate it so that it faces the rooms.
3. Adjust its **Scale**. At a scale of 1, it measures 64 by 64 units. For a window 128 units wide and 64 high, set X to 2 and Y to 1.

| Setting | Description |
|---|---|
| **Health** (on the **Monster AI** component) | The damage it can take. The default is 20 for crates and 5 for glass. |
| **Drops** | The prefabs that can drop |
| **Drop Chance** | The chance of dropping an item, as a percentage |
| **Debris**, **Sound** | The particles and the sound when it breaks |
| **Broken Signal** | The Lua Signal sent when it breaks |

The Monster AI component is only used to give these objects health. It doesn't make them move or attack. Crates are 48 units on each side.

## Keypad

The player looks at a keypad, presses **E** and types a code with the number keys. **Enter** confirms it, **Backspace** deletes a digit, and
**E** or **Esc** closes it.

**1. Build the door.** Follow [Build a closed door sector](README.md#build-a-closed-door-sector) and name it `Vault Door`. The Keypad moves the
sector itself, so you don't need to add any events or dispatches to it.

**2. Add the Keypad.** Drag `Keypad` from `Extras/Prefabs/World` into the room and [mount it on the wall](README.md#hang-one-on-a-wall) next to
the door.

**3. Connect them.** Right-click the Keypad in Entity Mode and find its **Keypad** script:

1. Set **Code**, such as `7302`. It can only contain digits. The default is `1234`.
2. Click **Pick** next to **Door**, then click the door sector on the map.

**4. Tell the player the code.** Place a [Note](Extras-Notes-And-Objectives.md#add-a-note) somewhere in the level and write the code in its
**Lines**.

**5. Test it.** Press **P** and enter the code. The door opens and stays open.

### Use a keypad for something else

When the code is correct, the Keypad also sends the Lua Signal in **Open Signal**, which is `Keypad Opened` by default. To trigger something
other than a door, leave **Door** empty and give the other object a **Lua Signal** event with that name. See
[Use a signal for something else](README.md#use-a-signal-for-something-else).

If the level has more than one keypad, give each one a different **Open Signal**.

| Field | Description |
|---|---|
| **Code** | The correct code |
| **Door**, **Door Speed** | The sector to open, and how fast it moves |
| **Open Signal** | The Lua Signal sent when the code is correct |
| **Hint** | The text shown above the code |

## Automatic Door

An automatic door opens when the player approaches and closes behind them.

1. Follow [Build a closed door sector](README.md#build-a-closed-door-sector).
2. Drag `Automatic Door` from `Extras/Prefabs/World` onto that sector. Place it inside the door, not in front of it. It finds the sector it's
   in, so you don't need to connect anything.
3. Press **P** and walk up to the door.

If the door sector is too thin to place it accurately, put it nearby, then click **Pick** next to **Door** on its **AutomaticDoor** script and
click the door sector on the map.

| Setting | Description |
|---|---|
| **Radius** on its **Collider** | How close the player must be. The default is 96 units. |
| **Speed** | How fast the door moves |
| **Stay Open** | How long it stays open after the player leaves, in seconds |

The door won't close while someone is standing in it. It doesn't open for enemies.

## Checkpoint

A checkpoint saves the game the first time the player reaches it.

1. Drag `Checkpoint` from `Extras/Prefabs/World` into a doorway or corridor that the player has to pass through.
2. Press **P** and walk past it. The message "Checkpoint" appears and its light turns on.

The save is stored in the **Autosave** slot. The player loads it from **Load Game** in the pause menu or the main menu. The slot only holds one
save, so each checkpoint replaces the previous one.

The game is saved when the player comes within the **Radius** of its **Collider**, which is 64 units. Increase it if the player could walk past.
Position checkpoints before a fight rather than in the middle of one.

## Jump Pad

A jump pad launches the player or any enemy that steps on it.

1. Drag `Jump Pad` from `Extras/Prefabs/World` into a room.
2. Select it and set **Up** on its **JumpPad** script to the height you need:

   | **Up** | Approximate height |
   |---|---|
   | 600 | 145 units |
   | 750 (default) | 230 units |
   | 900 | 330 units |

3. To also push the player sideways, such as onto a ledge, rotate the pad towards the ledge and set **Forward**. Start with 200. At 0, the player
   goes straight up.
4. Press **P** and test it. Adjust **Forward** until the player lands in the right place.

Make sure the ceiling is higher than the jump, and leave extra space in the landing area because the player keeps sliding briefly after
landing.

## Moving Platform

A moving platform travels back and forth between two points and carries anyone standing on it. It measures 128 by 128 units.

1. Drag `Moving Platform` from `Extras/Prefabs/World` to its starting position and select it.
2. If it should start above the floor, turn **Snap to Floor** off in the inspector and raise the **Y** value of its **Position**.
3. On its **MovingPlatform** script, set **Move** to the distance it travels from its starting position. X and Z are the two directions on the
   map, and Y is height:

   | **Move** | Result |
   |---|---|
   | `0, 0, 256` | Travels 256 units along the map's Z axis |
   | `256, 0, 0` | Travels 256 units along the map's X axis |
   | `0, 128, 0` | Goes up 128 units, like a lift |

4. Set **Seconds** to the travel time in one direction, and **Wait** to the pause at each end.
5. Press **P**. The platform starts moving by itself.

### Start it with a switch

1. Untick **Moves At Start** on the script, so the platform waits.
2. Drag a **Switch** from `Prefabs/Level Logic` into the level and mount it on a wall. When pressed, it runs everything with the event tag
   `Switch 1`.
3. Select the platform, open **Dispatches** and open `Start Platform`. The prefab already has this dispatch.
4. Set its **Tag** to `Switch 1`.

To make it travel once and stay there, such as for a bridge, tick **Only Once**. The `Stop Platform` dispatch stops it where it is.

## Security cameras

![Looking through a security camera](../images/extras-camera.jpg)

You need at least one **Security Camera** and one **Security Monitor**. A monitor finds the cameras in the level by itself.

**1. Add a camera.**

1. Drag `Security Camera` from `Extras/Prefabs/World` into the room you want to show, and select it.
2. Turn **Snap to Floor** off in the inspector, then raise the **Y** value of its **Position** to just below the ceiling.
3. Change its **Rotation** so that it faces the area you want to show.
4. Set **Pitch** on its **Camera** component to tilt it. The default of -25 looks down.
5. On its **SecurityCamera** script, **Turn** sets how many degrees it rotates to each side, and **Seconds** sets how long a full sweep takes. Set
   **Turn** to 0 to keep it still.

**2. Add a monitor.** Drag `Security Monitor` into another room and [mount it on a wall](README.md#hang-one-on-a-wall).

**3. Test it.** Press **P** and use the monitor with **E**. **A** and **D** switch between cameras, and **E** exits. The game continues while the
monitor is in use, and taking damage closes it.

### Choose which cameras a monitor shows

1. Select the monitor and open **Cameras** on its **SecurityMonitor** script.
2. Click **+ Add** for each camera, click **Pick**, then click the camera on the map.
3. To give them names on the screen, open **Names** and add one row per camera, in the same order.

Make sure the rooms being filmed are well lit, or the player won't be able to see anything on the monitor.

---

Next: [The Modern Player](Extras-Modern-Player.md)
