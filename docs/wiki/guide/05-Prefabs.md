# 5. Prefabs: Fill Your Level

A **prefab** is a ready-made object saved as a file. The kit has one for every enemy, weapon, pickup and
decoration. Drag one onto the map and it works: a zombie already sees, chases, shoots and dies.

## Try it

1. In the Asset Browser, open **Prefabs > Enemies** and drag **Zombie** into your room.
2. From **Prefabs > Weapons > Pickups**, drag in **Shotgun**.
3. From **Prefabs > Pickups > Ammo**, drag in **Shells**.
4. Press **P** and fight.

In Entity Mode (**E**), drag things to move them and press **Delete** to remove them. To turn an enemy, right-click it
and change its **Rotation**.

The **Prefab Gallery** level has every prefab in rows, so you can walk past and pick what you like.

## Enemies

These are in `Prefabs/Enemies`. Each one plays like a monster from Doom or Doom II, under a different name.

| Enemy | Doom's version | What it does |
|---|---|---|
| **Zombie** | Zombieman | Fires a rifle |
| **Sailor** | Wolfenstein SS | Fires bullets, tougher than the Zombie |
| **Shotgun Zombie** | Shotgun Guy | Fires a shotgun, dangerous up close |
| **Minigun Zombie** | Heavy Weapon Dude | Keeps firing while it can see you |
| **Serpentipede** | Imp | Claws, and throws fireballs |
| **Flesh Worm** | Demon | Fast, tough and bites |
| **Stealth Worm** | Spectre | A Flesh Worm that's hard to see |
| **Deadflare** | Lost Soul | Flies and charges at you |
| **Trilobite** | Cacodemon | Flies and spits fireballs |
| **Matribite** | Pain Elemental | Flies and spits out Deadflares |
| **Hangman** | Revenant | Fires missiles that follow you |
| **Technospider** | Arachnotron | Fires a stream of plasma |
| **Combat Slug** | Mancubus | Fires explosive shots in pairs |
| **Pain Bringer** | Hell Knight | Claws, and throws green fireballs |
| **Pain Lord** | Baron of Hell | A Pain Bringer with twice the health |
| **Necromancer** | Arch-Vile | Sets you on fire from far away, and raises the dead |
| **Large Technospider** | Spider Mastermind | Boss with a rapid-fire gun |
| **Assault Tripod** | Cyberdemon | Boss with rockets |
| **Captive Pod** | Commander Keen | Hangs from the ceiling and does nothing. The Lua Signal `Captive Pods Freed` fires when the last one dies. |
| **Boss Brain** | Icon of Sin | Finishes the level when you kill it. Use it with **Boss Spitter** and **Boss Target**, below. |

Enemies wake up when they see or hear you, and they can open doors.

## Weapons and pickups

Weapons are in `Prefabs/Weapons/Pickups`: Chainsaw, Pistol, Shotgun, Super Shotgun, Minigun, Rocket Launcher,
Plasma Rifle and SKAG 1337. The player starts with fists and a pistol.

The rest is in `Prefabs/Pickups`:

| Folder | What's in it |
|---|---|
| **Ammo** | Small and large pickups for each ammo type, grenades, and the Backpack |
| **Health** | Stimpack, Medikit, Health Bonus, Soul Sphere, Mega Sphere |
| **Armor** | Green Armor, Blue Armor, Armor Bonus |
| **Keys** | A key and a skull in red, blue and yellow |
| **Powerups** | Berserk, Invulnerability, Radiation Suit, Partial Invisibility, Vision Goggles, Computer Map |

`Prefabs/Hazards` has the Explosive Barrel. `Prefabs/Decorations` has lamps, torches, pillars, trees and gore.

## NPCs

`Prefabs/NPCs` contains an **NPC** that the player can talk to by pressing Use (**E**). Its dialogue is typed out in a box at the
bottom of the screen. To change the dialogue:

1. Right-click the NPC in your level and open its **Talk** dispatch.
2. Change the **Text**.

The appearance and typing speed of the box come from the **Dialogue** message template. See
[page 15](15-Change-The-UI.md#typewriter-effect).

## Level logic

| Prefab | What it does |
|---|---|
| **Exit Switch**, **Exit Trigger** | Finish the level when the player presses it or walks through it. **Every level needs a way out.** |
| **Secret Exit Switch**, **Secret Exit Trigger** | The same, for an exit that leads somewhere else. See [page 10](10-Finish-Your-Game.md#secret-exits). |
| **End Game Switch** | Finishes the whole game and shows the Victory screen |
| **Switch**, **Walk Over Trigger** | Set off something else, such as a door. See [page 9](09-Events-And-Dispatches.md). |
| **Teleport Trigger**, **Teleport Destination** | Move the player from one to the other. See [page 8](08-Hazards-And-Secrets.md#teleporters). |
| **Boss Death** | Reacts when every enemy of one kind is dead. See [page 13](13-Change-Enemies.md#recipe-a-door-that-opens-when-the-boss-dies). |
| **Boss Spitter**, **Boss Target** | The Spitter throws cubes at the Targets, and each cube turns into a random monster. It stops when no Boss Brain is left. |
| **Text Screen** | Story text between levels. See [page 10](10-Finish-Your-Game.md#story-text). |

Switches belong on walls. After you place one, press **E** for Entity Mode and right-click it, click **Snap to Wall** in the inspector, then
right-click the wall on the map.

## Change one copy, or all of them

Copies in your levels stay linked to the prefab file.

- **To change one copy,** right-click it on the map in Entity Mode (**E**) and edit it. The inspector tints the values you changed. Those no
  longer follow the prefab; everything else still does.
- **To change every copy,** double-click the prefab file in the Asset Browser, edit it and press **Ctrl + S**.
- **To give it children,** such as a flashlight on a player, open the prefab and press **+ Add Child** in the list on the
  left. Drag entities in the list to put them under another one, or drag a prefab from the Asset Browser onto one.
  Children you put under a single copy in a level stay on that copy until you press **Add to Prefab** in their inspector.
- **To make a new prefab,** right-click a prefab in the Asset Browser, choose **Duplicate**, and edit the duplicate.
  It's a separate file, so the original isn't affected.

Try it: double-click **Prefabs/Enemies/Zombie**, raise **Health** under **Monster AI**, and save. Every Zombie in the game
is now tougher.

## Skill levels

A new game asks for one of five skill levels. To have something appear only on some of them, give it one or more
of these tags in the inspector:

| Tag | Skills | Names in the menu |
|---|---|---|
| **Easy** | 1 and 2 | Please Don't Kill Me!, Will This Hurt? |
| **Normal** | 3 | Bring On The Pain. |
| **Hard** | 4 and 5 | Extreme Carnage, Mayhem! |

Anything without one of these tags is there on every skill. A Zombie tagged **Normal** and **Hard** is missing on the
easy skills, and a Medikit tagged **Easy** is a bonus for beginners.

Skill also changes a few rules, as in Doom:

- **Skill 1:** you take half damage.
- **Skills 1 and 2:** a Boss Spitter throws only every other cube.
- **Skills 1 and 5:** ammo pickups give twice as much.
- **Skill 5:** monsters react at once, some move and shoot faster, and the dead can come back to life after 12
  seconds. Cheats are off, except `idclev`.

Pressing **P** in a level plays it on skill 3. To test another, change **Skill** in **Project Settings > Global Event
Variables**, and set it back to 3 afterwards.

---

Next: [Add a door](06-Doors.md)
