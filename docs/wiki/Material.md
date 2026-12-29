# Material (.mat)

A material combines a texture with settings that control how it looks. Use one to tint a texture, add bumps and highlights that react
to Lights, make parts of it glow, or give it depth. Materials also let you change the appearance of many walls and sprites in one place.

Materials are optional. Regular image files work everywhere, and most textures don't need a material.

## Create a material

1. In the Asset Browser, right-click a picture and choose **Create Material**. A `.mat` appears next
   to it and opens. (**Create > Material (.mat)** makes an empty one.)
2. Pick a **Color**. The preview, the map and the Scene view change as you drag.
3. Save with **Ctrl+S**. Closing without saving puts everything back.
4. Drag the `.mat` wherever you would drag a picture: a wall, a floor or ceiling, a sprite, a
   flipbook frame, a UI image, the sky.

Double-click a `.mat` to open it again. In the Asset Browser, materials have a purple frame and a
small badge, and **Show: Materials** lists only them.

## Settings

| Setting | |
|---|---|
| **Texture** | The picture. It stays its own file, so you can keep editing it in your paint program. |
| **Color** | Tints the texture. White leaves it unchanged. The wall's or sprite's own color is applied on top. |
| **Normal Map** | An image that defines the texture's bumps, usually blue and purple. Leave it empty for a flat surface. |
| **Normal Strength** | How deep the bumps look, 0 to 2. |
| **Flip Up/Down** | Tick it if bumps look like dents. Normal maps made for DirectX have up and down swapped. |
| **Specular Map** | An image that defines which parts are shiny. White is fully shiny, black isn't shiny, and colors tint the highlight. If empty, the whole texture is equally shiny. |
| **Specular Strength** | How bright a Light's highlight is, 0 to 1. 0 is none. |
| **Shininess** | Low is a wide, soft highlight. High is a small, sharp one. |
| **Glow Map** | An image that defines which parts glow in the dark, and in which color. Black areas don't glow. |
| **Glow Strength** | The brightness of the glow, from 0 to 2. 0 is off, and 1 matches the image. |
| **Height Map** | A grayscale image that defines the depth of each part. White is the surface and black is the deepest point. Leave it empty for a flat surface. |
| **Depth** | The depth of the black areas, from 0 to 16 world units. 0 is off. |

Everything else stays on the wall, floor or sprite: offset, scale, flip, scrolling and how
see-through it is. One brick material fits every wall.

## Bumps and highlights

A normal map and a highlight only show where a [Light](Light.md) shines. The sector's own light has
no direction, so a room without a Light looks the same as with the plain picture.

- The preview puts a light over the material. Move the mouse over it to move the light.
- A normal map can have another size than the texture. For pixel art, give it the same chunky
  pixels, or the light looks too smooth on it.
- Use a specular map when only some of the texture is shiny, such as the metal edges of a wooden
  crate. Draw the shiny parts white or gray and the rest black. A yellow part gives a golden highlight.
- A sprite that turns to face the camera takes its bumps with it.
- Skies show only the texture and the color. UI images: see [below](#ui-images).

## Glow

Use a glow map for screens, buttons, lava cracks and monster eyes. Draw a picture that is black
everywhere except the parts that glow.

- It needs no Light. The glowing parts ignore the sector's darkness, and the darkening with distance.
- With no glow map, **Glow Strength** makes the whole texture glow. Good for lava and fireballs.
- It doesn't light up what is around it. Put a [Light](Light.md) next to it for that.
- In a bright room a strength of 1 changes little: the surface is already bright.

## Depth

A normal map only changes how light falls on a flat wall. A height map also shifts the texture as
you move, so bricks seem to stick out and hide the gaps behind them (parallax occlusion mapping).

- It needs no Light. It goes well with a normal map made from the same picture.
- It works on walls, floors and ceilings. Sprites and UI images stay flat.
- Keep **Depth** small, about 2 to 4. Corners and wall ends keep their straight outline, which
  shows more the deeper it is.
- Everything looks pushed in, never out: white parts stay where the wall is.
- It only changes the look. Players and shots still hit the flat wall, and sprites, blood stains and
  shadows lie on it.
- It fades out with distance, from 128 to 256 times its **Depth** away. A Depth of 3 is flat 768 units away.
- It costs more than the other settings, on the pixels near the camera. Use it where it shows.
- For pixel art, give the height map the same chunky pixels as the texture.

## UI images

A UI Sprite with a plain picture is always fully bright. With a material it takes the light at the
camera, as if it hung right in front of it. Good for a weapon on the HUD.

- It darkens and takes on color with the light of the sector the camera is in.
- [Lights](Light.md) near the camera shine on it, and bumps and highlights react as you turn. One that
  casts shadows is blocked by walls, floors and ceilings, but not by sprites or models.
- **Glow Strength** without a glow map is the least light it gets. 1 keeps it fully bright, for a
  health bar or a button. 0.2 keeps a weapon visible in a black room.
- Leave a muzzle flash as a plain picture, so it stays bright.
- Each picture of an animated weapon needs its own material.
- A height map does nothing on it. The 8 strongest Lights shine on it.
- It is fully bright on the loading screen, with Toggle Fullbright, and while the camera is outside every sector.

## Use it everywhere

If a texture is already used throughout your project, you can replace it with its material in one step. Press **Use Everywhere...** in
the material's window, or right-click the `.mat` in the Asset Browser and choose it there.

- It lists every level, prefab, sector preset, UI layout and flipbook that shows the picture, and how
  often. Nothing changes until you press **Replace**.
- The open level changes at once but isn't saved for you. Undo brings back its walls, floors and
  objects. All the other files are saved right away.
- Scripts are never changed. Lines that name the picture are listed: click one to open the script. A
  name that a script puts together from parts can't be found.
- To go back, right-click the material and choose **Back to the Picture Everywhere...**. That
  includes places you gave the material by hand.
- Other materials that use the picture, 3D models and post shaders keep it.

## Good to know

- Changing a material changes everything that uses it.
- If you make a material for a picture that walls already use, those walls keep the plain picture
  until you give them the material. [Use Everywhere](#use-it-everywhere) does it for all of them.
- A sprite with 8 directions takes one picture or material per direction. You can mix them.
- Renaming or moving a picture or a material in the Asset Browser, or the folder it's in, updates
  everything in the project that uses it. Script lines that name it are listed there for you to change.
- A material without a texture shows nothing.
- A post shader that is given a material reads its picture, without the color.
- 3D models use their own textures, not materials.

## From Lua

Use a material's path wherever a script names a picture:

```lua
entity.sprite.northTextureFileName = "Materials/Brick Red.mat"
```
