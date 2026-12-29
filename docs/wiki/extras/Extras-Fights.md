# Arenas, Bosses and the Companion

## An arena

In an arena the doors shut, enemies come in waves, and the doors open again when all of them are dead.

![An arena's first wave](../images/extras-arena.jpg)

### Build one

1. Draw a big room.
2. Draw each doorway as a **sector of its own**, with its ceiling up, so it's open. Give each a name, such as `Arena Door`. Don't use **Make Door** on it.
3. Drag in `Fights/Arena` near the way in. The fight starts when the player walks into its **Collider**, which is 160 units
   across. Make it wider if the player can walk around it.
4. On its **Arena** script, add the doorways to **Doors**.
5. Open **Wave 1** and add enemies from `Prefabs/Enemies`, one row for each enemy. Do the same for **Wave 2** and on. An empty wave is
   skipped.
6. Press **P** and walk in.

### Where the enemies appear

Without more settings they appear in a circle around the Arena, **Spawn Radius** units away. For places of your own:

1. Drag in a few `Fights/Spawn Point` prefabs.
2. Add them to the Arena's **Spawn Points**.

They are used in turn, and a place with somebody standing in it is passed over. When the Arena stands by the entrance, always use Spawn
Points, or half the enemies appear at the door.

| Field | What it does |
|---|---|
| **Wave 1** to **Wave 5** | The enemies |
| **Doors**, **Door Speed** | What shuts, and how fast |
| **Spawn Points**, **Spawn Radius** | Where they appear |
| **Spawn Delay** | Seconds between two enemies |
| **Wave Delay** | Seconds before each wave |
| **Last Wave Is Boss** | The first enemy of the last wave gets a health bar |
| **Finished Signal** | The Lua Signal it sends at the end |

To start the fight another way, such as with a switch, call the Arena's **Start Arena** dispatch. An arena is fought once.

**Leave ammo in the room.** The player can't leave to get more.

## A boss health bar

![A boss health bar](../images/extras-boss.jpg)

For a boss that already stands in your level, drag `Fights/Boss Health Bar` next to it. The bar takes the nearest enemy
within 256 units, shows up when that enemy wakes up, and goes away when it dies.

| Field | What it does |
|---|---|
| **Title** | The name on the bar. Empty: the enemy's own name |
| **Monster** | Pick the enemy yourself, instead of the nearest one |
| **Only When Awake** | Off: the bar is there from the start |
| **Bar Color** | |

For a boss in an arena you don't need the prefab. Make it the first enemy of the last wave and tick **Last Wave Is Boss**.

## The Companion

`People/Companion` follows the player and shoots at enemies that are awake.

- Press **E** on them to make them wait, and again to make them follow.
- They have 200 health. That's **Health** on their **Monster AI** component. They heal slowly when nothing is happening.
- Enemies shoot back at them, and they can die.
- When they fall far behind and out of sight, they turn up right behind the player.
- They can't jump. If they can't follow somewhere, they catch up later.

| Field on the **Companion** script | What it does |
|---|---|
| **Damage Min**, **Damage Max** | Damage of a shot |
| **Shot Time** | Seconds between two shots |
| **Spread** | How badly they aim, in degrees |
| **See Range** | How far they see enemies |
| **Catch Up Distance** | How far behind is too far |
| **Heal Per Second** | |
| **Wait Text**, **Follow Text** | What they say |

A companion makes a level easier, so add a few more enemies.

---

Next: [World objects](Extras-World-Objects.md)
