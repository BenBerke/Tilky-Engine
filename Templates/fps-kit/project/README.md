# Classic FPS Kit

Make a Doom-style game by dragging prefabs onto a map.

**To start:** press **P** to play the example game, then open a level from `Assets/Levels` and read the
yellow comment pins on its map. To build your own level, duplicate **Blank Base Level**.

The step-by-step guide starts at `docs/wiki/guide/README.md` in the engine's documentation.

| Folder | What's inside |
|---|---|
| `Assets/Levels` | Main Menu, four example levels, Blank Base Level, Prefab Gallery and Gateway Showcase |
| `Assets/Prefabs` | Everything you can drag into a level |
| `Assets/UI Layouts` | The HUD, menus and the screen between levels |
| `Assets/Textures` | Every wall and floor picture in Freedoom, in folders by kind: Doors, Wood, Technology, Stone, Floors... Names ending in `(Phase 1)` are Freedoom: Phase 1's look for the same texture |
| `Assets/Sprites`, `Animations`, `Sounds` | Art and sound. `Sprites/Switch Plates` holds the switch pictures without their wall (Off and On), to stick on any wall |
| `Assets/UI/Extra Pictures` | Freedoom's other menu, status bar, intermission and title pictures |
| `Assets/Scripts` | The few things that needed code, each explained in comments |
| `Assets/Music` | A track for the menu and each example level, with `CREDITS.txt` |
| `Freedoom Music` | Every Freedoom song, as .ogg. Outside `Assets` on purpose, because the editor loads every sound in `Assets` into memory. Copy the ones you want into `Assets/Music`. See its `README.txt`. |
| `Assets/Freedoom` | The art's licence and a README explaining it. Keep the licence with your game. |

Art and sound are from [Freedoom](https://freedoom.github.io/), under a BSD licence. The music in `Assets/Music` is CC0, from
[OpenGameArt](https://opengameart.org/). The songs in `Freedoom Music` are Freedoom's, under the same BSD licence.

The menu lettering in `Assets/UI/Words`, the numbers in `Assets/UI/Digits/Tally *` and `Assets/Fonts/Classic HUD.ttf` were drawn for this kit, not taken from Freedoom. Use them however you like.
