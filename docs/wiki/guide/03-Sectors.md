# 3. Sectors: How Maps Work

**A sector is a shape on the map with a floor height and a ceiling height.** You draw the outline from above and
type in the two heights. The engine builds the 3D walls.

```
   From above:                   From the side:

   +-----------+                 ceiling 192 -------------
   |           |                             |           |
   |  a sector |                             |  a sector |
   |           |                             |           |
   +-----------+                 floor 0     -------------
```

Each sector also has a texture on its floor and its ceiling, and a light colour that sets how bright it is.

Everything outside your sectors is solid. An edge with nothing beyond it is a plain wall.

## Where two sectors touch

When two sectors share an edge, that edge is open and you can walk through it. If their floors or ceilings are
at different heights, the engine draws a piece of wall to fill the difference.

```
   A step up, from the side:

   ---------------------------------
                                          both ceilings
                   +----------------
   floor 0         |  floor 16
   ----------------+
                   ^ the piece of wall the engine adds
```

The player can walk up a step of 24 or less. Anything higher is a ledge.

Nearly everything in a Doom-style map comes from this:

| To make | Use |
|---|---|
| **Stairs** | Thin sectors in a row, each floor a little higher than the last |
| **A window** | A thin sector with a raised floor and a lowered ceiling |
| **A pool** | A sector inside a room, with a lower floor |
| **A pillar** | A sector inside a room, with its floor and ceiling at the same height |
| **A door** | A thin sector whose ceiling starts on its floor and rises |
| **A lift** | A sector whose floor moves |
| **An outdoor area** | A sector whose ceiling colour has an alpha of 0, so the level's sky shows through |

A sector whose floor and ceiling are at the same height is solid. The building in Level 3 is a solid block with
a room drawn inside it.

## Useful sizes

| Thing | Size |
|---|---|
| The player | 56 tall and 32 wide, with eyes at 41 |
| The tallest step the player can climb | 24 |
| A comfortable door | 128 wide |
| A normal room | 192 high |
| A big room | 288 to 384 high |

## Sectors inside sectors

Sectors never overlap. If you draw one inside another, the outer one gets an opening in that shape and the new
sector fills it.

## Deleting a sector

There are two ways to delete a sector that's inside a room. Select it in **Sector Mode**, then press:

| Key | What happens |
|---|---|
| **Delete** | The room around it fills the space |
| **Ctrl + Delete** | The space becomes a **hole**: solid, with its walls still standing |

```
   Delete:                        Ctrl + Delete:

   +-----------------+            +-----------------+
   |                 |            |     +-----+     |
   |      room       |            |     |hole |     |
   |                 |            |     +-----+     |
   +-----------------+            +-----------------+
```

From inside the room, a hole looks like a solid pillar. You can draw a new sector inside it later.

To fill a hole again, go to **Geometry Mode**, select all of its walls and press **Delete**.

---

Next: [Build your first room](04-Your-First-Room.md)
