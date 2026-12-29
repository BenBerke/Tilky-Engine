//
// Created by berke on 5/4/2026.
//
#include "Headers/Launcher/LauncherApp.hpp"
#include "Headers/Editor/Widgets/SearchCombo.hpp"
#include "Headers/Editor/Widgets/EditorStyle.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <optional>
#include <string>
#include <vector>

#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Launcher/EngineVersionManager.hpp"
#include "Headers/Launcher/ProjectTemplates.hpp"
#include "Headers/Launcher/OnlineTemplates.hpp"
#include "Headers/Launcher/SampleProjectManager.hpp"
#include "Headers/Launcher/NetworkSettings.hpp"
#include "Headers/Project/FileDialogs.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_timer.h>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include <nlohmann/json.hpp>
#include <SDL3_image/SDL_image.h>
#include <spdlog/spdlog.h>

using json = nlohmann::json;

namespace {
    // EngineVersionManager.hpp declares both a namespace and a class named
    // EngineVersionManager (the spec for this feature explicitly asked for "class
    // EngineVersionManager"), which makes call sites read as the fairly repetitive
    // EngineVersionManager::EngineVersionManager::Instance(). This file calls into it
    // often enough (the project card and the version-manager modal below) that a
    // short local alias is worth it.
    EngineVersionManager::EngineVersionManager& EVM() {
        return EngineVersionManager::EngineVersionManager::Instance();
    }

    // Same idea for the sample-project installer.
    SampleProjectManager::SampleProjectManager& Samples() {
        return SampleProjectManager::SampleProjectManager::Instance();
    }

    // And for the online project templates.
    OnlineTemplates::Manager& OnlineTemplateManager() {
        return OnlineTemplates::Manager::Instance();
    }

    // ============================================================================
    // Core window / renderer state (existing)
    // ============================================================================
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;

    bool quitRequested = false;
    bool rendererVSyncEnabled = false;

    constexpr Uint64 TARGET_FRAME_NS = SDL_NS_PER_SECOND / 60;

    // Guards Update()/Destroy() against a Start() that bailed out early (SDL_Init or
    // window/renderer creation failure): without this, the main loop in LauncherMain.cpp
    // would still call Update() on a null window, and Destroy() would still call into an
    // ImGui context/backend that was never created.
    bool launcherStarted = false;

    fs::path pendingProjectToOpen;

    SDL_Texture* logo = nullptr;

    int windowWidth = 1080, windowHeight = 960;

    constexpr int DEFAULT_LAUNCHER_WIDTH  = 1080;
    constexpr int DEFAULT_LAUNCHER_HEIGHT = 960;

    constexpr int MIN_LAUNCHER_WIDTH  = 640;
    constexpr int MIN_LAUNCHER_HEIGHT = 480;

    // Keep space for titlebar/borders/taskbar and avoid spawning edge-to-edge.
    constexpr int LAUNCHER_WINDOW_MARGIN = 80;

    // The launcher-variables JSON owned by LauncherMain.cpp. We keep a pointer to it for
    // the whole Start()..Destroy() lifetime and both read from and write into it directly
    // (window geometry, sort mode, imported project paths, per-project pin/last-opened data).
    json* launcherVariables = nullptr;

    bool wantOpenSettingsPopup = false;
    char proxyUrlBuffer[1024]{};
    bool proxyEnabledSetting = false;
    std::string settingsValidationError;

    constexpr size_t PROJECT_NAME_MAX_LENGTH = 128;
    constexpr float TOAST_DURATION_SECONDS = 3.5f;

    std::map<std::string, std::string> languages;

    // ============================================================================
    // Project model
    // ============================================================================
    enum class SortMode {
        RecentlyOpened = 0,
        Name = 1,
        DateModified = 2
    };

    struct ProjectEntry {
        std::string name;
        fs::path folderPath;
        fs::path tilkyFilePath;
        fs::file_time_type lastModified{};
        bool isImported = false;
        bool isMissing = false;
        bool isPinned = false;
        long long lastOpenedUnix = 0;
        std::string requiredEngineVersion; // "engineVersion" from project.tilky; empty = unpinned (dev fallback)
    };

    enum class ToastLevel { Info, Success, Warning, Error };

    struct Toast {
        std::string message;
        ToastLevel level = ToastLevel::Info;
        float remainingSeconds = 0.0f;
    };

    std::vector<ProjectEntry> projectEntries;
    std::vector<ProjectEntry*> visibleProjectEntries;
    bool projectListDirty = true;
    bool visibleProjectListDirty = true;

    char searchBuffer[128] = {};
    bool focusSearchBoxRequested = false;

    SortMode currentSortMode = SortMode::RecentlyOpened;

    fs::path selectedProjectPath;

    fs::path projectPendingDelete;
    bool projectPendingDeleteIsImported = false;
    bool wantOpenDeleteConfirmPopup = false;

    bool wantOpenNewProjectPopup = false;
    std::array<char, PROJECT_NAME_MAX_LENGTH> newProjectNameBuffer{};
    // Folder the new project is created in; starts at the last one used.
    std::array<char, 1024> newProjectLocationBuffer{};
    std::string newProjectValidationError;
    std::string newProjectSelectedVersion; // engine version to pin the new project to; empty = leave unset

    bool wantOpenRenamePopup = false;
    fs::path projectBeingRenamed;
    std::array<char, PROJECT_NAME_MAX_LENGTH> renameBuffer{};
    std::string renameValidationError;

    // ============================================================================
    // Engine version manager modal
    // ============================================================================
    bool wantOpenEngineVersionsPopup = false;
    // When set, the modal was opened from a specific project's card ("Change
    // Version") and installed rows grow a "Use for this project" button. When empty,
    // it was opened from the top bar and the modal is pure install/remove management.
    fs::path engineVersionsModalTargetProject;

    bool wantOpenRemoveVersionConfirmPopup = false;
    std::string versionPendingRemoval;
    std::vector<std::string> versionPendingRemovalReferencingProjects;
    bool versionPendingRemovalProcessRunning = false;

    // ============================================================================
    // Create Project window: Blank, the templates bundled with the chosen engine
    // version or downloaded (see ProjectTemplates, OnlineTemplates) and the
    // downloadable showcase and tech demo projects (see SampleProjectManager)
    // ============================================================================
    // samples.json entries the "Showcase Project" and "3D Tech Demo" buttons install.
    constexpr const char* SHOWCASE_SAMPLE_ID = "tilky-showcase";
    constexpr const char* TECH_DEMO_SAMPLE_ID = "tilky-tech-demo";

    std::vector<ProjectTemplates::TemplateInfo> newProjectTemplates;
    // Engine version newProjectTemplates was read for; empty optional = read again.
    std::optional<std::string> newProjectTemplatesVersion;
    // OnlineTemplates revision newProjectTemplates was read at.
    std::uint64_t newProjectTemplatesRevision = 0;
    // Create was pressed on an online template that wasn't downloaded yet: the
    // project is created when its download finishes. Empty templateId = none.
    struct PendingTemplateCreate {
        std::string templateId;
        std::string projectName;
        std::string engineVersion;
        fs::path parentFolder;
    };
    PendingTemplateCreate pendingTemplateCreate;
    // A project being extracted from a template on a worker thread, so a big
    // template doesn't freeze the launcher. The worker writes success,
    // projectPath and error, then sets done; the UI reads them only after.
    struct TemplateCreateJob {
        std::string projectName;
        std::atomic<float> fraction{0.0f};
        std::atomic<bool> done{false};
        bool success = false;
        fs::path projectPath;
        std::string error;
    };
    std::shared_ptr<TemplateCreateJob> templateCreateJob; // null = none running
    std::string newProjectSelectedTemplateId; // empty = Blank
    std::map<fs::path, SDL_Texture*> templateThumbnails; // nullptr = failed to load
    bool closeNewProjectPopupRequested = false;

    std::vector<Toast> toasts;

    std::mutex dialogResultMutex;
    std::optional<fs::path> pendingImportResult;
    std::optional<fs::path> pendingLocateResult;
    std::optional<fs::path> pendingLocationResult;
    fs::path projectBeingLocated;

    // ============================================================================
    // Forward declarations (definitions are ordered for readability further below,
    // not for call order, since everything here is mutually-referencing).
    // ============================================================================
    void ClampLauncherWindowSizeToDisplay(int desiredWidth, int desiredHeight);
    void CenterLauncherWindowOnDisplay();
    bool WriteLuaAutocompleteConfig(const fs::path& projectPath);
    bool RefreshLanguages();

    bool IsFilesystemSafeName(const std::string& name);
    std::string ValidateNewProjectName(const std::string& rawName, const fs::path& parentFolder);
    std::string ValidateNewProjectLocation(const std::string& rawLocation, fs::path& outFolder);
    std::string ValidateDisplayName(const std::string& rawName);

    std::string ToLowerCopy(const std::string& s);
    bool CaseInsensitiveLess(const std::string& a, const std::string& b);

    std::string NormalizedKey(const fs::path& p);
    void LoadProjectMeta(ProjectEntry& entry);
    void SaveProjectMetaField(const fs::path& folderPath, const std::string& field, const json& value);

    std::vector<ProjectEntry> DiscoverLocalProjects();
    void MigrateProjectList();
    bool IsProjectListed(const fs::path& folderPath);
    void AddProjectToList(const fs::path& folderPath, bool createdByLauncher);
    void RemoveProjectFromList(const fs::path& folderPath);
    std::vector<ProjectEntry> LoadListedProjects();
    void RefreshProjectList();
    void RebuildVisibleProjectList();

    void MarkProjectOpened(const ProjectEntry& entry);
    void RequestOpenProject(const ProjectEntry& entry);
    // Shared gate for every "open this project" entry point (the card's Open button
    // and its double-click-to-open Selectable): if the project has a pinned engine
    // version that isn't installed, opens the Engine Versions modal scoped to that
    // project instead of launching anything. Returns true if it actually requested an
    // open (i.e. RequestOpenProject() ran).
    bool TryOpenProject(const ProjectEntry& entry);

    std::string FormatRelativeTime(long long unixSeconds);
    std::string FormatFileSize(std::uint64_t bytes);

    void PushToast(std::string message, ToastLevel level);
    void UpdateToasts(float deltaSeconds);
    ImVec4 ToastColor(ToastLevel level);
    void DrawToasts();

    void RevealInFileManager(const fs::path& path);

    fs::path NearestExistingFolder(fs::path folder);
    void TriggerImportProjectDialog();
    void ProcessPendingImport();

    void TriggerLocateProjectDialog(const fs::path& missingFolder);
    void ProcessPendingLocate();

    void DrawBackgroundLogo();

    void DrawTopBar();
    void DrawSettingsModal();
    void RequestSettingsPopup();
    void DrawNewProjectModal();
    void DrawTemplateTiles();
    void DrawSamplesSection();
    SDL_Texture* GetTemplateThumbnail(const fs::path& file);
    void ReleaseTemplateThumbnails();
    void RequestNewProjectPopup();
    void DrawRenameModal();
    void DrawDeleteConfirmModal();
    void DrawEngineVersionsModal();
    void DrawRemoveVersionConfirmModal();
    void PushEngineVersionInstallToasts();
    void HandleSampleInstallEvents();
    std::string LocalizedInstallPhaseLabel(EngineVersionManager::InstallPhase phase);
    void DrawVersionProgressInline(const EngineVersionManager::InstallProgress& progress);
    void DrawProjectCard(ProjectEntry& entry, float cardWidth);
    void DrawProjectList(float availableHeight);
    void DrawFooter();
    void HandleGlobalShortcuts();

    // ============================================================================
    // Window placement (existing logic, Clamp now takes a desired size so a persisted
    // window size can be restored instead of always resetting to the hardcoded default)
    // ============================================================================
    void ClampLauncherWindowSizeToDisplay(const int desiredWidth, const int desiredHeight) {
        windowWidth  = desiredWidth;
        windowHeight = desiredHeight;

        const SDL_DisplayID display = SDL_GetPrimaryDisplay();
        if (display == 0) {
            spdlog::warn("Failed to get primary display: {}", SDL_GetError());
            return;
        }

        SDL_Rect usableBounds{};
        if (!SDL_GetDisplayUsableBounds(display, &usableBounds)) {
            spdlog::warn("Failed to get display usable bounds: {}", SDL_GetError());
            return;
        }

        const int maxWidth = std::max(
            MIN_LAUNCHER_WIDTH,
            usableBounds.w - LAUNCHER_WINDOW_MARGIN
        );

        const int maxHeight = std::max(
            MIN_LAUNCHER_HEIGHT,
            usableBounds.h - LAUNCHER_WINDOW_MARGIN
        );

        windowWidth = std::clamp(desiredWidth, MIN_LAUNCHER_WIDTH, maxWidth);
        windowHeight = std::clamp(desiredHeight, MIN_LAUNCHER_HEIGHT, maxHeight);
    }

    void CenterLauncherWindowOnDisplay() {
        const SDL_DisplayID display = SDL_GetPrimaryDisplay();
        if (display == 0) {
            SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
            return;
        }

        SDL_Rect usableBounds{};
        if (!SDL_GetDisplayUsableBounds(display, &usableBounds)) {
            SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
            return;
        }

        const int x = usableBounds.x + (usableBounds.w - windowWidth) / 2;
        const int y = usableBounds.y + (usableBounds.h - windowHeight) / 2;

        SDL_SetWindowPosition(window, x, y);
    }

