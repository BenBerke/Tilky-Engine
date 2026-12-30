# The Extras

The **Extras** folder (`Assets/Extras`) adds features that go beyond classic Doom gameplay, such as NPC dialogue, arenas, breakable
objects and a more modern player. The Extras are optional: the rest of the kit doesn't depend on them, and you can delete the folder if
you don't need them. Delete `Levels/Advanced Levels` with it, and take those four levels out of **Project Settings > Levels**: they're made
with the Extras.

This page is a quick overview. For step-by-step instructions and recipes, see [The Extras section](../extras/README.md).

To see every Extra in action, open `Extras/Levels/Extras Gallery` and press **P**. In the editor, pins on the map explain how each one is
set up.

To use an Extra, drag its prefab from `Extras/Prefabs` into your level and adjust the settings on its script in the inspector. Any UI it
needs is created automatically.

**Mounting prefabs on a wall:** after using **Snap to Wall**, turn **Snap to Floor** off (**Alt + T**) and raise the entity to the height
you want. Otherwise, the editor moves it back to the floor. This applies to Keypads, Terminals and Security Monitors. Security Cameras also
need Snap to Floor turned off.

## Starter levels

| Level | Contents |
|---|---|
| **Story Base Level** | The player talks to an NPC, finds a code, opens a vault and exits |
| **Arena Base Level** | Three waves of enemies behind locked doors, ending with a boss |

Duplicate a level in the Asset Browser and edit the copy. To include it in your exported game, add it to **Project Settings > Levels**.

## People and story

| Prefab | Description |
|---|---|
| People / **Talking Marine** | An NPC with branching dialogue. The player presses **E** to talk. |
| People / **Shopkeeper** | Sells items in exchange for Money |
| People / **Wounded Marine** | Gives the player an item, once |
| People / **Patrolling Marine** | Follows a patrol route. Its **Stops** are relative to its starting position. |
| People / **Companion** | Follows the player and attacks enemies. Press **E** to make them wait or follow. |
| Story / **Note**, **Terminal** | Displays text for the player to read |
| Story / **Objective** | Displays a goal in the corner of the screen |
| Story / **Coins** | Gives the player $10 of Money |

### Write a conversation

Conversations are written in the **Lines** list on the **Conversation** script. Each row is a line of dialogue, unless it starts with one
of these symbols:

| Row | Effect |
|---|---|
| `> Give me the key -> key` | Adds an answer that jumps to `# key`. Without `->`, the answer ends the conversation. |
| `# key` | Defines a label. The conversation ends if it reaches a new label without jumping to it. |
| `-> key` | Jumps to `# key` |
| `= key` | Makes future conversations start at `# key` |
| `+ Medikit` | Gives the player a prefab, which must be listed in **Items** |
| `$ 25 -> poor` | Charges 25 Money, or jumps to `# poor` if the player can't afford it |
| `! Open Vault` | Sends the Lua Signal `Open Vault` |
| `@ Doctor` | Changes the speaker's name |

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

### Trigger events from a conversation

A `!` row sends a **Lua Signal**, a named message that other objects in the level can react to. For example, `! Open Vault` sends the signal
`Open Vault`. To make a door open when it's sent, select the door's sector, add a **Door** dispatch, then add a **Lua Signal** event with the
**Signal Name** `Open Vault` that calls it. For every step, see
[Make a door open when a signal is sent](../extras/README.md#make-a-door-open-when-a-signal-is-sent).

Keypads, Arenas and breakable objects can also send signals.

Objectives can be completed the same way, by connecting a Lua Signal event to their **Complete Objective** dispatch. If **Next** is set,
that objective is shown afterwards.

## Fights

| Prefab | Description |
|---|---|
| Fights / **Arena** | Starts a wave-based fight when the player enters it. Add enemies to **Wave 1** to **Wave 5** and doorway sectors to **Doors**. |
| Fights / **Boss Health Bar** | Displays a health bar for the nearest enemy |
| Fights / **Spawn Point** | Optional spawn positions for an Arena. Add them to its **Spawn Points**. |

Draw each arena doorway as a separate sector that starts open.

## World

| Prefab | Description |
|---|---|
| World / **Crate**, **Glass Pane** | Breakable objects. **Drops** lists the items they can drop. |
| World / **Keypad** | Opens a door when the correct **Code** is entered. Set **Door** to a closed sector. |
| World / **Automatic Door** | Opens when the player approaches. Place it inside a closed sector. |
| World / **Checkpoint** | Saves the game to the Autosave slot, once |
| World / **Jump Pad** | Launches the player into the air. **Up** sets the strength. |
| World / **Moving Platform** | Moves back and forth. **Move** sets the destination, including height. |
| World / **Security Monitor** | Displays the view from the level's **Security Cameras** |

## The Modern Player

`Extras/Prefabs/Player/Modern Player` replaces the Player in a level. It has all of the standard Player's abilities, plus:

| Key | Feature | How to disable it |
|---|---|---|
| **Space** while airborne | Double jump | Set **Air Jumps** to 0 on the Player Controller |
| **C** | Crouch | Disable **Can Crouch** on the Player Controller |
| **Q** | Dash | Disable **Can Dash** on the Dash script |
| **T** | Flashlight | Disable **Has Flashlight** on the Flashlight script |
| Mouse wheel | Switch weapons and show the weapon bar | Disable **Mouse Wheel** and **Weapon Bar** on the ModernWeaponHolder script |
| **R** | Reload the Service Pistol | Remove the Service Pistol from **Weapons** |

The **Service Pistol** is an example of a weapon that reloads. It's a copy of the pistol with a **Magazine Size** of 12. Any weapon can have one, with any player:
see [page 14](14-Change-Weapons-And-Pickups.md#reloading-charging-alternate-fire-and-aiming).

The Modern Player is a separate copy of the Player prefab, so changes to one don't affect the other.

Next: back to the [guide's contents](README.md)
