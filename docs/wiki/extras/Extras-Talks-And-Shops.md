# Dialogue and Shops

The Extras include several NPCs that the player can talk to by pressing **E**. The game is paused during a conversation.

| Prefab in `Extras/Prefabs/People` | Description |
|---|---|
| **Talking Marine** | An NPC with branching dialogue |
| **Shopkeeper** | Sells items in exchange for Money |
| **Wounded Marine** | Gives the player a shotgun, once |
| **Patrolling Marine** | Follows a patrol route and can be talked to |

The **Companion** is covered in [Arenas, bosses and the companion](Extras-Fights.md#the-companion).

## Dialogue controls

| Key | Action |
|---|---|
| **E**, **Enter** or left click | Reveal the full text, then continue |
| **W** / **S**, arrow keys or mouse wheel | Move between answers |
| **1** to **6** | Select an answer directly |

## Create a conversation

1. In the Asset Browser, open `Extras/Prefabs/People` and drag a **Talking Marine** into a room.
2. Press **E** for Entity Mode and right-click the NPC on the map to select it.
3. In the inspector, find the **Conversation** script. Everything about the dialogue is set there.
4. Set **Speaker** to the NPC's name, or leave it empty to hide the name.
5. Open **Lines**. Each row is one line of dialogue, and the list already contains an example. Right-click a row to delete it.
6. Click **+ Add** for each new line and enter the text.
7. Press **P**, walk up to the NPC, look at them and press **E**.

Lines are shown in order from top to bottom. The conversation ends after the last one.

## Answers

Start a row with `>` to add an answer. Use `->` to specify the **label** the conversation jumps to when that answer is selected. A label
is a row that starts with `#`. It marks a place in the conversation and isn't shown to the player. In this example, each line is one row in
**Lines**:

```
Do you need anything?
> Where is the exit? -> exit
> No, thanks.
# exit
North, behind the red door.
```

This is what happens in the game:

1. The NPC asks "Do you need anything?" and the two answers appear. Answers are shown together with the line above them.
2. If the player picks "Where is the exit?", the conversation jumps to the row `# exit`, and the NPC says "North, behind the red door."
3. If the player picks "No, thanks.", the conversation ends, because that answer has no `->`.

The name after `->` must match the name after `#` exactly. Label names are up to you.

- An answer without `->` ends the conversation.
- The conversation also ends when it reaches a new label, so one section never continues into the next.
- To return to a question, place a label above it and jump back with a `->` row:

```
# start
What do you want to know?
> Who are you? -> who
> Nothing.
# who
I'm the engineer.
-> start
```

Use no more than six answers per question. The dialogue box doesn't have space for more, and only the first six have a number key.

## Row types

| Row | Effect |
|---|---|
| `Hello there.` | Displays a line of dialogue |
| `> Yes -> yes` | Adds an answer that jumps to `# yes` |
| `# yes` | Defines a label |
| `-> yes` | Jumps to `# yes` |
| `= after` | Makes future conversations start at `# after` |
| `+ Medikit` | Gives the player a prefab from **Items** |
| `$ 25 -> poor` | Charges the player 25 Money. If they can't afford it, nothing is charged and the conversation jumps to `# poor`. |
| `! Open Vault` | Sends the Lua Signal `Open Vault` ([learn about signals](README.md#how-the-parts-talk-to-each-other)) |
| `@ Doctor` | Changes the speaker's name, for conversations with more than one speaker |

## Trigger something from a conversation

A row that starts with `!` sends a **Lua Signal**, which other objects in the level can react to. The player doesn't see this row. The text
after the `!` is the name of the signal, and you can choose any name.

In this example, the NPC opens a gate if the player asks for it:

```
The gate is locked. Should I open it?
> Yes, please. -> open
> Not now.
# open
! Open Gate
There you go.
```

If the player picks "Yes, please.", the conversation jumps to `# open`, sends the signal `Open Gate`, and then shows "There you go."

The NPC doesn't know which gate to open. The gate itself has to wait for the signal:

1. [Build a closed door sector](README.md#build-a-closed-door-sector). This is your gate.
2. [Make it open when the signal is sent](README.md#make-a-door-open-when-a-signal-is-sent), with `Open Gate` as the **Signal Name**.

## Give the player an item

This takes two steps: list the prefab in **Items**, then name it in **Lines**.

1. Select the NPC and open **Items** on its **Conversation** script.
2. Click **+ Add**, then drag the prefab from the Asset Browser onto the new row. For this example, use `Prefabs/Weapons/Pickups/Shotgun`.
3. In **Lines**, add a `+` row with the prefab's name:

```
Take this. You need it more than I do.
+ Shotgun
= after
# after
Good luck out there.
```

The first time, the NPC says the first line, gives the shotgun and the conversation ends at `# after`. From then on, conversations start at
`# after`, so the NPC only says "Good luck out there."

The `= after` row ensures the item is only given once. Without it, the player would receive another shotgun every time they talk to the
NPC.

The name after `+` must match the prefab's name, such as `Medikit` or `Ammo Box`. Use pickup prefabs from `Prefabs/Pickups` or
`Prefabs/Weapons/Pickups`, not the weapons in **In Hand**. The item is spawned at the player's position and collected immediately. If the
player can't use it, such as a Medikit at full health, it stays on the floor.

## Create a shop

![The shop](../images/extras-shop.jpg)

A shop is a conversation that charges the player for items. Each item needs an answer, plus a label containing a `$` row for the price and
a `+` row for the item:

```
What will it be?
> Medikit, $25 -> medikit
> Nothing.
# medikit
$ 25 -> poor
+ Medikit
A pleasure.
# poor
Come back with more money.
```

In this example, buying the Medikit charges 25 Money, gives the Medikit and shows "A pleasure." If the player has less than 25, the
conversation jumps to `# poor` instead, and nothing is charged.

1. Drag a **Shopkeeper** from `Extras/Prefabs/People` into the level and select it. It already sells a Medikit, bullets and a shotgun.
2. Open **Items** on its **Conversation** script. For each new item, click **+ Add** and drag the prefab from the Asset Browser onto the row.
3. In **Lines**, add an answer for each item, and a label with its `$` and `+` rows. The price in the answer is only text. The `$` row sets the amount the player is charged.
4. Give the player a way to earn Money, such as [Coins](Extras-Notes-And-Objectives.md#money), which are worth $10 each.

Enable **Show Money** to display the player's balance in the corner of the dialogue box.

## Set up a patrol

1. Drag a **Patrolling Marine** to the place where the route should start, and select it.
2. On its **Patrol** script, open **Stops**. Click **+ Add** for each place the NPC should walk to.
3. Enter each stop as a distance from the NPC's starting position: X and Z are the two directions on the map. Leave Y at 0.
4. To make the NPC return to the start, add a last stop of `0, 0, 0`.
5. Set **Wait At Stop** to the number of seconds to pause at each stop.

For example, the stops `200, 0, 0`, then `200, 0, 200`, then `0, 0, 0` make the NPC walk to two corners and then straight back.

The **Patrolling Marine** visits each position in the **Stops** list on its **Patrol** script, then returns to the first and repeats the
route.

Stops are relative to the NPC's starting position. For example, `200, 0, 0` is 200 units along the map's X axis, and `0, 0, 0` is the
starting position itself. **Wait At Stop** sets how many seconds the NPC pauses at each stop. Make sure there are no obstacles between
stops.

## Conversation settings

These fields are on the **Conversation** script:

| Field | Description |
|---|---|
| **Speaker** | The name displayed above the text |
| **Portrait** | An image displayed beside the text |
| **Lines** | The contents of the conversation |
| **Items** | The prefabs that `+` rows can give to the player |
| **Show Money** | Displays the player's Money |
| **Next Key** | The key that continues the conversation. **Enter** and left click always work as well. |
| **Letter Delay** | The delay between letters, in seconds. Set it to 0 to display text instantly. |
| **Typing Sound**, **Open Sound** | The sounds played while text appears and when the conversation opens. Leave empty for no sound. |
| **Box Color**, **Text Color**, **Text Size** | The appearance of the dialogue box |
| **Letters In Row** | The maximum number of characters per line. Reduce it if you increase **Text Size**. |

## Add dialogue to other objects

The Conversation script works on any entity, not only NPCs. For example, to add dialogue to a statue:

1. Select the statue. Click **Add Component** and add a **Collider**. Resize it to fit the statue, so the player can aim at it.
2. Drag `Extras/Scripts/Story/Conversation.lua` from the Asset Browser onto the **File Name** of a new **Custom Script** component, and fill in
   its **Lines**.
3. Open **Dispatches**, click **Add dispatch...** and choose **Call Function**. Type `Talk` in **Function**. This opens the dialogue.
4. Open **Events**, click **Add event...** and choose **Receive Ray**. This event runs when the player presses Use on the statue.
5. Set **Ray Type** to **Interact**, set the filter to **Include** and add `Player` to **Filter Tags**.
6. Set **Tag** to **(no tag)**, click **+ Add Direct Call**, leave **Call** on **This entity** and set **Dispatch** to `Call Function`.

## Troubleshooting

| Problem | Solution |
|---|---|
| The conversation ends too early | It may have reached a new `#` label, or be jumping to a label that doesn't exist. Missing labels are reported in the console. |
| The player doesn't receive an item | Check that the prefab is in **Items** and that its name matches the `+` row. |
| The player can receive an item repeatedly | Add a `= label` row after the `+` row. |
| Text doesn't fit in the dialogue box | Split it into two rows, or reduce **Letters In Row**. |

---

Next: [Notes and objectives](Extras-Notes-And-Objectives.md)
