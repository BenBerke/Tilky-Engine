# 18. Tune the Feel

This page lists the settings for how the game looks and feels: shake, blood, weapon sway and more. All of them are fields in the
inspector. Hover any field to see what it does.

Where Doom has the same thing, the kit starts with Doom's number. The rest are extras, marked *extra* below, and you can turn each of them off.

## Turn things off

| To remove | Do this | Where |
|---|---|---|
| Screen shake | **Shake Degrees** to 0 | Player, **ViewFeel** |
| The walking bob | Untick **View Bob** | Player, **Player Controller** |
| The weapon's sway | **Bob Amount** to 0 | Each weapon, **Weapon** |
| Light from shots | **Flash Light** to 0 | Each weapon, **Weapon** |
| Shell casings | Clear **Casing Prefab** | Each weapon, **Weapon** |
| Blood on the screen | **Most Shown** to 0 | HUD, **Screen Blood Control** |
| Bullet holes | **Hole Size** to 0 | Player, **Fx** |
| Blood stains | **Gib Stain Size** and **Pool Stain Size** to 0 | Player, **Fx** |
| Burn marks | **Scorch Size** to 0 | Player, **Fx** |
| The hop of dropped items | **Drop Toss Up**, **Drop Toss Up Random** and **Drop Toss Sideways** to 0 | Each enemy, **DoomMonster** |
| Kicks and grenades | Untick **Can Kick** or **Can Throw Grenades** | Player, **QuickActions** |
| The crosshair | Untick **Enabled** | HUD, **Crosshair** |
| All gore | `GoreLevel` to 0 | **Project Settings > Global Event Variables** |

The player is `Prefabs/Player/Player`, weapons are in `Prefabs/Weapons/In Hand`, enemies are in `Prefabs/Enemies`, and the HUD is
`UI Layouts/HUD`.

With `GoreLevel` at 0, there's no blood and nothing bursts, but bullet holes and burn marks stay. Players can still change it in the Options menu,
and anyone who already has keeps their own choice.

## Walking

**Where:** the player's **Player Controller** and **ViewFeel**.

| Field | Default | What it does |
|---|---:|---|
| **View Bob Amount** | 8 | How far the view moves up and down as you walk |
| **View Bob Speed** | 1.75 | Bobs per second |
| **Hard Landing Speed** | 280 | Landing at least this fast makes the player grunt |

