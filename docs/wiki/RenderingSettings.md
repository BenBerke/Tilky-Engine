# Rendering Settings

How a level looks, apart from its textures and lights: how textures are filtered up close and far away, how
the distance fades to dark, how much walls are shaded, the sky, and limits on particles, stains and gateways.

They're in the **World Settings** panel, in the **Rendering** and **Sky** sections. **Each level has its own**, saved
in the level file. A level made with **Create Level** starts with the defaults in the tables below, so to give
several levels the same look, use **Copy** and **Paste** in the **⋮** menu of the section's header, or drag a level file
from the Asset Browser onto the header to take that level's settings.

Every change shows in the editor's 3D view straight away, and in Play.

## Rendering

| Setting | Default | What it does |
|---|---|---|
| **Walls**, **Flats**, **Sprites**, **Models**: [**Texture Filtering Preset**](#texture-filtering-preset) | Pixel Art - Sharp | How textures are drawn when they're bigger or smaller on screen than their pixels. Each of the four has its own. |
| **Wall Contrast** | 16 | Makes corners easier to see in even light. Walls running along Z are this much brighter than their sector, walls along X this much darker, and angled walls in between. In sector light units (0-255). 0 to 64; 0 turns it off. |
| **Distance Light Start** | 256 | How far from the camera, in units, surfaces start to get darker. Everything closer is at full light. |
| **Distance Light End** | 1536 | How far from the camera surfaces reach their darkest. Keep it above Start: if it isn't, the renderer uses Start + 1. |
| **Distance Light Darkest** | 0.18 | How dark the farthest surfaces get. 0 is black, 1 turns the distance fade off. |
| **Wall Edge Shading** | 0.28 | How much walls darken toward their edges, like a soft shadow in the corners. 0 turns it off, so walls (and secret doors) join without a seam; 1 makes the very edge black. |
| **Light Steps** | 0 | Splits the fade of [Lights](Light.md) into this many visible bands, for a look closer to Doom's. 0 is smooth. |
| **Shadow Edges** | Soft | How the [shadows](#shadows) of Lights end: **Soft** is smooth, **Hard** is blocky, like big pixels. |
| **Shadow Resolution** | 1024 | How detailed those shadows are, in pixels: any number from 128 to 2048. Higher is sharper, but slower and uses more video memory. |
| **Max Particles** | 2048 | How many [Particle Emitter](ParticleEmitter.md) particles can exist at once. Past this, the oldest are removed. |
| **Max Stains** | 256 | How many stains (blood, bullet holes, scorch marks) can exist at once. Past this, the oldest are removed. |
| **Gateway Depth** | 2 | How many [gateways](Wall.md) deep a view goes. 1 shows through a gateway, but not through another gateway seen in it. Openings past the limit are drawn black. 0 draws every gateway black. Up to 8. Sounds carry through chains of gateways up to the same depth (0: not at all). |
| **Wall Backface Culling** | on | A wall is drawn only from the side it faces. Off draws it from behind too. Middle textures always show from both sides. |
| **Flat Backface Culling** | on | A floor is drawn only from above, a ceiling only from below. Off draws them from both sides. |

The two **Backface Culling** settings are for the game. The Scene view ignores them and follows **Backface Culling** in
its own **...** menu. [Models](Model.md) have theirs on the component. Sprites always face the camera, so they need none.

### Shadows

These two only matter for [Lights](Light.md#shadows) with **Cast Shadows** on. A level without one uses no video memory
for them. For a retro look, pick **Hard** with a low **Shadow Resolution**: the shadows get chunky pixels. A Point spreads
its resolution over six directions, so its shadows are coarser than a narrow Spot's.

### The distance fade

The three **Distance Light** settings together make far-away things fade into the dark, which does a lot to make a
level feel like Doom. A sector's own light is the starting point: a surface at the **Start** distance has its
sector's light, and one at the **End** distance or further has that light times **Darkest**.

| For | Start | End | Darkest |
|---|---|---|---|
| A new level (the defaults) | 256 | 1536 | 0.18 |
| The Classic FPS Kit's indoor levels | 32 | 380 | 0.2 |
| No fade at all | | | 1 |

### Texture Filtering Preset

A texture is rarely drawn at exactly its own size: up close one texture pixel covers many screen pixels, far away
many texture pixels share one screen pixel. The preset decides how both cases are drawn.

| Preset | Up close | Far away | Good for |
|---|---|---|---|
| **Pixel Art - Sharp** (default) | Sharp pixels | Sharp, no mipmaps | The crisp look of the original Doom. Far floors can shimmer and show moiré patterns when you move. |
| **Pixel Art - Reduced Moire** | Sharp pixels | Smaller copies of the texture, picked one at a time | Sharp pixels with much less shimmering. The switch between copies can show as a line on long floors. |
| **Pixel Art - Smooth Distance** | Sharp pixels | Smaller copies, blended | Sharp pixels close up, smooth in the distance, without the lines. |
| **Realistic** | Smooth (blended) | Smaller copies, blended | High-resolution, realistic textures. |
| **Custom** | Your choice | Your choice | Every setting by hand. See below. |

The "smaller copies" are *mipmaps*: the engine makes half-size, quarter-size and smaller versions of each texture,
and uses a small one for a surface that's far away. That's what stops the shimmering.

There are four of these, each on its own, so walls can be smooth while sprites keep sharp pixels, or the other way
around:

| Section | Used for |
|---|---|
| **Walls** | Walls |
| **Flats** | Floors and ceilings |
| **Sprites** | Sprites, particles, stains and UI images, such as a weapon on the HUD |
| **Models** | 3D models |

A level from an older version, which had one preset for everything, opens with that preset in all four and looks
the same.

Smooth filtering blends a sprite's edge with the see-through pixels around it, which softens its outline.

Older versions also had **PS1-Style Retro** and **Low-Resolution Soft**. They drew exactly like Pixel Art - Smooth
Distance and Realistic, so they were removed. A level saved with one of them opens with its twin and looks the same.

#### Custom

Picking **Custom** shows the settings themselves. They start as Pixel Art - Smooth Distance: sharp pixels, blended
smaller copies.

| Setting | What it does |
|---|---|
| **Generate Mipmaps** | Makes the smaller copies. Off draws only the full-size texture, whatever **Mipmap Mode** says. |
| **Magnification Filter** | Up close: **Nearest** keeps sharp pixels, **Linear** blends them. |
| **Minification Filter** | Far away: **Nearest** or **Linear**, the same way. |
| **Mipmap Mode** | **None** never uses the smaller copies, **Nearest** picks the closest one, **Linear** blends the two closest. |
| **Mipmap Bias** | Negative keeps textures sharp for longer, positive blurs them sooner. Has no effect on macOS. |
| **Min Mipmap Level**, **Max Mipmap Level** | The most and least detailed copies that may be used. 0 is the full texture. |

In a project that uses OpenGL there are also **Base Level** and **Max Level**: the first and last copy the texture
has. Switching the project to Vulkan resets them.

Custom in the **Models** section has a few more:

| Setting | What it does |
|---|---|
| **Wrap U**, **Wrap V** | What a model's texture shows past its edge: Repeat, Mirrored Repeat, Clamp to Edge, Clamp to Border or Mirror Once, then Clamp. |
| **Anisotropic Filtering** | Keeps a model's textures sharp when seen at a steep angle. 1x is off. Limited by the graphics card. |
| **Border Color** | What a model shows past its texture's edge when a Wrap is **Clamp to Border**. Any colour with OpenGL; transparent black, opaque black or opaque white with Vulkan. Switching the project to the other renderer resets it. |

**To match a preset**, set Custom the same way and it draws exactly like it. Realistic is Linear, Linear, Linear
with mipmaps; Pixel Art - Sharp is Nearest, Nearest, None. Then change one thing, such as a negative
Mipmap Bias for sharper far floors.

## Sky

The sky is drawn wherever no wall, floor, ceiling or sprite covers the screen. To open a ceiling to it, make the
ceiling see-through (alpha 0 in its color). Scripts can change all of these while the game runs, with
[`Game.Sky`](Game.md#sky).

| Setting | Default | What it does |
|---|---|---|
| **Sky Mode** | Equirectangular | How the picture wraps around the camera. See below. |
| **Sky Texture** | none | The picture, for Equirectangular and Cylinder. Without one, the Fallback Color shows. |
| **Right**, **Left**, **Up**, **Down**, **Front**, **Back** | none | The six pictures, for Cubemap. All six are needed, or the Fallback Color shows. |
| **Sky Rotation** | 0 | Turns the sky, in degrees, the same way as turning the camera. |
| **Sky Rotation Speed** | 0 | Degrees a second the sky keeps turning while the game runs. The editor view doesn't spin. |
| **Horizon Offset** | 0 | Moves the horizon up (positive) or down, in degrees. |
| **Sky Tint** | white | Multiplies the picture's colours. White leaves it as it is. |
| **Fallback Color** | dark grey (45, 45, 45) | Shown when there's no usable picture, and through see-through parts of it. |

| Sky Mode | Pictures | Looks like |
|---|---|---|
| **Cylinder** | One strip | Doom's sky. The strip repeats every 90 degrees (a 256 pixel wide picture) on a cylinder around the camera, so it stays put when you look up and down. |
| **Equirectangular** | One 2:1 panorama | A sphere around the camera. The middle of the picture faces Front (+Z). |
| **Cubemap** | Six squares | A cube around the camera. Each face is seen from inside: Up has Front along its bottom edge, Down has Front along its top edge. |

## Related settings elsewhere

These aren't per level, but change how the game is drawn too.

| Setting | Where | What it does |
|---|---|---|
| **Switch Renderer** | **Project** menu | The graphics API the editor and Play draw with: **OpenGL** (works on nearly every computer) or **Vulkan** (needs Vulkan 1.3; where it can't start, OpenGL is used). Saved in the project. The editor restarts to switch, saving the level first. |
| Renderer of the exported game | Asked when you **Export** | The same choice, for the exported game. Vulkan falls back to OpenGL if it fails. A macOS export always uses Vulkan. |
| **Vsync** | **Engine Settings** | Frame pacing in Play and the Scene view. **Vsync** locks to the monitor's refresh rate, **Adaptive Vsync** does too but doesn't wait for a late frame, **Off** is uncapped. Applies from the next Play. |
| **Post Shaders**, **Vertex Shader** | **Project Settings > Default Assets** | The [shaders](Shaders.md) every level starts with. |
| Post shaders, the vertex shader, fullbright | Lua, while the game runs | The [Renderer](Renderer.md) table. |
| Camera FOV, near and far plane | The [Camera](Camera.md) component | How wide the view is and how near and far it draws. |
