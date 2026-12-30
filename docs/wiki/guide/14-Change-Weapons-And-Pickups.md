# 14. Weapons and Pickups

## How a weapon works

Each weapon is two prefabs, connected by a variable.

```
   Prefabs/Weapons/Pickups/Shotgun         Prefabs/Weapons/In Hand/Shotgun
   (lies on the floor)                     (the one you fire)

   Sets HasShotgun to 1   ------------>    Owned Variable: HasShotgun
   Adds 8 to Shells                        "It's 1, so the player can use me."
```

The **WeaponHolder** script on the player has the list of in-hand weapons, and switches between them.

## Every weapon's numbers

| Weapon | Key | Ammo | Per shot | Damage | Spread | Seconds between shots |
|---|---:|---|---:|---|---:|---:|
| Fist | 1 | | | 2 to 20 | 0 | 0.63 |
| Chainsaw | 1 | | | 2 to 20 | 5 | 0.23 |
| Pistol | 2 | Bullets | 1 | 5 to 15 | 2.8 | 0.43 |
| Shotgun | 3 | Shells | 1 | 7 pellets, 5 to 15 each | 5.6 | 1.06 |
| Super Shotgun | 3 | Shells | 2 | 20 pellets, 5 to 15 each | 11.2 | 1.63 |
| Minigun | 4 | Bullets | 1 | 5 to 15 | 5.6 | 0.11 |
| Rocket Launcher | 5 | Rockets | 1 | A Rocket | | 0.57 |
| Plasma Rifle | 6 | Cells | 1 | A Plasma | | 0.11 |
| SKAG 1337 | 7 | Cells | 40 | A SKAG Ball | | 1.71 |