    // ============================================================================
    // Lua autocomplete config
    // ============================================================================
    // Points LuaLS (VS Code etc.) at the API stub the engine regenerates into
    // <project>/.luals every time scripting initializes. The stub itself
    // appears the first time the project is opened in the engine.
    bool WriteLuaAutocompleteConfig(const fs::path& projectPath) {
        const fs::path luarcFile = projectPath / ".luarc.json";

        std::ofstream file(luarcFile, std::ios::trunc);

        if (!file) {
            spdlog::error("Failed to write Lua autocomplete config: {}", luarcFile.string());
            return false;
        }

        file <<
            "{\n"
            "  \"workspace.library\": [\n"
            "    \"./.luals\"\n"
            "  ],\n"
            "  \"workspace.checkThirdParty\": false\n"
            "}\n";

        spdlog::info("Wrote Lua autocomplete config: {}", luarcFile.string());

        return true;
    }

    // ============================================================================
    // Localisation language list (existing, unchanged)
    // ============================================================================
    bool RefreshLanguages() {
        languages.clear();

        const fs::path languagesPath =
            ProjectManager::FindAssetPath(fs::path("EngineAssets") / "Local");

        if (!fs::exists(languagesPath)) {
            spdlog::critical("Languages folder does not exists at {}", languagesPath.string());
            return false;
        }

        for (const auto& entry : fs::directory_iterator(languagesPath)) {
            if (!entry.is_regular_file()) {
                continue;
            }

            if (entry.path().extension() != ".json") {
                continue;
            }

            const std::string languageCode =
                entry.path().stem().string();

            std::string displayName = languageCode;

            try {
                std::ifstream file(entry.path());

                if (file.is_open()) {
                    json languageJson;
                    file >> languageJson;

                    displayName = languageJson.value("language.name", languageCode);
                }
            }
            catch (const std::exception& e) {
                spdlog::error("Failed to read language file: {} {}", entry.path().string(), e.what());
            }

            languages[languageCode] = displayName;
        }

        return true;
    }

    // ============================================================================
    // Project-name validation
    // ============================================================================
    bool IsFilesystemSafeName(const std::string& name) {
        if (name.empty()) return false;

        if (std::isspace(static_cast<unsigned char>(name.front())) ||
            std::isspace(static_cast<unsigned char>(name.back())) ||
            name.front() == '.' || name.back() == '.') {
            return false;
        }

        static const std::string illegalChars = R"(<>:"/\|?*)";
        for (const unsigned char c : name) {
            if (c < 32) return false; // control characters
            if (illegalChars.find(static_cast<char>(c)) != std::string::npos) return false;
        }

        // Reserved Windows device names (case-insensitive), rejected on every platform
        // so a project created on Linux/macOS still opens cleanly if shared to Windows.
        static const std::array<std::string, 22> reservedNames = {
            "CON", "PRN", "AUX", "NUL",
            "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
            "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
        };

        std::string upperName = name;
        std::transform(upperName.begin(), upperName.end(), upperName.begin(),
            [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });

        for (const auto& reserved : reservedNames) {
            if (upperName == reserved) return false;
        }

