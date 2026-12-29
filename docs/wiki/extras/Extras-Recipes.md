# Recipes

Each recipe puts a few Extras together. Read [how to put one in your level](README.md#put-one-in-your-level) first.

## A locked gate, and a code to find

The player hears about a gate, finds the code and opens it.

1. Build the gate and its [Keypad](Extras-World-Objects.md#keypad), with the **Code** `7302`.
2. Drag in an **Objective** with the text `Find the gate code`.
3. Drag in a second one with the text `Open the gate`, and turn off its **Show At Start**. Set the first one's **Next** to it.
4. Put a **Note** somewhere far from the gate, with these **Lines**:

```
The gate code is 7302. Don't lose it again!
! Code Found
```

5. On the first Objective, add a **Lua Signal** event with the name `Code Found` that calls **Complete Objective**.
6. On the second, do the same with the name `Keypad Opened`.

## A door that somebody opens for you

1. Build a shut door sector, as for the [Keypad](Extras-World-Objects.md#keypad).
2. On that sector's floor, add a **Door** dispatch and set its **Door Type** to **Open and Stay**.
3. Add a **Lua Signal** event with the name `Open Vault` that calls it.
4. Drag in a **Talking Marine**, with these **Lines**:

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

## A shop that opens after a fight

1. Build an [arena](Extras-Fights.md#an-arena). Its **Finished Signal** is `Arena Finished`.
2. Next to it, build a small room with a **Shopkeeper**, behind a shut door sector.
3. On the door's sector, add a **Lua Signal** event with the name `Arena Finished` that calls a **Door** dispatch set to **Open and Stay**.
4. To pay the player, let the same event call a second dispatch: **Set Variable**, which adds 100 to `Money`.

## Turn the power back on

A dark base that lights up when the player restarts the generator.

1. Build your rooms and set their **Light** low, around 20.
2. Use the **Modern Player**, who has a flashlight.
3. Hang a **Terminal** in the last room, with these **Lines**:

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

4. On each dark sector, add a **Lua Signal** event with the name `Power On` that calls a **Set Light** dispatch.
5. For a surprise, hide enemies behind a shut door sector and open it with the same signal.

## A crate that opens a secret

1. Put a **Crate** somewhere, and set its **Broken Signal** to `Crate Broken`.
2. On a shut sector nearby, add a **Lua Signal** event with that name that calls a **Door** dispatch.

The player breaks the crate, and a secret room opens. Apply the kit's **Secret** preset to that room to count it as a secret.

## A pit with a jump pad out of it

1. Draw a pit with its floor 200 lower than the room around it.
2. Put a **Jump Pad** in it. The default **Up** of 750 reaches about 230 units.
3. Put the pad near the edge, turn it towards the room and set **Forward** to 200, so the player lands on the edge instead of in the pit.
4. Try it, and change **Forward** until it feels right.

---

Back to [the Extras](README.md)
