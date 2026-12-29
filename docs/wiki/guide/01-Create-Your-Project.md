# 1. Create Your Project

## Make the project

1. Open the **Tilky Engine Launcher** and click **Create Project**.
2. Under **Templates**, choose **Classic FPS Kit**.
3. Type a name in **Project Name** and click **Create**.
4. Find the project in the **Projects** list and click **Open Project**.

The editor opens with your project loaded.

## Play the example game

The kit comes with a small game. Play it before you build anything, to see what it includes.

1. In the **Asset Browser**, open the **Levels** folder and double-click **Main Menu**.
2. Press **P**, or click the green play button at the top of the window.
3. Choose **New Game**, then a skill level.

| Control | What it does |
|---|---|
| **W A S D** | Move. You run by default; hold **Left Shift** to walk. |
| **Mouse** | Look |
| **Left click** or **Left Ctrl** | Shoot |
| **E** | Use: open doors, press switches |
| **Space** | Jump |
| **1** to **7** | Change weapon |
| **F** | Kick |
| **G** | Throw a grenade |
| **Tab** | Automap |
| **F6** and **F9** | Quick save and quick load |
| **Esc** | Pause menu |

Press **Shift + F1** to stop playing and go back to the editor.

You can also play any other level directly: open it and press **P**. That skips the menu.

## The example levels

| Folder | Level | What it shows |
|---|---|---|
| **Levels** | **Main Menu** | The title screen |
| | **Blank Base Level** | One empty room with a player. You'll copy this one to start your own levels. |
| | **Third Person Blank Base Level** | A third-person version, with a larger room and its own HUD |
| **Showcase Levels** | **Level 1 - Outpost** | Rooms, a door, stairs, a lift, a secret and an exit |
| | **Level 2 - Keys** | Locked doors, a toxic floor, a teleporter and rising stairs |
| | **Level 3 - Courtyard** | An outdoor area, a building and a monster trap |
| | **Level 4 - The Tripod** | A boss fight, with an exit that opens when the boss dies |
| | **Prefab Gallery** | Every prefab in the kit, in rows |
| | **Gateway Showcase** | Gateways: walls that connect to another part of the level |
| **Advanced Levels** | **Advanced 1** to **Advanced 4** | Four levels played in a row, made with [the Extras](20-The-Extras.md) |

**Showcase Levels** and **Advanced Levels** are folders inside **Levels**.

Each level has yellow **comment pins** on its map that explain how its parts were made. Players never see them.

## What's in the project

The **Asset Browser** lists your project's files.

| Folder | What's inside |
|---|---|
| **Levels** | The levels of the game |
| **Prefabs** | Everything you can drag into a level |
| **Presets** | Ready-made floors: lava, secrets, crushers |
| **Textures** | Pictures for walls, floors and ceilings, sorted by kind |
| **UI Layouts** | The HUD and the menus |
| **Sprites**, **Animations**, **Sounds**, **Music**, **UI**, **Fonts** | The art and audio the prefabs and menus use |
| **Scripts**, **Shaders** | The kit's code. You can leave it alone. |
| **Freedoom** | The licence for the art |

The art and sound come from [Freedoom](https://freedoom.github.io/), which has a BSD licence. You can use them
in your own game, including one you sell, as long as you keep the **Freedoom** folder in the project.

---

Next: [A tour of the editor](02-Tour-Of-The-Editor.md)
