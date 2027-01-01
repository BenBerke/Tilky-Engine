# 13. Enemies

All the kit's enemies are built the same way. Double-click **Prefabs/Enemies/Zombie** to follow along.

| Component | Its job |
|---|---|
| **Monster AI** | The enemy's health, and its eyes and ears |
| **DoomMonster** script | The brain: walking, attacking, flinching and dying |
| **Pathfinder** | Finds the way around obstacles |
| **Sprite** and **Flipbook** | Its pictures, one frame per letter |
| **Collider** and **Rigidbody** | Its body |
| **Corpse** script | The body it leaves behind |

The **DoomMonster** script copies Doom's monsters closely. Its **Kind** field says which one, such as `Zombieman` or `Imp`. Each kind is
a [class](../Classes.md) in `Scripts/Enemies/Monsters`, with Doom's own numbers at the top. `Monster.lua` there holds what they all share.

## What to change, and where

| To change | Edit |
|---|---|
| Health | **Monster AI > Health** |
| How much it hurts | **DoomMonster > Damage**: every bullet, bite, missile and blast does this much. 0 keeps the random damage in the table below. |
| What it fires | **DoomMonster > Projectile Prefab** |
| How much one kind of missile hurts, whoever fires it | The **Projectile** script on that projectile, [below](#projectiles) |
| Speed, flinching, random damage | Its class, such as `Scripts/Enemies/Monsters/Imp.lua` |
| How far it sees | **Monster AI > Sight Range** and **Field Of View** |
| Whether noise wakes it | **Monster AI > Ambush**: it then waits until it sees you |
| Whether it starts awake | **Monster AI > Start Awake** |
| What it drops | **DoomMonster > Drop Prefab** |
| What a Necromancer brings back | **DoomMonster > Raise Prefab**. Clear it, and the enemy stays dead. |
| What comes back on skill 5 | **DoomMonster > Respawn Prefab** |
| Its size | **Transform > Scale** |

Some fields do nothing on the kit's enemies, because the brain decides those things itself. **Pathfinder > Speed** is one, and so are
Monster AI's attack, pain and **Infights** settings. They're for enemies you build without the **DoomMonster** script.

## Every enemy's numbers

**Speed** is in units per walking step. **Pain** is the chance to flinch when hit, out of 256.

| Enemy | Kind | Health | Speed | Pain | Attack |
|---|---|---:|---:|---:|---|
| Zombie | Zombieman | 20 | 8 | 200 | Bullet, 3 to 15. Drops a Clip. |
| Shotgun Zombie | ShotgunGuy | 30 | 8 | 170 | 3 pellets, 3 to 15 each. Drops a Shotgun. |
| Sailor | WolfensteinSS | 50 | 8 | 170 | Bullets, 3 to 15, keeps firing. Drops a Clip. |
| Serpentipede | Imp | 60 | 8 | 200 | Claw 3 to 24, or a Fireball |
| Minigun Zombie | Chaingunner | 70 | 8 | 170 | Bullets, 3 to 15, keeps firing. Drops a Minigun. |
| Deadflare | LostSoul | 100 | 8 | 256 | Flies and charges, 3 to 24 |
| Flesh Worm | Demon | 150 | 10 | 180 | Bite 4 to 40 |
| Stealth Worm | Spectre | 150 | 10 | 180 | Bite 4 to 40 |
| Hangman | Revenant | 300 | 10 | 100 | Punch 6 to 60, or a Tracer |
| Trilobite | Cacodemon | 400 | 8 | 128 | Flies. Bite 10 to 60, or a Red Ball. |
| Matribite | PainElemental | 400 | 8 | 128 | Flies. Spits Deadflares, up to 20 in the level, and 3 more when it dies. |
| Technospider | Arachnotron | 500 | 12 | 128 | Spider Plasma, keeps firing |
| Pain Bringer | HellKnight | 500 | 8 | 50 | Claw 10 to 80, or a Green Ball |
| Combat Slug | Mancubus | 600 | 8 | 80 | 6 Slug Balls, in 3 pairs |
| Necromancer | ArchVile | 700 | 15 | 10 | 20 from its fire, and up to 70 from the blast |
| Pain Lord | BaronOfHell | 1000 | 8 | 50 | Claw 10 to 80, or a Green Ball |
| Large Technospider | SpiderMastermind | 3000 | 12 | 40 | 3 pellets, 3 to 15 each, keeps firing |
| Assault Tripod | Cyberdemon | 4000 | 16 | 20 | 3 Rockets |
| Captive Pod | CommanderKeen | 100 | 0 | 256 | None |
| Boss Brain | none | 250 | 0 | 255 | None |

An enemy that's hurt by another one attacks it back, but its missiles never hurt its own kind.

## Projectiles

Projectiles are in `Prefabs/Projectiles`, and their numbers are on the **Projectile** script.

| Projectile | Speed | Damage |
|---|---:|---|
| Fireball | 350 | 3 to 24 |
| Red Ball | 350 | 5 to 40 |
| Tracer | 350 | 10 to 80, follows its target |
| Green Ball | 525 | 8 to 64 |
| Slug Ball | 700 | 8 to 64 |
| Rocket | 700 | 20 to 160, plus the explosion |
| Spider Plasma | 875 | 5 to 40 |
| Plasma | 872 | 5 to 40 |
| SKAG Ball | 875 | 100 to 800, plus its spray |

| Field | What it does |
|---|---|
| **Speed**, **Damage Min**, **Damage Max** | The numbers above |
| **Damage Multiple Of** | Rolls only multiples of this. At 3, a Fireball does 3, 6, 9 and so on. |
| **Radius** | How big it is when it checks for hits |
| **Homing** | How many degrees a second it turns toward its target. 0 flies straight. |
| **Lifetime** | Seconds until it disappears |
| **Impact Prefab** | What appears where it hits, such as an explosion |

An explosion has its own **Radius** and **Damage**, on the **Explosion** script of its prefab in `Prefabs/Effects`. A Rocket's are both 128.

The SKAG's ball doesn't explode. When it hits, the **SkagSpray** script on `Prefabs/Effects/SKAG Explosion` sends 40 invisible tracers out from
the player, in the direction the ball flew. Each one hurts the first monster it reaches.

**To make a new projectile,** duplicate one, change its numbers and its sprite, and pick it as an enemy's or a weapon's **Projectile
Prefab**.

## Recipe: a new enemy

This makes a **Fire Lord**: a Serpentipede that's much tougher and throws a Pain Lord's fireballs.

1. Right-click **Prefabs/Enemies/Serpentipede** and choose **Duplicate**. Name it **Fire Lord** and open it.
2. Set **Monster AI > Health** to 200.
3. On **DoomMonster**, set **Projectile Prefab** to **Green Ball**.
4. Set **Raise Prefab** and **Respawn Prefab** to the Fire Lord itself, so it doesn't come back as a Serpentipede.
5. Give its **Sprite** a red colour, so players can tell them apart.
6. Press **Ctrl + S**, then drag it into a level.

**For your own pictures,** make a flipbook with one frame for each letter that kind uses. `Animations/Enemies/Serpentipede/Frames.fpk`
shows how the letters and the 8 viewing angles are laid out.

## Recipe: an enemy with its own behaviour

A new kind starts from one that exists and says only what's different. This Fire Lord throws three fireballs at once.

1. Right-click `Scripts/Enemies/Monsters` in the Asset Browser, create a script, and name it `FireLord`.
2. Replace what's in it with this:

```lua
class FireLord inherits Imp
    number painChance = 50          -- it rarely flinches

    override function TroopAttack()
        if self.target == nil then return end
        self:FaceTarget()
        self:SpawnMissile(-10)      -- degrees to the side
        self:SpawnMissile()
        self:SpawnMissile(10)
    end
end

Monster.kinds.FireLord = function() return new FireLord() end
```

3. On your enemy's **DoomMonster**, set **Kind** to `FireLord`.

The functions have the names Doom gave them: `TroopAttack` is what the Imp does at the end of its throw. The `states` table at the bottom
of each file says which picture comes when, for how many tics (35 a second), and which function runs with it. A new kind uses the
`states` of the one it inherits, unless you give it its own.

## Recipe: a door that opens when the boss dies

**One boss.** This is how Level 4 does it.

1. Build the door as a thin sector whose **Ceiling Height** is the same as its **Floor Height**.
2. In **Project Settings > Event Tags**, add a tag named `Boss Dead`.
3. Press **R**, right-click the door's sector and open **Floor 1 > Dispatches**. Click **Add dispatch...** and choose **Door**. Set **Door Type** to
   **Open and Stay** and **Tag** to `Boss Dead`.
4. Press **E** and right-click the boss in your level. Don't edit the prefab, or every enemy of that kind would open the door.
5. Open **Events**, then its **Died** event, and set **Tag** to `Boss Dead`. When the boss dies, everything with that tag runs.

**Every enemy of one kind.** Use the **Boss Death** prefab.

1. Drag **Boss Death** from `Prefabs/Level Logic` anywhere into the level. It's invisible during gameplay.
2. In Entity Mode, right-click it. In the **Enemy** field of its script, type the enemy's name, such as `Pain Lord`. When the last one dies, it
   sends the Lua Signal `Boss Death`.
3. Press **R** and right-click the door's sector. Under **Floor 1 > Dispatches**, add a **Door** and set **Door Type** to **Open and Stay**.
4. Under **Floor 1 > Events**, add a **Lua Signal**. Set **Signal Name** to `Boss Death` and **Tag** to **(no tag)**.
5. Click **+ Add Direct Call**. Leave **Call** on **This floor** and set **Dispatch** to `Door`.

[Page 9](09-Events-And-Dispatches.md#add-an-event-and-a-dispatch-step-by-step) explains these fields.

To finish the level instead, set **Signal** on the Boss Death prefab to `Exit Level`.

## Recipe: stop monsters fighting each other

This needs one small edit to the code. In `Scripts/Enemies/Monsters/Monster.lua`, find `function TurnsOn(attacker)` and add this as its first
line:

```lua
if attacker ~= nil and attacker.isValid and not attacker:HasTag("Player") then return false end
```

Monsters can still hurt each other by accident, but they only ever attack the player.

## The kill count

Each enemy adds itself to the level's total when the level starts (**Count Me**), and to the player's kills when it dies (**Die**). To leave
an enemy out of the score, delete its **Count Me** dispatch and the **Die** dispatch that adds to `Kills`. Keep the other **Die**
dispatch, which leaves the body.

---

Next: [Weapons and pickups](14-Change-Weapons-And-Pickups.md)
