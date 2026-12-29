# 10. Finish Your Game

## Put your levels in the game

The game plays the levels listed in **Project Settings > Levels**, from top to bottom.

1. Drag your level from the Asset Browser into the list. New levels aren't added by themselves.
2. Drag the rows into the order you want. Keep **Main Menu** at the top, with your first level right under it.

**New Game** starts the level below the menu, and each exit goes to the next level down. The example levels can stay at the
bottom while you work. **Remove** takes a level off the list without deleting its file.

Check these things in every level:

- It has one **Player**.
- It has an exit. The last level uses **End Game Switch**.
- There's enough ammo for the enemies in it.
- The player can reach each key before the door it opens.

Weapons, ammo, health and armor carry over to the next level. Keys and powerups don't.

### Secret exits

By default, exits go to the next level in the list. To send the player somewhere else, right-click the exit in Entity Mode and type a level's name in
the **Level** field of its **LevelExit** script. The **Secret Exit Switch** and **Secret Exit Trigger** prefabs are meant for this. In the
secret level itself, set the exit's **Level** to wherever the player should come back.

### Story text

To show text between two levels, as Doom does between episodes:

1. Make a new level with a camera in it, and add **Text Screen** in its **World Settings > UI Layouts**.
2. Drag in the **Text Screen** prefab, and fill in **Text**, **Background** and **Level** on its script.
3. Put the level in the list, or point an exit at it.

## Set the mood

These are in **World Settings**, so each level can be different.

**Darkness in the distance.** Under **Rendering**, far-away walls and monsters fade into the dark:

| Setting | What it does | Kit's indoor levels | Level 3, outdoors |
|---|---|---:|---:|
| **Distance Light Start** | Where the fade begins | 128 | 384 |
| **Distance Light End** | Where it's darkest | 1520 | 2080 |
| **Distance Light Darkest** | How dark it gets: 0 is black, 1 is no fade | 0.2 | 0.4 |

**Sky.** Pick a picture from `Textures/Sky`. It shows through every ceiling whose colour has an alpha of 0.

**Music.** Add one or more tracks, and choose how they play.

## Use your own art and sound

Copy files into the project's `Assets` folder, or drop them on the Asset Browser.

- **Textures** can go in any folder inside `Textures`.
- **Sounds** can be `.wav`, `.mp3`, `.ogg`, `.flac` or `.mid`.
- **Music** uses the same formats.
- **The title picture** is `UI/Pictures/TITLEPIC`. Replace it with your own.

If you own Doom, you can also drop `DOOM.WAD` or `DOOM2.WAD` on the Asset Browser. The editor extracts its art and sound, and
offers to use them in place of the kit's and to turn its maps into levels. You can't sell a game that uses
them, and players need the same WAD to run it.

## Change the menus

The HUD and menus are in the **UI Layouts** folder. Double-click one to open it in the **UI** panel, then click anything to edit it in
the inspector. A layout is shared by every level that uses it, so you only change it once.
[Page 15](15-Change-The-UI.md) explains how they work.

A copy of **Blank Base Level** already uses the right layouts. If you start from an empty level instead, add these in **World
Settings > UI Layouts**: **HUD**, **Pause Menu**, **Death Screen**, **Intermission** and **Victory**. For the Third Person Player, use **Third Person HUD** instead of **HUD**.

The menu's **Select Level** screen fills itself from your level list. To keep a level out of it, add its name to **Hidden Levels** on
the **LevelSelect** script, on **Level Choice** in the **Main Menu** layout.

## Saving

Players can already save. The pause menu has six slots, **F6** and **F9** quick save and quick load, and the game saves by itself
at the start of each level. A save keeps everything, down to which doors are open.

The saves you make while testing are in the project's `Saves` folder. **Project Settings > Saves > Clear Saves** deletes them.

## Export the game

1. Choose **Project > Export Game...** in the menu bar.
2. Pick the platforms: Windows, Linux or macOS (Apple Silicon).
3. Pick a renderer. Vulkan switches to OpenGL by itself on computers that can't run it.
4. Click **Choose Folder...** and pick an empty folder.

You can keep working while it exports. The finished folder has everything players need, so zip it up and share it. They don't
need the engine.

If your game uses the kit's art, sound or music, keep the **Freedoom** folder in the project so the licence is included.
`Music/CREDITS.txt` lists who wrote the songs.

## Before you share it

Ask someone else to play it, and watch without helping. You'll soon see where the level needs a light, a sign or more
ammo.

---

You've made a game. When you want to change how it plays, go on to [How the kit works](11-How-The-Kit-Works.md).
