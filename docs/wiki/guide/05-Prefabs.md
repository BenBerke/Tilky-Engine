# 5. Prefabs: Drag and Drop Your Game

## What a prefab is

A **prefab** is a ready-made thing saved as a file. The kit has one for every enemy, weapon, pickup
and decoration. To put one in your level, you just drag it onto the map.

```
  Asset Browser                         The map

  Prefabs/Enemies/Zombie.prefab  ---->  a zombie, ready to fight
```

There's no setup. A zombie you drop in already sees, chases, shoots, bleeds and dies. A medikit
already heals.

## Try it

1. In the Asset Browser, open **Prefabs > Enemies**.
2. Drag **Zombie** onto your room.
3. Open **Prefabs > Weapons > Pickups** and drag in **Shotgun**.
4. Open **Prefabs > Pickups > Ammo** and drag in **Shells**.
5. Press **P**, pick up the shotgun and fight.

To move something, press **E** for Entity Mode and drag it. To delete it, click it and press
**Delete**. To turn an enemy so it faces another way, right-click it and change its rotation.

## What's in the box

Open the **Prefab Gallery** level and press **P** to walk around all of these. Past the rows are
some things that aren't prefabs: a running **crusher** (a sector with the Crusher preset), an alcove
whose back wall is a **gateway** to a garden far away, a free-standing **booth that's bigger on the
inside** (its front is a gateway to a big hall), an alcove into an **endless corridor**, and through
the north wall a **room over room**: one sector with two floors, a low door into the bottom room and
stairs up to the top one.

### Enemies: `Prefabs/Enemies`

