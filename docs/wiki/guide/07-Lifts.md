# 7. Add a Lift

A lift is a sector whose floor moves. This one starts level with a high ledge. When you press **E** on it, it comes down,
waits for you to step on, and goes back up.

```
   From the side:
                          +--------+---------------------
                          |  Lift  |  Ledge (floor 160)
                          |  160   |
   -----------------------+--------+---------------------
     Room (floor 0)
```

## Build one

1. Start with a room that has its floor at `0` and its ceiling at `384`.
2. Leave a gap of 128, then draw a second room. Set its **Floor Height** to `160` and its **Ceiling Height** to `384`. This is
   the ledge.
3. Draw a sector in the gap, 128 wide and touching both rooms. Give it the same heights as the ledge, and name it
   `My Lift`.
4. Click the **⋮** on its **Floor 1** header and choose **Make Lift...**
5. Leave **Motion** on **Down, Wait, Up**.
6. Choose what sets it off:
   - **Use Its Walls:** pressing **E** on its side brings it down. Tick this.
   - **Step On It:** walking onto it does the same, so it also takes you down from the ledge. Tick this too.
   - **On Level Start:** it moves by itself from the beginning. Leave this off.
7. Click **Make Lift**.

Press **P**. The lift looks like a raised wall. Press **E** on it, step on, and ride up.

To make it look like a lift, press **G** for Geometry Mode, right-click the wall that faces the room and put `Textures/Technology/PLAT1` in its **Bottom**
tab. Give its floor `Textures/Floors/STEP2`.

## Other motions

| Motion | What it does |
|---|---|
| **Down, Wait, Up** | Comes down, waits and goes back up |
| **Up, Wait, Down** | Goes up, waits and comes back down |
| **Back and Forth** | Never stops. Tick **On Level Start** with it. |
| **Down and Stay** | Comes down and stays, to open up a pit or a passage |
| **Up and Stay** | Goes up and stays, to raise a bridge |

Tick **Once Only** if it should only ever work one time.

To change a finished lift, right-click the sector in Sector Mode (**R**) and open **Dispatches** under **Floor 1**. The **Lift** dispatch has its
speed, wait, sounds and heights.

## If something goes wrong

| What you see | What to check |
|---|---|
| Nothing happens when you press E | Get closer, and look at the lift's side rather than the room behind it |
| It doesn't come down far enough | It stops at the lowest floor next to it. Check those rooms, or change **Goes Down To** in the Lift dispatch and type a **Low Height**. |
| It goes the wrong way | The lift's floor has to start at the top for **Down, Wait, Up** |

---

Next: [Hazards, secrets and teleporters](08-Hazards-And-Secrets.md)
