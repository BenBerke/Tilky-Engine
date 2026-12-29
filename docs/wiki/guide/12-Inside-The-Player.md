# 12. The Player

Double-click **Prefabs/Player/Player** to follow along.

## Movement

These are on the **Player Controller** component. The defaults are Doom's, except jumping, which Doom doesn't have.

| Field | Default | What it does |
|---|---:|---|
| **Speed**, **Running Speed** | 291.67, 583.33 | Forward and backward speed |
| **Strafe Speed**, **Running Strafe Speed** | 280, 466.67 | Sideways speed |
| **Always Run** | on | The Run key then makes you walk. Untick it to walk unless the key is held. |
| **Can Only Run Forwards** | off | Running works only while moving forward |
| **Friction** | 3.445 | Higher stops you sooner. Lower is more slippery. |
| **Air Control** | 0.25 | How well you can steer in the air |
| **Can Jump** | on | Untick it to play without jumping |
| **Jump Strength** | 280 | How high you jump |
| **Eye Height** | 41 | How high the view is |
| **Use Key**, **Use Reach** | E, 64 | The Use key, and how far it reaches. The **QuickActions** script has the same two fields. Change both. |

The tallest step the player can climb is **Step Height** on the **Collider**. View bob and everything else about how it feels is on
[page 18](18-Tune-The-Feel.md).

## Play in 3rd person

**Prefabs/Player/Third Person Player** is the same player seen from behind. It runs the same scripts, so weapons, pickups, keys and
cheats all work. Copy **Third Person Blank Base Level** to start with it. That level also uses the **Third Person HUD** layout.

| On the prefab | What it does |
|---|---|
| **Player Controller > View** and the camera fields under it | How far back, how high and how far to the right the camera is |
| **Flipbook** | The list of animations. The Player Controller plays **Idle**, **Walk**, **Run**, **Jump** and **Fall**. |
| **ThirdPersonBody** script | Plays **Attack**, **Melee**, **Pain**, **Death** and **Dead** |

Shots leave from the player's body and go to what the crosshair is on. The player's picture always holds the same gun, so the HUD shows
the weapon you have up beside the grenades. To give a new weapon a picture there, set **Icon Picture** on its prefab in
`Prefabs/Weapons/In Hand`.

A change to the **Player** prefab doesn't reach the **Third Person Player**. Make it on both if your game uses both. The example
levels use the 1st person one.

## Events and dispatches

The player has 79 dispatches. Most only set one variable, and they come in named groups. The player's events run some of
the groups, and pickups run the others.

