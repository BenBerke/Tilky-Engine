//
// Created by berke on 5/3/2026.
//
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Engine/AssetFS.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#include <windows.h>
#endif

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {
    bool projectLoaded = false;

    fs::path currentProjectFile;
    fs::path currentProjectFolder;
    fs::path currentAssetsPath;

    std::string currentProjectName;
    std::string currentEngineVersion;
    std::string currentLastOpenLevelName;
    std::string currentTemplateId;
    float currentUIReferenceHeight = ProjectManager::DEFAULT_UI_REFERENCE_HEIGHT;
    bool currentUIScaleWithScreen = false;
    float currentTexelsPerUnit = ProjectManager::DEFAULT_TEXELS_PER_UNIT;
    float currentFixedUpdateRate = ProjectManager::DEFAULT_FIXED_UPDATE_RATE;
    std::string currentRenderer = "opengl";
    ProjectManager::GameWindowSettings currentGameWindow;
    std::mutex midiSettingsMutex;
    ProjectManager::MidiSettings currentMidiSettings;
    std::vector<std::string> currentLevelOrder;
    bool currentHasLevelOrder = false;
}

namespace ProjectManager {

    fs::path GetUserHomeDirectory() {
#if _WIN32
        const char* userProfile = std::getenv("USERPROFILE");
#else
        const char* userProfile = std::getenv("HOME");
#endif

        if (userProfile != nullptr) {
            return fs::path(userProfile);
        }

        spdlog::warn("Could not find user home directory. Falling back to current working directory.");
        return fs::current_path();
    }

    fs::path GetDefaultProjectsFolder() {
#ifdef _WIN32
        return GetUserHomeDirectory() / "Documents" / "Tilky Engine" / "Projects";
#else
        const char* xdgDataHome = std::getenv("XDG_DATA_HOME");

        if (xdgDataHome != nullptr) {
            return fs::path(xdgDataHome) / "Tilky Engine" / "Projects";
        }

        return GetUserHomeDirectory() / ".local" / "share" / "Tilky Engine" / "Projects";
#endif
    }

    bool LaunchEngine(const fs::path& projectFile, const fs::path& engineDirectory) {
        const fs::path resolvedEngineDir = engineDirectory.empty() ? GetEngineBasePath() : engineDirectory;

#ifdef _WIN32
        const fs::path engineExe = resolvedEngineDir / "Tilky_Engine.exe";

        std::wstring appPath = engineExe.wstring();

        std::wstring commandLine =
            L"\"" + appPath + L"\" --project \"" + projectFile.wstring() + L"\"";

        std::wstring workingDirectory = resolvedEngineDir.wstring();

        STARTUPINFOW startupInfo{};
        startupInfo.cb = sizeof(startupInfo);

        PROCESS_INFORMATION processInfo{};

        spdlog::info("Launching engine executable: {}", engineExe.string());
        spdlog::info("Opening project file: {}", projectFile.string());

        const BOOL success = CreateProcessW(
            appPath.c_str(),
            commandLine.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            workingDirectory.c_str(),
            &startupInfo,
            &processInfo
        );

        if (!success) {
            spdlog::error(
                "Failed to launch Tilky_Engine.exe. Windows error code: {}. Engine path: {}",
                GetLastError(),
                engineExe.string()
            );
            return false;
        }

        CloseHandle(processInfo.hProcess);
        CloseHandle(processInfo.hThread);

        return true;

#else
        const fs::path engineExe = resolvedEngineDir / "Tilky_Engine";

        const std::string command =
            "\"" + engineExe.string() + "\" --project \"" + projectFile.string() + "\"";

        spdlog::info("Launching engine with command: {}", command);

        const int result = std::system(command.c_str());

        if (result != 0) {
            spdlog::error("Engine process returned non-zero exit code: {}", result);
            return false;
        }

        return true;
#endif
    }

