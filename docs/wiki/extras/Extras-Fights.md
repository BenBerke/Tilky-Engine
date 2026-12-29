# Arenas, Bosses and the Companion

## An arena

An arena locks the player in a room and spawns enemies in waves. The doors reopen once every enemy has been defeated.

![An arena's first wave](../images/extras-arena.jpg)

### Create an arena

You need a room, a doorway for each way in or out, and the **Arena** prefab.

**1. Draw the rooms.** Draw a large room for the fight, and the rooms it connects to. Leave a narrow gap, such as 16 units, wherever there
should be a doorway.

**2. Draw the doorways.** Each doorway is a separate sector that closes during the fight:

1. Press **R** for Sector Mode, then **2** for the Rectangle tool, and draw a rectangle that fills the gap. It must touch both rooms.
2. Right-click it and type a name in the **Name** field, such as `Arena Door`.
3. Under **Floor 1**, set **Floor Height** to match the rooms and **Ceiling Height** at least 80 higher, so the player can walk through. Arena
   doorways start open. The Arena closes and opens them.
4. Don't use **Make Door** on them, or the player can open them during the fight.

**3. Add the Arena.** Drag `Arena` from `Extras/Prefabs/Fights` into the room, just inside the entrance. The fight starts when the player
enters its **Collider**. Its **Radius** is 160, which makes an area 320 units wide. Increase it if the player could walk past.

**4. Tell the Arena which doors to close.** Press **E** for Entity Mode, right-click the Arena and find its **Arena** script:

1. Open **Doors** and click **+ Add** once for each doorway.
2. On each row, click **Pick**, then click the doorway sector on the map. You can also choose it by name from the list.

**5. Choose the enemies.** Open **Wave 1**. The prefab comes with example enemies in the first two waves. To change them, drag prefabs from
`Prefabs/Enemies` onto the rows, or click **+ Add** for more. Each row is one enemy, so three Zombies need three rows. Fill in the other waves
the same way. Empty waves are skipped.

**6. Test it.** Press **P** and enter the arena. The doors close, the waves appear one after another, and the doors open when the last enemy
dies.

### Choose where enemies spawn

By default, enemies spawn in a circle around the Arena prefab. **Spawn Radius** sets how far away. If the Arena is close to the entrance,
some of them appear in or around the doorway, so it's better to choose the positions yourself:

1. Drag several `Spawn Point` prefabs from `Extras/Prefabs/Fights` into the room, wherever enemies should appear.
2. Select the Arena and open **Spawn Points** on its script.
3. Click **+ Add** for each one, click **Pick**, then click the Spawn Point on the map.

Enemies are spawned at each point in turn, and occupied points are skipped.

### Make something happen after the fight

When the last wave is defeated, the Arena sends the Lua Signal in **Finished Signal**, which is `Arena Finished` by default. Other objects can
react to it. For example, to open a reward room, [build a closed door sector](README.md#build-a-closed-door-sector) and
[make it open with a signal](README.md#make-a-door-open-when-a-signal-is-sent), using `Arena Finished` as the **Signal Name**.

### Start the fight with a switch

1. Drag a **Switch** from `Prefabs/Level Logic` into the level and mount it on a wall. When pressed, it runs everything with the event tag
   `Switch 1`.
2. Select the Arena, open **Dispatches** and open `Start Arena`.
3. Set its **Tag** to `Switch 1`.
4. If the fight should only start with the switch, untick **Is Active** on the Arena's **Collider**.

Each arena can only be played once.

### Arena settings

| Field | Description |
|---|---|
| **Wave 1** to **Wave 5** | The enemies in each wave |
| **Doors**, **Door Speed** | The sectors that close during the fight, and how fast they move |
| **Spawn Points**, **Spawn Radius** | Where enemies spawn |
| **Spawn Delay** | The delay between enemies, in seconds |
| **Wave Delay** | The delay before each wave, in seconds |
| **Last Wave Is Boss** | Displays a boss health bar for the first enemy in the last wave |
| **Fog** | The effect shown where an enemy appears |
| **Finished Signal** | The Lua Signal sent when the arena is cleared |

**Place ammo inside the arena.** The player can't leave to find more during the fight.

## A boss health bar

![A boss health bar](../images/extras-boss.jpg)

### For an enemy in your level

1. Drag the enemy from `Prefabs/Enemies` into the level.
2. Drag `Boss Health Bar` from `Extras/Prefabs/Fights` next to it, within 256 units. It's invisible during gameplay.
3. If other enemies are nearby, select the health bar, click **Pick** next to **Monster** and click the boss on the map. Otherwise, it uses the
   nearest enemy.
4. Set **Title** to the name to show, or leave it empty to use the enemy's name.

The bar appears when the enemy notices the player and disappears when it dies.

### For the last wave of an arena

You don't need the prefab. Select the Arena, make the boss the first row of its last wave, and tick **Last Wave Is Boss**.

| Field | Description |
|---|---|
| **Title** | The name shown on the bar. If empty, the enemy's name is used. |
| **Monster** | Assigns the bar to a specific enemy instead of the nearest one |
| **Find Within** | How far away the nearest enemy can be, in units |
| **Only When Awake** | If unticked, the bar is visible from the start of the level |
| **Bar Color** | The color of the bar |

## The Companion

The companion follows the player and attacks enemies that have noticed someone. To add one, drag `Companion` from `Extras/Prefabs/People` into
the room where the player starts. No other setup is needed.

- Press **E** on the companion to tell them to wait or to follow you again.
- They have 200 health, which you can change with **Health** on their **Monster AI** component. They regenerate slowly outside of combat.
- Enemies can attack and kill them.
- If they fall too far behind and are out of sight, they are teleported behind the player.
- They can't jump, so they may be left behind until they are teleported.

| Field on the **Companion** script | Description |
|---|---|
| **Damage Min**, **Damage Max** | The damage range of each shot |
| **Shot Time** | The delay between shots, in seconds |
| **Spread** | The inaccuracy of their shots, in degrees |
| **See Range** | The distance at which they can detect enemies |
| **Catch Up Distance** | How far behind they can fall before being teleported |
| **Heal Per Second** | The health they regenerate per second |
| **Wait Text**, **Follow Text** | The messages shown when they are told to wait or follow |

A companion makes combat easier, so consider adding more enemies to compensate.

---

Next: [World objects](Extras-World-Objects.md)
