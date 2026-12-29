# Post Shaders

> **⚠ Advanced feature.** Read [Shaders](Shaders.md) first: it covers making a shader, previewing
> it, turning it on and exporting.

A post shader is a `.glsl` file with a `void main()`. It runs **once for every pixel** of the
picture after the world (walls, floors, sprites, models, sky) is drawn and before the HUD goes on
top. For each pixel it reads whatever it wants from the picture and writes one colour.

```glsl
uniform float strength = 1.0;

void main() {
    vec3 color = texture(uScene, vUV).rgb;                  // the pixel as drawn
    float grey = dot(color, vec3(0.299, 0.587, 0.114));     // its brightness
    FragColor = vec4(mix(color, vec3(grey), strength), 1.0); // grey, by `strength`
}
```

- [What the engine gives you](#what-the-engine-gives-you)
- [Helper functions](#helper-functions)
- [Your own values](#your-own-values)
- [Coordinates](#coordinates)
- [Depth](#depth)
- [Several post shaders: the stack](#several-post-shaders-the-stack)
- [The UI](#the-ui)
- [Shader Mask](#shader-mask)

---

## What the engine gives you

The engine puts these in front of your file. Don't declare them again: that's an error.

| Name | Type | What it is |
|---|---|---|
| `vUV` | `vec2` (in) | This pixel's place on screen, from `(0, 0)` at the **bottom left** to `(1, 1)` at the top right. |
| `FragColor` | `vec4` (out) | Write the pixel's colour here: red, green, blue, alpha, each 0 to 1. **Every** way through `main()` must set it. |
| `uScene` | `sampler2D` | The picture so far. With several post shaders, it's the picture the one before made. |
| `uDepth` | `sampler2D` | The depth buffer: how far away each pixel's surface is. [View models](Camera.md#view-models) aren't in it. Read it with the [helpers](#helper-functions). |
| `uMask` | `sampler2D` | The [Shader Mask](#shader-mask). Read it with `SurfaceMask(uv)`. |
| `uResolution` | `vec2` | The picture's size in pixels. `1.0 / uResolution` is one pixel in `vUV` units. |
| `uTime` | `float` | Seconds of game time ([`GameTime.time`](GameTime.md)). It follows `timeScale`, so it stops while the game is paused. In the editor's Scene view it's real seconds. |
| `uDeltaTime` | `float` | Seconds since the last frame (`GameTime.deltaTime`; real seconds in the Scene view). |
| `uCameraPosition` | `vec3` | Where the camera is in the world. |
| `uCameraForward` | `vec3` | The way the camera looks (length 1). |
| `uFov` | `float` | The camera's vertical field of view, in degrees. |
| `uView` | `mat4` | World to camera space. |
| `uProjection` | `mat4` | Camera space to the screen. |
| `uInverseView` | `mat4` | Camera space back to the world. |
| `uInverseProjection` | `mat4` | The screen back to camera space. |

GLSL's own `gl_FragCoord.xy` works too: the pixel's position in pixels, with `(0.5, 0.5)` at the
bottom left.

### Reading the picture

`texture(uScene, place)` reads a colour out of the picture at `place`, a `vec2` from 0 to 1 like
`vUV`. It gives a `vec4`. Use `.rgb` for the colour alone, or `.r`, `.g`, `.b` for one channel.

```glsl
texture(uScene, vUV)                          // the pixel under this one
texture(uScene, vUV + vec2(0.01, 0.0))        // a little to the right: shifts, blurs
texture(uScene, vUV * 0.5 + 0.25)             // zoomed in 2x on the middle
texture(uScene, vUV + vec2(1.0, 0.0) / uResolution) // exactly one pixel to the right
```

Reading between pixels blends the neighbours (linear filtering). To read one exact pixel, use
`texelFetch(uScene, ivec2(gl_FragCoord.xy), 0)` with whole-number pixel positions.

Reading outside 0..1 gives the colour at the nearest edge.

---

## Helper functions

| Function | Gives |
|---|---|
| `float SceneDepth(vec2 uv)` | The raw depth buffer value at `uv`. **1 is nearest, 0 is farthest.** The sky is 0. |
| `float LinearDepth(vec2 uv)` | How far the surface at `uv` is in front of the camera, in world units. |
| `vec3 ViewPosition(vec2 uv)` | The surface at `uv` in camera space (the camera looks down `-z`). |
| `vec3 WorldPosition(vec2 uv)` | The surface at `uv` in the world. `.y` is its height. |
| `int SurfaceMask(vec2 uv)` | The [Shader Mask](#shader-mask) number (0 to 255) of what's drawn at `uv`. |

Use the depth helpers on world pixels only. Where `SceneDepth(uv)` is `0.0` there's sky, which has
no distance. See [Depth](#depth).

---

## Your own values

Declare them at the top of the file, outside every function:

```glsl
uniform float strength = 1.0;
uniform int mask = 7;
uniform bool pulse = true;
uniform vec2 offset = vec2(0.002, 0.0);
uniform vec3 tint = vec3(1.0, 0.2, 0.2);
uniform vec4 fadeColor = vec4(0.0, 0.0, 0.0, 1.0);
uniform float a = 1.0, b = 2.0;   // several in one line is fine
```

- **Types:** `float`, `int`, `bool`, `vec2`, `vec3`, `vec4`, and `sampler2D` for a [texture](#textures).
  Nothing else: no `mat4`, no arrays (`float x[4]`), no structs and no uniform blocks (`uniform Data { ... }`).
- **Starting values:** what's after `=`, written out plainly: `1.0`, `-3`, `true`,
  `vec3(1.0, 0.5, 0.0)`, or `vec3(0.5)` for all three the same. No sums and no other names. Without
  `=`, a value starts at `0` / `false`.
- **Names:** any name that isn't one of the engine's own (see the table above) and isn't used
  twice.

Lua changes them while the game runs with [`Renderer.SetShaderParam`](Renderer.md#setshaderparam):

```lua
Renderer.SetShaderParam(effect, "strength", 0.5)
Renderer.SetShaderParam(effect, "tint", Vector3(0.2, 1.0, 0.2))
Renderer.SetShaderParam(effect, "pulse", false)
```

| Lua value | Goes to |
|---|---|
| a number | `float`, or `int` (the whole-number part: `2.7` gives `2`) |
| `true` / `false` | `bool` |
| `Vector2`, `Vector3`, `Vector4` | `vec2`, `vec3`, `vec4` |

A value set from Lua stays until the level ends, whether or not the shader is on at the time. So
you can set values first and turn the shader on afterwards. When a level starts, every value is
back to its starting value.

All of these are ordinary GLSL *uniforms*: one value for the whole picture, the same for every
pixel during a frame. The engine sets them before each frame, the built-in ones and yours.

### Textures

A post shader can read up to **8** images from `Assets`: a noise pattern, a colour palette, a dirt overlay. Declare each
as a `sampler2D`, with the image it starts with in quotes:

```glsl
uniform sampler2D noise = "Textures/Noise.png";

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    float grain = texture(noise, vUV).r;
    FragColor = vec4(color * mix(0.8, 1.0, grain), 1.0);
}
```

- `texture(noise, uv)` reads it at `0..1`, with `(0, 0)` at the bottom left. `texelFetch(noise, ivec2(x, y), 0)` reads one pixel.
- Pixels are read exactly, without blending, and past the edge you get the edge's colour.
- To repeat the image, use `fract`: `texture(noise, fract(vUV * 4.0))`.
- Without a picture it reads black.
- From Lua, pass a path: `Renderer.SetShaderParam(effect, "noise", "Textures/Other.png")`.

---

## Coordinates

- `vUV` goes from `(0, 0)` at the **bottom left** to `(1, 1)` at the top right. Up is `+y`, as in
  maths, and the opposite of most image editors.
- The picture usually isn't square. To make something round (a circle, a vignette), correct for
  that: `vec2 p = (vUV - 0.5) * vec2(uResolution.x / uResolution.y, 1.0);`
- `uResolution` is the size of the view: the game window in Play and in an exported game, the
  panel in the editor.
- The same file draws the same way on OpenGL and Vulkan. The engine flips Vulkan's picture for you
  (see [OpenGL and Vulkan](Shaders.md#opengl-and-vulkan)).

---

## Depth

The world is drawn with *reverse Z*: in the depth buffer, **1 is right at the camera and 0 is
infinitely far**. The sky is drawn at 0. The helpers turn this into distances:

```glsl
float depth = SceneDepth(vUV);
if (depth <= 0.0) {
    // sky: no surface here
} else {
    float distance = LinearDepth(vUV);        // world units in front of the camera
    vec3 world = WorldPosition(vUV);          // where that surface is
}
```

Distance-based effects such as fog, depth of field and outlines all start from this. See the
[examples](ShaderExamples.md).

---

## Several post shaders: the stack

The post shaders that are on form a list, the **stack**:

1. The world is drawn into a picture.
2. The first shader reads that picture (`uScene`) and writes a new one.
3. The second reads the first one's picture, and so on.
4. The last one's picture goes on screen, and the HUD is drawn over it.

Order matters: a blur and then a tint isn't quite the same as a tint and then a blur. In Project
Settings the top row runs first. `Renderer.AddPostShader` puts a shader at the end (or moves it
to the end if it's already on).

`uDepth` and the mask are the same for every shader in the stack: they describe the world, not the
picture the shader before made.

---

## The UI

The HUD is drawn **after** the post shaders, so normally they don't touch it: a greyscale shader
leaves the health bar in colour.

To include a UI entity, tick **Affected by Post Shaders** in its inspector. It's then drawn with the
world, before the post shaders, so they change it too. The FPS kit does this for the weapon in your
hands (the Weapon View and Action View): Invulnerability turns the gun grey as well, but not the
status bar.

A ticked UI entity is always **under** every unticked one, whatever their
[Draw Order](UISprite.md). Draw Order still sorts ticked entities among themselves.

---

## Shader Mask

The Shader Mask lets a post shader change **only some objects**. Every wall, floor (layer) and
entity has one:

- In the inspector: **Information > Shader Mask**, a number from 0 to 255. 0 means none.
- In Lua: `.shaderMask` on an [Entity](Entity.md), a [Wall](Wall.md) or a floor (`sector:GetFloor(1)`).

While a post shader that calls `SurfaceMask` is on, the engine also draws a hidden picture: for every
pixel, the Shader Mask of whatever is in front there. `SurfaceMask(uv)` reads it:

```glsl
uniform int mask = 5;

void main() {
    vec4 scene = texture(uScene, vUV);
    if (SurfaceMask(vUV) == mask)
        FragColor = vec4(scene.rgb * vec3(1.5, 0.6, 0.6), 1.0);   // only those objects: redder
    else
        FragColor = scene;
}
```

- The number is a label, not an amount. Pick one per effect: say 7 for "fuzzy", 3 for "glows".
- Sprites, models and walls write their mask only where they're actually drawn. A sprite's
  see-through pixels don't count, so the mask has the sprite's real shape.
- A UI entity writes its mask only when it has **Affected by Post Shaders** ticked.
- The sky and anything with mask 0 read as `0`.

### Draw Only To Mask

Next to Shader Mask is the **Draw Only To Mask** checkbox (`.maskOnly` in Lua). With it ticked
the object **isn't drawn at all**. Only its shape goes into the mask, and the picture shows what's
behind it. A post shader can then draw the object from the background: a see-through shimmer, a
heat haze, a cloaked enemy. The FPS kit's Stealth Worm (Doom's spectre) is made this way with
`Fuzz.glsl`.

> **Careful:** a Draw Only To Mask object is **invisible** while no post shader draws its mask.
> If you remove the shader, those objects vanish from the game. The editor's Scene view shows them
> faded so you can still find and select them.

### Changing it while playing

```lua
-- Make this entity glow while it's selected by the player.
entity.shaderMask = 3

-- A cloak: the entity turns into a shimmer for 5 seconds.
entity.shaderMask = 7
entity.maskOnly = true
Invoke(function() entity.maskOnly = false end, 5)
```

See [Shader Examples](ShaderExamples.md#mask-effects) for outline, highlight and heat haze shaders.
