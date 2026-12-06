# Vertex Shaders

> **⚠ Advanced feature.** Read [Shaders](Shaders.md) first: it covers making a shader, previewing
> it, turning it on and exporting.

A vertex shader is a `.glsl` file with a `void Vertex(inout VertexData v)` function. The engine
calls it for **every corner** of every wall, floor, ceiling, sprite and model in view, after
working out where the corner is and before drawing it. The function can move the corner, change
its texture place and change its colour.

```glsl
uniform float height = 4.0;

void Vertex(inout VertexData v) {
    // Every floor (not ceilings) bobs up and down, each corner at its own time.
    if (v.kind == VERTEX_FLAT && !v.ceiling)
        v.position.y += sin(uTime * 2.0 + v.position.x * 0.05) * height;
}
```

Only one vertex shader runs at a time: **Project Settings > Default Assets > Vertex Shader**, or
`Renderer.SetVertexShader(shader)` from Lua (`nil` turns it off).

> **It only changes the picture.** Collision, rays, line of sight and picking in the editor all use
> the real places. A floor drawn 30 units lower is still walked on at its real height, so keep the
> moves small, or use them where nobody walks: water, decoration, distant things.

---

## VertexData

`v` holds one corner. Change any of its fields and the corner is drawn that way.

| Field | Type | What it is |
|---|---|---|
| `v.position` | `vec3` | The corner in the world, in map units. `y` is up. Change it to move the corner. |
| `v.normal` | `vec3` | The way the surface faces. Walls and sprites: towards the camera. |
| `v.uv` | `vec2` | Where on the texture. Walls and floors count in texture repeats (`1.0` = one whole texture), sprites go 0..1 (`v.uv.y` is 0 at the top corners, 1 at the bottom), models use their own. Change it to slide or stretch the texture. |
| `v.color` | `vec4` | A tint, with the sector's light already in it (`rgb`), and alpha. Multiply it to darken or colour the corner. The colour is blended smoothly between corners. |
| `v.kind` | `int` | What the corner belongs to: `VERTEX_WALL`, `VERTEX_FLAT` (a floor or ceiling), `VERTEX_SPRITE` or `VERTEX_MODEL`. |
| `v.state` | `int` | The [Object State](#object-state) of the wall, floor or entity it belongs to. Read-only in effect: changing it does nothing. |
| `v.ceiling` | `bool` | `true` when `v.kind == VERTEX_FLAT` and it's a ceiling. |

The engine also declares these. Don't declare them again:

| Name | Type | What it is |
|---|---|---|
| `uTime` | `float` | Seconds of game time ([`GameTime.time`](GameTime.md)). Stops while the game is paused. Real seconds in the editor's Scene view. |
| `uDeltaTime` | `float` | Seconds since the last frame. |
| `uCameraWorldPos` | `vec3` | Where the camera is. |
| `uView`, `uProjection` | `mat4` | The camera's matrices. The engine applies them after your function: you work in world space. |
| `VERTEX_WALL`, `VERTEX_FLAT`, `VERTEX_SPRITE`, `VERTEX_MODEL` | `int` | The values of `v.kind`. |

Your own `uniform` values work the same as in a post shader: `float`, `int`, `bool`, `vec2`,
`vec3`, `vec4` with an optional `= start value`, changed from Lua with `Renderer.SetShaderParam`.
See [Your own values](PostShaders.md#your-own-values).

You can write other functions above `Vertex()` and call them from it.

---

## Only corners move

The engine draws each wall as a few corners and each floor as a few large triangles. Your function
only sees those corners, and everything between them is stretched in a straight line. So:

- A wall can't ripple or bend in the middle. Its four corners move and the wall stays flat.
- A big floor tilts as a whole when its corners move differently.
- Effects that depend on distance from the camera (a curved world, things calm near you) move the
  corners of a large floor by very different amounts, and the floor tilts or folds. They look
  right on small things: sprites, models, small sectors.

Effects that work well:

- **The same move for every corner of a shape**, such as a whole floor bobbing (`v.state` picks
  which floors).
- **Moves based on the corner's own position**, kept small: waves, sway, jitter.
- **Snapping** positions to a grid, for a PS1-style wobble.
- **Texture changes** (`v.uv`) and **colour changes** (`v.color`).

---

## What it applies to

| Is moved | Isn't moved |
|---|---|
| Walls (upper, middle and lower parts) | The sky |
| Floors and ceilings | The HUD and every UI entity |
| Sprites (after they're turned to face the camera) | Collider outlines, gizmos and markers in the editor |
| Models | Gateway frames |

---

## Object State

Every wall, floor (layer) and entity has an **Object State**, a whole number. You set it in the
inspector (**Information**) or with `.state` in Lua, and [events](guide/09-Events-And-Dispatches.md)
can read and change it. The vertex shader gets it as `v.state`, so one shader can treat objects
differently:

```glsl
void Vertex(inout VertexData v) {
    // Floors with Object State 2 are water: they rock gently.
    if (v.kind == VERTEX_FLAT && !v.ceiling && v.state == 2)
        v.position.y += sin(uTime * 1.5 + v.position.x * 0.03 + v.position.z * 0.02) * 2.0;
}
```

The state is sent to the graphics card every frame, so a script changing `.state` changes the
picture straight away:

```lua
-- In a sector script: this sector's first floor starts rocking.
sector:GetFloor(1).state = 2
```

Object State is also what doors, locks and events use. Pick numbers that don't clash with what your
events already do with them, or use states only on objects no event touches.

---

## Examples

See [Shader Examples: vertex shaders](ShaderExamples.md#vertex-shaders) for water, PS1 jitter,
swaying sprites and a drunk camera.
