# 6. Add a Door

A door is a thin sector between two rooms. It starts shut, with its ceiling on its floor. When you press **E** on it, the
ceiling rises.

```
   From above:

   +-----------+---+-----------+
   |           | D |           |
   |  Room A   | O |  Room B   |
   |           | O |           |
   |           | R |           |
   +-----------+---+-----------+
```

## Build one

You need two rooms with a gap of 32 between them.

1. In Sector Mode (**R**), pick the Rectangle tool (**2**) and draw a rectangle in the gap, 128 wide. It has to touch both
   rooms.
2. Right-click the new sector and type `My Door` in the name field at the top of the inspector.
3. Set its **Floor Height** to match the rooms.
4. Click the **⋮** on the **Floor 1** header and choose **Make Door...**
5. Set the options:
   - **Lip** is how far below the neighbouring ceilings the open door stops. Try `8`.
   - **Wait** is how many seconds it stays open.
   - **Textures** are the pictures for the door, its side tracks, its ceiling and its floor.
6. Click **Make Door**.

Press **P**, walk up to it and press **E**.

To change a texture later, press **G** for Geometry Mode, right-click the wall that faces the room and use its **Top** tab. `Textures/Doors` has the
door pictures, and `DOORTRAK` for the sides.

## Change how it works

**Make Door** adds a **Door** dispatch to the sector, and that's where the rest of the settings are. In Sector Mode,
right-click the sector and open **Dispatches** under **Floor 1**. There you can change the sounds, the speed, whether enemies can open it
(**Pathfinders Can Open**) and the **Door Type**:

| Door Type | What it does |
|---|---|
| **Open, Wait, Close** | The normal door |
| **Open and Stay** | Opens and never closes |
| **Close, Wait, Open** | Shuts an open door for a while |
| **Close and Stay** | Shuts an open door for good |
| **Toggle** | Opens if it's shut, and closes if it's open |

## Lock it with a key

1. In the **Door** dispatch, tick **Locked**.
2. Set **Required Tag** to `RedKey`. The others are `BlueKey` and `YellowKey`.
3. In **Locked Message**, type `You need a red key to open this door.`
4. Set **Locked Sound** to `Sounds/Player/no way.wav`.
5. Drag **Red Key** from `Prefabs/Pickups/Keys` to somewhere the player can reach first.

The door now stays shut until the player has the key. A red skull works too. **Level 2 - Keys** has a full example.

## If something goes wrong

| What you see | What to check |
|---|---|
| Nothing happens when you press E | Stand within 64 units and look straight at the door. Something in front of it can also block the press. |
| It only opens a little | A door opens up to the lowest ceiling next to it. Raise the ceilings of both rooms. |
| You can't fit through | Make the door wider, or raise the ceilings on both sides |

---

Next: [Add a lift](07-Lifts.md)
