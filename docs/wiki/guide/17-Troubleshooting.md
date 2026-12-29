# 17. Troubleshooting

Pages 4, 6 and 7 cover problems with rooms, [doors](06-Doors.md#if-something-goes-wrong) and
[lifts](07-Lifts.md#if-something-goes-wrong). This page has the rest.

## Playing the level

**The game says there's no active camera.**
The level has no player, or it's disabled. Drag in **Prefabs/Player/Player**.

**There's no HUD, or no weapon on the screen.**
Add the layouts in **World Settings > UI Layouts**: HUD, Pause Menu, Death Screen, Intermission and Victory.

**The exit goes to the wrong level.**
Exits go to the next level in **Project Settings > Levels**, unless the exit's **LevelExit** script has a **Level** filled in.

**Something is missing when I play.**
Check that **Enabled** is ticked in its inspector, and that it doesn't have an **Easy**, **Normal** or **Hard** tag that leaves it out on this
skill.

**The game runs slowly.**
The kit's fuzz shader, which makes the Stealth Worm shimmer, runs on every level and might slow the game down. To turn it off,
remove `Fuzz.glsl` from **Project Settings > Default Assets > Post Shaders**. Then untick **Draw Only To Mask** on the **Stealth Worm** prefab, or it will be invisible.

## Prefabs

**I changed a prefab and nothing happened.**
Save it with **Ctrl + S**. **P** only saves the level.

**One copy didn't change.**
That copy has its own value, shown with a tint. Use **Revert** in the component's **⋮** menu.

## Enemies

**An enemy doesn't move.**
It may not have noticed you, or it may be stuck in a wall. If **Ambush** is on, noise doesn't wake it. If you changed **Kind** on its
**DoomMonster** script, check the spelling.

**An enemy never fires.**
If it should throw something, check **Projectile Prefab** on its **DoomMonster** script.

**Every enemy is too fast or too slow.**
Set **Project Settings > Scripting > Fixed Update Rate** to 35. The enemies count time in Doom's steps, 35 a second.

**I changed an enemy's speed and nothing happened.**
Its speed is in the script. See [page 13](13-Change-Enemies.md#what-to-change-and-where).

## Weapons and pickups

**I picked up a weapon but can't select it.**
The pickup has to set the same variable as the weapon's **Owned Variable**, and the weapon has to be in a **Weapon** field on
**WeaponHolder**.

**I changed Pistol Start, but nothing's different.**
Pressing **P** in a level doesn't use it. Start from the **Main Menu** level with **New Game**.

**The player keeps a new weapon after dying.**
Add a **Pistol Start** dispatch that sets its `Has...` variable to 0.

**A pickup does nothing.**
Its **Collide** event needs `Player` in **Filter Tags**, and its Collider needs **Is Trigger** on. Also check its **Condition**: a Medikit
doesn't work at full health.

**A pickup falls through the floor.**
Remove its Rigidbody.

## Events and dispatches

**An event doesn't happen.** Check these in order:

1. **Filter Tags:** does the entity that should set it off have the tag?
2. **Condition:** is it true?
3. **Max Triggers:** has it been used up?
4. **Enabled:** disabled entities don't listen for events.

**A call says "(missing)".**
Nothing on the target has a dispatch with that name. Pick it again.

**I can't tell whether a dispatch runs.**
Add a **Show Message** dispatch with the same name. If the message appears, it runs.

**A switch doesn't work.**
Stand closer. Then check its **Receive Ray** event: **Ray Type** should be **Interact**, and **Filter Tags** should have `Player`.

## Menus

**A new button works with the mouse but not the keyboard.**
Its **Signal Name** has to be `Menu Pick` followed by the button's exact name, and it needs the menu's tag.

**A menu stays on screen, or the game stays paused, in the next level.**
The button that loads the level also has to call **Hide** on the menu and run **Resume Game**.

**A number shows the wrong digits.**
Check the names of the digit pictures. `1` is the digit on the right.

## Scripts

**A script doesn't run.**
Look for an error under its **File Name** in the inspector.

**The script editor shows yellow warnings.**
The script still runs, but something may be misspelled. See
[Warnings in the script editor](../Luau.md#warnings-in-the-script-editor).

**"can't change 'y' of a Vector3 in a variable"**
Make a new vector, or change it on the component. See [Vectors in variables](../Vector.md#vectors-in-variables).

**"stopped: it ran for more than 10 seconds"**
There's a loop that never ends, on the line in the message.

## Still stuck?

Rebuild the problem as small as you can: a new level with one room and one enemy. If it works there, look for what's different.

---

Next: [Tune the feel](18-Tune-The-Feel.md)