The **Player Controller** has more effects, all off to begin with because Doom doesn't have them:
**Strafe Tilt**, **Turn Tilt**, **Side Bob**, **Fall Tilt**, **Fall Sway**, **Landing Kick** and
**Run FOV**. Tick one and it already has a sensible amount. See
[View effects](../PlayerController.md#view-effects). It also has **Can Crouch**, **Air Jumps** and
**Variable Jump Height**.

How smoothly the view goes up stairs is **Smoothing Speed** on the player's **Camera**. See [Camera](../Camera.md#smooth-stepping).

## Shake and recoil

*Extra.* **Where:** the player's **ViewFeel**. It decides how every shake and recoil in the game looks.

| Field | Default | What it does |
|---|---:|---|
| **Shake Degrees** | 1.4 | How far a shake of strength 1 moves the view |
| **Shake Fade** | 2.6 | How quickly shakes stop. Higher is quicker. |
| **Max Shake** | 2 | The most that several shakes can add up to |
| **Shake Up Down** | 0.7 | How much of it is up and down. 0 is only side to side. |
| **Max Kick** | 8 | The most degrees recoil can lift the view |
| **Kick Recovery** | 7 | How quickly the view settles after recoil |

By default, only big blasts and your kick shake the view:

- **Explosions:** **Shake Strength** (1) and **Shake Reach** (4 times the radius), on the **Explosion** script of each explosion in `Prefabs/Effects`
- **The SKAG's blast:** **Shake Strength** (0.8), on the **SkagSpray** script of `Prefabs/Effects/SKAG Explosion`
- **Your kick:** **Kick Shake** (0.5) and **Kick Recoil** (0.7), on the player's **QuickActions**

Weapons can too, but they start at 0. See the next section.

## Weapons

**Where:** the **Weapon** script on each prefab in `Prefabs/Weapons/In Hand`. Each weapon has its own values.

| Field | Default | What it does |
|---|---:|---|
| **Bob Amount** | 0.08 | How far the weapon swings as you walk, as a share of its height |
| **Bob Speed** | 3.44 | How fast it swings |
| **Raise Time** | 0.457 | Seconds to raise or lower it |
| **Lower Distance** | 0.48 | How far it drops while swapping, as a share of its height |
| **Recoil** | 0 | *Extra.* Degrees the view jumps with each shot. Try 1. |
| **Shake** | 0 | *Extra.* How hard each shot shakes the view. Try 0.3. |
| **Sprite Kick** | 0 | *Extra.* How far the picture jumps with each shot, as a share of its height. Try 0.05. |
| **Flash Light** | 30 to 120 | *Extra.* How much each shot lights up the room |
| **Casing Prefab** | on some guns | *Extra.* The shell that flies out |

## Screen blood

*Extra.* **Where:** the HUD layout, **Screen Blood Control**, the **ScreenBlood** script.

| Field | Default | What it does |
|---|---:|---|
| **Least Shown** | 0.2 | How strong it is after a scratch |
| **Most Shown** | 0.5 | How strong it can get |
| **Full At Damage** | 40 | A single hit of this much shows it at its strongest |
| **Fade Per Second** | 0.3 | How quickly it clears |

## Blood and marks

*Extra.* **Where:** the player's **Fx** script. The sizes with a multiplier are compared to the monster's width or the explosion's radius.

| Field | Default | What it does |
|---|---:|---|
| **Extra Gore Scale** | 2 | How much more blood the Extra setting has |
| **Hole Size** | 6 | Bullet holes, in units |
| **Gib Stain Size** | 1.6 × | The stain when a monster bursts |
| **Pool Stain Size** | 0.9 × | The pool under a body |
| **Scorch Size** | 0.7 × | An explosion's burn mark |
| **Big Splash Size**, **Small Splash Size** | 48, 24 | Ripples from landing in a liquid and wading through it |
| **Flash Seconds** | 0.14 | How long a shot's light takes to fade |

The particles are prefabs in `Prefabs/Effects`, such as `Blood` and `Puff`. Open one to change how many there are and how they fly.

A monster bursts when a hit takes its health far enough below zero. **Gib Overkill** (1) on the player's **DamageRules** script says how
far, compared to its starting health. Lower it for more bursting.

**Max Stains** in **World Settings > Rendering** limits how many marks a level can have. The oldest disappear first.

## Dropped items

**Where:** **DoomMonster**, on each enemy.

| Field | Default | What it does |
|---|---:|---|
| **Drop Height** | 16 | How high above the enemy's feet the item appears |
| **Drop Toss Up**, **Drop Toss Up Random** | 5, 4 | How hard it hops, plus a random extra |
| **Drop Toss Sideways** | 1 | How far it can go to the side |

## Grenades and explosions

**Where:** `Prefabs/Projectiles/Grenade`, the **Grenade** script, and the explosions in `Prefabs/Effects`.

| Field | Default | What it does |
|---|---:|---|
| **Fuse** | 2.5 | Seconds until the grenade goes off |
| **Bounciness** | 0.45 | How much speed it keeps when it bounces |
| **Roll Friction** | 0.7 | How quickly it stops rolling |
| **Radius**, **Damage** | 128, 128 | An explosion's size and damage. The grenade's are 176 and 120. |
| **Knockback**, **Lift** | 340, 0.45 | How hard an explosion throws things, and how much of that is upward |

## The face

**Where:** the HUD layout, **Face**, the **Face** script.

| Field | Default | What it does |
|---|---:|---|
| **Look Seconds** | 0.5 | How often it looks around |
| **Ouch Damage** | 20 | Losing more than this at once shows the "ouch" face |
| **Flinch Seconds**, **Ouch Seconds** | 1, 1 | How long it reacts to a small hit and a big one |
| **Grin Seconds** | 2 | How long it grins at a new weapon |
| **Snarl After** | 2 | Seconds of firing before it snarls |

## Menus and the score screen

| Field | Default | What it does | Where |
|---|---:|---|---|
| **Blink Seconds** | 0.229 | How fast the menu's skull blinks | **MenuCursor**, on the menus' cursors |
| **Percent Per Second** | 70 | How fast kills, items and secrets count up | **IntermissionTally**, on **Tally** in the Intermission |
| **Seconds Per Second** | 105 | How fast the time counts up | The same |
| **Pause Between Lines** | 1 | Seconds between one line and the next | The same |

---

Back to the [guide's contents](README.md).
