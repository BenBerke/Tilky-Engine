# Tilky Wiki

Reference pages for everything you can place in a level and everything a Lua script can touch.

## Start here

- [Make a Doom-Style Game](guide/README.md) is a beginner's guide, with no programming. It goes from
  creating a project in the launcher to a level with doors and lifts, and on to exporting a game.
- [The Extras](extras/README.md): optional prefabs for the Classic FPS Kit, including NPC dialogue, shops, arenas, keypads and a
  modern player. No programming required.
- [Getting Started with Scripting](GettingStarted.md) walks you from an empty project to a working
  script, step by step.
- [Visual Scripting](VisualScripting.md): scripts made of blocks instead of text, with a page on the
  [blocks](VisualScriptingBlocks.md) and [examples](VisualScriptingExamples.md).
- [Callback Functions](CallbackFunctions.md) lists every function the engine calls on your
  scripts, when it calls it and in what order.
- [Directives](Directives.md): `@editor` / `@export` blocks for code only the editor or only the
  exported game gets, `@define` for named values, and `@tooltip` to explain a field in the inspector.
- [Classes](Classes.md): `class`, `inherits`, `new` and `super`, for objects with fields and
  methods, Java-style.

## World

| Page | What it is |
|---|---|
| [Entity](Entity.md) | Anything placed in a level: the player, an enemy, a pickup, a HUD label. It is a name, tags and a set of components. |
| [Sector](Sector.md) | A room: a 2D shape on the map with floors, ceilings and a light. Sectors can have scripts too. |
| [Wall](Wall.md) | One edge of a sector. It has a texture and a colour, and it can be a solid wall or an opening to the next sector. |
| [Material](Material.md) | A `.mat` file: a picture, its color, bumps, highlights, glow and depth, used anywhere a picture is. |

## Components

Components are what give an entity its behaviour. Add them in the entity inspector with
**Add Component**.

| Page | Inspector name | In short |
|---|---|---|
| [Transform](Transform.md) | Transform | Position, rotation and scale. Nearly every other component needs one. |
| [Sprite](Sprite.md) | Sprite | A flat image in the world: billboards and 4- or 8-direction sprites. |
| [Model](Model.md) | Model | A 3D model file (`.glb`, `.gltf`, `.obj`, ...). |
| [Flipbook](Flipbook.md) | Flipbook | Plays a sprite animation (`.fpk` file) on one of the entity's sprites or UI sprites. |
| [Model Animation](ModelAnimation.md) | Model Animation | Plays the animations inside a 3D model file on one of the entity's models. |
| [Audio Source](AudioSource.md) | Audio Source | Plays a sound from the entity's position. |
| [Script](Script.md) | Custom Script | Attaches a script, written in [Luau](Luau.md). |
| [Player Controller](PlayerController.md) | Player Controller | Built-in first- or third-person movement and mouse look. |
| [Camera](Camera.md) | Camera | Where the game is rendered from. |
| [Collider](Collider.md) | Collider | A collision shape. It can also be a trigger volume. |
| [Rigidbody](Rigidbody.md) | Rigidbody | Velocity and gravity, so physics can move the entity. |
| [Pathfinder](Pathfinder.md) | Pathfinder | Walks the entity to a point or after another entity, Doom style. No baked paths. |
| [Monster AI](MonsterAI.md) | Monster AI | A Doom monster's brain: notices targets by sight and sound, decides when to attack and who to fight. |
| [Particle Emitter](ParticleEmitter.md) | Particle Emitter | Blood, sparks, smoke and splashes: hundreds of small images that aren't entities, and can leave stains. |
| [Light](Light.md) | Light | A lamp or a spotlight: lights the walls, floors, sprites and models around it. |
| [UI Transform](UITransform.md) | UI Transform | Where a UI element sits on screen. |
| [UI Sprite](UISprite.md) | Image | A picture on the HUD. |
| [UI Text](UIText.md) | Text | A text label on the HUD, in any `.ttf`/`.otf` font and size. |
| [UI Button](UIButton.md) | Button | Makes a UI element clickable: events, callbacks and hover/pressed looks. |
| [UI Toggle](UIToggle.md) | Toggle | A button that stays on or off, and can write an event variable. |

## Built-in Lua tables

Every script can use these globals without setting anything up.

| Page | In short |
|---|---|
| [Game](Game.md) | The level as a whole: find entities, find the sector at a point, raycasts. |
| [Input](Input.md) | Keyboard, mouse and the `Cursor` (locked or free). |
| [GameTime](GameTime.md) | `deltaTime`, `timeScale` (slow motion and pause), game time and the real-world clock. |
| [Audio](Audio.md) | `Audio.PlayAt` and `Audio.Play2D`: sounds that play once, without an Audio Source. |
| [Music](Music.md) | `Music`: start, stop, pause and switch the level's music. |
| [UI](UITransform.md#ui-layouts) | `UI.SetLayoutVisible`: show or hide a whole UI layout. |
| [Saving and Loading](SavingAndLoading.md) | `Saving`: values that stay when the game closes (progress, options, checkpoints). |
| [Invoke](Invoke.md) | `Invoke`, `InvokeReal`, `InvokeFrame`, `InvokeRepeating`: call a function later. |
| [Debug](Debug.md) | Print to the in-game console or write to the engine log. |
| [Global](Global.md) | A table shared by every script, for game-wide state that survives level changes. |
| [mathT](mathT.md) | Maths helpers: clamping, interpolation, angles, random numbers, vector maths. |
| [Vector2, Vector3, Vector4](Vector.md) | Positions, directions and colours, with `+ - * /`. |
| [Renderer](Renderer.md) | Post shaders, the vertex shader, shader values and fullbright. |

Besides these, a script also gets `entity` (or `sector` in a sector script) and Lua's standard
`math`, `string`, `table`, `bit32` and `utf8` libraries. `os`, `io` and coroutines are not available.

## More

- [Luau](Luau.md): the scripting language. Types, the script editor's warnings, what scripts can't do.
- [Rendering Settings](RenderingSettings.md): a level's texture filtering, distance fade, wall shading, sky and
  particle limits, shadows, in **World Settings**.
- **Shaders (advanced):** [Shaders](Shaders.md) is the overview: making, previewing, turning on and
  exporting them. Then [Post Shaders](PostShaders.md), [Vertex Shaders](VertexShaders.md) and
  [Shader Examples](ShaderExamples.md).
- [Example scripts](../scripts/README.md) has ready-to-use example scripts: doors, lifts,
  pickups, enemy AI, UI and more.

## Conventions used on every page

- **Axes.** `x` and `z` are the ground plane and `y` is up. A 2D topdown view position is a `Vector2` whose
  `.y` is the world `z`.
- **Units.** Distances are map units. They're the same size as Doom's. The default player is 56 units
  tall with eyes at 41, walks at 292 units per second and runs at 583. A doorway is usually 72 to 128 units tall.
- **Colours.** Wall, floor, ceiling and sprite colours are `Vector4` with channels from `0` to `1`.
  A sector's `light` is a `Vector3` with channels from `0` to `255`.
- **Lists are 1-based**, as usual in Lua.
- **Read-only** in a table means scripts can read the value but not change it.
