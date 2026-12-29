# Shaders

> **⚠ Advanced feature.** Shaders are small programs that run on the graphics card, written in
> **GLSL**, a C-like language. You don't need them to make a game in Tilky: everything else works
> without them. Expect some trial and error. A mistake can give a black or strange picture, a
> slow game on weaker graphics cards, or an export that refuses to finish until it's fixed. If
> you've never written GLSL, start from one of the [examples](ShaderExamples.md) and change one
> number at a time.

A **Shader** is a `.glsl` file anywhere under `Assets`. There are two kinds, and the engine tells
them apart by what's in the file:

| Kind | Defines | What it changes | How many at once |
|---|---|---|---|
| [**Post shader**](PostShaders.md) (fragment shader) | `void main()` | The finished picture, pixel by pixel, after the world is drawn and before the HUD: colour changes, blur, fog, screen effects. | Any number, run one after another (the *stack*). |
| [**Vertex shader**](VertexShaders.md) | `void Vertex(inout VertexData v)` | Where the corners of walls, floors, ceilings, sprites and models are drawn: waves, wobble, PS1-style jitter. | One. |

Neither kind changes the game itself. Collision, rays, picking in the editor and what monsters see
all use the real level. A shader only changes how the level **looks**.

On this page:

- [Make a shader](#make-a-shader)
- [See it in the editor](#see-it-in-the-editor)
- [Put it in the game](#put-it-in-the-game)
- [Control it from Lua](#control-it-from-lua)
- [Exporting](#exporting)
- [OpenGL and Vulkan](#opengl-and-vulkan)
- [Speed](#speed)
- [What shaders can't do](#what-shaders-cant-do)
- [Troubleshooting](#troubleshooting)

Further pages: [Post Shaders](PostShaders.md) (the full reference), [Vertex Shaders](VertexShaders.md),
[Shader Examples](ShaderExamples.md) and [Renderer](Renderer.md) (the Lua functions).

---

## Make a shader

In the Asset Browser, right-click and choose **Create > Shaders**, then:

- **Fragment (Post) Shader** for a post shader, or
- **Vertex Shader** for a vertex shader.

The new file isn't empty. Its comments list everything the engine gives you (the built-in values and
helper functions), and it holds a small working shader to start from. The Asset Browser shows post
shaders with a purple tile tagged `fragment` and vertex shaders with a teal tile tagged `vertex`.

Double-click the file to open it in the editor's code editor. The file holds **only your own code**:
no `#version` line and no declarations of the built-in values. The engine adds those in front of
your code each time it compiles it, so error messages still give your own line numbers.

A post shader at its smallest:

```glsl
void main() {
    FragColor = texture(uScene, vUV);   // every pixel as it was: changes nothing
}
```

### Your own values

Any `uniform` you declare at the top of the file is a value you can change from Lua while the
game runs. Give it a starting value with `=`:

```glsl
uniform float strength = 1.0;
uniform vec3 tint = vec3(1.0, 0.5, 0.2);
uniform bool flip = false;
```

The types are `float`, `int`, `bool`, `vec2`, `vec3` and `vec4`, and in a post shader also `sampler2D` for a
[texture](PostShaders.md#textures). Without `= value`, a value starts
at `0` (or `false`). See [Your own values](PostShaders.md#your-own-values) for the rules.

### The code editor helps

The code editor knows GLSL and the engine's names:

- **Autocomplete** for GLSL functions (`mix`, `smoothstep`, `texture` ...), the engine's built-in
  values and helpers, and your own uniforms, functions and variables. **Ctrl+Space** opens it.
  Type `#` at the start of a line for the preprocessor directives.
- **Parameter hints** when you type `(` after a function.
- **Hover** over a name to see its signature and what it does.
- **Live errors**: about half a second after you stop typing, the shader is compiled. Errors get
  a red marker on their line, and the status bar shows how many there are. Click it to open the
  **Problems** panel with every error in full. Click an error there to jump to its line.

### Saving reloads it

Save the file (Ctrl+S) and every view using the shader recompiles it straight away, whether the
game is running or not. If the new version doesn't compile, the **last working version keeps
running** and the error goes to the console. Editing the file in another program works too: the
editor notices the change within half a second.

---

## See it in the editor

The Scene view has its own shader preview, so you can see an effect while you build the level.
It's in the **More** menu (the **⋯** button) on the Scene view's toolbar:

- **Post Shader Preview**: **None**, **Project Default** (the project's default post shaders, see
  below) or any single post shader in the project.
- **Vertex Shader Preview**: the same for vertex shaders.

You can also **drag a `.glsl` file from the Asset Browser onto either dropdown**. It goes to the
right one by its kind.

The preview is only for the Scene view. It doesn't change what the game runs. **Play** starts with
the project's defaults, the same as an exported game, and scripts change things from there. In the
preview a shader's own values are at the starting values from its file.

In the Scene view `uTime` counts real seconds, so animated shaders move while you edit.

---

## Put it in the game

There are two ways to turn a shader on, and you can use both.

### For every level: Project Settings

**Project Settings > Default Assets**:

- **Post Shaders** is a list. **Add Post Shader** adds a row; drag a `.glsl` from the Asset
  Browser into it. The top one runs first, and each one after works on the picture the one before
  made. Use the arrows to change the order.
- **Vertex Shader** holds one vertex shader, or nothing.

Every level starts with these, in the editor's Play and in the exported game.

### While playing: Lua

A script turns shaders on and off and changes their values. Give the script a `Shader` field and
drag the `.glsl` onto it in the inspector:

```lua
public Shader underwater = nil

function OnSectorChange(sector)
    if sector ~= nil and sector:HasTag("water") then
        Renderer.AddPostShader(underwater)
    else
        Renderer.RemovePostShader(underwater)
    end
end
```

What a script changes lasts **until the level ends**. Every new level starts again with the
Project Settings defaults, and every shader's values go back to their starting values.

---

## Control it from Lua

All shader functions are in the [`Renderer`](Renderer.md) table:

| Function | Does |
|---|---|
| `Renderer.AddPostShader(shader)` | Runs the shader after the ones already on. |
| `Renderer.RemovePostShader(shader)` | Stops it. |
| `Renderer.SetPostShader(shader)` | Stops all of them and runs only this one. |
| `Renderer.ClearPostShaders()` | Stops all of them. |
| `Renderer.SetVertexShader(shader)` | Runs this vertex shader instead of the current one. `nil` turns it off. |
| `Renderer.GetVertexShader()` | The vertex shader running now, or `nil`. |
| `Renderer.SetShaderParam(shader, name, value)` | Sets one of the shader's own `uniform` values. |

`shader` is the value of a `Shader` field, or a path inside `Assets` such as
`"Shaders/Glow.glsl"`. See [Renderer](Renderer.md) for every detail, and
[Lua scripts that drive shaders](../scripts/19_shaders.md) for whole scripts.

Shaders can also read things you set on objects:

- The **Shader Mask** (a number from 0 to 255 under **Information** in the inspector, on walls,
  floors and entities, or `.shaderMask` in Lua) lets a post shader change only the pixels of
  certain objects. See [Shader Mask](PostShaders.md#shader-mask).
- The **Object State** (`.state` in Lua) of a wall, floor or entity reaches the vertex shader as
  `v.state`, so a vertex shader can move only certain floors. See [VertexShaders](VertexShaders.md#object-state).

---

## Exporting

When you export, every shader in the project is compiled first, the same way the game will
compile it. **A shader with an error stops the export**, and the export window lists the file and
line. This includes shaders the game never turns on, since the exporter can't know which ones a
script will use. Fix the shader, or delete the file if it isn't used.

For a game exported with the **Vulkan** renderer, the exporter also compiles each shader to
Vulkan's format ahead of time (a `.glsl.tspv` file next to it in the game's data), so the game
doesn't have to compile it while loading.

The `.glsl` files go into the game's encrypted data file like every other asset.

---

## OpenGL and Vulkan

Shaders are written once, in OpenGL's GLSL (version 4.30), and run on both renderers. On Vulkan
the engine translates them for you. It also flips the picture's rows, so `vUV`, `gl_FragCoord`,
`texture()` and `texelFetch()` mean the same thing on both.

Things to know:

- Test on the renderer your game ships with. The editor draws with the project's renderer
  (**Project > Switch Renderer**), and the export window asks which one the game uses. The translation is
  good, but if something only breaks on Vulkan, the editor's live check won't catch it. The export
  then stops with `Vulkan couldn't compile it: ...`.
- The [Shader Mask](PostShaders.md#shader-mask) needs a graphics card feature (*independent
  blend*) on Vulkan. Almost every desktop card has it. Without it, `SurfaceMask` gives `0`
  everywhere and the log has a warning.

---

## Speed

A post shader runs **once for every pixel on screen, every frame**. At 1920 × 1080 that's two
million times a frame. A vertex shader runs once for every corner of everything in view, which is
far fewer.

- A post stack with nothing in it costs nothing. The first post shader makes the engine draw the
  world into a picture first, which costs a little on its own.
- Each `texture()` call reads memory. A blur that reads 25 neighbours costs about 25 times as
  much as reading one pixel. Keep loops short.
- Leave early when a pixel doesn't need work, as the kit's `Fuzz.glsl` does with
  `if (SurfaceMask(vUV) != mask)`.
- Turn a shader off with `RemovePostShader` rather than setting its strength to `0`. A shader in
  the stack still runs for every pixel, even when it changes nothing.
- Using `SurfaceMask` anywhere makes the engine draw the shader mask, but only while a shader that
  calls it is on.

---

## What shaders can't do

- **No textures in a vertex shader.** A post shader can read up to 8 images of yours, see
  [Textures](PostShaders.md#textures).
- **No arrays, structs or uniform blocks as your own values.** Only `float`, `int`, `bool`,
  `vec2`, `vec3`, `vec4`, and `sampler2D` in a post shader. Inside your functions you can use all of GLSL.
- **One vertex shader at a time.**
- **No new geometry.** A vertex shader moves corners that exist. A wall is four corners, so it
  can't ripple in the middle.
- **The game doesn't see it.** Collision, rays, line of sight and picking use the real places.
- **The HUD is drawn after the post shaders**, except UI entities with **Affected by Post
  Shaders** ticked. See [The UI](PostShaders.md#the-ui).

---

## Troubleshooting

| Problem | Likely cause |
|---|---|
| The whole picture is black. | `FragColor` isn't set on every path through `main()`. Start from `FragColor = texture(uScene, vUV);` and change from there. |
| Nothing changes in Play. | The shader isn't in **Project Settings > Default Assets**, and no script added it. The Scene view preview doesn't count for Play. |
| Nothing changes in the Scene view. | The **Post Shader Preview** is on **None**. |
| `'uTime' is one of the engine's own names` | You declared a built-in value again. Delete the line: the engine declares it for you. |
| `your own values can be float, int, bool, vec2, vec3 ...` | A `uniform` of another type, such as `mat4`, or a `sampler2D` in a vertex shader. |
| `a starting value must be written out plainly` | `= value` must be a plain number or `vec3(1.0, 0.5, 0.0)`: no maths and no other names. |
| `Write it as: void Vertex(inout VertexData v)` | A vertex shader's function has another shape. |
| `SetShaderParam` does nothing. | The name doesn't match the `uniform` in the file (names are case-sensitive), or the shader isn't on. A value set while it's off is kept for when it's turned on. |
| An object with **Draw Only To Mask** is invisible. | That's what it does: only a post shader that reads its mask number draws it. The Scene view shows it faded so you can find it. |
| The effect looks different on another computer. | Graphics cards differ in tiny ways. Avoid comparing floats with `==`, and avoid huge numbers in `sin()`. |
| The game got slow. | See [Speed](#speed). |
