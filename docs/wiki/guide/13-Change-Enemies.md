# 13. Change the Enemies

Every enemy in the kit is built the same way. Once you can read one, you can read them all. Double-click
**Prefabs/Enemies/Zombie** to follow along.

## What an enemy is made of

| Component | Its job |
|---|---|
| **Sprite** | The picture, with 8 sides so it looks right from every angle |
| **Flipbook** | Holds every picture of the monster, one frame per letter (`A`, `B`, `C`...) |
| **Collider** and **Rigidbody** | Make it solid and let it stand on floors |
| **Pathfinder** | Walks around, the way Doom's monsters do |
| **Monster AI** | Its health, and its eyes and ears: it notices you |
| **DoomMonster** script | The brain: everything it does once it has noticed you |
| **Corpse** script | Leaves the body behind after it dies |

Flying enemies have **Air Entity** on, in **Pathfinder**, and **Gravity Scale** 0, in **Rigidbody**.

## The brain thinks like Doom

Doom thinks 35 times a second. Each of those steps is called a *tic*. The kit's project does the same:
**Project Settings > Scripting > Fixed Update Rate** is 35 Hz, so the **DoomMonster** script's `FixedUpdate`
runs once per Doom tic.

The **Kind** field on the script says which Doom monster it copies, for example `Zombieman`, `Imp` or `ArchVile`.
The script holds Doom's tables for each kind:

- which picture each moment shows, and for how many tics;
- what it does at that moment, such as fire, bite, or turn to face you;
- how fast it walks, how often it flinches, and how its damage is rolled;
- how far its bullets spread, how often it keeps firing, and which monsters fight each other.

So every kit enemy moves through its animation, attacks, flinches and dies at the same moments as its Doom
counterpart. Monsters of one kind don't hurt each other with their missiles. Barons and Hell Knights count as
one kind. A monster hurt by another monster turns on it, unless they are the same kind.

The Monster AI component only does two jobs now. It holds the **Health**, and it notices you, by sight and by
**Noise Alert**. Its attack, pain and infighting settings are switched off on every kit enemy, because the
script decides those.

## Quick changes