        return true;
    }

    std::string ValidateNewProjectName(const std::string& rawName, const fs::path& parentFolder) {
        std::string name = rawName;
        while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.erase(name.begin());
        while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();

        if (name.empty()) {
            return Localisation::Get("launcher.invalid_name_empty");
        }

        if (!IsFilesystemSafeName(name)) {
            return Localisation::Get("launcher.invalid_name_chars");
        }

        std::error_code ec;
        const fs::path candidateFolder = parentFolder / name;
        if (fs::exists(candidateFolder, ec)) {
            return Localisation::Get("launcher.invalid_name_duplicate");
        }

        return {};
    }

    // The Location field of Create Project: a full folder path. Doesn't need
    // to exist yet (creating the project makes it). Returns an error message,
    // or empty with outFolder set.
    std::string ValidateNewProjectLocation(const std::string& rawLocation, fs::path& outFolder) {
        std::string location = rawLocation;
        while (!location.empty() && std::isspace(static_cast<unsigned char>(location.front()))) location.erase(location.begin());
        while (!location.empty() && std::isspace(static_cast<unsigned char>(location.back()))) location.pop_back();

        if (location.empty()) return Localisation::Get("launcher.invalid_location_empty");

        const fs::path folder = fs::path(location).lexically_normal();
        if (!folder.is_absolute()) return Localisation::Get("launcher.invalid_location_relative");

        std::error_code ec;
        if (fs::exists(folder, ec) && !fs::is_directory(folder, ec)) {
            return Localisation::Get("launcher.invalid_location_not_folder");
        }

        outFolder = folder;
        return {};
    }

    std::string ValidateDisplayName(const std::string& rawName) {
        std::string name = rawName;
        while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.erase(name.begin());
        while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();

        if (name.empty()) {
            return Localisation::Get("launcher.invalid_name_empty");
        }

        return {};
    }

    // ============================================================================
    // Small string helpers
    // ============================================================================
    std::string ToLowerCopy(const std::string& s) {
        std::string result = s;
        std::transform(result.begin(), result.end(), result.begin(),
            [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return result;
    }

    bool CaseInsensitiveLess(const std::string& a, const std::string& b) {
        return ToLowerCopy(a) < ToLowerCopy(b);
    }

    // ============================================================================
    // Per-project persisted metadata (pinned / last-opened), stored in the shared
    // launcher-variables JSON under "projectMeta", keyed by normalized folder path.
    // ============================================================================
    std::string NormalizedKey(const fs::path& p) {
        std::error_code ec;
        fs::path normalized = fs::absolute(p, ec);
        if (ec) normalized = p;
        return normalized.lexically_normal().generic_string();
    }

    void LoadProjectMeta(ProjectEntry& entry) {
        entry.isPinned = false;
        entry.lastOpenedUnix = 0;

        if (launcherVariables == nullptr) return;
        if (!launcherVariables->contains("projectMeta")) return;

        const json& metaRoot = (*launcherVariables)["projectMeta"];
        if (!metaRoot.is_object()) return;

        const std::string key = NormalizedKey(entry.folderPath);
        if (!metaRoot.contains(key)) return;

        const json& entryMeta = metaRoot[key];
        entry.isPinned = entryMeta.value("pinned", false);
        entry.lastOpenedUnix = entryMeta.value("lastOpened", static_cast<long long>(0));
    }

    void SaveProjectMetaField(const fs::path& folderPath, const std::string& field, const json& value) {
        if (launcherVariables == nullptr) return;

        if (!launcherVariables->contains("projectMeta") || !(*launcherVariables)["projectMeta"].is_object()) {
            (*launcherVariables)["projectMeta"] = json::object();
        }

        const std::string key = NormalizedKey(folderPath);
        (*launcherVariables)["projectMeta"][key][field] = value;
    }

    // ============================================================================
    // Project discovery
    // ============================================================================
    std::vector<ProjectEntry> DiscoverLocalProjects() {
        std::vector<ProjectEntry> result;
        const fs::path projectsRoot = ProjectManager::GetDefaultProjectsFolder();

        if (!fs::exists(projectsRoot)) return result;

        for (const auto& dirEntry : fs::directory_iterator(projectsRoot)) {
            if (!dirEntry.is_directory()) continue;

            fs::path tilkyFile;
            for (const auto& fileEntry : fs::directory_iterator(dirEntry.path())) {
                if (fileEntry.is_regular_file() && fileEntry.path().extension() == ".tilky") {
                    tilkyFile = fileEntry.path();
                    break;
                }
            }

            if (tilkyFile.empty()) continue; // not a project folder, skip quietly

            ProjectEntry entry;
            entry.folderPath = dirEntry.path();
            entry.tilkyFilePath = tilkyFile;

            std::ifstream file(tilkyFile);
            if (file.is_open()) {
                try {
                    json data = json::parse(file);
                    entry.name = data.value("name", dirEntry.path().filename().string());
                    entry.requiredEngineVersion = data.value("engineVersion", std::string());
                }
                catch (const std::exception& e) {
                    spdlog::error("Failed to parse project file '{}': {}", tilkyFile.string(), e.what());
                    entry.name = dirEntry.path().filename().string() + " (corrupted)";
                }
            } else {
                entry.name = dirEntry.path().filename().string() + " (unreadable)";
            }

            std::error_code timeEc;
            entry.lastModified = fs::last_write_time(tilkyFile, timeEc);

            result.push_back(std::move(entry));
        }

        return result;
    }

    // ============================================================================
    // The project list: "projects" in the launcher variables, one folder path per
    // project, like Unity Hub's list. It is the only place projects come from;
    // nothing is scanned on start. projectMeta "created" marks the projects the
    // launcher made itself: those can be renamed and deleted, the others
    // (imported) only removed from the list.
    // ============================================================================
    constexpr const char* PROJECT_LIST_KEY = "projects";

    json& ProjectList() {
        json& list = (*launcherVariables)[PROJECT_LIST_KEY];
        if (!list.is_array()) list = json::array();
        return list;
    }

    bool IsCreatedByLauncher(const fs::path& folderPath) {
        if (launcherVariables == nullptr) return false;
        const auto metaRoot = launcherVariables->find("projectMeta");
        if (metaRoot == launcherVariables->end() || !metaRoot->is_object()) return false;
        const auto meta = metaRoot->find(NormalizedKey(folderPath));
        if (meta == metaRoot->end() || !meta->is_object()) return false;
        return meta->value("created", false);
    }

    bool IsProjectListed(const fs::path& folderPath) {
        if (launcherVariables == nullptr) return false;
        const std::string key = NormalizedKey(folderPath);
        for (const json& item : ProjectList()) {
            if (item.is_string() && NormalizedKey(fs::path(item.get<std::string>())) == key) return true;
        }
        return false;
    }

    void AddProjectToList(const fs::path& folderPath, const bool createdByLauncher) {
        if (launcherVariables == nullptr) return;
        if (createdByLauncher) SaveProjectMetaField(folderPath, "created", true);
        if (IsProjectListed(folderPath)) return;
        ProjectList().push_back(folderPath.lexically_normal().string());
    }

    void RemoveProjectFromList(const fs::path& folderPath) {
        if (launcherVariables == nullptr) return;
        const std::string key = NormalizedKey(folderPath);
        json& list = ProjectList();
        list.erase(
            std::remove_if(list.begin(), list.end(), [&](const json& item) {
                return item.is_string() && NormalizedKey(fs::path(item.get<std::string>())) == key;
            }),
            list.end()
        );
    }

    // Launchers before the project list scanned Documents/Tilky Engine/Projects
    // on every start and kept imported projects in "importedProjects". The first
    // time this launcher runs, both go into the list once; after that the folder
    // is never scanned again. "importedProjects" is left as it was.
    void MigrateProjectList() {
        if (launcherVariables == nullptr) return;
        const auto existing = launcherVariables->find(PROJECT_LIST_KEY);
        if (existing != launcherVariables->end() && existing->is_array()) return;

        (*launcherVariables)[PROJECT_LIST_KEY] = json::array();

        try {
            for (const ProjectEntry& entry : DiscoverLocalProjects()) AddProjectToList(entry.folderPath, true);
        } catch (const std::exception& e) {
            spdlog::error("Failed to scan the default projects folder for the project list: {}", e.what());
        }

        const auto imported = launcherVariables->find("importedProjects");
        if (imported != launcherVariables->end() && imported->is_array()) {
            for (const json& item : *imported) {
                if (item.is_string()) AddProjectToList(fs::path(item.get<std::string>()), false);
            }
        }

        spdlog::info("Created the launcher's project list with {} projects", ProjectList().size());
    }

    std::vector<ProjectEntry> LoadListedProjects() {
        std::vector<ProjectEntry> result;
        if (launcherVariables == nullptr) return result;

        for (const auto& pathValue : ProjectList()) {
            if (!pathValue.is_string()) continue;

            ProjectEntry entry;
            entry.folderPath = fs::path(pathValue.get<std::string>());
            entry.isImported = !IsCreatedByLauncher(entry.folderPath);

            std::error_code ec;
            if (fs::exists(entry.folderPath, ec) && fs::is_directory(entry.folderPath, ec)) {
                for (const auto& fileEntry : fs::directory_iterator(entry.folderPath, ec)) {
                    if (fileEntry.is_regular_file() && fileEntry.path().extension() == ".tilky") {
                        entry.tilkyFilePath = fileEntry.path();
                        break;
                    }
                }
            }

            if (entry.tilkyFilePath.empty()) {
                entry.isMissing = true;
                entry.name = entry.folderPath.filename().string();
            } else {
                std::ifstream file(entry.tilkyFilePath);
                if (file.is_open()) {
                    try {
                        json data = json::parse(file);
                        entry.name = data.value("name", entry.folderPath.filename().string());
                        entry.requiredEngineVersion = data.value("engineVersion", std::string());
                    }
                    catch (const std::exception& e) {
                        spdlog::error("Failed to parse project file '{}': {}", entry.tilkyFilePath.string(), e.what());
                        entry.name = entry.folderPath.filename().string() + " (corrupted)";
                    }
                } else {
                    entry.name = entry.folderPath.filename().string() + " (unreadable)";
                }
                std::error_code timeEc;
                entry.lastModified = fs::last_write_time(entry.tilkyFilePath, timeEc);
            }

            result.push_back(std::move(entry));
        }

        return result;
    }

    void RefreshProjectList() {
        projectEntries.clear();

        try {
            projectEntries = LoadListedProjects();

            for (auto& entry : projectEntries) {
                LoadProjectMeta(entry);
            }
        }
        catch (const std::exception& e) {
            spdlog::error("Failed to refresh project list: {}", e.what());
            PushToast(Localisation::Get("launcher.toast_scan_failed"), ToastLevel::Error);
        }

        if (launcherVariables != nullptr) {
            (*launcherVariables)["projectCount"] = static_cast<int>(projectEntries.size());
        }

        projectListDirty = false;
        visibleProjectListDirty = true;
    }

    void MarkProjectOpened(const ProjectEntry& entry) {
        const auto now = std::chrono::system_clock::now();
        const long long epochSeconds =
            std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
        SaveProjectMetaField(entry.folderPath, "lastOpened", epochSeconds);
    }

    void RequestOpenProject(const ProjectEntry& entry) {
        pendingProjectToOpen = entry.folderPath;
        MarkProjectOpened(entry);
        quitRequested = true;
    }

    bool TryOpenProject(const ProjectEntry& entry) {
        if (entry.requiredEngineVersion.empty() || !EVM().IsVersionInstalled(entry.requiredEngineVersion)) {
            // Don't launch anything - point the user at installing the exact version
            // this project needs instead. Scoping the modal to this project surfaces
            // a "Use for this project" button once it's installed, so this doubles as
            // the entry point for fixing a project that got re-pointed at a version
            // that was since removed.
            engineVersionsModalTargetProject = entry.folderPath;
            wantOpenEngineVersionsPopup = true;
            PushToast(
                Localisation::Get("launcher.toast_engine_version_required") + " " + entry.requiredEngineVersion,
                ToastLevel::Warning
            );
            return false;
        }

        RequestOpenProject(entry);
        return true;
    }

    // ============================================================================
    // Relative time formatting ("3 hours ago", etc.)
    // ============================================================================
    std::string FormatRelativeTime(const long long unixSeconds) {
        if (unixSeconds <= 0) {
            return Localisation::Get("launcher.never_opened");
        }

        const auto now = std::chrono::system_clock::now();
        const auto then = std::chrono::system_clock::time_point(std::chrono::seconds(unixSeconds));
        long long deltaSeconds = std::chrono::duration_cast<std::chrono::seconds>(now - then).count();
        if (deltaSeconds < 0) deltaSeconds = 0;

        if (deltaSeconds < 90) return Localisation::Get("launcher.time_just_now");

        const long long minutes = deltaSeconds / 60;
        if (minutes < 60) return std::to_string(minutes) + " " + Localisation::Get("launcher.time_minutes_ago");

        const long long hours = minutes / 60;
        if (hours < 24) return std::to_string(hours) + " " + Localisation::Get("launcher.time_hours_ago");

        const long long days = hours / 24;
        if (days < 30) return std::to_string(days) + " " + Localisation::Get("launcher.time_days_ago");

        const long long months = days / 30;
        if (months < 12) return std::to_string(months) + " " + Localisation::Get("launcher.time_months_ago");

        const long long years = months / 12;
        return std::to_string(years) + " " + Localisation::Get("launcher.time_years_ago");
    }

    // ============================================================================
    // Byte-size formatting ("142.3 MB", etc.) for engine version download sizes
    // ============================================================================
    std::string FormatFileSize(const std::uint64_t bytes) {
        static constexpr const char* UNITS[] = {"B", "KB", "MB", "GB", "TB"};
        static constexpr int UNIT_COUNT = 5;

        double size = static_cast<double>(bytes);
        int unitIndex = 0;

        while (size >= 1024.0 && unitIndex < UNIT_COUNT - 1) {
            size /= 1024.0;
            ++unitIndex;
        }

        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), unitIndex == 0 ? "%.0f %s" : "%.1f %s", size, UNITS[unitIndex]);
        return std::string(buffer);
    }

    // ============================================================================
    // Toast notifications
    // ============================================================================
    void PushToast(std::string message, const ToastLevel level) {
        Toast toast;
        toast.message = std::move(message);
        toast.level = level;
        toast.remainingSeconds = TOAST_DURATION_SECONDS;
        toasts.push_back(std::move(toast));

        constexpr size_t MAX_TOASTS = 5;
        if (toasts.size() > MAX_TOASTS) {
            toasts.erase(toasts.begin(), toasts.begin() + static_cast<long>(toasts.size() - MAX_TOASTS));
        }
    }

    void UpdateToasts(const float deltaSeconds) {
        for (auto& toast : toasts) {
            toast.remainingSeconds -= deltaSeconds;
        }

        toasts.erase(
            std::remove_if(toasts.begin(), toasts.end(),
                [](const Toast& t) { return t.remainingSeconds <= 0.0f; }),
            toasts.end()
        );
    }

    ImVec4 ToastColor(const ToastLevel level) {
        switch (level) {
            case ToastLevel::Success: return ImVec4(0.20f, 0.55f, 0.30f, 0.95f);
            case ToastLevel::Warning: return ImVec4(0.65f, 0.50f, 0.10f, 0.95f);
            case ToastLevel::Error:   return ImVec4(0.60f, 0.18f, 0.18f, 0.95f);
            case ToastLevel::Info:
            default:                  return ImVec4(0.20f, 0.20f, 0.24f, 0.95f);
        }
    }

    void DrawToasts() {
        if (toasts.empty()) return;

        constexpr float PADDING = 16.0f;
        constexpr float TOAST_WIDTH = 320.0f;
        constexpr float TOAST_GAP = 8.0f;

        float cursorY = static_cast<float>(windowHeight) - PADDING;

        for (int i = static_cast<int>(toasts.size()) - 1; i >= 0; --i) {
            const Toast& toast = toasts[i];

            const ImVec2 textSize = ImGui::CalcTextSize(toast.message.c_str(), nullptr, false, TOAST_WIDTH - 24.0f);
            const float toastHeight = textSize.y + 20.0f;

            cursorY -= toastHeight;

            ImGui::SetNextWindowPos(ImVec2(static_cast<float>(windowWidth) - TOAST_WIDTH - PADDING, cursorY));
            ImGui::SetNextWindowSize(ImVec2(TOAST_WIDTH, toastHeight));
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ToastColor(toast.level));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);

            const std::string toastId = "##toast" + std::to_string(i);
            ImGui::Begin(toastId.c_str(), nullptr,
                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings);

            ImGui::PushTextWrapPos(TOAST_WIDTH - 12.0f);
            ImGui::TextUnformatted(toast.message.c_str());
            ImGui::PopTextWrapPos();

            ImGui::End();

            ImGui::PopStyleVar();
            ImGui::PopStyleColor();

            cursorY -= TOAST_GAP;
        }
    }

    // ============================================================================
    // Reveal-in-file-manager (cross platform shell-out)
    // ============================================================================
    void RevealInFileManager(const fs::path& path) {
        std::error_code ec;
        if (!fs::exists(path, ec)) {
            PushToast(Localisation::Get("launcher.toast_path_missing"), ToastLevel::Warning);
            return;
        }

        const std::string pathStr = path.string();

#if defined(_WIN32)
        const std::string command = "explorer \"" + pathStr + "\"";
#elif defined(__APPLE__)
        const std::string command = "open \"" + pathStr + "\"";
#else
        const std::string command = "xdg-open \"" + pathStr + "\"";
#endif

        const int result = std::system(command.c_str());
        if (result != 0) {
            // On Windows in particular, explorer.exe frequently returns non-zero even when
            // it opened successfully, so this is a warning rather than a user-facing error.
            spdlog::warn("Reveal-in-file-manager command returned exit code {} for path: {}", result, pathStr);
        }
    }

    // ============================================================================
    // Import Existing Project / Locate Project - the system folder picker
    // (FileDialogs). It answers on its own thread; the result waits for the
    // next frame.
    // ============================================================================

    // folder, or the closest parent of it that exists (a missing project's
    // folder, or a Location that hasn't been made yet).
    fs::path NearestExistingFolder(fs::path folder) {
        std::error_code ec;
        while (!folder.empty() && !fs::is_directory(folder, ec) && folder.has_parent_path() && folder.parent_path() != folder) {
            folder = folder.parent_path();
        }
        return folder;
    }

    void TriggerImportProjectDialog() {
        FileDialogs::PickFolderAsync(window, ProjectManager::GetDefaultProjectsFolder(), [](std::optional<fs::path> picked) {
            if (!picked.has_value()) return;
            std::lock_guard<std::mutex> lock(dialogResultMutex);
            pendingImportResult = std::move(picked);
        });
    }

    void ProcessPendingImport() {
        std::optional<fs::path> pickedFolder;
        {
            std::lock_guard<std::mutex> lock(dialogResultMutex);
            if (!pendingImportResult.has_value()) return;
            pickedFolder = pendingImportResult;
            pendingImportResult.reset();
        }

        std::error_code ec;
        fs::path tilkyFile;
        for (const auto& fileEntry : fs::directory_iterator(*pickedFolder, ec)) {
            if (fileEntry.is_regular_file() && fileEntry.path().extension() == ".tilky") {
                tilkyFile = fileEntry.path();
                break;
            }
        }

        if (tilkyFile.empty()) {
            PushToast(Localisation::Get("launcher.toast_import_invalid"), ToastLevel::Error);
            return;
        }

        if (launcherVariables == nullptr) return;

        if (IsProjectListed(*pickedFolder)) {
            PushToast(Localisation::Get("launcher.toast_already_imported"), ToastLevel::Warning);
            return;
        }

        AddProjectToList(*pickedFolder, false);
        PushToast(Localisation::Get("launcher.toast_project_imported"), ToastLevel::Success);
        projectListDirty = true;
    }

    void TriggerLocateProjectDialog(const fs::path& missingFolder) {
        projectBeingLocated = missingFolder;
        FileDialogs::PickFolderAsync(window, NearestExistingFolder(missingFolder), [](std::optional<fs::path> picked) {
            if (!picked.has_value()) return;
            std::lock_guard<std::mutex> lock(dialogResultMutex);
            pendingLocateResult = std::move(picked);
        });
    }

    void ProcessPendingLocate() {
        std::optional<fs::path> newFolder;
        {
            std::lock_guard<std::mutex> lock(dialogResultMutex);
            if (!pendingLocateResult.has_value()) return;
            newFolder = pendingLocateResult;
            pendingLocateResult.reset();
        }

        std::error_code ec;
        bool hasTilky = false;
        for (const auto& fileEntry : fs::directory_iterator(*newFolder, ec)) {
            if (fileEntry.is_regular_file() && fileEntry.path().extension() == ".tilky") {
                hasTilky = true;
                break;
            }
        }

        if (!hasTilky) {
            PushToast(Localisation::Get("launcher.toast_import_invalid"), ToastLevel::Error);
            return;
        }

        if (launcherVariables != nullptr) {
            const std::string oldKey = NormalizedKey(projectBeingLocated);
            const std::string newKey = NormalizedKey(*newFolder);

            if (IsProjectListed(*newFolder)) RemoveProjectFromList(projectBeingLocated);
            else {
                for (auto& item : ProjectList()) {
                    if (item.is_string() && NormalizedKey(fs::path(item.get<std::string>())) == oldKey) {
                        item = newFolder->lexically_normal().string();
                        break;
                    }
                }
            }

            // Pinned / last opened / created follow the project to its new folder.
            const auto metaRoot = launcherVariables->find("projectMeta");
            if (metaRoot != launcherVariables->end() && metaRoot->is_object() && oldKey != newKey &&
                metaRoot->contains(oldKey) && !metaRoot->contains(newKey)) {
                (*metaRoot)[newKey] = (*metaRoot)[oldKey];
                metaRoot->erase(oldKey);
            }
        }

        PushToast(Localisation::Get("launcher.toast_project_located"), ToastLevel::Success);
        projectBeingLocated.clear();
        projectListDirty = true;
    }

    // ============================================================================
    // Style
    // ============================================================================
    void DrawBackgroundLogo() {
        if (logo == nullptr) return;

        constexpr float logoWidth = 600.0f, logoHeight = 600.0f;
        const SDL_FRect logoRect = {
            static_cast<float>(windowWidth) / 2.0f - logoWidth / 2.0f,
            static_cast<float>(windowHeight) / 2.0f - logoHeight / 2.0f,
            logoWidth,
            logoHeight
        };

        SDL_RenderTexture(renderer, logo, nullptr, &logoRect);
    }

    // ============================================================================
    // Top bar: create / import / refresh + search + sort
    // ============================================================================
    void DrawTopBar() {
        if (ImGui::Button(Localisation::Get("launcher.create_project").c_str())) RequestNewProjectPopup();

        ImGui::SameLine();
        if (ImGui::Button(Localisation::Get("launcher.import_project").c_str())) {
            TriggerImportProjectDialog();
        }

        ImGui::SameLine();
        if (ImGui::Button(Localisation::Get("launcher.refresh").c_str())) {
            projectListDirty = true;
        }

        ImGui::SameLine();
        if (ImGui::Button(Localisation::Get("launcher.evm_manage_versions").c_str())) {
            engineVersionsModalTargetProject.clear();
            wantOpenEngineVersionsPopup = true;
        }

        ImGui::SameLine();
        if (ImGui::Button((Localisation::Get("launcher.settings") + "###launcher_settings_button").c_str())) RequestSettingsPopup();

        ImGui::Spacing();
        ImGui::TextUnformatted(Localisation::Get("launcher.projects").c_str());
        ImGui::Spacing();

        if (focusSearchBoxRequested) {
            ImGui::SetKeyboardFocusHere();
            focusSearchBoxRequested = false;
        }
        ImGui::SetNextItemWidth(260.0f);
        if (ImGui::InputTextWithHint("##search", Localisation::Get("launcher.search_placeholder").c_str(),
            searchBuffer, sizeof(searchBuffer))) {
            visibleProjectListDirty = true;
        }

        ImGui::SameLine();

        static const char* sortLabelKeys[] = {
            "launcher.sort_recent", "launcher.sort_name", "launcher.sort_modified"
        };
        static const char* sortModeStrings[] = { "recent", "name", "modified" };

        const int sortIndex = static_cast<int>(currentSortMode);
        const std::string currentSortLabel = Localisation::Get(sortLabelKeys[sortIndex]);

        ImGui::SetNextItemWidth(200.0f);
        if (SearchCombo::Begin("##sort_mode", currentSortLabel.c_str())) {
            for (int i = 0; i < 3; ++i) {
                const bool isSelected = (i == sortIndex);
                if (SearchCombo::Item(Localisation::Get(sortLabelKeys[i]).c_str(), isSelected)) {
                    currentSortMode = static_cast<SortMode>(i);
                    visibleProjectListDirty = true;
                    if (launcherVariables != nullptr) {
                        (*launcherVariables)["sortMode"] = sortModeStrings[i];
                    }
                }
            }
            SearchCombo::End();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
    }

    void RequestSettingsPopup() {
        if (launcherVariables == nullptr) return;
        std::ranges::fill(proxyUrlBuffer, '\0');
        const std::string proxyUrl = launcherVariables->value("proxyUrl", std::string());
        std::snprintf(proxyUrlBuffer, sizeof(proxyUrlBuffer), "%s", proxyUrl.c_str());
        proxyEnabledSetting = launcherVariables->value("proxyEnabled", false);
        settingsValidationError.clear();
        wantOpenSettingsPopup = true;
    }

    void DrawSettingsModal() {
        const std::string popupId = Localisation::Get("launcher.settings_title") + "###launcher_settings_modal";
        if (wantOpenSettingsPopup) {
            ImGui::OpenPopup(popupId.c_str());
            wantOpenSettingsPopup = false;
        }

        if (!ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

        ImGui::TextUnformatted(Localisation::Get("launcher.settings_proxy").c_str());
        ImGui::Checkbox((Localisation::Get("launcher.settings_proxy_enable") + "###launcher_proxy_enabled").c_str(), &proxyEnabledSetting);
        ImGui::SetNextItemWidth(520.0f);
        ImGui::InputTextWithHint("##proxy_url", "http://127.0.0.1:7890", proxyUrlBuffer, sizeof(proxyUrlBuffer));

        if (!settingsValidationError.empty()) {
            ImGui::Spacing();
            ImGui::TextWrapped("%s", settingsValidationError.c_str());
        }

        ImGui::Separator();
        if (ImGui::Button(Localisation::Get("common.save").c_str())) {
            if (proxyEnabledSetting && std::string(proxyUrlBuffer).empty()) {
                settingsValidationError = Localisation::Get("launcher.settings_error_proxy_empty");
            } else {
                (*launcherVariables)["proxyEnabled"] = proxyEnabledSetting;
                (*launcherVariables)["proxyUrl"] = std::string(proxyUrlBuffer);
                LauncherNetwork::SetProxyConfiguration(proxyEnabledSetting, std::string(proxyUrlBuffer));
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(Localisation::Get("common.cancel").c_str())) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // ============================================================================
    // New Project modal: pick Blank or a template, name the project and pin an
    // engine version - or install the showcase or tech demo from the bottom section.
    // ============================================================================
    // Where Create Project starts: the folder the last project was created in,
    // or Documents/Tilky Engine/Projects.
    fs::path LastProjectLocation() {
        if (launcherVariables != nullptr) {
            const auto last = launcherVariables->find("lastProjectLocation");
            if (last != launcherVariables->end() && last->is_string() && !last->get<std::string>().empty()) {
                return fs::path(last->get<std::string>());
            }
        }
        return ProjectManager::GetDefaultProjectsFolder();
    }

    // A project the launcher just made: listed, and its folder becomes the
    // next Create Project's starting location.
    void RememberCreatedProject(const fs::path& projectFolder) {
        if (launcherVariables == nullptr) return;
        AddProjectToList(projectFolder, true);
        (*launcherVariables)["lastProjectLocation"] = projectFolder.parent_path().lexically_normal().string();
    }

    void RequestNewProjectPopup() {
        std::ranges::fill(newProjectNameBuffer, '\0');
        std::ranges::fill(newProjectLocationBuffer, '\0');
        std::snprintf(newProjectLocationBuffer.data(), newProjectLocationBuffer.size(), "%s",
                      LastProjectLocation().lexically_normal().string().c_str());
        newProjectValidationError.clear();
        wantOpenNewProjectPopup = true;
    }

    void TriggerProjectLocationDialog() {
        FileDialogs::PickFolderAsync(window, NearestExistingFolder(fs::path(newProjectLocationBuffer.data())), [](std::optional<fs::path> picked) {
            if (!picked.has_value()) return;
            std::lock_guard<std::mutex> lock(dialogResultMutex);
            pendingLocationResult = std::move(picked);
        });
    }

    void ProcessPendingLocation() {
        std::optional<fs::path> picked;
        {
            std::lock_guard<std::mutex> lock(dialogResultMutex);
            if (!pendingLocationResult.has_value()) return;
            picked = std::move(pendingLocationResult);
            pendingLocationResult.reset();
        }

        std::ranges::fill(newProjectLocationBuffer, '\0');
        std::snprintf(newProjectLocationBuffer.data(), newProjectLocationBuffer.size(), "%s", picked->string().c_str());
        newProjectValidationError.clear();
    }

    // The Location field, as a folder, or empty while it isn't a usable path.
    fs::path CurrentProjectLocation() {
        fs::path folder;
        if (!ValidateNewProjectLocation(newProjectLocationBuffer.data(), folder).empty()) return {};
        return folder;
    }

    SDL_Texture* GetTemplateThumbnail(const fs::path& file) {
        const auto it = templateThumbnails.find(file);
        if (it != templateThumbnails.end()) return it->second;

        SDL_Texture* texture = IMG_LoadTexture(renderer, file.string().c_str());
        if (texture == nullptr) spdlog::warn("Failed to load template thumbnail {}: {}", file.string(), SDL_GetError());
        templateThumbnails[file] = texture;
        return texture;
    }

    void ReleaseTemplateThumbnails() {
        for (const auto& [file, texture] : templateThumbnails) {
            if (texture != nullptr) SDL_DestroyTexture(texture);
        }
        templateThumbnails.clear();
    }

    // One selectable tile per choice, Blank first, wrapping to the window width.
    void DrawTemplateTiles() {
        // The tiles follow the engine-version picker: each version offers the
        // templates it shipped with.
        // Online templates arrive (and download) in the background: read again
        // when they change too.
        const std::uint64_t onlineRevision = OnlineTemplateManager().GetRevision();
        if (newProjectTemplatesVersion != newProjectSelectedVersion || newProjectTemplatesRevision != onlineRevision) {
            newProjectTemplates = ProjectTemplates::DiscoverTemplates(newProjectSelectedVersion);
            newProjectTemplatesVersion = newProjectSelectedVersion;
            newProjectTemplatesRevision = onlineRevision;
            ReleaseTemplateThumbnails();

            const bool stillOffered = std::ranges::any_of(newProjectTemplates,
                [](const ProjectTemplates::TemplateInfo& t) { return t.id == newProjectSelectedTemplateId; });
            if (!stillOffered) newProjectSelectedTemplateId.clear();
        }

        ImGui::TextUnformatted(Localisation::Get("launcher.templates_heading").c_str());
        if (OnlineTemplateManager().IsManifestLoading()) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", Localisation::Get("launcher.templates_checking_online").c_str());
        } else if (const std::optional<std::string> onlineError = OnlineTemplateManager().GetManifestError()) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", Localisation::Get("launcher.templates_offline").c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", onlineError->c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(Localisation::Get("launcher.evm_retry").c_str())) OnlineTemplateManager().RefreshManifestAsync();
        }

        constexpr ImVec2 thumbSize(144.0f, 81.0f);
        const float tileWidth = thumbSize.x + 8.0f;
        const float tileHeight = thumbSize.y + ImGui::GetTextLineHeight() + 12.0f;
        // Fixed, not fitted to the width: the window auto-resizes to its content.
        constexpr int perRow = 4;

        const auto drawTile = [&](const int index, const std::string& id, const std::string& name, const fs::path& thumbnail) {
            if (index % perRow != 0) ImGui::SameLine();

            ImGui::PushID(id.empty() ? "##blank" : id.c_str());
            const bool selected = (id == newProjectSelectedTemplateId);
            // A Selectable closes the popup it's in unless told not to.
            if (ImGui::Selectable("##tile", selected, ImGuiSelectableFlags_NoAutoClosePopups, ImVec2(tileWidth, tileHeight)))
                newProjectSelectedTemplateId = id;

            ImDrawList* drawList = ImGui::GetWindowDrawList();
            const ImVec2 tileMin = ImGui::GetItemRectMin();
            const ImVec2 thumbMin(tileMin.x + 4.0f, tileMin.y + 4.0f);
            const ImVec2 thumbMax(thumbMin.x + thumbSize.x, thumbMin.y + thumbSize.y);

            SDL_Texture* texture = thumbnail.empty() ? nullptr : GetTemplateThumbnail(thumbnail);
            if (texture != nullptr) {
                drawList->AddImage(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture)), thumbMin, thumbMax);
            } else {
                drawList->AddRectFilled(thumbMin, thumbMax, IM_COL32(45, 45, 45, 255), 4.0f);
            }

            const ImVec2 labelPos(thumbMin.x, thumbMax.y + 4.0f);
            drawList->PushClipRect(labelPos, ImVec2(thumbMax.x, labelPos.y + ImGui::GetTextLineHeight()), true);
            drawList->AddText(labelPos, ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
            drawList->PopClipRect();

            ImGui::PopID();
        };

        drawTile(0, std::string(), Localisation::Get("launcher.template_blank"), fs::path());
        for (size_t i = 0; i < newProjectTemplates.size(); ++i) {
            const ProjectTemplates::TemplateInfo& info = newProjectTemplates[i];
            drawTile(static_cast<int>(i) + 1, info.id, info.name, info.thumbnailFile);
        }

        std::string description = Localisation::Get("launcher.template_blank_description");
        for (const ProjectTemplates::TemplateInfo& info : newProjectTemplates) {
            if (info.id != newProjectSelectedTemplateId) continue;
            description = info.description;
            if (info.needsDownload) {
                std::string note = Localisation::Get("launcher.template_needs_download");
                if (info.downloadSize > 0) note += " (" + FormatFileSize(info.downloadSize) + ")";
                description += description.empty() ? note : "\n" + note;
            }
        }
        if (!description.empty()) {
            // Wrapped to the tile row, or a long description would widen the
            // auto-sized window past the launcher.
            const float rowWidth = perRow * tileWidth + (perRow - 1) * ImGui::GetStyle().ItemSpacing.x;
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rowWidth);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextUnformatted(description.c_str());
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
        }

        ImGui::Spacing();
    }

    // The Showcase row while samples.json is loading, failed or doesn't list it.
    void DrawShowcaseUnavailable() {
        ImGui::BeginDisabled();
        ImGui::Button(Localisation::Get("launcher.showcase_button").c_str());
        ImGui::EndDisabled();
        ImGui::SameLine();

        if (Samples().IsManifestLoading()) {
            ImGui::TextDisabled("%s", Localisation::Get("launcher.samples_checking").c_str());
        } else if (const std::optional<std::string> manifestError = Samples().GetManifestError()) {
            ImGui::TextDisabled("%s", Localisation::Get("launcher.samples_manifest_error").c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", manifestError->c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(Localisation::Get("launcher.evm_retry").c_str())) Samples().RefreshManifestAsync();
        } else {
            ImGui::TextDisabled("%s", Localisation::Get("launcher.showcase_unavailable").c_str());
        }
    }

    // One downloadable project: its button (or progress), size and description.
    void DrawSampleRow(const SampleProjectManager::SampleInfo& sample, const char* buttonKey) {
        ImGui::PushID(sample.id.c_str());

        const bool installing = Samples().IsInstalling(sample.id);
        const SampleProjectManager::InstallProgress progress =
            installing ? Samples().GetInstallProgress(sample.id) : SampleProjectManager::InstallProgress{};

        if (installing) {
            DrawVersionProgressInline(progress);
            ImGui::SameLine();
            if (ImGui::SmallButton(Localisation::Get("common.cancel").c_str())) Samples().CancelInstall(sample.id);
        } else {
            // Installing again never overwrites: the copy lands next to the
            // existing folder as "<name> (2)".
            if (ImGui::Button(Localisation::Get(buttonKey).c_str())) {
                fs::path location;
                const std::string locationError = ValidateNewProjectLocation(newProjectLocationBuffer.data(), location);
                if (!locationError.empty()) newProjectValidationError = locationError;
                else {
                    newProjectValidationError.clear();
                    Samples().Install(sample.id, location);
                }
            }

            if (sample.sizeBytes > 0) {
                ImGui::SameLine();
                ImGui::TextDisabled("(%s)", FormatFileSize(sample.sizeBytes).c_str());
            }
            if (sample.installed) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", Localisation::Get("launcher.samples_already_installed").c_str());
            }
        }

        if (!sample.description.empty()) ImGui::TextWrapped("%s", sample.description.c_str());

        if (progress.phase == SampleProjectManager::InstallPhase::Failed && !progress.errorMessage.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.35f, 0.35f, 1.0f));
            ImGui::TextWrapped("%s", progress.errorMessage.c_str());
            ImGui::PopStyleColor();
        }

        ImGui::PopID();
    }

    // The showcase and the tech demo are downloaded as-is (see
    // SampleProjectManager); they don't use the name or engine version picked above.
    void DrawSamplesSection() {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const std::vector<SampleProjectManager::SampleInfo> samples = Samples().GetSamples(CurrentProjectLocation());
        const auto find = [&samples](const char* id) {
            return std::ranges::find(samples, std::string(id), &SampleProjectManager::SampleInfo::id);
        };

        const auto showcase = find(SHOWCASE_SAMPLE_ID);
        if (showcase != samples.end()) DrawSampleRow(*showcase, "launcher.showcase_button");
        else DrawShowcaseUnavailable();

        // Left out until samples.json lists it: the Showcase row already says
        // when the list is loading or couldn't be reached.
        const auto techDemo = find(TECH_DEMO_SAMPLE_ID);
        if (techDemo != samples.end()) {
            ImGui::Spacing();
            DrawSampleRow(*techDemo, "launcher.tech_demo_button");
        }
    }

    // Starts extracting a template that's on disk into a new project on a
    // worker thread; FinishTemplateCreateJob opens it once that's done.
    void StartCreateFromTemplate(const ProjectTemplates::TemplateInfo& info, const fs::path& parentFolder,
                                 const std::string& projectName, const std::string& engineVersion) {
        if (templateCreateJob) return;

        newProjectValidationError.clear();

        auto job = std::make_shared<TemplateCreateJob>();
        job->projectName = projectName;
        templateCreateJob = job;

        // Detached: the job lives in the shared_ptr, so the launcher may drop
        // its reference (e.g. on exit) without waiting for the extraction.
        std::thread([job, info, parentFolder, projectName, engineVersion] {
            fs::path projectPath;
            std::string error;
            const bool success = ProjectTemplates::CreateProjectFromTemplate(
                info, parentFolder, projectName, engineVersion, projectPath, error,
                [&job](const float fraction) { job->fraction.store(fraction); });

            if (!success) spdlog::error("Creating project '{}' from template {} failed: {}", projectName, info.id, error);

            job->success = success;
            job->projectPath = std::move(projectPath);
            job->error = std::move(error);
            job->done.store(true);
        }).detach();
    }

    // Called every frame: once the template job is done, opens the new project
    // and closes the Create Project window, or shows why it failed.
    void FinishTemplateCreateJob() {
        if (!templateCreateJob || !templateCreateJob->done.load()) return;

        const std::shared_ptr<TemplateCreateJob> job = std::move(templateCreateJob);
        templateCreateJob.reset();

        if (!job->success) {
            newProjectValidationError = Localisation::Get("launcher.template_create_failed") + " " + job->error;
            return;
        }

        WriteLuaAutocompleteConfig(job->projectPath);
        RememberCreatedProject(job->projectPath);
        ProjectManager::OpenProject(job->projectPath);

        PushToast(Localisation::Get("launcher.toast_project_created"), ToastLevel::Success);

        std::ranges::fill(newProjectNameBuffer, '\0');

        newProjectValidationError.clear();
        selectedProjectPath = job->projectPath;
        projectListDirty = true;
        closeNewProjectPopupRequested = true;
    }

    // Next to the Create button while an online template downloads; creates the
    // project once the download is done. Called inside the Create Project popup.
    void DrawPendingTemplateCreate() {
        for (const OnlineTemplates::DownloadOutcomeEvent& event : OnlineTemplateManager().PollDownloadEvents()) {
            if (event.id != pendingTemplateCreate.templateId) continue;

            const PendingTemplateCreate pending = pendingTemplateCreate;
            pendingTemplateCreate = {};

            if (!event.success) {
                newProjectValidationError = Localisation::Get("launcher.template_download_failed") + " " + event.errorMessage;
                continue;
            }

            const std::vector<ProjectTemplates::TemplateInfo> templates = ProjectTemplates::DiscoverTemplates(pending.engineVersion);
            const auto info = std::ranges::find(templates, pending.templateId, &ProjectTemplates::TemplateInfo::id);
            if (info == templates.end() || info->needsDownload) {
                newProjectValidationError = Localisation::Get("launcher.template_download_failed") + " " + pending.templateId;
                continue;
            }
            StartCreateFromTemplate(*info, pending.parentFolder, pending.projectName, pending.engineVersion);
        }

        if (templateCreateJob) {
            EngineVersionManager::InstallProgress progress;
            progress.phase = EngineVersionManager::InstallPhase::Extracting;
            progress.fraction = templateCreateJob->fraction.load();
            ImGui::SameLine();
            DrawVersionProgressInline(progress);
            return;
        }

        if (pendingTemplateCreate.templateId.empty()) return;

        ImGui::SameLine();
        DrawVersionProgressInline(OnlineTemplateManager().GetDownloadProgress(pendingTemplateCreate.templateId));
    }

    void DrawNewProjectModal() {
    constexpr const char* popupId = "Create Project###new_project_modal";

    if (wantOpenNewProjectPopup) {
        ImGui::OpenPopup(popupId);
        wantOpenNewProjectPopup = false;
        closeNewProjectPopupRequested = false;
        // Same default the old auto-pin logic used (latest installed stable), but now
        // surfaced via the picker below instead of being applied silently.
        newProjectSelectedVersion = EVM().GetLatestInstalledStableVersion().value_or(std::string());
        newProjectTemplatesVersion.reset();
        newProjectSelectedTemplateId.clear();
        Samples().RefreshManifestAsync(); // no-op if a fetch is already in flight
        OnlineTemplateManager().RefreshManifestAsync();
    }

    FinishTemplateCreateJob();

    if (!ImGui::IsPopupOpen(popupId) && !templateThumbnails.empty()) ReleaseTemplateThumbnails();

    ImGui::SetNextWindowSize(ImVec2(640.0f, 0.0f), ImGuiCond_Appearing);

    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(
        ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
        ImGuiCond_Appearing,
        ImVec2(0.5f, 0.5f)
    );

    if (ImGui::BeginPopupModal(popupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        // A sample install that finished (HandleSampleInstallEvents) closes the window.
        if (closeNewProjectPopupRequested) {
            closeNewProjectPopupRequested = false;
            ImGui::CloseCurrentPopup();
        }

        // Nothing can change while an online template downloads for Create, or
        // while a template is being extracted into the new project.
        const bool waitingForDownload = !pendingTemplateCreate.templateId.empty();
        const bool creatingFromTemplate = templateCreateJob != nullptr;
        ImGui::BeginDisabled(waitingForDownload || creatingFromTemplate);

        DrawTemplateTiles();

        ImGui::TextUnformatted(Localisation::Get("launcher.input_name").c_str());

        const bool enterPressed = ImGui::InputText(
            "##new_project_name",
            newProjectNameBuffer.data(),
            newProjectNameBuffer.size(),
            ImGuiInputTextFlags_EnterReturnsTrue
        );

        ImGui::Spacing();
        ImGui::TextUnformatted(Localisation::Get("launcher.project_location").c_str());

        ProcessPendingLocation();
        const std::string browseLabel = Localisation::Get("launcher.browse") + "###new_project_location_browse";
        const float browseWidth = ImGui::CalcTextSize(browseLabel.c_str(), nullptr, true).x +
                                  ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SetNextItemWidth(std::max(120.0f, ImGui::GetContentRegionAvail().x - browseWidth -
                                                 ImGui::GetStyle().ItemSpacing.x));
        ImGui::InputText("##new_project_location", newProjectLocationBuffer.data(), newProjectLocationBuffer.size());
        ImGui::SameLine();
        if (ImGui::Button(browseLabel.c_str())) TriggerProjectLocationDialog();

        if (!newProjectValidationError.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.35f, 0.35f, 1.0f));
            ImGui::TextWrapped("%s", newProjectValidationError.c_str());
            ImGui::PopStyleColor();
        }

        ImGui::Spacing();

        // Engine-version picker - lets the new project be pinned to a specific
        // installed version up front instead of always silently taking "latest
        // installed stable" the way project creation did before this combo existed.
        ImGui::TextUnformatted(Localisation::Get("launcher.engine_version_label").c_str());

        std::vector<EngineVersionManager::VersionInfo> installedVersions = EVM().GetAvailableVersions();
        installedVersions.erase(
            std::remove_if(installedVersions.begin(), installedVersions.end(),
                [](const EngineVersionManager::VersionInfo& v) { return !v.installed; }),
            installedVersions.end()
        );
        std::sort(installedVersions.begin(), installedVersions.end(),
            [](const EngineVersionManager::VersionInfo& a, const EngineVersionManager::VersionInfo& b) { return a.version > b.version; });

        if (installedVersions.empty()) {
            ImGui::TextDisabled("%s", Localisation::Get("launcher.no_installed_versions_hint").c_str());
            newProjectSelectedVersion.clear();
        } else {
            const std::string comboLabel = newProjectSelectedVersion.empty()
                ? Localisation::Get("launcher.engine_version_unpinned")
                : ("v" + newProjectSelectedVersion);

            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            if (SearchCombo::Begin("##new_project_engine_version", comboLabel.c_str())) {
                const bool isNoneSelected = newProjectSelectedVersion.empty();
                if (SearchCombo::Item(Localisation::Get("launcher.engine_version_unpinned").c_str(), isNoneSelected)) {
                    newProjectSelectedVersion.clear();
                }

                for (const EngineVersionManager::VersionInfo& info : installedVersions) {
                    const bool isSelected = (info.version == newProjectSelectedVersion);

                    std::string optionLabel = "v" + info.version;
                    if (!info.channel.empty() && info.channel != "unknown") optionLabel += "  [" + info.channel + "]";

                    if (SearchCombo::Item(optionLabel.c_str(), isSelected)) {
                        newProjectSelectedVersion = info.version;
                    }
                }
                SearchCombo::End();
            }
        }

        ImGui::Spacing();

        const bool triggerCreate = (enterPressed || ImGui::Button(Localisation::Get("launcher.create").c_str()))
                                   && !waitingForDownload && !creatingFromTemplate;
        ImGui::EndDisabled();

        if (triggerCreate) {
            const std::string typedName = newProjectNameBuffer.data();
            fs::path location;
            std::string validationMessage = ValidateNewProjectLocation(newProjectLocationBuffer.data(), location);
            if (validationMessage.empty()) validationMessage = ValidateNewProjectName(typedName, location);
            if (validationMessage.empty()) {
                std::error_code createEc;
                fs::create_directories(location, createEc);
                if (createEc) validationMessage = Localisation::Get("launcher.invalid_location_create") + " " + createEc.message();
            }

            const auto chosenTemplate = std::ranges::find(newProjectTemplates, newProjectSelectedTemplateId,
                                                          &ProjectTemplates::TemplateInfo::id);

            if (!validationMessage.empty()) newProjectValidationError = validationMessage;
            else if (chosenTemplate != newProjectTemplates.end() && chosenTemplate->needsDownload) {
                // Downloaded first; DrawPendingTemplateCreate finishes the job.
                newProjectValidationError.clear();
                pendingTemplateCreate = {chosenTemplate->id, typedName, newProjectSelectedVersion, location};
                for (const OnlineTemplates::Offer& offer : OnlineTemplateManager().GetOffers(newProjectSelectedVersion)) {
                    if (offer.id == chosenTemplate->id) OnlineTemplateManager().Download(offer);
                }
            }
            else if (chosenTemplate != newProjectTemplates.end()) {
                StartCreateFromTemplate(*chosenTemplate, location, typedName, newProjectSelectedVersion);
            }
            else {
                // Pinned to whichever installed version the user chose in the picker
                // above (pre-selected at latest-installed-stable, but overridable)
                // before the project opens, so it opens in that version. If nothing
                // is installed yet, this leaves engineVersion unset - same as the
                // pre-EngineVersionManager behaviour - until the user installs one
                // and pins it via "Change Version".
                ProjectManager::CreateProjectDirectory(location, typedName, newProjectSelectedVersion);

                const fs::path projectPath = location / typedName;
                std::error_code createdEc;
                if (fs::is_directory(projectPath, createdEc)) RememberCreatedProject(projectPath);

                WriteLuaAutocompleteConfig(projectPath);

                PushToast(Localisation::Get("launcher.toast_project_created"), ToastLevel::Success);

                std::ranges::fill(newProjectNameBuffer,'\0');

                newProjectValidationError.clear();
                projectListDirty = true;
                ImGui::CloseCurrentPopup();
            }
        }

        DrawPendingTemplateCreate();

        ImGui::SameLine();

        // The extraction can't be stopped halfway, so Cancel waits for it.
        ImGui::BeginDisabled(creatingFromTemplate);
        const bool cancelPressed = ImGui::Button(Localisation::Get("common.cancel").c_str());
        ImGui::EndDisabled();

        if (cancelPressed) {
            std::ranges::fill(newProjectNameBuffer, '\0');

            if (waitingForDownload) OnlineTemplateManager().CancelDownload(pendingTemplateCreate.templateId);
            pendingTemplateCreate = {};
            newProjectValidationError.clear();
            newProjectSelectedVersion.clear();
            ImGui::CloseCurrentPopup();
        }

        DrawSamplesSection();

        // The window grows once samples.json arrives: move it up when that
        // pushes its bottom edge past the launcher's.
        const ImVec2 popupPos = ImGui::GetWindowPos();
        const float lowestTop = std::max(0.0f, io.DisplaySize.y - ImGui::GetWindowHeight());
        if (popupPos.y > lowestTop) ImGui::SetWindowPos(ImVec2(popupPos.x, lowestTop));

        ImGui::EndPopup();
    }
}

    // ============================================================================
    // Rename modal (renames the display name stored inside the .tilky file only —
    // it never touches the project's folder path, so nothing else that may reference
    // that path can be broken by a rename).
    // ============================================================================
    void DrawRenameModal() {
        const std::string popupTitle =
        Localisation::Get("launcher.rename_project") + "###rename_modal";

        if (wantOpenRenamePopup) {
            ImGui::OpenPopup(popupTitle.c_str());
            wantOpenRenamePopup = false;
        }

        ImGui::SetNextWindowSize(ImVec2(420.0f, 0.0f), ImGuiCond_Appearing);
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

        if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(Localisation::Get("launcher.rename_new_name").c_str());

            const bool enterPressed = ImGui::InputText("##rename_input", renameBuffer.data(), renameBuffer.size(),
                ImGuiInputTextFlags_EnterReturnsTrue);

            if (!renameValidationError.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.35f, 0.35f, 1.0f));
                ImGui::TextWrapped("%s", renameValidationError.c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();

            const bool triggerSave = enterPressed || ImGui::Button(Localisation::Get("common.save").c_str());

            if (triggerSave) {
                const std::string typedName = renameBuffer.data();
                const std::string validationMessage = ValidateDisplayName(typedName);

                if (!validationMessage.empty()) {
                    renameValidationError = validationMessage;
                } else {
                    bool didRename = false;

                    for (auto& entry : projectEntries) {
                        if (entry.folderPath != projectBeingRenamed) continue;

                        std::ifstream inFile(entry.tilkyFilePath);
                        json data;
                        bool readOk = false;
                        if (inFile.is_open()) {
                            try {
                                data = json::parse(inFile);
                                readOk = true;
                            }
                            catch (const std::exception& e) {
                                spdlog::error("Failed to parse project file for rename '{}': {}", entry.tilkyFilePath.string(), e.what());
                            }
                        }
                        inFile.close();

                        if (readOk) {
                            data["name"] = typedName;
                            std::ofstream outFile(entry.tilkyFilePath);
                            if (outFile.is_open()) {
                                outFile << data.dump(4);
                                outFile.close();
                                didRename = true;
                            } else {
                                spdlog::error("Failed to open project file for writing during rename: {}", entry.tilkyFilePath.string());
                            }
                        }

                        break;
                    }

                    PushToast(
                        Localisation::Get(didRename ? "launcher.toast_project_renamed" : "launcher.toast_rename_failed"),
                        didRename ? ToastLevel::Success : ToastLevel::Error
                    );

                    if (didRename) projectListDirty = true;
                    projectBeingRenamed.clear();
                    ImGui::CloseCurrentPopup();
                }
            }

            ImGui::SameLine();
            if (ImGui::Button(Localisation::Get("common.cancel").c_str())) {
                projectBeingRenamed.clear();
                renameValidationError.clear();
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    // ============================================================================
    // Delete / remove confirmation modal
    // ============================================================================
    void DrawDeleteConfirmModal() {
        const std::string popupTitle =
            Localisation::Get("launcher.confirm_delete_title") + "###delete_confirm_modal";

        if (wantOpenDeleteConfirmPopup) {
            ImGui::OpenPopup(popupTitle.c_str());
            wantOpenDeleteConfirmPopup = false;
        }

        ImGui::SetNextWindowSize(ImVec2(440.0f, 0.0f), ImGuiCond_Appearing);
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

        if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const std::string message = projectPendingDeleteIsImported
                ? Localisation::Get("launcher.confirm_remove_message")
                : Localisation::Get("launcher.confirm_delete_message");

            ImGui::PushTextWrapPos(400.0f);
            ImGui::TextUnformatted(message.c_str());
            ImGui::PopTextWrapPos();

            ImGui::Spacing();
            ImGui::TextDisabled("%s", projectPendingDelete.string().c_str());
            ImGui::Spacing();

            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.20f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.24f, 0.24f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.16f, 0.16f, 1.0f));

            const std::string confirmLabel = projectPendingDeleteIsImported
                ? Localisation::Get("launcher.remove_from_list")
                : Localisation::Get("launcher.delete_project");

            if (ImGui::Button(confirmLabel.c_str())) {
                if (projectPendingDeleteIsImported) {
                    RemoveProjectFromList(projectPendingDelete);
                    PushToast(Localisation::Get("launcher.toast_project_removed"), ToastLevel::Success);
                } else {
                    try {
                        const std::uintmax_t removedCount = fs::remove_all(projectPendingDelete);
                        spdlog::info("Deleted project folder '{}' ({} items removed)", projectPendingDelete.string(), removedCount);
                        RemoveProjectFromList(projectPendingDelete);
                        PushToast(Localisation::Get("launcher.toast_project_deleted"), ToastLevel::Success);
                    }
                    catch (const std::exception& e) {
                        spdlog::error("Failed to delete project folder '{}': {}", projectPendingDelete.string(), e.what());
                        PushToast(Localisation::Get("launcher.toast_delete_failed"), ToastLevel::Error);
                    }
                }

                if (selectedProjectPath == projectPendingDelete) selectedProjectPath.clear();
                projectPendingDelete.clear();
                projectListDirty = true;
                ImGui::CloseCurrentPopup();
            }

            ImGui::PopStyleColor(3);

            ImGui::SameLine();
            if (ImGui::Button(Localisation::Get("common.cancel").c_str())) {
                projectPendingDelete.clear();
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    // ============================================================================
    // Engine-version-manager helpers shared by the project card and the modals below
    // ============================================================================
    std::string LocalizedInstallPhaseLabel(const EngineVersionManager::InstallPhase phase) {
        switch (phase) {
            case EngineVersionManager::InstallPhase::Downloading:   return Localisation::Get("launcher.evm_phase_downloading");
            case EngineVersionManager::InstallPhase::VerifyingHash: return Localisation::Get("launcher.evm_phase_verifying");
            case EngineVersionManager::InstallPhase::Extracting:    return Localisation::Get("launcher.evm_phase_extracting");
            case EngineVersionManager::InstallPhase::Validating:    return Localisation::Get("launcher.evm_phase_validating");
            case EngineVersionManager::InstallPhase::Complete:      return Localisation::Get("launcher.evm_phase_complete");
            case EngineVersionManager::InstallPhase::Failed:        return Localisation::Get("launcher.evm_phase_failed");
            case EngineVersionManager::InstallPhase::NotInstalling:
            default:
                return std::string();
        }
    }

    void DrawVersionProgressInline(const EngineVersionManager::InstallProgress& progress) {
        const std::string label = LocalizedInstallPhaseLabel(progress.phase);

        if (progress.phase == EngineVersionManager::InstallPhase::Downloading ||
            progress.phase == EngineVersionManager::InstallPhase::Extracting) {
            char overlay[48];
            std::snprintf(overlay, sizeof(overlay), "%s %d%%", label.c_str(), static_cast<int>(progress.fraction * 100.0f));
            ImGui::ProgressBar(progress.fraction, ImVec2(140.0f, 0.0f), overlay);
        } else {
            ImGui::TextDisabled("%s", label.c_str());
        }
    }

    // Drains EngineVersionManager::PollEvents() and turns each terminal result into
    // exactly one toast. Called once per frame from Update().
    void PushEngineVersionInstallToasts() {
        for (const auto& event : EVM().PollEvents()) {
            if (event.success) {
                PushToast(Localisation::Get("launcher.toast_evm_install_success") + " v" + event.version, ToastLevel::Success);
            } else {
                PushToast(
                    Localisation::Get("launcher.toast_evm_install_failed") + " v" + event.version + ": " + event.errorMessage,
                    ToastLevel::Error
                );
            }
        }
    }

    // ============================================================================
    // Sample projects - download a ready-made project (e.g. the Tilky Showcase)
    // into the default projects folder.
    // ============================================================================

    // Drains SampleProjectManager::PollEvents(): a finished install is pinned to
    // the newest installed stable engine (the same default Create Project uses)
    // unless the sample pins a version itself, then added to the list, selected
    // and announced.
    void HandleSampleInstallEvents() {
        for (const auto& event : Samples().PollEvents()) {
            if (!event.success) {
                PushToast(Localisation::Get("launcher.toast_sample_install_failed") + " " + event.name + ": " + event.errorMessage,
                          ToastLevel::Error);
                continue;
            }

            std::string pinnedVersion;
            try {
                std::ifstream tilkyFile(event.installedFolder / "project.tilky");
                const json data = json::parse(tilkyFile);
                pinnedVersion = data.value("engineVersion", std::string());
            } catch (const std::exception& e) {
                spdlog::warn("Couldn't read the installed sample's project.tilky: {}", e.what());
            }

            if (pinnedVersion.empty()) {
                if (const std::optional<std::string> latest = EVM().GetLatestInstalledStableVersion()) {
                    ProjectManager::SetProjectEngineVersion(event.installedFolder, *latest);
                }
            }

            RememberCreatedProject(event.installedFolder);
            selectedProjectPath = event.installedFolder;
            projectListDirty = true;
            closeNewProjectPopupRequested = true;
            PushToast(Localisation::Get("launcher.toast_sample_installed") + " " + event.installedFolder.filename().string(),
                      ToastLevel::Success);
        }
    }

    // ============================================================================
    // Engine Versions modal - install/remove available engine versions, and (when
    // opened from a project card via "Change Version" or an Install prompt) pin one
    // to that project.
    // ============================================================================
    void DrawEngineVersionsModal() {
        const std::string popupId = Localisation::Get("launcher.evm_title") + "###engine_versions_modal";

        if (wantOpenEngineVersionsPopup) {
            ImGui::OpenPopup(popupId.c_str());
            wantOpenEngineVersionsPopup = false;
            EVM().RefreshManifestAsync(); // no-op if a fetch is already in flight
        }

        ImGui::SetNextWindowSize(ImVec2(620.0f, 480.0f), ImGuiCond_Appearing);
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

        if (ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings)) {
            ProjectEntry* targetProject = nullptr;
            if (!engineVersionsModalTargetProject.empty()) {
                for (ProjectEntry& candidate : projectEntries) {
                    if (candidate.folderPath == engineVersionsModalTargetProject) {
                        targetProject = &candidate;
                        break;
                    }
                }
            }

            if (targetProject != nullptr) {
                ImGui::TextWrapped("%s", (Localisation::Get("launcher.evm_scoped_to_project") + " " + targetProject->name).c_str());
                ImGui::Spacing();
            }

            if (EVM().IsManifestLoading()) {
                ImGui::TextDisabled("%s", Localisation::Get("launcher.evm_checking_for_versions").c_str());
            }

            const std::optional<std::string> manifestError = EVM().GetManifestError();
            if (manifestError) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.35f, 0.35f, 1.0f));
                ImGui::TextWrapped("%s: %s", Localisation::Get("launcher.evm_manifest_error").c_str(), manifestError->c_str());
                ImGui::PopStyleColor();

                ImGui::SameLine();
                if (ImGui::SmallButton(Localisation::Get("launcher.evm_retry").c_str())) {
                    EVM().RefreshManifestAsync();
                }
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            std::vector<EngineVersionManager::VersionInfo> versions = EVM().GetAvailableVersions();
            std::sort(versions.begin(), versions.end(),
                [](const EngineVersionManager::VersionInfo& a, const EngineVersionManager::VersionInfo& b) { return a.version > b.version; });

            if (versions.empty() && !EVM().IsManifestLoading() && !manifestError) {
                ImGui::TextDisabled("%s", Localisation::Get("launcher.evm_no_versions").c_str());
            }

            if (ImGui::BeginChild("##engine_versions_list", ImVec2(0.0f, -36.0f), true)) {
                for (const EngineVersionManager::VersionInfo& info : versions) {
                    ImGui::PushID(info.version.c_str());

                    const bool installing = EVM().IsInstalling(info.version);
                    const EngineVersionManager::InstallProgress progress =
                        installing ? EVM().GetInstallProgress(info.version) : EngineVersionManager::InstallProgress{};
                    const bool isPinnedToTarget = targetProject != nullptr && targetProject->requiredEngineVersion == info.version;

                    ImGui::BeginGroup();

                    std::string headline = "v" + info.version;
                    if (!info.channel.empty() && info.channel != "unknown") headline += "  [" + info.channel + "]";
                    if (isPinnedToTarget) headline += "  *";
                    ImGui::TextUnformatted(headline.c_str());

                    if (info.sizeBytes > 0) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("(%s)", FormatFileSize(info.sizeBytes).c_str());
                    }

                    if (progress.phase == EngineVersionManager::InstallPhase::Failed && !progress.errorMessage.empty()) {
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.35f, 0.35f, 1.0f));
                        ImGui::TextWrapped("%s", progress.errorMessage.c_str());
                        ImGui::PopStyleColor();
                    }

                    if (installing) {
                        DrawVersionProgressInline(progress);
                        ImGui::SameLine();
                        if (ImGui::SmallButton(Localisation::Get("common.cancel").c_str())) {
                            EVM().CancelInstall(info.version);
                        }
                    } else if (!info.installed) {
                        if (ImGui::SmallButton(Localisation::Get("launcher.evm_install").c_str())) {
                            EVM().InstallVersion(info.version);
                        }
                    } else {
                        if (targetProject != nullptr) {
                            ImGui::BeginDisabled(isPinnedToTarget);
                            if (ImGui::SmallButton(Localisation::Get("launcher.evm_use_for_project").c_str())) {
                                if (ProjectManager::SetProjectEngineVersion(targetProject->folderPath, info.version)) {
                                    targetProject->requiredEngineVersion = info.version;
                                    PushToast(Localisation::Get("launcher.toast_evm_version_selected") + " v" + info.version, ToastLevel::Success);
                                } else {
                                    PushToast(Localisation::Get("launcher.toast_evm_version_select_failed"), ToastLevel::Error);
                                }
                            }
                            ImGui::EndDisabled();
                            ImGui::SameLine();
                        }

                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.20f, 0.20f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.24f, 0.24f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.16f, 0.16f, 1.0f));
                        if (ImGui::SmallButton(Localisation::Get("launcher.evm_remove").c_str())) {
                            const EngineVersionManager::RemovalCheck check = EVM().CheckVersionRemoval(info.version);

                            versionPendingRemoval = info.version;
                            versionPendingRemovalProcessRunning = check.processRunning;
                            versionPendingRemovalReferencingProjects.clear();
                            for (const ProjectEntry& candidate : projectEntries) {
                                if (candidate.requiredEngineVersion == info.version) {
                                    versionPendingRemovalReferencingProjects.push_back(candidate.name);
                                }
                            }
                            wantOpenRemoveVersionConfirmPopup = true;
                        }
                        ImGui::PopStyleColor(3);
                    }

                    ImGui::EndGroup();
                    ImGui::Separator();

                    ImGui::PopID();
                }
            }
            ImGui::EndChild();

            ImGui::Spacing();
            if (ImGui::Button(Localisation::Get("launcher.evm_close").c_str())) {
                engineVersionsModalTargetProject.clear();
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    // ============================================================================
    // Remove-version confirmation - warns about referencing projects (informational)
    // and hard-blocks while the version's engine currently looks like it's running.
    // ============================================================================
    void DrawRemoveVersionConfirmModal() {
        const std::string popupId = Localisation::Get("launcher.evm_remove_confirm_title") + "###remove_version_confirm_modal";

        if (wantOpenRemoveVersionConfirmPopup) {
            ImGui::OpenPopup(popupId.c_str());
            wantOpenRemoveVersionConfirmPopup = false;
        }

        ImGui::SetNextWindowSize(ImVec2(440.0f, 0.0f), ImGuiCond_Appearing);
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

        if (ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::PushTextWrapPos(400.0f);

            ImGui::Text("%s v%s?", Localisation::Get("launcher.evm_remove_confirm_message").c_str(), versionPendingRemoval.c_str());

            if (versionPendingRemovalProcessRunning) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.35f, 0.35f, 1.0f));
                ImGui::TextWrapped("%s", Localisation::Get("launcher.evm_remove_blocked_running").c_str());
                ImGui::PopStyleColor();
            }

            if (!versionPendingRemovalReferencingProjects.empty()) {
                ImGui::Spacing();
                ImGui::TextWrapped("%s", Localisation::Get("launcher.evm_remove_warning_referenced").c_str());
                for (const std::string& projectName : versionPendingRemovalReferencingProjects) {
                    ImGui::BulletText("%s", projectName.c_str());
                }
            }

            ImGui::PopTextWrapPos();
            ImGui::Spacing();

            ImGui::BeginDisabled(versionPendingRemovalProcessRunning);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.20f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.24f, 0.24f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.16f, 0.16f, 1.0f));
            if (ImGui::Button(Localisation::Get("launcher.evm_remove").c_str())) {
                if (EVM().RemoveVersion(versionPendingRemoval)) {
                    PushToast(Localisation::Get("launcher.toast_evm_version_removed") + " v" + versionPendingRemoval, ToastLevel::Success);
                } else {
                    PushToast(Localisation::Get("launcher.toast_evm_version_remove_failed") + " v" + versionPendingRemoval, ToastLevel::Error);
                }
                versionPendingRemoval.clear();
                versionPendingRemovalReferencingProjects.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor(3);
            ImGui::EndDisabled();

            ImGui::SameLine();
            if (ImGui::Button(Localisation::Get("common.cancel").c_str())) {
                versionPendingRemoval.clear();
                versionPendingRemovalReferencingProjects.clear();
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    // ============================================================================
    // A single project card: name + subtext (selectable, click to select, double
    // click to open) plus an action-button row (Open/Pin/Rename/Show in folder/
    // Delete, or Locate/Remove for missing entries).
    // ============================================================================
    void DrawProjectCard(ProjectEntry& entry, const float cardWidth) {
        ImGui::PushID(&entry);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->ChannelsSplit(2);
        drawList->ChannelsSetCurrent(1);

        const ImVec2 cardTopLeft = ImGui::GetCursorScreenPos();
        const bool isSelected = (selectedProjectPath == entry.folderPath);

        // Hoisted so both the right-aligned version badge below and the action-button
        // row further down can use them without querying EngineVersionManager twice.
        const bool hasPinnedVersion = !entry.isMissing && !entry.requiredEngineVersion.empty();
        const bool versionInstalling = hasPinnedVersion && EVM().IsInstalling(entry.requiredEngineVersion);
        const bool versionMissing = hasPinnedVersion && !versionInstalling && !EVM().IsVersionInstalled(entry.requiredEngineVersion);

        ImGui::BeginGroup();
        ImGui::Indent(12.0f);
        ImGui::Dummy(ImVec2(1.0f, 6.0f));

        const ImVec2 nameBlockCursor = ImGui::GetCursorScreenPos();

        const bool selectableClicked = ImGui::Selectable("##card_select", isSelected,
            ImGuiSelectableFlags_AllowDoubleClick, ImVec2(cardWidth * 0.6f, 40.0f));

        if (selectableClicked) {
            selectedProjectPath = entry.folderPath;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !entry.isMissing) TryOpenProject(entry);
        }

        ImGui::SetCursorScreenPos(nameBlockCursor);
        ImGui::BeginGroup();
        ImGui::TextUnformatted(entry.name.c_str());

        std::string subText;
        if (entry.isMissing) subText = Localisation::Get("launcher.missing_project");
        else if (entry.isImported)
            subText = Localisation::Get("launcher.imported_project_label") + "   " + FormatRelativeTime(entry.lastOpenedUnix);
        else subText = FormatRelativeTime(entry.lastOpenedUnix);

        ImGui::TextDisabled("%s", subText.c_str());
        ImGui::EndGroup();

        // Engine-version badge, right-aligned in the space the 0.6x-wide selectable
        // above leaves free. Missing entries have no .tilky file to read a version
        // from, so there's nothing to show here for them.
        if (!entry.isMissing) {
            const std::string versionText = hasPinnedVersion
                ? ("v" + entry.requiredEngineVersion)
                : Localisation::Get("launcher.engine_version_unpinned");

            constexpr float VERSION_BADGE_RIGHT_MARGIN = 16.0f;
            const ImVec2 versionTextSize = ImGui::CalcTextSize(versionText.c_str());
            const ImVec2 returnCursor = ImGui::GetCursorScreenPos();

            ImGui::SetCursorScreenPos(ImVec2(
                cardTopLeft.x + cardWidth - versionTextSize.x - VERSION_BADGE_RIGHT_MARGIN,
                nameBlockCursor.y + 2.0f
            ));

            if (versionMissing) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.82f, 0.69f, 0.31f, 1.0f)); // pinned but not installed - same gold as the pinned-card outline
                ImGui::TextUnformatted(versionText.c_str());
                ImGui::PopStyleColor();
            }
            else ImGui::TextDisabled("%s", versionText.c_str());

            ImGui::SetCursorScreenPos(returnCursor);
        }

        ImGui::Dummy(ImVec2(1.0f, 4.0f));

        if (entry.isMissing) {
            if (ImGui::SmallButton(Localisation::Get("launcher.locate_project").c_str())) {
                TriggerLocateProjectDialog(entry.folderPath);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(Localisation::Get("launcher.remove_from_list").c_str())) {
                projectPendingDelete = entry.folderPath;
                projectPendingDeleteIsImported = true;
                wantOpenDeleteConfirmPopup = true;
            }
        }
        else {
            if (versionInstalling) {
                ImGui::BeginDisabled();
                ImGui::SmallButton(Localisation::Get("launcher.open_project").c_str());
                ImGui::EndDisabled();
                ImGui::SameLine();
                DrawVersionProgressInline(EVM().GetInstallProgress(entry.requiredEngineVersion));
            }
            else if (versionMissing) {
                const std::string installLabel = Localisation::Get("launcher.evm_install") + " v" + entry.requiredEngineVersion;
                if (ImGui::SmallButton(installLabel.c_str())) {
                    engineVersionsModalTargetProject = entry.folderPath;
                    EVM().InstallVersion(entry.requiredEngineVersion);
                }
                ImGui::SameLine();
                ImGui::TextDisabled("%s", Localisation::Get("launcher.evm_version_required_suffix").c_str());
            }
            else if (ImGui::SmallButton(Localisation::Get("launcher.open_project").c_str())) TryOpenProject(entry);
            ImGui::SameLine();

            const std::string pinLabel = entry.isPinned
                ? Localisation::Get("launcher.unpin_project")
                : Localisation::Get("launcher.pin_project");
            if (ImGui::SmallButton(pinLabel.c_str())) {
                entry.isPinned = !entry.isPinned;
                SaveProjectMetaField(entry.folderPath, "pinned", entry.isPinned);
                visibleProjectListDirty = true;
            }
            ImGui::SameLine();

            if (!entry.isImported) {
                if (ImGui::SmallButton(Localisation::Get("launcher.rename_project").c_str())) {
                    projectBeingRenamed = entry.folderPath;
                    std::fill(renameBuffer.begin(), renameBuffer.end(), '\0');
                    std::snprintf(renameBuffer.data(), renameBuffer.size(), "%s", entry.name.c_str());
                    renameValidationError.clear();
                    wantOpenRenamePopup = true;
                }
                ImGui::SameLine();
            }

            if (ImGui::SmallButton(Localisation::Get("launcher.evm_change_version").c_str())) {
                engineVersionsModalTargetProject = entry.folderPath;
                wantOpenEngineVersionsPopup = true;
            }
            ImGui::SameLine();

            if (ImGui::SmallButton(Localisation::Get("launcher.show_in_folder").c_str())) {
                RevealInFileManager(entry.folderPath);
            }
            ImGui::SameLine();

            // Imported projects get the red Remove from List below instead.
            if (!entry.isImported) {
                if (ImGui::SmallButton(Localisation::Get("launcher.remove_from_list").c_str())) {
                    projectPendingDelete = entry.folderPath;
                    projectPendingDeleteIsImported = true;
                    wantOpenDeleteConfirmPopup = true;
                }
                ImGui::SameLine();
            }

            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.20f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.24f, 0.24f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.16f, 0.16f, 1.0f));

            const std::string deleteLabel = entry.isImported
                ? Localisation::Get("launcher.remove_from_list")
                : Localisation::Get("launcher.delete_project");
            if (ImGui::SmallButton(deleteLabel.c_str())) {
                projectPendingDelete = entry.folderPath;
                projectPendingDeleteIsImported = entry.isImported;
                wantOpenDeleteConfirmPopup = true;
            }

            ImGui::PopStyleColor(3);
        }

        ImGui::Dummy(ImVec2(1.0f, 6.0f));
        ImGui::Unindent(12.0f);
        ImGui::EndGroup();

        const ImVec2 cardBottomRight(cardTopLeft.x + cardWidth, ImGui::GetItemRectMax().y);

        drawList->ChannelsSetCurrent(0);
        ImU32 cardColor;
        if (entry.isMissing) cardColor = IM_COL32(55, 40, 40, 200);
        else if (isSelected) cardColor = ImGui::GetColorU32(ImGuiCol_HeaderActive);
        else cardColor = ImGui::GetColorU32(ImGuiCol_FrameBg, 0.85f);
        drawList->AddRectFilled(cardTopLeft, cardBottomRight, cardColor, 6.0f);
        if (entry.isPinned && !entry.isMissing) {
            drawList->AddRect(cardTopLeft, cardBottomRight, IM_COL32(210, 175, 80, 220), 6.0f, 0, 1.5f);
        }
        drawList->ChannelsMerge();

        ImGui::Dummy(ImVec2(1.0f, 6.0f));

        ImGui::PopID();
    }

    // ============================================================================
    // Scrollable, searched + sorted project list
    // ============================================================================
    void RebuildVisibleProjectList() {
        visibleProjectEntries.clear();
        visibleProjectEntries.reserve(projectEntries.size());

        const std::string searchLower = ToLowerCopy(searchBuffer);
        for (auto& entry : projectEntries) {
            if (!searchLower.empty() && ToLowerCopy(entry.name).find(searchLower) == std::string::npos) {
                continue;
            }
            visibleProjectEntries.push_back(&entry);
        }

        std::stable_sort(visibleProjectEntries.begin(), visibleProjectEntries.end(), [](const ProjectEntry* a, const ProjectEntry* b) {
            if (a->isMissing != b->isMissing) return !a->isMissing && b->isMissing;
            if (a->isPinned != b->isPinned) return a->isPinned && !b->isPinned;

            switch (currentSortMode) {
                case SortMode::Name:
                    return CaseInsensitiveLess(a->name, b->name);
                case SortMode::DateModified:
                    if (a->lastModified != b->lastModified) return a->lastModified > b->lastModified;
                    return CaseInsensitiveLess(a->name, b->name);
                case SortMode::RecentlyOpened:
                default:
                    if (a->lastOpenedUnix != b->lastOpenedUnix) return a->lastOpenedUnix > b->lastOpenedUnix;
                    return CaseInsensitiveLess(a->name, b->name);
            }
        });

        visibleProjectListDirty = false;
    }

    void DrawProjectList(const float availableHeight) {
        if (projectListDirty) RefreshProjectList();

        ProcessPendingImport();
        ProcessPendingLocate();

        if (visibleProjectListDirty) RebuildVisibleProjectList();

        ImGui::BeginChild("##project_scroll_region", ImVec2(0.0f, availableHeight), true);

        if (visibleProjectEntries.empty()) {
            ImGui::Spacing();
            if (projectEntries.empty()) {
                ImGui::TextDisabled("%s", Localisation::Get("launcher.no_projects_title").c_str());
                ImGui::TextDisabled("%s", Localisation::Get("launcher.no_projects_hint").c_str());
            }
            else ImGui::TextDisabled("%s", Localisation::Get("launcher.no_search_results").c_str());
        }
        else {
            const float cardWidth = ImGui::GetContentRegionAvail().x;
            for (ProjectEntry* entry : visibleProjectEntries) DrawProjectCard(*entry, cardWidth);
        }

        ImGui::EndChild();
    }

    // ============================================================================
    // Footer: quit, shortcut hints, language selector
    // ============================================================================
    void DrawFooter() {
        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::Button(Localisation::Get("launcher.quit").c_str())) quitRequested = true;

        ImGui::SameLine();
        ImGui::TextDisabled("%s", Localisation::Get("launcher.shortcuts_hint").c_str());

        ImGui::SameLine();

        if (languages.empty()) RefreshLanguages();

        const std::string currentLangCode = Localisation::CurrentLanguage();
        const std::string currentLangDisplay
        = languages.count(currentLangCode) ? languages.at(currentLangCode) : currentLangCode;

        constexpr float comboWidth = 160.0f;
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        if (availableWidth > comboWidth) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + availableWidth - comboWidth);

        ImGui::SetNextItemWidth(comboWidth);
        if (SearchCombo::Begin("##language_select", currentLangDisplay.c_str())) {
            for (const auto& [code, display] : languages) {
                const bool isSelected = (code == currentLangCode);
                if (SearchCombo::Item(display.c_str(), isSelected)) {
                    if (code != currentLangCode) {
                        if (Localisation::LoadLanguage(code)) {
                            spdlog::info("Changed language to {}", code);
                            SDL_SetWindowTitle(window, Localisation::Get("launcher.name").c_str());
                        }
                        else {
                            spdlog::error("Failed to change language to {}", code);
                            PushToast(Localisation::Get("launcher.toast_language_failed"), ToastLevel::Error);
                        }
                    }
                }
            }
            SearchCombo::End();
        }
    }

    // ============================================================================
    // Keyboard shortcuts (gated behind !WantTextInput so typing in the search box
    // or a modal's text field never gets hijacked).
    // ============================================================================
    void HandleGlobalShortcuts() {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput) return;

        if (ImGui::IsKeyPressed(ImGuiKey_F5)) projectListDirty = true;

        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_N)) RequestNewProjectPopup();

        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F)) focusSearchBoxRequested = true;
        if (!selectedProjectPath.empty()) {
            const auto it = std::find_if(projectEntries.begin(), projectEntries.end(),
                [](const ProjectEntry& e) { return e.folderPath == selectedProjectPath; });

            if (it != projectEntries.end()) {
                if (ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                    projectPendingDelete = it->folderPath;
                    projectPendingDeleteIsImported = it->isImported;
                    wantOpenDeleteConfirmPopup = true;
                }

                if (!it->isMissing &&
                    (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))) {
                    TryOpenProject(*it);
                }
            }
        }
    }
}