    bool OpenProject(const fs::path& path) {
        fs::path projectFile;

        if (path.extension() == ".tilky") projectFile = path;
        else projectFile = path / "project.tilky";


        std::error_code existsEc;
        if (!fs::exists(projectFile, existsEc)) {
            spdlog::error("Missing .tilky project file at: {}", projectFile.string());
            return false;
        }

        if (!LoadProjectMetaData(projectFile)) {
            spdlog::error("Failed to load project metadata before launching engine: {}", projectFile.string());
            return false;
        }

        if (currentEngineVersion.empty()) {
            // No engine version pinned (project predates EngineVersionManager, or was
            // never assigned one) - fall back to the original behaviour and launch
            // whatever engine copy sits next to the running launcher.
            return LaunchEngine(projectFile);
        }

        if (!IsEngineVersionInstalled(currentEngineVersion)) {
            spdlog::error(
                "Project '{}' requires engine version {}, which is not installed. Expected executable at: {}",
                currentProjectName,
                currentEngineVersion,
                GetEngineVersionExecutablePath(currentEngineVersion).string()
            );
            return false;
        }

        return LaunchEngine(projectFile, GetEngineVersionDirectory(currentEngineVersion));
    }

    void CreateProject(const fs::path& directory, const std::string& projectName, const std::string& engineVersion) {
        const fs::path assetsPath = directory / "Assets";

        bool openProject = true;

        try {
            if (!fs::exists(assetsPath)) {
                if (!fs::create_directories(assetsPath)) {
                    spdlog::critical("Could not create project assets folder: {}", assetsPath.string());
                    openProject = false;
                }
                else spdlog::info("Created project assets folder: {}", assetsPath.string());
            }

            // Levels/Textures/Sounds/Scripts subfolders are intentionally NOT
            // created here anymore: assets are allowed in any folder under
            // Assets, so nothing is pre-created at a fixed, predetermined
            // location. The asset browser creates folders (and levels) on
            // demand wherever the user actually asks for them instead.

            const fs::path dataPath = directory / "project.tilky";

            json projectData;
            projectData["name"] = projectName;
            projectData["assetsFolder"] = "Assets";
            projectData["engineVersion"] = engineVersion; // set before OpenProject() below so the pinned version is the one launched
            projectData["levels"] = json::array();
            projectData["uiScaleWithScreen"] = true;

            std::ofstream file(dataPath);

            if (file.is_open()) {
                file << projectData.dump(4);
                file.close();

                spdlog::info("Created project metadata file: {}", dataPath.string());
            }
            else {
                spdlog::error("Failed to create project metadata file for project '{}': {}", projectName, dataPath.string());
                openProject = false;
            }
        }
        catch (const std::exception& e) {
            spdlog::error("Failed to create project '{}': {}", projectName, e.what());
            openProject = false;
        }

        if (!openProject) {
            spdlog::error("Project '{}' was not opened because project creation failed.", projectName);
            return;
        }

        OpenProject(directory);
    }

    void CreateProjectDirectory(const fs::path& parentFolder, const std::string& projectName,
                                const std::string& engineVersion) {
        const fs::path path = (parentFolder.empty() ? GetDefaultProjectsFolder() : parentFolder) / projectName;

        try {
            if (!fs::exists(path)) {
                if (fs::create_directories(path)) {
                    spdlog::info("Created project folder: {}", path.string());
                    CreateProject(path, projectName, engineVersion);
                }
                else spdlog::error("Failed to create project folder: {}", path.string());
            }
            else {
                spdlog::warn("Project folder already exists. Opening existing project: {}", path.string());
                OpenProject(path);
            }
        }
        catch (const std::exception& e) {
            spdlog::error("Failed to create project directory '{}': {}", path.string(), e.what());
        }
    }

