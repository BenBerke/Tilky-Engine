# 16. More Engine Features

This page is a reference. Skim it to see what's possible, and come back when you need something.

## Every event

**Any object** can have **On Start**, **Receive Ray**, **Condition Met**, **Timer**, **Lua Signal**, **Key Press** and **Key Release**.

| Event | When it happens |
|---|---|
| **On Start** | The level starts, or the entity is spawned |
| **Receive Ray** | A ray hits it. The Use key sends one, and so do bullets. **Ray Type** says which to react to. |
| **Condition Met** | Its condition becomes true. It can happen again only after the condition has been false. |
| **Timer** | Every **Interval** seconds, after a **First Delay** |
| **Lua Signal** | A script sends a signal with this name |

**Entities** also have:

| Event | When it happens |
|---|---|
| **Collide** | Something touches it, or walks into it if it's a trigger |
| **Change Sector**, **Grounded In Sector** | It enters a sector, or stands on one's floor |
| **Enabled**, **Disabled**, **Destroyed** | The entity is enabled, disabled or destroyed |
| **Target Spotted**, **Target Lost**, **Melee Ready**, **Missile Ready**, **Pain**, **Active**, **Died** | Its **Monster AI** does something |
| **Pathfinder Arrived**, **Blocked**, **Stuck**, **Started Moving**, **Stopped Moving** | Its **Pathfinder** does something |
| **Flipbook Finished** | A flipbook that plays once gets to its end |
| **Model Animation Finished** | A 3D model's clip that plays once gets to its end |
| **Button Click**, **Button Release**, **Button Hover Enter**, **Button Hover Exit** | For UI buttons and toggles |
| **Toggle Set True**, **Toggle Set False** | A UI toggle was turned on or off |

**Sector floors** have **Entity Enter**, **Entity Exit**, **Entity Stays In Sector**, **Entity Grounded** and **Move Finished**.

**Walls and linedefs** have **Entity Collide** and **Entity Crossover**.

### Settings on events

| Setting | What it does |
|---|---|
| **Filter Tags** | Only entities with these tags count |
| **Condition** | It only happens if a variable has a certain value |
| **Chance** | The percentage of times it works |
| **Max Triggers** | How many times it can happen. 0 means no limit. |

## Every dispatch

| Group | Dispatches |
|---|---|
| **Sectors** | Door, Lift, Raise Stairs, Move to Height, Move floor to ceiling, Move ceiling to floor, Stop Movement, Set Light, Light Effect, Set Texture, Teleport Entities Inside |
| **Walls and linedefs** | Set Color, Set Texture, Set Collision, Enable / Disable Linedef, Teleport Entity |
| **Entities** | Enable, Disable, Destroy, Teleport, Move To, Change Velocity, Add / Remove Tag, Enable / Disable Component, Set Sprite, Play Flipbook, Stop Flipbook, Play Model Animation, Stop Model Animation, Change Component Field, Pathfinder, Monster AI |
| **UI** | Set UI Text, Show Message |
| **Effects and spawning** | Spawn Prefab, Emit Particles, Play Sound, Music, Noise Alert |
| **The game** | Load Level, Save Game, Load Game, Clear Saved States, Pause Game, Resume Game, Quit Game |
| **Logic** | Set Variable, Relay, Reset Events, Call Function, Call Lua Function |

A few need explaining:

- **Change Component Field** changes almost any setting on a component while the game runs, such as a camera's **FOV**: set it,
  or add, subtract, multiply or divide. **Channels** picks which parts of a position or colour change. **Over Time** changes it
  gradually, at the **Speed** you set, and **Revert** changes it back afterwards.
- **Move to Height** moves a floor or ceiling anywhere. Its **Move Finished** event tells you when it arrives.
- **Raise Stairs** turns a row of sectors into stairs, one step at a time.
- **Noise Alert** wakes enemies, as a gunshot does.
- **Relay** runs other dispatches and does nothing else. It's useful for starting several things from one place.
- **Reset Events** lets an event that has used up its **Max Triggers** happen again.

### Settings on dispatches

