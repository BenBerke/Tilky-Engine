# The Modern Player

The **Modern Player** can do everything the kit's Player can, plus what newer shooters have.

![The weapon bar](../images/extras-weapon-bar.jpg)

## Use it

1. Select the **Player** in your level and delete it.
2. Drag in `Extras/Prefabs/Player/Modern Player`.

Do this in every level of your game, or the player can't dash in some of them.

## What it adds

| Key | What it does | How to turn it off |
|---|---|---|
| **Space** in the air | Jumps a second time | **Player Controller**, set **Air Jumps** to 0 |
| **C** | Crouches | **Player Controller**, untick **Can Crouch** |
| **Q** | Dashes the way you're walking | **Dash** script, untick **Can Dash** |
| **T** | Flashlight | **Flashlight** script, untick **Has Flashlight** |
| Mouse wheel | Next or previous weapon, with a bar | **ModernWeaponHolder** script, **Mouse Wheel** and **Weapon Bar** |
| **R** | Reloads the Service Pistol | Take the Service Pistol out of **Weapons** |

![The flashlight](../images/extras-flashlight.jpg)

## Change it

| To change | Go to |
|---|---|
| How far the dash goes | **Speed** on the **Dash** script |
| How often it can dash | **Cooldown**, in seconds |
| Dashing in the air | **In The Air** |
| The keys | **Dash Key**, **Toggle Key**, and **Reload Key** on the weapon's **Magazine** script |
| The flashlight's color, range and width | The **Light** on the prefab `Extras/Prefabs/Player/Flashlight` |
| How long the weapon bar stays | **Bar Seconds** on **ModernWeaponHolder** |

## Build levels for it

The Modern Player gets further than the classic one, so check your gaps and ledges:

| Move | Gets about this far, running |
|---|---|
| One jump | 260 units |
| Double jump | 450 units |

A dash in the air adds more. Make platforms at least 250 units long, because a running player slides on after landing.

A crouched player is 28 units high instead of 56. A vent with a ceiling 40 above its floor is one they have to crouch through.

## Make a weapon reload

This gives the Minigun a magazine of 60.

1. In **Project Settings > Global Event Variables**, add `MinigunMagazine` and set it to 60.
2. Duplicate `Prefabs/Weapons/In Hand/Minigun` and name it `Reloading Minigun`.
3. On its **Weapon** script, set **Ammo Variable** to `MinigunMagazine`.
4. Add the script `Extras/Scripts/Player/Magazine`. Set **Size** to 60 and **Reserve Variable** to `Bullets`.
5. On the Modern Player's **ModernWeaponHolder**, replace the Minigun in **Weapons** with yours.

The big number on the HUD now shows the magazine, and the small table shows the bullets left. The weapon reloads with **R**, and by itself when it's
empty. **Reload Time** is how long that takes.

Only the Modern Player can reload. A weapon with a magazine doesn't work on the classic Player.

## Good to know

- It's **first person** only. For third person, use the kit's **Third Person Player**, which doesn't have these moves.
- It's a **copy** of the Player. When you change the Player prefab, change this one too.

---

Next: [Recipes](Extras-Recipes.md)