    bool LoadProjectMetaData(const fs::path& tilkyEnginePath) {
        if (!AssetFS::IsFile(tilkyEnginePath)) {
            spdlog::error("Project file does not exist: {}", tilkyEnginePath.string());
            return false;
        }

        std::string fileText;
        if (!AssetFS::ReadFile(tilkyEnginePath, fileText)) {
            spdlog::error("Failed to open project file: {}", tilkyEnginePath.string());
            return false;
        }

        json projectData;

        try { projectData = json::parse(fileText); }
        catch (const std::exception& e) {
            spdlog::error("Failed to parse project file '{}': {}", tilkyEnginePath.string(), e.what());
            return false;
        }

        currentProjectFile = tilkyEnginePath;
        currentProjectFolder = tilkyEnginePath.parent_path();
        currentProjectName = projectData.value("name", currentProjectFolder.filename().string());
        currentEngineVersion = projectData.value("engineVersion", std::string());

        // Empty when the project has never had a level recorded yet (or predates
        // this field). A plain level name, same shape Editor::LoadLevel() and
        // Editor::currentMap use - no path or extension.
        currentLastOpenLevelName = projectData.value("lastOpenLevel", std::string());

        // Which template the launcher made the project from; empty for a
        // blank project or one made before the launcher wrote it.
        currentTemplateId.clear();
        if (const auto made = projectData.find("template"); made != projectData.end() && made->is_object())
            currentTemplateId = made->value("id", std::string());

        // The order of the game's levels; the first is the one it opens.
        currentLevelOrder.clear();
        currentHasLevelOrder = false;
        if (const auto levels = projectData.find("levels"); levels != projectData.end() && levels->is_array()) {
            currentHasLevelOrder = true;

            for (const json& level : *levels)
                if (level.is_string()) currentLevelOrder.push_back(level.get<std::string>());
        }

        currentUIReferenceHeight = (std::max)(1.0f, projectData.value("uiReferenceHeight", DEFAULT_UI_REFERENCE_HEIGHT));
        currentUIScaleWithScreen = projectData.value("uiScaleWithScreen", false);

        currentTexelsPerUnit = (std::max)(MIN_TEXELS_PER_UNIT, projectData.value("texelsPerUnit", DEFAULT_TEXELS_PER_UNIT));

        currentFixedUpdateRate = std::clamp(projectData.value("fixedUpdateRate", DEFAULT_FIXED_UPDATE_RATE), MIN_FIXED_UPDATE_RATE, MAX_FIXED_UPDATE_RATE);

        currentRenderer = projectData.value("renderer", std::string("opengl"));
        if (currentRenderer != "vulkan") currentRenderer = "opengl";

        currentGameWindow.title = projectData.value("windowTitle", std::string());
        currentGameWindow.icon = projectData.value("windowIcon", std::string());

        {
            MidiSettings midi;
            midi.synth = projectData.value("midiSynth", std::string(MIDI_SYNTH_SOUNDFONT));
            if (midi.synth != MIDI_SYNTH_OPL) midi.synth = MIDI_SYNTH_SOUNDFONT;
            midi.soundFont = projectData.value("midiSoundFont", std::string());
            midi.oplBank = projectData.value("midiOplBank", std::string());

            std::lock_guard lock(midiSettingsMutex);
            currentMidiSettings = std::move(midi);
        }

        const std::string assetsFolder = projectData.value("assetsFolder", "Assets");

        currentAssetsPath = currentProjectFolder / assetsFolder;

        // Only Assets itself is required - every asset, levels and scripts
        // included, may live in any folder under it.
        if (!AssetFS::IsDirectory(currentAssetsPath)) {
            spdlog::critical("Project is missing Assets folder: {}", currentAssetsPath.string());
            return false;
        }

        projectLoaded = true;

        spdlog::info("Loaded project metadata: {}", tilkyEnginePath.string());
        spdlog::info("Current project name: {}", currentProjectName);
        spdlog::info("Project assets path: {}", currentAssetsPath.string());
        spdlog::info("Project engine version: {}", currentEngineVersion.empty() ? "(none pinned)" : currentEngineVersion);

        return true;
    }

    bool HasProject() {return projectLoaded;}

    fs::path GetProjectFiles() {return currentProjectFile;}

    fs::path GetProjectFolder() {return currentProjectFolder;}

    fs::path GetAssetsPath() {return currentAssetsPath;}

    fs::path GetProjectSavesPath() {return currentProjectFolder / "Saves";}

    fs::path GetUserSavesPath() {
        // SDL asks for letters, digits and spaces only in the folder name.
        std::string folderName;
        for (const char c : currentProjectName) {
            const unsigned char byte = static_cast<unsigned char>(c);
            if (std::isalnum(byte) || c == ' ' || byte >= 0x80) folderName += c;
        }
        if (folderName.find_first_not_of(' ') == std::string::npos) folderName = "Tilky Game";

        char* prefPath = SDL_GetPrefPath("", folderName.c_str());
        if (prefPath == nullptr) {
            spdlog::error("Couldn't find the user's save folder: {}", SDL_GetError());
            return {};
        }

        const fs::path path = fs::path(reinterpret_cast<const char8_t*>(prefPath)) / "Saves";
        SDL_free(prefPath);
        return path;
    }