namespace LauncherApp {
    void Start(json& sharedLauncherVariables) {
        launcherVariables = &sharedLauncherVariables;
        LauncherNetwork::SetProxyConfiguration(
            launcherVariables->value("proxyEnabled", false),
            launcherVariables->value("proxyUrl", std::string())
        );

        launcherStarted = false;

        if (!SDL_Init(SDL_INIT_VIDEO)) {
            spdlog::critical("SDL_Init failed: {}", SDL_GetError());
            return;
        }

        int desiredWidth = DEFAULT_LAUNCHER_WIDTH;
        int desiredHeight = DEFAULT_LAUNCHER_HEIGHT;
        if (launcherVariables->contains("window") && (*launcherVariables)["window"].is_object()) {
            desiredWidth = (*launcherVariables)["window"].value("width", DEFAULT_LAUNCHER_WIDTH);
            desiredHeight = (*launcherVariables)["window"].value("height", DEFAULT_LAUNCHER_HEIGHT);
        }

        ClampLauncherWindowSizeToDisplay(desiredWidth, desiredHeight);

        if (!SDL_CreateWindowAndRenderer(
            "Tilky_Engine Launcher",
            windowWidth,
            windowHeight,
            SDL_WINDOW_RESIZABLE,
            &window,
            &renderer
        )) {
            spdlog::critical("Failed to create window or renderer for launcher: {}", SDL_GetError());
            SDL_Quit();
            return;
        }

        CenterLauncherWindowOnDisplay();

        const char* rendererName = SDL_GetRendererName(renderer);
        spdlog::info("SDL renderer: {}", rendererName != nullptr ? rendererName : "<unknown>");

        rendererVSyncEnabled = SDL_SetRenderVSync(renderer, 1);
        if (!rendererVSyncEnabled) spdlog::warn("Failed to enable renderer VSync: {}", SDL_GetError());

        const fs::path basePath = ProjectManager::GetEngineBasePath();

        const fs::path iconPath = basePath / "LauncherAssets" / "Fox.png";
        spdlog::info("Loading window icon from: {}", iconPath.string());

        if (!fs::exists(iconPath)) spdlog::error("Icon file does not exist at {}", iconPath.string());
        else {
            SDL_Surface* windowIcon = IMG_Load(iconPath.string().c_str());

            if (windowIcon == nullptr) spdlog::error("Failed to load window icon: {}", SDL_GetError());
            else {
                if (!SDL_SetWindowIcon(window, windowIcon))
                    spdlog::error("Failed to set launcher window icon, {}", SDL_GetError());

                SDL_DestroySurface(windowIcon);
            }
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.IniFilename = nullptr; // this window is always repositioned/resized by us each frame; no per-widget layout is worth persisting

        const fs::path fontPath = ProjectManager::FindAssetPath("EngineAssets/Fonts/Notosans.ttf");

        spdlog::info("Loading ImGui font from: {}", fontPath.string());

        io.Fonts->AddFontFromFileTTF(fontPath.string().c_str(), 18.0f);

        // Tabs, section titles and numbers of the design below.
        if (const fs::path monoFontPath = ProjectManager::FindAssetPath("EngineAssets/Fonts/jetbrainsmono.ttf");
            fs::exists(monoFontPath))
            EditorFrames::monoFont = io.Fonts->AddFontFromFileTTF(monoFontPath.string().c_str());

        // The editor's default design (see EditorStyle.hpp), so the launcher
        // looks like the editor it opens.
        EditorStyle::Apply(EditorStyle::DEFAULT_DESIGN);

        ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
        ImGui_ImplSDLRenderer3_Init(renderer);

        const std::string langCode = launcherVariables->value("lang", std::string("en"));
        Localisation::LoadLanguage(langCode);
        RefreshLanguages();

        SDL_SetWindowTitle(window, Localisation::Get("launcher.name").c_str());

        const std::string sortModeStr = launcherVariables->value("sortMode", std::string("recent"));
        if (sortModeStr == "name") currentSortMode = SortMode::Name;
        else if (sortModeStr == "modified") currentSortMode = SortMode::DateModified;
        else currentSortMode = SortMode::RecentlyOpened;

        // Background/logo texture
        const fs::path logoPath = basePath / "LauncherAssets" / "LogoWithWhiteText.png";

        if (!fs::exists(logoPath)) spdlog::error("Background logo does not exists at: {}", logoPath.string());
        else {
            logo = IMG_LoadTexture(renderer, logoPath.string().c_str());

            if (logo == nullptr) spdlog::error("Failed to load logo {}", SDL_GetError());
            else {
                SDL_SetTextureBlendMode(logo, SDL_BLENDMODE_BLEND);
                SDL_SetTextureAlphaMod(logo, 145);
            }
        }

        MigrateProjectList();
        projectListDirty = true;

        EVM().Initialize();
        Samples().Initialize();
        OnlineTemplateManager().Initialize();

        launcherStarted = true;
    }

    void Update() {
        const Uint64 frameStart = SDL_GetTicksNS();

        if (!launcherStarted) {
            // Start() never completed successfully; make sure the main loop in
            // LauncherMain.cpp exits immediately instead of calling into a null window.
            quitRequested = true;
            return;
        }

        SDL_Event event;

        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);

            if (event.type == SDL_EVENT_QUIT) {
                quitRequested = true;
            }
        }

