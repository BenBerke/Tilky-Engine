# Make a Doom-Style Game: The Beginner's Guide

This guide takes you from the launcher to a finished game you can send to a friend. You don't need to know
how to program, and you don't need to have used a game engine before.

You'll use the **Classic FPS Kit**, a project template that comes with the engine. It already has 20 enemies,
9 weapons, pickups, keys, switches, menus and a HUD, so you can spend your time drawing maps and filling them.

## Part 1: Make a game

Read these in order. Each page builds on the one before it.

| # | Page | What you'll do |
|---|---|---|
| 1 | [Create your project](01-Create-Your-Project.md) | Make the project and play the example game |
| 2 | [A tour of the editor](02-Tour-Of-The-Editor.md) | Learn the panels, the modes and the main keys |
| 3 | [Sectors: how maps work](03-Sectors.md) | Understand what every map is made of |
| 4 | [Build your first room](04-Your-First-Room.md) | Draw two rooms and a staircase, and walk around in them |
| 5 | [Prefabs: fill your level](05-Prefabs.md) | Add enemies, weapons and pickups |
| 6 | [Add a door](06-Doors.md) | Join two rooms with a door, then lock it with a key |
| 7 | [Add a lift](07-Lifts.md) | Build a high ledge and a lift up to it |
| 8 | [Hazards, secrets and teleporters](08-Hazards-And-Secrets.md) | Add lava, secrets, crushers and teleporters |
| 9 | [Components, events and dispatches](09-Events-And-Dispatches.md) | Wire a switch to a door, without code |
| 10 | [Finish your game](10-Finish-Your-Game.md) | Order your levels, add music and export |

## Part 2: Change the kit

Read these when you want to change how the game plays. Start with page 11. After that, any order works.

| # | Page | What it covers |
|---|---|---|
| 11 | [How the kit works](11-How-The-Kit-Works.md) | Folders, variables and tags, and how damage and levels flow |
| 12 | [The player](12-Inside-The-Player.md) | Movement, starting items, keys, powerups, kicks, grenades and cheats |
| 13 | [Enemies](13-Change-Enemies.md) | Every enemy's numbers, and how to make a new one |
| 14 | [Weapons and pickups](14-Change-Weapons-And-Pickups.md) | Every weapon's numbers, and how to add weapons, ammo and pickups |
| 15 | [The HUD and menus](15-Change-The-UI.md) | How the screens are wired, and how to add to them |
| 16 | [More engine features](16-More-Engine-Features.md) | The full list of events and dispatches, plus gateways, linedefs, shaders and scripts |
| 17 | [Troubleshooting](17-Troubleshooting.md) | Common problems and their fixes |
| 18 | [Tune the feel](18-Tune-The-Feel.md) | Screen shake, blood, weapon sway and the rest, and how to turn each one off |
| 19 | [Common changes](19-Common-Changes.md) | Recipes: remove grenades, the kick, screen shake, the crosshair and more |
| 20 | [The Extras](20-The-Extras.md) | Optional prefabs beyond classic Doom: dialogue, shops, arenas, a companion, a modern player and more |

Page 20 is an overview. For full instructions, see **[The Extras](../extras/README.md)** section.

## Glossary

| Word | Meaning |
|---|---|
| **Level** | One map of your game |
| **Sector** | An area of the map with its own floor and ceiling, such as a room |
| **Wall** | One edge of a sector |
| **Entity** | An object placed in a level, such as an enemy, a lamp or the player |
| **Component** | A part that gives an entity a feature, such as a sprite or collision |
| **Prefab** | An entity saved as a file, ready to drag into any level |
| **Event** | Something that happens in the game, such as the player touching a pickup |
| **Dispatch** | An action that runs in response to an event, such as adding 10 to Health |
| **Asset** | Any file your game uses: a texture, a sound, a level, a prefab |

The editor has a shorter guide of its own, under **Guide** in the menu bar.
