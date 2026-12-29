# Recipes

Each recipe combines several Extras into something you can use in a level. They use these steps, which are explained in full on the first
page:

- [Build a closed door sector](README.md#build-a-closed-door-sector)
- [Make a door open when a signal is sent](README.md#make-a-door-open-when-a-signal-is-sent)
- [Hang a prefab on a wall](README.md#hang-one-on-a-wall)

To select an entity, press **E** for Entity Mode and right-click it on the map. To select a sector, press **R** for Sector Mode and right-click
it.

## A locked gate with a hidden code

The player must find a code to open a locked gate, guided by two objectives.

**1. Build the gate.** Build a closed door sector named `Gate`, and mount a **Keypad** on the wall next to it. On the **Keypad** script, set
**Code** to `7302`, click **Pick** next to **Door** and click the gate on the map.

**2. Hide the code.** Drag a **Note** into a room away from the gate. On its **Conversation** script, replace **Lines** with these two rows:

```
The gate code is 7302. Don't lose it again!
! Code Found
```

The second row sends the signal `Code Found` after the player has read the first one.

**3. Add the first objective.** Drag in an **Objective** and set its **Text** to `Find the gate code`. To complete it when the note is read:

1. Open **Events**, click **Add event...** and choose **Lua Signal**.
2. Set **Signal Name** to `Code Found` and **Tag** to **(no tag)**.
3. Click **+ Add Direct Call**. Leave **Call** on **This entity** and set **Dispatch** to `Complete Objective`.

**4. Add the second objective.** Drag in another **Objective**, set its **Text** to `Open the gate` and untick **Show At Start**. Add the same event as
above, but set **Signal Name** to `Keypad Opened`. The Keypad sends this signal when the code is correct.

**5. Connect the objectives.** Select the first Objective, click **Pick** next to **Next** and click the second one on the map.

## An NPC who opens a door

The player asks an NPC to open a vault.

**1. Build the door.** Build a closed door sector named `Vault Door`.

**2. Write the conversation.** Drag in a **Talking Marine** and replace its **Lines** with:

```
The vault? I can open it for you.
> Do it. -> open
> Not yet.
# open
! Open Vault
= after
Done. Watch yourself in there.
# after
It's open. Go on.
```

"Do it." jumps to `# open`, which sends the signal `Open Vault`. The `= after` row makes later conversations start at `# after`, so the NPC
doesn't offer to open the door again. "Not yet." ends the conversation.

**3. Make the door react.** Select the `Vault Door` sector. Under **Floor 1**:

1. In **Dispatches**, add **Door** and set **Door Type** to **Open and Stay**.
2. In **Events**, add **Lua Signal**. Set **Signal Name** to `Open Vault` and **Tag** to **(no tag)**.
3. Click **+ Add Direct Call**. Leave **Call** on **This floor** and set **Dispatch** to `Door`.

## A shop that unlocks after a fight

The player clears an arena, gets paid and can then enter a shop.

**1. Build the arena.** Follow [Create an arena](Extras-Fights.md#create-an-arena). When it's cleared, it sends the signal `Arena Finished`.

**2. Build the shop.** Draw a small room next to the arena, with a closed door sector named `Shop Door` between them. Place a **Shopkeeper** inside
the room.

**3. Open the shop.** Select the `Shop Door` sector. Under **Floor 1**:

1. In **Dispatches**, add **Door** and set **Door Type** to **Open and Stay**.
2. In **Events**, add **Lua Signal**. Set **Signal Name** to `Arena Finished` and **Tag** to **(no tag)**.
3. Click **+ Add Direct Call**. Leave **Call** on **This floor** and set **Dispatch** to `Door`.

**4. Pay the player.** On the same floor:

1. In **Dispatches**, add **Set Variable**. Set **Variable** to `Money`, **Operation** to **Add** and **Value** to 100.
2. In the **Lua Signal** event, click **+ Add Direct Call** again and set the new **Dispatch** to `Set Variable`. The event now has two calls and runs
   both.

## Restoring the power

The player explores a dark base, then restarts a generator to turn the lights back on.

**1. Make the rooms dark.** Select all of the rooms by holding **Ctrl** and right-clicking them in Sector Mode. Under **Lighting**, set **Light
Color** to a dark grey, with a red, green and blue of about 20.

**2. Give the player a flashlight.** Replace the Player with the [Modern Player](Extras-Modern-Player.md). **T** turns on the flashlight.

**3. Add the generator.** Mount a **Terminal** on a wall in the last room and replace its **Lines** with:

```
GENERATOR STOPPED.
> Restart it -> start
> Leave it off
# start
! Power On
= done
POWER RESTORED.
# done
GENERATOR RUNNING.
```

Picking "Restart it" sends the signal `Power On`. After that, the terminal only shows "GENERATOR RUNNING."

**4. Turn the lights on.** Do this for each dark room. Select its sector and open **Floor 1**:

1. In **Dispatches**, add **Set Light**. Leave **Light From** on **Colour** and set **Light** to a bright colour.
2. In **Events**, add **Lua Signal**. Set **Signal Name** to `Power On` and **Tag** to **(no tag)**.
3. Click **+ Add Direct Call**. Leave **Call** on **This floor** and set **Dispatch** to `Set Light`.

**5. Optional: add an ambush.** Place enemies in a small room behind a closed door sector, and make that door open with the signal `Power On`.

## A crate that reveals a secret room

**1. Build the secret room.** Draw a small room behind a wall, with a closed door sector between it and the main room. Give the door the same
texture as the wall around it, so it isn't obvious.

**2. Add the crate.** Drag a **Crate** into the main room. On its **Breakable** script, set **Broken Signal** to `Crate Broken`.

**3. Open the room.** Select the door sector. Under **Floor 1**:

1. In **Dispatches**, add **Door** and set **Door Type** to **Open and Stay**.
2. In **Events**, add **Lua Signal**. Set **Signal Name** to `Crate Broken` and **Tag** to **(no tag)**.
3. Click **+ Add Direct Call**. Leave **Call** on **This floor** and set **Dispatch** to `Door`.

**4. Count it as a secret.** Select the secret room's sector. Click the **⋮** on its **Floor 1** header, choose **Apply Preset** and pick **Secret**.

## A jump pad out of a pit

1. Draw a sector inside a room and set its **Floor Height** 200 units lower than the room's floor. This is the pit.
2. Make sure the room's ceiling is at least 100 units above its floor, so the player doesn't hit it.
3. Drag a **Jump Pad** into the pit, near the edge the player should land on. The default **Up** value of 750 launches the player about 230 units
   high, which is enough for this pit.
4. Change its **Rotation** so that it faces that edge.
5. On its **JumpPad** script, set **Forward** to 200. This pushes the player over the edge.
6. Press **P** and test it. If the player hits the wall, move the pad further from the edge. If they fall short, increase **Forward**.

---

Back to [The Extras](README.md)