From weakest to strongest, roughly. The kit uses [Freedoom](https://freedoom.github.io/)'s art,
so each enemy has its own name, but it plays the part of a monster from Doom or Doom II:

| Enemy | In Doom | Attack |
|---|---|---|
| **Zombie** | Zombieman | Rifle, from a distance |
| **Shotgun Zombie** | Shotgun Guy | Shotgun, hurts up close |
| **Minigun Zombie** | Heavy Weapon Dude / Chaingunner | Fast bullets |
| **Sailor** | Wolfenstein SS | Bullets, like the Zombie but tougher |
| **Serpentipede** | Imp | Claws and fireballs |
| **Flesh Worm** | Demon / Pinky | Bites, fast and tough |
| **Stealth Worm** | Spectre | Like the Flesh Worm, but only a dark shimmer, like Doom's spectre |
| **Deadflare** | Lost Soul | Flies, and charges at you |
| **Trilobite** | Cacodemon | Flies, and spits fireballs |
| **Hangman** | Revenant | Fire that follows you |
| **Combat Slug** | Mancubus | Three explosive shots at once |
| **Technospider** | Arachnotron | Plasma |
| **Matribite** | Pain Elemental | Flies, and spits out Deadflares |
| **Pain Bringer** | Hell Knight | Tough, with claws and fireballs |
| **Pain Lord** | Baron of Hell | The Pain Bringer's bigger cousin |
| **Necromancer** | Arch-Vile | Sets you on fire from afar, and brings dead enemies back to life |
| **Assault Tripod** | Cyberdemon | Boss. Fires rockets. |
| **Large Technospider** | Spider Mastermind | Boss. Fires a stream of bullets. |
| **Captive Pod** | Commander Keen | Hangs from the ceiling and doesn't fight. When the last one in the level dies, the Lua signal **Captive Pods Freed** fires, for a door or anything else to listen for. |
| **Boss Brain** | Icon of Sin | Doesn't fight. Killing it finishes the level. Pair it with a **Boss Spitter**, below. |

Enemies wake when they see or hear you, and they can open doors.

### Weapons: `Prefabs/Weapons/Pickups`

**Pistol**, **Chainsaw**, **Shotgun**, **Super Shotgun**, **Minigun**, **Rocket Launcher**,
**Plasma Rifle** and **SKAG 1337**. The player always has fists and a pistol. Picking up any other
weapon switches to it, and the number keys change between them.

### Pickups: `Prefabs/Pickups`

| Folder | Prefabs |
|---|---|
| **Ammo** | Clip, Ammo Box, Shells, Shell Box, Rocket, Rocket Box, Cell, Cell Pack, Grenade, Grenade Box, Backpack |
| **Health** | Stimpack, Medikit, Health Bonus, Soul Sphere, Mega Sphere |
| **Armor** | Green Armor, Blue Armor, Armor Bonus |
| **Keys** | Red, Blue and Yellow Key, Red, Blue and Yellow Skull |
| **Powerups** | Berserk, Invulnerability, Radiation Suit, Partial Invisibility, Vision Goggles, Computer Map |

### Level pieces: `Prefabs/Level Logic`

These are what make a level into a game:

| Prefab | What it does |
|---|---|
| **Exit Switch** | Press it to finish the level. **Every level needs a way out.** |
| **Exit Trigger** | Walk through it to finish the level |
| **End Game Switch** | Finishes the whole game and shows the Victory screen. Use it in your last level. |
| **Switch** | Press it to fire the event tag "Switch 1", see [page 9](09-Events-And-Dispatches.md) |
| **Walk Over Trigger** | Walk through it to fire the event tag "Trigger 1" |
| **Teleport Trigger** and **Teleport Destination** | Step on the trigger to go to the destination. See below. |
| **Boss Spitter** and **Boss Target** | The Boss Brain's helpers. Once the Spitter sees you, it throws a cube at each Boss Target in turn, and every cube becomes a random monster. It stops when no Boss Brain is left. Put several Targets around your arena. |

Secrets aren't prefabs: a secret is a floor with the **Secret** preset, see
[page 12](12-Inside-The-Player.md#a-secret).

Switches are flat pictures that belong on a wall. After dragging one in, click **Snap to Wall** in its
inspector and right-click the wall.

### Also there

**Hazards** has the Explosive Barrel. **Decorations** has lamps, torches, pillars, trees, gore and
more. Some are solid and some you can walk through.

## Setting up a teleporter

Some prefabs have a field for you to fill in. The teleporter is the first one you'll meet:

1. Drag **Teleport Trigger** to where the player should step.
2. Drag **Teleport Destination** to where they should arrive.
3. Right-click the trigger. In the inspector, find its **Teleporter** script.
4. Drag the destination from the map or the **Hierarchy** panel into the **Destination** field.

## Skill levels

The main menu asks for a skill when you start a new game, as Doom does. A placed monster, item or anything
else can be left out of some skills with three tags:

| Tag | It's there on |
|---|---|
| **Easy** | Please Don't Kill Me! and Will This Hurt? (skills 1 and 2) |
| **Normal** | Bring On The Pain. (skill 3) |
| **Hard** | Extreme Carnage and Mayhem! (skills 4 and 5) |

- **No skill tag:** it's there on every skill. Most things don't need one.
- **One or more tags:** it's only there on those skills. A Zombie tagged **Normal** and **Hard** is gone
  on the two easy skills. A Medikit tagged **Easy** is an extra one for beginners.

Add the tags in the inspector, on the copy in your level. Level 1 has an example of each, with a comment
next to them. The **SkillFilter** script on the player removes the rest the moment a level starts.

The skill does more than choose what's there, as in Doom:

- **Skill 1:** you take half damage.
- **Skills 1 and 5:** ammo pickups give twice as much.
- **Skill 5 (Mayhem!, Doom's Nightmare):** monsters react and fire at once, Demon-type monsters move and
  bite twice as fast, and Imp, Cacodemon, Hell Knight and Baron fireballs fly twice as fast. A dead
  monster can come back where it first stood after 12 seconds. Every cheat except `idclev` is off.
- **Skills 1 and 2:** a Boss Spitter only throws every other cube.

### Playing a level on another skill in the editor

Pressing **P** in the editor skips the menu and gives skill 3. To try another:

1. Open **Project Settings** and find **Global Event Variables**.
2. Set **Skill** to 1–5 (1–2 Easy, 3 Normal, 4–5 Hard, 5 is Nightmare).
3. Press **P**.

Set it back to 3 when you're done: it's also the skill an exported game starts on until the player picks
one in the menu.

## Changing one, or changing all of them

The prefab file and the copies in your levels stay linked. This is the most useful thing to
understand about prefabs.

**To change just this one:** right-click it on the map and edit it. The inspector tints whatever you
changed, so you can see how it differs from the prefab. Everything else keeps following the prefab.

**To change all of them, everywhere:** double-click the prefab file in the Asset Browser, edit it
and save with **Ctrl + S**. Every copy in every level updates, except for values you changed by hand
on a copy.

Try it: double-click **Prefabs/Enemies/Zombie**, find **Monster AI** and raise **Health**. Now every
zombie in the game is tougher.

**To make a new kind of thing:** right-click a prefab in the Asset Browser, choose **Duplicate**, and
change the copy. A duplicated Zombie with more health and a different sprite is a new enemy. That's
all it takes.

---

Next: [Add a door](06-Doors.md)
