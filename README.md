<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/logo-dark.png">
    <img src="docs/images/logo.png" alt="Tilky Engine" width="320">
  </picture>
</p>

<p align="center">
  <b>A sector-based 3D game engine and editor for making Doom-style games.</b><br>
  Built in C++20 for Windows, Linux, and macOS.
</p>

<p align="center">
  <a href="https://store.steampowered.com/app/4956400/Tilky_Engine/"><img src="https://img.shields.io/badge/Steam-Tilky%20Engine-1b2838?logo=steam&logoColor=white" alt="Steam"></a>
  <a href="https://github.com/BenBerke/Tilky-Engine/wiki"><img src="https://img.shields.io/badge/Wiki-Docs%20%26%20Guide-2ea44f?logo=github&logoColor=white" alt="Wiki"></a>
  <a href="https://discord.gg/NQa8uFPWaz"><img src="https://img.shields.io/badge/Discord-Join-5865F2?logo=discord&logoColor=white" alt="Discord"></a>
  <a href="https://github.com/BenBerke/Tilky-Engine/releases"><img src="https://img.shields.io/github/v/release/BenBerke/Tilky-Engine?label=Release" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-Apache%202.0-blue" alt="License"></a>
</p>

<p align="center">
  <a href="#-get-tilky-engine">Download</a> ·
  <a href="#-learn-tilky-engine">Learn</a> ·
  <a href="#-features">Features</a> ·
  <a href="#-luau-scripting">Scripting</a> ·
  <a href="#-classic-fps-kit">FPS Kit</a> ·
  <a href="#-building-from-source">Build</a> ·
  <a href="#-support-the-engine">Support</a>
</p>

---

**Tilky Engine** is a complete game-making environment inspired by classic 90s engines such as *Doom* and *Build Engine*. You build levels from connected sectors (rooms with walls, floors, ceilings, and slopes), fill them with sprites, models, and entities, and add behaviour with no-code events or Luau scripts.

Everything you need comes in one package: a project launcher, a docked visual level editor with 2D map and 3D scene views, an asset browser, built-in script and shader editors, Doom WAD import, OpenGL and Vulkan renderers, custom physics, positional audio, and a one-click exporter. Games can be exported for Windows, Linux, and macOS from any of them.

## 🚀 Get Tilky Engine

The recommended way to get Tilky Engine is **on Steam**. The launcher creates and opens projects, installs and switches engine versions, and always opens a project with the right one. No compiling needed.

<p align="center">
  <a href="https://store.steampowered.com/app/4956400/Tilky_Engine/"><b>Get Tilky Engine on Steam →</b></a>
</p>

