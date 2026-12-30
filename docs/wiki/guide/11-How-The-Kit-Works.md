# 11. How the Kit Works

The rules of the kit's game aren't built into the engine. They're in prefabs, variables and scripts that you can open and
change. This page is the overview, and the next ones go through each part.

## Shared variables

Most parts of the kit aren't connected directly. They communicate by reading and changing shared **variables**.

```
   A Medikit                             The HUD
   "add 25 to Health"                    "show Health"
          |                                  ^
          +------->  Health = 75  -----------+
                         ^
                         |
   A monster's bite: "take away 12"
```

That's why you can replace one part, such as the whole HUD, without breaking the rest.

## Before you change anything

1. **Duplicate first,** if you're making something new. If you're changing the original, keep a copy of your project.
2. **Edit the prefab file,** not a copy in a level, when you want the change everywhere. Save with **Ctrl + S**.
3. **Change one thing at a time** and press **P** to see what it did.

## Where things are

Everything is in the project's `Assets` folder.

| Folder | What's in it |
|---|---|
| `Prefabs/Player` | The player, with most of the game's rules |
| `Prefabs/Enemies`, `Prefabs/Projectiles` | Enemies, and what they and your weapons fire |
| `Prefabs/Weapons/In Hand` | The weapons you hold |
| `Prefabs/Weapons/Pickups` | The weapons on the floor that give you those |
| `Prefabs/Pickups`, `Prefabs/Decorations`, `Prefabs/Hazards`, `Prefabs/Level Logic` | Things you place in levels |
| `Prefabs/Effects` | Explosions, blood, bullet puffs, casings and splashes |
| `Presets` | Sector and floor presets |
| `UI Layouts` | The HUD and menus |
| `Animations` | Flipbooks for enemies and weapons |
| `Scripts`, `Shaders` | The code. Each file starts with a comment that explains it. |

The kit's fuzz shader (`Shaders/Fuzz.glsl`) runs on every level and might slow the game down.
[Troubleshooting](17-Troubleshooting.md#playing-the-level) says how to turn it off.

## Variables

These are in **Project Settings > Global Event Variables**. "Global" means they last from level to level.

| Variable | What it holds |
|---|---|
| `Health`, `Armor` | The player's health and armor |
| `ArmorType` | 0 is none, 1 is green, 2 is blue |
| `Bullets`, `Shells`, `Rockets`, `Cells`, `Grenades` | Ammo |
| `MaxBullets` and so on | The most ammo the player can carry |
| `CurrentAmmo` | The ammo of the weapon in hand, for the HUD |
| `SpareAmmo` | What that weapon has left to load, for the HUD. -1 if it doesn't reload |
| `HasPistol`, `HasShotgun` and so on | 1 if the player owns that weapon |
| `HasBackpack` | 1 if the player found a Backpack |
| `HasRedKey`, `HasBlueKey`, `HasYellowKey` | 1 if the player has that key |
| `Berserk`, `Invulnerable`, `RadSuit`, `Invisible`, `LightAmp` | 1 while that powerup is on. `LightAmp` is the Vision Goggles. |
| `Kills`, `Items`, `Secrets`, `Time` | The player's score for this level |
| `TotalKills`, `TotalItems`, `TotalSecrets` | How many there are in this level |
| `Skill` | 1 to 5, from the skill menu |
| `GoreLevel` | The Gore option: 0 is off, 1 is normal, 2 is extra |
| `IncomingDamage` | A hit that's about to be applied, [below](#how-the-player-gets-hurt) |
| `MenuState` | 0 is no menu, 1 is the pause menu, 2 is a screen that Esc can't interrupt |
| `PistolStart` | 1 when the next level should give a fresh start |

## Tags

Tags are labels on entities and floors. They're in **Project Settings > Tags**.

| Tag | What it's for |
|---|---|
| `Player` | Pickups, triggers and doors only react to this |
| `Enemy` | On every enemy, for your own events and scripts |
| `Bleeds` | Shots draw blood instead of a puff |
| `Kickable` | A kick pushes it instead of hurting it, like the Explosive Barrel |
| `Ray Ignore` | The Use key goes through it, so it never blocks a switch. All of `Prefabs/Decorations` has it. Bullets still hit it if it has a collider. |
| `Pickup` | On every pickup |
| `Easy`, `Normal`, `Hard` | [Skill levels](05-Prefabs.md#skill-levels) |
| `Hurts`, `Liquid`, `Water`, `Nukage`, `Lava`, `Secret` | On floors. The presets add them. |
| `RedKey`, `BlueKey`, `YellowKey` | The player gets one with each key. Locked doors look for it. |
| `HUD`, `Pause Menu`, `Death Screen` and so on | On everything belonging to that screen, so one call can show it all |

**Event tags** are a separate list, in **Project Settings > Event Tags**. They connect events to dispatches, as on
[page 9](09-Events-And-Dispatches.md#connecting-events-to-dispatches).

## How the player gets hurt

All damage to the player goes through the **PlayerHealth** script on the player prefab. It takes off armor, then health, plays the pain
sound, and tells the HUD to flash. Nothing should lower `Health` directly, or armor and invulnerability won't count.

A dispatch does it in two steps:

1. **Set Variable:** `IncomingDamage` to 15.
2. **Next dispatch:** call **Take Damage** on the player.

A script can do it in one:

```lua
Global.ApplyDamage(target, 20, entity)   -- who, how much, and who did it
```

That works on enemies too. An enemy's **DoomMonster** script takes the hit, decides whether it flinches and whether to turn on
its attacker, and lowers the **Health** on its **Monster AI**.

A hit also shoves an enemy away from whoever did it. To choose where the shove comes from, or to leave it out, make a `Hit`:

```lua
local hit = new Hit(20, entity, explosionCentre)   -- how much, who did it, where it came from
hit.push = false                                   -- or no shove at all
hit:Deal(target)
```

## How a level starts and ends

```
   The level starts
     |-- the player runs "New Level":     clears the score, keys and powerups
     |-- if Health is 0, or PistolStart is 1:
     |       runs "Pistol Start":         full health, a pistol and 50 bullets
     |
   The player reaches an exit
     |-- the Intermission shows the score
     |-- the next level loads
     |
   The player dies
     |-- the Death Screen shows
     |-- Try Again restarts the level, with Health still at 0, so it's a Pistol Start
```

**New Game** and **Select Level** set `Health` to 0 before loading, for the same reason. **Restart Level** sets `PistolStart` instead,
because setting `Health` to 0 would kill the player.

When you press **P** in the editor, none of those buttons were used. The level starts with the values in **Global Event
Variables**, so change them there to test with other weapons or ammo.

---

Next: [The player](12-Inside-The-Player.md)