| I want it to... | Change this |
|---|---|
| Take more hits | **Monster AI > Health** |
| Behave like a different Doom monster | **DoomMonster > Kind**. Its pictures must have the letters that monster uses. |
| See further | **Monster AI > Sight Range** |
| See all around it, not just ahead | **Monster AI > Field Of View** |
| Ignore noise unless you're in sight | **Monster AI > Ambush** |
| Be awake from the start | **Monster AI > Start Awake** |
| Fire something else | **DoomMonster > Projectile Prefab** |
| Play its sounds from another folder | **DoomMonster > Sound Prefix**: `MyMod/` plays `MyMod/Sounds/...` instead of `Sounds/...` |
| Stay dead when a Necromancer passes | Clear **DoomMonster > Raise Prefab** |
| Not count on the Intermission screen | Delete its **Count Me** dispatch and the `Kills` row of its **Die** |
| Change how high a drop hops | **DoomMonster > Drop Height** (16), **Drop Toss Up** (5), **Drop Toss Up Random** (4), **Drop Toss Sideways** (1). See [Tune the feel](18-Tune-The-Feel.md#dropped-items). |
| Drop something when it dies | **DoomMonster > Drop Prefab**. It hops up and falls back down, as dropped items do in Doom source ports such as ZDoom. A **Spawn Prefab** dispatch named **Die** also works, without the hop. |
| Be see-through | **Sprite**'s color alpha. |
| Be a dark shimmer, like the Stealth Worm | **Shader Mask** 7 and **Draw Only To Mask**, under **Information**. The `Shaders/Fuzz.glsl` post shader draws everything with mask 7 that way. See [More engine features](16-More-Engine-Features.md#post-shaders). |

Speed, pain chance and attacks are Doom's, and they live in the `KINDS` table at the top of
`Scripts/Enemies/DoomMonster.lua`. The brain sets **Pathfinder > Speed** itself when the level starts, so
changing that field does nothing. To change a monster's speed, pain chance or attack, edit its kind in that
table. To make a new kind, copy a kind in the table and give the copy a new name.

Here's every enemy. **Speed** is Doom's, in units per walking step. **Pain** is out of 256, as in Doom.

| Enemy | Kind | Health | Speed | Pain | Attack |
|---|---|---:|---:|---:|---|
| Zombie | Zombieman | 20 | 8 | 200 | Bullet, 3 to 15. Drops a Clip. |
| Shotgun Zombie | ShotgunGuy | 30 | 8 | 170 | 3 pellets, 3 to 15 each. Drops a Shotgun. |
| Minigun Zombie | Chaingunner | 70 | 8 | 170 | Bullets, 3 to 15, keeps firing. Drops a Minigun. |
| Sailor | WolfensteinSS | 50 | 8 | 170 | Bullets, 3 to 15, keeps firing. Drops a Clip. |
| Serpentipede | Imp | 60 | 8 | 200 | Claw 3 to 24, Fireball |
| Flesh Worm | Demon | 150 | 10 | 180 | Bite 4 to 40 |
| Stealth Worm | Spectre | 150 | 10 | 180 | Bite 4 to 40. Hard to aim at. |
| Deadflare | LostSoul | 100 | 8 | 256 | Flies, charges: 3 to 24 |
| Trilobite | Cacodemon | 400 | 8 | 128 | Flies, bite 10 to 60, Red Ball |
| Hangman | Revenant | 300 | 10 | 100 | Punch 6 to 60, homing Tracer |
| Combat Slug | Mancubus | 600 | 8 | 80 | 6 Slug Balls in 3 pairs |
| Technospider | Arachnotron | 500 | 12 | 128 | Spider Plasma, keeps firing |
| Matribite | PainElemental | 400 | 8 | 128 | Flies, spits Deadflares (at most 20 in the level). Spits 3 more when it dies. |
| Pain Bringer | HellKnight | 500 | 8 | 50 | Claw 10 to 80, Green Ball |
| Pain Lord | BaronOfHell | 1000 | 8 | 50 | Claw 10 to 80, Green Ball |
| Necromancer | ArchVile | 700 | 15 | 10 | Fire on the target, then 20 and a blast of up to 70 nearby. Raises the dead. |
| Assault Tripod | Cyberdemon | 4000 | 16 | 20 | 3 Rockets |
| Large Technospider | SpiderMastermind | 3000 | 12 | 40 | 3 pellets, 3 to 15 each, keeps firing |
| Captive Pod | CommanderKeen | 100 | 0 | 256 | None |
| Boss Brain | | 250 | 0 | 255 | None |

The Necromancer raises any dead enemy whose **DoomMonster** has a **Raise Prefab**: it walks up to the body,
and the body gets up as a new copy of that prefab. The Captive Pod, the Boss Brain and the Boss Spitter are their
own small scripts in `Scripts/Enemies`, each with its numbers as public fields you can change in the inspector.

## The events and what they call

The brain plays the sounds and does the damage itself. An enemy only has events for the score and the body:

| Event | When it fires | Dispatch it calls |
|---|---|---|
| **On Start** | The level begins | **Count Me**: adds 1 to `TotalKills` |
| **Died** | Health ran out | **Die**: adds 1 to `Kills` and calls `BecomeCorpse` |

The Monster AI still fires its other events, such as **Target Spotted** and **Pain**, so you can add your own
reactions to them.

## Projectiles

The damage is on the projectile, in its **Projectile** script:

| Projectile | Speed | Damage |
|---|---:|---:|
| Fireball | 350 | 3 to 24 |
| Red Ball | 350 | 5 to 40 |
| Tracer | 350 | 10 to 80, homing |
| Green Ball | 525 | 8 to 64 |
| Slug Ball | 700 | 8 to 64 |
| Rocket | 700 | 20 to 160 |
| Spider Plasma | 875 | 5 to 40 |
| Plasma | 872 | 5 to 40 |
| SKAG Ball | 875 | 100 to 800, in hundreds |

Its **Impact Prefab** is what appears when it hits. For explosions, that prefab has an **Explosion** script with
a **Radius** and **Damage**. A rocket's reach is 128 and its damage 128.

Two more settings copy Doom's missiles. **Damage Multiple Of** only rolls multiples of it: a Fireball's 3 gives
3, 6 ... 24, and the SKAG Ball's 100 gives 100, 200 ... 800, like Doom's BFG. **Radius** makes the projectile a
ball that size: it bursts as soon as its edge touches a wall or a monster, so it can't slip past one's side.
The Tracer's **Tracer Tics** makes it home in the way a Revenant's missile does, turning a little every 4 tics.

The **SKAG Explosion** is different, because it works like Doom's BFG: the ball has no splash. Its
**SkagSpray** script waits a moment after the ball bursts, then fans 40 tracers across 90 degrees **from the
player**, the way the ball was flying. Every monster a tracer reaches takes 15 rolls of 1 to 8 damage, once
per tracer, so big monsters up close take the most. **Tracers**, **Arc**, **Reach** and **Rolls** change it.

## Monster AI's settings

Every setting has a tooltip when you hover over it. On the kit's enemies, these are the ones that matter:

- **Health.**
- **Senses:** how it notices you. **Target Tags** is who it hates. **Hearing** lets a **Noise Alert** wake it.
  **Sight Range**, **Field Of View**, **Ambush** and **Start Awake** work as their tooltips say.

[Monster AI](../MonsterAI.md) and [Pathfinder](../Pathfinder.md) explain every one in full. The other settings
are for your own enemies that don't use the **DoomMonster** script.

## Recipe: a tougher enemy

Let's make a **Fire Lord**, a Serpentipede that takes many more hits.

1. Right-click **Prefabs/Enemies/Serpentipede** and choose **Duplicate**. Name the copy **Fire Lord**.
2. Double-click it, and set **Monster AI > Health** to 200.
3. Set **Projectile Prefab**, in **DoomMonster**, to `Prefabs/Projectiles/Green Ball`, so it throws a Baron's
   fireballs.
4. Set **Raise Prefab** to the Fire Lord itself, so that a Necromancer brings back a Fire Lord and not a
   Serpentipede.
5. Give the **Sprite** a red tint, so you can tell them apart.
6. Save with **Ctrl + S**, drag it into a level and press **P**.

To use your own art, make a flipbook in `Animations` with one frame per picture letter. Open
`Animations/Enemies/Serpentipede/Frames.fpk` to see how the frames and their 8 sides are laid out.

## Recipe: an enemy that spawns helpers

The Matribite shows how. Its **DoomMonster** has a **Skull Prefab**: the Deadflare it spits. Put any enemy prefab
there, and it spits that instead. It still stops at 20 of them in the level.

## Recipe: a boss door

When an enemy dies, open a door. This is how Level 4 works:

1. On the door's sector, add a **Door** dispatch that listens on the event tag `Boss Dead`, with **Door Type** set to
   stay open. See [page 9](09-Events-And-Dispatches.md).
2. Right-click the boss on the map. On its **Died** event, set **Tag** to `Boss Dead`.

Change this on the one boss in the level, not on the prefab. Otherwise every enemy of that kind would open the door.

---

Next: [Change the weapons and pickups](14-Change-Weapons-And-Pickups.md)
