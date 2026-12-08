# Tune the feel

Every number that decides how the kit *feels* is a field you can change in the inspector, with no code:
screen shake, view bob, weapon sway, screen blood, gore, the status bar face, dropped items and more. This
page lists them all: which script has each field, where that script sits, and what the field does.

## How to change a field

1. Find the prefab or UI layout from the **Where** line of the section (for example
   `Prefabs/Player/Player.prefab`) in the Asset Browser, and open it.
2. In the inspector, open the script's foldout (for example **ViewFeel**). Its fields are listed there.
3. Change the number. Every copy of the prefab in every level follows, unless that copy has its own override
   (see [Prefabs](05-Prefabs.md)).

To change one level only, click the copy in that level instead. Its change becomes an override.

## What the defaults are

- **Doom's.** Where Doom has the same thing, the default is Doom's number, and the table says so. Doom counts
  time in *tics*, 35 a second, so 1 tic is 0.0286 seconds.
- **Not in Doom.** Doom has no screen shake, recoil, screen blood, bullet holes, blood stains, splashes,
  muzzle light, shell casings, kicks or grenades. These are the kit's own extras. The tables mark them
  *not in Doom*. Set their strength to 0 to play without them.

## Walking view bob

**Where:** `Prefabs/Player/Player.prefab`, the **Player Controller** component. This is an engine component, not
a script. Its full description is on the [Player Controller](../PlayerController.md#view-bob) page.

| Field | Default | What it does |
|---|---|---|
| **View Bob** | on | The camera rises and falls while you walk |
| **View Bob Amount** | 8 | Units up and down at full speed. Doom's. |
| **View Bob Speed** | 1.75 | Bobs a second. Doom's. |

The weapon's own sway is a different thing, on the weapon ([below](#weapon-sway-raise-and-kick)).

## Screen shake and recoil

**Where:** `Prefabs/Player/Player.prefab`, the **ViewFeel** script. *Not in Doom.*

Other scripts ask for a shake or a kick. ViewFeel decides how it looks.

| Field | Default | What it does |
|---|---|---|
| **Shake Degrees** | 1.4 | How far a shake of strength 1 moves the view, in degrees |
| **Shake Fade** | 2.6 | How much strength a shake loses each second. Higher stops sooner. |
| **Max Shake** | 2 | Shakes that come at once never add up past this strength |
| **Shake Up Down** | 0.7 | How much of the shake is up and down. 1 is as much as side to side, 0 is only side to side. |
| **Kick Recovery** | 7 | How fast a recoil kick settles back down. Higher is faster. |
| **Max Kick** | 8 | Kicks that come quickly never lift the view more than this many degrees |

What asks for a shake or a kick, and how hard:

| What | Field | Where |
|---|---|---|
| Each shot of a weapon | **Recoil** (degrees) and **Shake** (strength) | The **Weapon** script on each prefab in `Prefabs/Weapons/In Hand` |
| An explosion | **Shake Strength** (1) up close, felt out to **Shake Reach** (4) times its radius | The **Explosion** script on each prefab in `Prefabs/Effects` that ends in *Explosion* |
| Your kick landing | **Kick Recoil** (0.7) and **Kick Shake** (0.5) | The **QuickActions** script on the Player prefab |

To turn shaking off everywhere, set **Shake Degrees** to 0. To turn recoil off everywhere, set **Max Kick** to 0.

## Landing and jumping

**Where:** `Prefabs/Player/Player.prefab`, the **ViewFeel** script.

| Field | Default | What it does |
|---|---|---|
| **Hard Landing Speed** | 280 | Landing while falling at least this fast (units a second) plays the grunt. Doom's: 8 units a tic. |
| **Land Sound** | `oof.wav` | The grunt |
| **Jump Sound** | `jump.wav` | Played when you jump. *Doom has no jumping.* |
| **Jump Sound Speed** | 4 | Leaving the ground faster than this, upward, counts as a jump. Lower makes small hops play it too. |

The view's dip when you land hard, and its smooth climb up steps, are the Player prefab's **Camera** component
(**Smoothing Speed**, 1 is Doom's). See [Smooth stepping](../Camera.md#smooth-stepping).

## Weapon sway, raise and kick

**Where:** each prefab in `Prefabs/Weapons/In Hand`, the **Weapon** script. Each weapon has its own numbers, so
change every weapon you want to feel different. The other Weapon fields (damage, ammo, sounds) are on
[Change the weapons](14-Change-Weapons-And-Pickups.md).

| Field | Default | What it does |
|---|---|---|
| **Bob Amount** | 0.08 | How far the weapon swings and dips while you walk, as a share of the picture's height. Doom's: 16 of its 200 pixels. |
| **Bob Speed** | 3.44 | How fast it swings, in radians a second. Doom's: one swing every 64 tics. |
| **Full Bob At Speed** | 280 | Moving this fast (units a second) sways the full amount. Slower sways less. Doom's: 8 units a tic. |
| **Raise Time** | 0.457 | Seconds to come up or go down. Doom's: 16 tics. |
| **Lower Distance** | 0.48 | How far it sinks while swapping, as a share of its height. Doom's: 96 of 200 pixels. |
| **Sprite Kick** | 0 to 0.1 | How far the picture jumps down with each shot, as a share of its height. *Not in Doom.* |
| **Sprite Kick Recovery** | 7 | How fast the picture comes back up after a Sprite Kick. *Not in Doom.* |
| **Flash Light** | 0 to 120 | How much brighter the room gets with each shot. *Not in Doom* (Doom brightens only your own view). |
| **Casing Prefab** | Shell Casing on the guns | What flies out with each shot. Clear it for none. *Not in Doom.* |
| **Casing Offset** | 10, -10, 20 | Where casings come out: units to the right, up and forward of your eye |
| **Vertical Spread** | 0 | Share of **Spread** that also scatters shots up and down. Doom's bullets only scatter sideways (0), except the Super Shotgun's (0.63). |
| **Projectile Start Ahead** | 24 | How far in front of your eye a rocket or plasma shot starts, in units |

How long the muzzle light takes to fade is on the **Fx** script ([below](#gore-marks-and-splashes)).

## Screen blood

**Where:** `UI Layouts/HUD.uilayout`, the **Screen Blood Control** entity, the **ScreenBlood** script.
*Not in Doom* (Doom tints the whole screen red instead).

| Field | Default | What it does |
|---|---|---|
| **Picture Name** | `Screen Blood` | The HUD images it uses are this name plus 1, 2, 3 and 4 |
| **Picture Count** | 4 | How many of those images there are |
| **Fade Per Second** | 0.3 | How fast the blood clears, as a share of solid each second |
| **Full At Damage** | 40 | One hit this big shows as much as **Most Shown** |
| **Least Shown** | 0.2 | Even a scratch shows this much |
| **Most Shown** | 0.5 | However bad it gets, it is never more solid than this, so you can still see |

Being hurt adds blood as big as the hit. Bursting a monster close by adds some too, from the **Fx** script:

| Field | Default | What it does |
|---|---|---|
| **Gib Screen Blood Reach** | 160 | A monster bursting closer than this puts blood on your screen |
| **Gib Screen Blood Damage** | 50 | As much as a hit this big would |

With **Gore** set to Off in the Options menu, there is no screen blood.

## Gore, marks and splashes

**Where:** `Prefabs/Player/Player.prefab`, the **Fx** script. *Not in Doom.* The particles themselves are prefabs in
`Prefabs/Effects`, so open those to change how many drops fly or how fast.

| Field | Default | What it does |
|---|---|---|
| **Gore Variable** | `GoreLevel` | The variable the Options menu sets: 0 Off, 1 Normal, 2 Extra |
| **Extra Gore Scale** | 2 | How much more blood Extra throws than Normal |
| **Hole Picture** | `Bullet Hole.png` | The mark a bullet leaves on a wall, floor or ceiling |
| **Hole Size** | 6 | How big that mark is, in units |
| **Gib Stain Size** | 1.6 | The stain a burst monster leaves, times its width |
| **Pool Stain Size** | 0.9 | The pool of blood under a body, times its width |
| **Scorch Size** | 0.7 | An explosion's burn marks, times its radius |
| **Big Splash Size** | 48 | The ripple when something lands in a liquid, in units |
| **Small Splash Size** | 24 | The ripple when something wades through it |
| **Small Splash Share** | 0.35 | A wading splash's particles, as a share of a landing's |
| **Small Splash Volume** | 0.45 | A wading splash's sound volume, as a share of a landing's |
| **Flash Seconds** | 0.14 | How long a weapon's room light takes to fade |
| **Flash Blue Share** | 0.8 | A flash adds this much blue for each bit of red and green, so the light is warm. 1 is white. |
| **Gib Sound**, **Water Sound**, **Nukage Sound**, **Lava Sound** | | The sounds of bursting and splashing |

When a monster bursts into pieces is on the **DamageRules** script, also on the Player prefab:

| Field | Default | What it does |
|---|---|---|
| **Gib Overkill** | 1 | A killing blow bursts a monster if it takes it below minus this many times its starting health. Doom's: 1. Lower bursts more easily. |

How often things in liquids splash is on the **LiquidSplashes** script on the Player prefab: **Watch Radius**
(1680), **Checks Per Second** (10), **Wade Speed** (100), **Wade Gap** (0.35 seconds) and **Surface Reach** (6).

## The status bar face

**Where:** `UI Layouts/HUD.uilayout`, the **Face** entity, the **Face** script. All defaults are Doom's.

| Field | Default | What it does |
|---|---|---|
| **Look Seconds** | 0.5 | How long the face looks one way before it looks again |
| **Flinch Seconds** | 1 | How long it looks to one side after a small hit |
| **Ouch Seconds** | 1 | How long it shows the "ouch" face after a big hit |
| **Ouch Damage** | 20 | Losing more than this in one hit is a big hit |
| **Grin Seconds** | 2 | How long it grins after you pick up a new weapon |
| **Snarl After** | 2 | Seconds of holding the trigger before it snarls |

## Dropped items

**Where:** each enemy prefab in `Prefabs/Enemies`, the **DoomMonster** script. A Zombie's clip, for example, hops
up and falls back down, as it does in source ports such as ZDoom. The original Doom just puts it on the floor.

| Field | Default | What it does |
|---|---|---|
| **Drop Prefab** | | What it drops when it dies. Empty for nothing. |
| **Drop Height** | 16 | How far above its feet the drop appears. ZDoom's is 32. |
| **Drop Toss Up** | 5 | Units a tic the drop starts upward, at least. ZDoom's. |
| **Drop Toss Up Random** | 4 | Plus up to this much more, at random. ZDoom's. Set both to 0 to drop it without a hop. |
| **Drop Toss Sideways** | 1 | Up to this many units a tic sideways, either way. ZDoom's. 0 throws it straight up. |

The drop then flies with Doom's physics, from the **DroppedItem** script (`Scripts/World/DroppedItem.lua`). The
enemy adds that script to the drop for you, so change these numbers in the script file itself:
**Gravity** (1 unit a tic, each tic), **Friction** (0.90625), **Stop Speed** (1/16) and **Max Step** (24). All Doom's.

## Corpses

**Where:** each enemy prefab in `Prefabs/Enemies`, the **Corpse** script.

| Field | Default | What it does |
|---|---|---|
| **Fall Acceleration** | 1225 | How fast a body falls to the floor, in units a second, each second. Doom's gravity: 1 unit a tic, each tic. |

## Grenades and explosions

*Not in Doom*, except the explosions' damage. The grenade's flight is on the **Grenade** script of
`Prefabs/Projectiles/Grenade.prefab`: **Fuse** (2.5 seconds), **Gravity** (1040), **Bounciness** (0.45),
**Roll Friction** (0.7) and **Stop Speed** (64). Throwing it is on the **QuickActions** script of the Player:
**Throw Speed** (680) and **Throw Lift** (160).

To play without grenades or kicks, untick **Can Throw Grenades** or **Can Kick** on the same QuickActions script.

Each explosion is on the **Explosion** script of its prefab in `Prefabs/Effects`: **Radius** (128), **Damage**
(128, Doom's), **Knockback** (340), **Lift** (0.45), and the shake fields [above](#screen-shake-and-recoil).
**Wait For Frame Event** makes it go off when its flipbook reaches a frame whose **Event Function** is `Explode`,
instead of the moment it appears. The Barrel Explosion has it on: as in Doom, the barrel swells for 15 tics
(frames A, B and C, 5 tics each, with the boom on B) and the blast lands with the big fireball (frame D).

## Menus and the score screen

The blinking skull in the menus is the **MenuCursor** script, on each *Cursor* entity in
`UI Layouts/Main Menu.uilayout` and `UI Layouts/Death Screen.uilayout`:

| Field | Default | What it does |
|---|---|---|
| **Blink Seconds** | 0.229 | How long each of the skull's two pictures shows. Doom's: 8 tics. |
| **Gap** | 0.008 | Space between the skull and the button, as a share of the screen |

The score counting up between levels is the **IntermissionTally** script, on the **Tally** entity in
`UI Layouts/Intermission.uilayout`. All defaults are Doom's.

| Field | Default | What it does |
|---|---|---|
| **Percent Per Second** | 70 | How fast kills, items and secrets count up (2 a tic) |
| **Seconds Per Second** | 105 | How fast the time counts up (3 seconds a tic) |
| **Tick Seconds** | 0.114 | Seconds between the rattling shots while it counts (4 tics) |
| **Pause Between Lines** | 1 | Seconds between one line finishing and the next starting |

## Other kit numbers

These pages list the rest:

- Movement, jumping, the Use key, health and armor: [Inside the player](12-Inside-The-Player.md).
- Enemy speed, health, pain and attacks: [Change the enemies](13-Change-Enemies.md).
- Weapon damage, ammo and pickups: [Change the weapons and pickups](14-Change-Weapons-And-Pickups.md).

To turn the kit's extras off one by one (grenades, the kick, shake, screen blood and more), see
[Common changes](19-Common-Changes.md).

Next: back to the [guide's contents](README.md)