You can also download the launcher from [GitHub Releases](https://github.com/BenBerke/Tilky-Engine-Launcher/releases). Engine builds are made for Windows (x64), Linux (x64), and macOS (Apple Silicon).

## 📚 Learn Tilky Engine

* **[Tilky Engine Wiki](https://github.com/BenBerke/Tilky-Engine/wiki):** the full documentation, from level building to the scripting reference.
* **[Beginner's Guide: Make a Doom-Style Game](https://github.com/BenBerke/Tilky-Engine/wiki/Beginners-Guide):** 18 short chapters that take you from a new project to an exported game with the Classic FPS Kit. No programming needed.
* **In-editor Guide:** open the **Guide** window from the editor's menu bar for help with every part of the editor, without leaving it.
* **[Getting Started with Scripting](https://github.com/BenBerke/Tilky-Engine/wiki/Getting-Started-with-Scripting)** and the **[Scripting API](https://github.com/BenBerke/Tilky-Engine/wiki/Lua-API-Documentation)** for writing your own gameplay code.
* **[Example scripts](docs/scripts/README.md)** ready to drop into a project.
* **[Discord](https://discord.gg/NQa8uFPWaz):** ask questions, share what you make, and talk with the developers.

## 🎬 See It in Action

<table>
  <tr>
    <td align="center" width="50%">
      <a href="https://youtu.be/OqpXPMo6RJ4"><img src="https://img.youtube.com/vi/SaR1wiwHZIg/maxresdefault.jpg" alt="Editor walkthrough"></a><br>
      <b>Editor walkthrough</b><br>Sectors, textures, assets, and testing in one minute.
    </td>
    <td align="center" width="50%">
      <a href="https://www.youtube.com/watch?v=4jTljLHOTcw"><img src="https://img.youtube.com/vi/4jTljLHOTcw/maxresdefault.jpg" alt="But can it run DOOM?"></a><br>
      <b>But can it run DOOM?</b><br>Doom's E1M1 remade from scratch in Tilky Engine.
    </td>
  </tr>
  <tr>
    <td align="center" colspan="2">
      <a href="https://www.youtube.com/watch?v=sqfCeQslgs4"><img src="https://img.youtube.com/vi/sqfCeQslgs4/maxresdefault.jpg" alt="Showcase project" width="60%"></a><br>
      <b>Showcase levels</b>, which can be installed straight from the launcher.
    </td>
  </tr>
</table>

<p align="center">
  <img width="900" alt="The Tilky Engine editor"src="https://github.com/user-attachments/assets/29832a7e-a1a2-47d4-8155-df29eca3fc57" />
 />
</p>

---

## ✨ Features

### 🧱 Sector-Based Worlds

Instead of large triangle meshes, levels are built from connected sectors. Each sector can hold several floor and ceiling pairs, so rooms can be stacked on top of each other.

* **True Room-Over-Room:** several rooms stacked inside one sector, in full 3D. No tricks.
* **Sloped floors and ceilings**, with any direction and strength.
* **Upper, lower, and middle wall textures**, each with its own scale, offset, flipping, and colour.
* **Animated surfaces** with Loop, Ping-Pong, and Once modes and per-frame timing.
* **Particles and stains:** emitters throw hundreds of small images and leave stains that ride along on doors and lifts.
* **Sector lighting** that scripts and light effects can fade and flicker.
* **Gateways:** link two walls into a see-through opening that teleports whatever walks through it. Sound and rays pass through too.
* **Skies:** cubemap, panoramic, or classic Doom-style cylinder skies, and any surface can be marked as sky.
* **3D models** (`.glb`, `.gltf`, `.obj`, `.fbx`, `.dae`, `.3ds`, `.ply`, `.stl`) through Assimp.
* **Automap:** a Doom-style map that fills in as the player explores, with secret and hidden lines.
* **Sector hierarchy**, sector scripts, and project-wide tags.

### 🎨 Rendering

* **OpenGL and Vulkan:** each project picks its renderer. Vulkan falls back to OpenGL if it can't start, and macOS uses Vulkan through MoltenVK.
* **Custom shaders:** post-processing shader stacks, a vertex shader hook for bending walls, floors, and sprites, and a Shader Mask so a shader only touches the surfaces you choose.
* **GPU wall building** that skips walls that didn't change.
* **Texture sampling presets** per level, or full control with Custom.
* **Embedded shaders:** no shader files ship with a game.

### 🧩 Entities and Components

* Transform, Sprite, Model, and Flipbook (frame animation) components.
* Rigidbody, box and capsule colliders, Camera, and a Player Controller with Doom-style movement.
* Audio Source, Script, and Particle Emitter components.
* Pathfinder and Monster AI for Doom-style chasing, attacking, and infighting, with no baked navigation data.
* UI Transform, UI Sprite, UI Text (with custom fonts), and UI Button.
* Several components of the same type on one entity, and entity parenting.
* **Prefabs** with per-field overrides on each placed copy.
* Entities that can be disabled, or kept between levels.
* Object State on walls, floors, entities, and linedefs.
* Height Mode: keep an entity free, on the floor, or on the ceiling.

### 🏃 Physics

A custom, lightweight physics system made for sector-based worlds.

* Gravity, friction, and air resistance, with static and dynamic rigidbodies and mass.
* Box and capsule colliders that scale with the entity.
* Steep slopes that act as walls, and swept collision so fast objects don't tunnel through walls.
* Doom-style smooth stepping on stairs, and a Doom-style blockmap so big maps stay fast.
* Linedefs that block by tag, block rays, or let everything through.
* SIMD-accelerated maths and collision.

### ⚡ Events and Dispatches (No Code)

Much of a level's behaviour can be built in the inspector without writing a script. An **event** is something that happens, and a **dispatch** is what it does in response.

* Doors (five types, split floor and ceiling movement, locks), lifts, Doom-style stairs, teleporters, crushers, and light effects.
* One-click tools such as **Make Door**.
* **Sector Presets:** save a sector's look and behaviour as a `.sectorpreset` and reuse it.
* Events from collisions, triggers, rays, timers, key presses, buttons, and level start, with chance and trigger limits.
* Dispatches that set variables and component fields, play sounds, show messages, emit particles, load levels, and call Luau functions.
* Flow control with targets, conditions, and waits.
* Level and global variables that UI Text can show on the HUD.
* Linedefs: invisible lines that fire events without splitting sectors.

### 👹 Doom WAD Import

Drag a `.wad` file into the Asset Browser to bring a Doom game's content into your project.

* Walls, flats, sprites, HUD pictures, sounds, and music are extracted into `Assets/WAD/<name>`.
* Doom-format maps are converted into Tilky levels, with doors, lifts, switches, teleporters, exits, secrets, and light effects wired up with the Classic FPS Kit's prefabs.
* PWADs stack on an IWAD you already imported, and UMAPINFO sets level order, music, skies, and end screens.
* In a Classic FPS Kit project, one checkbox swaps the kit's Freedoom art for the WAD's.
* Art from a commercial WAD is never packed into an exported game. The game rebuilds it at startup from the player's own copy, so such a game can't be sold or ship the WAD. Free WADs such as Freedoom are packed like any other asset.

### 🔊 Audio and Music

* OpenAL positional audio with WAV, MP3, OGG, FLAC, and MIDI (OPL FM or SoundFont synth).
* Per-level music playlists with Once, Loop, Ping-Pong, and Shuffle modes, fades, and gaps.
* Music that keeps playing across levels that share a playlist.

---

## 🧰 The Toolchain

### Launcher

* Create and open `.tilky` projects, and pick where they go.
* Install, switch, and update engine versions. Each project remembers its version.
* Start from a template such as the **Classic FPS Kit**. Templates are downloaded online, so they update without a new engine release, with bundled copies as an offline fallback.
* Download sample and showcase projects to learn from.

### Editor

* A docked workspace with the 2D **Map** panel, the live 3D **Scene** panel, and the **UI** panel side by side, with one hierarchy, one selection, and one inspector. Panels can be pulled out into their own windows.
* **Undo, Play, and Redo** in the middle of the menu bar, with one undo history shared by every panel and kept when you press Play.
* Sector drawing tools: freehand, rectangle, polygon, circle, curve, and staircase.
* Edit in 3D in the Scene panel with move, rotate, and scale gizmos and a free camera.
* Drag and drop textures, scripts, sounds, and models straight onto walls, surfaces, and entities.
* Build HUDs and menus in the UI panel with a game-screen size picker, and save them as reusable UI layouts.
* Prefab Editor, Flipbook Editor, Tag Explorer, and comments pinned to the map.
* Brightness and height view modes, a grid that can scale with zoom, and snapping to walls and floors.
* **Command Palette** for searching every editor action, and every key can be rebound.
* Search inside every long dropdown.
* Default sounds, fonts, and textures for new doors, lifts, sectors, and UI in Project Settings.
* The built-in **Guide** window.

### Asset Browser

* Create, rename, delete, copy, cut, paste, and duplicate files and folders.
* Preview images, 3D models, and sounds.
* Drop a Doom `.wad` to import it.
* Stays fast in projects with thousands of files.

### Script and Shader Editors

* A VS Code-like editor for Luau scripts and GLSL shaders, built into the engine.
* Autocomplete for the whole engine API and your own code, with a docs panel, parameter hints, and hover info.
* Type checking as you type, with errors underlined in the code and listed in a Problems panel.
* Bracket matching, auto-closing pairs, auto-indent, line folding, multiple cursors, and find and replace.
* Project names (tags, scripts, levels, sounds) suggested inside string arguments.

### Exporting

* Export in the background and keep working.
* Export for Windows, Linux, and macOS in one go, from any platform. macOS games are `.app` bundles.
* Choose OpenGL or Vulkan for the exported game, and set its window title and icon.
* Pack every asset into one encrypted `Data.pak`. Each level loads only the assets it uses, with an optional loading screen.
* Strip assets no level uses, and read an export report afterwards.

### Localization and Profiling

* The editor and launcher are available in English, Turkish, Spanish, Russian, Kazakh, Polish, and Bulgarian, and community translations are welcome (see the [localization guide](docs/localization_guide.md)).
* [Tracy](https://github.com/wolfpld/tracy) profiling throughout rendering, physics, collision, and scripting.

---

## 📜 Luau Scripting

Gameplay code is written in [Luau](https://luau.org/) and attached to entities and sectors.

* Lifecycle callbacks: `Start`, `Update`, `FixedUpdate`, `OnEnable`, `OnDisable`, and `OnDestroy`.
* Collision, trigger, and sector callbacks.
* `public` fields that show up in the inspector, including entity, asset, and enum types.
* `public function` for calling one script from another, and `class`, `inherits`, and `super` for objects.
* Optional strict type checking with `--!strict`, and native code with `--!native`.
* Vector, quaternion, and `mathT` helpers, input, raycasts, and entity lookup by name or tag.
* A Sector API for moving floors and ceilings, fading lights, and changing textures.
* `Invoke` and `InvokeRepeating` for delayed calls, and `GameTime.timeScale` for slow motion and pausing.
* `Saving` for progress and options, `Music` for the level's playlist, and `Game.Levels()` for level lists.
* Create entities from prefabs, and add components, scripts, and tags at runtime.
* `@editor`, `@export`, and `@define` preprocessor directives.

```lua
public number jumpStrength = 300
public AudioSource jumpSound = nil

local rigidbody

function Start()
    rigidbody = entity.rigidbody
    Debug.Print("Hello from " .. entity.name)
end

function Update()
    if Input.GetKeyDown(Key.Space) then
        rigidbody:AddImpulse(Vector3(0, jumpStrength, 0))
        if jumpSound ~= nil then jumpSound:Play() end
    end
end

function OnTriggerEnter(other)
    if other:HasTag("Pickup") then
        other:Destroy()
    end
end
```

The full reference is on the [wiki](https://github.com/BenBerke/Tilky-Engine/wiki/Lua-API-Documentation), and its source lives in [`docs/wiki`](docs/wiki/README.md).

---

## 🎯 Classic FPS Kit

The **Classic FPS Kit** is a project template for making a Doom-style game by dragging prefabs onto a map. Pick it when you create a project in the launcher.

* 20 enemies, 9 weapons, pickups, keys, switches, menus, and a HUD.
* Doom's own monster logic at Doom's 35 tics per second, with Doom's movement, weapon bob, and weapon switching.
* Skill levels (including Nightmare), a level picker, secrets, crushers, power-ups, save slots, and Doom cheat codes.
* Feel values exposed as public fields, with Doom's values as defaults.
* Kicking and grenades that work with any weapon, and can each be turned off.
* Blood stains, gibs, and screen blood, with a gore setting in the Options menu.
* Example levels, a blank starting level, a gallery of every prefab, and a gateway showcase.
* Art, sound, and MIDI music from [Freedoom](https://freedoom.github.io/) under a BSD licence.
* Works in Doom units, so Doom's numbers work as they are. Drop in a Doom WAD to swap the art for Doom's.

**Note:** the kit's fuzz shader (the Stealth Worm's shimmer) runs on every level and might slow the game down. You can remove it in **Project Settings > Default Assets > Post Shaders**.

New to the engine? Start with the **[Beginner's Guide](https://github.com/BenBerke/Tilky-Engine/wiki/Beginners-Guide)**.

---

## 🛠 Tech Stack

| Category                      | Technology                            |
| :---------------------------- | :------------------------------------ |
| **Language**                  | C++20                                 |
| **Graphics**                  | OpenGL 4.5, GLAD, Vulkan, volk, VMA, vk-bootstrap, glslang, MoltenVK (macOS) |
| **Windowing and Input**       | SDL3                                  |
| **UI**                        | Dear ImGui, ImGuiColorTextEdit        |
| **Audio**                     | OpenAL, dr_libs, stb_vorbis, ymfm, TinySoundFont |
| **Scripting**                 | Luau                                  |
| **Assets**                    | SDL3_image, FreeType, Assimp, meshoptimizer |
| **Serialization and Logging** | nlohmann/json, spdlog                 |
| **Downloads and Archives**    | cpr, minizip-ng                       |
| **Profiling**                 | Tracy                                 |
| **Maths and Physics**         | Custom, SIMD-accelerated              |
| **Build**                     | CMake, Ninja, vcpkg                   |
| **Releases**                  | GitHub Actions, GitHub Releases, Steam |

---

## 🔧 Building from Source

You only need this if you want to work on the engine itself. To make games, [get it on Steam](https://store.steampowered.com/app/4956400/Tilky_Engine/).

### Prerequisites

* A **C++20 compiler** (MSVC, GCC, or Clang) on Windows, Linux, or macOS.
* **CMake** and **vcpkg**. Dependencies are listed in `vcpkg.json` and installed during configuration.
* A Vulkan driver is optional: Vulkan is loaded at runtime, and the engine falls back to OpenGL without one. On macOS, CMake finds or downloads MoltenVK.
* `glad` and `ImGuiColorTextEdit` are part of the repository in `External/`, while `imgui`, `tracy`, and `luau` are Git submodules.

### Building

```bash
# Clone the repository with its submodules
git clone --recursive https://github.com/BenBerke/Tilky-Engine.git
cd Tilky-Engine

# Configure and build
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=<path-to-vcpkg>/scripts/buildsystems/vcpkg.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target Tilky_All
```

Pass `-DTILKY_ENABLE_TRACY=OFF` to build without the Tracy profiler.

### CMake Targets

| Target             | Description                                             |
| :----------------- | :------------------------------------------------------ |
| `Tilky_Launcher`   | Creates, opens, versions, and launches Tilky projects.  |
| `Tilky_Engine`     | The editor and development runtime.                     |
| `Tilky_Standalone` | The runtime used by exported games.                     |
| `Tilky_All`        | Builds the editor and the standalone runtime.           |

---

## 🗺 Roadmap

<details>
<summary><b>🏁 Completed milestones</b></summary>

* [x] **Sector-Based 3D Renderer** with textured walls, floors, ceilings, sprites, and entities.
* [x] **Multi-Level Sectors** with several floor and ceiling pairs in one sector.
* [x] **Sloped Surfaces** and **RGBA Rendering** with transparency.
* [x] **Quaternion Transform Rotation.**
* [x] **Luau Scripting**, with an embedded script editor, autocomplete, and type checking.
* [x] **Visual UI Editor**, UI layouts, and clickable UI buttons.
* [x] **Integrated Asset Browser.**
* [x] **Custom Physics and Collision**, with a Doom-style blockmap.
* [x] **Standalone Export**, with an encrypted `Data.pak` and per-level asset loading.
* [x] **Engine Version Management** and an **Automated Release Pipeline**.
* [x] **Localization Toolchain** and **Tracy Profiler Instrumentation.**
* [x] **3D Model Support** through Assimp.
* [x] **Flipbook Animation** with a Flipbook Editor.
* [x] **Skyboxes** and **Upper and Lower Wall Textures.**
* [x] **Sector Scripting and Tags.**
* [x] **Advanced Drawing Tools** for sectors.
* [x] **Wiki and Beginner's Guide**, plus an in-editor Guide window.
* [x] **Events and Dispatches**, with doors, lifts, stairs, teleporters, and linedefs.
* [x] **Prefabs** with per-field overrides.
* [x] **Particle Emitter** with surface stains.
* [x] **Pathfinding and Monster AI.**
* [x] **Saving and Music** APIs, and MP3, OGG, FLAC, and MIDI audio.
* [x] **Project Templates** and the **Classic FPS Kit**, downloaded online.
* [x] **Gateways.**
* [x] **Vulkan Renderer**, with MoltenVK on macOS.
* [x] **Docked Editor Workspace** with Map, Scene, and UI panels.
* [x] **Linux and macOS** builds and cross-platform export.
* [x] **Doom WAD Import** of art, sounds, music, and maps.
* [x] **Custom Shaders** with a GLSL editor.
* [x] **Automap.**
* [x] **GPU Wall Building.**
* [x] **Doom-Accurate FPS Kit.**
* [x] **Steam Release.**

</details>

### 🔨 Coming Next: Networking and Multiplayer

* [ ] **Modular networking architecture** for low-latency games.
* [ ] **LAN multiplayer**, with local discovery, matchmaking, and direct-IP connections.
* [ ] **Steam P2P** networking without dedicated servers.

---

## 💛 Support the Engine

If you'd like to help Tilky Engine grow without writing code, you can make a one-time donation or a monthly subscription:

<p>
  <a href="https://github.com/sponsors/BenBerke"><img src="https://img.shields.io/badge/GitHub%20Sponsors-Support-ea4aaa?logo=githubsponsors&logoColor=white" alt="GitHub Sponsors"></a>
  <a href="https://ko-fi.com/benberke"><img src="https://img.shields.io/badge/Ko--fi-Support-FF5E5B?logo=kofi&logoColor=white" alt="Ko-fi"></a>
</p>

Can't donate? That's completely fine! The best way to support the engine is to use it. Make something, leave a review on [Steam](https://store.steampowered.com/app/4956400/Tilky_Engine/), and share your thoughts on [Discord](https://discord.gg/NQa8uFPWaz).

### Sponsors

* RagnarRandom

## 🤝 Contributing and Credits

Contributions are welcome: bug reports, feature requests, documentation, translations, and code.

**Author:** Berke Memioğlu

**Logo:** Çağla Çıralı

**Translations:**

* **Ilya Brezhnev**: Russian & Kazakh
* **ThatGuyMiki**: Polish
* **ZainX38**: Spanish
* **Hex**: Bulgarian
* **Berke Memioğlu**: English & Turkish

## 📄 License

Distributed under the Apache License 2.0. See [`LICENSE`](LICENSE) for details.