What the last three fire is on [page 13](13-Change-Enemies.md#projectiles).

## Change a weapon

Open a prefab in `Prefabs/Weapons/In Hand` and look at its **Weapon** script.

| Field | What it does |
|---|---|
| **Attack Type** | `Bullets`, `Melee` or `Projectile` |
| **Custom Attack** | An attack you wrote, instead of **Attack Type**. See [below](#recipe-a-weapon-with-a-custom-attack). |
| **Slot** | Which number key selects it. Press the key again for the next weapon in the slot. |
| **Owned Variable** | The variable that says the player has it |
| **Ammo Variable**, **Ammo Per Shot** | What it uses, and how much |
| **Use As Fallback** | The game may switch to it when you run out of ammo. Off for the Rocket Launcher and the SKAG. |
| **Fire Time** | Seconds between shots. Lower is faster. |
| **Shot Delay** | Seconds from pressing the button to the shot, to match the animation |
| **Pellets** | Bullets per shot |
| **Spread** | How far shots scatter sideways, in degrees |
| **Vertical Spread** | How much of that also goes up and down. 0 is Doom's, except the Super Shotgun's 0.63. |
| **Damage Min**, **Damage Max** | Damage of each pellet |
| **Range** | How far it reaches |
| **Berserk Multiplier** | Extra damage with Berserk. The Fist has 10. |
| **Pushes** | Whether hits shove enemies back. Off for the Chainsaw, as in Doom. |
| **Projectile Prefab** | What it fires, if it's a `Projectile` weapon |
| **Ready Flipbook**, **Fire Flipbook** | Its animations |
| **Trigger Sound**, **Fire Sound**, **Hit Sound** | Its sounds |

Recoil, shake, sway and shell casings are on [page 18](18-Tune-The-Feel.md#weapons).

Try it: open **Pistol**, set **Pellets** to 3 and halve its **Fire Time**.

**To aim up and down automatically, as Doom does,** tick **Auto Aim** on the player's **WeaponHolder** script. **Auto Aim Range** (1024) is how far it
looks for a target.

## Reloading, charging, alternate fire and aiming

Doom has none of these, so every weapon starts with them off. Each has one field on the **Weapon** script that turns it on, and they
work with every player in the kit.

| To add | Set | Then |
|---|---|---|
| Reloading | **Magazine Size**, such as 12 | **R** reloads. An empty magazine reloads by itself. |
| Charging | **Charge Time**, such as 1 | Hold fire to charge and let go to shoot. A quick tap is a normal shot. |
| Alternate fire | **Alt Fire**, a weapon prefab | **Right click** or **Left Ctrl** fires that prefab's shot |
| Aiming | **Aim Zoom**, such as 1.5 | Hold **right click** or **Left Ctrl** to aim |

A weapon has either alternate fire or aiming, because they share a button. If both are set, it has alternate fire. The keys are
**Reload Key** and **Alternate Fire Key** on the player's **WeaponHolder** script.

**Reloading**

| Field | Default | What it does |
|---|---:|---|
| **Magazine Size** | 0 | How much it holds. 0 never reloads. |
| **Reload Time** | 1.4 | Seconds until it can fire again |
| **Reload Sound**, **Reload Done Sound** | the Super Shotgun's | Played at the start and the end |
| **Reload Flipbook** | empty | Its animation. Empty: the weapon dips out of sight and comes back. |

The ammo variable still holds everything the player has, so pickups and limits need no changes. The big number on the HUD shows what's
loaded, and the small yellow one above it shows what's left. Changing weapon cancels a reload, and a kick or a grenade pauses it.

**Charging**

| Field | Default | What it does |
|---|---:|---|
| **Charge Time** | 0 | Seconds to a full charge. 0 is off. |
| **Charge Damage** | 3 | Multiplies the damage at full charge, explosions included |
| **Charge Tremble** | 0.012 | How much the weapon trembles, as a share of its height |
| **Charge Sound**, **Charged Sound** | empty | Played as it starts charging, and when it's full |

A charged shot uses as much ammo as a normal one. Changing weapon, kicking or opening the menu cancels the charge.

**Alternate fire**

Drag any prefab from `Prefabs/Weapons/In Hand` onto **Alt Fire**. With **Super Shotgun** on the **Shotgun**, right click fires both
barrels. It uses the other prefab's damage, ammo, timing, sounds and **Fire Flipbook**, so the player sees that weapon's firing animation. For
a shot of its own, duplicate a weapon, change its numbers and use the copy. Clear the copy's **Fire Flipbook** to keep the first weapon's
animation. The player doesn't need to own the other weapon, and it doesn't go on the **WeaponHolder**.

**Aiming**

| Field | Default | What it does |
|---|---:|---|
| **Aim Zoom** | 0 | How many times closer things look. 0 is off. |
| **Aim Spread** | 0.3 | How much of the spread is left. 0 is perfectly accurate. |
| **Aim Move Speed** | 0.6 | How much of the walking speed is left |
| **Aim Time** | 0.15 | Seconds to aim, and to stop |

The mouse slows down with the zoom, and the weapon stops swaying.

## Recipe: a new weapon

This makes an auto-shotgun on key 8.

1. In **Project Settings > Global Event Variables**, add `HasAutoShotgun`.
2. Duplicate **In Hand/Shotgun** and name it **Auto Shotgun**. Set **Owned Variable** to `HasAutoShotgun`, **Slot** to 8, and lower its
   **Fire Time**.
3. On the player, drag it into **Weapon 10** on the **WeaponHolder** script. The kit uses 1 to 9.
4. Still on the player, open **Dispatches** and add a **Set Variable** that sets `HasAutoShotgun` to 0. Change its **Name** to `Pistol Start`, so
   it runs when the player starts over. Without it, the player keeps the
   weapon after dying.
5. Duplicate **Pickups/Shotgun** and name it **Auto Shotgun**. In its dispatches, change `HasShotgun` to `HasAutoShotgun`.
6. Save everything with **Ctrl + S**, and drag the pickup into a level.

The order in **WeaponHolder** matters. When you run out of ammo, the game picks the weapon furthest down the list that has ammo and **Use
As Fallback** on.

## Recipe: a weapon with a custom attack

What comes out of a weapon is a [class](../Classes.md) in `Scripts/Weapons/Attacks.lua`. This one fires two projectiles side by side.

1. Create a script named `TwinRockets` in `Scripts/Weapons`, and replace what's in it with this:

```lua
class TwinRockets inherits ProjectileAttack
    override function Fire(eye)
        self:AutoAim(eye, math.huge, true)
        self:Launch(eye, -5)       -- degrees to the side
        self:Launch(eye, 5)
        return false
    end
end

Attack.kinds.TwinRockets = function() return new TwinRockets() end
```

2. Duplicate **In Hand/Rocket Launcher**, and set its **Custom Attack** to `TwinRockets`.

The weapon still does the timing, the ammo, the animation and the sounds.

## Recipe: a new kind of ammo

1. In **Project Settings > Global Event Variables**, add `Darts` with the value 0 and `MaxDarts` with the value 100.
2. Double-click `Prefabs/Player/Player` and open **Dispatches**. Add two **Set Variable** dispatches and change the **Name** of both to
   `Pistol Start`. One sets `Darts` to 0, and the other sets `MaxDarts` to 100.
3. Still on the player, stop the ammo from going over the limit:
   - In **Dispatches**, add a **Set Variable** named `Cap Darts` that sets `Darts` to 100.
   - In **Events**, add a **Condition Met** event. Set its **Condition** so that `Darts` is greater than the variable `MaxDarts`. Set **Tag** to
     **(no tag)**, click **+ Add Direct Call** and choose `Cap Darts`.
4. Set your weapon's **Ammo Variable** to `Darts`.
5. Duplicate **Pickups/Ammo/Clip**. Change `Bullets` to `Darts` in both its **Pick Up** and its **Double Bullets** dispatch (skills 1 and
   5 use that one), and change its condition to `Darts` less than `MaxDarts`.

The big ammo number on the HUD works by itself.

## Pickups

Every pickup has a **Collide** event for the player that works once, and a few dispatches named **Pick Up**.
[Page 9](09-Events-And-Dispatches.md#events-and-dispatches) goes through the Medikit.

| Pickup | What it gives |
|---|---|
| Stimpack, Medikit | 10 or 25 health, up to 100 |
| Health Bonus | 1 health, up to 200 |
| Soul Sphere | 100 health, up to 200 |
| Mega Sphere | 200 health and 200 blue armor |
| Green Armor | 100 armor |
| Blue Armor | 200 armor, which absorbs more |
| Armor Bonus | 1 armor, up to 200 |
| Clip, Ammo Box | 10 or 50 bullets |
| Shells, Shell Box | 4 or 20 shells |
| Rocket, Rocket Box | 1 or 5 rockets |
| Cell, Cell Pack | 20 or 100 cells |
| Grenade, Grenade Box | 1 or 5 grenades |
| Backpack | Doubles what you can carry, and gives a little of everything |
| Berserk | Fills health to 100, and makes punches and kicks much stronger |

Weapon pickups come with ammo: 8 shells, 20 bullets, 2 rockets or 40 cells.

**To change how much one gives,** open it, find the **Set Variable** dispatch named **Pick Up**, and change the number. The message is in
its **Show Message** dispatch. [Page 15](15-Change-The-UI.md#change-how-messages-look) shows how to change its look.

**To make a new one,** duplicate the closest pickup. A pickup can run any dispatch, so it can do almost anything. This one wakes every monster and
gives rockets:

1. Duplicate **Medikit** and change its sprite.
2. Change its health dispatch to add 10 to `Rockets`, and remove the next dispatch that caps health.
3. Remove the condition on its **Collide** event, so it also works at full health.
4. Add a **Noise Alert** dispatch, also named **Pick Up**.

**Items on the score screen.** Pickups that count have an **On Start** event that calls **Count Me**, and a **Pick Up** dispatch that adds 1 to
`Items`. Delete both and the pickup no longer counts.

Pickups stay on the floor because **Height Mode** on their **Transform** is **Floor**. Don't add a Rigidbody to one: triggers fall through
floors.

---

Next: [The HUD and menus](15-Change-The-UI.md)
