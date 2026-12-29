# The Extras

The Extras are a collection of ready-made prefabs for features that go beyond classic Doom gameplay, including NPC dialogue, shops,
wave-based arenas, a companion, keypads, moving platforms and a more modern player. They are included with the **Classic FPS Kit** in
`Assets/Extras`.

No programming is required. Drag a prefab into your level and adjust its settings in the inspector.

![Talking to a marine](../images/extras-talk.jpg)

| Page | Contents |
|---|---|
| [Dialogue and shops](Extras-Talks-And-Shops.md) | Branching conversations, shops, item rewards and patrolling guards |
| [Notes and objectives](Extras-Notes-And-Objectives.md) | Readable notes, terminals, objectives and money |
| [Arenas, bosses and the companion](Extras-Fights.md) | Wave-based fights, boss health bars and an AI companion |
| [World objects](Extras-World-Objects.md) | Crates, glass, keypads, automatic doors, checkpoints, jump pads, platforms and security cameras |
| [The Modern Player](Extras-Modern-Player.md) | Double jump, crouch, dash, flashlight, weapon bar and reloading |
| [Recipes](Extras-Recipes.md) | Step-by-step examples that combine several Extras |

## Example levels

To see every Extra in action, open `Extras/Levels/Extras Gallery` in the Asset Browser and press **P**. In the editor, pins on the map
explain how each one is set up.

The four levels in `Levels/Advanced Levels` use the Extras in a short game, played in a row.

Two smaller levels are designed as starting points for your own:

| Level | Contents |
|---|---|
| **Story Base Level** | The player talks to an NPC, finds a code, opens a vault and exits |
| **Arena Base Level** | Three waves of enemies behind locked doors, ending with a boss |

Duplicate the level in the Asset Browser and edit the copy. To include it in your exported game, add it to
**Project Settings > Levels**.

## Put one in your level

1. Open `Extras/Prefabs` in the Asset Browser.
2. Drag a prefab into a room, either on the map or in the Scene panel.
3. Press **E** for Entity Mode and right-click the prefab on the map to select it.
4. In the inspector, find its **Custom Script** component. The settings described on these pages are the fields of that script.
5. Press **P** to save the level and test it. Press **Shift + F1** to return to the editor.

Some fields need another object from the level, such as the **Door** of a Keypad. Click **Pick** next to the field, then click the object on
the map. Fields that are lists, such as **Lines** or **Doors**, have a **+ Add** button that adds a row.

Fields that need a prefab, such as **Items** or **Wave 1**, are filled by dragging the prefab from the Asset Browser onto a row.

You don't need to create any UI. Dialogue boxes, objectives and health bars are displayed automatically.

### Hang one on a wall

The **Keypad**, **Terminal** and **Security Monitor** are designed to be mounted on walls:

1. Drag the prefab into the room, press **E** for Entity Mode and right-click it.
2. Click **Snap to Wall** in the inspector, then right-click the wall on the map.
3. Turn **Snap to Floor** off by clicking it or pressing **Alt + T**.
4. Set the **Y** value of its **Position** to about 30 units above the floor.

**Don't skip step 3.** While Snap to Floor is on, the editor moves the entity back to the floor. This also applies to a
**Security Camera**, or to a **Moving Platform** that starts above the floor.

## How the parts talk to each other

The Extras are connected with **Lua Signals**. A signal is a named message that is sent to the whole level. For example, a terminal can
send the signal `Open Gate`, and a gate can open when it receives that signal. The terminal and the gate don't need to be linked in any
other way. They only need to use the same name.

Every connection has two sides:

| Side | What you set up |
|---|---|
| **Sender** | The object that sends the signal, such as a terminal, a keypad or a crate. You type the signal's name in one of its fields. |
| **Receiver** | The object that reacts, such as a door sector. You give it an **event** that waits for the signal and a **dispatch** that does something. |

You choose the signal's name yourself, and you don't have to register it anywhere. It must be spelled the same on both sides, including
capital letters and spaces.

### Where each Extra sends its signal

| Extra | Where to type the name | Sent when | Default |
|---|---|---|---|
| NPC, Note, Terminal | A `! Name` row in **Lines** | The conversation reaches that row | None. The Terminal's example text sends `Terminal Used`. |
| Objective | **Complete Signal** | The objective is completed | Empty |
| Arena | **Finished Signal** | The last wave is defeated | `Arena Finished` |
| Keypad | **Open Signal** | The correct code is entered | `Keypad Opened` |
| Crate, Glass Pane | **Broken Signal** | The object breaks | Empty |

In a `! Name` row, the `!` tells the game that the row is a signal and not dialogue. It isn't part of the name: `! Open Gate` sends the
signal `Open Gate`.