| Dispatch name | What it does | What runs it |
|---|---|---|
| **New Level** | Clears the score, keys and powerups | Every level start |
| **Pistol Start** | Sets what a new life begins with | A level start with `Health` or `PistolStart` set as on [page 11](11-How-The-Kit-Works.md#how-a-level-starts-and-ends) |
| **Tick** | Adds 1 to `Time` | Every second |
| **Cap Bullets** and so on | Lowers ammo to its limit | Having more than the limit |
| **Die** | Stops the player and lowers the view to the floor | `Health` reaching 0 |
| **Cap Health 100**, **Cap Health 200**, **Cap Armor 200**, **Green Armor Type** | Keep health and armor in range | Health and armor pickups |
| **Get Red Key** and so on | Gives a key | Keys |
| **Get Radiation Suit** and so on | Starts a powerup, and ends it after a while | Powerups |
| **Take Damage** | Applies `IncomingDamage` | Whatever hurts the player |

They're on the player because the player is in every level, so anything can call them.

## Change what the player starts with

Find the **Pistol Start** dispatch for the variable and change its value.

| Variable | Starts at |
|---|---:|
| `Health` | 100 |
| `Bullets` | 50 |
| `Grenades` | 2 |
| `Armor`, `Shells`, `Rockets`, `Cells` | 0 |
| `MaxBullets` | 200 |
| `MaxShells`, `MaxRockets` | 50 |
| `MaxCells` | 300 |
| `MaxGrenades` | 20 |
| `HasFist`, `HasPistol` | 1 |
| Every other weapon, and `HasBackpack` | 0 |

To start with a loaded shotgun, set `HasShotgun` to 1 and `Shells` to 20.

To see it, start from the **Main Menu** level with **New Game**. Pressing **P** in a level uses the values in **Global Event Variables**
instead, so change those too if you want them while testing.

## Change how much ammo the player can carry

The limit is in four places, because the Backpack doubles it. For 300 bullets:

| Where | Set |
|---|---|
| Player, **Pistol Start** | `MaxBullets` to 300 |
| Player, **Cap Bullets** | `Bullets` to 300 |
| Player, **Cap Bullets Backpack** | `Bullets` to 600 |
| `Prefabs/Pickups/Ammo/Backpack` | `MaxBullets` to 600 |

## Keys

Each key has two dispatches on the player. One adds a tag such as `RedKey`, which doors look for. The other sets a variable such as
`HasRedKey`, which the HUD looks for.

**To add a green key:**

1. In **Project Settings > Tags**, add `GreenKey`. In **Project Settings > Global Event Variables**, add `HasGreenKey` with the value 0.
2. Double-click `Prefabs/Player/Player` and open **Dispatches**. Add two dispatches and change the **Name** of both to `Get Green Key`:
   - **Add / Remove Tag**, which adds the tag `GreenKey`. Doors check this tag.
   - **Set Variable**, which sets `HasGreenKey` to 1. The HUD checks this variable.
3. Add another **Set Variable** dispatch named `New Level` that sets `HasGreenKey` to 0. It takes the key away when the next level starts. Press
   **Ctrl + S**.
4. In the Asset Browser, right-click `Prefabs/Pickups/Keys/Red Key`, choose **Duplicate** and name it `Green Key`. Open it and change its
   **Sprite**. In its events and dispatches, change `Get Red Key` to `Get Green Key`, and change the text of its message.
5. Place the key in your level. On the door that needs it, open the **Door** dispatch, tick **Locked** and set **Required Tag** to `GreenKey`.
   [Page 6](06-Doors.md#lock-it-with-a-key) shows how to lock a door.
6. Add an icon to the HUD, as on [page 15](15-Change-The-UI.md#add-a-key-icon).

**To keep keys between levels,** delete the three key dispatches from **New Level**. Then add three **On Start** events
to the player, one for each key. In the first, set **Condition** to `HasRedKey` equals 1, set **Tag** to **(no tag)**, click **+ Add Direct
Call** and choose `Get Red Key`. Do the same for the other two keys. The player is a new entity in every level, so it needs
its tag again.

## Powerups

| Powerup | Variable | Lasts |
|---|---|---:|
| **Invulnerability** | `Invulnerable` | 30 s |
| **Radiation Suit** | `RadSuit` | 60 s |
| **Partial Invisibility** | `Invisible` | 60 s |
| **Vision Goggles** | `LightAmp` | 120 s |
| **Computer Map** | none | Until the level ends |
| **Berserk** | `Berserk` | Until the level ends |

To change how long one lasts, find its **Get** dispatch, such as **Get Radiation Suit**, and change the wait on its next
dispatch.

The **Powerups** script draws their effects. Invulnerability turns the view grey, Partial Invisibility makes your weapon shimmer, and Vision Goggles
light up every room. In this kit, Partial Invisibility only changes how your weapon looks: monsters still see you and aim normally.

## Armor

On the **PlayerHealth** script, **Green Armor Absorbs** (0.333) and **Blue Armor Absorbs** (0.5) are how much of each hit the armor
takes.

## Kicks and grenades

Doom has neither, so you may want to change them or turn them off. They're on the **QuickActions** script, and they work with any
weapon in hand.

| Field | Default | What it does |
|---|---:|---|
| **Can Kick**, **Can Throw Grenades** | on | Untick to turn one off |
| **Kick Key**, **Grenade Key** | F, G | The keys |
| **Kick Damage Min**, **Kick Damage Max** | 6, 14 | A kick's damage |
| **Berserk Multiplier** | 5 | How much harder you kick with Berserk |
| **Kick Force** | 680 | How hard a kick pushes |
| **Throw Speed**, **Throw Lift** | 680, 160 | How fast a grenade flies, and how high |

A kick pushes an Explosive Barrel without setting it off, so you can send one into a crowd.

A grenade bounces and goes off after 2.5 seconds. **Fuse** and **Bounciness** are on `Prefabs/Projectiles/Grenade`, and its damage is on
`Prefabs/Effects/Grenade Explosion`.

Turning grenades off also hides their counter on the HUD. Remember to delete any grenade pickups from your levels.

## Cheats

Type these while playing. They always work in the editor. In an exported game, they work only if you tick **Cheats In Exported Game**
on the **Cheats** script.

| Type | What it does |
|---|---|
| `iddqd` | God mode |
| `idkfa` | All weapons, full ammo, blue armor and all keys |
| `idfa` | The same, without the keys |
| `idclip` | Fly through walls. **Space** goes up and **C** goes down. `idspispopd` and `idnoclip` also work. |
| `idbehold` | Then a letter: `v` invulnerability, `s` Berserk, `r` Radiation Suit, `i` invisibility, `l` Vision Goggles, `a` map |
| `idchoppers` | A Chainsaw |
| `idclev02` | Goes to map 2. The **Map 1** to **Map 9** fields say which level each number is. |
| `idmus02` | Plays track 2 of the level's music |
| `idmypos` | Shows your position |

---

Next: [Enemies](13-Change-Enemies.md)
