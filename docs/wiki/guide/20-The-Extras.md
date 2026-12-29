# The Extras

Everything in the kit so far is Doom. The **Extras** folder (`Assets/Extras`) has things Doom never
had: people to talk to, arenas, a modern player, breakable crates. They are optional. A level that
uses none of them plays exactly as before, and you can delete the folder.

This page is the short version. **[The Extras section](../extras/README.md)** explains each one step by step, with recipes.

**Try them:** open `Extras/Levels/Extras Gallery` and press Play. A pin on the map explains each one.

To use one, drag its prefab from `Extras/Prefabs` into your level. Nothing else has to be set up: they
make their own boxes and texts on the screen. What you can change is on the prefab's script, in the
inspector.

**On a wall:** after **Snap to Wall**, turn **Snap to Floor** off (**Alt + T**) and raise the entity. Otherwise the editor puts
a Keypad, a Terminal or a Security Camera back on the floor.

## Two levels to start from

| Level | |
|---|---|
| **Story Base Level** | Talk to somebody, find a code, open a vault, leave. |
| **Arena Base Level** | Three waves behind locked doors. The last one is a boss. |

Copy one in the Asset Browser and change the copy. Then drag the copy into **Project Settings >
Levels**, or it won't be in your exported game.

## People and story

| Prefab | |
|---|---|
| People / **Talking Marine** | Press **E** to talk. Has answers to pick. |
| People / **Shopkeeper** | Sells things for Money. |
| People / **Wounded Marine** | Gives you something, once. |
| People / **Patrolling Marine** | Walks a round. Its **Stops** are counted from where you put it. |
| People / **Companion** | Follows you and shoots. **E** makes them wait. |
| Story / **Note**, **Terminal** | Something to read. |
| Story / **Objective** | A line in the corner. |
| Story / **Coins** | $10 of Money. |

### Writing a talk

Every talk is the **Lines** list of the **Conversation** script. Each row is one thing said. A row that
starts with a sign does something instead:

| Row | |
|---|---|
| `> Give me the key -> key` | An answer. It goes on at `# key`. Without `->` the talk ends. |
| `# key` | A named place. A talk that runs into one ends there. |
| `-> key` | Goes on at `# key`. |
| `= key` | The next talk starts at `# key`. |
| `+ Medikit` | Hands over that prefab. Put it in **Items** first. |
| `$ 25 -> poor` | Takes 25 Money, or goes to `# poor`. |
| `! Open Vault` | Sends the Lua Signal `Open Vault`. |
| `@ Doctor` | Changes the name above the text. |

For example:

```
Do you want this medikit?
> Yes -> yes
> No
# yes
+ Medikit
= after
# after
I have nothing left.
```

### Making something happen

`!` sends a **Lua Signal**. Give a wall, sector or entity a **Lua Signal** event with the same name, and
let it call a dispatch. The Keypad, the Arena and breakable things send signals too.

An **Objective** works the same way: add a Lua Signal event that calls its **Complete Objective**
dispatch. Fill in **Next** and that objective shows up afterwards.

## Fights

| Prefab | |
|---|---|
| Fights / **Arena** | Walk into it and the fight starts. Drag enemies into **Wave 1** to **Wave 5**, and the doorways into **Doors**. |
| Fights / **Boss Health Bar** | Put it next to a monster. |
| Fights / **Spawn Point** | Optional: places for the Arena's monsters. Drag them into its **Spawn Points**. |

An arena door is an ordinary open doorway, drawn as a sector of its own.

## World

| Prefab | |
|---|---|
| World / **Crate**, **Glass Pane** | Break when hurt. **Drops** is what may fall out. |
| World / **Keypad** | For a wall. Set the **Code** and pick the **Door**, a closed sector. |
| World / **Automatic Door** | Put it inside a closed sector. It opens when you come near. |
| World / **Checkpoint** | Saves once, into the Autosave slot. |
| World / **Jump Pad** | **Up** is how hard it throws. |
| World / **Moving Platform** | **Move** is where it goes, up and down included. |
| World / **Security Monitor** | Shows what the **Security Cameras** see. |

## The Modern Player

`Extras/Prefabs/Player/Modern Player` replaces the Player in a level. It can do what the Player can, and:

| Key | | Turn it off |
|---|---|---|
| **Space** twice | Double jump | Player Controller, **Air Jumps** 0 |
| **C** | Crouch | Player Controller, **Can Crouch** |
| **Q** | Dash | Dash script, **Can Dash** |
| **T** | Flashlight | Flashlight script, **Has Flashlight** |
| Mouse wheel | Next weapon, with a bar | ModernWeaponHolder script |
| **R** | Reload the Service Pistol | |

The **Service Pistol** shows how to make any weapon reload: it is the pistol with the **Magazine**
script added, and an **Ammo Variable** of its own.

The Modern Player is a copy. Changing the Player prefab doesn't change it.

Next: back to the [guide's contents](README.md)
