# Notes and Objectives

The prefabs on this page are in `Extras/Prefabs/Story`.

## Notes and terminals

A **Note** lies on the floor and a **Terminal** hangs on a wall. The player reads them by looking at them and pressing **E**.

### Add a note

1. Drag **Note** into a room, press **E** for Entity Mode and right-click it.
2. On its **Conversation** script, set **Speaker** to the title, such as `Note`.
3. Open **Lines** and replace the example text. Each row is shown as a separate page.
4. Press **P** to test it.

### Add a terminal

1. Drag **Terminal** into a room and [mount it on a wall](README.md#hang-one-on-a-wall).
2. On its **Conversation** script, open **Lines** and replace the example text.

Notes and terminals use the same **Conversation** script as NPCs. They can have answers, give items and send signals, as described in
[Dialogue and shops](Extras-Talks-And-Shops.md).

### Example: a terminal that opens a gate

In this example, the player picks "Open the gate" on a terminal, and a gate elsewhere in the level opens.

**1. Build the gate.** Follow [Build a closed door sector](README.md#build-a-closed-door-sector) and name the sector `Gate`. Any closed door
sector can be the gate. It becomes the gate when you give it the event in step 3.

**2. Write the terminal's text.** Select the terminal and enter these rows in **Lines**, one row per line:

```
WELCOME.
> Read the log -> log
> Open the gate -> gate
> Log out
# log
DAY 15: The gate is not stable.
# gate
! Open Gate
GATE OPENED.
```

| Rows | What they do |
|---|---|
| `WELCOME.` | The first text the player sees |
| `> Read the log -> log` | An answer. Picking it jumps to the row `# log`. |
| `> Open the gate -> gate` | An answer. Picking it jumps to the row `# gate`. |
| `> Log out` | An answer without `->`, which closes the terminal |
| `# log`, `# gate` | Labels. They mark where the answers lead and aren't shown. |
| `! Open Gate` | Sends the Lua Signal `Open Gate` to the level. The player doesn't see this row. |
| `GATE OPENED.` | Text shown after the signal is sent |

The terminal only announces `Open Gate`. It doesn't know which sector is the gate, so nothing opens yet.

**3. Make the gate react.** Select the gate's sector: press **R** for Sector Mode and right-click it on the map. Then, in the inspector under
**Floor 1**:

1. Open **Dispatches**, click **Add dispatch...** and choose **Door**. Set **Door Type** to **Open and Stay**.
2. Open **Events**, click **Add event...** and choose **Lua Signal**.
3. Type `Open Gate` in **Signal Name**, without the `!`.
4. Set **Tag** to **(no tag)**.
5. Click **+ Add Direct Call**. Leave **Call** on **This floor** and set **Dispatch** to `Door`.

**4. Test it.** Press **P**, use the terminal and pick "Open the gate". The game is paused while the terminal is open, so the gate starts
moving when you close it.

If the gate doesn't open, see [If nothing happens](README.md#if-nothing-happens). Each field is explained in
[Make a door open when a signal is sent](README.md#make-a-door-open-when-a-signal-is-sent).

## Objectives

An **Objective** displays a goal in the top right corner of the screen.

![An objective in the corner](../images/extras-objective.jpg)

### Add an objective

1. Drag an **Objective** into the level. It's invisible during gameplay. In the editor, it's shown as a square on the map.
2. Press **E** for Entity Mode and right-click the square to select it.
3. On its **Objective** script, set **Text** to the goal, such as `Find the generator`.
4. Leave **Show At Start** ticked to show it as soon as the level starts.

The objective now appears, but nothing completes it yet. Choose one of the following two ways.

### Complete it when the player reaches a place

1. Drag the Objective to the place the player has to reach.
2. Tick **Complete When Reached** on its **Objective** script.
3. On its **Collider** component, set **Radius** so that the circle covers the doorway or room. The default is 64, which makes an area 128
   units wide. **Height** must reach the player.

### Complete it with a signal

Use this for goals such as talking to an NPC, reading a note, entering a code or clearing an arena. In this example, the objective is
completed when the player reads a note.

First, make the note send a signal. Select the note and add a `!` row at the end of its **Lines**:

```
The generator is in the basement.
! Note Read
```

Then make the Objective react to it:

1. Select the Objective and open **Events** in the inspector.
2. Click **Add event...** and choose **Lua Signal**.
3. Type `Note Read` in **Signal Name**, without the `!`.
4. Set **Tag** to **(no tag)**.
5. Click **+ Add Direct Call**. Leave **Call** on **This entity** and set **Dispatch** to `Complete Objective`. The prefab already has this
   dispatch, so you don't need to add one.

Keypads, arenas and crates send signals from a field instead of a `!` row. For their names, see
[Where each Extra sends its signal](README.md#where-each-extra-sends-its-signal).

A completed objective turns green and disappears after 3 seconds.

### Chain objectives together

To show a second objective after the first one is completed:

1. Drag in a second **Objective** and set its **Text**.
2. Untick **Show At Start** on the second one, so it stays hidden for now.
3. Select the first Objective. Click **Pick** next to **Next**, then click the second Objective on the map.
4. Give the second Objective its own way to be completed, as described above.

The second objective appears once the first one has turned green and disappeared. If the player already completed the second one by then, it
isn't shown again. Objectives with **Complete When Reached** can only be completed while they're shown.

Several objectives can be active at once. They are listed below each other.

### Objective settings

| Field | Description |
|---|---|
| **Text** | The text displayed on screen |
| **Show At Start** | Shows the objective when the level starts. If unticked, it's shown by the previous objective's **Next** field, or by an event that calls its `Show Objective` dispatch. |
| **Complete When Reached** | Completes the objective when the player enters its Collider. This only works while the objective is shown. |
| **Next** | The objective to show after this one is completed |
| **Complete Signal** | The name of a Lua Signal to send when the objective is completed, such as to open a door. Leave it empty to send nothing. |
| **New Sound**, **Done Sound** | The sounds played when the objective appears and when it's completed |
| **Done Seconds** | How long the completed objective stays on screen, in seconds |

## Money

**Money** is a number that the kit stores for the player. Shops take it, and Coins add to it.

Drag **Coins** from `Extras/Prefabs/Story` into the level. The player picks them up by walking over them, and gets $10.

### Change how much Coins give

1. Double-click the **Coins** prefab in the Asset Browser to change all Coins, or select one in the level to change only that one.
2. Open **Dispatches**. There are several named `Pick Up`, which all run when the player touches the Coins.
3. In the **Set Variable** dispatch, change **Value** from 10 to the new amount.
4. In the **Show Message** dispatch, change the text "Picked up $10." to match.
5. If you changed the prefab, press **Ctrl + S**.

### Give money in another way

`Money` is a [variable](../guide/11-How-The-Kit-Works.md#variables), so any object can change it with a **Set Variable** dispatch. For example,
to pay the player 100 when an arena is cleared, select any sector in the level. Then, under **Floor 1**:

1. In **Dispatches**, add **Set Variable**. Set **Variable** to `Money`, **Operation** to **Add** and **Value** to 100.
2. In **Events**, add **Lua Signal**. Set **Signal Name** to `Arena Finished` and **Tag** to **(no tag)**.
3. Click **+ Add Direct Call**, leave **Call** on **This floor** and set **Dispatch** to `Set Variable`.

### When Money is reset

With the **Modern Player**, Money is reset to 0 when the player dies or starts a new game. The classic **Player** keeps it. To reset it there
too:

1. Double-click `Prefabs/Player/Player` in the Asset Browser and open **Dispatches**.
2. Add a **Set Variable** dispatch and change its **Name** to `Pistol Start`. Dispatches with this name run when the player starts over.
3. Set **Variable** to `Money`, **Operation** to **Set** and **Value** to 0.
4. Press **Ctrl + S**.

---

Next: [Arenas, bosses and the companion](Extras-Fights.md)
