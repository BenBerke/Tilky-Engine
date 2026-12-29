# Classic FPS Kit

Make a Doom-style game by dragging prefabs onto a map.

**To start:** press **P** to play the example game, then open a level from `Assets/Levels/Showcase Levels` and read the
yellow comment pins on its map. To build your own level, duplicate **Blank Base Level**,
or **Third Person Blank Base Level** for a game seen from behind the player.

The step-by-step guide starts at `docs/wiki/guide/README.md` in the engine's documentation.

| Folder | What's inside |
|---|---|
| `Assets/Levels` | Main Menu, Blank Base Level and Third Person Blank Base Level |
| `Assets/Levels/Showcase Levels` | Four example levels, Prefab Gallery and Gateway Showcase |
| `Assets/Levels/Advanced Levels` | Four levels that show what `Assets/Extras` can do. They need that folder. |
| `Assets/Prefabs` | Everything you can drag into a level |
| `Assets/UI Layouts` | The HUD, menus and the screen between levels |
| `Assets/Textures` | Every wall and floor picture in Freedoom, in folders by kind: Doors, Wood, Technology, Stone, Floors... Names ending in `(Phase 1)` are Freedoom: Phase 1's look for the same texture |
| `Assets/Sprites`, `Animations`, `Sounds` | Art and sound. `Sprites/Switch Plates` holds the switch pictures without their wall (Off and On), to stick on any wall |
| `Assets/UI/Extra Pictures` | Freedoom's other menu, status bar, intermission and title pictures |
| `Assets/Scripts` | The few things that needed code, each explained in comments |
| `Assets/Music` | Every Freedoom song as a MIDI file, named after the level it plays on in Freedoom: `Phase 1/E1M1.mid` ... and `Phase 2/MAP01.mid` .... The example levels use some of them. See `CREDITS.txt` |
| `Assets/Freedoom` | The art's licence and a README explaining it. Keep the licence with your game. |

**If the game runs slowly:** the fuzz shader (`Assets/Shaders/Fuzz.glsl`, the Stealth Worm's shimmer) runs on every level and
might slow the game down. To turn it off, remove `Fuzz.glsl` from **Project Settings > Default Assets > Post Shaders**. Then untick **Draw Only To Mask** on the **Stealth Worm** prefab, or it will be invisible.

Art, sound and music are from [Freedoom](https://freedoom.github.io/), under a BSD licence.

**Using Doom's own art:** drag your copy of `DOOM.WAD` or `DOOM2.WAD` onto the Asset Browser and tick **Replace the
template's art with this WAD's**. The kit's textures, monsters, items, weapons, status bar, menus, sounds and music are
overwritten with Doom's versions under the same names, so every level and prefab uses them at once. Files you changed
are left alone, and anything Doom doesn't have stays Freedoom's; drop the other Doom WAD as well to fill the gaps.
`WadSwap.json` beside this README tells the editor how. A game made this way can't be sold, and players need their own
copy of the WAD: Export leaves Doom's art out and the game rebuilds it from the WAD placed next to it.

The menu lettering in `Assets/UI/Words`, the numbers in `Assets/UI/Digits/Tally *` and `Assets/Fonts/Classic HUD.ttf` were drawn for this kit, not taken from Freedoom. Use them however you like.