        SDL_GetWindowSize(window, &windowWidth, &windowHeight);
        if (launcherVariables != nullptr) {
            (*launcherVariables)["window"]["width"] = windowWidth;
            (*launcherVariables)["window"]["height"] = windowHeight;
        }

        const ImVec4 backgroundColor = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
        SDL_SetRenderDrawColorFloat(renderer, backgroundColor.x, backgroundColor.y, backgroundColor.z, 1.0f);
        SDL_RenderClear(renderer);

        // Draw the watermark logo BEFORE the ImGui draw data so it sits behind the UI
        // (previously this was drawn after ImGui's render call and painted over everything).
        DrawBackgroundLogo();

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        UpdateToasts(ImGui::GetIO().DeltaTime);
        PushEngineVersionInstallToasts();
        HandleSampleInstallEvents();

        ImGui::SetNextWindowSize(ImVec2(static_cast<float>(windowWidth), static_cast<float>(windowHeight)), ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);

        ImGui::Begin(Localisation::Get("launcher.name").c_str(), nullptr,
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground |
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);

        HandleGlobalShortcuts();

        DrawTopBar();

        constexpr float FOOTER_RESERVED_HEIGHT = 60.0f;
        const float listHeight = std::max(ImGui::GetContentRegionAvail().y - FOOTER_RESERVED_HEIGHT, 80.0f);
        DrawProjectList(listHeight);

