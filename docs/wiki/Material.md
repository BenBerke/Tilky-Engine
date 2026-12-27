# Material (.mat)

A material is a small file that holds a picture and how it looks. Use one when you want the same
picture in another color, or want to change how many walls and sprites look from one place.

Materials are optional. A plain `.png` works everywhere, and most textures never need one.

## Make one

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
| **Color** | Multiplies the picture. White leaves it as it is. The wall's or sprite's own color goes on top. |

Everything else stays on the wall, floor or sprite: offset, scale, flip, scrolling and how
see-through it is. One brick material fits every wall.

## Good to know

- Changing a material changes everything that uses it.
- If you make a material for a picture that walls already use, those walls keep the plain picture
  until you give them the material.
- A sprite with 8 directions takes one picture or material per direction. You can mix them.
- Renaming or moving a picture or a material in the Asset Browser updates everything that uses it.
- A material without a texture shows nothing.
- A post shader that is given a material reads its picture, without the color.
- 3D models use their own textures, not materials.

## From Lua

Use a material's path wherever a script names a picture:

```lua
self.entity.sprite.northTextureFileName = "Materials/Brick Red.mat"
```
