# 2. A Tour of the Editor

Open **Level 1 - Outpost** so you have something to look at.

## The panels

| Panel | What it's for |
|---|---|
| **Map** | Your level from above, like a floor plan. You build here. |
| **Scene** | The same level in 3D. You can edit here too. |
| **Inspector** | The settings of whatever is selected |
| **Editor Panel** | The tools and options for the mode you're in |
| **Hierarchy** | A list of everything in the level |
| **World Settings** | Settings for this level: sky, music, distance darkness, UI layouts |
| **Asset Browser** | Your project's files |
| **UI** | Where you edit the HUD and menus. It's a tab beside the Scene. |

You can drag panels around by their tabs. **Window** in the menu bar shows or hides them, and
**Window > Reset Layout** puts them all back.

## Moving around the map

| Key | What it does |
|---|---|
| **W A S D**, or hold **Space** and move the mouse | Move the view |
| **+** and **-** | Zoom |
| **J** | Show the whole level |
| **F** | Go to the selection |

## The three modes

The mode decides what your clicks on the map do and what they can select. If a click seems to do nothing, check the mode first. It's
shown at the bottom left of the window.

| Key | Mode | Use it to |
|---|---|---|
| **R** | **Sector Mode** | Draw and select rooms |
| **G** | **Geometry Mode** | Select and move walls and corners. Press **G** again for **Linedef Mode**, which draws and selects linedefs. |
| **E** or **T** | **Entity Mode** | Place, select and move enemies, pickups and the player |

**Right-click selects.** Its settings open in the inspector. Hold **Ctrl** to select several. On the map, each mode
only selects its own kind: rooms in Sector Mode, walls in Geometry Mode, linedefs in Linedef Mode and entities in Entity
Mode. So to change a wall, press **G** first.

The **Hierarchy** and the **Scene** panel aren't tied to the mode: a click on a row, or a right-click in the 3D view, selects
anything.

If several things of the mode's kind are on top of each other, right-click the same spot again to step to the next one, or hold
**Alt** and right-click for a list.

Hover over almost any setting to see what it does.

## Using the Asset Browser

- **Drag a prefab onto the map** to place it.
- **Drag a texture onto a texture box** in the inspector to use it.
- **Double-click** a level, prefab or UI layout to open it.
- **Right-click** a file to rename, duplicate or delete it.

## Looking at the level in 3D

In the **Scene** panel, hold the **middle mouse button** to look around, and fly with **W A S D**, **Space** (up) and
**Left Shift** (down). Right-click selects a wall, floor, ceiling or entity, whatever the mode. Scroll over a floor or ceiling to raise or lower it, and press **L**
to light up dark rooms while you work.

## Keys worth learning

| Key | What it does |
|---|---|
| **P** | Save the level and play it |
| **Shift + F1** | Stop playing |
| **Ctrl + S** | Save. Use it after editing a prefab, because **P** only saves the level. |
| **Ctrl + Z** and **Ctrl + Shift + Z** | Undo and redo |
| **Ctrl + D** | Duplicate the selection |
| **Delete** | Delete the selection |
| **N** | Turn grid snapping on or off |
| **,** and **.** | Change the grid size |
| **M** | Switch the map between floor textures, ceiling textures and heights |
| **Right Shift + C** | Leave a comment pin for yourself |

You can change any key in **User Settings > Key Bindings**.

## Where settings live

| Window | What it holds |
|---|---|
| **World Settings** | The current level |
| **Project Settings** | The whole game: the level list, tags, variables, export |
| **User Settings** | Your personal preferences in every project: keys, colours, camera speed |
| **Engine Settings** | The editor itself, such as auto save |

---

Next: [Sectors: how maps work](03-Sectors.md)
