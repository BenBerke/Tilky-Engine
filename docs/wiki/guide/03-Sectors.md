# 3. Sectors: How Maps Work

Everything in a Doom-style map comes down to one idea, and it's a simple one.

**A sector is a shape on the floor plan, with a floor height and a ceiling height.**

That's a room. You draw its outline from above, and you type in how high its floor and ceiling are.
The engine builds the 3D walls for you.

```
   Seen from above:              Seen from the side:

   +-----------+                 ceiling 192 -------------
   |           |                             |           |
   |  a sector |                             |  a sector |
   |           |                             |           |
   +-----------+                 floor 0     -------------
```

## Each sector has

| Setting | What it does |
|---|---|
| **Floor Height** | How high the floor is |
| **Ceiling Height** | How high the ceiling is |
| **Floor Texture**, **Ceiling Texture** | The pictures on them |
| **Light Color** | How bright the room is. Lower numbers make it darker. |

## How big is everything?

These sizes are used all through the kit, so they're worth remembering:

| Thing | Size |
|---|---|
| The player's eyes | 41 above the floor |
| The player's height | 56 |
| A room with a low ceiling | 192 |
| A big room | 288 to 384 |
| The tallest step the player can climb | 24 |
| A door opening | 128 wide |

## Where two sectors touch

This is where it gets interesting. When two sectors share an edge, that edge is an opening you can
walk through. The engine works out what wall to draw from the difference in heights.

```
   A step up: the second room's floor is higher.
   The engine draws a wall piece in the gap.

                       ------------------
   ---------------
                       ------------------
   floor 0         |   floor 16
   ---------------     (the step you see)
```

If the difference is 24 or less, the player can walk up it. That's a stair. Higher than that and it's
a ledge the player can't climb.

Almost everything in a Doom map is this trick:

| You want | Make it with |
|---|---|
| **Stairs** | Several thin sectors, each floor a little higher than the last |
| **A window** | A sector with a raised floor and a lowered ceiling. You can see through but not walk through. |
| **A pool** | A sector inside a room, with a lower floor |
| **A pillar** | A sector inside a room with its floor and ceiling at the same height, so nothing fits. Or a hole: see [Deleting a sector](#deleting-a-sector-fill-it-or-leave-a-hole) below. |
| **A door** | A thin sector whose ceiling starts on its floor, and rises when you press Use |
| **A lift** | A sector whose floor moves |
| **Outdoors** | A sector whose ceiling is invisible, so the sky shows through |

**A sector with its floor and ceiling at the same height is solid.** Nothing fits inside it. You'll
see this in Level 3: the building is a solid block with a room drawn inside it.

## Things that catch people out

**Rooms overlap by joining, not by stacking.** Drawing a sector inside another cuts a hole in the
outer one and puts the new sector in the hole. The outer room becomes a ring around it.

**Everything outside your sectors is solid.** There's no ground outside your map. The edge of a
sector with nothing beyond it is a solid wall.

**Keep ceilings above floors.** If you lower a ceiling below a floor, the inspector marks it as
invalid.

## Deleting a sector: fill it, or leave a hole

Say you drew a small sector inside a room and now want it gone. There are two things you might
mean, so there are two keys. Select the sector in **Sector Mode** first.

| Key | What happens to the space |
|---|---|
| **Delete** | The room around it fills the space. Its walls go, and the floor runs straight across. |
| **Ctrl + Delete** | The space stays empty: a **hole** in the room. Its walls stay. |

```
   Delete:                        Ctrl + Delete:

   +-----------------+            +-----------------+
   |                 |            |                 |
   |                 |            |     +-----+     |
   |      room       |            |     |/////|     |
   |                 |            |     +-----+     |
   |                 |            |      hole       |
   +-----------------+            +-----------------+
```

A hole is like the space outside your map: nothing can go in it. From inside the room its walls
look like a solid pillar, using the textures the deleted sector's walls had.

**A hole stays a hole.** Moving its corners, drawing other rooms, saving and loading don't fill it.

**To draw inside a hole,** draw a shape in it as usual. The shape becomes a new sector, an island in
the middle of the hole. A line drawn across a hole just splits it into two holes.

**To fill a hole again,** go to **Geometry Mode**, select all of its walls and press **Delete**. The
room around it grows into the space and keeps its floor, ceiling and light. Delete all of them:
any you leave behind stay standing in the room as loose walls. Or press **Ctrl + Z** straight after
making the hole.

**Deleting a sector with nothing around it,** like a room on its own, does the same with either key:
it's gone, and the space joins the outside.

You can change the key under **User Settings > Key Bindings**, where it's called
**Delete and Leave Hole**.

---

Next: [Build your first room](04-Your-First-Room.md)