    fs::path GetContentRootPath() {
#ifdef TILKY_CONTENT_ROOT
        return fs::path(TILKY_CONTENT_ROOT);
#else
        spdlog::warn("TILKY_CONTENT_ROOT is not defined. Falling back to current working directory.");
        return fs::current_path();
#endif
    }

    fs::path FindAssetPath(const fs::path& relativePath) {
        const fs::path sourcePath = GetContentRootPath() / relativePath;

        const fs::path packagedPath = GetEngineBasePath() / relativePath;

        // An exported game: its own data only, never the source tree.
        if (AssetFS::IsPacked() && AssetFS::CoversPath(packagedPath)) return packagedPath;

        std::error_code sourceExistsEc;
        std::error_code packagedExistsEc;

#ifndef NDEBUG
        if (fs::exists(sourcePath, sourceExistsEc)) {
            return sourcePath;
        }

        if (fs::exists(packagedPath, packagedExistsEc)) {
            return packagedPath;
        }
#else
        if (fs::exists(packagedPath, packagedExistsEc)) {
            return packagedPath;
        }

        if (fs::exists(sourcePath, sourceExistsEc)) {
            return sourcePath;
        }
#endif

        spdlog::error(
            "Asset path not found. Relative path: '{}'. Tried source path '{}' and packaged path '{}'.",
            relativePath.string(),
            sourcePath.string(),
            packagedPath.string()
        );

        return packagedPath;
    }

    fs::path GetEngineBasePath() {
        const char* basePath = SDL_GetBasePath();

        if (basePath == nullptr) {
            spdlog::warn("SDL_GetBasePath returned null. Falling back to current working directory.");
            return fs::current_path();
        }

        return fs::path(basePath);
    }

    fs::path GetEngineFolder() {
        return GetDefaultProjectsFolder().parent_path();
    }

    fs::path GetEngineVersionsFolder() {
        return GetEngineFolder() / "EngineVersions";
    }

    fs::path GetEngineVersionDirectory(const std::string& version) {
        return GetEngineVersionsFolder() / version;
    }

    fs::path GetEngineVersionExecutablePath(const std::string& version) {
#ifdef _WIN32
        return GetEngineVersionDirectory(version) / "Tilky_Engine.exe";
#else
        return GetEngineVersionDirectory(version) / "Tilky_Engine";
#endif
    }

    fs::path GetEngineVersionStandaloneExecutablePath(const std::string& version) {
        // Matches Tilky_Standalone's CMake OUTPUT_NAME ("Standalone"), not the
        // target name - see the note on this function in the header.
#ifdef _WIN32
        return GetEngineVersionDirectory(version) / "Standalone.exe";
#else
        return GetEngineVersionDirectory(version) / "Standalone";
#endif
    }

    bool IsEngineVersionInstalled(const std::string& version) {
        if (version.empty()) return false;

        std::error_code existsEc;
        return fs::exists(GetEngineVersionExecutablePath(version), existsEc);
    }

    bool SetProjectEngineVersion(const fs::path& projectFolderOrFile, const std::string& version) {
        fs::path tilkyFile = projectFolderOrFile;
        if (tilkyFile.extension() != ".tilky") {
            tilkyFile = tilkyFile / "project.tilky";
        }

        std::error_code existsEc;
        if (!fs::exists(tilkyFile, existsEc)) {
            spdlog::error("Cannot set engine version - project file does not exist: {}", tilkyFile.string());
            return false;
        }

        json projectData;

        {
            std::ifstream inFile(tilkyFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set engine version - failed to open project file: {}", tilkyFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set engine version - failed to parse project file '{}': {}", tilkyFile.string(), e.what());
                return false;
            }
        }

        projectData["engineVersion"] = version;

        std::ofstream outFile(tilkyFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set engine version - failed to open project file for writing: {}", tilkyFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        // Keep the in-memory copy consistent if this happens to be the currently
        // loaded project, so callers don't have to re-run LoadProjectMetaData just to
        // see their own write reflected in GetProjectEngineVersion().
        std::error_code equivalentEc;
        if (fs::equivalent(tilkyFile, currentProjectFile, equivalentEc)) {
            currentEngineVersion = version;
        }

        spdlog::info("Set engine version for '{}' to {}", tilkyFile.string(), version);

        return true;
    }