If a level has more than one Keypad or Arena, give each one a different signal name. Otherwise, using one also triggers everything
connected to the other.

### Build a closed door sector

Doors, gates and secret rooms in the Extras all start with a closed door sector. This is a thin sector between two rooms whose ceiling is
lowered to its floor, so it blocks the way.

1. Leave a narrow gap between two rooms, such as 16 units.
2. Press **R** for Sector Mode, then **2** for the Rectangle tool. Draw a rectangle that fills the gap. It must touch both rooms.
3. Right-click the new sector to select it. Its settings open in the inspector.
4. Type a name in the **Name** field at the top, such as `Gate`. This makes the sector easy to find in lists later.
5. Under **Floor 1**, set **Floor Height** to the same value as the floors of the rooms.
6. Set **Ceiling Height** to that same value. The sector is now closed. The ceiling can't go below the floor, so if a value isn't accepted,
   change the other one first.
7. To give it a door texture, press **G** for Geometry Mode and right-click the wall of the sector that faces the room. Drag a texture from
   `Textures/Doors` onto the texture box in the **Top** tab. Repeat for the other side.

Don't use **Make Door** on this sector. It lets the player open the door by pressing **E**, without the code, conversation or fight that
should open it.

### Make a door open when a signal is sent

This example opens the `Gate` sector when the signal `Open Gate` is sent. First, add the action:

1. Press **R** for Sector Mode and right-click the gate on the map. If it's too thin to click, zoom in with **+**, or click its name in the
   **Hierarchy**.
2. In the inspector, open **Floor 1**, then open **Dispatches**.
3. Click **Add dispatch...** and choose **Door**. A dispatch named `Door` is added.
4. Set its **Door Type** to **Open and Stay**, so the gate stays open. With **Open, Wait, Close**, it would close again after a few seconds.

Then add the event that runs it:

5. Open **Events**, just above **Dispatches**.
6. Click **Add event...** and choose **Lua Signal**.
7. Type `Open Gate` in **Signal Name**. Don't type the `!`.
8. Set **Tag** to **(no tag)**. New events are linked to the first event tag in the project, and would also trigger everything that uses that
   tag.
9. Click **+ Add Direct Call**. Two fields appear:
   - **Call** is the object to use. Leave it on **This floor**.
   - **Dispatch** is the action to run. Choose `Door`. The text below it should say **1 dispatch will run**.

The finished gate looks like this in the inspector:

| Section | Field | Value |
|---|---|---|
| **Dispatches > Door** | **Name** | `Door` |
| | **Door Type** | **Open and Stay** |
| **Events > Lua Signal** | **Tag** | **(no tag)** |
| | **Call** | **This floor** |
| | **Dispatch** | `Door` |
| | **Signal Name** | `Open Gate` |

The gate rises to 4 units below the lowest ceiling next to it, so both rooms need ceilings that are high enough to walk under.

### Use a signal for something else

The steps are the same for any other reaction. Select the object, add a dispatch, then add a **Lua Signal** event that calls it:

| To | Select | Dispatch |
|---|---|---|
| Open or close a door | The door's sector | **Door** |
| Move a platform made from a sector | Its sector | **Lift** |
| Change the lighting in a room | The room's sector | **Set Light** |
| Make an enemy appear | The enemy, with **Enabled** unticked | **Enable** |
| Complete an objective | The Objective | **Complete Objective**, which it already has |
| Start a Moving Platform | The Moving Platform | **Start Platform**, which it already has |
| Show a message | Any object | **Show Message** |

To make one signal do several things, click **+ Add Direct Call** again for each extra dispatch. You can also give several objects their
own event with the same signal name.

### If nothing happens

1. Compare the signal's name on both sides, letter by letter.
2. Check the text under **Dispatch** in the event. If it says **(missing)**, choose the dispatch again.
3. Add a **Show Message** dispatch to the receiver and call it from the same event. If the message appears, the signal works and the problem
   is in the other dispatch.
4. If it doesn't appear, check that the sender reaches the point where it sends the signal. In a conversation, rows after an answer are
   only reached if the player picks the answer that leads to them.

For more about events and dispatches, see [page 9 of the beginner's guide](../guide/09-Events-And-Dispatches.md).

## Good to know

- **The Extras are optional.** The rest of the kit doesn't depend on them, so you can delete `Assets/Extras` if you don't need them.
- **Customizing a prefab:** to change a single instance, edit it in the level. To create your own version, duplicate the prefab and edit
  the copy.
- **Replacing the art:** the NPCs use recolored versions of the player's marine sprite. To use your own art, replace the **Sprite** and
  the flipbooks.

---

Next: [Dialogue and shops](Extras-Talks-And-Shops.md)
