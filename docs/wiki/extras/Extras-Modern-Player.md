# The Modern Player

The **Modern Player** extends the kit's standard Player with movement and weapon features found in newer shooters.

![The weapon bar](../images/extras-weapon-bar.jpg)

## Add it to your level

1. Press **E** for Entity Mode, right-click the existing **Player** on the map and press **Delete**. A level must only have one player.
2. Drag `Modern Player` from `Extras/Prefabs/Player` to where the level should start.
3. Change its **Rotation** if the player should face another way.
4. Press **P** and test the new controls, listed below.

Repeat this in every level so that the player has the same abilities throughout the game.

## Added features

| Key | Feature | How to disable it |
|---|---|---|
| **Space** while airborne | Double jump | Set **Air Jumps** to 0 on the **Player Controller** |
| **C** | Crouch | Disable **Can Crouch** on the **Player Controller** |
| **Q** | Dash in the direction of movement | Disable **Can Dash** on the **Dash** script |
| **T** | Flashlight | Disable **Has Flashlight** on the **Flashlight** script |
| Mouse wheel | Switch weapons and show the weapon bar | Disable **Mouse Wheel** and **Weapon Bar** on the **ModernWeaponHolder** script |
| **R** | Reload the Service Pistol | Remove the Service Pistol from **Weapons** |

![The flashlight](../images/extras-flashlight.jpg)

## Customize it

To change the player in every level, double-click `Extras/Prefabs/Player/Modern Player` in the Asset Browser, change the settings and press
**Ctrl + S**. Its scripts and components are listed in the inspector.

| Setting | Where to find it |
|---|---|
| Dash distance | **Speed** on the **Dash** script |
| Time between dashes | **Cooldown** on the **Dash** script, in seconds |
| Dashing while airborne | **In The Air** on the **Dash** script |
| Key bindings | **Dash Key**, **Toggle Key**, and **Reload Key** on the **ModernWeaponHolder** script |
| Flashlight color, range and width | The **Light** component on the `Extras/Prefabs/Player/Flashlight` prefab |
| How long the weapon bar stays visible | **Bar Seconds** on the **ModernWeaponHolder** script |

## Design levels for it

The Modern Player can jump further than the standard Player, so check that gaps and ledges still work as intended:

| Move | Approximate distance while running |
|---|---|
| Single jump | 260 units |
| Double jump | 450 units |

Dashing in the air increases the distance further. Make platforms at least 250 units long, because a running player keeps sliding briefly
after landing.

The player is 56 units tall when standing and 28 when crouching. For example, a vent that is 40 units high can only be entered by
crouching.

## Add reloading to a weapon

Any weapon can reload, with any player. This gives the Minigun a 60-round magazine:

1. Double-click `Prefabs/Weapons/In Hand/Minigun` to open it.
2. On its **Weapon** script, set **Magazine Size** to 60.
3. Press **Ctrl + S**.

The large ammo counter on the HUD now shows the rounds in the magazine, and the small yellow number above it shows the remaining
bullets. The weapon reloads when the player presses **R** or when the magazine is empty. **Reload Time** sets how long this takes.

Charging, alternate fire and aiming work the same way: see
[Weapons and Pickups](../guide/14-Change-Weapons-And-Pickups.md#reloading-charging-alternate-fire-and-aiming).

Weapons made with the older **Magazine** script and a variable of their own still work with the Modern Player.

## Limitations

- The Modern Player is **first person** only. The kit's **Third Person Player** doesn't include these features.
- It's a **separate copy** of the Player prefab, so changes to the Player prefab must be made here as well.

---

Next: [Recipes](Extras-Recipes.md)