    std::string GetLastOpenLevelName() {
        return currentLastOpenLevelName;
    }

    bool SetLastOpenLevelName(const std::string& levelName) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set last open level - no project is currently loaded.");
            return false;
        }

        json projectData;

        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set last open level - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set last open level - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["lastOpenLevel"] = levelName;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set last open level - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        // This function only ever operates on the currently loaded project (unlike
        // SetProjectEngineVersion, which can target an arbitrary one), so the
        // in-memory copy is always the one to update.
        currentLastOpenLevelName = levelName;

        spdlog::info("Set last open level for '{}' to '{}'", currentProjectName, levelName);

        return true;
    }

    const std::vector<std::string>& GetLevelOrder() {
        return currentLevelOrder;
    }

    bool HasLevelOrder() {
        return currentHasLevelOrder;
    }

    bool SetLevelOrder(const std::vector<std::string>& levelNames) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set level order - no project is currently loaded.");
            return false;
        }

        json projectData;

        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set level order - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set level order - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["levels"] = levelNames;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set level order - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        currentLevelOrder = levelNames;
        currentHasLevelOrder = true;

        return true;
    }

    float GetUIReferenceHeight() {
        return currentUIReferenceHeight;
    }

    bool SetUIReferenceHeight(const float height) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set UI reference height - no project is currently loaded.");
            return false;
        }

        const float clamped = (std::max)(1.0f, height);
        json projectData;

        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set UI reference height - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set UI reference height - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["uiReferenceHeight"] = clamped;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set UI reference height - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        currentUIReferenceHeight = clamped;
        return true;
    }

    bool GetUIScaleWithScreen() {
        return currentUIScaleWithScreen;
    }

    bool SetUIScaleWithScreen(const bool scale) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set UI scaling - no project is currently loaded.");
            return false;
        }

        json projectData;

        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set UI scaling - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set UI scaling - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["uiScaleWithScreen"] = scale;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set UI scaling - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        currentUIScaleWithScreen = scale;
        return true;
    }

    float GetTexelsPerUnit() {
        return currentTexelsPerUnit;
    }

    bool SetTexelsPerUnit(const float texelsPerUnit) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set texels per unit - no project is currently loaded.");
            return false;
        }

        const float clamped = (std::max)(MIN_TEXELS_PER_UNIT, texelsPerUnit);
        json projectData;

        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set texels per unit - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set texels per unit - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["texelsPerUnit"] = clamped;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set texels per unit - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        currentTexelsPerUnit = clamped;
        return true;
    }

    float GetFixedUpdateRate() {
        return currentFixedUpdateRate;
    }

    bool SetFixedUpdateRate(const float rate) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set the fixed update rate - no project is currently loaded.");
            return false;
        }

        const float clamped = std::clamp(rate, MIN_FIXED_UPDATE_RATE, MAX_FIXED_UPDATE_RATE);
        json projectData;

        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set the fixed update rate - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set the fixed update rate - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["fixedUpdateRate"] = clamped;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set the fixed update rate - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        currentFixedUpdateRate = clamped;
        return true;
    }

    MidiSettings GetMidiSettings() {
        std::lock_guard lock(midiSettingsMutex);
        return currentMidiSettings;
    }

    bool SetMidiSettings(const MidiSettings& settings) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set the MIDI settings - no project is currently loaded.");
            return false;
        }

        MidiSettings value = settings;
        if (value.synth != MIDI_SYNTH_OPL) value.synth = MIDI_SYNTH_SOUNDFONT;

        json projectData;
        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set the MIDI settings - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set the MIDI settings - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["midiSynth"] = value.synth;
        projectData["midiSoundFont"] = value.soundFont;
        projectData["midiOplBank"] = value.oplBank;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set the MIDI settings - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        std::lock_guard lock(midiSettingsMutex);
        currentMidiSettings = std::move(value);
        return true;
    }

    GameWindowSettings GetGameWindowSettings() {
        return currentGameWindow;
    }

    bool SetGameWindowSettings(const GameWindowSettings& settings) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set the game window settings - no project is currently loaded.");
            return false;
        }

        json projectData;
        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set the game window settings - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set the game window settings - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["windowTitle"] = settings.title;
        projectData["windowIcon"] = settings.icon;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set the game window settings - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        currentGameWindow = settings;
        return true;
    }

    std::string GetGameWindowTitle() {
        return currentGameWindow.title.empty() ? currentProjectName : currentGameWindow.title;
    }

    std::string GetRenderer() {
        return currentRenderer;
    }

    bool SetRenderer(const std::string& renderer) {
        if (currentProjectFile.empty()) {
            spdlog::error("Cannot set the renderer - no project is currently loaded.");
            return false;
        }

        const std::string value = renderer == "vulkan" ? "vulkan" : "opengl";
        json projectData;

        {
            std::ifstream inFile(currentProjectFile);
            if (!inFile.is_open()) {
                spdlog::error("Cannot set the renderer - failed to open project file: {}", currentProjectFile.string());
                return false;
            }

            try { inFile >> projectData; }
            catch (const std::exception& e) {
                spdlog::error("Cannot set the renderer - failed to parse project file '{}': {}", currentProjectFile.string(), e.what());
                return false;
            }
        }

        projectData["renderer"] = value;

        std::ofstream outFile(currentProjectFile);
        if (!outFile.is_open()) {
            spdlog::error("Cannot set the renderer - failed to open project file for writing: {}", currentProjectFile.string());
            return false;
        }

        outFile << projectData.dump(4);
        outFile.close();

        currentRenderer = value;
        return true;
    }

    fs::path GetLauncherVariables() { return GetEngineFolder() / "Launcher.tilky";}

    std::string GetCurrentLanguageInLauncher() {
        const fs::path configPath = GetLauncherVariables();

        std::error_code configExistsEc;
        if (!fs::exists(configPath, configExistsEc)) {
            spdlog::warn("Launcher config not found. Falling back to English. Expected path: {}", configPath.string());
            return "en";
        }

        std::ifstream file(configPath);

        if (!file.is_open()) {
            spdlog::error("Could not open launcher config. Falling back to English. Path: {}", configPath.string());
            return "en";
        }

        try {
            json configData;
            file >> configData;

            const std::string language = configData.value("lang", "en");

            spdlog::info("Loaded launcher language setting: {}", language);

            return language;
        }
        catch (const std::exception& e) {
            spdlog::error("Failed to read launcher config. Falling back to English. Error: {}", e.what());
            return "en";
        }
    }

    std::string GetProjectName() { return currentProjectName;}

    std::string GetProjectEngineVersion() { return currentEngineVersion;}

    std::string GetTemplateId() { return currentTemplateId; }

    fs::path GetUserSettingsPath() { return GetEngineFolder() / "UserSettings.bson"; }

    std::vector<fs::path> GetPerVersionUserSettingsPaths() {
        // "2.10.1" -> {2, 10, 1}; empty for names that are no version. Compares by number.
        const auto ParseVersion = [](const std::string& name) {
            std::vector<unsigned long> parts;
            std::istringstream stream(name);
            for (std::string part; std::getline(stream, part, '.');) {
                if (part.empty() || part.size() > 9 || !std::ranges::all_of(part, [](const unsigned char c) { return std::isdigit(c) != 0; }))
                    return std::vector<unsigned long>{};
                parts.push_back(std::stoul(part));
            }
            while (!parts.empty() && parts.size() < 3) parts.push_back(0);
            return parts;
        };

        const std::vector<unsigned long> current = ParseVersion(GetProjectEngineVersion());

        std::vector<std::pair<std::vector<unsigned long>, fs::path>> found;
        std::error_code ec;
        for (fs::directory_iterator it(GetEngineVersionsFolder(), ec), end; !ec && it != end; it.increment(ec)) {
            std::vector<unsigned long> version = ParseVersion(it->path().filename().string());
            if (version.empty()) continue;

            fs::path settings = it->path() / "UserSettings.bson";
            if (std::error_code existsEc; fs::is_regular_file(settings, existsEc)) found.emplace_back(std::move(version), std::move(settings));
        }
        std::ranges::sort(found, [&](const auto& a, const auto& b) {
            if ((a.first == current) != (b.first == current)) return a.first == current;
            return a.first > b.first;
        });

        std::vector<fs::path> paths;
        for (auto& [version, path] : found) paths.push_back(std::move(path));
        return paths;
    }
}