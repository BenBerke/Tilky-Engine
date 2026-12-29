# 4. Build Your First Room

## Start a level

Copy the blank level, because it already has a player, a HUD and the menus.

1. In the Asset Browser, open **Levels**, right-click **Blank Base Level** and choose **Duplicate**.
2. Rename the copy to `My Level` and double-click it to open it.
3. Press **P** to walk around the empty room, then **Shift + F1** to come back.

For a 3rd person game, copy **Third Person Blank Base Level** instead. [Page 12](12-Inside-The-Player.md#play-in-3rd-person) explains
what's different.

## Change the room

1. Press **R** for Sector Mode and right-click the room on the map. Its settings open in the inspector, under **Floor 1**.
2. Set **Ceiling Height** to `320`.
3. In the Asset Browser, open **Textures > Floors** and drag a picture onto the texture box in the **Floor** tab.
4. Do the same in the **Ceiling** tab, with a picture from **Textures > Ceilings**.
5. To make the room darker or brighter, change the **Color** under **Lighting**.

Look at the **Scene** panel to see each change as you make it.

## Draw a second room

1. Press **R** for Sector Mode, then **2** for the Rectangle tool.
2. Click on the top edge of your room to place the first corner.
3. Click again, further up and to the side, to place the opposite corner.

Corners snap to the grid, so the two rooms line up. The part of the edge they share is now an opening. If you
left a gap, press **Ctrl + Z** and try again.

The other drawing tools are on **1** to **6**, and the Editor Panel lists the keys for the one you're using.

## Texture the walls

1. Press **G** for Geometry Mode and right-click a wall.
2. Under **Textures** in the inspector, drag a picture onto the texture box. `Textures/Brick`, `Stone`, `Metal` and
   `Technology` are good places to start.

A solid wall has one texture. A wall between two sectors has three tabs: **Top** for the piece above the opening,
**Bottom** for the piece below it, and **Middle** for something in the opening itself, like bars. Top and Bottom only show
where the two rooms' heights differ.

For several walls at once, hold **Ctrl** and right-click each one, then **Alt + click** a texture in the Asset
Browser.

## Make a staircase

1. Press **R** to go back to Sector Mode, and draw a thin rectangle, 32 deep, along one edge of your room.
2. Right-click it and set **Floor Height** to `16`.
3. Draw two more beyond it, with floors at `32` and `48`, then a room at `64`.
4. Make sure every ceiling is at least 80 above its floor, so the player fits.

Once you understand how it works, the **Staircase** tool (**6**) draws the whole flight in one go.

## Move the player

Press **E** for Entity Mode and drag the player to where the level should start. Every level needs exactly one.

Press **P** and walk up your stairs.

## If something goes wrong

| What you see | What to check |
|---|---|
| You can't select something on the map | Each mode only selects its own kind: **R** for rooms, **G** for walls, **E** for entities |
| You can't walk between two rooms | Zoom in. They have to share an edge, with no gap. |
| You can't climb a step | It's more than 24 high |
| You can't fit through an opening | It's less than 56 high or 32 wide |
| You see no floor when you play | The player is outside every sector. Drag it into a room. |

---

Next: [Prefabs: fill your level](05-Prefabs.md)
