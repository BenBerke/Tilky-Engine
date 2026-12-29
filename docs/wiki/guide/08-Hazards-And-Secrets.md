# 8. Hazards, Secrets and Teleporters

The kit has **presets** for common Doom floor effects, such as lava and secret areas. A preset is a saved set of sector settings that you can put on
any sector.

## Put a preset on a floor

1. In Sector Mode (**R**), right-click a sector.
2. Click the **⋮** on its **Floor 1** header and choose **Apply Preset**, then pick one.

You can also drag a preset from the **Presets** folder onto the sector. If you select several sectors first, they all
get it.

| Preset | What it does |
|---|---|
| **Toxic Floor** | Deals 5 damage per second. The floor keeps its own texture. |
| **Nukage** | Deals 5 damage per second, with an animated nukage texture and splashes |
| **Lava** | Deals 10 damage per second, with an animated lava texture and splashes |
| **Damage Floor 5**, **10**, **20** | Doom's damage floors, which deal that much damage every 0.9 seconds. The 20 version occasionally deals damage through the Radiation Suit. |
| **Exit Damage Floor** | Deals 20 damage at a time, even with the Radiation Suit, and ends the level when the player is almost dead. This is how Doom's first episode ends. |
| **Secret** | Marks a secret area |
| **Crusher** | Makes the ceiling move down and crush anything below it |

The Radiation Suit protects against all the damage floors except the last one.

**Exit Damage Floor** and **Crusher** use a script, so they go on the whole sector. Use the **⋮** beside the sector's name, not the
one on the floor.

## Change a preset

A floor stays linked to its preset, in the same way a prefab copy does.

- **For one floor,** edit it as usual. The values you changed are tinted. Right-click one to **Revert** it, or use
  **Apply to Preset** to give the change to every linked floor.
- **For every floor,** double-click the preset in the Asset Browser. To make all lava hurt more, for example, change the
  value in its **Set Toxic Damage** dispatch and click **Save**.
- **To make your own,** set up a sector, choose **Save as Preset...** in the **⋮** menu, and tick what it should include.

## Secrets

Build a hidden room, hide its door by giving it the same texture as the wall around it, and put the **Secret** preset on
the room's floor. The first time the player stands there, a message appears and the secret is counted. The screen after
the level shows how many were found.

To hide the room on the automap until it's found, set **Project Settings > Automap** to **Show Everything Except Secret Walls**.

## Crushers

After you apply **Crusher**, open **Scripts** in the sector's inspector and tick **Start On Level Start**. The ceiling now goes
down and up forever. To start it with a switch instead, see [page 9](09-Events-And-Dispatches.md#recipe-start-a-crusher-with-a-switch).

| Field | Default | What it does |
|---|---:|---|
| **Down Speed**, **Up Speed** | 35 | Units per second. Doom's fast crushers use 70. |
| **Damage** | 10 | How much each hit takes |
| **Damage Interval** | 0.114 | Seconds between hits |
| **Lip** | 8 | How far above the floor it stops |
| **Crush Slowdown** | 8 | How much it slows down while squeezing something. 1 means it doesn't. |

## Teleporters

There are two ways to make one.

**With prefabs:**

1. From **Prefabs > Level Logic**, drag in a **Teleport Trigger** where the player steps on, and a **Teleport Destination** where they
   arrive. Turn the destination to choose which way they face.
2. In Entity Mode (**E**), right-click the trigger and find **Destination** under its **Teleporter** script.
3. Click **Pick**, then click the destination on the map.

**With a sector,** if you want a whole pad to teleport: draw the pad, choose **Make Teleporter...** in its floor's **⋮** menu, and
click the sector it should lead to. The player arrives in the middle of it, facing the way they were already facing.

## Bridges and pools

One sector can hold several rooms on top of each other. Click **Add Floor** in its inspector and set the heights of the new
floor. Each floor has its own textures, tags, events and presets, so a bridge over a lava pool is safe to walk on:
only the bottom floor has the **Lava** preset.

To make your own liquid splash, give the floor two tags, under **Information**: `Liquid`, and one of `Water`, `Nukage` or
`Lava`.

---

Next: [Components, events and dispatches](09-Events-And-Dispatches.md)
