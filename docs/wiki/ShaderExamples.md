# Shader Examples

> **⚠ Advanced feature.** These are complete `.glsl` files. Make a shader in the Asset Browser
> (**Create File > Shader**), replace its contents with an example, save, and look at it with the
> Scene view's **Post Shader Preview** or **Vertex Shader Preview** (in the **⋯** More menu). See
> [Shaders](Shaders.md) for the basics.

Every example has its settings as `uniform`s at the top. Change the numbers after `=` to tune it,
or change them while playing with `Renderer.SetShaderParam(shader, "name", value)`.

**Post shaders**
[Greyscale](#greyscale) ·
[Colour grading](#colour-grading) ·
[Vignette](#vignette) ·
[Damage flash](#damage-flash) ·
[Screen fade](#screen-fade) ·
[Pixelate](#pixelate) ·
[Retro palette](#retro-palette) ·
[CRT scanlines](#crt-scanlines) ·
[Chromatic aberration](#chromatic-aberration) ·
[Blur](#blur) ·
[Underwater](#underwater) ·
[Distance fog](#distance-fog) ·
[Low mist](#low-mist) ·
[Night vision](#night-vision) ·
[Outlines](#outlines)

**[Mask effects](#mask-effects)**
[Highlight](#highlight) ·
[Glow outline](#glow-outline) ·
[Heat haze](#heat-haze)

**[Vertex shaders](#vertex-shaders)**
[Rocking water](#rocking-water) ·
[PS1 wobble](#ps1-wobble) ·
[Swaying plants](#swaying-plants) ·
[Drunk](#drunk) ·
[Flowing walls](#flowing-walls)

For the Lua side (turning these on when something happens in the game), see
[Lua scripts that drive shaders](../scripts/19_shaders.md).

---

## Greyscale

The whole picture in black and white. `strength` 0.5 gives washed-out colours.

```glsl
uniform float strength = 1.0;

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    float grey = dot(color, vec3(0.299, 0.587, 0.114));  // how bright it looks to the eye
    FragColor = vec4(mix(color, vec3(grey), strength), 1.0);
}
```

---

## Colour grading

Brightness, contrast, saturation and a tint in one shader: the quickest way to give a level a mood.

```glsl
uniform float brightness = 0.0;   // -1 .. 1, added
uniform float contrast = 1.1;     // 1 = unchanged
uniform float saturation = 0.8;   // 0 = grey, 1 = unchanged, 2 = very colourful
uniform vec3 tint = vec3(1.0, 0.95, 0.85); // multiplied: this one is a warm, sandy look

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    color += brightness;
    color = (color - 0.5) * contrast + 0.5;
    float grey = dot(color, vec3(0.299, 0.587, 0.114));
    color = mix(vec3(grey), color, saturation);
    FragColor = vec4(clamp(color * tint, 0.0, 1.0), 1.0);
}
```

---

## Vignette

Darker corners. The `(uResolution.x / uResolution.y)` part keeps it round on a wide screen.

```glsl
uniform float radius = 0.75;    // where the darkening starts, from the middle
uniform float softness = 0.45;  // how gradually it gets dark
uniform float strength = 0.8;   // how dark the corners get

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    vec2 p = (vUV - 0.5) * vec2(uResolution.x / uResolution.y, 1.0);
    float dark = smoothstep(radius, radius - softness, length(p) * 1.4);
    FragColor = vec4(color * mix(1.0 - strength, 1.0, dark), 1.0);
}
```

---

## Damage flash

A red glow at the edges of the screen. It does nothing at `amount = 0`. A script sets `amount` to
1 when the player is hit and brings it back to 0
([script](../scripts/19_shaders.md#damage-flash)).

```glsl
uniform float amount = 0.0;               // 0 = nothing, 1 = full flash
uniform vec3 flashColor = vec3(1.0, 0.0, 0.0);

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    vec2 p = (vUV - 0.5) * vec2(uResolution.x / uResolution.y, 1.0);
    float edge = smoothstep(0.25, 0.9, length(p));      // 0 in the middle, 1 at the edges
    float mixAmount = amount * (0.25 + 0.75 * edge);    // a little everywhere, a lot at the edges
    FragColor = vec4(mix(color, flashColor, mixAmount * 0.6), 1.0);
}
```

---

## Screen fade

Fades the world to a colour, for level changes, deaths and cutscenes. The HUD stays visible: it's
drawn after post shaders. See [the script](../scripts/19_shaders.md#fade-out-before-the-next-level).

```glsl
uniform float amount = 0.0;                      // 0 = clear, 1 = all fadeColor
uniform vec3 fadeColor = vec3(0.0, 0.0, 0.0);

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    FragColor = vec4(mix(color, fadeColor, clamp(amount, 0.0, 1.0)), 1.0);
}
```

---

## Pixelate

Big chunky pixels. `pixelSize` is in screen pixels. At `uResolution.y / 200` the screen looks as
blocky as Doom's 320 × 200.

```glsl
uniform float pixelSize = 4.0;

void main() {
    vec2 cells = uResolution / pixelSize;
    vec2 uv = (floor(vUV * cells) + 0.5) / cells;   // the middle of this pixel's block
    FragColor = vec4(texture(uScene, uv).rgb, 1.0);
}
```

---

## Retro palette

Fewer colours, with a fine checker pattern (*dithering*) instead of hard bands. `levels` 4 gives 4
shades per channel, 64 colours in all.

```glsl
uniform float levels = 4.0;
uniform float dither = 1.0;  // 0 = hard bands, 1 = dithered

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    // A 2x2 pattern: each pixel of a 2x2 block rounds a little differently.
    const float bayer[4] = float[4](0.0, 0.5, 0.75, 0.25);
    ivec2 p = ivec2(gl_FragCoord.xy) % 2;
    float pattern = (bayer[p.x + p.y * 2] - 0.375) * dither;
    color = floor(color * (levels - 1.0) + 0.5 + pattern) / (levels - 1.0);
    FragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
```

---

## CRT scanlines

Dark lines across the screen and a slight bulge, like an old monitor.

```glsl
uniform float lineStrength = 0.25;  // how dark the lines are
uniform float lineSize = 3.0;       // screen pixels per line
uniform float bulge = 0.08;         // 0 = flat screen

void main() {
    // Bend the place we read from: more towards the corners.
    vec2 centered = vUV - 0.5;
    vec2 uv = 0.5 + centered * (1.0 + bulge * dot(centered, centered));

    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        FragColor = vec4(0.0, 0.0, 0.0, 1.0);   // outside the bent screen: black
        return;
    }

    vec3 color = texture(uScene, uv).rgb;
    float line = 0.5 + 0.5 * sin(gl_FragCoord.y / lineSize * 3.14159);
    color *= 1.0 - lineStrength * line;
    FragColor = vec4(color, 1.0);
}
```

---

## Chromatic aberration

The red and blue parts of the picture drift apart towards the edges, like a cheap lens. Good for
a hit or a drug effect when driven from Lua.

```glsl
uniform float amount = 0.004;  // how far apart, in screen widths

void main() {
    vec2 fromMiddle = vUV - 0.5;
    vec2 shift = fromMiddle * amount * 2.0;
    float r = texture(uScene, vUV + shift).r;
    float g = texture(uScene, vUV).g;
    float b = texture(uScene, vUV - shift).b;
    FragColor = vec4(r, g, b, 1.0);
}
```

---

## Blur

Averages the pixels around each one. `radius` 2 reads a 5 × 5 square, 25 reads per pixel, so keep
it small (see [Speed](Shaders.md#speed)). Drive `radius` from Lua for a pause-menu blur.

```glsl
uniform int radius = 2;        // 0 = off, keep it under 4
uniform float spread = 1.5;    // pixels between samples

void main() {
    vec2 pixel = spread / uResolution;
    vec3 sum = vec3(0.0);
    float count = 0.0;
    for (int x = -radius; x <= radius; ++x) {
        for (int y = -radius; y <= radius; ++y) {
            sum += texture(uScene, vUV + vec2(x, y) * pixel).rgb;
            count += 1.0;
        }
    }
    FragColor = vec4(sum / count, 1.0);
}
```

---

## Underwater

Wavy, blue-green and darker with distance. A script turns it on while the camera is in a sector
tagged `water` ([script](../scripts/19_shaders.md#underwater-sectors)).

```glsl
uniform vec3 waterColor = vec3(0.05, 0.25, 0.3);
uniform float waveSize = 0.004;   // how far the picture wobbles
uniform float murk = 600.0;       // distance where it's all water colour

void main() {
    vec2 wave = vec2(sin(vUV.y * 40.0 + uTime * 2.0), cos(vUV.x * 30.0 + uTime * 1.7)) * waveSize;
    vec2 uv = vUV + wave;
    vec3 color = texture(uScene, uv).rgb;

    float far = SceneDepth(uv) <= 0.0 ? 1.0 : clamp(LinearDepth(uv) / murk, 0.0, 1.0);
    color = mix(color * vec3(0.6, 0.9, 1.0), waterColor, far);
    FragColor = vec4(color, 1.0);
}
```

---

## Distance fog

Far things fade into a colour. The sky is left alone, so the fog doesn't paint over it. Set
`fogColor` close to your sky's horizon for the best look.

```glsl
uniform vec3 fogColor = vec3(0.55, 0.6, 0.65);
uniform float fogStart = 200.0;   // map units: clear until here
uniform float fogEnd = 1200.0;    // all fog from here
uniform bool fogSky = false;      // true: the sky turns fog colour too

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    float amount;
    if (SceneDepth(vUV) <= 0.0) {
        amount = fogSky ? 1.0 : 0.0;   // sky: no distance
    } else {
        amount = smoothstep(fogStart, fogEnd, LinearDepth(vUV));
    }
    FragColor = vec4(mix(color, fogColor, amount), 1.0);
}
```

---

## Low mist

Fog that lies on the ground: thick near the floor, gone higher up. It uses `WorldPosition`, so the
mist stays put in the world when you look around.

```glsl
uniform vec3 mistColor = vec3(0.7, 0.75, 0.8);
uniform float mistTop = 24.0;     // world height where the mist ends
uniform float mistBottom = 0.0;   // world height where it's thickest
uniform float thickness = 0.7;    // the most it covers, 0..1

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    if (SceneDepth(vUV) <= 0.0) { FragColor = vec4(color, 1.0); return; }

    vec3 world = WorldPosition(vUV);
    float low = 1.0 - smoothstep(mistBottom, mistTop, world.y);           // 1 at the bottom
    float near = smoothstep(0.0, 300.0, LinearDepth(vUV));                // thinner right in front
    FragColor = vec4(mix(color, mistColor, low * near * thickness), 1.0);
}
```

---

## Night vision

Green, bright, grainy, with a round view. Turn it on with a key or a pickup
([script](../scripts/19_shaders.md#night-vision-goggles)).

```glsl
uniform float gain = 3.0;       // how much brighter
uniform float grain = 0.12;     // noise strength

float Hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    float light = dot(color, vec3(0.299, 0.587, 0.114)) * gain;
    light += (Hash(gl_FragCoord.xy + fract(uTime) * 100.0) - 0.5) * grain;

    vec2 p = (vUV - 0.5) * vec2(uResolution.x / uResolution.y, 1.0);
    float scope = smoothstep(0.62, 0.55, length(p));   // round goggles

    FragColor = vec4(vec3(0.1, 1.0, 0.2) * light * scope, 1.0);
}
```

---

## Outlines

Dark lines where the distance jumps, the edges of walls, steps and sprites against what's behind
them, for a comic or toon look.

```glsl
uniform float threshold = 0.04;   // smaller = more lines
uniform float thickness = 1.0;    // in pixels
uniform vec3 lineColor = vec3(0.0);

void main() {
    vec3 color = texture(uScene, vUV).rgb;
    vec2 px = thickness / uResolution;

    // How different the distance is to the left/right and above/below.
    float d  = SceneDepth(vUV);
    float dx = abs(SceneDepth(vUV + vec2(px.x, 0.0)) - SceneDepth(vUV - vec2(px.x, 0.0)));
    float dy = abs(SceneDepth(vUV + vec2(0.0, px.y)) - SceneDepth(vUV - vec2(0.0, px.y)));

    // Compare against this pixel's own depth, so far edges count as much as near ones.
    float edge = step(threshold, (dx + dy) / max(d, 0.0001));
    FragColor = vec4(mix(color, lineColor, edge), 1.0);
}
```

---

## Mask effects

These use the [Shader Mask](PostShaders.md#shader-mask). Give the objects the effect is for a
Shader Mask number in the inspector (**Information > Shader Mask**), and set the shader's `mask` to
the same number.

### Highlight

Objects with the mask pulse brighter: pickups, the switch to press, the enemy being targeted.

```glsl
uniform int mask = 3;
uniform vec3 glowColor = vec3(1.0, 0.85, 0.3);
uniform float speed = 3.0;

void main() {
    vec4 scene = texture(uScene, vUV);
    if (SurfaceMask(vUV) != mask) { FragColor = scene; return; }

    float pulse = 0.5 + 0.5 * sin(uTime * speed);
    FragColor = vec4(mix(scene.rgb, glowColor, 0.25 + 0.25 * pulse), 1.0);
}
```

### Glow outline

A coloured line around objects with the mask: the item to pick up, the enemy you're aiming at. It
looks at the neighbouring pixels: where one of them has the mask and this pixel doesn't, this pixel
is on the outline.

```glsl
uniform int mask = 4;
uniform vec3 outlineColor = vec3(0.2, 1.0, 0.4);
uniform float width = 2.0;   // pixels

void main() {
    vec4 scene = texture(uScene, vUV);
    if (SurfaceMask(vUV) == mask) { FragColor = scene; return; }

    vec2 px = width / uResolution;
    bool near = SurfaceMask(vUV + vec2(px.x, 0.0)) == mask
             || SurfaceMask(vUV - vec2(px.x, 0.0)) == mask
             || SurfaceMask(vUV + vec2(0.0, px.y)) == mask
             || SurfaceMask(vUV - vec2(0.0, px.y)) == mask;

    FragColor = near ? vec4(outlineColor, 1.0) : scene;
}
```

The mask only holds what's **in front**, so the outline goes around the part of the object you can
see. Where a wall hides the object, there's no outline.

### Heat haze

For objects with **Draw Only To Mask** ticked: an invisible shape that bends the room behind it,
like hot air over a fire or a cloaked enemy.

```glsl
uniform int mask = 6;
uniform float strength = 0.006;
uniform float speed = 4.0;

void main() {
    if (SurfaceMask(vUV) != mask) { FragColor = texture(uScene, vUV); return; }

    vec2 wobble = vec2(sin(vUV.y * 90.0 + uTime * speed), cos(vUV.x * 70.0 + uTime * speed * 1.3));
    FragColor = vec4(texture(uScene, vUV + wobble * strength).rgb, 1.0);
}
```

The FPS kit's `Shaders/Fuzz.glsl` is a longer example of the same idea: Doom's spectre shimmer.

---

## Vertex shaders

Only one vertex shader runs at a time. To use two of these at once, copy both into one file and call
both bodies from one `Vertex()`. See [Vertex Shaders](VertexShaders.md) for the rules, especially
[Only corners move](VertexShaders.md#only-corners-move).

### Rocking water

Floors with Object State `2` rock up and down, and their texture drifts. Set the state on the
water floors in the inspector (**Information > Object State**).

```glsl
uniform int waterState = 2;
uniform float height = 2.0;     // map units up and down
uniform float speed = 1.5;
uniform vec2 drift = vec2(0.05, 0.02);  // texture repeats per second

void Vertex(inout VertexData v) {
    if (v.kind != VERTEX_FLAT || v.ceiling || v.state != waterState) return;
    v.position.y += sin(uTime * speed + v.position.x * 0.03 + v.position.z * 0.02) * height;
    v.uv += drift * uTime;
}
```

### PS1 wobble

Snaps every corner to a coarse grid, as the first PlayStation did, so the world shimmers and
wobbles a little as you move.

```glsl
uniform float grid = 4.0;   // map units; bigger = more wobble

void Vertex(inout VertexData v) {
    v.position = floor(v.position / grid + 0.5) * grid;
}
```

### Swaying plants

Sprites with Object State `5` (bushes, trees, grass) sway at the top. A sprite's `v.uv.y` is `0`
at its top corners and `1` at the bottom ones, so only the top moves.

```glsl
uniform int plantState = 5;
uniform float sway = 6.0;    // map units at the top
uniform float speed = 1.2;

void Vertex(inout VertexData v) {
    if (v.kind != VERTEX_SPRITE || v.state != plantState) return;
    float top = 1.0 - v.uv.y;   // 1 at the top, 0 at the bottom
    float wind = sin(uTime * speed + v.position.x * 0.02 + v.position.z * 0.03);
    v.position.x += wind * sway * top;
    v.position.z += wind * sway * 0.5 * top;
}
```

### Drunk

The whole world slowly rolls and sways around the camera. Every corner turns around the camera by
the same angle, so even big floors stay flat. Drive `amount` from Lua.

```glsl
uniform float amount = 1.0;   // 0 = sober
uniform float speed = 0.7;

void Vertex(inout VertexData v) {
    float angle = sin(uTime * speed) * 0.06 * amount;           // roll, in radians
    float lean = sin(uTime * speed * 0.6 + 1.0) * 0.04 * amount; // left-right turn
    vec3 p = v.position - uCameraWorldPos;

    // Turn around the up axis (lean), then tilt sideways (roll).
    p.xz = mat2(cos(lean), -sin(lean), sin(lean), cos(lean)) * p.xz;
    p.xy = mat2(cos(angle), -sin(angle), sin(angle), cos(angle)) * p.xy;

    v.position = p + uCameraWorldPos;
}
```

### Flowing walls

Walls with Object State `3` have their texture flow along the wall's height (waterfalls, lava
falls), and get a warm pulse. The texture moves, not the wall. If it flows the wrong way for your
texture, make `flowSpeed` negative.

```glsl
uniform int flowState = 3;
uniform float flowSpeed = 0.5;   // texture repeats per second
uniform vec3 glow = vec3(1.0, 0.6, 0.3);

void Vertex(inout VertexData v) {
    if (v.kind != VERTEX_WALL || v.state != flowState) return;
    v.uv.y -= uTime * flowSpeed;
    v.color.rgb *= mix(vec3(1.0), glow, 0.5 + 0.5 * sin(uTime * 2.0));
}
```
