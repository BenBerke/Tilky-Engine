# 12. Inside the Player

The player prefab has 67 dispatches, which can look scary. Don't worry: most of them are one-line jobs like "set
Bullets to 50". They come in a few groups, and this page explains each group.

To follow along, double-click **Prefabs/Player/Player** in the Asset Browser and look at its **Events** and
**Dispatches** in the inspector.

## Quick changes

| I want to... | Change this |
|---|---|
| Walk faster | **Player Controller > Speed** (291.67) |
| Run faster | **Player Controller > Running Speed** (583.33) |
| Strafe faster | **Player Controller > Strafe Speed** (280) and **Running Strafe Speed** (466.67) |
| Start, stop and turn faster or slower | **Player Controller > Friction** (3.445, Doom's). Higher is snappier, lower is more slippery. |
| Steer more in the air | **Player Controller > Air Control** (0.25) |
| Jump higher | **Player Controller > Jump Strength** (280) |
| Remove jumping | Set **Jump Strength** to 0 |
| Change how far you can press a switch | **Player Controller > Use Reach** (64), and the same on the **QuickActions** script **> Use Reach** (it lets Use go through dead bodies) |
| Change the Use key | **Player Controller > Use Key**, and the same on the **QuickActions** script **> Use Key** |
| Be taller or shorter | **Player Controller > Eye Height** (41) |
| Turn off the walking bob | Untick **Player Controller > View Bob**, or change **View Bob Amount** (8) |
| Change how much explosions and big guns shake the view | **ViewFeel** script **> Shake Degrees** (1.4). Every shake, recoil, sway and gore field is on [Tune the feel](18-Tune-The-Feel.md). |
| Change the kick or grenade key | **QuickActions** script **> Kick Key** (F), **Grenade Key** (G) |
| Play without kicks or grenades | Untick **QuickActions** script **> Can Kick** or **Can Throw Grenades**. See [Common changes](19-Common-Changes.md). |
| Change how hard a kick hits | **QuickActions** script **> Kick Damage Min**, **Max** (6, 14) and **Kick Force** (680) |
| Throw grenades further | **QuickActions** script **> Throw Speed** (680) |
| Make everything bleed more or less | **Fx** script **> Extra Gore Scale**, and the prefabs in `Prefabs/Effects` |
| Make armor stronger | **PlayerHealth** script **> Green Armor Absorbs** (0.333) and **Blue Armor Absorbs** (0.5) |
| Start with more ammo or health | The **Pistol Start** dispatches, below |
| Let cheats work in your exported game | **Cheats** script **> Cheats In Exported Game** (off) |
| Change where `idclev01` to `idclev09` go | **Cheats** script **> Map 1** to **Map 9** |

The run key works in every direction, like Doom. Tick **Player Controller > Can Only Run Forwards**
if running should only work while you're holding forward.

## The events: what starts the dispatches

The player has only a few events. All 79 dispatches are started by these, or called from other things.

| Event | Calls | When |
|---|---|---|
| **On Start** | New Level | Every time a level starts |
| **On Start**, if `Health <= 0` | Pistol Start | New game, or after dying |
| **On Start**, if `PistolStart = 1` | Pistol Start | After **Restart Level** on the pause menu |
| **Timer**, every second | Tick | All the time |
| **Condition Met**, `Bullets > MaxBullets` | Cap Bullets | When you have too many. There's one for each ammo type. |
| **Condition Met**, `Health <= 0` | Die, and "Show" on the Death Screen | When you die |

A **Condition Met** event runs once when its condition becomes true. It can run again after the
condition has gone back to false.

## The dispatches, group by group

### New Level (16 dispatches)

Each one is a **Change Variable** that sets a variable to 0. These variables must start clean on each level:

- **The score:** `Kills`, `TotalKills`, `Items`, `TotalItems`, `Secrets`, `TotalSecrets`, `Time`
- **Menus:** `MenuState`
- **Keys:** `HasRedKey`, `HasBlueKey`, `HasYellowKey`
- **Powerups:** `Berserk`, `Invulnerable`, `RadSuit`, `Invisible`, `LightAmp`

**To let keys carry over to the next level,** deleting the three key rows isn't quite enough. The icons would stay
lit, but the player in each level is a new entity, so the key **tag** that doors check for would be gone. Also add
an **On Start** event with the Condition `HasRedKey` equals 1, calling **Get Red Key**, and the same for the other two.

### Pistol Start (24 dispatches)

These set up a new life. This is where you decide what the player starts with:

| Variable | Set to |
|---|---|
| `Health` | 100 |
| `Armor`, `ArmorType` | 0 |
| `Bullets` | 50 |
| `Shells`, `Rockets`, `Cells` | 0 |
| `Grenades` | 2 |
| `MaxBullets` | 200 |
| `MaxShells`, `MaxRockets` | 50 |
| `MaxCells` | 300 |
| `MaxGrenades` | 20 |
| `HasBackpack` | 0 |
| `HasFist`, `HasPistol` | 1 |
| All the other `Has...` weapons | 0 |
| `PistolStart` | 0, so the next level start doesn't give another one |

**Try it:** find the Pistol Start row for `HasShotgun`, change its value to 1, and find the one for
`Shells` and change it to 20. Now every new game starts with a loaded shotgun.

**To see it, start from the Main Menu level and click New Game.** Pressing **P** in another level skips Pistol Start and
uses the values in **Project Settings > Global Event Variables** instead. Change `HasShotgun` and `Shells` there too, and
pressing **P** gives you the shotgun as well.

### Tick (1 dispatch)

Adds 1 to `Time`. The Intermission screen shows this as the time you took.

### Ammo caps (10 dispatches)

A pickup just adds ammo, without checking if you have room. These put it back down if you go over.

There are two for each ammo type, because of the backpack:

```
   Cap Bullets                     Bullets = 200
     then, if HasBackpack is 1:    go on to "Cap Bullets Backpack"

   Cap Bullets Backpack            Bullets = 400
```

The second one is a **Next Dispatch** with **Go On If** set to a variable check. You'll find more about those
on [page 16](16-More-Engine-Features.md).

**To change how much you can carry,** say 300 bullets, you need to change it in four places:

1. Pistol Start: `MaxBullets`
2. **Cap Bullets**: the value
3. **Cap Bullets Backpack**: the value, for the doubled amount
4. The **Backpack** prefab in `Prefabs/Pickups/Ammo`, which sets the new `Max` values

### Health and armor caps (4 dispatches)

**Cap Health 100**, **Cap Health 200**, **Cap Armor 200** and **Green Armor Type**. The player never calls
these by itself. Pickups call them on the **Instigator**, meaning whoever touched the pickup.

Why not one fixed cap? Because Doom has two. A medikit can't take you past 100, but a health bonus can
take you to 200. So each pickup asks for the cap it wants.

### Keys (6 dispatches)

There are two dispatches for each of **Get Red Key**, **Get Blue Key** and **Get Yellow Key**:

- **Add / Remove Tag** gives the player the `RedKey` tag. Locked doors look for this.
- **Change Variable** sets `HasRedKey` to 1. The HUD's key icon looks for this.

Skull keys call the same dispatches, so a door doesn't know which of the two you found.

**To add a green key:**

1. Add a tag `GreenKey` in **Project Settings > Tags** and a variable `HasGreenKey` in **Global Event Variables**.
2. On the player, duplicate the two **Get Red Key** dispatches, naming them **Get Green Key**, and pick the new tag and variable.
3. Add a row to **New Level** that sets `HasGreenKey` to 0.
4. Duplicate `Prefabs/Pickups/Keys/Red Key`, give it a new sprite, and have its Collide event call **Get Green Key**.
5. On a door, set **Required Tag** to `GreenKey`.
6. For the HUD, see [page 15](15-Change-The-UI.md).

### Powerups (9 dispatches)

| Dispatch | What it does |
|---|---|
| **Get Invulnerability** | Sets `Invulnerable` to 1, and calls End Invulnerability after 30 seconds |
| **End Invulnerability** | Sets it back to 0 |
| **Get Radiation Suit** | Sets `RadSuit` to 1, and calls End Radiation Suit after 60 seconds |
| **End Radiation Suit** | Sets it back to 0 |
| **Get Partial Invisibility** | Sets `Invisible` to 1, and calls End Partial Invisibility after 60 seconds |
| **End Partial Invisibility** | Sets it back to 0 |
| **Get Vision Goggles** | Sets `LightAmp` to 1, and calls End Vision Goggles after 120 seconds |
| **End Vision Goggles** | Sets it back to 0 |
| **Get Computer Map** | Calls `RevealMap` in the **Powerups** script |

To make a powerup last longer, change the wait in its **Next Dispatch** row.

`PlayerHealth` reads `Invulnerable`, and toxic floors read `RadSuit`. Those variables are the whole
effect. The powerup needs nothing more.

The **Powerups** script does the rest:

- While `Invulnerable` isn't 0, the view is drawn in inverted grey by the `Shaders/Invulnerability.glsl` post
  shader (**Invulnerability Shader**). The weapon gets it too; the status bar doesn't.
- While `Invisible` isn't 0, the weapon in your hands turns into Doom's dark shimmer. The script gives the HUD's
  weapon **Shader Mask** 8 (**Invisible Mask**) and **Draw Only To Mask**, and adds the
  `Shaders/Partial Invisibility.glsl` post shader (**Invisibility Shader**). Clear that field and the weapon is
  half see-through instead (**Invisible Alpha**, 0.5). Nothing else changes. Monsters still see you and aim normally.
- While `LightAmp` isn't 0, every sector is drawn at full light. The green over the screen is the HUD's
  **Vision Goggles Tint** ([page 15](15-Change-The-UI.md)).
- `RevealMap` shows every wall on the automap (Tab) until the level ends. Walls ticked **Secret** for the
  automap stay hidden.

### Take Damage (1 dispatch)

A **Call Function** that runs `TakeIncomingDamage` on the `PlayerHealth` script. [Page 11](11-How-The-Kit-Works.md)
explains how it's used.

### Die (8 dispatches)

| Dispatch | Why |
|---|---|
| **Play Sound** `Player/death` | The scream |
| **Change Variable** `MenuState` = 2 | So Esc can't open the pause menu over the death screen |
| **Set Field** Speed = 0 | Stop walking |
| **Set Field** Running Speed = 0 | Stop running |
| **Set Field** Strafe Speed = 0 | Stop strafing |
| **Set Field** Running Strafe Speed = 0 | Stop strafing while running |
| **Set Field** Jump Strength = 0 | Stop jumping |
| **Set Field** Eye Height = 10, over time | The camera sinks to the floor |

**Try it:** set the Eye Height row's value to 24 and your dead body stays higher up. Raise its speed and you
drop faster.

## Kicking and grenades

Both work with any gun in your hands, through the **QuickActions** script. They draw on the HUD's **Action View**
picture. The weapon's picture hides until they're over, and you can't fire until then.

**F kicks.** It's weak but pushes hard, so it's for making space. Berserk multiplies its damage. It hurts anything
but a thing tagged `Kickable`, which it sets moving instead: that's how you send an Explosive Barrel into a crowd.

**G throws a grenade**, using up one of `Grenades`. It bounces off walls, floors and monsters, and goes off after
2.5 seconds, in a blast that hurts you too. To change that, open `Prefabs/Projectiles/Grenade`: its **Grenade**
script has **Fuse** and **Bounciness**. How much it hurts is on `Prefabs/Effects/Grenade Explosion`.

## Cheat codes

The **Cheats** script has Doom's cheats. Type one while playing, without pressing Enter. They always work while
you test in the editor. In an exported game they only work if you tick **Cheats In Exported Game**.
On skill 5 (Mayhem!) only `idclev` works, as in Doom, unless you tick **Cheats On Nightmare**.

| Type | What it does |
|---|---|
| `iddqd` | God mode on or off: nothing hurts you. Also fills your health. |
| `idkfa` | Every weapon, a backpack, full ammo, blue armor and all three keys |
| `idfa` | The same, without the keys |
| `idclip`, `idspispopd` or `idnoclip` | Noclip on or off: fly through walls and monsters. Space goes up, C goes down. |
| `idbehold` | Shows the power-up letters. Then `v` (invulnerability), `s` (berserk), `r` (radiation suit), `i` (partial invisibility), `l` (vision goggles) or `a` (computer map) turns one on or off. |
| `idchoppers` | A chainsaw |
| `idclev` and two digits | Goes to that map, like `idclev02`. The **Map 1** to **Map 9** fields say which level each number is. |
| `idmus` and two digits | Plays that track of the level's music list |
| `idmypos` | Shows where you are and which way you face |

God mode and noclip stay on when you change level. God mode is its own switch, so it isn't turned off when an
invulnerability power-up runs out. While noclip is on, monsters' bullets go through you as well.

The script checks `Game.isEditor` and `Game.isExported` to tell where it's running. Your own scripts can
use them too.

## Blood and marks

The **Fx** script on the player makes all of them, so that every weapon gets the same ones and the Gore setting reaches
them all. It fires the prefabs in `Prefabs/Effects`, which hold [Particle Emitters](../ParticleEmitter.md). Open one
and change its numbers to change how much blood there is, how far it flies, or how big the stains are.

| When | What happens | Change it in |
|---|---|---|
| A bullet hits something that bleeds | Blood flies on past it and stains what's behind | `Blood` |
| A bullet hits anything else | A puff and sparks, and a bullet hole in walls | `Puff`, and **Fx > Hole Size** |
| A monster dies | A pool of blood under the body | `Scripts/Combat/Fx.lua` |
| A hit takes a monster below minus its starting health | It bursts into pieces. Doom's rule. | **DamageRules > Gib Overkill**, `Blood Burst`, `Gib Chunks` |
| An explosion | Burn marks, rocks, sparks and smoke, and it throws things | **Explosion** on its prefab, `Explosion Debris` |
| You're hurt | Blood on your view, fading | **ScreenBlood** on the HUD's **Screen Blood Control** |
| A gun fires | Recoil, shake, a flash lighting the room, and a casing | [The weapon's own settings](14-Change-Weapons-And-Pickups.md) |

Gore **Off** in the Options menu stops the blood, the bursting and the blood on your view. Bullet holes and burn marks stay.

**To make a sector splash**, give the floor that holds the liquid the tag `Liquid` and one of `Water`, `Nukage` or
`Lava`, in that floor's **Tags, Events and Dispatches**. The player, monsters and grenades then splash when
they land in it or wade through it, and no blood or burn marks land on it. A bridge above it, another floor of the same
sector, stays dry. The
**LiquidSplashes** script watches for this. It doesn't make the sector hurt: that's a separate job, [below](#a-floor-that-hurts).

## Recipes

### A floor that hurts

The kit comes with three hurting floor presets, in `Presets` (the fourth, **Secret**, is [below](#a-secret)):

| Preset | What it gives a floor |
|---|---|
| **Toxic Floor** | Hurts the player 5 a second, unless they wear the Radiation Suit |
| **Nukage** | The same, plus the `Liquid` and `Nukage` tags, so it splashes, and the nukage floor |
| **Lava** | Hurts 10 a second (the suit protects here too), with the `Liquid` and `Lava` tags and the lava floor |

They are floor presets: they go on one floor of a sector, not the whole sector. Click the sector and, on the floor that
should hurt, pick one from **Apply Preset** in the floor's **⋮** menu. You can also drag the file from the Asset Browser onto
the floor in the Scene, or onto the sector on the map (that's its bottom floor). With several sectors selected, it goes
to all of them. The preset replaces that floor's events, tags or look, but only the parts the preset has.

Because it's on the floor, a bridge over the pool is safe: give the sector a second floor above the first, and walking
on it doesn't hurt or splash.

The floor stays linked to the preset. To make every lava floor hurt more, double-click `Presets/Lava`, change the
number in its **Set Toxic Damage** dispatch, and click **Save**. Every lava floor in the open level changes, and other
levels pick it up when they're opened. To change one floor only, edit it as usual. Your change turns blue.
Right-click it to **Revert** it, or to **Apply to Preset** so every linked floor gets it.

To make your own preset, set up one floor, choose **Save as Preset...** in its **⋮** menu and tick what it should hold. The
The same item in the **⋮** menu beside the sector's name saves from the whole sector instead, with its light and scripts.

A preset holds ordinary events and dispatches, so you can build the same floor by hand, with no script:

1. Click the sector. On the floor that should hurt, open **Tags, Events and Dispatches** and add the
   event **Entity Stays In Sector**.
2. Set **Filter Tags** to `Player` and **Interval** to 1, for once per second. Tick **Level Clock**, so the
   floor hurts on the level's own beat, as in Doom. Without it each visit starts its own clock and a quick run
   across the floor never hurts.
3. Add a **Condition**: `RadSuit` equals 0. Now the suit protects you.
4. Add a dispatch named **Hurt**: **Change Variable**, `IncomingDamage`, Set, 10.
5. On it, click **+ Add Next Dispatch**, and choose the **Instigator** and its **Take Damage**.
6. Have the event call **Hurt**.

Leave out the condition and the floor hurts even with a suit.

### A secret

A secret is a floor, as in Doom. Draw the hidden room, click it, and pick **Secret** from **Apply Preset** in its floor's **⋮** menu
(or drag `Presets/Secret` onto it). The floor gets the `Secret` tag and two events: **On Start** counts it into
`TotalSecrets`, and the first time the player stands on the floor it adds 1 to `Secrets`, shows "A secret is
revealed!" and plays a sound. The Intermission shows the result. The preset also ticks **Secret (Automap)** on the
room's walls, which only matters with the automap set to **Show Everything Except Secret Walls**. Hide the way in with a door that looks like the wall
around it, as in Levels 1 and 2.

Standing counts, flying or jumping over doesn't: the event is **Entity Grounded In Sector**, filtered to `Player`,
with **Max Triggers** 1.

### A secret that gives you bullets

1. Put the **Secret** preset on a floor, as above.
2. On that floor, add a dispatch named **Found**: **Change Variable**, `Bullets`, Add, 20. It turns blue: only this
   floor has it. Right-click it and **Apply to Preset** to give it to every secret instead.

The event already calls **Found**, so your new row runs with the others. You don't need to check for too many bullets,
because the player's ammo cap takes care of that.

Doing the same with `Health` takes more care, because nothing caps it by itself. Use a **Next Dispatch** that calls
**Cap Health 100** on the Instigator, with **Go On If** set to `Health > 100`, as the Medikit does.

### A crushing ceiling

A crusher is a sector whose ceiling comes down to just above the floor, squashes whatever is under it, and goes back
up, as in Doom. Draw the room, click it, and pick **Crusher** from **Apply Preset** in the **⋮** menu beside the sector's name (or drag
`Presets/Crusher` onto it on the map). It is a whole-sector preset: it gives the sector the **Crusher** script
(`Scripts/World/Crusher.lua`) and gives its floor 1 five dispatches, each a **Call Lua Function** on that script:

| Dispatch | What it does |
|---|---|
| **Start Crusher** | Down and up, for ever. After **Stop Crusher**, it carries on the way it was going |
| **Stop Crusher** | Freezes it where it is |
| **Crush Once** | One trip down and back up, then it waits at the top |
| **Lower And Crush** | Comes down and stays down |
| **Raise Crusher** | Goes back up and waits there |

To start it with a switch, set the **Start Crusher** dispatch's event tag to `Switch 1`, as with the door on
[page 9](09-Events-And-Dispatches.md#build-it-a-switch-that-opens-a-door). To have it running from the start, tick
**Start On Level Start** on the script instead.

The numbers are on the script, in the sector inspector's **Scripts**: **Lip** (how far above the floor it stops, 8),
**Down Speed** and **Up Speed** (35 units a second; Doom's fast crushers use 70), **Damage** (10) every **Damage
Interval** (0.114 seconds, Doom's 4 tics), and **Crush Slowdown** (8: squeezing something divides the speed by this until the bottom; set it
to 1 for a crusher that never slows). It works on the sector's floor 1 unless you change **Floor Index**. The top is
wherever the ceiling is when the level starts.

As in Doom, the ceiling never stops for anyone. Something that no longer fits takes damage and bleeds, a corpse that
no longer fits bursts (with Gore on), and an item a monster dropped is destroyed. The view stays just under the ceiling.

### Hurting the player from a script

There are two ways, and they do the same thing:

```lua
-- With a script: pass the number directly.
player:GetScript("PlayerHealth"):TakeDamage(20)

-- Or: damage anything, player or monster, and credit the attacker for infighting.
Global.ApplyDamage(target, 20, entity)
```

`Global.ApplyDamage` comes from the `DamageRules` script. See [page 16](16-More-Engine-Features.md) for where to
learn scripting.

## Why are they all on the player?

Because the player is in every level, so anything on it is available everywhere. A pickup in any level can
call **Get Red Key** on whoever touched it.

If you'd rather have fewer rows, a script could set all 21 Pistol Start values in a few lines. Dispatches
were used here so you can change them without reading code.

---

Next: [Change the enemies](13-Change-Enemies.md)
