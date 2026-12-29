# Renderer

The `Renderer` table switches drawing features on and off and controls [shaders](Shaders.md):
the post shaders that run over the finished picture, and the vertex shader that moves the world's
corners.

```lua
public Shader nightVision = nil
local nightVisionOn = false

function Update()
    if Input.GetKeyDown(Key.N) then
        nightVisionOn = not nightVisionOn
        if nightVisionOn then Renderer.AddPostShader(nightVision)
        else Renderer.RemovePostShader(nightVision) end
    end
end
```

| Function | Returns | |
|---|---|---|
| [`AddPostShader(shader)`](#addpostshader) | | Runs a post shader after the ones already on. |
| [`RemovePostShader(shader)`](#removepostshader) | | Stops a post shader. |
| [`SetPostShader(shader)`](#setpostshader) | | Stops every post shader and runs only this one. |
| [`ClearPostShaders()`](#clearpostshaders) | | Stops every post shader. |
| [`SetVertexShader(shader)`](#setvertexshader) | | Runs this vertex shader instead of the current one; `nil` turns it off. |
| [`GetVertexShader()`](#getvertexshader) | string or nil | The vertex shader running now. |
| [`SetShaderParam(shader, name, value)`](#setshaderparam) | | Sets one of a shader's own `uniform` values. |
| [`SetFullbright(enabled)`](#setfullbright) | | Draws every sector at full light. |

## The shader argument

Every shader function takes a `shader`. It can be:

- the value of a **`Shader` field** on the script: `public Shader effect = nil`, with the `.glsl`
  dragged onto it in the inspector. This is the usual way: the path isn't written in the script.
- a **path inside `Assets`**, with the extension: `"Shaders/Glow.glsl"`. Paths use `/`.

An empty `Shader` field is `nil`. Passing `nil` does nothing (`SetPostShader(nil)` and
`SetVertexShader(nil)` turn things off, see below), so a script with an empty field doesn't error.
Anything else that isn't a string writes a warning to the log.

A path that names no file doesn't error either. The renderer writes
`Post shader Shaders/X.glsl: ...` to the console once and draws without it.

## When changes last

Everything here lasts **until the level ends**. Each new level starts with the project's defaults
from **Project Settings > Default Assets** (**Post Shaders** and **Vertex Shader**), and every
shader value back to the starting value in its file. To keep an effect across levels, turn it on
again in `Start` of a script in the new level (or in [`OnLevelLoaded`](CallbackFunctions.md#onlevelloaded)
for an entity that's carried over).

---

## AddPostShader

```lua
Renderer.AddPostShader(shader)
```

Runs this post shader **after** the ones already on, so it works on the picture they made. If it's
already on, it moves to the end instead of running twice.

Passing a vertex shader here (a file with `Vertex()` instead of `main()`) gives an error in the
console, and the picture is drawn without it.

---

## RemovePostShader

```lua
Renderer.RemovePostShader(shader)
```

Stops this post shader wherever it is in the list. Nothing happens if it isn't on. Values set with
`SetShaderParam` are kept for when it's added again.

---

## SetPostShader

```lua
Renderer.SetPostShader(shader)
```

Stops every post shader, the project's defaults too, and runs only this one. `SetPostShader(nil)`
does the same as `ClearPostShaders()`.

---

## ClearPostShaders

```lua
Renderer.ClearPostShaders()
```

Stops every post shader, including the project's defaults, until the level ends.

---

## SetVertexShader

```lua
Renderer.SetVertexShader(shader)
```

Runs this [vertex shader](VertexShaders.md) (a `.glsl` with a `Vertex(inout VertexData v)` function)
instead of the one running now. Only one runs at a time. `Renderer.SetVertexShader(nil)` turns it
off, so the world draws as it is.

Passing a post shader here (a file with `main()`) gives an error in the console and draws without
a vertex shader.

---

## GetVertexShader

```lua
Renderer.GetVertexShader()   -- string or nil
```

The vertex shader running now, as a path inside `Assets` (`"Shaders/Water.glsl"`), or `nil` if
none is.

```lua
-- Remember the current one, use another for a while, then put it back.
local previous = Renderer.GetVertexShader()
Renderer.SetVertexShader(drunk)
Invoke(function() Renderer.SetVertexShader(previous) end, 10)
```

---

## SetShaderParam

```lua
Renderer.SetShaderParam(shader, name, value)
```

| Parameter | Type | |
|---|---|---|
| `shader` | Shader field or string | The shader. Post and vertex shaders both work. |
| `name` | string | The `uniform`'s name in the file, as written. Names are case-sensitive. |
| `value` | number, boolean, `Vector2`, `Vector3`, `Vector4` or string | The new value. A string is an image's path, for a texture. |

Sets one of the shader's **own** values, the `uniform` lines at the top of its file:

```glsl
uniform float strength = 1.0;
uniform vec3 tint = vec3(1.0, 0.0, 0.0);
```

```lua
Renderer.SetShaderParam(effect, "strength", 0.5)
Renderer.SetShaderParam(effect, "tint", Vector3(0, 1, 0))
```

| Lua value | `uniform` type |
|---|---|
| number | `float`, or `int` (the whole-number part) |
| `true` / `false` | `bool` |
| `Vector2` / `Vector3` / `Vector4` | `vec2` / `vec3` / `vec4` |
| string, an image's path in `Assets` | `sampler2D` (post shaders only). `""` is no picture, which reads black. |

- The value holds until the level ends, **whether or not the shader is on**. Set values before
  `AddPostShader` and it starts with them.
- A name the file doesn't have is ignored.
- The engine's built-in values (`uTime`, `uResolution` ...) can't be set: the engine sets them
  every frame.
- Calling it every frame is fine. That's how you animate a value from Lua (a fade, a pulse).

```lua
-- Fade a shader in over one second.
local fade = 0

function Update()
    fade = math.min(fade + GameTime.deltaTime, 1)
    Renderer.SetShaderParam(effect, "strength", fade)
end
```

---

## SetFullbright

```lua
Renderer.SetFullbright(enabled)
```

`true` draws every sector at full light, with no distance darkening or wall shading. It's the same as
the Scene view's **Toggle Fullbright** (**L**). It turns off when the play session ends.

---

## See also

- [Shaders](Shaders.md): making, previewing and exporting shaders.
- [Post Shaders](PostShaders.md) and [Vertex Shaders](VertexShaders.md): what a shader file can use.
- [Shader Examples](ShaderExamples.md): shaders to copy.
- [Lua scripts that drive shaders](../scripts/19_shaders.md): damage flash, underwater, night vision and more.
- `.shaderMask` and `.maskOnly` on [Entity](Entity.md), [Wall](Wall.md) and floors, and
  `.state` (Object State) on the same, are read by shaders.
