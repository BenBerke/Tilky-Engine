//
// Created by berke on 5/3/2026.
//

#ifndef TILKY_ENGINE_PROJECTMANAGER_H
#define TILKY_ENGINE_PROJECTMANAGER_H

#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace ProjectManager {
    // Window height UI Text's Font Size is measured at, when a project doesn't set one.
    inline constexpr float DEFAULT_UI_REFERENCE_HEIGHT = 1080.0f;

    // Texture pixels per world unit at texture scale to this, when a project doesn't
    // set one. 1 = Doom units: a 128px wall texture is 128 units tall.
    inline constexpr float DEFAULT_TEXELS_PER_UNIT = 32.0f;
    inline constexpr float MIN_TEXELS_PER_UNIT = 0.0000001f;

    // How many times a second scripts' FixedUpdate runs, when a project doesn't
    // set one. 35 is Doom's tic rate, so one FixedUpdate is one Doom tic.
    inline constexpr float DEFAULT_FIXED_UPDATE_RATE = 35.0f;
    inline constexpr float MIN_FIXED_UPDATE_RATE = 1.0f;
    inline constexpr float MAX_FIXED_UPDATE_RATE = 1000.0f;

    // MidiSettings::synth values.
    inline constexpr const char* MIDI_SYNTH_OPL = "opl";
    inline constexpr const char* MIDI_SYNTH_SOUNDFONT = "soundfont";

    // The engine's banks (FindAssetPath paths), used when a project names none.
    inline constexpr const char* DEFAULT_MIDI_SOUNDFONT = "EngineAssets/Midi/GeneralUser-GS.sf2";
    inline constexpr const char* DEFAULT_MIDI_OPL_BANK = "EngineAssets/Midi/Freedoom-GENMIDI.op2";

    // Launches the engine executable with --project <projectFile>. Returns true if
    // the process was successfully spawned.
    // engineDirectory selects which installed copy of the engine to run:
    // - Left empty (the default), this launches whatever copy sits next to the
    //   currently running launcher (GetEngineBasePath()) - the original,
    //   unversioned dev-build behaviour.
    // - Passed explicitly (e.g. GetEngineVersionDirectory(version)), this launches
    //   that specific installed engine version instead.
    bool LaunchEngine(const fs::path &projectFile, const fs::path &engineDirectory = fs::path());

    // Returns the current user's home folder.
    // On Windows this usually comes from the USERPROFILE environment variable.
    // Example:
    // C:\Users\berke
    fs::path GetUserHomeDirectory();

    // Returns Tilky Engine's default projects folder.
    // This is where all user-created Tilky projects are stored.
    // Example:
    // C:\Users\berke\Documents\Tilky Engine\Projects
    fs::path GetDefaultProjectsFolder();

    // Opens an existing project from its project root folder.
    // Parameter:
    // - path should be the root folder of one specific project.
    // - It should be the folder that contains project.tilky.
    // - It should NOT be the project.tilky file itself.
    // - It should NOT be the top-level Projects folder.
    //
    // Example:
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject
    //
    // This function builds the project.tilky path internally, loads the project metadata,
    // then launches the engine with that .tilky file.
    //
    // If the project's "engineVersion" field is set, this launches that exact
    // installed version (see GetEngineVersionDirectory()) and fails - logging an
    // error and returning false without launching anything - if that version is
    // not installed. Callers that let the user pick a project through the launcher
    // UI should check EngineVersionManager::IsVersionInstalled() before offering to
    // open a project at all; this check exists as a safety net, not as the primary
    // "show an Install button" UX (see DrawProjectCard in LauncherApp.cpp).
    // If "engineVersion" is unset (older projects, or projects created before this
    // field existed), this falls back to the original unversioned behaviour and
    // launches whatever engine copy sits next to the running launcher.
    bool OpenProject(const std::filesystem::path &path);

    // Creates the internal files/folders for a new project inside an already-created
    // project root folder.
    // Parameters:
    // - directory should be the root folder of one specific project.
    // - projectName should be the display/name value written into project.tilky.
    //
    // directory should NOT be the top-level Projects folder by itself.
    // directory should NOT be the .tilky file.
    //
    // Example directory:
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject
    //
    // This function creates:
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject\project.tilky
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject\Assets
    //
    // It does NOT create any subfolders inside Assets. Assets of every kind
    // may live in any folder under Assets, so nothing is pre-created at a
    // fixed location.
    //
    // engineVersion is written into project.tilky before the project is opened,
    // so the new project launches in that version. Empty leaves it unpinned.
    void CreateProject(const fs::path &directory, const std::string &projectName, const std::string &engineVersion);

    // Creates a new project folder inside the top-level Projects folder, then creates
    // the actual project files inside it.
    // Parameter:
    // - projectName should be just the project folder/name, not a full path.
    // - It should NOT include ".tilky".
    // - It should NOT be "C:\Users\...\Projects\TestProject".
    // - It should just be something like "TestProject".
    //
    // Example projectName:
    // TestProject
    //
    // This function turns that into parentFolder / projectName, e.g.
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject
    // (an empty parentFolder means GetDefaultProjectsFolder()).
    //
    // Then it calls CreateProject() using that project root folder, passing
    // engineVersion through.
    void CreateProjectDirectory(const fs::path &parentFolder, const std::string &projectName,
                                const std::string &engineVersion);

    // Loads a project's metadata from its project.tilky file and stores the important
    // project paths inside ProjectManager.
    // Parameter:
    // - tilkyEnginePath should be the full path to one project's project.tilky file.
    // - It should NOT be the project root folder.
    // - It should NOT be the top-level Projects folder.
    //
    // Example:
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject\project.tilky
    //
    // After loading, this fills:
    // currentProjectFile    = ...\TestProject\project.tilky
    // currentProjectFolder  = ...\TestProject
    // currentAssetsPath     = ...\TestProject\Assets
    //
    // This also reads the project's "engineVersion" field (empty string if the
    // project predates it) - see GetProjectEngineVersion().
    //
    // Only the Assets folder itself must actually exist on disk for this to
    // succeed - assets may live anywhere under it.
    bool LoadProjectMetaData(const fs::path &path);

    // Returns whether a project has successfully been loaded into ProjectManager.
    // This does not return a file path.
    // Example result:
    // true if C:\Users\berke\Documents\Tilky Engine\Projects\TestProject\project.tilky was loaded successfully.
    bool HasProject();

    // Returns the currently loaded project's .tilky project file.
    // This is the metadata file used to open/load the project.
    // Example:
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject\project.tilky
    fs::path GetProjectFiles();

    // Returns the root folder of the currently loaded project.
    // This is the folder that contains project.tilky and the Assets folder.
    // Example:
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject
    fs::path GetProjectFolder();

    // Returns the Assets folder of the currently loaded project.
    // This folder contains project-specific assets such as levels and textures.
    // Example:
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject\Assets
    fs::path GetAssetsPath();

    // Where Lua's Saving writes while playing in the editor: a Saves folder
    // next to Assets. It isn't an asset folder - the Asset Browser doesn't
    // show it and exports never include it.
    // Example:
    // C:\Users\x\Documents\Tilky Engine\Projects\TestProject\Saves
    fs::path GetProjectSavesPath();

    // Where Saving writes in an exported game: the player's own app-data
    // folder for this game, since the game's install folder may be
    // read-only and is shared by every Windows user. Named after the
    // project, so renaming the project moves its players' saves.
    // Example:
    // C:\Users\bob\AppData\Roaming\TestProject\Saves
    fs::path GetUserSavesPath();

    // Returns the folder where the currently running executable is located.
    // This comes from SDL_GetBasePath(), so in CLion it usually points to the build folder.
    // This is NOT the same as the user's Documents\Tilky Engine folder.
    // Example:
    // C:\Users\x\Desktop\CLion Projects\Tilky Engine\cmake-build-debug
    fs::path GetEngineBasePath();

    // Returns Tilky Engine's user data folder inside Documents\TilkyEngine.
    // This is the parent folder of the Projects folder.
    // Use this for launcher-wide files such as Launcher.tilky.
    // Example:
    // C:\Users\x\Documents\Tilky Engine
    fs::path GetEngineFolder();

    // Returns Launcher.tilky inside Documents\TilkyEngine which stores metadata about the launcher, such as the language
    fs::path GetLauncherVariables();


    // ============================================================================
    // Engine version management (EngineVersionManager support)
    //
    // Installed engine versions live side by side under GetEngineVersionsFolder(),
    // one directory per version, e.g.:
    // C:\Users\x\Documents\Tilky Engine\EngineVersions\0.9.0\Tilky_Engine.exe
    // C:\Users\x\Documents\Tilky Engine\EngineVersions\1.0.0\Tilky_Engine.exe
    //
    // These functions are the single source of truth for that layout - both
    // EngineVersionManager (installing/removing versions) and OpenProject() above
    // (launching a project's pinned version) resolve paths through them so the two
    // can never disagree about where a version lives or what its executable is
    // called.
    // ============================================================================

    // Returns the parent folder that holds every installed engine version.
    // Example:
    // C:\Users\x\Documents\Tilky Engine\EngineVersions
    fs::path GetEngineVersionsFolder();

    // Returns the install directory for one specific engine version. Does not
    // guarantee the version is actually installed there - see
    // IsEngineVersionInstalled().
    // Example:
    // C:\Users\x\Documents\Tilky Engine\EngineVersions\0.9.0
    fs::path GetEngineVersionDirectory(const std::string &version);

    // Returns where Tilky_Engine's executable would be for one specific installed
    // version (Tilky_Engine.exe on Windows, Tilky_Engine with no extension on
    // Linux/macOS - matching the real CMake target output name).
    fs::path GetEngineVersionExecutablePath(const std::string &version);

    // Returns where the Standalone player's executable would be for one specific
    // installed version. Note the real build output is named "Standalone"
    // (Tilky_Standalone's CMake OUTPUT_NAME), not "Tilky_Standalone" - this
    // resolves to the name that's actually produced by the build.
    fs::path GetEngineVersionStandaloneExecutablePath(const std::string &version);

    // True if GetEngineVersionExecutablePath(version) exists on disk. This is a
    // plain filesystem check with no manifest/network involvement - see
    // EngineVersionManager::IsVersionInstalled() for the version manager's own
    // (cached) copy of this same check.
    bool IsEngineVersionInstalled(const std::string &version);

    // Patches just the "engineVersion" field into a project's project.tilky,
    // leaving every other field untouched. Accepts either the project's root
    // folder or its project.tilky file directly. Returns false if the file
    // couldn't be read/parsed/written; does not require the project to be the
    // currently loaded one.
    bool SetProjectEngineVersion(const fs::path &projectFolderOrFile, const std::string &version);

    // Returns the currently loaded project's "last open level" name - the level
    // that was open when the editor last recorded one (see
    // SetLastOpenLevelName()). This is a plain level name with no path or
    // extension, exactly what Editor::LoadLevel()/Editor::currentMap use, read
    // from the "lastOpenLevel" field inside project.tilky. Returns an empty
    // string if no level has been recorded yet, or if no project is currently
    // loaded.
    std::string GetLastOpenLevelName();

    // Patches just the "lastOpenLevel" field into the currently loaded project's
    // project.tilky, leaving every other field untouched - the same one-field
    // patch pattern as SetProjectEngineVersion() above. Returns false if
    // project.tilky couldn't be read/written, or if no project is currently
    // loaded.
    bool SetLastOpenLevelName(const std::string &levelName);

    // The project's level order as saved ("levels" in project.tilky), plain
    // level names like GetLastOpenLevelName(). It can name levels that no
    // longer exist: use LevelManager::OrderedLevelNames().
    const std::vector<std::string>& GetLevelOrder();

    // False for a project saved before it had a level list. An empty list is
    // not the same thing: its project has no level in the list on purpose.
    bool HasLevelOrder();

    // Patches "levels" into the loaded project's project.tilky, the same
    // one-field patch as SetLastOpenLevelName().
    bool SetLevelOrder(const std::vector<std::string> &levelNames);

    // The window height UI Text Font Sizes are given at ("uiReferenceHeight"
    // in project.tilky, default DEFAULT_UI_REFERENCE_HEIGHT). Text is drawn at
    // fontSize * windowHeight / this.
    float GetUIReferenceHeight();

    // Patches "uiReferenceHeight" into the loaded project's project.tilky, the
    // same one-field patch as SetLastOpenLevelName(). Values below 1 become 1.
    bool SetUIReferenceHeight(float height);

    // Whether the UI grows and shrinks with the window ("uiScaleWithScreen"
    // in project.tilky; on in new projects, off in ones saved without it): UI
    // Transform positions and sizes are then pixels at the UI Reference
    // Height too, as Font Sizes always are.
    bool GetUIScaleWithScreen();

    // Patches "uiScaleWithScreen" into the loaded project's project.tilky,
    // the same one-field patch as SetLastOpenLevelName().
    bool SetUIScaleWithScreen(bool scale);

    // Texture pixels per world unit at texture scale 1 ("texelsPerUnit" in
    // project.tilky, default DEFAULT_TEXELS_PER_UNIT). A texture's world size
    // is its pixel size / this, so it keeps its aspect ratio.
    float GetTexelsPerUnit();

    // Patches "texelsPerUnit" into the loaded project's project.tilky, the
    // same one-field patch as SetLastOpenLevelName(). Clamped to
    // MIN_TEXELS_PER_UNIT.
    bool SetTexelsPerUnit(float texelsPerUnit);

    // FixedUpdate calls per second ("fixedUpdateRate" in project.tilky,
    // default DEFAULT_FIXED_UPDATE_RATE, also for projects saved before the
    // setting existed). GameTime.fixedDeltaTime is 1 / this.
    float GetFixedUpdateRate();

    // Patches "fixedUpdateRate" into the loaded project's project.tilky, the
    // same one-field patch as SetTexelsPerUnit(). Clamped to
    // MIN_FIXED_UPDATE_RATE..MAX_FIXED_UPDATE_RATE. Used from the next Play.
    bool SetFixedUpdateRate(float rate);

    // How the project's .mid / .midi sounds are played (project.tilky
    // "midiSynth", "midiSoundFont", "midiOplBank"). Projects without the keys
    // use the SoundFont synth with the engine's GeneralUser GS.
    struct MidiSettings {
        std::string synth = MIDI_SYNTH_SOUNDFONT;
        // Paths in Assets; empty: the engine's default bank.
        std::string soundFont; // .sf2 / .sf3, SoundFont synth
        std::string oplBank;   // GENMIDI lump (.op2), OPL synth
    };

    // A copy; safe on any thread (sounds render on worker threads).
    MidiSettings GetMidiSettings();

    // Patches the three keys into the loaded project's project.tilky, the
    // same one-field patch as SetTexelsPerUnit(). Sounds already loaded keep
    // the old rendering until SoundManager::InvalidateMidiSounds().
    bool SetMidiSettings(const MidiSettings& settings);

    // The graphics API the project's editor and game draw with ("renderer"
    // in project.tilky: "opengl" or "vulkan"). Projects without the key use
    // OpenGL, as every project did before there was a choice.
    std::string GetRenderer();

    // Patches "renderer" into the loaded project's project.tilky, the same
    // one-field patch as SetTexelsPerUnit(). Takes effect the next time the
    // editor starts.
    bool SetRenderer(const std::string& renderer);

    // The exported game's window (project.tilky "windowTitle", "windowIcon").
    // Empty title: the project name, as before the setting existed. Empty
    // icon: the engine's fox. The icon is an .svg path in Assets.
    struct GameWindowSettings {
        std::string title;
        std::string icon;
    };

    GameWindowSettings GetGameWindowSettings();

    // Patches both keys into the loaded project's project.tilky, the same
    // one-field patch as SetTexelsPerUnit(). Used by the next export.
    bool SetGameWindowSettings(const GameWindowSettings& settings);

    // The title the game's window gets: windowTitle, or the project name.
    std::string GetGameWindowTitle();

    std::string GetCurrentLanguageInLauncher();

    // Returns the name of the currently loaded project.
    // This comes from the "name" field inside project.tilky.
    // Example result:
    // TestProject
    std::string GetProjectName();

    // Returns the currently loaded project's pinned engine version, e.g. "0.9.0".
    // This comes from the "engineVersion" field inside project.tilky and is empty
    // for projects that don't have one set yet (see SetProjectEngineVersion()).
    std::string GetProjectEngineVersion();

    // The id of the template the project was made from ("fps-kit"...), from
    // project.tilky's "template" (written by the launcher). Empty for a blank
    // project and for one made before the launcher recorded it.
    std::string GetTemplateId();

    std::filesystem::path GetContentRootPath();

    std::filesystem::path FindAssetPath(const std::filesystem::path& relativePath);

    // The editor's settings, shared by every engine version:
    // C:\Users\x\Documents\Tilky Engine\UserSettings.bson
    fs::path GetUserSettingsPath();

    // Up to 2.2.4 each engine version had its own settings file. The ones that
    // exist: the project's version first, then the others, newest version first.
    std::vector<fs::path> GetPerVersionUserSettingsPaths();
}

#endif //TILKY_ENGINE_PROJECTMANAGER_H