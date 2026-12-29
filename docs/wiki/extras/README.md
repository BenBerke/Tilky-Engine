# The Extras

The Extras are ready-made parts for games that want more than Doom: people to talk to, shops, arenas, a companion, keypads,
moving platforms, a player who dashes and more. They come with the **Classic FPS Kit**, in the folder `Assets/Extras`.

You don't need to program. You drag a prefab into your level and change a few fields in the inspector.

![Talking to a marine](../images/extras-talk.jpg)

| Page | What it covers |
|---|---|
| [Talks and shops](Extras-Talks-And-Shops.md) | Conversations with answers, shops, gifts, guards on patrol |
| [Notes and objectives](Extras-Notes-And-Objectives.md) | Things to read, money, and telling the player what to do |
| [Arenas, bosses and the companion](Extras-Fights.md) | Locked fights in waves, a boss health bar, a friend who shoots |
| [World objects](Extras-World-Objects.md) | Crates, glass, keypads, automatic doors, checkpoints, jump pads, platforms, cameras |
| [The Modern Player](Extras-Modern-Player.md) | Double jump, crouch, dash, flashlight, weapon bar, reloading |
| [Recipes](Extras-Recipes.md) | Parts put together, step by step |

## Try them first

Open `Extras/Levels/Extras Gallery` in the Asset Browser and press **P**. Every Extra is in that level. Back in the
editor, pins on the map explain each one.

Two more levels are there to build on:

| Level | What's in it |
|---|---|
| **Story Base Level** | Talk to somebody, find a code, open a vault, leave |
| **Arena Base Level** | Three waves behind locked doors, with a boss in the last one |

Copy the level in the Asset Browser and work on the copy. Then add the copy to **Project Settings > Levels**, or it won't be in
your exported game.

## Put one in your level

1. Open `Extras/Prefabs` in the Asset Browser.
2. Drag a prefab into a room, on the map or in the Scene panel.
3. Click it. Its settings are in the inspector, on its **script**.
4. Press **P** and try it.

There is no UI to set up. Talks, objectives and health bars make their own boxes on the screen.

### Hang one on a wall

The **Keypad**, **Terminal** and **Security Monitor** belong on a wall:

1. Drag it into the room.
2. Click **Snap to Wall** in its inspector and right-click the wall.
3. Click **Snap to Floor** to turn it **off** (or press **Alt + T**).
4. Raise the **Y** of its **Position** to about 30 above the floor.

**Don't skip step 3.** While Snap to Floor is on, the editor puts the entity back on the floor. The same goes for a
**Security Camera** or a **Moving Platform** that should hang in the air.

## How the parts talk to each other

Many Extras send a **Lua Signal** when something happens: a code was right, an arena is over, a crate broke, somebody said a
certain line. A signal is only a name. Anything in the level can listen for it:

1. Select what should react: a wall, a sector or an entity.
2. Under **Events**, add a **Lua Signal** and type the same name into **Signal Name**.
3. Let the event call a dispatch, such as **Door**, **Lift**, **Set Light**, **Spawn Prefab** or **Complete Objective**.

| Extra | Field with the signal's name | Starts as |
|---|---|---|
| Any talk | a `! Name` row in **Lines** | |
| Terminal | a `! Name` row in **Lines** | `Terminal Used` |
| Objective | **Complete Signal** | empty |
| Arena | **Finished Signal** | `Arena Finished` |
| Keypad | **Open Signal** | `Keypad Opened` |
| Crate, Glass Pane | **Broken Signal** | empty |

The name has to be the same letter for letter. Give each Keypad and Arena a signal name of its own when a level has more than one,
or both set off the same things.

If events and dispatches are new to you, read [page 9 of the beginner's guide](../guide/09-Events-And-Dispatches.md) first.

## Good to know

- **They are optional.** Nothing in the classic part of the kit uses them. If you don't want them, delete `Assets/Extras`.
- **To change one for good,** duplicate its prefab and change the copy. To change it in one place only, change it in the level.
- **Look:** the people are the player's marine in other colors. Change the **Sprite** and the flipbooks for your own art.

---

Next: [Talks and shops](Extras-Talks-And-Shops.md)