| Setting | What it does |
|---|---|
| **Name** | What events call it by |
| **Delay** | Seconds to wait first |
| **Cooldown** | Seconds before it can run again |
| **+ Add Next Dispatch** | What to run after it. See [page 9](09-Events-And-Dispatches.md#running-dispatches-in-sequence). |

## Gateways

A gateway is a wall that leads to another wall somewhere else in the level. You can see, walk and shoot through it, so you can
build a hut that's bigger inside than outside, or a corridor that never ends. Monsters can't walk through one yet.

1. In Geometry Mode (**G**), right-click a wall and open **Gateway** in the inspector.
2. Next to **Leads To**, click **Pick**, then click the other wall on the map.
3. Tick **Two-way** if the other wall should lead back.

The **Gateway Showcase** level has examples of each kind.

## Linedefs

A linedef is an invisible line on the map. Things can walk over it, and it can have events, so it's a good trigger for a doorway. In Geometry
Mode, press **G** again to turn on **Linedef Mode**, then draw one.

- **Blocks Pathfinders** keeps monsters on one side of it.
- **Collision Filter** makes it solid for some things. By default it blocks only entities with the tags you list, and it starts with none.
- **Blocks Rays** stops scripts' raycasts and line of sight.

Walls have a **Collision Filter** too, which starts by blocking everything.

## Light

Every sector has a light level of its own, which lights all of it evenly. The **Light Effect** dispatch makes a sector flicker, pulse
or strobe.

For a lamp, a torch or a flashlight, add a **Light** component to an entity. It lights whatever is around it, in any colour:

1. Lower the sector's light, or you won't see much difference.
2. Select the lamp's entity, press **Add Component** and pick **Light**.
3. Change **Range** until it covers the area you want. For a cone instead, set **Type** to **Spot**.
4. Tick **Cast Shadows** if things should block it. That costs more, so use it for the lamps that matter.

See [Light](../Light.md).

## Materials

A material adds surface effects to a texture, such as a colour tint, bumps, highlights, glowing areas or depth. You can use one
anywhere you would use a texture.

1. Right-click a picture in the Asset Browser and choose **Create Material**.
2. Change its settings, and press **Ctrl + S**.
3. Drag the new `.mat` file onto a wall, floor or sprite.

Bumps and highlights only show where a **Light** component shines. See [Material](../Material.md).

## 3D models

Drag a `.glb` file into the level to place a model. To make it move, right-click the file and choose **Create Model Animation**, then add
a **Model Animation** component to the entity. For scenery the player can walk on and through, add a **Collider** with its type set
to **Mesh**. See [Model](../Model.md) and [Model Animation](../ModelAnimation.md).

## Third person

On the player's **Player Controller**, set **View** to **3rd Person**. The camera then follows behind the player, who needs a
sprite or a model to be seen. See [Third person](../PlayerController.md#third-person).

## Automap

**Tab** shows the parts of the level the player has seen, and the arrow keys move the view. **Project Settings > Automap** has its keys, colours and what it
shows.

## Sound

**World Settings > Listener Settings** decides how sounds fade with distance. The kit's levels set **One-Shot Reference Distance**
to 160 and **One-Shot Max Distance** to 1400, so copy those if you start from an empty level.

For a sound that never stops, such as a machine's hum, put an **Audio Source** on an entity and tick **Looping**.
See [Audio Source](../AudioSource.md).

## Shaders

A **post shader** changes the finished picture before the HUD is drawn on it. The kit has three, in the `Shaders` folder: the Stealth Worm's
shimmer, the grey of Invulnerability, and the shimmering weapon of Partial Invisibility.

The Stealth Worm's fuzz shader runs on every level and might slow the game down.
[Troubleshooting](17-Troubleshooting.md#playing-the-level) says how to turn it off.

An object's **Shader Mask** number, under **Information**, lets a shader affect only that object. With **Draw Only To Mask** ticked, the object isn't
drawn at all, and only the shader decides what shows there. That's how the Stealth Worm works.

To make one, right-click in the Asset Browser and choose **Create > Shaders > Fragment (Post) Shader**. See [Shaders](../Shaders.md) and the
[Shader Examples](../ShaderExamples.md).

## Scripts

Scripts can do what dispatches can't. They're written in Luau, a kind of Lua. Start with
[Getting Started with Scripting](../GettingStarted.md).

The kit's scripts are good to learn from, because each one does a single job and explains itself at the top:

| To learn about | Read |
|---|---|
| A short, complete script | `Scripts/Level Logic/Teleporter.lua` |
| Rays and damage | `Scripts/Weapons/Attacks.lua` |
| Classes | `Scripts/Enemies/Monsters/Imp.lua`, then `Monster.lua` beside it |
| Moving things | `Scripts/Combat/Projectile.lua` |
| Hurting everything in an area | `Scripts/Combat/Explosion.lua` |
| Changing a sector | `Scripts/World/Crusher.lua` |

If you'd rather not type code, a [**Visual Script**](../VisualScripting.md) (**Create > Scripts > Visual Script**) does the same with blocks you connect.

A script's `public` values show up in the inspector, also [lists and dictionaries](../Script.md#lists-and-dictionaries).
In a Visual Script, pick **List** or **Dictionary** as a variable's type; the blocks for them are in the palette.

**Call Lua Function** runs a script's function from an event, and `Game.Signal` sets off **Lua Signal** events from a
script.

## Read more

The reference pages describe every setting: [Sector](../Sector.md), [Wall](../Wall.md), [Transform](../Transform.md),
[Collider](../Collider.md), [Rigidbody](../Rigidbody.md), [Monster AI](../MonsterAI.md), [Pathfinder](../Pathfinder.md),
[Particle Emitter](../ParticleEmitter.md) and [Rendering Settings](../RenderingSettings.md).

---

Next: [Troubleshooting](17-Troubleshooting.md)