        DrawFooter();

        DrawNewProjectModal();
        DrawRenameModal();
        DrawDeleteConfirmModal();
        DrawEngineVersionsModal();
        DrawRemoveVersionConfirmModal();
        DrawSettingsModal();

        ImGui::End();

        DrawToasts();

        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);

        SDL_RenderPresent(renderer);

        // SDL_RenderPresent blocks when VSync is active. If the current driver cannot
        // enable VSync, cap the launcher manually instead of running an unrestricted
        // busy loop that consumes an entire CPU core/GPU queue.
        if (!rendererVSyncEnabled) {
            const Uint64 frameElapsed = SDL_GetTicksNS() - frameStart;
            if (frameElapsed < TARGET_FRAME_NS) {
                SDL_DelayNS(TARGET_FRAME_NS - frameElapsed);
            }
        }
    }

    bool QuitRequested() {
        return quitRequested;
    }

    fs::path GetPendingProjectToOpen() {
        return pendingProjectToOpen;
    }

    void Destroy() {
        if (!launcherStarted) return;
        launcherStarted = false;

        // First: EngineVersionManager owns background threads (installs, manifest
        // fetch) that don't touch ImGui/SDL at all, so there's no ordering dependency
        // with the teardown below - doing it first just means we're not leaving
        // worker threads running any longer than necessary while the rest of this
        // function runs.
        EVM().Shutdown();
        Samples().Shutdown();
        OnlineTemplateManager().Shutdown();

        if (logo != nullptr) {
            SDL_DestroyTexture(logo);
            logo = nullptr;
        }
        ReleaseTemplateThumbnails();

        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();

        if (renderer != nullptr) {
            SDL_DestroyRenderer(renderer);
            renderer = nullptr;
        }

        if (window != nullptr) {
            SDL_DestroyWindow(window);
            window = nullptr;
        }

        SDL_Quit();

        launcherVariables = nullptr;
        rendererVSyncEnabled = false;
    }
}