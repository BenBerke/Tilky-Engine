//
// Created by berke on 6/2/2026.
//

#include "Headers/Runtime/RuntimeSession.hpp"
#include "Headers/Editor/Widgets/SearchCombo.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Runtime/RuntimeEditor/RuntimeEditor.hpp"
#include "Headers/Runtime/Renderer/IRenderer.hpp"
#include "Headers/Runtime/SaveSystem.hpp"
#include "Headers/Runtime/Sound/SoundManager.hpp"
#include "../EditorInternal.hpp"
#include "../HierarchyRows.hpp"
#include "Headers/Editor/MapEditor/TagExplorer.hpp"
#include "Headers/Editor/MapEditor/Comments.hpp"
#include "Headers/Editor/MapEditor/ObjExport.hpp"
#include "Headers/Editor/Wad/WadImport.hpp"
#include "Headers/Editor/Widgets/CommandPalette.hpp"
#include "Headers/Editor/Widgets/ComponentClipboard.hpp"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <format>
#include <cctype>
#include <array>
#include <cstdio>
#include <cstring>
#include <functional>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "Headers/Objects/ComponentRegistry.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Project/AutomapSettings.hpp"
#include "Headers/Project/FileDialogs.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"
#include "Headers/Editor/Widgets/EditorStyle.hpp"
#include "Headers/Editor/AssetBrowser/EditorTextureCache.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Engine/Profiler/Profiler.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/Entity.hpp"
#include "Headers/Project/DefaultAssets.hpp"
#include "Headers/Project/MessageTemplates.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Project/AssetSets.hpp"
#include "Headers/TagRegistry.hpp"
#include "Headers/GlobalEventVariables.hpp"
#include "Headers/Objects/UILayouts.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

// =============================================================================
//  Style helpers
// =============================================================================

static void PushDangerStyle() {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.15f, 0.15f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.20f, 0.20f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.10f, 0.10f, 1.00f));
}

static void PopDangerStyle() { ImGui::PopStyleColor(3); }

static void PushSuccessStyle() {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.45f, 0.20f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.58f, 0.26f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.10f, 0.35f, 0.15f, 1.00f));
}

static void PopSuccessStyle() { ImGui::PopStyleColor(3); }

static void PushAccentStyle() {
    ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::AccentShade(-0.15f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorStyle::Accent());
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorStyle::AccentShade(-0.30f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 1.00f, 1.00f, 1.00f));
}

static void PopAccentStyle() { ImGui::PopStyleColor(4); }

// One button of a pick-one group (modes, drawing tools): the selected one in
// the accent colour, the others in the theme's normal button colours.
static void PushToggleStyle(const bool selected) {
    if (selected) {
        PushAccentStyle();
        EditorFrames::nextButtonPressed = true;
        return;
    }

    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Button));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    // Not greyed out: grey text means a button can't be clicked.
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
}

static void PopToggleStyle() {
    ImGui::PopStyleColor(4);
    // Still set when the button was scrolled out of view and not drawn.
    EditorFrames::nextButtonPressed = false;
}

// Accent-barred label used as a lightweight section heading.
static void SectionHeader(const char *label) {
    // A short accent bar in front of the label, in the theme's accent colour.
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float height = ImGui::GetTextLineHeight();

    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(start.x, start.y + 1.0f),
        ImVec2(start.x + 3.0f, start.y + height - 1.0f),
        ImGui::GetColorU32(ImGuiCol_CheckMark),
        1.5f
    );

    ImGui::Indent(10.0f);
    ImGui::TextUnformatted(label);
    ImGui::Unindent(10.0f);
}

// Grey help text that wraps to the panel instead of running off its edge.
static void HintText(const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

// Tooltip shown after a short hover. Call immediately after the widget.
static void HoverTooltip(const char *text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// Button that stretches to fill the available horizontal space.
static bool FullWidthButton(const char *label) {
    return ImGui::Button(label, ImVec2(ImGui::GetContentRegionAvail().x, 0.0f));
}

// =============================================================================
//  Toast notification system
// =============================================================================

namespace {
    // Shared with the runtime editor (ImGuiDrawFunctions.cpp).
    using ImGuiDrawFunctions::ShowNotification;
    using ImGuiDrawFunctions::DrawNotification;

    constexpr Vector3 defaultWallColor = {205, 205, 205};
    constexpr Vector3 defaultSnapIndicator = {220, 255, 255};
    constexpr Vector3 defaultNormalEntityColor = {190, 190, 190};
    constexpr Vector3 defaultHighlightedEntityColor = {20, 20, 220};
    constexpr Vector3 defaultSpriteEntityColor = {100, 200, 100};

    constexpr Vector3 defaultNormalWallColor = {205, 205, 205};
    constexpr Vector3 defaultPortalWallColor = {150, 150, 150};
    constexpr Vector3 defaultHighlightedWallColor = {80, 220, 255};
    constexpr Vector3 defaultWallTickColor = {205, 205, 205};
    constexpr Vector3 defaultPortalWallTickColor = {150, 150, 150};

    constexpr Vector3 defaultLinedefColor = {135, 206, 250};
    constexpr Vector3 defaultLinedefEndpointColor = {135, 206, 250};

    constexpr Vector3 defaultHoveredSectorColor = {250, 250, 100};
    constexpr Vector3 defaultHighlightedSectorColor = {40, 40, 220};

    constexpr Vector3 defaultEventLinkColor = {255, 0, 0};
    constexpr Vector3 defaultColliderOutlineColor = {255, 220, 0};
    constexpr Vector3 defaultTriggerOutlineColor = {0, 255, 140};
    constexpr Vector4 defaultSceneCameraIconColor = {1.0f, 0.784f, 0.235f, 0.6f};

    constexpr Vector3 defaultKValidLineColor = {255, 220, 80};
    constexpr Vector3 defaultKInvalidLineColor = {230, 70, 70};
    constexpr Vector3 defaultKAnchorColor = {80, 220, 255};
    constexpr Vector4 defaultKValidFillColor = {1.0f, 0.863f, 0.314f, 0.28f};
    constexpr Vector4 defaultKInvalidFillColor = {0.90f, 0.27f, 0.27f, 0.28f};

    constexpr Vector3 defaultThemeTextColor = {255, 255, 255};
    constexpr Vector4 defaultGridColor = MapEditorInternal::DEFAULT_GRID_COLOR;

    constexpr Vector3 defaultBackgroundColor = MapEditorInternal::DEFAULT_BACKGROUND_COLOR;

    constexpr Vector3 defaultNormalHandleColor = {80, 220, 255};
    constexpr Vector3 defaultHighlightedHandleColor = {255, 255, 255};
    constexpr Vector3 defaultHandleOutlineColor = {20, 20, 20};

    constexpr Vector3 defaultGizmoXColor = {230, 60, 60};
    constexpr Vector3 defaultGizmoYColor = {80, 200, 80};
    constexpr Vector3 defaultGizmoZColor = {60, 110, 240};

    constexpr Uint8 defaultFilterdAlpha = 60;
} // namespace

// =============================================================================
//  Game export - the exporter process, waited on by a background thread so the
//  editor keeps running. Its output comes back through a pipe, which moves the
//  bar. Everything touching ImGui or notifications stays on the main thread.
// =============================================================================

namespace {
    struct GameExportJob {
        std::thread thread;
        std::atomic<bool> finished{false};
        std::atomic<float> progress{0.0f};

        // Written by the thread before `finished`, read after it.
        const char* failureKey = nullptr;
        const char* failureLog = nullptr;

        fs::path folder;

        // The exporter's "@summary" lines and "@report" path (see WriteExportReport).
        std::vector<std::string> summary;
        fs::path report;

        // Guards the process handle: the thread closes it, Cancel uses it.
        std::mutex processMutex;
        bool cancelled = false;
#ifdef _WIN32
        HANDLE process = nullptr;
#else
        pid_t process = -1;
#endif
    };

    std::unique_ptr<GameExportJob> gameExportJob;

    // The finished export's summary, shown in a popup until closed.
    bool exportReportPopupRequested = false;
    std::vector<std::string> exportReportSummary;
    fs::path exportReportPath;

    // Set when a quit was held back for the running export.
    bool exitAfterGameExport = false;
    bool exportQuitPopupRequested = false;

    // Sounds and the texture atlas load in the background after the editor
    // opens. Save & Play pressed before they are in waits for them, so Play
    // never starts with anything missing.
    bool playWhenLoaded = false;

    // Save & Play: what Play loads - the level's asset set, as an export
    // would keep it - is worked out on a thread, then its images and sounds
    // decode in the background (IRenderer::BeginTexturePreload,
    // SoundManager::BeginLevelPreload) while the wait dialog shows, so Play
    // starts without the window freezing. Play picks them up in StartPlay.
    struct PlayPreload {
        std::thread worker;
        std::atomic<bool> setReady{false};
        std::vector<std::string> images; // written by the worker before setReady
        std::vector<std::string> sounds;
        std::set<std::string> set;       // all of it, for AssetSets::ProvideSimulatedSet
        std::string levelKey;
        bool decoding = false;           // main thread: the preloads are started

        ~PlayPreload() {
            if (worker.joinable()) worker.join();
        }
    };
    std::unique_ptr<PlayPreload> playPreload;

    void StartPlayPreload() {
        const fs::path levelFile = LevelSerialization::FindLevelPath(LevelManager::CurrentLevel().name);
        if (levelFile.empty()) return;

        auto job = std::make_unique<PlayPreload>();
        job->levelKey = AssetSets::LevelKey(levelFile);
        job->worker = std::thread([raw = job.get(), levelFile, assets = ProjectManager::GetAssetsPath(),
                                   settings = ProjectManager::GetProjectFolder() / "ProjectSettings.json"] {
            AssetSets::Collector collector(assets);
            std::set<std::string> set = collector.ForLevel(levelFile);
            set.merge(collector.Always(settings));
            for (const std::string& name : set) {
                if (AssetSets::IsImageFile(name)) raw->images.push_back(name);
                else if (AssetSets::IsSoundFile(name)) raw->sounds.push_back(name);
            }
            raw->set = std::move(set);
            raw->setReady = true;
        });
        playPreload = std::move(job);
    }

    // Whether Play's preload is still going; starts the decoding once the set is known.
    bool PlayPreloadPending() {
        if (!playPreload) return false;
        if (!playPreload->setReady) return true;

        IRenderer* renderer = RuntimeSession::GetRenderer();
        if (!playPreload->decoding) {
            playPreload->worker.join();
            playPreload->decoding = true;
            // StartPlay's BeginLevel takes it instead of working it out again.
            AssetSets::ProvideSimulatedSet(playPreload->levelKey, std::move(playPreload->set));
            if (renderer != nullptr) renderer->BeginTexturePreload(playPreload->images);
            SoundManager::BeginLevelPreload(playPreload->sounds);
        }

        const auto [texturesDone, texturesTotal] = renderer != nullptr ? renderer->TexturePreloadProgress() : std::pair<size_t, size_t>{};
        const auto [soundsDone, soundsTotal] = SoundManager::LevelPreloadProgress();
        return texturesDone < texturesTotal || soundsDone < soundsTotal;
    }

    bool BackgroundLoadsPending() {
        const IRenderer* renderer = RuntimeSession::GetRenderer();
        return SoundManager::IsBackgroundLoading() || (renderer != nullptr && renderer->IsBackgroundLoading());
    }

    void CancelGameExport(GameExportJob& job) {
        std::lock_guard lock(job.processMutex);
        job.cancelled = true;
#ifdef _WIN32
        if (job.process != nullptr) TerminateProcess(job.process, 1);
#else
        if (job.process > 0) kill(job.process, SIGKILL);
#endif
    }

    // Splits the exporter's output into lines. "@progress <0-100>" moves the
    // bar; anything else goes on to the editor's console.
    class ExporterOutputReader {
    public:
        explicit ExporterOutputReader(GameExportJob& job) : job(job) {}

        void Feed(const char* data, const size_t size) {
            pending.append(data, size);

            size_t lineEnd;
            while ((lineEnd = pending.find('\n')) != std::string::npos) {
                HandleLine(pending.substr(0, lineEnd));
                pending.erase(0, lineEnd + 1);
            }
        }

        void Finish() {
            if (!pending.empty()) HandleLine(pending);
            pending.clear();
        }

    private:
        void HandleLine(std::string line) {
            if (!line.empty() && line.back() == '\r') line.pop_back();

            static constexpr std::string_view marker = "@progress ";
            if (line.starts_with(marker)) {
                job.progress = static_cast<float>(std::atoi(line.c_str() + marker.size())) / 100.0f;
                return;
            }

            static constexpr std::string_view summaryMarker = "@summary ";
            if (line.starts_with(summaryMarker)) {
                job.summary.push_back(line.substr(summaryMarker.size()));
                return;
            }

            // Art from copyrighted WADs (see PrepareWadArt in the exporter).
            static constexpr std::pair<std::string_view, const char*> wadMarkers[] = {
                {"@wad-notice ", "editor.export.wad_notice"},
                {"@wad-freedoom ", "editor.export.wad_freedoom"},
                {"@wad-changed ", "editor.export.wad_changed"},
                {"@wad-problems ", "editor.export.wad_problems"},
            };
            for (const auto& [wadMarker, key] : wadMarkers) {
                if (!line.starts_with(wadMarker)) continue;
                std::string text = Localisation::Get(key);
                if (const size_t at = text.find("%s"); at != std::string::npos) text.replace(at, 2, line.substr(wadMarker.size()));
                job.summary.push_back(std::move(text));
                return;
            }

            static constexpr std::string_view reportMarker = "@report ";
            if (line.starts_with(reportMarker)) {
                job.report = fs::u8path(line.substr(reportMarker.size()));
                return;
            }

            std::cout << line << std::endl;
        }

        GameExportJob& job;
        std::string pending;
    };

    void SetExportFailure(GameExportJob& job, const char* logMessage, const char* notificationKey) {
        job.failureLog = logMessage;
        job.failureKey = notificationKey;
    }

    // Runs on the export thread.
    void RunExporterProcess(GameExportJob& job, const fs::path& exporterExe, const fs::path& standaloneExe,
                            const fs::path& projectMetadata, const fs::path& exportFolder, const fs::path& engineBasePath,
                            const std::string& renderer, const std::string& platforms, const bool freedoomSubstitute) {
        // The exported game's renderer and platforms, as Export Game asked.
        const std::string rendererArgument = "--renderer=" + renderer;
        const std::string platformsArgument = "--platforms=" + platforms;
        // Ticked in Export Game: Freedoom may stand in for a copyrighted WAD.
        const std::string freedoomArgument = freedoomSubstitute ? "--freedoom-substitute" : "";
        ExporterOutputReader output(job);
        char buffer[4096];

#ifdef _WIN32
        std::wstring commandLine =
                L"\"" + exporterExe.wstring() + L"\" " +
                L"\"" + projectMetadata.wstring() + L"\" " +
                L"\"" + exportFolder.wstring() + L"\" " +
                L"\"" + standaloneExe.wstring() + L"\" " +
                fs::path(rendererArgument).wstring() + L" " +
                fs::path(platformsArgument).wstring();
        if (freedoomSubstitute) commandLine += L" " + fs::path(freedoomArgument).wstring();

        SECURITY_ATTRIBUTES pipeAttributes{};
        pipeAttributes.nLength = sizeof(pipeAttributes);
        pipeAttributes.bInheritHandle = TRUE;

        HANDLE pipeRead = nullptr;
        HANDLE pipeWrite = nullptr;
        if (!CreatePipe(&pipeRead, &pipeWrite, &pipeAttributes, 0)) {
            SetExportFailure(job, "Export failed: could not launch process.", "editor.notification.export_failed_launch_process");
            return;
        }
        SetHandleInformation(pipeRead, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOW startupInfo{};
        startupInfo.cb = sizeof(startupInfo);
        startupInfo.dwFlags = STARTF_USESTDHANDLES;
        startupInfo.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        startupInfo.hStdOutput = pipeWrite;
        startupInfo.hStdError = pipeWrite;
        PROCESS_INFORMATION processInfo{};

        const BOOL started = CreateProcessW(exporterExe.wstring().c_str(), commandLine.data(),
                                            nullptr, nullptr, TRUE, 0, nullptr,
                                            engineBasePath.wstring().c_str(),
                                            &startupInfo, &processInfo);

        // The child has its own copy; holding ours would keep the pipe open
        // after the child exits, and the read below would never end.
        CloseHandle(pipeWrite);

        if (!started) {
            CloseHandle(pipeRead);
            SetExportFailure(job, "Export failed: could not launch process.", "editor.notification.export_failed_launch_process");
            return;
        }

        {
            std::lock_guard lock(job.processMutex);
            job.process = processInfo.hProcess;
            if (job.cancelled) TerminateProcess(processInfo.hProcess, 1);
        }

        DWORD bytesRead = 0;
        while (ReadFile(pipeRead, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0)
            output.Feed(buffer, bytesRead);
        output.Finish();
        CloseHandle(pipeRead);

        WaitForSingleObject(processInfo.hProcess, INFINITE);

        DWORD exitCode = 1;
        GetExitCodeProcess(processInfo.hProcess, &exitCode);

        {
            std::lock_guard lock(job.processMutex);
            job.process = nullptr;
        }
        CloseHandle(processInfo.hProcess);
        CloseHandle(processInfo.hThread);

        if (exitCode != 0)
            SetExportFailure(job, "Export failed. Check logs.", "editor.notification.export_failed_check_logs");
#else
        int pipeEnds[2];
        if (pipe(pipeEnds) != 0) {
            SetExportFailure(job, "Export failed: fork error.", "editor.notification.export_failed_fork_error");
            return;
        }

        const pid_t pid = fork();
        if (pid < 0) {
            close(pipeEnds[0]);
            close(pipeEnds[1]);
            SetExportFailure(job, "Export failed: fork error.", "editor.notification.export_failed_fork_error");
            return;
        }

        if (pid == 0) {
            dup2(pipeEnds[1], STDOUT_FILENO);
            dup2(pipeEnds[1], STDERR_FILENO);
            close(pipeEnds[0]);
            close(pipeEnds[1]);

            execl(exporterExe.c_str(), exporterExe.c_str(),
                  projectMetadata.c_str(), exportFolder.c_str(),
                  standaloneExe.c_str(), rendererArgument.c_str(), platformsArgument.c_str(),
                  freedoomSubstitute ? freedoomArgument.c_str() : static_cast<char *>(nullptr), static_cast<char *>(nullptr));
            _exit(127);
        }

        close(pipeEnds[1]);

        {
            std::lock_guard lock(job.processMutex);
            job.process = pid;
            if (job.cancelled) kill(pid, SIGKILL);
        }

        ssize_t bytesRead;
        while ((bytesRead = read(pipeEnds[0], buffer, sizeof(buffer))) > 0)
            output.Feed(buffer, static_cast<size_t>(bytesRead));
        output.Finish();
        close(pipeEnds[0]);

        int status = 0;
        const pid_t waited = waitpid(pid, &status, 0);

        {
            std::lock_guard lock(job.processMutex);
            job.process = -1;
        }

        if (waited < 0)
            SetExportFailure(job, "Export failed: wait error.", "editor.notification.export_failed_wait_error");
        else if (!WIFEXITED(status))
            SetExportFailure(job, "Export failed: abnormal exit.", "editor.notification.export_failed_abnormal_exit");
        else if (WEXITSTATUS(status) != 0)
            SetExportFailure(job, "Export failed. Check logs.", "editor.notification.export_failed_check_logs");
#endif
    }

    // Reports a finished export. Called every frame from the menu bar.
    void PollGameExport() {
        if (!gameExportJob || !gameExportJob->finished) return;

        gameExportJob->thread.join();
        const std::unique_ptr<GameExportJob> job = std::move(gameExportJob);

        const bool exitNow = exitAfterGameExport && (job->cancelled || job->failureKey == nullptr);
        exitAfterGameExport = false;

        if (job->cancelled) {
            spdlog::info("Export cancelled: {}", job->folder.string());
            ShowNotification(Localisation::Get("editor.notification.export_cancelled").c_str());
        } else if (job->failureKey != nullptr) {
            // The editor stays open even if it was waiting to close, so the
            // failure gets seen.
            spdlog::error("{}", job->failureLog);
            ShowNotification(Localisation::Get(job->failureKey).c_str(), /*isError=*/true);
        } else {
            spdlog::info("Export completed successfully to {}", job->folder.string());
            ShowNotification(Localisation::Get("editor.notification.export_complete").c_str());

            // Not while closing: nobody would read it.
            if (!exitNow && !job->summary.empty()) {
                exportReportSummary = job->summary;
                exportReportPath = job->report;
                exportReportPopupRequested = true;
            }
        }

        if (exitNow) {
            MapEditorInternal::shutdown = true;
            MapEditorInternal::quit = true;
        }
    }

    void DrawExportReportPopup() {
        if (exportReportPopupRequested) {
            ImGui::OpenPopup("##ExportReport");
            exportReportPopupRequested = false;
        }

        ImGui::SetNextWindowSizeConstraints(ImVec2(360.0f, 0.0f), ImVec2(640.0f, FLT_MAX));
        if (!ImGui::BeginPopupModal("##ExportReport", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

        ImGui::Text("%s", Localisation::Get("editor.export_report.title").c_str());
        ImGui::Separator();
        ImGui::Spacing();

        // Bullet + Text rather than BulletText, which ignores the wrap position.
        ImGui::PushTextWrapPos(600.0f);
        for (const std::string& line : exportReportSummary) {
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::TextUnformatted(line.c_str());
        }
        ImGui::PopTextWrapPos();

        ImGui::Spacing();

        const bool hasReport = !exportReportPath.empty();
        if (!hasReport) ImGui::BeginDisabled();
        if (ImGui::Button(Localisation::Get("editor.export_report.show").c_str())) {
            if (!SDL_OpenURL(("file:///" + exportReportPath.generic_string()).c_str()))
                spdlog::error("Couldn't open the export report {}: {}", exportReportPath.string(), SDL_GetError());
        }
        if (!hasReport) ImGui::EndDisabled();
        if (hasReport && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", exportReportPath.string().c_str());

        ImGui::SameLine();
        if (ImGui::Button(Localisation::Get("common.close").c_str(), ImVec2(80.0f, 0.0f))) ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }

    void DrawGameExportBar(const float width) {
        if (!gameExportJob) return;

        const float progress = gameExportJob->progress;

        char label[64];
        std::snprintf(label, sizeof(label), Localisation::Get("editor.export.progress").c_str(),
                      static_cast<int>(progress * 100.0f));

        ImGui::ProgressBar(progress, ImVec2(width, ImGui::GetTextLineHeightWithSpacing()), label);
    }

    // Width that fits the bar's text, or the Export Game item it replaces.
    float GameExportBarWidth() {
        const float exportLabelWidth = ImGui::CalcTextSize(Localisation::Get("editor.export").c_str()).x;
        return std::max(exportLabelWidth, 130.0f);
    }
}

// =============================================================================
//  RunExporter - starts exporting the game into `exportFolder`. Toasts come from
//  here if it can't start, and from PollGameExport once it ends.
// =============================================================================

static bool RunExporter(const fs::path& exportFolder, const std::string& renderer, const std::string& platforms,
                        const bool freedoomSubstitute) {
    const fs::path engineBasePath = ProjectManager::GetEngineBasePath();

#ifdef _WIN32
    const fs::path exporterExe = engineBasePath / "tilky_exporter.exe";
    const fs::path standaloneExe = engineBasePath / "Standalone.exe";
#else
    const fs::path exporterExe = engineBasePath / "tilky_exporter";
    const fs::path standaloneExe = engineBasePath / "Standalone";
#endif

    const fs::path projectMetadata = ProjectManager::GetProjectFiles();

    auto fail = [](const char *logMsg, const char *userMsg, const std::string &detail = "") -> bool {
        spdlog::error("{}{}", logMsg, detail.empty() ? "" : ": " + detail);
        ShowNotification(userMsg, /*isError=*/true);
        return false;
    };

    if (!fs::exists(exporterExe))
        return fail("Export failed: exporter not found.",
                    Localisation::Get("editor.notification.export_failed_exporter_not_found").c_str());
    if (!fs::exists(standaloneExe))
        return fail("Export failed: Standalone not found.",
                    Localisation::Get("editor.notification.export_failed_standalone_not_found").c_str());
    if (!fs::exists(projectMetadata))
        return fail("Export failed: project metadata missing.",
                    Localisation::Get("editor.notification.export_failed_project_metadata_missing").c_str());

    try { fs::create_directories(exportFolder); } catch (const std::exception &e) {
        return fail("Export failed: can't create output folder.",
                    Localisation::Get("editor.notification.export_failed_create_output_folder").c_str(), e.what());
    }

    spdlog::info("Running exporter to {}", exportFolder.string());

    gameExportJob = std::make_unique<GameExportJob>();
    gameExportJob->folder = exportFolder;

    GameExportJob& job = *gameExportJob;
    job.thread = std::thread([&job, exporterExe, standaloneExe, projectMetadata, exportFolder, engineBasePath, renderer, platforms, freedoomSubstitute] {
        RunExporterProcess(job, exporterExe, standaloneExe, projectMetadata, exportFolder, engineBasePath, renderer, platforms, freedoomSubstitute);
        job.finished = true;
    });

    return true;
}

// =============================================================================
//  Hierarchy helpers shared with the UI Editor (declared in EditorInternal.hpp)
// =============================================================================

namespace MapEditorInternal {
    // The Map panel's toolbar, defined with the panels far below.
    void DrawMapToolbar();

    // Small rounded count badge rendered inline (SameLine after the header).
    void DrawCountBadge(const int count) {
        if (count <= 0) return;
        char buf[16];
        std::snprintf(buf, sizeof(buf), " %d ", count);

        ImVec4 badge = EditorStyle::Accent();
        badge.w = 0.55f;

        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, badge);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, badge);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, badge);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 1.00f, 1.00f, 1.00f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 1.0f));
        ImGui::SmallButton(buf);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(4);
    }

    void DrawHierarchyTypeIcon(const char *icon, const char *fallback, const ImVec4 &color) {
        // Pastel colours read well on the dark theme but wash out on the
        // light one, so darken them when the window background is light.
        const ImVec4 &background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
        const bool lightTheme = background.x + background.y + background.z > 1.5f;
        const ImVec4 shown = lightTheme
                                 ? ImVec4(color.x * 0.55f, color.y * 0.55f, color.z * 0.55f, color.w)
                                 : color;

        if (editorIconFont == nullptr) {
            ImGui::PushStyleColor(ImGuiCol_Text, shown);
            ImGui::TextUnformatted(fallback);
            ImGui::PopStyleColor();
            return;
        }

        const float slotWidth = ImGui::GetFontSize() * 1.2f;
        const float lineHeight = ImGui::GetTextLineHeight();
        const ImVec2 start = ImGui::GetCursorScreenPos();

        ImGui::PushFont(editorIconFont, ImGui::GetFontSize() * 0.8f);
        const ImVec2 iconSize = ImGui::CalcTextSize(icon);
        ImGui::GetWindowDrawList()->AddText(
            ImVec2(start.x + (slotWidth - iconSize.x) * 0.5f, start.y + (lineHeight - iconSize.y) * 0.5f),
            ImGui::GetColorU32(shown),
            icon
        );
        ImGui::PopFont();

        ImGui::Dummy(ImVec2(slotWidth, lineHeight));
    }

    bool ClearSearchButton(const char *id) {
        ImGui::PushID(id);

        const float size = ImGui::GetFrameHeight();
        bool pressed;

        if (editorIconFont != nullptr) {
            ImGui::PushFont(editorIconFont, ImGui::GetFontSize() * 0.75f);
            pressed = ImGui::Button(ICON_FA_XMARK, ImVec2(size, size));
            ImGui::PopFont();
        }
        else pressed = ImGui::Button("x", ImVec2(size, size));

        ImGui::PopID();
        return pressed;
    }

    // Makes the hierarchy row just drawn draggable onto a matching
    // Entity/Wall/Sector script field. The row's Selectable only fires on a
    // click-release over itself, so dragging a row away never selects it
    // (and never swaps the inspector the user is dropping into).
    void HierarchyRowDragSource(const char *payloadType, const ID id, const std::string &label, const bool nests) {
        if (!ImGui::BeginDragDropSource()) return;

        const LevelObjectDragPayload payload{id, false};
        ImGui::SetDragDropPayload(payloadType, &payload, sizeof(payload));

        ImGui::TextUnformatted(label.c_str());
        ImGui::TextDisabled("%s", Localisation::Get(nests ? "editor.hierarchy.drag_hint" : "editor.hierarchy.drag_hint_flat").c_str());
        ImGui::EndDragDropSource();
    }

    std::string SectorHierarchyLabel(const Sector &sector) {
        if (sector.name.empty())
            return Localisation::Get("editor.hierarchy.sector") + " #" + std::to_string(sector.id);
        return sector.name + "  (#" + std::to_string(sector.id) + ")";
    }

    std::string LinedefHierarchyLabel(const Linedef &linedef) {
        if (linedef.name.empty()) return "Linedef #" + std::to_string(linedef.id);
        return linedef.name + " (#" + std::to_string(linedef.id) + ")";
    }

    std::string WallHierarchyLabel(const Wall &wall) {
        if (wall.name.empty()) return "Wall #" + std::to_string(wall.id);
        return wall.name + "  (#" + std::to_string(wall.id) + ")";
    }
}

// =============================================================================
//  Anonymous namespace — all private UI state and drawing
// =============================================================================

namespace {
    constexpr bool DRAGGABLE = true;

    using namespace Localisation;
    using namespace MapEditorInternal;

    ImGuiDrawFunctions::EntityInspectorState entityInspectorState;
    InspectorEditTracker entityInspectorEdit;
    GeometryInspectorEditTracker sectorInspectorEdit;
    GeometryInspectorEditTracker wallInspectorEdit;
    LinedefInspectorEditTracker linedefInspectorEdit;

    std::optional<std::string> pendingLevelToLoad;

    bool projectSettingsOpen = false;
    bool userSettingsOpen = false;
    bool userSettingsWasOpen = false;

    bool engineSettingsOpen = false;

    // The Guide window and the page it shows (an index into GUIDE_PAGES).
    bool guideOpen = false;
    int guidePage = 0;

    bool createLevelModalRequested = false;

    // Confirmation guards
    bool shutdownConfirmOpen = false;
    bool closeRequestOpen = false; // the window's close button was pressed

    // Project > Switch Renderer: asks to restart once the choice is saved.
    bool rendererRestartPopupRequested = false;
    // Export Game asks which renderer the game uses before the folder.
    bool exportRendererPopupRequested = false;
    std::string gameExportRenderer = "opengl";

    // Export Game's platforms. Ids match the exporter's and versions.json.
    struct GameExportPlatform {
        const char* id;
        const char* labelKey;
        bool windows;
    };
    constexpr GameExportPlatform gameExportPlatformList[] = {
        {"windows-x64", "editor.export.platform.windows", true},
        {"linux-x64", "editor.export.platform.linux", false},
        {"macos-arm64", "editor.export.platform.macos", false},
    };
    bool gameExportPlatformTicked[std::size(gameExportPlatformList)] = {};
    bool gameExportPlatformsInitialized = false;
    // Export Game's Freedoom choice, shown only for a project with art from a
    // copyrighted WAD. Off until ticked; then kept for the session.
    bool gameExportHasWadArt = false;
    bool gameExportFreedoom = false;

    const char* HostExportPlatform() {
#if defined(_WIN32)
        return "windows-x64";
#elif defined(__APPLE__)
        return "macos-arm64";
#else
        return "linux-x64";
#endif
    }

    // A platform can be exported if this engine has its runtime: in
    // Runtimes/<id>/ (engine versions from the launcher have all three), or
    // this machine's own Standalone beside the engine (any build).
    bool GameExportPlatformAvailable(const GameExportPlatform& platform) {
        if (std::string_view(platform.id) == HostExportPlatform()) return true;

        std::error_code ec;
        const fs::path runtime = ProjectManager::GetEngineBasePath() / "Runtimes" / platform.id /
                                 (platform.windows ? "Standalone.exe" : "Standalone");
        return fs::is_regular_file(runtime, ec);
    }

    // "windows-x64,linux-x64" for the exporter; empty if none is ticked.
    std::string TickedGameExportPlatforms() {
        std::string list;
        for (size_t i = 0; i < std::size(gameExportPlatformList); ++i) {
            if (!gameExportPlatformTicked[i] || !GameExportPlatformAvailable(gameExportPlatformList[i])) continue;
            if (!list.empty()) list += ',';
            list += gameExportPlatformList[i].id;
        }
        return list;
    }

    // Hierarchy search
    char hierarchySearchBuf[64] = "";

    // Unsaved-changes flag — set on any edit, cleared on Save / new level.
    // Other files set it through MapEditorInternal::MarkUnsavedChanges().

    // Set when the wall inspector moves an endpoint, cleared once the
    // topology rebuild it needs has run. Drag-style widgets report a
    // change every frame they're held, and that rebuild re-derives every
    // sector in the level, so it waits for the widget to be released
    // rather than running per frame.
    bool wallGeometryDirtyFromInspector = false;

    // =========================================================================
    //  Utility
    // =========================================================================

    Entity *FindEntityById(Level &level, const ID entityId) {
        for (Entity &entity: level.entities)
            if (entity.id == entityId) return &entity;
        return nullptr;
    }

    void ResetInspectorState() {
        entityInspectorState = {};
    }

    // =========================================================================
    //  CreateNewLevel — defined early so DrawCreateLevelModal can call it
    // =========================================================================

    void CreateNewLevel(const std::string &levelName) {
        if (!Editor::currentMap.empty()) Save(Editor::currentMap);

        StopRuntimeView();

        Level &level = LevelManager::CurrentLevel();
        level = Level{};
        level.name = levelName;

        level.nextEntityID = 1;
        level.nextSectorID = 0;
        level.nextWallID = 0;

        sectorBeingCreated.clear();
        pendingSectorParams = PendingSectorParams{};

        dots.clear();
        dotIDToIndex.clear();
        nextDotID = 0;

        ClearWallSelection();
        ClearLinedefSelection();
        ClearSectorSelection();
        ClearEntitySelection();

        ResetInspectorState();

        ClearUndoHistory();

        Editor::currentMap = levelName;

        MapQueries::RebuildSectorRuntimeLinks(level);

        hasUnsavedChanges = false;

        StartRuntimeView();

        // Remembered so the next launch reopens this level (startup falls
        // back to another level if this one is never saved).
        if (ProjectManager::GetLastOpenLevelName() != levelName) ProjectManager::SetLastOpenLevelName(levelName);

        spdlog::info("Created new level: {}", levelName);
    }


    // =========================================================================
    //  Prefab placement
    // =========================================================================

    // A world prefab dropped on the canvas: a new instance at `worldPoint`,
    // standing on the floor of the sector there (or at 0 outside any sector).
    void PlacePrefab(const std::string& reference, const Vector2 worldPoint) {
        Level& level = LevelManager::CurrentLevel();

        const Level* prefab = Prefab::Get(reference);
        if (prefab == nullptr) return;

        if (prefab->ui_transforms.Has(Prefab::RootOf(*prefab).id)) {
            spdlog::warn("{} is a UI prefab - drop it in the UI editor instead", reference);
            return;
        }

        EntitiesSnapshot before = CaptureEntitiesSnapshot();

        const ID id = Prefab::Instantiate(level, reference);
        if (id == INVALID_ID) return;

        PushEntitiesUndo(std::move(before), "editor.history.place_entity");

        const int sectorIndex = MapQueries::FindSectorContainingPoint(level.sectors, worldPoint);
        const float floorHeight = sectorIndex >= 0 && !level.sectors[sectorIndex].floors.empty()
            ? level.sectors[sectorIndex].floors.front().floor.height
            : 0.0f;

        if (ComponentTransform* transform = level.transforms.Get(id))
            transform->SetPosition({worldPoint.x, floorHeight, worldPoint.y});
        level.PlaceEntityDescendants(id);

        currentMode = MODE_ENTITY;
        SelectEntity(id);
        hasUnsavedChanges = true;
    }

    // A model file dropped on the canvas: a new entity named after the file
    // with a Model component showing it, at `worldPoint` on the floor of the
    // sector there (or at 0 outside any sector).
    void PlaceModel(const std::string& reference, const Vector2 worldPoint) {
        if (reference.empty()) return;

        Level& level = LevelManager::CurrentLevel();
        EntitiesSnapshot before = CaptureEntitiesSnapshot();

        const ID id = CreateModelEntity(level, reference);
        if (id == INVALID_ID) return;

        PushEntitiesUndo(std::move(before), "editor.history.place_entity");

        const int sectorIndex = MapQueries::FindSectorContainingPoint(level.sectors, worldPoint);
        const float floorHeight = sectorIndex >= 0 && !level.sectors[sectorIndex].floors.empty()
            ? level.sectors[sectorIndex].floors.front().floor.height
            : 0.0f;

        if (ComponentTransform* transform = level.transforms.Get(id))
            transform->SetPosition({worldPoint.x, floorHeight, worldPoint.y});

        currentMode = MODE_ENTITY;
        SelectEntity(id);
        hasUnsavedChanges = true;
    }

    // =========================================================================
    //  DrawDockSpaceHost
    // =========================================================================

    void DrawPlayControls();

    constexpr const char* MAP_PANEL_WINDOW_NAME = "###MapEditorMap";
    constexpr const char* SCENE_PANEL_WINDOW_NAME = "###RuntimeEditorScene";

    // The dock node a window is in (0: floating, or never drawn).
    ImGuiID DockIdOfWindow(const ImGuiID windowID) {
        if (const ImGuiWindow* window = ImGui::FindWindowByID(windowID)) return window->DockId;
        if (const ImGuiWindowSettings* settings = ImGui::FindWindowSettingsByID(windowID)) return settings->DockId;
        return 0;
    }

    // Window > Reset Layout: the default layout on the next frame.
    bool resetLayoutRequested = false;

    // The UI panel starts as a tab beside Scene, and ImGui brings a tab it
    // hasn't seen to the front: for this many frames Scene is put back there.
    constexpr int KEEP_SCENE_TAB_FRAMES = 4;
    int keepSceneTabFrames = 0;

    // The default layout: the Map and Scene panels side by side in the
    // middle with the UI panel as a tab beside Scene, the inspector and the level's panels as tabs on the right, the
    // Asset Browser and the other shared panels as tabs along the bottom.
    // Windows not open now go there when opened.
    void BuildDefaultLayout(const ImGuiID dockspaceID) {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();

        ImGui::DockBuilderRemoveNode(dockspaceID);
        ImGui::DockBuilderAddNode(dockspaceID, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspaceID, viewport->WorkSize);

        // The remaining part of each split keeps the middle (central) node,
        // so it ends up the Map's.
        ImGuiID right = 0, rest = 0, bottom = 0, middle = 0, scene = 0, map = 0;
        ImGui::DockBuilderSplitNode(dockspaceID, ImGuiDir_Right, 0.24f, &right, &rest);
        ImGui::DockBuilderSplitNode(rest, ImGuiDir_Down, 0.28f, &bottom, &middle);
        ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.5f, &scene, &map);

        ImGui::DockBuilderDockWindow(MAP_PANEL_WINDOW_NAME, map);
        ImGui::DockBuilderDockWindow(SCENE_PANEL_WINDOW_NAME, scene);
        ImGui::DockBuilderDockWindow(UI_PANEL_WINDOW_NAME, scene);
        keepSceneTabFrames = KEEP_SCENE_TAB_FRAMES;

        // Window names as each panel's Begin() gives them.
        ImGui::DockBuilderDockWindow("###MapInspector", right);
        ImGui::DockBuilderDockWindow("###EditorPanel", right);
        ImGui::DockBuilderDockWindow(Get("editor.world_settings").c_str(), right);
        ImGui::DockBuilderDockWindow(Get("editor.hierarchy").c_str(), right);

        ImGui::DockBuilderDockWindow(Get("editor.asset_browser").c_str(), bottom);
        ImGui::DockBuilderDockWindow(Get("editor.history").c_str(), bottom);
        ImGui::DockBuilderDockWindow("###TagExplorer", bottom);
        ImGui::DockBuilderDockWindow("###Comments", bottom);

        ImGui::DockBuilderFinish(dockspaceID);
    }

    // Before the dock space is drawn. The first run (no saved layout for the
    // Map panel) gets the default layout. Otherwise, once per run, the Map
    // and Scene panels are put side by side (map left, 3D right) unless the
    // layout already keeps them apart: a layout from before the 3D view was a
    // panel next to the map has them as tabs of one node, or Scene not at
    // all. Moved later, everything stays where it was put (imgui.ini).
    void ArrangeEditorLayout(const ImGuiID dockspaceID) {
        static bool layoutChecked = false;

        if (resetLayoutRequested) {
            resetLayoutRequested = false;
            layoutChecked = true;
            BuildDefaultLayout(dockspaceID);
            return;
        }

        if (layoutChecked) return;

        const ImGuiID mapWindowID = ImHashStr(MAP_PANEL_WINDOW_NAME);
        if (ImGui::FindWindowByID(mapWindowID) == nullptr && ImGui::FindWindowSettingsByID(mapWindowID) == nullptr) {
            layoutChecked = true;
            BuildDefaultLayout(dockspaceID);
            return;
        }

        if (!RuntimeSession::EditorViewRunning()) return;

        // The node and its middle exist once DockSpace() ran (or the
        // layout loaded): with none, the panels dock in its middle that
        // frame, and are split here on the next.
        const ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(dockspaceID);
        if (central == nullptr) return;
        layoutChecked = true;

        const ImGuiID mapDock = DockIdOfWindow(ImHashStr(MAP_PANEL_WINDOW_NAME));
        const ImGuiID sceneDock = DockIdOfWindow(ImHashStr(SCENE_PANEL_WINDOW_NAME));
        if (mapDock != 0 && sceneDock != 0 && mapDock != sceneDock) return;

        ImGuiID left = 0;
        ImGuiID right = 0;
        ImGui::DockBuilderSplitNode(central->ID, ImGuiDir_Right, 0.5f, &right, &left);
        ImGui::DockBuilderDockWindow(MAP_PANEL_WINDOW_NAME, left);
        ImGui::DockBuilderDockWindow(SCENE_PANEL_WINDOW_NAME, right);
        ImGui::DockBuilderFinish(dockspaceID);
    }

    ImGuiID DrawDockSpaceHost() {
        const ImGuiViewport *viewport = ImGui::GetMainViewport();

        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);

        constexpr ImGuiWindowFlags flags =
                ImGuiWindowFlags_NoDocking |
                ImGuiWindowFlags_NoTitleBar |
                ImGuiWindowFlags_NoCollapse |
                ImGuiWindowFlags_NoResize |
                ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoBringToFrontOnFocus |
                ImGuiWindowFlags_NoNavFocus |
                ImGuiWindowFlags_NoBackground;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

        ImGui::Begin("Dockspace##MainDockspaceHost", nullptr, flags);
        ImGui::PopStyleVar(3);

        const ImGuiID dockspaceID = ImGui::GetID("MainDockspace");
        ArrangeEditorLayout(dockspaceID);
        ImGui::DockSpace(dockspaceID, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_PassthruCentralNode);

        ImGui::End();

        // The runtime editor's Scene panel docks in it too (drawn later).
        mainDockSpaceID = dockspaceID;
        return dockspaceID;
    }

    // The map canvas, drawn into the renderer's Map target at this panel's
    // size (Editor::Update), with the legend and comment icons over it. A
    // normal dockable window, like the runtime editor's Scene panel; it
    // starts in the dock space's middle.
    void DrawMapPanel(const ImGuiID dockSpaceID) {
        if (const ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(dockSpaceID))
            ImGui::SetNextWindowDockID(central->ID, ImGuiCond_FirstUseEver);
        else
            ImGui::SetNextWindowDockID(dockSpaceID, ImGuiCond_FirstUseEver);

        // No scrolling (the wheel zooms the map), and clicking it doesn't
        // lift it over other windows: the toolbar's menus float above it. No
        // keyboard navigation inside it, so the arrow keys and Space stay
        // the canvas's.
        constexpr ImGuiWindowFlags mapFlags =
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoNavInputs;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        const bool open = ImGui::Begin((Get("editor.map_panel") + MAP_PANEL_WINDOW_NAME).c_str(), nullptr, mapFlags);
        ImGui::PopStyleVar();

        mapMouseFree = false;
        mapPanelWindowID = ImGui::GetCurrentWindow()->ID;

        if (!open) {
            ImGui::End();
            return;
        }

        // Play, Undo and Redo sit in the main menu bar (DrawPlayControls).
        MapEditorInternal::DrawMapToolbar();

        const ImVec2 min = ImGui::GetCursorScreenPos();
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const ImVec2 size = {std::max(std::floor(available.x), 1.0f), std::max(std::floor(available.y), 1.0f)};

        mapPanelOrigin = {min.x, min.y};
        mapPanelSize = {size.x, size.y};

        ImDrawList* drawList = ImGui::GetWindowDrawList();

        // The renderer says which way up its image is (GL keeps the bottom
        // row first). Drawn at the size it was rendered at (last frame's
        // panel size) so a resize never stretches it.
        if (const IRenderer::PanelImage image = canvasRenderer != nullptr ? canvasRenderer->GetPanelImage(IRenderer::PanelTarget::Map)
                                                                          : IRenderer::PanelImage{};
            image.texture != ImTextureID{})
            drawList->AddImage(image.texture, min,
                               ImVec2(min.x + static_cast<float>(screenWidth), min.y + static_cast<float>(screenHeight)),
                               image.uv0, image.uv1);

        // Takes every button, so clicks reach the canvas instead of
        // dragging the window around.
        ImGui::InvisibleButton("##MapCanvas", size,
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);

        mapMouseFree = ImGui::IsItemHovered() || ImGui::IsItemActive();

        // Asset drops: a prefab or model is placed under the cursor, a texture is
        // applied to the wall, sector or sprite under it, a script is added
        // to the sector under it.
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Prefab)))
                PlacePrefab(AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Prefab),
                            ScreenToWorld(MapMousePosition(), cameraPos));

            // A model file becomes a new entity with a Model component showing it.
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Model)))
                PlaceModel(AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Model),
                           ScreenToWorld(MapMousePosition(), cameraPos));

            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Texture)))
                DropTextureOnCanvas(AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Texture),
                                    ScreenToWorld(MapMousePosition(), cameraPos));

            // A script is added to the sector under the cursor, the same way.
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Script)))
                DropScriptOnCanvas(AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Script),
                                   ScreenToWorld(MapMousePosition(), cameraPos));

            // A sector preset goes to the sector under the cursor (the
            // innermost one), or the whole selection when that's in it: to
            // its bottom floor when the preset only holds floor parts.
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::SectorPreset))) {
                Level& level = LevelManager::CurrentLevel();
                const int index = MapQueries::FindSectorContainingPoint(level.sectors, ScreenToWorld(MapMousePosition(), cameraPos));
                const std::string reference = AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::SectorPreset);
                if (index >= 0)
                    ApplySectorPreset(level, SectorPresetDropTargets(level.sectors[index].id), reference,
                                      SectorPresetDropFloor(reference, 0));
            }

            ImGui::EndDragDropTarget();
        }

        // Clipped to the canvas, like everything drawn on it.
        drawList->PushClipRect(min, ImVec2(min.x + size.x, min.y + size.y), true);
        DrawViewModeLegend(drawList);
        DrawCommentIcons(drawList);
        drawList->PopClipRect();

        ImGui::End();
    }

    // The UI panel, the first time ever as a tab behind Scene.
    void DrawDockedUIPanel(const ImGuiID dockSpaceID) {
        if (uiPanelVisible) {
            const ImGuiID windowID = ImHashStr(UI_PANEL_WINDOW_NAME);
            const bool neverShown = ImGui::FindWindowByID(windowID) == nullptr && ImGui::FindWindowSettingsByID(windowID) == nullptr;
            // Asked for with its key or button, it is the one to show.
            if (neverShown && keyboardPanel != EditorPanel::UI) keepSceneTabFrames = KEEP_SCENE_TAB_FRAMES;

            const ImGuiID sceneDock = DockIdOfWindow(ImHashStr(SCENE_PANEL_WINDOW_NAME));
            DrawUIPanel(sceneDock != 0 ? sceneDock : dockSpaceID);
        }

        // Closed with its tab's X or from the Window menu.
        if (!uiPanelVisible) {
            uiPanelMaximized = false;
            uiPanelShown = false;
            uiMouseFree = false;
        }

        if (keepSceneTabFrames > 0) {
            --keepSceneTabFrames;

            const ImGuiWindow* scene = ImGui::FindWindowByName(SCENE_PANEL_WINDOW_NAME);
            if (scene != nullptr && scene->DockNode != nullptr && scene->DockNode->TabBar != nullptr)
                scene->DockNode->TabBar->NextSelectedTabId = scene->TabId;
        }
    }

    // =========================================================================
    //  World Settings panel
    // =========================================================================

    // =========================================================================
    //  Event variables - World Settings (level) and Project Settings (global)
    // =========================================================================

    struct EventVariableRow {
        EventVariableID id;
        std::string name;
        float value;
    };

    // What a variable list does to its table. Rename/create return false on
    // an empty or taken name.
    struct EventVariableListActions {
        std::function<bool(EventVariableID, const std::string &)> rename;
        std::function<void(EventVariableID, float)> setValue;
        std::function<void()> valueCommitted; // after a value edit is finished
        std::function<void(EventVariableID)> remove;
        std::function<bool(const std::string &)> create;
    };

    // One row per variable (name, starting value, ID, Delete) plus an empty
    // row for adding one. `nameBuffers`/`newNameBuffer` belong to the caller so
    // the level and global lists keep their own in-progress edits.
    void DrawEventVariableList(const char *id, std::vector<EventVariableRow> rows,
                               std::unordered_map<EventVariableID, std::array<char, 128> > &nameBuffers,
                               std::array<char, 128> &newNameBuffer, const EventVariableListActions &actions) {
        std::ranges::sort(rows, {}, &EventVariableRow::id);

        const auto copyName = [](std::array<char, 128> &buffer, const std::string &name) {
            std::strncpy(buffer.data(), name.c_str(), buffer.size() - 1);
            buffer[buffer.size() - 1] = '\0';
        };

        // Seed buffers for new rows, never overwrite one being edited; drop
        // buffers of variables that are gone (deleted, or another level).
        for (const EventVariableRow &row: rows)
            if (!nameBuffers.contains(row.id)) copyName(nameBuffers[row.id], row.name);

        std::erase_if(nameBuffers, [&](const auto &entry) {
            return std::ranges::none_of(rows, [&](const EventVariableRow &row) { return row.id == entry.first; });
        });

        // Deferred so the rows aren't changed while they're drawn.
        std::optional<EventVariableID> pendingDeletion;

        ImGui::PushID(id);

        // Search box once the list is long; filters by the saved name.
        static std::unordered_map<std::string, std::string> searchTexts;
        const std::string needle = SearchCombo::ListSearchBox("##Search", searchTexts[id], rows.size());
        const std::size_t shownCount = static_cast<std::size_t>(std::ranges::count_if(
            rows, [&](const EventVariableRow &row) { return SearchCombo::ListMatches(row.name, needle); }));

        const float childHeight = std::min(
            static_cast<float>(std::max<std::size_t>(shownCount, 1)) * ImGui::GetFrameHeightWithSpacing() +
            ImGui::GetStyle().WindowPadding.y * 2.0f,
            180.0f
        );

        ImVec4 listBackground = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
        listBackground.w *= 0.45f;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, listBackground);
        ImGui::BeginChild("##VariableList", ImVec2(0.0f, std::max(childHeight, 32.0f)), /*border=*/true);

        if (rows.empty()) ImGui::TextDisabled("%s", Get("variables.none_found").c_str());
        else if (shownCount == 0) ImGui::TextDisabled("%s", Get("editor.combo_search.no_matches").c_str());

        for (const EventVariableRow &row: rows) {
            if (!SearchCombo::ListMatches(row.name, needle)) continue;
            ImGui::PushID(static_cast<int>(row.id));

            auto &buffer = nameBuffers[row.id];

            constexpr float valueWidth = 70.0f;
            constexpr float idWidth = 40.0f;
            constexpr float deleteWidth = 56.0f;
            const float available = ImGui::GetContentRegionAvail().x;

            ImGui::SetNextItemWidth(std::max(40.0f, available - valueWidth - idWidth - deleteWidth - 18.0f));
            ImGui::InputText("##Name", buffer.data(), buffer.size());
            HoverTooltip(Get("variables.tooltip.name").c_str());

            // Commits on Enter or losing focus, never per keystroke.
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                const std::string newName = buffer.data();

                if (newName.empty()) {
                    copyName(buffer, row.name);
                    ShowNotification(Get("variables.notification.empty_name").c_str(), /*isError=*/true);
                } else if (newName != row.name && !actions.rename(row.id, newName)) {
                    copyName(buffer, row.name);
                    ShowNotification(Get("variables.notification.duplicate_name").c_str(), /*isError=*/true);
                }
            }

            ImGui::SameLine();
            float value = row.value;
            ImGui::SetNextItemWidth(valueWidth);
            if (ImGui::DragFloat("##Value", &value, 0.01f, 0.0f, 0.0f, "%.2f")) actions.setValue(row.id, value);
            if (ImGui::IsItemDeactivatedAfterEdit() && actions.valueCommitted) actions.valueCommitted();
            HoverTooltip(Get("variables.tooltip.value").c_str());

            ImGui::SameLine();
            ImGui::TextDisabled("#%u", row.id & ~GLOBAL_EVENT_VARIABLE_BIT);

            ImGui::SameLine();
            PushDangerStyle();
            if (ImGui::SmallButton(Get("common.delete").c_str())) pendingDeletion = row.id;
            PopDangerStyle();
            HoverTooltip(Get("variables.tooltip.delete").c_str());

            ImGui::PopID();
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();

        // Always-available empty row for adding another variable.
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        ImGui::InputTextWithHint("##NewName", Get("variables.new_placeholder").c_str(),
                                 newNameBuffer.data(), newNameBuffer.size());

        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const std::string enteredName = newNameBuffer.data();

            if (!enteredName.empty()) {
                if (actions.create(enteredName)) newNameBuffer[0] = '\0';
                else ShowNotification(Get("variables.notification.duplicate_name").c_str(), /*isError=*/true);
            }
        }

        if (pendingDeletion) {
            actions.remove(*pendingDeletion);
            nameBuffers.erase(*pendingDeletion);
        }

        ImGui::PopID();
    }

    // The current level's own variables. Saved with the level.
    void DrawLevelEventVariables(Level &level) {
        static std::unordered_map<EventVariableID, std::array<char, 128> > nameBuffers;
        static std::array<char, 128> newNameBuffer{};

        std::vector<EventVariableRow> rows;
        for (const auto &[id, name]: level.worldSettings.eventVariableNames) {
            const auto value = level.worldSettings.eventVariables.find(id);
            rows.push_back({id, name, value != level.worldSettings.eventVariables.end() ? value->second : 0.0f});
        }

        DrawEventVariableList("LevelVariables", std::move(rows), nameBuffers, newNameBuffer, {
            .rename = [&](const EventVariableID id, const std::string &name) {
                if (!level.RenameEventVariable(id, name)) return false;
                hasUnsavedChanges = true;
                return true;
            },
            .setValue = [&](const EventVariableID id, const float value) {
                level.worldSettings.eventVariables[id] = value;
                hasUnsavedChanges = true;
            },
            .valueCommitted = {},
            .remove = [&](const EventVariableID id) {
                level.DeleteEventVariable(id);
                hasUnsavedChanges = true;
            },
            .create = [&](const std::string &name) {
                if (!level.CreateEventVariable(name)) return false;
                hasUnsavedChanges = true;
                return true;
            },
        });
    }

    // A global variable's name can't be one a loaded level already uses.
    bool IsNameUsedByLoadedLevel(const std::string &name) {
        return std::ranges::any_of(LevelManager::loadedLevels, [&](const Level &level) {
            return level.worldSettings.eventVariableIdsByName.contains(name);
        });
    }

    void SaveProjectSettingsOrNotify() {
        hasUnsavedChanges = true;
        if (!SaveProjectSettings())
            ShowNotification(Get("tags.notification.save_failed").c_str(), /*isError=*/true);
    }

    // The project's global variables. Saved to ProjectSettings.json.
    void DrawGlobalEventVariables() {
        static std::unordered_map<EventVariableID, std::array<char, 128> > nameBuffers;
        static std::array<char, 128> newNameBuffer{};

        std::vector<EventVariableRow> rows;
        for (const auto &[id, definition]: GlobalEventVariables::GetAll())
            rows.push_back({id, definition.name, definition.defaultValue});

        DrawEventVariableList("GlobalVariables", std::move(rows), nameBuffers, newNameBuffer, {
            .rename = [](const EventVariableID id, const std::string &name) {
                if (IsNameUsedByLoadedLevel(name) || !GlobalEventVariables::Rename(id, name)) return false;
                SaveProjectSettingsOrNotify();
                return true;
            },
            .setValue = [](const EventVariableID id, const float value) {
                GlobalEventVariables::SetDefaultValue(id, value);
            },
            .valueCommitted = [] { SaveProjectSettingsOrNotify(); },
            .remove = [](const EventVariableID id) {
                GlobalEventVariables::Delete(id);
                SaveProjectSettingsOrNotify();
            },
            .create = [](const std::string &name) {
                if (IsNameUsedByLoadedLevel(name) || !GlobalEventVariables::Create(name)) return false;
                SaveProjectSettingsOrNotify();
                return true;
            },
        });
    }

    // ── World Settings layout ───────────────────────────────────────────────
    // Each group is a collapsible header, and its fields sit in a two-column
    // table like the inspectors': labels on the left, fields filling the rest.

    bool SettingsSection(const char *titleKey, const char *id, const bool defaultOpen = true,
                         const char *tooltipKey = nullptr) {
        ImGui::Spacing();
        const std::string label = Get(titleKey) + "###" + id;
        const bool open = ImGui::CollapsingHeader(label.c_str(), defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
        if (tooltipKey != nullptr) HoverTooltip(Get(tooltipKey).c_str());
        if (open) ImGui::Spacing();
        return open;
    }

    // Call EndSettingsTable only when this returns true.
    bool BeginSettingsTable(const char *id) {
        if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings)) return false;

        const float labelWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.4f, 90.0f, 170.0f);
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, labelWidth);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    void EndSettingsTable() { ImGui::EndTable(); }

    // A new row: the label (`tooltip` on hover, or the full label if the
    // column clips it), then the value column with the next item filling it.
    // `nested` indents the label under the row above (a setting it enables).
    void SettingRow(const std::string &label, const char *tooltip = nullptr, const bool nested = false) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        if (nested) ImGui::Indent(12.0f);
        ImGui::TextUnformatted(label.c_str());
        if (nested) ImGui::Unindent(12.0f);

        if (tooltip != nullptr) HoverTooltip(tooltip);
        else if (ImGui::CalcTextSize(label.c_str()).x > ImGui::GetColumnWidth()) HoverTooltip(label.c_str());

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    // A small grey heading between two tables of one section.
    void SettingsSubheading(const char *text) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::SeparatorText(text);
        ImGui::PopStyleColor();
    }

    // Stored 0..255, edited as 0..1 like sector light.
    bool ColorField255(const char *id, Vector3 &color) {
        float normalized[3] = {color.x / 255.0f, color.y / 255.0f, color.z / 255.0f};

        if (!ImGui::ColorEdit3(id, normalized,
                               ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_DisplayRGB |
                               ImGuiColorEditFlags_PickerHueWheel))
            return false;

        color = {normalized[0] * 255.0f, normalized[1] * 255.0f, normalized[2] * 255.0f};
        return true;
    }

    // A combo over `keys` (localisation keys), `current` indexing them.
    template <size_t N>
    bool KeyCombo(const char *id, int &current, const char *const (&keys)[N]) {
        bool changed = false;
        if (SearchCombo::Begin(id, Get(keys[current]).c_str())) {
            for (int i = 0; i < static_cast<int>(N); ++i) {
                if (SearchCombo::Item(Get(keys[i]).c_str(), i == current)) {
                    current = i;
                    changed = true;
                }
            }
            SearchCombo::End();
        }
        return changed;
    }

    // ── Message Box ──

    // A message template's look: font, place, background, text effects, fades, stacking.
    void DrawMessageStyleSettings(MessageStyle &style) {
        const auto row = [](const char *labelKey, const char *tooltipKey = nullptr, const bool nested = false) {
            const std::string tooltip = tooltipKey != nullptr ? Get(tooltipKey) : std::string{};
            SettingRow(Get(labelKey), tooltipKey != nullptr ? tooltip.c_str() : nullptr, nested);
        };
        const auto tooltip = [](const char *key) { HoverTooltip(Get(key).c_str()); };

        // ---- Text ----
        if (BeginSettingsTable("##MessageText")) {
            row("settings.message.font", "settings.message.tooltip.font");
            ImGui::PushID("Font");
            DrawAssetField("", style.font, AssetKind::Font);
            ImGui::PopID();
            tooltip("settings.message.tooltip.font");

            row("settings.message.font_size", "settings.message.tooltip.font_size");
            if (ImGui::DragFloat("##FontSize", &style.fontSize, 1.0f, 0.0f, 0.0f, "%.0f"))
                style.fontSize = std::max(1.0f, style.fontSize);
            tooltip("settings.message.tooltip.font_size");

            static constexpr const char *alignKeys[] = {
                "settings.message.align.left", "settings.message.align.center", "settings.message.align.right"
            };
            row("settings.message.align", "settings.message.tooltip.align");
            int align = static_cast<int>(style.align);
            if (KeyCombo("##Align", align, alignKeys)) style.align = static_cast<MessageTextAlign>(align);
            tooltip("settings.message.tooltip.align");

            row("settings.message.wrap_width", "settings.message.tooltip.wrap_width");
            if (ImGui::DragFloat("##WrapWidth", &style.wrapWidth, 1.0f, 0.0f, 0.0f, "%.0f"))
                style.wrapWidth = std::max(0.0f, style.wrapWidth);
            tooltip("settings.message.tooltip.wrap_width");

            EndSettingsTable();
        }

        // ---- Position ----
        SettingsSubheading(Get("settings.message.group.position").c_str());
        if (BeginSettingsTable("##MessagePosition")) {
            static constexpr const char *anchorKeys[] = {
                "settings.message.anchor.top_left", "settings.message.anchor.top_center", "settings.message.anchor.top_right",
                "settings.message.anchor.middle_left", "settings.message.anchor.center", "settings.message.anchor.middle_right",
                "settings.message.anchor.bottom_left", "settings.message.anchor.bottom_center", "settings.message.anchor.bottom_right"
            };
            row("settings.message.anchor", "settings.message.tooltip.anchor");
            int anchor = static_cast<int>(style.anchor);
            if (KeyCombo("##Anchor", anchor, anchorKeys)) style.anchor = static_cast<MessageAnchor>(anchor);
            tooltip("settings.message.tooltip.anchor");

            row("settings.message.offset", "settings.message.tooltip.offset");
            ImGui::DragFloat2("##Offset", &style.offset.x, 1.0f, 0.0f, 0.0f, "%.0f");
            tooltip("settings.message.tooltip.offset");

            EndSettingsTable();
        }

        // ---- Background, shadow, outline ----
        SettingsSubheading(Get("settings.message.group.look").c_str());
        if (BeginSettingsTable("##MessageLook")) {
            row("settings.message.background", "settings.message.tooltip.background");
            ImGui::Checkbox("##Background", &style.background);
            tooltip("settings.message.tooltip.background");

            ImGui::BeginDisabled(!style.background);
            row("settings.message.color", "settings.message.tooltip.background_color", true);
            ImGui::ColorEdit4("##BackgroundColor", &style.backgroundColor.x);
            tooltip("settings.message.tooltip.background_color");

            row("settings.message.background_texture", "settings.message.tooltip.background_texture", true);
            ImGui::PushID("BackgroundTexture");
            DrawAssetField("", style.backgroundTexture, AssetKind::Texture, 32.0f);
            ImGui::PopID();
            tooltip("settings.message.tooltip.background_texture");

            row("settings.message.padding", "settings.message.tooltip.padding", true);
            ImGui::DragFloat2("##Padding", &style.padding.x, 0.5f, 0.0f, 1000.0f, "%.0f");
            tooltip("settings.message.tooltip.padding");
            ImGui::EndDisabled();

            row("settings.message.shadow", "settings.message.tooltip.shadow");
            ImGui::Checkbox("##Shadow", &style.shadow);
            tooltip("settings.message.tooltip.shadow");

            ImGui::BeginDisabled(!style.shadow);
            row("settings.message.color", nullptr, true);
            ImGui::ColorEdit4("##ShadowColor", &style.shadowColor.x);

            row("settings.message.offset", "settings.message.tooltip.shadow_offset", true);
            ImGui::DragFloat2("##ShadowOffset", &style.shadowOffset.x, 0.25f, 0.0f, 0.0f, "%.1f");
            tooltip("settings.message.tooltip.shadow_offset");
            ImGui::EndDisabled();

            row("settings.message.outline", "settings.message.tooltip.outline");
            ImGui::Checkbox("##Outline", &style.outline);
            tooltip("settings.message.tooltip.outline");

            ImGui::BeginDisabled(!style.outline);
            row("settings.message.color", nullptr, true);
            ImGui::ColorEdit4("##OutlineColor", &style.outlineColor.x);

            row("settings.message.outline_thickness", nullptr, true);
            if (ImGui::DragFloat("##OutlineThickness", &style.outlineThickness, 0.1f, 0.0f, 0.0f, "%.1f"))
                style.outlineThickness = std::max(0.0f, style.outlineThickness);
            ImGui::EndDisabled();

            EndSettingsTable();
        }

        // ---- Fades ----
        SettingsSubheading(Get("settings.message.group.timing").c_str());
        if (BeginSettingsTable("##MessageTiming")) {
            row("settings.message.fade_in", "settings.message.tooltip.fade");
            if (ImGui::DragFloat("##FadeIn", &style.fadeIn, 0.05f, 0.0f, 0.0f, "%.2f s"))
                style.fadeIn = std::max(0.0f, style.fadeIn);
            tooltip("settings.message.tooltip.fade");

            row("settings.message.fade_out", "settings.message.tooltip.fade");
            if (ImGui::DragFloat("##FadeOut", &style.fadeOut, 0.05f, 0.0f, 0.0f, "%.2f s"))
                style.fadeOut = std::max(0.0f, style.fadeOut);
            tooltip("settings.message.tooltip.fade");

            EndSettingsTable();
        }

        // ---- Typewriter effect ----
        SettingsSubheading(Get("settings.message.group.typewriter").c_str());
        if (BeginSettingsTable("##MessageTypewriter")) {
            row("settings.message.typewriter", "settings.message.tooltip.typewriter");
            ImGui::Checkbox("##Typewriter", &style.typewriter);
            tooltip("settings.message.tooltip.typewriter");

            ImGui::BeginDisabled(!style.typewriter);
            const auto seconds = [&](const char *labelKey, const char *tooltipKey, const char *id, float &value) {
                row(labelKey, tooltipKey, true);
                if (ImGui::DragFloat(id, &value, 0.005f, 0.0f, 0.0f, "%.3f s")) value = std::max(0.0f, value);
                tooltip(tooltipKey);
            };
            seconds("settings.message.letter_delay", "settings.message.tooltip.letter_delay", "##LetterDelay", style.letterDelay);
            seconds("settings.message.space_delay", "settings.message.tooltip.space_delay", "##SpaceDelay", style.spaceDelay);
            seconds("settings.message.sentence_pause", "settings.message.tooltip.sentence_pause", "##SentencePause", style.sentencePause);
            seconds("settings.message.comma_pause", "settings.message.tooltip.comma_pause", "##CommaPause", style.commaPause);

            row("settings.message.typing_sound", "settings.message.tooltip.typing_sound", true);
            ImGui::PushID("TypingSound");
            DrawAssetField("", style.typingSound, AssetKind::Sound);
            ImGui::PopID();
            tooltip("settings.message.tooltip.typing_sound");

            ImGui::BeginDisabled(style.typingSound.empty());
            row("settings.message.typing_sound_volume", "settings.message.tooltip.typing_sound_volume", true);
            if (ImGui::DragFloat("##TypingSoundVolume", &style.typingSoundVolume, 0.01f, 0.0f, 0.0f, "%.2f"))
                style.typingSoundVolume = std::max(0.0f, style.typingSoundVolume);
            tooltip("settings.message.tooltip.typing_sound_volume");

            row("settings.message.typing_sound_interval", "settings.message.tooltip.typing_sound_interval", true);
            if (ImGui::DragInt("##TypingSoundInterval", &style.typingSoundInterval, 0.1f))
                style.typingSoundInterval = std::max(1, style.typingSoundInterval);
            tooltip("settings.message.tooltip.typing_sound_interval");

            row("settings.message.typing_sound_pitch", "settings.message.tooltip.typing_sound_pitch", true);
            if (ImGui::DragFloat("##TypingSoundPitch", &style.typingSoundPitchVariation, 0.005f, 0.0f, 0.9f, "%.2f"))
                style.typingSoundPitchVariation = std::clamp(style.typingSoundPitchVariation, 0.0f, 0.9f);
            tooltip("settings.message.tooltip.typing_sound_pitch");
            ImGui::EndDisabled();
            ImGui::EndDisabled();

            EndSettingsTable();
        }

        // ---- Stacking ----
        SettingsSubheading(Get("settings.message.group.stacking").c_str());
        if (BeginSettingsTable("##MessageStacking")) {
            row("settings.message.stack", "settings.message.tooltip.stack");
            ImGui::Checkbox("##Stack", &style.stack);
            tooltip("settings.message.tooltip.stack");

            ImGui::BeginDisabled(!style.stack);
            row("settings.message.max_messages", "settings.message.tooltip.max_messages", true);
            if (ImGui::DragInt("##MaxMessages", &style.maxMessages))
                style.maxMessages = std::max(1, style.maxMessages);
            tooltip("settings.message.tooltip.max_messages");

            row("settings.message.spacing", "settings.message.tooltip.spacing", true);
            ImGui::DragFloat("##Spacing", &style.spacing, 1.0f, 0.0f, 0.0f, "%.0f");
            tooltip("settings.message.tooltip.spacing");
            ImGui::EndDisabled();

            EndSettingsTable();
        }
    }

    // ── Sections ──

    // The template this level's messages use when they don't pick one.
    void DrawLevelMessageSettings(Level &level) {
        if (!BeginSettingsTable("##Messages")) return;
        const std::string tooltip = Get("settings.message.tooltip.level_template");
        SettingRow(Get("settings.message.level_template"), tooltip.c_str());
        if (ImGuiDrawFunctions::DrawMessageTemplateCombo("##LevelMessageTemplate", level.worldSettings.messageTemplate, false))
            hasUnsavedChanges = true;
        HoverTooltip(tooltip.c_str());
        EndSettingsTable();
    }

    void DrawPhysicsSettings(Level &level) {
        if (!BeginSettingsTable("##Physics")) return;

        const std::string tooltip = Get("settings.physics.tooltip.gravity");
        SettingRow(Get("settings.physics.gravity"), tooltip.c_str());
        ImGui::DragFloat("##Gravity", &level.worldSettings.gravity, 0.01f, 0.0f, 0.0f, "%.2f");
        HoverTooltip(tooltip.c_str());

        const std::string substepsTooltip = Get("settings.physics.tooltip.max_substeps");
        SettingRow(Get("settings.physics.max_substeps"), substepsTooltip.c_str());
        if (ImGui::DragInt("##MaxPhysicsSubsteps", &level.worldSettings.maxPhysicsSubsteps))
            level.worldSettings.maxPhysicsSubsteps = std::clamp(level.worldSettings.maxPhysicsSubsteps, 1, 64);
        HoverTooltip(substepsTooltip.c_str());

        EndSettingsTable();
    }

    void DrawCursorSettings(Level &level) {
        if (!BeginSettingsTable("##Cursor")) return;

        const std::string lockTooltip = Get("settings.cursor.tooltip.lock_on_start");
        SettingRow(Get("settings.cursor.lock_on_start"), lockTooltip.c_str());
        ImGui::Checkbox("##LockCursorOnStart", &level.worldSettings.lockCursorOnStart);
        HoverTooltip(lockTooltip.c_str());

        const std::string hideTooltip = Get("settings.cursor.tooltip.hide_on_start");
        SettingRow(Get("settings.cursor.hide_on_start"), hideTooltip.c_str());
        ImGui::Checkbox("##HideCursorOnStart", &level.worldSettings.hideCursorOnStart);
        HoverTooltip(hideTooltip.c_str());

        EndSettingsTable();
    }

    // The level's music list: each track a sound field with move up / down /
    // remove buttons, then how the list plays.
    void DrawMusicSettings(Level &level) {
        MusicSettings &music = level.worldSettings.music;

        if (BeginSettingsTable("##Music")) {
            int moveUp = -1, moveDown = -1, remove = -1;

            for (int i = 0; i < static_cast<int>(music.tracks.size()); ++i) {
                ImGui::PushID(i);

                // Label column: the number and the list buttons; value column: the sound.
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::Text("%d", i + 1);

                ImGui::SameLine();
                ImGui::BeginDisabled(i == 0);
                if (ImGui::ArrowButton("##Up", ImGuiDir_Up)) moveUp = i;
                ImGui::EndDisabled();
                HoverTooltip(Get("settings.music.tooltip.move_up").c_str());

                ImGui::SameLine();
                ImGui::BeginDisabled(i + 1 == static_cast<int>(music.tracks.size()));
                if (ImGui::ArrowButton("##Down", ImGuiDir_Down)) moveDown = i;
                ImGui::EndDisabled();
                HoverTooltip(Get("settings.music.tooltip.move_down").c_str());

                ImGui::SameLine();
                PushDangerStyle();
                if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.0f))) remove = i;
                PopDangerStyle();
                HoverTooltip(Get("settings.music.tooltip.remove").c_str());

                ImGui::TableNextColumn();
                DrawAssetField("", music.tracks[i], AssetKind::Sound);

                ImGui::PopID();
            }

            if (moveUp > 0) std::swap(music.tracks[moveUp], music.tracks[moveUp - 1]);
            if (moveDown >= 0) std::swap(music.tracks[moveDown], music.tracks[moveDown + 1]);
            if (remove >= 0) music.tracks.erase(music.tracks.begin() + remove);

            SettingRow("");
            if (ImGui::Button(Get("settings.music.add_track").c_str(), ImVec2(-FLT_MIN, 0.0f))) music.tracks.emplace_back();
            HoverTooltip(Get("settings.music.tooltip.add_track").c_str());

            {
                const std::string tooltip = Get("settings.music.tooltip.play_on_start");
                SettingRow(Get("settings.music.play_on_start"), tooltip.c_str());
                ImGui::Checkbox("##PlayOnStart", &music.playOnStart);
                HoverTooltip(tooltip.c_str());
            }

            {
                static constexpr std::pair<MusicSettings::Mode, const char *> modes[] = {
                    {MusicSettings::LOOP, "settings.music.mode.loop"},
                    {MusicSettings::PING_PONG, "settings.music.mode.ping_pong"},
                    {MusicSettings::SHUFFLE, "settings.music.mode.shuffle"},
                    {MusicSettings::ONCE, "settings.music.mode.once"}
                };

                const std::string tooltip = Get("settings.music.tooltip.mode");
                SettingRow(Get("settings.music.mode"), tooltip.c_str());

                const char *preview = modes[0].second;
                for (const auto &[mode, key]: modes) if (mode == music.mode) preview = key;

                if (SearchCombo::Begin("##MusicMode", Get(preview).c_str())) {
                    for (const auto &[mode, key]: modes)
                        if (SearchCombo::Item(Get(key).c_str(), mode == music.mode)) music.mode = mode;
                    SearchCombo::End();
                }
                HoverTooltip(tooltip.c_str());
            }

            {
                const std::string tooltip = Get("settings.music.tooltip.volume");
                SettingRow(Get("settings.music.volume"), tooltip.c_str());
                ImGui::SliderFloat("##MusicVolume", &music.volume, 0.0f, 2.0f, "%.2f");
                HoverTooltip(tooltip.c_str());
            }

            {
                const std::string tooltip = Get("settings.music.tooltip.fade");
                SettingRow(Get("settings.music.fade"), tooltip.c_str());
                if (ImGui::DragFloat("##MusicFade", &music.fade, 0.05f, 0.0f, 30.0f, "%.2f s"))
                    music.fade = std::max(0.0f, music.fade);
                HoverTooltip(tooltip.c_str());
            }

            {
                const std::string tooltip = Get("settings.music.tooltip.gap");
                SettingRow(Get("settings.music.gap"), tooltip.c_str());
                if (ImGui::DragFloat("##MusicGap", &music.gap, 0.05f, 0.0f, 60.0f, "%.2f s"))
                    music.gap = std::max(0.0f, music.gap);
                HoverTooltip(tooltip.c_str());
            }

            EndSettingsTable();
        }
    }

    // The UI layouts the level shows, bottom first (the level's own UI is
    // drawn on top of them all).
    void DrawUILayoutSettings(Level &level) {
        std::vector<std::uint64_t> &layouts = level.worldSettings.uiLayouts;

        if (!BeginSettingsTable("##UILayouts")) return;

        int moveUp = -1, moveDown = -1, remove = -1, edit = -1;

        for (int i = 0; i < static_cast<int>(layouts.size()); ++i) {
            ImGui::PushID(i);

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%d", i + 1);

            ImGui::SameLine();
            ImGui::BeginDisabled(i == 0);
            if (ImGui::ArrowButton("##Up", ImGuiDir_Up)) moveUp = i;
            ImGui::EndDisabled();
            HoverTooltip(Get("settings.ui_layouts.tooltip.move_up").c_str());

            ImGui::SameLine();
            ImGui::BeginDisabled(i + 1 == static_cast<int>(layouts.size()));
            if (ImGui::ArrowButton("##Down", ImGuiDir_Down)) moveDown = i;
            ImGui::EndDisabled();
            HoverTooltip(Get("settings.ui_layouts.tooltip.move_down").c_str());

            ImGui::SameLine();
            PushDangerStyle();
            if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.0f))) remove = i;
            PopDangerStyle();
            HoverTooltip(Get("settings.ui_layouts.tooltip.remove").c_str());

            ImGui::TableNextColumn();

            const UILayouts::Info *info = UILayouts::Find(layouts[i]);
            const std::string editLabel = Get("settings.ui_layouts.edit");
            const float editWidth = ImGui::CalcTextSize(editLabel.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;

            if (info == nullptr) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.65f, 0.30f, 1.00f));
            ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - editWidth - ImGui::GetStyle().ItemSpacing.x));
            const bool comboOpen = SearchCombo::Begin("##Layout", info != nullptr ? info->name.c_str() : Get("settings.ui_layouts.missing").c_str());
            if (info == nullptr) ImGui::PopStyleColor();

            if (comboOpen) {
                for (const UILayouts::Info &candidate : UILayouts::List()) {
                    const bool listed = std::ranges::find(layouts, candidate.id) != layouts.end();
                    if (listed && candidate.id != layouts[i]) continue;

                    ImGui::PushID(static_cast<int>(candidate.id & 0x7FFFFFFF));
                    if (SearchCombo::Item(candidate.name.c_str(), candidate.id == layouts[i]) && candidate.id != layouts[i]) {
                        layouts[i] = candidate.id;
                        MarkUnsavedChanges();
                    }
                    ImGui::PopID();
                }
                SearchCombo::End();
            }
            HoverTooltip(Get("settings.ui_layouts.tooltip.layout").c_str());

            ImGui::SameLine();
            ImGui::BeginDisabled(info == nullptr);
            if (ImGui::Button(editLabel.c_str())) edit = i;
            ImGui::EndDisabled();
            HoverTooltip(Get("settings.ui_layouts.tooltip.edit").c_str());

            ImGui::PopID();
        }

        if (moveUp > 0) std::swap(layouts[moveUp], layouts[moveUp - 1]);
        if (moveDown >= 0) std::swap(layouts[moveDown], layouts[moveDown + 1]);
        if (remove >= 0) layouts.erase(layouts.begin() + remove);
        if (moveUp > 0 || moveDown >= 0 || remove >= 0) MarkUnsavedChanges();
        if (edit >= 0) OpenUILayoutInEditor(layouts[edit]);

        SettingRow("");
        if (ImGui::Button(Get("settings.ui_layouts.add").c_str(), ImVec2(-FLT_MIN, 0.0f))) ImGui::OpenPopup("##AddUILayout");
        HoverTooltip(Get("settings.ui_layouts.tooltip.add").c_str());

        if (ImGui::BeginPopup("##AddUILayout")) {
            bool any = false;

            for (const UILayouts::Info &candidate : UILayouts::List()) {
                if (std::ranges::find(layouts, candidate.id) != layouts.end()) continue;
                any = true;

                ImGui::PushID(static_cast<int>(candidate.id & 0x7FFFFFFF));
                if (ImGui::Selectable(candidate.name.c_str())) {
                    layouts.push_back(candidate.id);
                    MarkUnsavedChanges();
                }
                ImGui::PopID();
            }

            if (!any) ImGui::TextDisabled("%s", Get("settings.ui_layouts.none_left").c_str());
            ImGui::EndPopup();
        }

        EndSettingsTable();
    }

    void DrawAudioSettings(Level &level) {
        ListenerSettings &settings = level.listenerSettings;

        if (BeginSettingsTable("##Audio")) {
            const std::string tooltip = Get("settings.audio.tooltip.master_gain");
            SettingRow(Get("settings.audio.master_gain"), tooltip.c_str());
            ImGui::SliderFloat("##MasterGain", &settings.masterGain, 0.0f, 2.0f, "%.2f");
            HoverTooltip(tooltip.c_str());

            EndSettingsTable();
        }

        SettingsSubheading(Get("settings.audio.global_physics_header").c_str());
        if (!BeginSettingsTable("##AudioPhysics")) return;

        {
            const std::string tooltip = Get("settings.audio.tooltip.doppler_factor");
            SettingRow(Get("settings.audio.doppler_factor"), tooltip.c_str());
            ImGui::DragFloat("##DopplerFactor", &settings.dopplerFactor, 0.01f, 0.0f, 10.0f, "%.2f");
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.audio.tooltip.speed_of_sound");
            SettingRow(Get("settings.audio.speed_of_sound"), tooltip.c_str());
            if (ImGui::DragFloat("##SpeedOfSound", &settings.speedOfSound, 1.0f, 0.0f, 0.0f, "%.1f") &&
                settings.speedOfSound < 1.0f) {
                settings.speedOfSound = 1.0f;
                ShowNotification(Get("settings.audio.notification.speed_of_sound_clamped").c_str(), /*isError=*/true);
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            static constexpr const char *modelKeys[] = {
                "settings.audio.distance_model.inverse",
                "settings.audio.distance_model.inverse_clamped",
                "settings.audio.distance_model.linear",
                "settings.audio.distance_model.linear_clamped",
                "settings.audio.distance_model.none"
            };
            static constexpr ALenum alModels[] = {
                AL_INVERSE_DISTANCE,
                AL_INVERSE_DISTANCE_CLAMPED,
                AL_LINEAR_DISTANCE,
                AL_LINEAR_DISTANCE_CLAMPED,
                AL_NONE
            };

            // An unknown model shows as Inverse Clamped, the default.
            int current = 1;
            for (int i = 0; i < static_cast<int>(std::size(alModels)); ++i)
                if (alModels[i] == settings.distanceModel) current = i;

            const std::string tooltip = Get("settings.audio.tooltip.distance_model");
            SettingRow(Get("settings.audio.distance_model"), tooltip.c_str());
            if (KeyCombo("##DistanceModel", current, modelKeys)) settings.distanceModel = alModels[current];
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.audio.tooltip.one_shot_reference_distance");
            SettingRow(Get("settings.audio.one_shot_reference_distance"), tooltip.c_str());
            if (ImGui::DragFloat("##OneShotReferenceDistance", &settings.oneShotReferenceDistance, 1.0f, 0.0f, 100000.0f, "%.0f"))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.audio.tooltip.one_shot_max_distance");
            SettingRow(Get("settings.audio.one_shot_max_distance"), tooltip.c_str());
            if (ImGui::DragFloat("##OneShotMaxDistance", &settings.oneShotMaxDistance, 1.0f, 0.0f, 100000.0f, "%.0f"))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        EndSettingsTable();
    }

    // One labelled combo row for an enum field: options are value + en.json label key.
    template<typename T>
    bool EnumSettingRow(const char *id, const char *labelKey, const char *tooltipKey, T &value,
                        const std::initializer_list<std::pair<T, const char *>> options) {
        const std::string tooltip = Get(tooltipKey);
        SettingRow(Get(labelKey), tooltip.c_str(), true);

        const char *currentKey = options.begin()->second;
        for (const auto &[optionValue, optionKey]: options)
            if (optionValue == value) currentKey = optionKey;

        bool changed = false;
        if (SearchCombo::Begin(id, Get(currentKey).c_str())) {
            for (const auto &[optionValue, optionKey]: options) {
                const bool selected = optionValue == value;
                if (SearchCombo::Item(Get(optionKey).c_str(), selected) && !selected) {
                    value = optionValue;
                    changed = true;
                }
            }
            SearchCombo::End();
        }
        HoverTooltip(tooltip.c_str());
        if (changed) hasUnsavedChanges = true;
        return changed;
    }

    // The settings only a model's texture uses, for DrawCustomTextureSettings.
    void DrawModelTextureSettings(CustomRendererSettings &custom) {
        using Custom = CustomRendererSettings;

        const struct {
            const char *id;
            const char *labelKey;
            Custom::WrapMode &value;
        } addresses[] = {
            {"##CustomAddressU", "settings.rendering.custom.address_u", custom.addressU},
            {"##CustomAddressV", "settings.rendering.custom.address_v", custom.addressV},
        };
        for (const auto &address: addresses)
            EnumSettingRow(address.id, address.labelKey, "settings.rendering.custom.tooltip.address", address.value, {
                               {Custom::WrapMode::REPEAT, "settings.rendering.custom.wrap.repeat"},
                               {Custom::WrapMode::MIRROR_REPEAT, "settings.rendering.custom.wrap.mirror_repeat"},
                               {Custom::WrapMode::CLAMP_TO_EDGE, "settings.rendering.custom.wrap.clamp_to_edge"},
                               {Custom::WrapMode::CLAMP_TO_BORDER, "settings.rendering.custom.wrap.clamp_to_border"},
                               {Custom::WrapMode::MIRROR_CLAMP_TO_EDGE, "settings.rendering.custom.wrap.mirror_clamp_to_edge"},
                           });

        {
            // GPU limits, when something has filled them in; otherwise common caps.
            const float maxAnisotropy = custom.supportAniostropy && custom.maxAniostropy > 1.0f ? custom.maxAniostropy : 16.0f;
            const std::string tooltip = Get("settings.rendering.custom.tooltip.anisotropy");
            SettingRow(Get("settings.rendering.custom.anisotropy"), tooltip.c_str(), true);
            if (ImGui::SliderFloat("##CustomAnisotropy", &custom.aniostropy, 1.0f, maxAnisotropy, "%.0fx")) {
                custom.aniostropy = std::clamp(custom.aniostropy, 1.0f, maxAnisotropy);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        if (custom.backendType == RendererBackend::VULKAN) {
            Custom::Vulkan &vk = custom.backend.vk;
            EnumSettingRow("##CustomVkBorderColor", "settings.rendering.custom.border_color", "settings.rendering.custom.tooltip.border_color",
                           vk.borderColor, {
                               {VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, "settings.rendering.custom.border.float_transparent_black"},
                               {VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK, "settings.rendering.custom.border.float_opaque_black"},
                               {VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE, "settings.rendering.custom.border.float_opaque_white"},
                           });
        } else {
            Custom::OpenGL &gl = custom.backend.gl;
            const std::string tooltip = Get("settings.rendering.custom.tooltip.border_color");
            SettingRow(Get("settings.rendering.custom.border_color"), tooltip.c_str(), true);
            if (ImGui::ColorEdit4("##CustomGlBorderColor", gl.borderColor)) hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }
    }

    // Rows for a Custom texture filtering preset, under its combo. The
    // backend part shows the project renderer's member of the union.
    void DrawCustomTextureSettings(CustomRendererSettings &custom, const bool models) {
        using Custom = CustomRendererSettings;

        {
            const std::string tooltip = Get("settings.rendering.custom.tooltip.generate_mipmaps");
            SettingRow(Get("settings.rendering.custom.generate_mipmaps"), tooltip.c_str(), true);
            if (ImGui::Checkbox("##CustomGenerateMipmaps", &custom.generateMipmaps)) hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        EnumSettingRow("##CustomMagFilter", "settings.rendering.custom.mag_filter", "settings.rendering.custom.tooltip.mag_filter",
                       custom.magFilter, {
                           {Custom::FilterMode::NEAREST, "settings.rendering.custom.filter.nearest"},
                           {Custom::FilterMode::LINEAR, "settings.rendering.custom.filter.linear"},
                       });
        EnumSettingRow("##CustomMinFilter", "settings.rendering.custom.min_filter", "settings.rendering.custom.tooltip.min_filter",
                       custom.minFilter, {
                           {Custom::FilterMode::NEAREST, "settings.rendering.custom.filter.nearest"},
                           {Custom::FilterMode::LINEAR, "settings.rendering.custom.filter.linear"},
                       });
        EnumSettingRow("##CustomMipmapMode", "settings.rendering.custom.mipmap_mode", "settings.rendering.custom.tooltip.mipmap_mode",
                       custom.mipmapMode, {
                           {Custom::MipmapMode::NONE, "settings.rendering.custom.mipmap.none"},
                           {Custom::MipmapMode::NEAREST, "settings.rendering.custom.filter.nearest"},
                           {Custom::MipmapMode::LINEAR, "settings.rendering.custom.filter.linear"},
                       });

        {
            const float maxLodBias = custom.maxLodBias > 0.0f ? custom.maxLodBias : 16.0f;
            const std::string tooltip = Get("settings.rendering.custom.tooltip.lod_bias");
            SettingRow(Get("settings.rendering.custom.lod_bias"), tooltip.c_str(), true);
            if (ImGui::DragFloat("##CustomLodBias", &custom.lodBias, 0.05f, -maxLodBias, maxLodBias, "%.2f")) {
                custom.lodBias = std::clamp(custom.lodBias, -maxLodBias, maxLodBias);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.custom.tooltip.min_lod");
            SettingRow(Get("settings.rendering.custom.min_lod"), tooltip.c_str(), true);
            if (ImGui::DragFloat("##CustomMinLod", &custom.minLoad, 0.05f, 0.0f, 1000.0f, "%.2f")) {
                custom.minLoad = std::clamp(custom.minLoad, 0.0f, 1000.0f);
                custom.maxLoad = std::max(custom.maxLoad, custom.minLoad);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.custom.tooltip.max_lod");
            SettingRow(Get("settings.rendering.custom.max_lod"), tooltip.c_str(), true);
            if (ImGui::DragFloat("##CustomMaxLod", &custom.maxLoad, 0.05f, 0.0f, 1000.0f, "%.2f")) {
                custom.maxLoad = std::clamp(custom.maxLoad, custom.minLoad, 1000.0f);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        if (models) DrawModelTextureSettings(custom);

        if (custom.backendType == RendererBackend::OPENGL) {
            Custom::OpenGL &gl = custom.backend.gl;
            SettingRow(Get("settings.rendering.custom.opengl"), Get("settings.rendering.custom.tooltip.opengl").c_str(), true);
            ImGui::Separator();

            {
                const std::string tooltip = Get("settings.rendering.custom.tooltip.base_level");
                SettingRow(Get("settings.rendering.custom.base_level"), tooltip.c_str(), true);
                if (ImGui::DragInt("##CustomGlBaseLevel", &gl.baseLevel, 0.1f, 0, 1000)) {
                    gl.baseLevel = std::clamp(gl.baseLevel, 0, 1000);
                    gl.maxLevel = std::max(gl.maxLevel, gl.baseLevel);
                    hasUnsavedChanges = true;
                }
                HoverTooltip(tooltip.c_str());
            }

            {
                const std::string tooltip = Get("settings.rendering.custom.tooltip.max_level");
                SettingRow(Get("settings.rendering.custom.max_level"), tooltip.c_str(), true);
                if (ImGui::DragInt("##CustomGlMaxLevel", &gl.maxLevel, 0.1f, 0, 1000)) {
                    gl.maxLevel = std::clamp(gl.maxLevel, gl.baseLevel, 1000);
                    hasUnsavedChanges = true;
                }
                HoverTooltip(tooltip.c_str());
            }
        }
    }

    // A small header with only a triangle, for a part of a settings section.
    bool SettingsMiniHeader(const char *id, const char *titleKey) {
        constexpr ImVec4 none{0.0f, 0.0f, 0.0f, 0.0f};
        ImGui::PushStyleColor(ImGuiCol_Header, none);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, none);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, none);
        const bool open = ImGui::TreeNodeEx((Get(titleKey) + "###" + id).c_str(),
                                            ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth |
                                                ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen);
        ImGui::PopStyleColor(3);
        return open;
    }

    // The texture filtering of one use: the same fields for all, and in Custom
    // a few more for models.
    void DrawTextureFiltering(const char *id, const char *titleKey, const char *hintKey, RendererSettings &renderer,
                              const TextureUse use) {
        auto &[preset, custom] = renderer.Filter(use);
        if (!SettingsMiniHeader(id, titleKey)) return;

        ImGui::PushID(id);
        HintText(Get(hintKey).c_str());

        if (BeginSettingsTable("##TextureFiltering")) {
            struct TexturePresetOption {
                RendererTextureSettings value;
                const char *labelKey;
                const char *tooltipKey;
            };

            static constexpr TexturePresetOption presets[] = {
                {PIXEL_ART_SHIMMERY, "settings.rendering.texture_preset.pixel_art_shimmery",
                 "settings.rendering.tooltip.texture_preset.pixel_art_shimmery"},
                {PIXEL_ART_LESS_MOIRE, "settings.rendering.texture_preset.pixel_art_less_moire",
                 "settings.rendering.tooltip.texture_preset.pixel_art_less_moire"},
                {PIXEL_ART_SMOOTH_DISTANCE, "settings.rendering.texture_preset.pixel_art_smooth_distance",
                 "settings.rendering.tooltip.texture_preset.pixel_art_smooth_distance"},
                {REALISTIC_NORMAL, "settings.rendering.texture_preset.realistic_normal",
                 "settings.rendering.tooltip.texture_preset.realistic_normal"},
                {CUSTOM, "settings.rendering.texture_preset.custom", "settings.rendering.tooltip.texture_preset.custom"}
            };

            const TexturePresetOption *selectedPreset = &presets[0];
            for (const TexturePresetOption &option: presets)
                if (option.value == preset) selectedPreset = &option;

            const std::string tooltip = Get("settings.rendering.tooltip.texture_preset");
            SettingRow(Get("settings.rendering.texture_preset"), tooltip.c_str());

            if (SearchCombo::Begin("##TexturePreset", Get(selectedPreset->labelKey).c_str())) {
                for (const TexturePresetOption &option: presets) {
                    const bool selected = option.value == preset;

                    if (SearchCombo::Item(Get(option.labelKey).c_str(), selected)) {
                        preset = option.value;
                        selectedPreset = &option;
                        hasUnsavedChanges = true;
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Get(option.tooltipKey).c_str());
                }

                SearchCombo::End();
            }
            HoverTooltip(tooltip.c_str());

            // What the picked preset does, under its combo.
            if (selectedPreset->value != CUSTOM) HintText(Get(selectedPreset->tooltipKey).c_str());
            else {
                if (!custom) {
                    custom.emplace();
                    hasUnsavedChanges = true;
                }
                custom->UseBackend(RendererBackendFromName(ProjectManager::GetRenderer()));
                DrawCustomTextureSettings(*custom, use == TextureUse::Models);
            }
            EndSettingsTable();
        }

        ImGui::PopID();
        ImGui::Spacing();
    }

    void DrawRenderingSettings(Level &level) {
        RendererSettings &renderer = level.rendererSettings;

        DrawTextureFiltering("WallFiltering", "settings.rendering.filtering.walls", "settings.rendering.filtering.walls.hint", renderer,
                             TextureUse::Walls);
        DrawTextureFiltering("FlatFiltering", "settings.rendering.filtering.flats", "settings.rendering.filtering.flats.hint", renderer,
                             TextureUse::Flats);
        DrawTextureFiltering("SpriteFiltering", "settings.rendering.filtering.sprites", "settings.rendering.filtering.sprites.hint", renderer,
                             TextureUse::Sprites);
        DrawTextureFiltering("ModelFiltering", "settings.rendering.filtering.models", "settings.rendering.filtering.models.hint", renderer,
                             TextureUse::Models);

        ImGui::Separator();
        if (!BeginSettingsTable("##Rendering")) return;

        {
            const std::string tooltip = Get("settings.rendering.tooltip.wall_contrast");
            SettingRow(Get("settings.rendering.wall_contrast"), tooltip.c_str());
            if (ImGui::SliderFloat("##WallContrast", &level.rendererSettings.wallContrast, 0.0f, MAX_WALL_CONTRAST, "%.0f"))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.distance_light_start");
            SettingRow(Get("settings.rendering.distance_light_start"), tooltip.c_str());
            if (ImGui::DragFloat("##DistanceLightStart", &level.rendererSettings.distanceLightStart, 1.0f, 0.0f, 100000.0f, "%.0f"))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.distance_light_end");
            SettingRow(Get("settings.rendering.distance_light_end"), tooltip.c_str());
            if (ImGui::DragFloat("##DistanceLightEnd", &level.rendererSettings.distanceLightEnd, 1.0f, 0.0f, 100000.0f, "%.0f"))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.distance_light_darkest");
            SettingRow(Get("settings.rendering.distance_light_darkest"), tooltip.c_str());
            if (ImGui::SliderFloat("##DistanceLightDarkest", &level.rendererSettings.distanceLightDarkest, 0.0f, 1.0f, "%.2f"))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.wall_edge_shading");
            SettingRow(Get("settings.rendering.wall_edge_shading"), tooltip.c_str());
            if (ImGui::SliderFloat("##WallEdgeShading", &level.rendererSettings.wallEdgeShading, 0.0f, 1.0f, "%.2f"))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.light_steps");
            SettingRow(Get("settings.rendering.light_steps"), tooltip.c_str());
            if (ImGui::SliderInt("##LightSteps", &level.rendererSettings.lightSteps, 0, MAX_LIGHT_STEPS)) {
                level.rendererSettings.lightSteps = std::clamp(level.rendererSettings.lightSteps, 0, MAX_LIGHT_STEPS);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.shadow_edges");
            SettingRow(Get("settings.rendering.shadow_edges"), tooltip.c_str());
            const std::string labels[] = {Get("settings.rendering.shadow_edges.soft"), Get("settings.rendering.shadow_edges.hard")};
            const int current = static_cast<int>(level.rendererSettings.shadowEdges);
            if (SearchCombo::Begin("##ShadowEdges", labels[current].c_str())) {
                for (int i = 0; i < 2; ++i)
                    if (SearchCombo::Item(labels[i].c_str(), current == i)) {
                        level.rendererSettings.shadowEdges = static_cast<ShadowEdges>(i);
                        hasUnsavedChanges = true;
                    }
                SearchCombo::End();
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.shadow_resolution");
            SettingRow(Get("settings.rendering.shadow_resolution"), tooltip.c_str());
            if (ImGui::DragInt("##ShadowResolution", &level.rendererSettings.shadowResolution, 4.0f, MIN_SHADOW_RESOLUTION, MAX_SHADOW_RESOLUTION)) {
                level.rendererSettings.shadowResolution = std::clamp(level.rendererSettings.shadowResolution, MIN_SHADOW_RESOLUTION, MAX_SHADOW_RESOLUTION);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.max_particles");
            SettingRow(Get("settings.rendering.max_particles"), tooltip.c_str());
            if (ImGui::DragInt("##MaxParticles", &level.rendererSettings.maxParticles)) {
                level.rendererSettings.maxParticles = std::max(level.rendererSettings.maxParticles, 0);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.max_stains");
            SettingRow(Get("settings.rendering.max_stains"), tooltip.c_str());
            if (ImGui::DragInt("##MaxStains", &level.rendererSettings.maxStains)) {
                level.rendererSettings.maxStains = std::max(level.rendererSettings.maxStains, 0);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.gateway_depth");
            SettingRow(Get("settings.rendering.gateway_depth"), tooltip.c_str());
            if (ImGui::SliderInt("##GatewayDepth", &level.rendererSettings.gatewayDepth, 0, MAX_GATEWAY_DEPTH)) {
                level.rendererSettings.gatewayDepth = std::clamp(level.rendererSettings.gatewayDepth, 0, MAX_GATEWAY_DEPTH);
                hasUnsavedChanges = true;
            }
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.wall_backface_culling");
            SettingRow(Get("settings.rendering.wall_backface_culling"), tooltip.c_str());
            if (ImGui::Checkbox("##WallBackfaceCulling", &level.rendererSettings.wallBackfaceCulling))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        {
            const std::string tooltip = Get("settings.rendering.tooltip.flat_backface_culling");
            SettingRow(Get("settings.rendering.flat_backface_culling"), tooltip.c_str());
            if (ImGui::Checkbox("##FlatBackfaceCulling", &level.rendererSettings.flatBackfaceCulling))
                hasUnsavedChanges = true;
            HoverTooltip(tooltip.c_str());
        }

        EndSettingsTable();
    }

    void DrawSkySettings(Level &level) {
        if (!BeginSettingsTable("##Sky")) return;

        SkySettings &sky = level.sky;

        const SkyModeInfo *selectedMode = FindSkyMode(sky.mode);
        if (selectedMode == nullptr) selectedMode = &SKY_MODES[0];

        SettingRow(Get("settings.rendering.sky.mode"), Get(selectedMode->tooltipKey).c_str());
        if (SearchCombo::Begin("##SkyMode", Get(selectedMode->labelKey).c_str())) {
            for (const SkyModeInfo &mode : SKY_MODES) {
                const bool selected = mode.mode == sky.mode;

                if (SearchCombo::Item(Get(mode.labelKey).c_str(), selected)) sky.mode = mode.mode;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Get(mode.tooltipKey).c_str());
            }

            SearchCombo::End();
        }
        HoverTooltip(Get(selectedMode->tooltipKey).c_str());

        if (sky.mode == SkyMode::Cubemap) {
            const std::string tooltip = Get("settings.rendering.tooltip.sky.faces");
            for (const SkyFaceInfo &face : SKY_FACES) {
                SettingRow(Get(face.labelKey), tooltip.c_str());
                ImGui::PushID(face.name);
                DrawAssetField("", sky.Face(face.face), AssetKind::Texture, 32.0f);
                ImGui::PopID();
                HoverTooltip(tooltip.c_str());
            }

            // Up and Down turned in quarter turns, for packs made another way round.
            const auto turnsRow = [](const char *labelKey, const char *id, int &turns) {
                const std::string turnsTooltip = Get("settings.rendering.tooltip.sky.face_turns");
                SettingRow(Get(labelKey), turnsTooltip.c_str());
                const std::string preview = std::to_string((turns & 3) * 90) + "\xC2\xB0";
                if (ImGui::BeginCombo(id, preview.c_str())) {
                    for (int option = 0; option < 4; ++option) {
                        const std::string label = std::to_string(option * 90) + "\xC2\xB0";
                        if (ImGui::Selectable(label.c_str(), (turns & 3) == option)) turns = option;
                    }
                    ImGui::EndCombo();
                }
                HoverTooltip(turnsTooltip.c_str());
            };
            turnsRow("settings.rendering.sky.up_turns", "##SkyUpTurns", sky.upFaceTurns);
            turnsRow("settings.rendering.sky.down_turns", "##SkyDownTurns", sky.downFaceTurns);
        }
        else {
            const std::string tooltip = Get("settings.rendering.tooltip.sky.texture");
            SettingRow(Get("settings.rendering.sky.texture"), tooltip.c_str());
            ImGui::PushID("SkyTexture");
            DrawAssetField("", sky.texture, AssetKind::Texture, 32.0f);
            ImGui::PopID();
            HoverTooltip(tooltip.c_str());
        }

        const auto numberRow = [](const char *labelKey, const char *tooltipKey, const char *id, float &value,
                                  const float speed, const char *format) {
            const std::string tooltip = Get(tooltipKey);
            SettingRow(Get(labelKey), tooltip.c_str());
            ImGui::DragFloat(id, &value, speed, 0.0f, 0.0f, format);
            HoverTooltip(tooltip.c_str());
        };

        numberRow("settings.rendering.sky.rotation", "settings.rendering.tooltip.sky.rotation", "##SkyRotation",
                  sky.rotation, 1.0f, "%.1f");
        numberRow("settings.rendering.sky.rotation_speed", "settings.rendering.tooltip.sky.rotation_speed",
                  "##SkyRotationSpeed", sky.rotationSpeed, 0.1f, "%.2f");
        numberRow("settings.rendering.sky.horizon_offset", "settings.rendering.tooltip.sky.horizon_offset",
                  "##SkyHorizonOffset", sky.horizonOffset, 1.0f, "%.1f");

        const auto colorRow = [](const char *labelKey, const char *tooltipKey, const char *id, Vector3 &color) {
            const std::string tooltip = Get(tooltipKey);
            SettingRow(Get(labelKey), tooltip.c_str());
            ColorField255(id, color);
            HoverTooltip(tooltip.c_str());
        };

        colorRow("settings.rendering.sky.tint", "settings.rendering.tooltip.sky.tint", "##SkyTint", sky.tint);
        colorRow("settings.rendering.sky.fallback_color", "settings.rendering.tooltip.sky.fallback_color",
                 "##SkyFallbackColor", sky.fallbackColor);

        EndSettingsTable();
    }

    // ── Rendering / Sky copy and paste ─────────────────────────────────────
    // Each section's ⋮ menu copies and pastes it, and a level file dropped on
    // it from the Asset Browser gives it that level's saved values.

    enum class RenderSettingsPart { Rendering, Sky };

    // What Copy took, kept for the editor session so it carries to another level.
    std::optional<RendererSettings> copiedRendererSettings;
    std::optional<SkySettings> copiedSky;

    void ApplyRenderSettings(Level &level, const RenderSettingsPart part, const RendererSettings &rendererSettings,
                             const SkySettings &sky) {
        if (part == RenderSettingsPart::Rendering) level.rendererSettings = rendererSettings;
        else {
            // Where the sky has turned to is the running level's, not a setting.
            const float spin = level.sky.spin;
            level.sky = sky;
            level.sky.spin = spin;
        }
        hasUnsavedChanges = true;
    }

    void NotifyRenderSettings(const char *messageKey, const char *titleKey, const std::string &levelName = {}) {
        char message[512];
        std::snprintf(message, sizeof(message), Get(messageKey).c_str(), Get(titleKey).c_str(), levelName.c_str());
        ShowNotification(message);
    }

    // A level file from the Asset Browser dropped anywhere on the section
    // (header and fields): it gives the section its saved values.
    void RenderSettingsDropTarget(Level &level, const RenderSettingsPart part, const char *titleKey, const ImRect &area,
                                  const char *id) {
        // Only a level: the browser uses this payload for folders and other files too.
        const ImGuiPayload *dragged = ImGui::GetDragDropPayload();
        if (dragged == nullptr || !dragged->IsDataType(AssetBrowser::MoveEntryPayloadType()) ||
            fs::path(static_cast<const char *>(dragged->Data)).extension() != ".bson")
            return;

        if (!ImGui::BeginDragDropTargetCustom(area, ImGui::GetID(id))) return;

        if (const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload(AssetBrowser::MoveEntryPayloadType())) {
            const fs::path levelFile = static_cast<const char *>(dropped->Data);
            RendererSettings rendererSettings;
            SkySettings sky;
            std::string error;

            if (LevelSerialization::LoadRenderSettingsFromFile(levelFile, rendererSettings, sky, &error)) {
                ApplyRenderSettings(level, part, rendererSettings, sky);
                NotifyRenderSettings("settings.render_copy.notification.taken", titleKey, levelFile.stem().string());
            }
            else {
                spdlog::error("Could not take settings from {}: {}", levelFile.string(), error);
                char message[512];
                std::snprintf(message, sizeof(message), Get("settings.render_copy.notification.read_failed").c_str(),
                              levelFile.stem().string().c_str());
                ShowNotification(message, /*isError=*/true);
            }
        }

        ImGui::EndDragDropTarget();
    }

    // The Rendering or Sky section: a header with a ⋮ menu (also on right
    // click) holding Copy and Paste, a short hint, then the fields.
    void RenderSettingsSection(Level &level, const RenderSettingsPart part) {
        const bool rendering = part == RenderSettingsPart::Rendering;
        const char *titleKey = rendering ? "settings.rendering.title" : "settings.rendering.sky.title";
        const char *id = rendering ? "Rendering" : "Sky";

        ImGui::Spacing();
        ImGui::PushID(id);

        const std::string label = Get(titleKey) + "###" + id;
        const bool open = ImGui::CollapsingHeader(label.c_str(),
                                                  ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);
        const ImVec2 headerMin = ImGui::GetItemRectMin();
        const ImVec2 headerMax = ImGui::GetItemRectMax();
        const ImVec2 afterHeader = ImGui::GetCursorScreenPos();
        bool openMenu = ImGui::IsItemClicked(ImGuiMouseButton_Right);

        const float height = headerMax.y - headerMin.y;
        ImGui::SetCursorScreenPos(ImVec2(headerMax.x - height, headerMin.y));
        if (ImGuiDrawFunctions::MenuDotsButton("##menu_button", height)) openMenu = true;
        HoverTooltip(Get("settings.render_copy.tooltip.menu").c_str());

        if (openMenu) ImGui::OpenPopup("render_settings_menu");

        if (ImGui::BeginPopup("render_settings_menu")) {
            ImGui::TextDisabled("%s", Get(titleKey).c_str());
            ImGui::Separator();

            if (ImGui::MenuItem(Get("settings.render_copy.copy").c_str())) {
                if (rendering) copiedRendererSettings = level.rendererSettings;
                else copiedSky = level.sky;
                NotifyRenderSettings("settings.render_copy.notification.copied", titleKey);
            }

            const bool canPaste = rendering ? copiedRendererSettings.has_value() : copiedSky.has_value();
            if (ImGui::MenuItem(Get("settings.render_copy.paste").c_str(), nullptr, false, canPaste)) {
                ApplyRenderSettings(level, part, rendering ? *copiedRendererSettings : level.rendererSettings,
                                    rendering ? level.sky : *copiedSky);
                NotifyRenderSettings("settings.render_copy.notification.pasted", titleKey);
            }

            ImGui::EndPopup();
        }

        ImGui::SetCursorScreenPos(afterHeader);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));

        if (open) {
            ImGui::Spacing();
            HintText(Get("settings.render_copy.hint").c_str());
            ImGui::Spacing();
            if (rendering) DrawRenderingSettings(level);
            else DrawSkySettings(level);
        }

        const ImRect area(headerMin, ImVec2(headerMax.x, std::max(ImGui::GetCursorScreenPos().y, headerMax.y)));
        RenderSettingsDropTarget(level, part, titleKey, area, "##level_drop");

        ImGui::PopID();
    }

    void DrawWorldSettings() {
        Level &level = LevelManager::CurrentLevel();

        ImGui::Begin(Get("editor.world_settings").c_str());

        if (SettingsSection("settings.physics.title", "Physics")) DrawPhysicsSettings(level);
        if (SettingsSection("settings.cursor.title", "Cursor")) DrawCursorSettings(level);
        if (SettingsSection("settings.audio.title", "Audio")) DrawAudioSettings(level);
        if (SettingsSection("settings.music.title", "Music", true, "settings.music.tooltip")) DrawMusicSettings(level);
        if (SettingsSection("settings.ui_layouts.title", "UILayouts", true, "settings.ui_layouts.tooltip")) DrawUILayoutSettings(level);
        RenderSettingsSection(level, RenderSettingsPart::Rendering);
        RenderSettingsSection(level, RenderSettingsPart::Sky);

        if (SettingsSection("settings.message.title", "MessageBox", true, "settings.message.tooltip"))
            DrawLevelMessageSettings(level);

        if (SettingsSection("settings.variables.title", "Variables", true, "settings.variables.tooltip"))
            DrawLevelEventVariables(level);

        // Its Events and Dispatches are collapsible too: indented under it.
        if (SettingsSection("settings.level_events.title", "LevelEvents", true, "settings.level_events.tooltip")) {
            ImGui::Indent(8.0f);
            ImGuiDrawFunctions::DrawLevelEventSections(level, DRAGGABLE);
            ImGui::Unindent(8.0f);
        }

        ImGui::End();
    }

    // =========================================================================
    //  Level list — drawn as a scrollable ChildWindow inside the Project
    //  Settings panel so it doesn't spawn its own floating window.
    // =========================================================================

    // The game's levels in order: it opens the top one, Load Next Level goes
    // down the list. Levels get in by being dropped from the Asset Browser.
    void DrawLevelsChildPanel() {
        // A copy, so a row being dragged is only saved when it's let go. The
        // Load button's save can change the project's list mid-loop, too.
        static std::vector<std::string> levels;
        static bool levelOrderChanged = false;

        if (!levelOrderChanged) levels = ProjectManager::GetLevelOrder();

        const auto saveLevels = [] {
            if (!ProjectManager::SetLevelOrder(levels))
                ShowNotification(Get("editor.project.level_order_failed").c_str(), /*isError=*/true);
        };

        int draggedRow = -1;
        int draggedToRow = -1;
        int removedRow = -1;
        std::vector<float> rowTops;
        rowTops.reserve(levels.size());

        // At least two rows high, so an empty list is still easy to drop on.
        const float childHeight = std::min(
            static_cast<float>(std::max<std::size_t>(levels.size(), 2)) * ImGui::GetFrameHeightWithSpacing() +
            ImGui::GetStyle().WindowPadding.y * 2.0f,
            180.0f
        );

        ImVec4 listBackground = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
        listBackground.w *= 0.45f;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, listBackground);
        ImGui::BeginChild("##LevelsList", ImVec2(0.0f, childHeight), /*border=*/true);

        if (levels.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("%s", Get("levels.drop_hint").c_str());
            ImGui::PopTextWrapPos();
        }

        // Name column stretches and clips; the buttons keep their own column,
        // so a long level name can no longer run underneath them.
        if (!levels.empty() && ImGui::BeginTable("##LevelsTable", 2, ImGuiTableFlags_None)) {
            constexpr float buttonWidth = 58.0f;

            ImGui::TableSetupColumn("##Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("##Actions", ImGuiTableColumnFlags_WidthFixed,
                                    buttonWidth * 2.0f + ImGui::GetStyle().ItemSpacing.x);

            for (int i = 0; i < static_cast<int>(levels.size()); ++i) {
                // By name, not row: the row being dragged stays the active item as it moves.
                const std::string &name = levels[i];
                ImGui::PushID(name.c_str());

                const bool isCurrent = (Editor::currentMap == name);

                ImGui::TableNextRow();
                ImGui::TableNextColumn();

                // Accent the active level name
                if (isCurrent) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));

                ImGui::AlignTextToFramePadding();
                ImGui::Selectable(std::format("{}{}. {}###Row", isCurrent ? "* " : "  ", i + 1, name).c_str());

                if (isCurrent) ImGui::PopStyleColor();

                rowTops.push_back(ImGui::GetItemRectMin().y);

                if (ImGui::IsItemActive()) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);

                    // Half a row from its centre: the row is shorter than its
                    // spacing, so its edges would swap it back and forth in the gap.
                    const float offset = ImGui::GetIO().MousePos.y - (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
                    const float halfRow = ImGui::GetFrameHeightWithSpacing() * 0.5f;
                    const int step = offset < -halfRow ? -1 : offset > halfRow ? 1 : 0;

                    if (step != 0 && i + step >= 0 && i + step < static_cast<int>(levels.size())) {
                        draggedRow = i;
                        draggedToRow = i + step;
                    }
                }

                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", name.c_str());

                ImGui::TableNextColumn();

                PushAccentStyle();
                if (ImGui::Button(Get("levels.load_short").c_str(), ImVec2(buttonWidth, 0.0f))) {
                    Editor::OpenLevel(name);
                }
                PopAccentStyle();
                HoverTooltip(Get("levels.tooltip.load").c_str());

                ImGui::SameLine();

                if (ImGui::Button(Get("levels.remove_short").c_str(), ImVec2(buttonWidth, 0.0f))) removedRow = i;
                HoverTooltip(Get("levels.tooltip.remove").c_str());

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();

        // Only a level: the browser uses this payload for folders and other files too.
        const ImGuiPayload* draggedAsset = ImGui::GetDragDropPayload();

        if (draggedAsset != nullptr && draggedAsset->IsDataType(AssetBrowser::MoveEntryPayloadType()) &&
            fs::path(static_cast<const char*>(draggedAsset->Data)).extension() == ".bson" &&
            ImGui::BeginDragDropTarget()) {
            const ImVec2 listMin = ImGui::GetItemRectMin();
            const ImVec2 listMax = ImGui::GetItemRectMax();
            const float mouseY = ImGui::GetIO().MousePos.y;
            const float rowSpacing = ImGui::GetFrameHeightWithSpacing();

            // Above the first row whose middle is below the mouse.
            int dropRow = 0;
            while (dropRow < static_cast<int>(rowTops.size()) && rowTops[dropRow] + rowSpacing * 0.5f < mouseY) ++dropRow;

            if (!rowTops.empty()) {
                const float lineY = std::clamp(dropRow < static_cast<int>(rowTops.size()) ? rowTops[dropRow] : rowTops.back() + rowSpacing,
                                               listMin.y, listMax.y);

                ImGui::GetForegroundDrawList()->AddLine(ImVec2(listMin.x, lineY), ImVec2(listMax.x, lineY),
                                                        ImGui::GetColorU32(ImGuiCol_DragDropTarget), 2.0f);
            }

            if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload(AssetBrowser::MoveEntryPayloadType())) {
                const std::string levelName = fs::path(static_cast<const char*>(dropped->Data)).stem().string();

                // A level already in the list moves there instead of showing twice.
                if (const auto existing = std::ranges::find(levels, levelName); existing != levels.end()) {
                    if (existing - levels.begin() < dropRow) --dropRow;
                    levels.erase(existing);
                }

                levels.insert(levels.begin() + dropRow, levelName);
                saveLevels();
            }

            ImGui::EndDragDropTarget();
        }

        if (removedRow >= 0) {
            levels.erase(levels.begin() + removedRow);
            saveLevels();
        }

        if (draggedRow >= 0) {
            std::swap(levels[draggedRow], levels[draggedToRow]);
            levelOrderChanged = true;
        }

        if (levelOrderChanged && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            levelOrderChanged = false;
            saveLevels();
        }
    }

    // =========================================================================
    //  Project Tags — Project Settings child panel
    // =========================================================================
    // TagRegistry is the authoritative owner of project tags (name <-> stable
    // ID); this panel only drives it through its public API (Create / Rename /
    // Delete / Find) - it never mutates a tag's ID or touches the underlying
    // map directly. Deleting a project tag here also strips its ID from every
    // sector, wall and entity of every loaded level, so none of their tagIds
    // vectors are left referencing a tag the registry no longer knows about.

    // Removes every assignment of `tagId` from every sector, wall and entity
    // of every loaded level. Called once a project tag is actually deleted,
    // so nothing is left pointing at an ID the registry no longer has.
    void RemoveTagFromAllLoadedObjects(const TagId tagId) {
        for (Level &level: LevelManager::loadedLevels) {
            for (Sector &sector: level.sectors)
                for (SectorFloor &floor: sector.floors) std::erase(floor.tagIds, tagId);
            for (Wall &wall: level.walls) {
                std::erase(wall.tagIds, tagId);
                std::erase(wall.collisionFilter.tags, tagId);
            }
            for (Linedef &linedef: level.linedefs) std::erase(linedef.collisionFilter.tags, tagId);
            for (Entity &entity: level.entities) std::erase(entity.tagIds, tagId);
        }
    }

    // One list per tag kind: the normal tags, then the event tags.
    void DrawTagsSection(const TagRegistry::TagKind kind) {
        const int kindIndex = kind == TagRegistry::TagKind::EVENT ? 1 : 0;

        // Per-tag rename buffers, persisted across frames (like
        // levelNameBuf below) so an in-progress edit survives frame
        // boundaries. Keyed by TagId rather than name since renaming must
        // not change which row a buffer belongs to. One set per list, or
        // each list would drop the other's buffers every frame.
        static std::unordered_map<TagId, std::array<char, 128> > tagNameBuffersByKind[2];
        static char newTagNameBufByKind[2][128] = {"", ""};
        auto &tagNameBuffers = tagNameBuffersByKind[kindIndex];
        char (&newTagNameBuf)[128] = newTagNameBufByKind[kindIndex];

        ImGui::PushID(kindIndex);

        // Stable, ID-ordered snapshot for this frame, so rows don't jump
        // around as tags are added/removed.
        const std::vector<std::pair<std::string, TagId> > sortedTags = TagRegistry::GetAllOfKind(kind);

        // Seed a buffer for any tag we haven't seen yet; never overwrite an
        // existing one, or an in-progress edit would be stomped every frame.
        for (const auto &[name, id]: sortedTags) {
            if (tagNameBuffers.contains(id)) continue;

            auto &buffer = tagNameBuffers[id];
            std::strncpy(buffer.data(), name.c_str(), buffer.size() - 1);
            buffer[buffer.size() - 1] = '\0';
        }

        // Drop buffers for tags that no longer exist (deleted elsewhere, or
        // a different project got loaded).
        for (auto it = tagNameBuffers.begin(); it != tagNameBuffers.end();) {
            const bool stillExists = std::ranges::any_of(
                sortedTags, [&](const auto &entry) { return entry.second == it->first; });

            if (stillExists) ++it;
            else it = tagNameBuffers.erase(it);
        }

        // Deferred so Delete() doesn't invalidate `sortedTags`/`tags` while
        // the row loop below is still iterating over them.
        std::optional<std::pair<std::string, TagId> > tagPendingDeletion;

        // Search box once the list is long; filters by the saved name.
        static std::string searchTextByKind[2];
        const std::string needle = SearchCombo::ListSearchBox("##TagSearch", searchTextByKind[kindIndex],
                                                              sortedTags.size());
        const std::size_t shownCount = static_cast<std::size_t>(std::ranges::count_if(
            sortedTags, [&](const auto &entry) { return SearchCombo::ListMatches(entry.first, needle); }));

        const float childHeight = std::min(
            static_cast<float>(std::max<std::size_t>(shownCount, 1)) * ImGui::GetFrameHeightWithSpacing() +
            ImGui::GetStyle().WindowPadding.y * 2.0f,
            180.0f
        );

        ImVec4 listBackground = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
        listBackground.w *= 0.45f;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, listBackground);
        ImGui::BeginChild("##TagsList", ImVec2(0.0f, std::max(childHeight, 32.0f)), /*border=*/true);

        if (sortedTags.empty())
            ImGui::TextDisabled("%s", Get("tags.none_found").c_str());
        else if (shownCount == 0)
            ImGui::TextDisabled("%s", Get("editor.combo_search.no_matches").c_str());

        for (const auto &[name, id]: sortedTags) {
            if (!SearchCombo::ListMatches(name, needle)) continue;
            ImGui::PushID(static_cast<int>(id));

            auto &buffer = tagNameBuffers[id];

            constexpr float idWidth = 56.0f;
            constexpr float deleteWidth = 56.0f;
            const float available = ImGui::GetContentRegionAvail().x;

            ImGui::SetNextItemWidth(std::max(40.0f, available - idWidth - deleteWidth - 12.0f));
            ImGui::InputText("##TagName", buffer.data(), buffer.size());

            // Commits on Enter or on losing focus after an edit - never on
            // every keystroke, so typing a name doesn't spam the registry
            // with partial tags.
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                const std::string newName = buffer.data();

                if (newName.empty()) {
                    std::strncpy(buffer.data(), name.c_str(), buffer.size() - 1);
                    buffer[buffer.size() - 1] = '\0';
                    ShowNotification(Get("tags.notification.empty_name").c_str(), /*isError=*/true);
                } else if (newName != name) {
                    if (TagRegistry::Rename(name, newName)) {
                        hasUnsavedChanges = true;
                        if (!SaveProjectSettings())
                            ShowNotification(Get("tags.notification.save_failed").c_str(), /*isError=*/true);
                    } else {
                        std::strncpy(buffer.data(), name.c_str(), buffer.size() - 1);
                        buffer[buffer.size() - 1] = '\0';
                        ShowNotification(Get("tags.notification.duplicate_name").c_str(), /*isError=*/true);
                    }
                }
            }

            ImGui::SameLine();
            ImGui::TextDisabled("#%u", id);

            ImGui::SameLine();
            PushDangerStyle();
            if (ImGui::SmallButton(Get("common.delete").c_str())) tagPendingDeletion = {name, id};
            PopDangerStyle();
            HoverTooltip(Get("tags.tooltip.delete").c_str());

            ImGui::PopID();
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();

        // Always-available empty row for creating another tag.
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        ImGui::InputTextWithHint("##NewTagName",
                                 Get(kindIndex == 1 ? "tags.new_event_placeholder" : "tags.new_placeholder").c_str(),
                                 newTagNameBuf, sizeof(newTagNameBuf));

        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const std::string enteredName = newTagNameBuf;

            if (!enteredName.empty()) {
                if (TagRegistry::Create(enteredName, kind)) {
                    newTagNameBuf[0] = '\0';
                    hasUnsavedChanges = true;
                    if (!SaveProjectSettings())
                        ShowNotification(Get("tags.notification.save_failed").c_str(), /*isError=*/true);
                } else {
                    ShowNotification(Get("tags.notification.duplicate_name").c_str(), /*isError=*/true);
                }
            }
        }

        if (tagPendingDeletion) {
            const auto &[deletedName, deletedId] = *tagPendingDeletion;

            TagRegistry::Delete(deletedName);
            RemoveTagFromAllLoadedObjects(deletedId);
            tagNameBuffers.erase(deletedId);

            hasUnsavedChanges = true;
            if (!SaveProjectSettings())
                ShowNotification(Get("tags.notification.save_failed").c_str(), /*isError=*/true);
        }

        ImGui::PopID();
    }

    // =========================================================================
    //  Create Level modal
    // =========================================================================

    void DrawCreateLevelModal() {
        static char newLevelNameBuf[64] = "";
        const std::string popupID = Get("editor.create_level") + "##CreateLevelPopup";
        const char *kPopupID = popupID.c_str();

        if (createLevelModalRequested) {
            ImGui::OpenPopup(kPopupID);
            newLevelNameBuf[0] = '\0';
            createLevelModalRequested = false;
        }

        if (ImGui::BeginPopupModal(kPopupID, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s", Get("editor.create_level_prompt").c_str());
            ImGui::Spacing();

            ImGui::SetNextItemWidth(260.0f);
            ImGui::InputText("##NewLevelName", newLevelNameBuf, IM_ARRAYSIZE(newLevelNameBuf));

            // Level names are unique across the whole Assets folder, and
            // Editor::maps already lists every one of them.
            const bool nameEmpty = newLevelNameBuf[0] == '\0';
            const bool nameTaken = !nameEmpty && std::ranges::find(Editor::maps, LevelSerialization::CleanLevelName(newLevelNameBuf)) != Editor::maps.end();
            const bool nameValid = !nameEmpty && !nameTaken;

            if (nameEmpty) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", Get("editor.name_required").c_str());
            }
            else if (nameTaken) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", Get("editor.level_name_taken").c_str());
            }

            ImGui::Spacing();
            ImGui::BeginDisabled(!nameValid);

            PushAccentStyle();
            if (ImGui::Button(Get("editor.create").c_str(), ImVec2(100.0f, 0.0f))) {
                CreateNewLevel(newLevelNameBuf);
                UpdateLevels();
                ShowNotification(Get("levels.notification.created").c_str());
                hasUnsavedChanges = false;
                ImGui::CloseCurrentPopup();
            }
            PopAccentStyle();

            ImGui::EndDisabled();
            ImGui::SameLine();

            if (ImGui::Button(Get("editor.cancel").c_str(), ImVec2(80.0f, 0.0f)))
                ImGui::CloseCurrentPopup();

            ImGui::EndPopup();
        }
    }

    // =========================================================================
    //  User Settings window
    // =========================================================================

    void DrawUserSettingsWindow() {
        ImGui::SetNextWindowSize(ImVec2(420.0f, 560.0f), ImGuiCond_FirstUseEver);

        const bool windowVisible = ImGui::Begin(Get("editor.user_settings").c_str(),&userSettingsOpen);

        if (windowVisible) {
            constexpr ImGuiColorEditFlags color3Flags =
                    ImGuiColorEditFlags_Uint8 |
                    ImGuiColorEditFlags_NoInputs |
                    ImGuiColorEditFlags_NoLabel |
                    ImGuiColorEditFlags_PickerHueBar;

            constexpr ImGuiColorEditFlags color4Flags =
                    color3Flags |
                    ImGuiColorEditFlags_AlphaBar |
                    ImGuiColorEditFlags_AlphaPreviewHalf;

            const std::string &defaultLabel = Get("editor.user_settings.default");

            const float resetColumnWidth =
                    ImGui::CalcTextSize(defaultLabel.c_str()).x +
                    ImGui::GetStyle().FramePadding.x * 2.0f + 6.0f;

            constexpr float colorColumnWidth = 36.0f;

            const ImGuiTableFlags tableFlags =
                    ImGuiTableFlags_RowBg |
                    ImGuiTableFlags_BordersInnerH |
                    ImGuiTableFlags_SizingStretchProp |
                    ImGuiTableFlags_PadOuterX |
                    ImGuiTableFlags_NoSavedSettings;

            const auto DrawColor3Setting = [&](const char *key,Vector3 &color,const Vector3 &defaultColor) {
                ImGui::PushID(key);
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(Get(key).c_str());

                ImGui::TableSetColumnIndex(1);

                float normalizedColor[3] = {
                    color.x / 255.0f,
                    color.y / 255.0f,
                    color.z / 255.0f
                };

                ImGui::SetNextItemWidth(colorColumnWidth);

                if (ImGui::ColorEdit3("##Color",normalizedColor,color3Flags)) {
                    color = {
                        normalizedColor[0] * 255.0f,
                        normalizedColor[1] * 255.0f,
                        normalizedColor[2] * 255.0f
                    };
                }

                ImGui::TableSetColumnIndex(2);

                if (ImGui::SmallButton(defaultLabel.c_str())) color = defaultColor;

                ImGui::PopID();
            };

            const auto DrawColor4Setting = [&](const char *key,Vector4 &color,const Vector4 &defaultColor) {
                ImGui::PushID(key);
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(Get(key).c_str());

                ImGui::TableSetColumnIndex(1);
                ImGui::SetNextItemWidth(colorColumnWidth);

                ImGui::ColorEdit4("##Color",&color.x,color4Flags);

                ImGui::TableSetColumnIndex(2);

                if (ImGui::SmallButton(defaultLabel.c_str()))
                    color = defaultColor;

                ImGui::PopID();
            };

            const auto DrawGroup = [&](const char *titleKey,const char *tableID,const auto &drawRows) {
                if (!ImGui::CollapsingHeader(Get(titleKey).c_str(),ImGuiTreeNodeFlags_DefaultOpen)) return;

                if (ImGui::BeginTable(tableID, 3, tableFlags)) {
                    ImGui::TableSetupColumn(
                        "##Setting",
                        ImGuiTableColumnFlags_WidthStretch
                    );

                    ImGui::TableSetupColumn(
                        "##Color",
                        ImGuiTableColumnFlags_WidthFixed,
                        colorColumnWidth
                    );

                    ImGui::TableSetupColumn(
                        "##Default",
                        ImGuiTableColumnFlags_WidthFixed,
                        resetColumnWidth
                    );

                    drawRows();
                    ImGui::EndTable();
                }

                ImGui::Spacing();
            };

            // Set by DrawKeySelect, so a binding left listening when its
            // header gets collapsed stops listening (see the end of the window).
            bool keyBindRowDrawn = false;

            // One key slot: the bound key's name on a button. Clicking it
            // listens for the next key press, which becomes the binding;
            // Escape or a second click cancels. Right click empties the slot.
            const auto DrawKeySlot = [&](const int slot, SDL_Scancode* original, const float width) {
                ImGui::PushID(slot);

                const bool listening = keyBindBeingListened == original;

                if (listening) {
                    const SDL_Scancode pressed = InputManager::GetAnyKeyDown();

                    if (pressed == SDL_SCANCODE_ESCAPE) keyBindBeingListened = nullptr;
                    else if (pressed != SDL_SCANCODE_UNKNOWN) {
                        *original = pressed;
                        keyBindBeingListened = nullptr;
                    }
                }

                const std::string buttonLabel = (listening
                    ? Get("editor.user_settings.key_listening")
                    : *original == SDL_SCANCODE_UNKNOWN
                        ? Get("editor.user_settings.key_none")
                        : InputManager::ScancodeToString(*original)) + "##Key";

                if (listening) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));

                if (ImGui::Button(buttonLabel.c_str(), ImVec2(width, 0.0f)))
                    keyBindBeingListened = listening ? nullptr : original;

                if (listening) ImGui::PopStyleColor();

                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    *original = SDL_SCANCODE_UNKNOWN;
                    if (listening) keyBindBeingListened = nullptr;
                }

                ImGui::PopID();
            };

            constexpr float comboKeyColumnWidth = 76.0f;
            constexpr float comboSetGap = 12.0f; // extra space between set A and set B

            // One row of a combo table: label, set A's three keys, a gap, set
            // B's three keys, and Default, which resets all six. Empty held
            // keys are left out, so Ctrl+Z is Ctrl, None, Z.
            const auto DrawComboSelect = [&](const EditorCombo combo) {
                keyBindRowDrawn = true;

                const EditorComboInfo& info = COMBO_INFO[combo];

                ImGui::PushID(info.saveName);
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(Get(info.labelKey).c_str());

                // Columns 1-3 set A, 4 the gap, 5-7 set B.
                for (int slot = 0; slot < COMBO_SLOTS; ++slot) {
                    ImGui::TableSetColumnIndex(slot < COMBO_SET_KEYS ? 1 + slot : 2 + slot);
                    DrawKeySlot(slot, &comboBindings[combo][slot], comboKeyColumnWidth);
                }

                ImGui::TableSetColumnIndex(2 + COMBO_SLOTS);

                if (ImGui::SmallButton(defaultLabel.c_str())) {
                    for (int slot = 0; slot < COMBO_SLOTS; ++slot) {
                        if (keyBindBeingListened == &comboBindings[combo][slot]) keyBindBeingListened = nullptr;
                        comboBindings[combo][slot] = info.defaults[slot];
                    }
                }

                ImGui::PopID();
            };

            // One row of the key bindings table: label, primary, alternate,
            // and Default, which resets both.
            const auto DrawKeySelect = [&](const EditorKeyBind bind) {
                keyBindRowDrawn = true;

                const EditorKeyBindInfo& info = KEY_BIND_INFO[bind];

                ImGui::PushID(info.saveName);
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(Get(info.labelKey).c_str());

                // Columns 1-3 set A, 4 the gap, 5-7 set B, like the combos.
                for (int slot = 0; slot < KEYBIND_SLOTS; ++slot) {
                    ImGui::TableSetColumnIndex(slot < KEYBIND_SET_KEYS ? 1 + slot : 2 + slot);
                    DrawKeySlot(slot, &keyBindings[bind][slot], comboKeyColumnWidth);
                }

                ImGui::TableSetColumnIndex(2 + KEYBIND_SLOTS);

                if (ImGui::SmallButton(defaultLabel.c_str())) {
                    for (int slot = 0; slot < KEYBIND_SLOTS; ++slot) {
                        if (keyBindBeingListened == &keyBindings[bind][slot]) keyBindBeingListened = nullptr;
                        keyBindings[bind][slot] = KeyBindDefault(bind, slot);
                    }
                }

                ImGui::PopID();
            };

            SectionHeader(Get("editor.user_settings.colors").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            DrawGroup(
                "editor.user_settings.group.entities",
                "##EntityColorSettings",
                [&] {
                    DrawColor3Setting(
                        "editor.user_settings.normal_entity_color",
                        normalEntityColor,
                        defaultNormalEntityColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.highlighted_entity_color",
                        highlightedEntityColor,
                        defaultHighlightedEntityColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.sprite_entity_color",
                        spriteEntityColor,
                        defaultSpriteEntityColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.gizmo_x_color",
                        gizmoXColor,
                        defaultGizmoXColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.gizmo_y_color",
                        gizmoYColor,
                        defaultGizmoYColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.gizmo_z_color",
                        gizmoZColor,
                        defaultGizmoZColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.collider_outline_color",
                        colliderOutlineColor,
                        defaultColliderOutlineColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.trigger_outline_color",
                        triggerOutlineColor,
                        defaultTriggerOutlineColor
                    );

                    DrawColor4Setting(
                        "editor.user_settings.scene_camera_icon_color",
                        sceneCameraIconColor,
                        defaultSceneCameraIconColor
                    );
                }
            );

            DrawGroup(
                "editor.user_settings.group.walls",
                "##WallColorSettings",
                [&] {
                    DrawColor3Setting(
                        "editor.user_settings.normal_wall_color",
                        normalWallColor,
                        defaultNormalWallColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.portal_wall_color",
                        portalWallColor,
                        defaultPortalWallColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.highlighted_wall_color",
                        highlightedWallColor,
                        defaultHighlightedWallColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.wall_tick_color",
                        wallTickColor,
                        defaultWallTickColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.portal_wall_tick_color",
                        portalWallTickColor,
                        defaultPortalWallTickColor
                    );
                }
            );

            DrawGroup(
                "editor.user_settings.group.linedefs",
                "##LinedefColorSettings",
                [&] {
                    DrawColor3Setting(
                        "editor.user_settings.linedef_color",
                        linedefColor,
                        defaultLinedefColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.linedef_endpoint_color",
                        linedefEndpointColor,
                        defaultLinedefEndpointColor
                    );
                }
            );

            DrawGroup(
                "editor.user_settings.group.events",
                "##EventColorSettings",
                [&] {
                    DrawColor3Setting(
                        "editor.user_settings.event_link_color",
                        eventLinkColor,
                        defaultEventLinkColor
                    );
                }
            );

            DrawGroup(
                "editor.user_settings.group.sectors",
                "##SectorColorSettings",
                [&] {
                    DrawColor3Setting(
                        "editor.user_settings.hovered_sector_color",
                        hoveredSectorColor,
                        defaultHoveredSectorColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.highlighted_sector_color",
                        highlightedSectorColor,
                        defaultHighlightedSectorColor
                    );
                }
            );

            ImGui::NewLine();
            DrawGroup(
                "editor.user_settings.group.geometry",
                "##GeometryColorSettings",
                [&] {
                    DrawColor3Setting(
                        "editor.user_settings.snap_indicator_color",
                        snapIndicatorColor,
                        defaultSnapIndicator
                    );

                    DrawColor3Setting(
                        "editor.user_settings.valid_line_color",
                        kValidLineColor,
                        defaultKValidLineColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.invalid_line_color",
                        kInvalidLineColor,
                        defaultKInvalidLineColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.anchor_color",
                        kAnchorColor,
                        defaultKAnchorColor
                    );

                    DrawColor4Setting(
                        "editor.user_settings.valid_fill_color",
                        kValidFillColor,
                        defaultKValidFillColor
                    );

                    DrawColor4Setting(
                        "editor.user_settings.invalid_fill_color",
                        kInvalidFillColor,
                        defaultKInvalidFillColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.handle_color",
                        normalHandleColor,
                        defaultNormalHandleColor);

                    DrawColor3Setting(
                        "editor.user_settings.highlighted_handle_color",
                        highlightedHandleColor,
                        defaultHighlightedHandleColor);

                    DrawColor3Setting(
                        "editor.user_settings.handle_outline_color",
                        handleOutlineColor,
                        defaultHandleOutlineColor);

                }
            );

            DrawGroup(
                "editor.user_settings.group.theme",
                "##ThemeColorSettings",
                [&] {
                    DrawColor3Setting(
                        "editor.user_settings.theme_text_color",
                        themeTextColor,
                        defaultThemeTextColor
                    );

                    DrawColor4Setting(
                        "editor.user_settings.grid_color",
                        gridColor,
                        defaultGridColor
                    );

                    DrawColor3Setting(
                        "editor.user_settings.background_color",
                        backgroundColor,
                        defaultBackgroundColor
                    );
                }
            );

            SectionHeader(Get("editor.user_settings.editor_settings").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::SliderInt(Get("editor.user_settings.filtered_alpha").c_str(), &filteredAlpha, 0, 255);

            ImGui::Checkbox(Get("editor.user_settings.grid_scales_with_zoom").c_str(), &gridScalesWithZoom);
            HoverTooltip(Get("editor.tooltip.user_settings.grid_scales_with_zoom").c_str());

            ImGui::Checkbox(Get("editor.user_settings.show_collider_outlines").c_str(), &showColliderOutlines);
            HoverTooltip(Get("editor.tooltip.user_settings.show_collider_outlines").c_str());

            ImGui::SliderFloat(Get("editor.user_settings.collider_outline_thickness").c_str(), &colliderOutlineThickness,
                               MIN_COLLIDER_OUTLINE_THICKNESS, MAX_COLLIDER_OUTLINE_THICKNESS, "%.1f");
            HoverTooltip(Get("editor.tooltip.user_settings.collider_outline_thickness").c_str());

            ImGui::SliderFloat(Get("editor.user_settings.entity_square_size").c_str(), &entitySquareSize,
                               MIN_ENTITY_SQUARE_SIZE, MAX_ENTITY_SQUARE_SIZE, "%.0f");
            HoverTooltip(Get("editor.tooltip.user_settings.entity_square_size").c_str());

            ImGui::SliderFloat(Get("editor.user_settings.event_link_thickness").c_str(), &eventLinkThickness,
                               MIN_EVENT_LINK_THICKNESS, MAX_EVENT_LINK_THICKNESS, "%.1f");
            HoverTooltip(Get("editor.tooltip.user_settings.event_link_thickness").c_str());

            ImGui::SliderFloat(Get("editor.user_settings.linedef_thickness").c_str(), &linedefThickness,
                               MIN_LINEDEF_THICKNESS, MAX_LINEDEF_THICKNESS, "%.1f");
            HoverTooltip(Get("editor.tooltip.user_settings.linedef_thickness").c_str());

            ImGui::SliderInt(Get("editor.user_settings.linedef_endpoint_size").c_str(), &linedefEndpointSize,
                             MIN_LINEDEF_ENDPOINT_SIZE, MAX_LINEDEF_ENDPOINT_SIZE);
            HoverTooltip(Get("editor.tooltip.user_settings.linedef_endpoint_size").c_str());

            ImGui::SliderFloat(Get("editor.user_settings.wall_tick_length").c_str(), &wallTickLength,
                               MIN_WALL_TICK_LENGTH, MAX_WALL_TICK_LENGTH, "%.0f");
            HoverTooltip(Get("editor.tooltip.user_settings.wall_tick_length").c_str());

            ImGui::SliderFloat(Get("editor.user_settings.wall_tick_thickness").c_str(), &wallTickThickness,
                               MIN_WALL_TICK_THICKNESS, MAX_WALL_TICK_THICKNESS, "%.1f");
            HoverTooltip(Get("editor.tooltip.user_settings.wall_tick_thickness").c_str());

            ImGui::Separator();
            ImGui::Spacing();

            // Every design in EditorStyle::Designs() is listed here; picking
            // one applies it straight away, and Save below keeps it.
            const EditorStyle::Design *activeDesign = EditorStyle::FindDesign(EditorStyle::ActiveDesign());

            if (SearchCombo::Begin(Get("editor.user_settings.ui_design").c_str(),
                                  activeDesign != nullptr ? Get(activeDesign->labelKey).c_str() : "")) {
                for (const EditorStyle::Design &design : EditorStyle::Designs()) {
                    const bool selected = &design == activeDesign;

                    if (SearchCombo::Item(Get(design.labelKey).c_str(), selected)) EditorStyle::Apply(design.id);
                }

                SearchCombo::End();
            }
            HoverTooltip(Get("editor.tooltip.user_settings.ui_design").c_str());

            ImGui::SliderFloat(Get("editor.user_settings.texture_field_size").c_str(), &textureFieldSize,
                               MIN_TEXTURE_FIELD_SIZE, MAX_TEXTURE_FIELD_SIZE, "%.0f");
            HoverTooltip(Get("editor.tooltip.user_settings.texture_field_size").c_str());

            SectionHeader(Get("editor.user_settings.editor_controls").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::SliderFloat(Get("editor.user_settings.camera_speed").c_str(), &cameraSpeed, MIN_CAM_SPEED, MAX_CAM_SPEED);
            ImGui::SliderFloat(Get("editor.user_settings.camera_step_size").c_str(), &cameraStepSize, MIN_STEP_SIZE, MAX_STEP_SIZE);
            ImGui::SliderFloat(Get("editor.user_settings.runtime_camera_fov").c_str(), &runtimeCameraFov,
                               MIN_RUNTIME_CAMERA_FOV, MAX_RUNTIME_CAMERA_FOV, "%.0f");
            HoverTooltip(Get("editor.tooltip.user_settings.runtime_camera_fov").c_str());
            ImGui::SliderInt(Get("editor.user_settings.middle_scroll_grace").c_str(), &middleScrollGraceMs,
                             MIN_MIDDLE_SCROLL_GRACE_MS, MAX_MIDDLE_SCROLL_GRACE_MS, "%d ms");
            HoverTooltip(Get("editor.tooltip.user_settings.middle_scroll_grace").c_str());
            ImGui::Checkbox(Get("editor.user_settings.remember_camera_position").c_str(), &rememberCameraPosition);
            HoverTooltip(Get("editor.tooltip.user_settings.remember_camera_position").c_str());

            // PushSuccessStyle();
            // if (ImGui::Button(Get("editor.user_settings.save").c_str())) SaveUserSettings();
            // PopSuccessStyle();

            ImGui::Spacing();

            const bool keyBindingsOpen = ImGui::CollapsingHeader(Get("editor.user_settings.key_bindings").c_str());
            HoverTooltip(Get("editor.tooltip.user_settings.key_bindings").c_str());

            if (keyBindingsOpen) {
                // Reset All puts every key and shortcut back to its default,
                // after a confirm.
                if (ImGui::Button(Get("editor.user_settings.reset_all_key_bindings").c_str()))
                    ImGui::OpenPopup("##ResetAllKeyBindingsConfirm");
                HoverTooltip(Get("editor.tooltip.user_settings.reset_all_key_bindings").c_str());

                if (ImGui::BeginPopupModal("##ResetAllKeyBindingsConfirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text("%s", Get("editor.user_settings.reset_all_key_bindings_confirm").c_str());
                    ImGui::Spacing();

                    PushDangerStyle();
                    if (ImGui::Button(Get("editor.user_settings.reset_all_key_bindings").c_str())) {
                        if (IsUserSettingsKeySlot(keyBindBeingListened)) keyBindBeingListened = nullptr;

                        for (int b = 0; b < KEYBIND_COUNT; ++b)
                            for (int slot = 0; slot < KEYBIND_SLOTS; ++slot)
                                keyBindings[b][slot] = KeyBindDefault(static_cast<EditorKeyBind>(b), slot);

                        for (int c = 0; c < COMBO_COUNT; ++c)
                            for (int slot = 0; slot < COMBO_SLOTS; ++slot)
                                comboBindings[c][slot] = COMBO_INFO[c].defaults[slot];

                        ImGui::CloseCurrentPopup();
                    }
                    PopDangerStyle();

                    ImGui::SameLine();

                    if (ImGui::Button(Get("common.cancel").c_str(), ImVec2(80.0f, 0.0f))) ImGui::CloseCurrentPopup();

                    ImGui::EndPopup();
                }

                // KEY_BIND_INFO keeps each group's rows together; a new
                // group starts a new heading and table.
                int bind = 0;

                while (bind < KEYBIND_COUNT) {
                    const char* groupKey = KEY_BIND_INFO[bind].groupKey;

                    ImGui::SeparatorText(Get(groupKey).c_str());

                    const bool tableOpen = ImGui::BeginTable(groupKey, 3 + KEYBIND_SLOTS, tableFlags);

                    if (tableOpen) {
                        ImGui::TableSetupColumn("##Setting", ImGuiTableColumnFlags_WidthStretch);
                        ImGui::TableSetupColumn("##A1", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##A2", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##A3", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##Gap", ImGuiTableColumnFlags_WidthFixed, comboSetGap);
                        ImGui::TableSetupColumn("##B1", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##B2", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##B3", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##Default", ImGuiTableColumnFlags_WidthFixed, resetColumnWidth);
                    }

                    for (; bind < KEYBIND_COUNT && std::strcmp(KEY_BIND_INFO[bind].groupKey, groupKey) == 0; ++bind)
                        if (tableOpen) DrawKeySelect(static_cast<EditorKeyBind>(bind));

                    if (tableOpen) ImGui::EndTable();
                }

                // The combos, grouped the same way.
                int combo = 0;

                while (combo < COMBO_COUNT) {
                    const char* groupKey = COMBO_INFO[combo].groupKey;

                    ImGui::SeparatorText(Get(groupKey).c_str());

                    const bool tableOpen = ImGui::BeginTable(groupKey, 3 + COMBO_SLOTS, tableFlags);

                    if (tableOpen) {
                        ImGui::TableSetupColumn("##Setting", ImGuiTableColumnFlags_WidthStretch);
                        ImGui::TableSetupColumn("##A1", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##A2", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##A3", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##Gap", ImGuiTableColumnFlags_WidthFixed, comboSetGap);
                        ImGui::TableSetupColumn("##B1", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##B2", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##B3", ImGuiTableColumnFlags_WidthFixed, comboKeyColumnWidth);
                        ImGui::TableSetupColumn("##Default", ImGuiTableColumnFlags_WidthFixed, resetColumnWidth);
                    }

                    for (; combo < COMBO_COUNT && std::strcmp(COMBO_INFO[combo].groupKey, groupKey) == 0; ++combo)
                        if (tableOpen) DrawComboSelect(static_cast<EditorCombo>(combo));

                    if (tableOpen) ImGui::EndTable();
                }
            }

            if (!keyBindRowDrawn && IsUserSettingsKeySlot(keyBindBeingListened)) keyBindBeingListened = nullptr;
        }
        // Hidden (collapsed or docked away) while listening would leave the
        // shortcuts off with nothing on screen to finish the binding.
        else if (IsUserSettingsKeySlot(keyBindBeingListened)) keyBindBeingListened = nullptr;

        ImGui::End();
    }

    // =========================================================================
    //  Layout Menu Window
    // =========================================================================

    // =========================================================================
    //  Project Settings window
    // =========================================================================

    // Whether the loading screen would draw anything from this layout. It
    // shows the layout as saved (no scripts or events run), so one whose
    // images and texts all start disabled is a black screen.
    bool LoadingLayoutShowsSomething(const std::uint64_t layoutID) {
        // Built the way the exported game builds it, checked once a second
        // at most: the layout may be edited while the window is open.
        static std::uint64_t checkedID = 0;
        static double checkedAt = -1.0;
        static bool showsSomething = true;

        const double now = ImGui::GetTime();
        if (layoutID == checkedID && checkedAt >= 0.0 && now - checkedAt < 1.0) return showsSomething;
        checkedID = layoutID;
        checkedAt = now;

        Level screen;
        if (UILayouts::Instantiate(screen, layoutID).empty()) return showsSomething = true; // missing: the combo says so
        screen.ApplyAllEntityEnabled();

        const bool sprite = std::ranges::any_of(screen.ui_sprites.components, [](const ComponentUISprite& image) {
            return image.isActive && image.ownerEnabled && image.color.w > 0.0f && (!image.texture.empty() || image.fillWhenEmpty);
        });
        const bool text = std::ranges::any_of(screen.ui_texts.components, [&screen](const ComponentUIText& label) {
            return label.ownerEnabled && label.color.w > 0.0f && !screen.ShownUIText(label).empty();
        });

        return showsSomething = sprite || text;
    }

    // Project Settings > Asset Loading: the loading screen. (Strip unused
    // assets lives in the export window.)
    void DrawAssetLoadingSettings() {
        AssetSets::Settings& settings = AssetSets::Current();
        bool changed = false;

        ImGui::TextUnformatted(Get("editor.project.loading_screen").c_str());
        HoverTooltip(Get("editor.tooltip.project.loading_screen").c_str());

        const UILayouts::Info* layout = settings.loadingScreenLayout != 0 ? UILayouts::Find(settings.loadingScreenLayout) : nullptr;
        const std::string layoutPreview = settings.loadingScreenLayout == 0 ? Get("editor.project.loading_screen_none")
            : layout != nullptr ? layout->name : Get("settings.ui_layouts.missing");

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (SearchCombo::Begin("##LoadingScreen", layoutPreview.c_str())) {
            if (SearchCombo::Item(Get("editor.project.loading_screen_none").c_str(), settings.loadingScreenLayout == 0)) {
                settings.loadingScreenLayout = 0;
                changed = true;
            }
            for (const UILayouts::Info& info : UILayouts::List()) {
                ImGui::PushID(static_cast<int>(info.id ^ (info.id >> 32)));
                if (SearchCombo::Item(info.name.c_str(), info.id == settings.loadingScreenLayout)) {
                    settings.loadingScreenLayout = info.id;
                    changed = true;
                }
                ImGui::PopID();
            }
            SearchCombo::End();
        }

        if (layout != nullptr && !LoadingLayoutShowsSomething(settings.loadingScreenLayout)) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%s", Get("editor.project.loading_screen_empty").c_str());
            ImGui::PopTextWrapPos();
        }

        ImGui::Spacing();
        ImGui::TextUnformatted(Get("editor.project.loading_progress").c_str());
        HoverTooltip(Get("editor.tooltip.project.loading_progress").c_str());

        const std::optional<std::string> variableName = settings.loadingProgressVariable != 0
            ? GlobalEventVariables::GetName(settings.loadingProgressVariable) : std::nullopt;
        const std::string variablePreview = settings.loadingProgressVariable == 0 ? Get("editor.project.loading_screen_none")
            : variableName ? *variableName : Get("editor.project.loading_progress_missing");

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (SearchCombo::Begin("##LoadingProgress", variablePreview.c_str())) {
            if (SearchCombo::Item(Get("editor.project.loading_screen_none").c_str(), settings.loadingProgressVariable == 0)) {
                settings.loadingProgressVariable = 0;
                changed = true;
            }

            std::vector<std::pair<std::string, EventVariableID>> variables;
            for (const auto& [id, definition] : GlobalEventVariables::GetAll()) variables.emplace_back(definition.name, id);
            std::ranges::sort(variables);

            for (const auto& [name, id] : variables) {
                ImGui::PushID(static_cast<int>(id));
                if (SearchCombo::Item(name.c_str(), id == settings.loadingProgressVariable)) {
                    settings.loadingProgressVariable = id;
                    changed = true;
                }
                ImGui::PopID();
            }
            SearchCombo::End();
        }

        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", Get("editor.project.always_loaded_hint").c_str());
        ImGui::PopTextWrapPos();

        if (changed && !SaveProjectSettings()) ShowNotification(Get("editor.project.asset_loading_failed").c_str(), /*isError=*/true);
    }

    // Project Settings > Default Assets: what new objects start with.
    // Project Settings > MIDI: the synth and its instrument bank. Saved to
    // project.tilky at once; loaded MIDI sounds render again with it.
    void DrawMidiSettings() {
        ProjectManager::MidiSettings midi = ProjectManager::GetMidiSettings();
        bool changed = false;

        const bool soundFontSynth = midi.synth == ProjectManager::MIDI_SYNTH_SOUNDFONT;
        const std::string oplLabel = Get("editor.project.midi_synth.opl");
        const std::string soundFontLabel = Get("editor.project.midi_synth.soundfont");

        ImGui::SetNextItemWidth(180.0f);
        if (SearchCombo::Begin(Get("editor.project.midi_synth").c_str(), soundFontSynth ? soundFontLabel.c_str() : oplLabel.c_str())) {
            if (SearchCombo::Item(oplLabel.c_str(), !soundFontSynth) && soundFontSynth) {
                midi.synth = ProjectManager::MIDI_SYNTH_OPL;
                changed = true;
            }
            if (SearchCombo::Item(soundFontLabel.c_str(), soundFontSynth) && !soundFontSynth) {
                midi.synth = ProjectManager::MIDI_SYNTH_SOUNDFONT;
                changed = true;
            }
            SearchCombo::End();
        }
        HoverTooltip(Get("editor.tooltip.project.midi_synth").c_str());

        // The bank field for the chosen synth; a dropped file of the other
        // synth's kind is refused.
        const auto bankField = [&](const char* labelKey, const char* tooltipKey, const char* defaultKey, const char* wrongKey,
                                   std::string& value, std::initializer_list<const char*> extensions) {
            std::string edited = value;
            if (DrawAssetField(Get(labelKey).c_str(), edited, AssetKind::SoundBank)) {
                std::string extension = std::filesystem::path(edited).extension().string();
                std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

                if (!edited.empty() && std::ranges::none_of(extensions, [&](const char* allowed) { return extension == allowed; }))
                    ShowNotification(Get(wrongKey).c_str(), /*isError=*/true);
                else {
                    value = edited;
                    changed = true;
                }
            }
            HoverTooltip(Get(tooltipKey).c_str());
            if (value.empty()) ImGui::TextDisabled("%s", Get(defaultKey).c_str());
        };

        if (midi.synth == ProjectManager::MIDI_SYNTH_SOUNDFONT)
            bankField("editor.project.midi_soundfont", "editor.tooltip.project.midi_soundfont", "editor.project.midi_default_soundfont",
                      "editor.project.midi_wrong_soundfont", midi.soundFont, {".sf2", ".sf3"});
        else
            bankField("editor.project.midi_opl_bank", "editor.tooltip.project.midi_opl_bank", "editor.project.midi_default_opl_bank",
                      "editor.project.midi_wrong_opl_bank", midi.oplBank, {".op2"});

        if (!changed) return;

        if (!ProjectManager::SetMidiSettings(midi)) {
            ShowNotification(Get("editor.project.midi_failed").c_str(), /*isError=*/true);
            return;
        }
        SoundManager::InvalidateMidiSounds();
    }

    // A shader file's texture uniforms, read again when the file changes.
    const std::vector<PostShaders::UserUniform>& PostShaderTextureUniforms(const std::string& shader) {
        struct Cached {
            std::int64_t stamp = -1;
            std::uint64_t revision = 0;
            std::vector<PostShaders::UserUniform> textures;
        };
        static std::unordered_map<std::string, Cached> cache;

        Cached& cached = cache[shader];
        const std::int64_t stamp = PostShaders::WriteStamp(shader);
        const std::uint64_t revision = PostShaders::SourceRevision();
        if (stamp != cached.stamp || revision != cached.revision) {
            cached.stamp = stamp;
            cached.revision = revision;
            cached.textures.clear();
            if (std::string source; PostShaders::ReadSource(shader, source))
                for (const PostShaders::UserUniform& uniform : PostShaders::Parse(source).uniforms)
                    if (uniform.type == PostShaders::UniformType::Texture) cached.textures.push_back(uniform);
        }
        return cached.textures;
    }

    // Under a post shader's row: an image field for each of its sampler2D
    // uniforms. Empty = the file's own `= "path"`. True when one changed.
    bool DrawPostShaderTextures(const std::string& shader) {
        if (shader.empty()) return false;
        const std::vector<PostShaders::UserUniform>& textures = PostShaderTextureUniforms(shader);
        if (textures.empty()) return false;

        bool changed = false;
        ImGui::Indent();
        for (const PostShaders::UserUniform& uniform : textures) {
            ImGui::PushID(uniform.name.c_str());

            auto& chosen = PostShaders::CurrentSettings().textures;
            std::string value;
            if (const auto it = chosen.find(shader); it != chosen.end())
                if (const auto found = it->second.find(uniform.name); found != it->second.end()) value = found->second;

            // No preview: a post shader's image can be a big lookup table.
            if (DrawAssetField(uniform.name.c_str(), value, AssetKind::Texture)) {
                if (!value.empty()) chosen[shader][uniform.name] = value;
                else if (const auto it = chosen.find(shader); it != chosen.end()) {
                    it->second.erase(uniform.name);
                    if (it->second.empty()) chosen.erase(it);
                }
                changed = true;
            }
            HoverTooltip(Get("editor.tooltip.project.post_shaders.texture").c_str());

            if (value.empty()) {
                if (uniform.startTexture.empty()) ImGui::TextDisabled("%s", Get("editor.project.post_shaders.texture_none").c_str());
                else ImGui::TextDisabled(Get("editor.project.post_shaders.texture_from_file").c_str(), uniform.startTexture.c_str());
            }

            ImGui::PopID();
        }
        ImGui::Unindent();
        return changed;
    }

    // Project Settings' default post shader stack: one Shader field per
    // row, in the order they run. True when it changed.
    bool DrawDefaultPostShaders() {
        std::vector<std::string>& stack = PostShaders::CurrentSettings().defaultStack;
        bool changed = false;

        // The whole list is a drop target too (below), so a shader can go in
        // while it's empty: dropped on a row it replaces it, anywhere else
        // it's added at the end.
        ImGui::BeginGroup();

        if (stack.empty()) ImGui::TextDisabled("%s", Get("editor.project.post_shaders.empty").c_str());

        int moveUp = -1;
        int moveDown = -1;
        int remove = -1;

        for (int index = 0; index < static_cast<int>(stack.size()); ++index) {
            ImGui::PushID(index);

            ImGui::AlignTextToFramePadding();
            ImGui::Text("%d.", index + 1);
            ImGui::SameLine();
            changed |= DrawAssetField("", stack[static_cast<size_t>(index)], AssetKind::Shader);

            ImGui::SameLine();
            ImGui::BeginDisabled(index == 0);
            if (ImGui::ArrowButton("##Up", ImGuiDir_Up)) moveUp = index;
            ImGui::EndDisabled();
            HoverTooltip(Get("editor.tooltip.project.post_shaders.move_up").c_str());

            ImGui::SameLine();
            ImGui::BeginDisabled(index + 1 == static_cast<int>(stack.size()));
            if (ImGui::ArrowButton("##Down", ImGuiDir_Down)) moveDown = index;
            ImGui::EndDisabled();
            HoverTooltip(Get("editor.tooltip.project.post_shaders.move_down").c_str());

            ImGui::SameLine();
            if (ImGui::SmallButton(Get("common.delete").c_str())) remove = index;
            HoverTooltip(Get("editor.tooltip.project.post_shaders.remove").c_str());

            changed |= DrawPostShaderTextures(stack[static_cast<size_t>(index)]);

            ImGui::PopID();
        }

        if (moveUp > 0) {
            std::swap(stack[static_cast<size_t>(moveUp)], stack[static_cast<size_t>(moveUp - 1)]);
            changed = true;
        }
        if (moveDown >= 0 && moveDown + 1 < static_cast<int>(stack.size())) {
            std::swap(stack[static_cast<size_t>(moveDown)], stack[static_cast<size_t>(moveDown + 1)]);
            changed = true;
        }
        if (remove >= 0) {
            stack.erase(stack.begin() + remove);
            changed = true;
        }

        if (ImGui::Button(Get("editor.project.post_shaders.add").c_str())) {
            stack.emplace_back();
            changed = true;
        }
        HoverTooltip(Get("editor.tooltip.project.post_shaders.add").c_str());

        ImGui::EndGroup();

        // A row's own field is the smaller target, so ImGui gives it the drop
        // when the shader lands on one.
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Shader))) {
                stack.push_back(AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Shader));
                changed = true;
            }
            ImGui::EndDragDropTarget();
        }

        return changed;
    }

    void DrawDefaultAssetsSettings() {
        DefaultAssets::Settings& settings = DefaultAssets::Current();
        bool changed = false;

        const auto assetRow = [&](const char* labelKey, std::string& value, const AssetKind kind) {
            const std::string tooltipKey = std::string("editor.tooltip.project.") + (labelKey + std::strlen("editor.project."));
            ImGui::TextUnformatted(Get(labelKey).c_str());
            HoverTooltip(Get(tooltipKey).c_str());
            ImGui::PushID(labelKey);
            // Textures get the usual preview box, like every other texture field.
            changed |= DrawAssetField("", value, kind, kind == AssetKind::Texture ? 32.0f : 0.0f);
            ImGui::PopID();
            HoverTooltip(Get(tooltipKey).c_str());
            ImGui::Spacing();
        };

        // One collapsible group per kind of object; ImGui remembers which are open.
        const auto group = [](const char* titleKey, const char* id) {
            const std::string label = Get(titleKey) + "###DefaultAssets" + id;
            const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
            if (open) ImGui::Spacing();
            return open;
        };

        if (group("editor.project.default_assets.sectors", "Sectors")) {
            assetRow("editor.project.default_sector_wall_top_texture", settings.sectorWallTopTexture, AssetKind::Texture);
            assetRow("editor.project.default_sector_wall_bottom_texture", settings.sectorWallBottomTexture, AssetKind::Texture);
            assetRow("editor.project.default_sector_ceiling_texture", settings.sectorCeilingTexture, AssetKind::Texture);
            assetRow("editor.project.default_sector_floor_texture", settings.sectorFloorTexture, AssetKind::Texture);
            ImGui::TreePop();
        }

        if (group("editor.project.default_assets.doors_lifts", "DoorsLifts")) {
            assetRow("editor.project.default_door_texture", settings.doorTexture, AssetKind::Texture);
            assetRow("editor.project.default_door_track_texture", settings.doorTrackTexture, AssetKind::Texture);
            assetRow("editor.project.default_door_ceiling_texture", settings.doorCeilingTexture, AssetKind::Texture);
            assetRow("editor.project.default_door_floor_texture", settings.doorFloorTexture, AssetKind::Texture);
            assetRow("editor.project.default_door_open_sound", settings.doorOpenSound, AssetKind::Sound);
            assetRow("editor.project.default_door_close_sound", settings.doorCloseSound, AssetKind::Sound);
            assetRow("editor.project.default_lift_start_sound", settings.liftStartSound, AssetKind::Sound);
            assetRow("editor.project.default_lift_stop_sound", settings.liftStopSound, AssetKind::Sound);
            assetRow("editor.project.default_locked_sound", settings.lockedSound, AssetKind::Sound);
            ImGui::TreePop();
        }

        if (group("editor.project.default_assets.teleports", "Teleports")) {
            assetRow("editor.project.default_teleport_sound", settings.teleportSound, AssetKind::Sound);
            ImGui::TreePop();
        }

        if (group("editor.project.default_assets.ui", "UI")) {
            assetRow("editor.project.default_button_hover_sound", settings.buttonHoverSound, AssetKind::Sound);
            assetRow("editor.project.default_button_click_sound", settings.buttonClickSound, AssetKind::Sound);
            assetRow("editor.project.default_ui_text_font", settings.uiTextFont, AssetKind::Font);
            ImGui::TreePop();
        }

        // The game reads this one (PostShaders), unlike the rest.
        const bool postShadersOpen = group("editor.project.default_assets.post_shaders", "PostShaders");
        HoverTooltip(Get("editor.tooltip.project.default_assets.post_shaders").c_str());
        if (postShadersOpen) {
            changed |= DrawDefaultPostShaders();
            ImGui::TreePop();
        }

        // The game reads this one too (PostShaders): one vertex shader at a time.
        const bool vertexShaderOpen = group("editor.project.default_assets.vertex_shader", "VertexShader");
        HoverTooltip(Get("editor.tooltip.project.default_assets.vertex_shader").c_str());
        if (vertexShaderOpen) {
            assetRow("editor.project.default_vertex_shader", PostShaders::CurrentSettings().defaultVertexShader, AssetKind::Shader);
            ImGui::TreePop();
        }

        if (changed && !SaveProjectSettings()) ShowNotification(Get("editor.project.default_assets_failed").c_str(), /*isError=*/true);
    }

    // The exported game's window title and icon, kept in project.tilky.
    void DrawGameWindowSettings() {
        ProjectManager::GameWindowSettings settings = ProjectManager::GetGameWindowSettings();
        bool changed = false;

        // ---- Title: saved when the edit is finished, not every keystroke ----
        static char titleEdit[256] = {};
        static bool editingTitle = false;
        if (!editingTitle) snprintf(titleEdit, sizeof(titleEdit), "%s", settings.title.c_str());

        ImGui::TextUnformatted(Get("editor.project.game_window.title").c_str());
        HoverTooltip(Get("editor.tooltip.project.game_window.title").c_str());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        ImGui::InputTextWithHint("##GameWindowTitle", ProjectManager::GetProjectName().c_str(), titleEdit, sizeof(titleEdit));
        editingTitle = ImGui::IsItemActive();
        HoverTooltip(Get("editor.tooltip.project.game_window.title").c_str());
        if (ImGui::IsItemDeactivatedAfterEdit() && settings.title != titleEdit) {
            settings.title = titleEdit;
            changed = true;
        }
        ImGui::Spacing();

        // ---- Icon: an .svg from the Asset Browser ----
        ImGui::TextUnformatted(Get("editor.project.game_window.icon").c_str());
        HoverTooltip(Get("editor.tooltip.project.game_window.icon").c_str());
        changed |= DrawAssetField("", settings.icon, AssetKind::Icon);
        HoverTooltip(Get("editor.tooltip.project.game_window.icon").c_str());

        if (changed && !ProjectManager::SetGameWindowSettings(settings))
            ShowNotification(Get("editor.project.game_window_failed").c_str(), /*isError=*/true);
    }

    void DrawAutomapSettings() {
        AutomapSettings::Settings& settings = AutomapSettings::Current();
        bool changed = false;

        const auto label = [](const char* labelKey) {
            ImGui::TextUnformatted(Get(labelKey).c_str());
            HoverTooltip(Get(std::string("editor.tooltip.") + (labelKey + std::strlen("editor."))).c_str());
        };

        // ---- Key ----
        label("editor.project.automap.key");
        const SDL_Scancode keyBefore = settings.key;
        ImGuiDrawFunctions::KeyBindButton("AutomapKey", &settings.key);
        HoverTooltip(Get("editor.tooltip.project.automap.key").c_str());
        changed |= settings.key != keyBefore;
        ImGui::Spacing();

        // ---- Pan keys ----
        const auto panKey = [&](const char* labelKey, const char* id, SDL_Scancode& key) {
            label(labelKey);
            const SDL_Scancode before = key;
            ImGuiDrawFunctions::KeyBindButton(id, &key);
            HoverTooltip(Get(std::string("editor.tooltip.") + (labelKey + std::strlen("editor."))).c_str());
            changed |= key != before;
        };
        panKey("editor.project.automap.pan_up", "AutomapPanUp", settings.panUp);
        panKey("editor.project.automap.pan_down", "AutomapPanDown", settings.panDown);
        panKey("editor.project.automap.pan_left", "AutomapPanLeft", settings.panLeft);
        panKey("editor.project.automap.pan_right", "AutomapPanRight", settings.panRight);
        ImGui::Spacing();

        // ---- Which walls ----
        label("editor.project.automap.reveal");
        static constexpr const char* REVEAL_LABELS[AutomapSettings::REVEAL_COUNT] = {
            "editor.project.automap.reveal.start_hidden",
            "editor.project.automap.reveal.everything",
            "editor.project.automap.reveal.everything_except_secret",
        };
        int reveal = static_cast<int>(settings.reveal);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (SearchCombo::Begin("##AutomapReveal", Get(REVEAL_LABELS[reveal]).c_str())) {
            for (int index = 0; index < AutomapSettings::REVEAL_COUNT; ++index) {
                if (SearchCombo::Item(Get(REVEAL_LABELS[index]).c_str(), index == reveal)) {
                    settings.reveal = static_cast<AutomapSettings::Reveal>(index);
                    changed = true;
                }
                HoverTooltip(Get(std::string("editor.tooltip.") + (REVEAL_LABELS[index] + std::strlen("editor."))).c_str());
            }
            SearchCombo::End();
        }
        HoverTooltip(Get("editor.tooltip.project.automap.reveal").c_str());
        ImGui::Spacing();

        // ---- Look ----
        const auto checkbox = [&](const char* labelKey, bool& value) {
            changed |= ImGui::Checkbox(Get(labelKey).c_str(), &value);
            HoverTooltip(Get(std::string("editor.tooltip.") + (labelKey + std::strlen("editor."))).c_str());
        };

        checkbox("editor.project.automap.show_player", settings.showPlayer);
        if (!settings.showPlayer) ImGui::BeginDisabled();
        checkbox("editor.project.automap.show_rotation", settings.showRotation);
        if (!settings.showPlayer) ImGui::EndDisabled();
        checkbox("editor.project.automap.show_sector_textures", settings.showSectorTextures);
        checkbox("editor.project.automap.show_entities", settings.showEntities);
        ImGui::Spacing();

        // Saved once a drag is over, not every frame of it.
        const auto color = [&](const char* labelKey, Vector4& value, const bool alpha) {
            float rgba[4] = {value.x, value.y, value.z, value.w};
            const std::string id = Get(labelKey) + "##" + labelKey;
            const bool edited = alpha
                ? ImGui::ColorEdit4(id.c_str(), rgba, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf)
                : ImGui::ColorEdit3(id.c_str(), rgba);
            if (edited) value = {rgba[0], rgba[1], rgba[2], alpha ? rgba[3] : 1.0f};
            changed |= ImGui::IsItemDeactivatedAfterEdit() || (edited && !ImGui::IsItemActive());
            HoverTooltip(Get(std::string("editor.tooltip.") + (labelKey + std::strlen("editor."))).c_str());
        };

        color("editor.project.automap.wall_color", settings.wallColor, false);
        color("editor.project.automap.background_color", settings.backgroundColor, true);

        if (changed && !SaveProjectSettings()) ShowNotification(Get("editor.project.automap.save_failed").c_str(), /*isError=*/true);
    }

    // Changed, but not saved yet: a drag or a typed value is still going on.
    bool messageTemplatesChanged = false;

    // Run every frame, so the last edit is saved even when its window closes,
    // and so are templates made from an old level's style when it opened.
    void SaveMessageTemplateEdits() {
        if (MessageTemplates::TakeConverted()) messageTemplatesChanged = true;
        if (!messageTemplatesChanged || ImGui::IsAnyItemActive()) return;
        messageTemplatesChanged = false;
        if (!SaveProjectSettings()) ShowNotification(Get("editor.project.message_templates.save_failed").c_str(), /*isError=*/true);
    }

    // Project Settings > Message Templates: the looks messages can have. Each
    // is a foldout with a ⋮ menu (also on right click).
    void DrawMessageTemplateSettings() {
        static MessageTemplateID openNext = 0;  // the one just made: shown open
        static MessageTemplateID nameEdited = 0; // whose name is being typed
        static std::string nameEdit;

        const std::vector<MessageTemplate> before = MessageTemplates::All();
        MessageTemplateID duplicate = 0, remove = 0;

        // By ID, over a copy: the list only changes after the loop.
        for (const MessageTemplate &listed : before) {
            MessageTemplate &entry = *MessageTemplates::Find(listed.id);
            const bool isDefault = entry.id == DEFAULT_MESSAGE_TEMPLATE_ID;
            ImGui::PushID(static_cast<int>(entry.id));

            if (openNext == entry.id) {
                ImGui::SetNextItemOpen(true);
                openNext = 0;
            }
            const std::string label = entry.name + "###Template";
            const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap |
                                                               ImGuiTreeNodeFlags_FramePadding);
            bool openMenu = ImGui::IsItemClicked(ImGuiMouseButton_Right);
            const float height = ImGui::GetFrameHeight();
            ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - height);
            if (ImGuiDrawFunctions::MenuDotsButton("##menu_button", height)) openMenu = true;

            if (openMenu) ImGui::OpenPopup("template_menu");
            bool confirmDelete = false;
            if (ImGui::BeginPopup("template_menu")) {
                if (ImGui::MenuItem(Get("editor.project.message_templates.duplicate").c_str())) duplicate = entry.id;
                if (ImGui::MenuItem(Get("common.delete").c_str(), nullptr, false, !isDefault)) confirmDelete = true;
                ImGui::EndPopup();
            }

            if (confirmDelete) ImGui::OpenPopup("##DeleteTemplate");
            if (ImGui::BeginPopupModal("##DeleteTemplate", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::TextUnformatted(entry.name.c_str());
                ImGui::TextUnformatted(Get("editor.project.message_templates.delete_confirm").c_str());
                ImGui::Spacing();
                PushDangerStyle();
                if (ImGui::Button(Get("common.delete").c_str())) {
                    remove = entry.id;
                    ImGui::CloseCurrentPopup();
                }
                PopDangerStyle();
                ImGui::SameLine();
                if (ImGui::Button(Get("common.cancel").c_str(), ImVec2(80.0f, 0.0f))) ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }

            if (open) {
                if (BeginSettingsTable("##TemplateMessage")) {
                    const auto row = [](const char *labelKey, const char *tooltipKey) {
                        const std::string tooltip = Get(tooltipKey);
                        SettingRow(Get(labelKey), tooltip.c_str());
                    };

                    // Taken when the edit is finished, not every keystroke.
                    row("editor.project.message_templates.name", isDefault ? "editor.tooltip.project.message_templates.default_name"
                                                                           : "editor.tooltip.project.message_templates.name");
                    std::string name = nameEdited == entry.id ? nameEdit : entry.name;
                    ImGui::BeginDisabled(isDefault);
                    ImGui::InputText("##Name", &name);
                    ImGui::EndDisabled();
                    if (ImGui::IsItemActive()) {
                        nameEdited = entry.id;
                        nameEdit = name;
                    }
                    else if (nameEdited == entry.id) nameEdited = 0;
                    if (ImGui::IsItemDeactivatedAfterEdit() && !MessageTemplates::Rename(entry.id, name))
                        ShowNotification(Get(name.empty() ? "editor.project.message_templates.empty_name"
                                                          : "editor.project.message_templates.duplicate_name").c_str(), /*isError=*/true);

                    row("settings.message.color", "editor.tooltip.project.message_templates.color");
                    ImGui::ColorEdit3("##Color", &entry.color.x);

                    row("events.duration", "editor.tooltip.project.message_templates.duration");
                    if (ImGui::DragFloat("##Duration", &entry.duration, 0.05f, 0.0f, 0.0f, "%.2f s"))
                        entry.duration = std::max(0.05f, entry.duration);

                    EndSettingsTable();
                }
                DrawMessageStyleSettings(entry.style);
                ImGui::Spacing();
                ImGui::TreePop();
            }

            ImGui::PopID();
        }

        ImGui::Spacing();
        if (FullWidthButton(Get("editor.project.message_templates.add").c_str()))
            openNext = MessageTemplates::Create(Get("editor.project.message_templates.new_name"));
        HoverTooltip(Get("editor.tooltip.project.message_templates.add").c_str());

        if (duplicate != 0) openNext = MessageTemplates::Create(MessageTemplates::GetOrDefault(duplicate).name, duplicate);
        if (remove != 0) MessageTemplates::Delete(remove);

        if (MessageTemplates::All() != before) messageTemplatesChanged = true;
    }

    void DrawProjectSettingsWindow() {
        ImGui::SetNextWindowSize(ImVec2(340.0f, 0.0f), ImGuiCond_FirstUseEver);

        const bool windowVisible = ImGui::Begin(Get("editor.project_settings").c_str(), &projectSettingsOpen);

        if (windowVisible) {
            // ---- Current level name -------------------------------------------
            SectionHeader(Get("editor.project.current_level").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            static char levelNameBuf[64] = "";
            static std::string lastSyncedMap;

            if (lastSyncedMap != Editor::currentMap) {
                std::strncpy(levelNameBuf, Editor::currentMap.c_str(), sizeof(levelNameBuf) - 1);
                levelNameBuf[sizeof(levelNameBuf) - 1] = '\0';
                lastSyncedMap = Editor::currentMap;
            }

            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);

            if (ImGui::InputText(("##" + Get("editor.level_name")).c_str(), levelNameBuf, IM_ARRAYSIZE(levelNameBuf))) {
                Editor::currentMap = levelNameBuf;
                lastSyncedMap = Editor::currentMap;
                hasUnsavedChanges = true;
            }

            HoverTooltip(Get("editor.tooltip.level_name").c_str());

            ImGui::Spacing();

            if (FullWidthButton(Get("editor.create_level").c_str())) createLevelModalRequested = true;

            HoverTooltip(Get("editor.tooltip.create_level").c_str());

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Level list ---------------------------------------------------
            SectionHeader(Get("editor.project.levels").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("%s", Get("editor.project.levels_hint").c_str());
            ImGui::PopTextWrapPos();

            DrawLevelsChildPanel();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Tags -----------------------------------------------------------
            SectionHeader(Get("editor.project.tags").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            DrawTagsSection(TagRegistry::TagKind::NORMAL);

            ImGui::Spacing();
            SectionHeader(Get("editor.project.event_tags").c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", Get("editor.project.event_tags_hint").c_str());
            ImGui::PopStyleColor();
            ImGui::Separator();
            ImGui::Spacing();

            DrawTagsSection(TagRegistry::TagKind::EVENT);

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Global event variables -------------------------------------
            SectionHeader(Get("editor.project.variables").c_str());
            HoverTooltip(Get("editor.tooltip.project.variables").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            DrawGlobalEventVariables();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- UI ---------------------------------------------------------------
            SectionHeader(Get("editor.project.ui").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            // Saved to project.tilky when the edit is finished, not every keystroke.
            static float referenceHeightEdit = ProjectManager::DEFAULT_UI_REFERENCE_HEIGHT;
            static bool editingReferenceHeight = false;
            if (!editingReferenceHeight) referenceHeightEdit = ProjectManager::GetUIReferenceHeight();

            ImGui::SetNextItemWidth(120.0f);
            ImGui::DragFloat(Get("editor.project.ui_reference_height").c_str(), &referenceHeightEdit, 1.0f, 0.0f, 0.0f, "%.0f");
            editingReferenceHeight = ImGui::IsItemActive();
            if (ImGui::IsItemDeactivatedAfterEdit() && !ProjectManager::SetUIReferenceHeight(referenceHeightEdit))
                ShowNotification(Get("editor.project.ui_reference_height_failed").c_str(), /*isError=*/true);
            HoverTooltip(Get("editor.tooltip.project.ui_reference_height").c_str());

            bool scaleWithScreen = ProjectManager::GetUIScaleWithScreen();
            if (ImGui::Checkbox(Get("editor.project.ui_scale_with_screen").c_str(), &scaleWithScreen) &&
                !ProjectManager::SetUIScaleWithScreen(scaleWithScreen))
                ShowNotification(Get("editor.project.ui_scale_with_screen_failed").c_str(), /*isError=*/true);
            HoverTooltip(Get("editor.tooltip.project.ui_scale_with_screen").c_str());

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Message templates --------------------------------------------------
            SectionHeader(Get("editor.project.message_templates").c_str());
            HoverTooltip(Get("editor.tooltip.project.message_templates").c_str());
            ImGui::Separator();
            ImGui::Spacing();
            DrawMessageTemplateSettings();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Textures ---------------------------------------------------------
            SectionHeader(Get("editor.project.textures").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            // Saved to project.tilky when the edit is finished, not every keystroke.
            static float texelsPerUnitEdit = ProjectManager::DEFAULT_TEXELS_PER_UNIT;
            static bool editingTexelsPerUnit = false;
            if (!editingTexelsPerUnit) texelsPerUnitEdit = ProjectManager::GetTexelsPerUnit();

            ImGui::SetNextItemWidth(120.0f);
            ImGui::DragFloat(Get("editor.project.texels_per_unit").c_str(), &texelsPerUnitEdit, 0.01f, 0.0f, 0.0f, "%.2f");
            editingTexelsPerUnit = ImGui::IsItemActive();
            if (ImGui::IsItemDeactivatedAfterEdit() && !ProjectManager::SetTexelsPerUnit(texelsPerUnitEdit))
                ShowNotification(Get("editor.project.texels_per_unit_failed").c_str(), /*isError=*/true);
            HoverTooltip(Get("editor.tooltip.project.texels_per_unit").c_str());

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Scripting ----------------------------------------------------------
            SectionHeader(Get("editor.project.scripting").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            // Saved to project.tilky when the edit is finished, not every keystroke.
            static float fixedUpdateRateEdit = ProjectManager::DEFAULT_FIXED_UPDATE_RATE;
            static bool editingFixedUpdateRate = false;
            if (!editingFixedUpdateRate) fixedUpdateRateEdit = ProjectManager::GetFixedUpdateRate();

            ImGui::SetNextItemWidth(120.0f);
            ImGui::DragFloat(Get("editor.project.fixed_update_rate").c_str(), &fixedUpdateRateEdit, 1.0f,
                             ProjectManager::MIN_FIXED_UPDATE_RATE, ProjectManager::MAX_FIXED_UPDATE_RATE, "%.0f Hz");
            editingFixedUpdateRate = ImGui::IsItemActive();
            if (ImGui::IsItemDeactivatedAfterEdit() && !ProjectManager::SetFixedUpdateRate(fixedUpdateRateEdit))
                ShowNotification(Get("editor.project.fixed_update_rate_failed").c_str(), /*isError=*/true);
            HoverTooltip(Get("editor.tooltip.project.fixed_update_rate").c_str());

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- MIDI ---------------------------------------------------------------
            SectionHeader(Get("editor.project.midi").c_str());
            HoverTooltip(Get("editor.tooltip.project.midi").c_str());
            ImGui::Separator();
            ImGui::Spacing();
            DrawMidiSettings();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Automap ----------------------------------------------------------
            SectionHeader(Get("editor.project.automap").c_str());
            HoverTooltip(Get("editor.tooltip.project.automap").c_str());
            ImGui::Separator();
            ImGui::Spacing();
            DrawAutomapSettings();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Default assets -----------------------------------------------------
            SectionHeader(Get("editor.project.default_assets").c_str());
            HoverTooltip(Get("editor.tooltip.project.default_assets").c_str());
            ImGui::Separator();
            ImGui::Spacing();
            DrawDefaultAssetsSettings();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Game window (exported games) -------------------------------------
            SectionHeader(Get("editor.project.game_window").c_str());
            HoverTooltip(Get("editor.tooltip.project.game_window").c_str());
            ImGui::Separator();
            ImGui::Spacing();
            DrawGameWindowSettings();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Asset loading (exported games) ------------------------------------
            SectionHeader(Get("editor.project.asset_loading").c_str());
            HoverTooltip(Get("editor.tooltip.project.asset_loading").c_str());
            ImGui::Separator();
            ImGui::Spacing();
            DrawAssetLoadingSettings();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // ---- Saves ------------------------------------------------------------
            SectionHeader(Get("editor.project.saves").c_str());
            ImGui::Separator();
            ImGui::Spacing();

            if (FullWidthButton(Get("editor.project.clear_saves").c_str())) ImGui::OpenPopup("##ClearSavesConfirm");
            HoverTooltip(Get("editor.tooltip.project.clear_saves").c_str());

            if (ImGui::BeginPopupModal("##ClearSavesConfirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::Text("%s", Get("editor.project.clear_saves_confirm").c_str());
                ImGui::Spacing();

                PushDangerStyle();
                if (ImGui::Button(Get("editor.project.clear_saves").c_str())) {
                    SaveSystem::ClearProjectSaves();
                    ShowNotification(Get("editor.project.saves_cleared").c_str());
                    ImGui::CloseCurrentPopup();
                }
                PopDangerStyle();

                ImGui::SameLine();

                if (ImGui::Button(Get("common.cancel").c_str(), ImVec2(80.0f, 0.0f))) ImGui::CloseCurrentPopup();

                ImGui::EndPopup();
            }

            //todo TILKYTODO make an editor settings menu
        }

        ImGui::End();

        DrawCreateLevelModal();
    }

    void ShutdownFromEditor();

    // Asks before closing the editor. Opened from Project > Shutdown.
    void DrawShutdownConfirmModal() {
        if (shutdownConfirmOpen) {
            ImGui::OpenPopup("##ShutdownConfirm");
            shutdownConfirmOpen = false;
        }

        if (ImGui::BeginPopupModal("##ShutdownConfirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s", Get("editor.shutdown_confirm").c_str());

            if (hasUnsavedChanges) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.65f, 0.30f, 1.00f));
                ImGui::Text("%s", Get("editor.unsaved_changes_warning").c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();

            PushDangerStyle();

            if (ImGui::Button(Get("common.exit").c_str(), ImVec2(80.0f, 0.0f))) {
                ShutdownFromEditor();
                ImGui::CloseCurrentPopup();
            }

            PopDangerStyle();

            ImGui::SameLine();

            if (ImGui::Button(Get("common.cancel").c_str(), ImVec2(80.0f, 0.0f))) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    // =========================================================================
    //  Level actions - shared by the top menu bar and the toolbar
    // =========================================================================

    void SaveLevelFromEditor() {
        if (Save(Editor::currentMap)) {
            hasUnsavedChanges = false;
            ShowNotification(Get("levels.notification.saved").c_str());
        } else ShowNotification(Get("levels.notification.save_failed_check_logs").c_str(), /*isError=*/true);
    }

    void SaveAndPlayFromEditor() {
        if (Save(Editor::currentMap)) {
            hasUnsavedChanges = false;
            SDL_Log("%s", Editor::currentMap.c_str());
            CancelActiveDrawing(); // don't leave a half-drawn shape pending while playing

            // DrawPlayWaitModal starts it once everything is in.
            StartPlayPreload();
            if (BackgroundLoadsPending() || PlayPreloadPending()) {
                playWhenLoaded = true;
                return;
            }
            playPreload.reset();

            quit = true;
            play = true;
        }
    }

    // Puts the runtime editor camera over the 2D mouse position, at eye
    // height above the floor there. Its height is left alone outside every
    // sector, and its rotation always is.
    void MoveRuntimeCameraToMouse() {
        Level& level = LevelManager::CurrentLevel();

        const Vector2 mouseWorld = ScreenToWorld(MapMousePosition(), cameraPos);

        // The 3D view's camera, which the level keeps up to date.
        Vector3 position = level.runtimeCamPos;

        position.x = mouseWorld.x;
        position.z = mouseWorld.y;

        const int sectorIndex = MapQueries::FindSectorContainingPoint(level.sectors, mouseWorld);

        if (sectorIndex >= 0) {
            const Sector& sector = level.sectors[sectorIndex];

            if (const int floorIndex = MapQueries::FindFloorAtHeight(sector, mouseWorld, position.y); floorIndex >= 0)
                position.y = MapQueries::SurfaceHeightAt(sector, sector.floors[floorIndex].floor, mouseWorld) +
                             ComponentPlayerController{}.eyeHeight;
        }

        level.runtimeCamPos = position;
        RuntimeEditor::MoveCameraTo(position);
    }

    // The 3D view is the Scene panel next to the map: this brings it to the
    // front and gives it the keys. The level is no longer saved first -
    // nothing is left for it.
    void OpenRuntimeEditorFromEditor() {
        // From the UI panel the mouse isn't over the map.
        if (!rememberCameraPosition && keyboardPanel != EditorPanel::UI && RuntimeSession::EditorViewRunning())
            MoveRuntimeCameraToMouse();

        FocusEditorPanel(EditorPanel::Scene);
    }

    void SaveAndQuitFromEditor() {
        if (Save(Editor::currentMap)) {
            hasUnsavedChanges = false;
            SDL_Log("%s", Editor::currentMap.c_str());
            CancelActiveDrawing();
            ShutdownFromEditor();
        }
    }

    // Closes the editor without saving.
    void ShutdownFromEditor() {
        shutdown = true;
        quit = true;
    }

    // =========================================================================
    //  Top menu bar: Project | Project Settings | User Settings
    // =========================================================================

    // The game window's swap interval, saved with the user settings as soon
    // as it changes. Takes effect on the next Play / runtime editor session.
    void DrawVSyncCombo() {
        struct VSyncOption {
            int mode;
            const char* labelKey;
        };
        static constexpr VSyncOption options[] = {
            {1, "editor.engine_settings.vsync.on"},
            {-1, "editor.engine_settings.vsync.adaptive"},
            {0, "editor.engine_settings.vsync.off"},
        };

        const int current = RuntimeSession::GetVSyncMode();
        const char* currentLabelKey = options[0].labelKey;
        for (const VSyncOption& option : options)
            if (option.mode == current) currentLabelKey = option.labelKey;

        ImGui::SetNextItemWidth(180.0f);
        if (SearchCombo::Begin(Get("editor.engine_settings.vsync").c_str(), Get(currentLabelKey).c_str())) {
            for (const VSyncOption& option : options) {
                const bool selected = option.mode == current;
                if (SearchCombo::Item(Get(option.labelKey).c_str(), selected) && !selected) {
                    RuntimeSession::SetVSyncMode(option.mode);
                    SaveUserSettings();
                }
            }
            SearchCombo::End();
        }
        HoverTooltip(Get("editor.tooltip.engine_settings.vsync").c_str());
    }

    void DrawEngineSettingsWindow() {
        ImGui::SetNextWindowSize(ImVec2(340.0f, 0.0f), ImGuiCond_FirstUseEver);

        const bool windowVisible = ImGui::Begin(Get("editor.menu.engine_settings").c_str(), &engineSettingsOpen);

        if (windowVisible) {
            DrawVSyncCombo();

            ImGui::Spacing();

            ImGui::SetNextItemWidth(180.0f);
            if (ImGui::DragScalar(Get("editor.engine_settings.auto_save_in_seconds").c_str(), ImGuiDataType_Double, &autoSaveInSeconds, 1.0f, nullptr, nullptr, "%.0f")) {
                autoSaveInSeconds = std::max(0.0, autoSaveInSeconds);
                SaveUserSettings();
            }
            HoverTooltip(Get("editor.tooltip.engine_settings.auto_save_in_seconds").c_str());
        }

        ImGui::End();
    }

    // ---- Guide: short pages on the editor's basics and its less obvious
    // features. Each page is "editor.guide.<id>.title" and ".body" in the
    // language files; {key:...} in a body names the key the user bound.
    constexpr const char* GUIDE_PAGES[] = {
        "welcome", "panels", "map_navigation", "modes", "sectors", "drawing",
        "selecting", "deleting_sectors", "geometry", "walls_and_textures",
        "number_fields", "inspector_tips", "asset_browser", "creating_files",
        "entities", "model_animations", "prefabs", "events", "tags_and_variables", "scene_view",
        "scene_texture_tools", "grid", "editing_shortcuts", "selection_groups",
        "comments", "command_palette", "undo", "levels_and_play", "settings",
        "key_bindings", "linedefs", "sector_presets", "ui_editor", "messages", "export",
    };

    constexpr const char* GUIDE_WIKI_URL = "https://github.com/BenBerke/Tilky-Engine/wiki";

    // One page body: blank lines split paragraphs, lines starting "- " are
    // bullets. Everything wraps to the pane's width.
    void DrawGuideBody(const std::string& body) {
        std::size_t position = 0;
        bool lastWasBlank = false;

        while (position <= body.size()) {
            const std::size_t end = std::min(body.find('\n', position), body.size());
            const std::string_view line(body.data() + position, end - position);
            position = end + 1;

            if (line.empty()) {
                if (!lastWasBlank) ImGui::Spacing();
                lastWasBlank = true;
                continue;
            }
            lastWasBlank = false;

            if (line.starts_with("- ")) {
                ImGui::Bullet();
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(line.data() + 2, line.data() + line.size());
                ImGui::PopTextWrapPos();
            } else {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(line.data(), line.data() + line.size());
                ImGui::PopTextWrapPos();
            }
        }
    }

    void DrawGuideWindow() {
        ImGui::SetNextWindowSize(ImVec2(820.0f, 540.0f), ImGuiCond_FirstUseEver);

        const bool windowVisible = ImGui::Begin((Get("editor.guide") + "###EditorGuide").c_str(), &guideOpen);

        if (windowVisible) {
            if (ImGui::Button(Get("editor.guide.open_wiki").c_str())) {
                if (!SDL_OpenURL(GUIDE_WIKI_URL)) spdlog::error("Failed to open the wiki: {}", SDL_GetError());
            }
            HoverTooltip(Get("editor.tooltip.guide.open_wiki").c_str());

            ImGui::Separator();

            constexpr int pageCount = static_cast<int>(std::size(GUIDE_PAGES));
            guidePage = std::clamp(guidePage, 0, pageCount - 1);

            bool pageChanged = false;

            const float listWidth = std::min(230.0f, ImGui::GetContentRegionAvail().x * 0.4f);
            if (ImGui::BeginChild("##GuidePages", ImVec2(listWidth, 0.0f), ImGuiChildFlags_Borders)) {
                for (int i = 0; i < pageCount; ++i) {
                    const std::string title = Get(std::string("editor.guide.") + GUIDE_PAGES[i] + ".title");
                    ImGui::PushID(i);
                    if (ImGui::Selectable(title.c_str(), guidePage == i) && guidePage != i) {
                        guidePage = i;
                        pageChanged = true;
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();

            ImGui::SameLine();

            if (ImGui::BeginChild("##GuidePage", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders)) {
                if (pageChanged) ImGui::SetScrollY(0.0f);

                const std::string id = std::string("editor.guide.") + GUIDE_PAGES[guidePage];

                ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.3f);
                ImGui::TextUnformatted(Get(id + ".title").c_str());
                ImGui::PopFont();

                ImGui::Separator();
                ImGui::Spacing();

                DrawGuideBody(FormatKeyBinds(Get(id + ".body")));
            }
            ImGui::EndChild();
        }

        ImGui::End();
    }

    // ---- Export Game: the folder comes from the system's folder picker, which
    // answers on its own thread like the OBJ one below.
    std::mutex gameExportMutex;
    std::optional<fs::path> pendingGameExportFolder;

    void GameExportFolderPicked(std::optional<fs::path> picked) {
        if (!picked.has_value()) return; // error or cancelled

        std::lock_guard lock(gameExportMutex);
        pendingGameExportFolder = std::move(picked);
    }

    // Export Game: which renderer the game draws with, then the folder.
    void AskGameExportRenderer() {
        if (LevelManager::OrderedLevelNames().empty()) {
            ShowNotification(Get("editor.notification.export_failed_no_levels").c_str(), true);
            return;
        }

        gameExportRenderer = ProjectManager::GetRenderer();

        // This machine's platform until something else is picked; then the
        // last choice, for the rest of the session.
        if (!gameExportPlatformsInitialized) {
            for (size_t i = 0; i < std::size(gameExportPlatformList); ++i)
                gameExportPlatformTicked[i] = std::string_view(gameExportPlatformList[i].id) == HostExportPlatform();
            gameExportPlatformsInitialized = true;
        }

        gameExportHasWadArt = WadAssets::HasCopyrighted();

        exportRendererPopupRequested = true;
    }

    void ShowGameExportDialog() {
        if (LevelManager::OrderedLevelNames().empty()) {
            ShowNotification(Get("editor.notification.export_failed_no_levels").c_str(), true);
            return;
        }

        FileDialogs::PickFolderAsync(window, ProjectManager::GetProjectFolder().parent_path(), GameExportFolderPicked);
    }

    // A folder an earlier export made: the exporter clears it before writing,
    // so only those (and empty folders) are safe to export into directly.
    bool IsEmptyOrPreviousExport(const fs::path& folder) {
        std::error_code ec;
        if (!fs::exists(folder, ec)) return true;
        if (fs::is_empty(folder, ec)) return true;

        // A one-platform export (Data.pak, or loose files before packs), or
        // one with a subfolder per platform.
        return (fs::exists(folder / "Data.pak", ec) && fs::exists(folder / "Standalone.exe", ec)) ||
               (fs::exists(folder / "Data.pak", ec) && fs::exists(folder / "Standalone", ec)) ||
               (fs::exists(folder / "project.tilky", ec) && fs::is_directory(folder / "Assets", ec)) ||
               fs::exists(folder / ".tilky_export", ec);
    }

    // The exporter deletes whatever is in its folder, so a picked folder with
    // other things in it gets a "<project name>" folder made inside instead.
    // That one has to be empty or an earlier export too.
    void ProcessPendingGameExport() {
        std::optional<fs::path> picked;
        {
            std::lock_guard lock(gameExportMutex);
            picked.swap(pendingGameExportFolder);
        }

        if (!picked.has_value()) return;

        // A folder dialog opened before the running export started.
        if (gameExportJob) {
            ShowNotification(Get("editor.notification.export_already_running").c_str(), true);
            return;
        }

        fs::path destination = *picked;

        if (!IsEmptyOrPreviousExport(destination)) {
            std::string projectName = ProjectManager::GetProjectName();
            if (projectName.empty()) projectName = ProjectManager::GetProjectFolder().filename().string();
            if (projectName.empty()) projectName = "Game";

            destination /= projectName;

            if (!IsEmptyOrPreviousExport(destination)) {
                spdlog::error("Export failed: {} already exists and isn't an earlier export.", destination.string());
                ShowNotification((Get("editor.notification.export_failed_folder_in_use") + "\n" + destination.string()).c_str(), true);
                return;
            }
        }

        RunExporter(destination, gameExportRenderer, TickedGameExportPlatforms(), gameExportHasWadArt && gameExportFreedoom);
    }

    // ---- Export to OBJ: the save dialog answers on its own thread, so
    // the picked path waits here for the next frame.
    std::mutex objExportMutex;
    std::optional<fs::path> pendingObjExportPath;

    void ObjExportPathPicked(std::optional<fs::path> picked) {
        if (!picked.has_value()) return; // error or cancelled

        std::lock_guard lock(objExportMutex);
        pendingObjExportPath = std::move(picked);
    }

    void ShowObjExportDialog() {
        const fs::path defaultPath = ProjectManager::GetProjectFolder() / (LevelManager::CurrentLevel().name + ".obj");
        FileDialogs::SaveFileAsync(window, defaultPath, Get("editor.obj_export.file_type"), "obj", ObjExportPathPicked);
    }

    // The selected sectors (with the walls around them) when there are any,
    // else the whole level.
    void ProcessPendingObjExport() {
        std::optional<fs::path> path;
        {
            std::lock_guard lock(objExportMutex);
            path.swap(pendingObjExportPath);
        }

        if (!path.has_value()) return;

        const ObjExport::Result result = ObjExport::Export(LevelManager::CurrentLevel(), selectedSectors, *path);

        if (!result.ok) {
            spdlog::error("OBJ export failed: {}", result.error);
            ShowNotification((Get("editor.obj_export.failed") + "\n" + result.error).c_str(), true);
            return;
        }

        char message[256];
        std::snprintf(message, sizeof(message), Get("editor.obj_export.done").c_str(), result.faceCount, result.textureCount);
        ShowNotification(message);
    }

    // Export Game's first step: OpenGL or Vulkan for the exported game.
    void DrawExportRendererModal() {
        if (exportRendererPopupRequested) {
            ImGui::OpenPopup("##ExportRenderer");
            exportRendererPopupRequested = false;
        }

        if (ImGui::BeginPopupModal("##ExportRenderer", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s", Get("editor.export.renderer_question").c_str());
            ImGui::Spacing();

            if (ImGui::RadioButton(Get("editor.renderer.opengl").c_str(), gameExportRenderer == "opengl")) gameExportRenderer = "opengl";
            HoverTooltip(Get("editor.tooltip.renderer.opengl").c_str());
            if (ImGui::RadioButton(Get("editor.renderer.vulkan").c_str(), gameExportRenderer == "vulkan")) gameExportRenderer = "vulkan";
            HoverTooltip(Get("editor.tooltip.renderer.vulkan").c_str());

            ImGui::Spacing();
            ImGui::Text("%s", Get("editor.export.platforms_question").c_str());
            ImGui::Spacing();

            for (size_t i = 0; i < std::size(gameExportPlatformList); ++i) {
                const GameExportPlatform& platform = gameExportPlatformList[i];
                const bool available = GameExportPlatformAvailable(platform);

                ImGui::BeginDisabled(!available);
                bool ticked = available && gameExportPlatformTicked[i];
                if (ImGui::Checkbox(Get(platform.labelKey).c_str(), &ticked)) gameExportPlatformTicked[i] = ticked;
                ImGui::EndDisabled();

                // A disabled item doesn't count as hovered unless asked: without
                // this the reason it's greyed out never showed.
                if (!available) {
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::BeginTooltip();
                        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
                        ImGui::TextUnformatted(Get("editor.tooltip.export.platform_missing").c_str());
                        ImGui::PopTextWrapPos();
                        ImGui::EndTooltip();
                    }
                }
                else if (std::string_view(platform.id) == "macos-arm64") HoverTooltip(Get("editor.tooltip.export.platform_macos").c_str());
                else if (!platform.windows) HoverTooltip(Get("editor.tooltip.export.platform_linux").c_str());
            }

            if (gameExportHasWadArt) {
                ImGui::Spacing();
                ImGui::Checkbox(Get("editor.export.freedoom_substitute").c_str(), &gameExportFreedoom);
                HoverTooltip(Get("editor.tooltip.export.freedoom_substitute").c_str());
            }

            // Still saved in the project's settings, so it's remembered
            // between exports.
            ImGui::Spacing();
            if (ImGui::Checkbox(Get("editor.project.strip_unused").c_str(), &AssetSets::Current().stripUnusedOnExport)
                && !SaveProjectSettings())
                ShowNotification(Get("editor.project.asset_loading_failed").c_str(), /*isError=*/true);
            HoverTooltip(Get("editor.tooltip.project.strip_unused").c_str());

            if (ImGui::Checkbox(Get("editor.export.switchable_pack").c_str(), &AssetSets::Current().switchablePack)
                && !SaveProjectSettings())
                ShowNotification(Get("editor.project.asset_loading_failed").c_str(), /*isError=*/true);
            HoverTooltip(Get("editor.tooltip.export.switchable_pack").c_str());

            const bool anyPlatform = !TickedGameExportPlatforms().empty();

            ImGui::Spacing();

            ImGui::BeginDisabled(!anyPlatform);
            if (ImGui::Button(Get("editor.export.choose_folder").c_str())) {
                ImGui::CloseCurrentPopup();
                ShowGameExportDialog();
            }
            ImGui::EndDisabled();

            ImGui::SameLine();

            if (ImGui::Button(Get("common.cancel").c_str(), ImVec2(80.0f, 0.0f))) ImGui::CloseCurrentPopup();

            ImGui::EndPopup();
        }
    }

    // Starts a new editor on this project; true if it started. The current
    // one quits after.
    bool LaunchEditorAgain() {
        const fs::path projectFile = ProjectManager::GetProjectFiles();
#ifdef _WIN32
        return ProjectManager::LaunchEngine(projectFile);
#else
        const fs::path engineExe = ProjectManager::GetEngineBasePath() / "Tilky_Engine";
        const pid_t pid = fork();
        if (pid < 0) return false;
        if (pid == 0) {
            setsid();
            execl(engineExe.c_str(), engineExe.c_str(), "--project", projectFile.c_str(), static_cast<char *>(nullptr));
            _exit(127);
        }
        return true;
#endif
    }

    // Project > Switch Renderer: the editor draws with the project's renderer
    // from its next start, so it offers to restart now.
    void DrawSwitchRendererMenu() {
        if (!ImGui::BeginMenu(Get("editor.switch_renderer").c_str())) {
            HoverTooltip(Get("editor.tooltip.switch_renderer").c_str());
            return;
        }

        const std::string current = ProjectManager::GetRenderer();

        const auto item = [&](const char* value, const char* labelKey, const char* tooltipKey) {
            if (ImGui::MenuItem(Get(labelKey).c_str(), nullptr, current == value) && current != value) {
                if (ProjectManager::SetRenderer(value)) rendererRestartPopupRequested = true;
                else ShowNotification(Get("editor.notification.switch_renderer_failed").c_str(), /*isError=*/true);
            }
            HoverTooltip(Get(tooltipKey).c_str());
        };

        item("opengl", "editor.renderer.opengl", "editor.tooltip.renderer.opengl");
        item("vulkan", "editor.renderer.vulkan", "editor.tooltip.renderer.vulkan");

        // A Vulkan project the computer couldn't start Vulkan for.
        if (const IRenderer* running = RuntimeSession::GetRenderer(); running != nullptr) {
            ImGui::Separator();
            ImGui::BeginDisabled();
            ImGui::Text(Get("editor.switch_renderer.running").c_str(), running->GetName());
            ImGui::EndDisabled();
        }

        ImGui::EndMenu();
    }

    void DrawRendererRestartModal() {
        if (rendererRestartPopupRequested) {
            ImGui::OpenPopup("##RendererRestart");
            rendererRestartPopupRequested = false;
        }

        if (ImGui::BeginPopupModal("##RendererRestart", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const std::string& renderer = Get(ProjectManager::GetRenderer() == "vulkan" ? "editor.renderer.vulkan" : "editor.renderer.opengl");
            ImGui::Text(Get("editor.switch_renderer.restart_message").c_str(), renderer.c_str());

            if (hasUnsavedChanges) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.65f, 0.30f, 1.00f));
                ImGui::Text("%s", Get("editor.switch_renderer.saves_level").c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();

            if (ImGui::Button(Get("editor.switch_renderer.restart").c_str())) {
                ImGui::CloseCurrentPopup();

                // Saved first, so the new editor opens what this one had.
                if (Save(Editor::currentMap)) {
                    hasUnsavedChanges = false;
                    CancelActiveDrawing();

                    if (LaunchEditorAgain()) {
                        shutdown = true;
                        quit = true;
                    }
                    else ShowNotification(Get("editor.notification.restart_failed").c_str(), /*isError=*/true);
                }
                else ShowNotification(Get("levels.notification.save_failed_check_logs").c_str(), /*isError=*/true);
            }

            ImGui::SameLine();

            if (ImGui::Button(Get("editor.switch_renderer.later").c_str())) ImGui::CloseCurrentPopup();

            ImGui::EndPopup();
        }
    }

    // Shown when the editor is asked to close during a game export. It closes
    // by itself when the export ends, unless one of the buttons changes that.
    void DrawExportQuitModal() {
        if (exportQuitPopupRequested) {
            ImGui::OpenPopup("##ExportQuit");
            exportQuitPopupRequested = false;
        }

        if (ImGui::BeginPopupModal("##ExportQuit", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (!gameExportJob) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return;
            }

            ImGui::Text("%s", Get("editor.export.quit_message").c_str());

            if (hasUnsavedChanges) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.65f, 0.30f, 1.00f));
                ImGui::Text("%s", Get("editor.unsaved_changes_warning").c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();
            DrawGameExportBar(ImGui::GetContentRegionAvail().x);
            ImGui::Spacing();

            PushDangerStyle();
            if (ImGui::Button(Get("editor.export.cancel_and_exit").c_str())) {
                exitAfterGameExport = true;
                CancelGameExport(*gameExportJob);
            }
            PopDangerStyle();

            ImGui::SameLine();

            if (ImGui::Button(Get("editor.export.keep_working").c_str())) {
                exitAfterGameExport = false;
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    // One bar for the sounds and the texture atlas loading in the background.
    void DrawBackgroundLoadBar(const float width) {
        SoundManager::BackgroundLoadProgress sounds = SoundManager::GetBackgroundLoadProgress();
        const IRenderer* renderer = RuntimeSession::GetRenderer();
        IRenderer::BackgroundLoadProgress textures =
            renderer != nullptr ? renderer->GetBackgroundLoadProgress() : IRenderer::BackgroundLoadProgress{};

        bool soundsLoading = SoundManager::IsBackgroundLoading();
        bool texturesLoading = renderer != nullptr && renderer->IsBackgroundLoading();

        // Play's preload (once the background loads are in): the level's set.
        bool preloadScanning = false;
        if (playPreload && !soundsLoading && !texturesLoading) {
            preloadScanning = !playPreload->decoding;
            const auto [texturesDone, texturesTotal] = renderer != nullptr ? renderer->TexturePreloadProgress() : std::pair<size_t, size_t>{};
            const auto [soundsDone, soundsTotal] = SoundManager::LevelPreloadProgress();
            sounds = {!preloadScanning, soundsTotal, soundsDone};
            textures = {!preloadScanning, texturesTotal, texturesDone};
            soundsLoading = texturesLoading = true;
        }

        // Until both folders are scanned the totals aren't known; the bar
        // sits at the start rather than jumping back.
        const size_t total = sounds.total + textures.total;
        const size_t done = std::min(sounds.done + textures.done, total);
        const bool scanned = (!soundsLoading || sounds.listed) && (!texturesLoading || textures.listed);
        const float progress = scanned && total > 0 ? static_cast<float>(done) / static_cast<float>(total) : 0.0f;

        char label[64];
        std::snprintf(label, sizeof(label), Get("editor.loading.progress").c_str(), static_cast<int>(progress * 100.0f));
        ImGui::ProgressBar(progress, ImVec2(width, ImGui::GetTextLineHeightWithSpacing()), label);

        if (ImGui::BeginItemTooltip()) {
            if (soundsLoading) {
                if (sounds.listed) ImGui::Text(Get("editor.loading.sounds").c_str(), static_cast<int>(sounds.done), static_cast<int>(sounds.total));
                else ImGui::Text("%s", Get("editor.loading.sounds_scanning").c_str());
            }
            if (texturesLoading) {
                if (textures.listed) ImGui::Text(Get("editor.loading.textures").c_str(), static_cast<int>(textures.done), static_cast<int>(textures.total));
                else ImGui::Text("%s", Get("editor.loading.textures_scanning").c_str());
            }
            ImGui::TextDisabled("%s", Get("editor.loading.tooltip").c_str());
            ImGui::EndTooltip();
        }
    }

    // Save & Play pressed while sounds or textures were still loading: Play
    // starts by itself once they are in, unless cancelled.
    void DrawPlayWaitModal() {
        if (!playWhenLoaded) return;

        // The level's images and sounds decode once the background loads are in.
        if (!BackgroundLoadsPending() && !PlayPreloadPending()) {
            playWhenLoaded = false;
            playPreload.reset();
            quit = true;
            play = true;
            return;
        }

        if (!ImGui::IsPopupOpen("##PlayWaitForLoad")) ImGui::OpenPopup("##PlayWaitForLoad");

        if (ImGui::BeginPopupModal("##PlayWaitForLoad", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
            ImGui::Text("%s", Get("editor.loading.play_wait_message").c_str());
            ImGui::Spacing();
            DrawBackgroundLoadBar(std::max(ImGui::GetContentRegionAvail().x, 320.0f));
            ImGui::Spacing();

            if (ImGui::Button(Get("common.cancel").c_str())) {
                playWhenLoaded = false;
                playPreload.reset(); // what decoded stays for the next Play
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    void DrawMainMenuBar() {
        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu(Get("editor.menu.project").c_str())) {
                if (ImGui::MenuItem(Get("editor.save").c_str())) SaveLevelFromEditor();
                if (ImGui::MenuItem(Get("editor.save_and_quit").c_str())) SaveAndQuitFromEditor();
                if (gameExportJob) DrawGameExportBar(GameExportBarWidth());
                else if (ImGui::MenuItem(Get("editor.export").c_str())) {
                    // The exporter packs what's on disk: unsaved edits would be left out.
                    SaveLevelFromEditor();
                    AskGameExportRenderer();
                }
                if (ImGui::MenuItem(Get("editor.obj_export").c_str())) ShowObjExportDialog();
                HoverTooltip(Get("editor.tooltip.obj_export").c_str());

                ImGui::Separator();
                DrawSwitchRendererMenu();

                ImGui::Separator();

                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.35f, 0.30f, 1.0f));
                if (ImGui::MenuItem(Get("editor.shutdown").c_str())) shutdownConfirmOpen = true;
                ImGui::PopStyleColor();

                ImGui::EndMenu();
            }

            // Plain items, not menus: a click opens or closes the window.
            if (ImGui::MenuItem(Get("editor.project_settings").c_str(), nullptr, projectSettingsOpen))
                projectSettingsOpen = !projectSettingsOpen;

            if (ImGui::MenuItem(Get("editor.user_settings").c_str(), nullptr, userSettingsOpen))
                userSettingsOpen = !userSettingsOpen;

            // Which panels are open, and the default layout back.
            if (ImGui::BeginMenu(Get("editor.menu.window").c_str())) {
                ImGui::MenuItem(Get("editor.layout_menu.hierarchy_visible").c_str(), nullptr, &hierarchyVisible);
                ImGui::MenuItem(Get("editor.layout_menu.world_settings_visible").c_str(), nullptr, &worldSettingsVisible);
                ImGui::MenuItem(Get("editor.layout_menu.editor_panel_visible").c_str(), nullptr, &editorPanelVisible);
                ImGui::MenuItem(Get("editor.layout_menu.asset_browser_visible").c_str(), nullptr, &assetBrowserVisible);
                ImGui::MenuItem(Get("editor.ui.title").c_str(), nullptr, &uiPanelVisible);
                ImGui::MenuItem(Get("editor.layout_menu.history_visible").c_str(), nullptr, &historyVisible);
                ImGui::MenuItem(Get("editor.layout_menu.tag_explorer_visible").c_str(), nullptr, &tagExplorerVisible);
                ImGui::MenuItem(Get("editor.layout_menu.comments_visible").c_str(), nullptr, &commentsVisible);
                ImGui::MenuItem(Get("profiler.title").c_str(), nullptr, &Profiler::visible);
                HoverTooltip(Get("profiler.tooltip.menu").c_str());

                ImGui::Separator();

                if (ImGui::MenuItem(Get("editor.menu.window.reset_layout").c_str())) {
                    // The panels the default layout starts with, back open.
                    hierarchyVisible = true;
                    worldSettingsVisible = true;
                    editorPanelVisible = true;
                    assetBrowserVisible = true;
                    uiPanelVisible = true;
                    resetLayoutRequested = true;
                }
                HoverTooltip(Get("editor.tooltip.menu.window.reset_layout").c_str());

                ImGui::EndMenu();
            }

            if (ImGui::MenuItem(Get("editor.menu.engine_settings").c_str(), nullptr, engineSettingsOpen))
                engineSettingsOpen = !engineSettingsOpen;

            if (ImGui::MenuItem(Get("editor.guide").c_str(), nullptr, guideOpen))
                guideOpen = !guideOpen;

            // The Project menu is usually closed, so progress shows here too.
            if (gameExportJob) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetStyle().ItemSpacing.x);
                DrawGameExportBar(GameExportBarWidth());
            }

            if (BackgroundLoadsPending()) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetStyle().ItemSpacing.x);
                DrawBackgroundLoadBar(GameExportBarWidth());
            }

            DrawPlayControls();

            ImGui::EndMainMenuBar();
        }

        if (projectSettingsOpen) DrawProjectSettingsWindow();
        SaveMessageTemplateEdits();
        if (userSettingsOpen) DrawUserSettingsWindow();
        else if (IsUserSettingsKeySlot(keyBindBeingListened)) keyBindBeingListened = nullptr;
        // Save once when the window closes (its X or the menu toggle), not
        // every frame it is open. Quitting the editor saves as well.
        if (userSettingsWasOpen && !userSettingsOpen) SaveUserSettings();
        userSettingsWasOpen = userSettingsOpen;
        if (engineSettingsOpen) DrawEngineSettingsWindow();
        if (guideOpen) DrawGuideWindow();

        DrawShutdownConfirmModal();
        DrawExportQuitModal();
        DrawPlayWaitModal();
        DrawExportRendererModal();
        DrawRendererRestartModal();
    }

    // Bottom bar styled like the main menu bar, showing the current mode and
    // the mouse position in level coordinates. Submitted before the dockspace so it shrinks the
    // viewport's work area instead of covering docked panels.
    void DrawStatusBar() {
        constexpr ImGuiWindowFlags flags =
                ImGuiWindowFlags_NoScrollbar |
                ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_MenuBar;

        const float height = ImGui::GetFrameHeight();
        if (ImGui::BeginViewportSideBar("##MapEditorStatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, height, flags)) {
            if (ImGui::BeginMenuBar()) {
                const Vector2 mouseWorld = ScreenToWorld(MapMousePosition(), cameraPos);

                const char* modeKey = currentMode == MODE_GEOMETRY ? "mode.geometry"
                                    : currentMode == MODE_SECTOR ? "mode.sector"
                                    : "mode.entity";

                char coordinates[64];
                std::snprintf(coordinates, sizeof(coordinates), "X:%.2f Y:%.2f", mouseWorld.x, mouseWorld.y);

                std::string text = Get(modeKey) + " - " + coordinates;

                // The mouse's place on the previewed game screen instead.
                if (keyboardPanel == EditorPanel::UI) {
                    const Vector2 mouseCanvas = ScreenToUICanvas(UIMousePosition());
                    std::snprintf(coordinates, sizeof(coordinates), "X:%.0f Y:%.0f", mouseCanvas.x, mouseCanvas.y);
                    text = Get("editor.ui.title") + " - " + coordinates;
                }

                ImGui::TextUnformatted(text.c_str());

                ImGui::EndMenuBar();
            }
        }

        ImGui::End();
    }

    // =========================================================================
    //  Toolbar: square icon buttons, centred just below the menu bar
    // =========================================================================

    // One square button. Shows `icon` (a Font Awesome glyph) when the icon
    // font loaded, otherwise `fallback`; the full name and what it does go
    // in the tooltip.
    bool ToolbarButton(const char *id, const char *icon, const char *fallback, const std::string &name,
                       const std::string &tooltip, const float BUTTON_SIZE = 32.0f) {

        ImGui::PushID(id);

        if (editorIconFont != nullptr) ImGui::PushFont(editorIconFont, 0.0f);
        const bool pressed = ImGui::Button(editorIconFont != nullptr ? icon : fallback, ImVec2(BUTTON_SIZE, BUTTON_SIZE));
        if (editorIconFont != nullptr) ImGui::PopFont();

        HoverTooltip((name + "\n" + tooltip).c_str());

        ImGui::PopID();
        return pressed;
    }

    // The toolbar's buttons, in a strip along the top of the Map panel.
    void DrawToolbarButtons() {
        if (ToolbarButton("save", ICON_FA_FLOPPY_DISK, "S", Get("editor.save"), Get("editor.tooltip.save")))
            SaveLevelFromEditor();

        ImGui::SameLine();

        // The one history every panel shares; greyed out when there's nothing to do.
        ImGui::BeginDisabled(undoSteps.empty());
        if (ToolbarButton("undo", ICON_FA_ROTATE_LEFT, "<-", Get("editor.combo.undo"),
                          FormatKeyBinds(Get("editor.tooltip.toolbar.undo"))))
            UndoLastAction();
        ImGui::EndDisabled();

        ImGui::SameLine();

        ImGui::BeginDisabled(redoSteps.empty());
        if (ToolbarButton("redo", ICON_FA_ROTATE_RIGHT, "->", Get("editor.combo.redo"),
                          FormatKeyBinds(Get("editor.tooltip.toolbar.redo"))))
            RedoLastAction();
        ImGui::EndDisabled();

        ImGui::SameLine();

        PushSuccessStyle();
        const bool playPressed = ToolbarButton("save_and_play", ICON_FA_PLAY, ">", Get("editor.save_and_play"),
                                               FormatKeyBinds(Get("editor.tooltip.save_and_play")));
        PopSuccessStyle();
        if (playPressed) SaveAndPlayFromEditor();

        ImGui::SameLine();

        if (ToolbarButton("edit_ui", ICON_FA_DISPLAY, "UI", Get("editor.switch_to_ui"), FormatKeyBinds(Get("editor.tooltip.switch_to_ui"))))
            ShowUIPanel();

        ImGui::SameLine();

        // The paint selection brush, lit while on; its radius beside it.
        const bool paintWasOn = paintSelectTool;
        if (paintWasOn) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ToolbarButton("paint_select", ICON_FA_PAINTBRUSH, "PS", Get("editor.paint_select"), FormatKeyBinds(Get("editor.tooltip.paint_select"))))
            paintSelectTool = !paintSelectTool;
        if (paintWasOn) ImGui::PopStyleColor();

        if (paintSelectTool) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110.0f);
            ImGui::SliderFloat("##PaintSelectRadius", &paintSelectRadius, MIN_PAINT_SELECT_RADIUS, MAX_PAINT_SELECT_RADIUS, Get("editor.paint_select.radius").c_str());
        }

        ImGui::SameLine();

        // ---- More: what is used less often (each has a key too)
        if (ToolbarButton("more", ICON_FA_ELLIPSIS, "...", Get("editor.toolbar.more"), Get("editor.tooltip.toolbar.more")))
            ImGui::OpenPopup("##EditorToolbarMore");

        if (ImGui::BeginPopup("##EditorToolbarMore")) {
            if (ImGui::MenuItem(Get("editor.runtime_editor").c_str())) OpenRuntimeEditorFromEditor();
            HoverTooltip(Get("editor.tooltip.runtime_editor").c_str());
            ImGui::EndPopup();
        }
    }

    // A strip along the top of the Map panel, above the canvas, so the
    // windows around the panel never cover it. Not drawn any more
    // (DrawMapToolbar took its place); kept in case its buttons come back.
    [[maybe_unused]] void DrawToolbarStrip() {
        constexpr float PADDING = 4.0f;
        constexpr float BUTTON_SIZE = 32.0f;

        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float height = BUTTON_SIZE + PADDING * 2.0f;

        ImGui::GetWindowDrawList()->AddRectFilled(start, ImVec2(start.x + width, start.y + height), ImGui::GetColorU32(ImGuiCol_MenuBarBg));

        // Centred, by last frame's width.
        static float buttonsWidth = 0.0f;
        ImGui::SetCursorScreenPos(ImVec2(start.x + std::max(PADDING, (width - buttonsWidth) * 0.5f), start.y + PADDING));

        ImGui::BeginGroup();
        DrawToolbarButtons();
        ImGui::EndGroup();
        buttonsWidth = ImGui::GetItemRectSize().x;

        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + height));
    }

    // An icon button with no frame until hovered; the icon in `iconColor`.
    bool FlatIconButton(const char *id, const char *icon, const char *fallback, const std::string &tooltip,
                        const ImVec2 size, const ImVec4 iconColor) {
        ImGui::PushID(id);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, iconColor);
        if (editorIconFont != nullptr) ImGui::PushFont(editorIconFont, 0.0f);
        const bool pressed = ImGui::Button(editorIconFont != nullptr ? icon : fallback, size);
        if (editorIconFont != nullptr) ImGui::PopFont();
        ImGui::PopStyleColor(2);
        HoverTooltip(tooltip.c_str());
        ImGui::PopID();
        return pressed;
    }

    // Undo, Play and Redo in the middle of the main menu bar, Play exactly
    // centred on the window: one box split into three cells by thin lines.
    // When the menus reach past the middle (narrow window) they follow the
    // menus instead.
    void DrawPlayControls() {
        constexpr float ROUNDING = 4.0f;

        const float h = ImGui::GetFrameHeight();
        const float w = std::floor(h * 1.5f);

        const float playX = (ImGui::GetWindowWidth() - w) * 0.5f;
        const float startX = std::max(playX - w, ImGui::GetCursorPosX() + ImGui::GetStyle().ItemSpacing.x);

        ImGui::SetCursorPosX(startX);
        const ImVec2 min = ImGui::GetCursorScreenPos();

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        EditorFrames::DrawButton(drawList, ImVec2(min.x, min.y + 1.0f), ImVec2(min.x + w * 3.0f, min.y + h - 1.0f),
                                 ImGui::GetColorU32(ImGuiCol_Button), ROUNDING);
        const ImU32 line = ImGui::GetColorU32(ImGuiCol_Separator);
        for (int i = 1; i <= 2; ++i)
            drawList->AddLine(ImVec2(min.x + w * i, min.y + 5.0f), ImVec2(min.x + w * i, min.y + h - 5.0f), line);

        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ROUNDING);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));

        const ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);

        // The one history every panel shares; greyed out when there's nothing to do.
        ImGui::BeginDisabled(undoSteps.empty());
        if (FlatIconButton("menu_undo", ICON_FA_ROTATE_LEFT, "<-",
                           Get("editor.combo.undo") + "\n" + FormatKeyBinds(Get("editor.tooltip.toolbar.undo")), ImVec2(w, h), text))
            UndoLastAction();
        ImGui::EndDisabled();

        ImGui::SameLine();

        if (FlatIconButton("menu_save_and_play", ICON_FA_PLAY, ">",
                           Get("editor.save_and_play") + "\n" + FormatKeyBinds(Get("editor.tooltip.save_and_play")),
                           ImVec2(w, h), ImVec4(0.35f, 0.85f, 0.45f, 1.0f)))
            SaveAndPlayFromEditor();

        ImGui::SameLine();

        ImGui::BeginDisabled(redoSteps.empty());
        if (FlatIconButton("menu_redo", ICON_FA_ROTATE_RIGHT, "->",
                           Get("editor.combo.redo") + "\n" + FormatKeyBinds(Get("editor.tooltip.toolbar.redo")), ImVec2(w, h), text))
            RedoLastAction();
        ImGui::EndDisabled();

        ImGui::PopStyleVar(3);
    }
} // anonymous namespace

namespace MapEditorInternal {
    void DrawEditorMenuBar() {
        PollGameExport();
        DrawMainMenuBar();
        ProcessPendingGameExport();
        ProcessPendingObjExport();
        DrawExportReportPopup();
    }

    bool HoldQuitForGameExport() {
        if (!gameExportJob) return false;

        shutdown = false;
        quit = false;

        // Already asked: a second close click changes nothing.
        if (!exitAfterGameExport) {
            exitAfterGameExport = true;
            exportQuitPopupRequested = true;
        }

        return true;
    }

    void StopGameExportForExit() {
        if (!gameExportJob) return;

        CancelGameExport(*gameExportJob);
        gameExportJob->thread.join();
        gameExportJob.reset();
    }

    void SaveLevel() {
        SaveLevelFromEditor();
    }

    // Asks what to do when the window's close button is pressed: Save & Quit
    // and Shutdown do what the Project menu's items do.
    void DrawCloseRequestModal() {
        if (InputManager::WindowCloseRequested()) closeRequestOpen = true;

        if (closeRequestOpen) {
            ImGui::OpenPopup("##CloseRequest");
            closeRequestOpen = false;
        }

        if (ImGui::BeginPopupModal("##CloseRequest", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s", Get("editor.close_request").c_str());

            if (hasUnsavedChanges) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.65f, 0.30f, 1.00f));
                ImGui::Text("%s", Get("editor.unsaved_changes_warning").c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();

            if (ImGui::Button(Get("editor.save_and_quit").c_str())) {
                SaveAndQuitFromEditor();
                ImGui::CloseCurrentPopup();
            }

            ImGui::SameLine();
            PushDangerStyle();

            if (ImGui::Button(Get("editor.shutdown").c_str())) {
                ShutdownFromEditor();
                ImGui::CloseCurrentPopup();
            }

            PopDangerStyle();
            ImGui::SameLine();

            if (ImGui::Button(Get("common.cancel").c_str()) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
                ImGui::CloseCurrentPopup();

            ImGui::EndPopup();
        }
    }

    void SaveAndPlay() {
        SaveAndPlayFromEditor();
    }

    void HandleEditorShortcuts(const bool keyboardBlockedByImgui) {
        if (keyboardBlockedByImgui) return;

        if (GetComboDown(COMBO_COMMAND_PALETTE)) CommandPalette::Open();

        if (GetKeyBindDown(KEYBIND_TOGGLE_TEXTURE_VIEW))
            textureViewMode = static_cast<TextureViewMode>(
                (static_cast<int>(textureViewMode) + 1) % static_cast<int>(TextureViewMode::Count));

        if (GetKeyBindDown(KEYBIND_TOGGLE_UI_EDITOR)) ShowUIPanel();
        else if (GetKeyBindDown(KEYBIND_SAVE_AND_PLAY)) SaveAndPlayFromEditor(); // same as the toolbar's Save & Play
    }
} // namespace MapEditorInternal

namespace {

    // The ImGui ID the sector, wall, linedef and entity inspectors share, so
    // they are one window (see DrawSelectionInspectors).
    constexpr const char *MAP_INSPECTOR_WINDOW_ID = "MapInspector";

    // =========================================================================
    //  Hierarchy panel — search, type-coloured icons, counts,
    //  deferred deletion, copy-ID context menu
    // =========================================================================

    void DrawHierarchyPanel(Level &level) {
        ImGui::Begin(Get("editor.hierarchy").c_str());

        // A search could be hiding the row.
        const bool hadFocus = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        if (HandleHierarchyRenameKey(level) && !hadFocus) hierarchySearchBuf[0] = '\0';

        // Search bar
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4.0f);
        ImGui::InputText("##HierarchySearch", hierarchySearchBuf, sizeof(hierarchySearchBuf));
        HoverTooltip(Get("editor.hierarchy.tooltip.filter").c_str());

        ImGui::SameLine(0.0f, 4.0f);
        if (ClearSearchButton("ClearHierarchySearch")) hierarchySearchBuf[0] = '\0';
        HoverTooltip(Get("editor.hierarchy.tooltip.clear_filter").c_str());

        const std::string searchLower = [&] {
            std::string s = hierarchySearchBuf;
            std::ranges::transform(s, s.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return s;
        }();
        const bool filtering = !searchLower.empty();

        ImGui::Spacing();

        // Helper: case-insensitive substring match for filtering
        auto matches = [&](const std::string &label) -> bool {
            if (!filtering) return true;
            std::string lower = label;
            std::ranges::transform(lower, lower.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return lower.find(searchLower) != std::string::npos;
        };

        // Multi-selection notice. The highlighted rows already show *what*
        // is selected; this says what editing does with it, because an
        // inspector field silently writing to five sectors is the kind of
        // thing that needs saying once rather than being discovered.
        {
            const size_t sectorCount = selectedSectors.size();
            const size_t wallCount = selectedWalls.size();
            const size_t entityCount = selectedEntities.size();

            const char *plural = nullptr;
            size_t count = 0;

            if (currentMode == MODE_SECTOR && sectorCount > 1) {
                plural = "sectors";
                count = sectorCount;
            } else if (currentMode == MODE_GEOMETRY && linedefMode && selectedLinedefs.size() > 1) {
                plural = "linedefs";
                count = selectedLinedefs.size();
            } else if (currentMode == MODE_GEOMETRY && wallCount > 1) {
                plural = "walls";
                count = wallCount;
            } else if (currentMode == MODE_ENTITY && entityCount > 1) {
                plural = "entities";
                count = entityCount;
            }

            if (plural != nullptr) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.85f, 0.55f, 1.00f));
                ImGui::TextWrapped("%d %s selected - inspector edits apply to all of them.",
                                   static_cast<int>(count), plural);
                ImGui::PopStyleColor();
                ImGui::Spacing();
            }
        }

        ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, 12.0f);

        // First while the UI panel is up, else last: a level's walls would
        // keep it far out of sight.
        const bool uiFirst = uiPanelShown;
        ScrollHierarchyWhileDragging();
        if (uiFirst) DrawUIHierarchySection(matches, filtering);

        // ---- Sectors ------------------------------------------------------
        {
            OpenRenamedHierarchyList(HierarchyList::Sectors);
            const bool open = ImGui::CollapsingHeader(
                Get("editor.hierarchy.sectors").c_str(),
                ImGuiTreeNodeFlags_DefaultOpen
            );

            // Dropped on the title: nobody's child.
            std::optional<HierarchyDrop> drop;
            if (const auto dropped = HierarchyDropTarget(HierarchyList::Sectors, [&](const ID id) {
                    return CanSetHierarchyParent(level, HierarchyList::Sectors, DraggedHierarchyObjects(level, HierarchyList::Sectors, id), INVALID_ID);
                }))
                drop = {*dropped, {}};

            DrawCountBadge(static_cast<int>(level.sectors.size()));

            if (open) {
                ImGui::Indent();

                ID sectorPendingDelete = INVALID_ID;

                if (HierarchySelectionChanged(HierarchyList::Sectors, selectedSectors.empty() ? INVALID_ID : selectedSectorID))
                    UnfoldHierarchyParents(HierarchyList::Sectors, level.sectors, selectedSectorID);

                const std::vector<HierarchyRow> rows = BuildHierarchyRows(HierarchyList::Sectors, level.sectors, filtering, [](const Sector &) { return true; });
                const bool anyParent = std::ranges::any_of(rows, &HierarchyRow::hasChildren);

                for (const HierarchyRow &row: rows) {
                    const Sector &sector = level.sectors[row.index];
                    const std::string label = SectorHierarchyLabel(sector);
                    if (!matches(label)) continue;

                    ImGui::PushID(static_cast<int>(sector.id));

                    const float rowLeft = ImGui::GetCursorScreenPos().x;
                    IndentHierarchyRow(row.depth);
                    DrawHierarchyFoldArrow(HierarchyList::Sectors, sector.id, row.hasChildren, anyParent);
                    DrawHierarchyTypeIcon(ICON_FA_DRAW_POLYGON, "[S]", ImVec4(0.70f, 0.85f, 1.00f, 1.00f));

                    ImGui::SameLine(0.0f, 6.0f);

                    if (DrawHierarchyRename(level, HierarchyList::Sectors, sector.id)) {
                        ImGui::PopID();
                        continue;
                    }

                    const auto selectedIt = std::find(selectedSectors.begin(), selectedSectors.end(), sector.id);

                    const bool selected = selectedIt != selectedSectors.end();
                    if (ImGui::Selectable(label.c_str(), selected)) {
                        // One selection, and the mode stays as it is - the
                        // inspector shows the sector in any mode.
                        ClearSelectionsExcept(EventOwnerKind::SECTOR);

                        // Routed through the shared selection helpers, the
                        // same way the wall list below already is, rather
                        // than assigning selectedSectorID/selectedSectors by
                        // hand - so a hierarchy click and a canvas click
                        // leave identical state.
                        //
                        // One behaviour change falls out of this: Shift no
                        // longer needs the inspector to already be open to
                        // range-select, only a previous primary, which is
                        // what you'd expect after a Ctrl-click.
                        if (GetKeyBind(KEYBIND_RANGE_SELECT)) {
                            // The rows in between, which children under
                            // their parent put in another order than the IDs.
                            std::vector<ID> range;
                            if (!filtering) range = HierarchyRange(rows, level.sectors, selectedSectorID, sector.id);

                            ExtendSectorSelectionTo(sector.id);
                            if (!range.empty()) selectedSectors = std::move(range);
                        }
                        else if (GetKeyBind(KEYBIND_MULTI_SELECT))
                            ToggleSectorSelection(sector.id);
                        else SelectSector(sector.id);

                        // The hierarchy is the one place that opens the
                        // inspector on a plain click; the canvas does not.
                        editingSector = selectedSectorID != INVALID_ID;
                    }


                    ScrollToRevealedHierarchyRow(HierarchyList::Sectors, sector.id);

                    HierarchyRowDragSource(HierarchyDragPayload(HierarchyList::Sectors), sector.id, label, true);
                    if (const auto dropped = HierarchyRowDropTarget(HierarchyList::Sectors, rows, &row - rows.data(), rowLeft, !filtering, [&](const ID id, const ID parent) {
                            return CanHaveHierarchyParent(level, HierarchyList::Sectors, DraggedHierarchyObjects(level, HierarchyList::Sectors, id), parent);
                        }))
                        drop = dropped;

                    if (ImGui::BeginPopupContextItem()) {
                        HierarchyRenameMenuItem(HierarchyList::Sectors, sector.id, sector.name);
                        if (ImGui::MenuItem(Get("editor.delete").c_str()))
                            sectorPendingDelete = sector.id;
                        ImGui::EndPopup();
                    }

                    ImGui::PopID();
                }

                ImGui::Unindent();

                if (sectorPendingDelete != INVALID_ID) {
                    GeometrySnapshot before = CaptureGeometryUndoSnapshot();
                    DeleteSector(sectorPendingDelete);
                    PushGeometryUndoSnapshot(std::move(before), "editor.history.delete_sectors");
                    hasUnsavedChanges = true;
                }
            }

            if (drop.has_value())
                MoveHierarchyObjects(level, HierarchyList::Sectors, DraggedHierarchyObjects(level, HierarchyList::Sectors, drop->dragged), drop->place);
        }

        // ---- Walls --------------------------------------------------------
        {
            OpenRenamedHierarchyList(HierarchyList::Walls);
            const bool open = ImGui::CollapsingHeader(
                "Walls",
                ImGuiTreeNodeFlags_DefaultOpen
            );
            DrawCountBadge(static_cast<int>(level.walls.size()));

            if (open) {
                ImGui::Indent();

                ID wallPendingDelete = INVALID_ID;

                (void)HierarchySelectionChanged(HierarchyList::Walls, selectedWalls.empty() ? INVALID_ID : selectedWallID);

                std::optional<HierarchyDrop> drop;
                const std::vector<HierarchyRow> rows = FlatHierarchyRows(level.walls);

                for (const HierarchyRow &row: rows) {
                    const Wall &wall = level.walls[row.index];
                    const std::string label = WallHierarchyLabel(wall);
                    if (!matches(label)) continue;

                    ImGui::PushID(static_cast<int>(wall.id));

                    const float rowLeft = ImGui::GetCursorScreenPos().x;

                    DrawHierarchyTypeIcon(ICON_FA_GRIP_LINES_VERTICAL, "[W]", ImVec4(1.00f, 0.65f, 0.65f, 1.00f));

                    ImGui::SameLine(0.0f, 6.0f);

                    if (DrawHierarchyRename(level, HierarchyList::Walls, wall.id)) {
                        ImGui::PopID();
                        continue;
                    }

                    const auto selectedIt = std::find(selectedWalls.begin(), selectedWalls.end(), wall.id);

                    const bool selected = selectedIt != selectedWalls.end();
                    if (ImGui::Selectable(label.c_str(), selected)) {
                        // Opens the wall inspector in whatever mode is
                        // active; the rest of the selection goes.
                        ClearSelectionsExcept(EventOwnerKind::LINE);

                        // Routed through the same selection helpers the
                        // canvas uses (rather than assigning the three
                        // pieces of selection state by hand, which is what
                        // the sector and entity lists used to do) so the
                        // hierarchy can't leave the selection in a shape
                        // the canvas considers impossible - a primary wall
                        // that isn't in selectedWalls would show handles
                        // for a wall the inspector isn't editing.
                        // Shift takes the rows from the previous
                        // primary's, Ctrl toggles, a plain click replaces -
                        // and both modifier keys count, matching the canvas.
                        if (GetKeyBind(KEYBIND_RANGE_SELECT)) {
                            std::vector<ID> range;
                            if (!filtering && !selectedWalls.empty()) range = HierarchyRange(rows, level.walls, selectedWallID, wall.id);

                            ExtendWallSelectionTo(wall.id);
                            if (!range.empty()) selectedWalls = std::move(range);
                        }
                        else if (GetKeyBind(KEYBIND_MULTI_SELECT))
                            ToggleWallSelection(wall.id);
                        else SelectWall(wall.id);
                    }


                    ScrollToRevealedHierarchyRow(HierarchyList::Walls, wall.id);

                    HierarchyRowDragSource(HierarchyDragPayload(HierarchyList::Walls), wall.id, label, false);
                    if (const auto dropped = HierarchyRowDropTarget(HierarchyList::Walls, rows, &row - rows.data(), rowLeft, !filtering, [](ID, ID) { return true; }))
                        drop = dropped;

                    if (ImGui::BeginPopupContextItem()) {
                        HierarchyRenameMenuItem(HierarchyList::Walls, wall.id, wall.name);
                        if (ImGui::MenuItem(Get("editor.delete").c_str()))
                            wallPendingDelete = wall.id;
                        ImGui::EndPopup();
                    }

                    ImGui::PopID();
                }

                ImGui::Unindent();

                if (drop.has_value())
                    MoveHierarchyObjects(level, HierarchyList::Walls, DraggedHierarchyObjects(level, HierarchyList::Walls, drop->dragged), drop->place);

                if (wallPendingDelete != INVALID_ID) {
                    DeleteWall(wallPendingDelete);
                    hasUnsavedChanges = true;
                }
            }
        }

        // ---- Linedefs -----------------------------------------------------
        {
            OpenRenamedHierarchyList(HierarchyList::Linedefs);
            const bool open = ImGui::CollapsingHeader(
                "Linedefs",
                ImGuiTreeNodeFlags_DefaultOpen
            );
            DrawCountBadge(static_cast<int>(level.linedefs.size()));

            if (open) {
                ImGui::Indent();

                ID linedefPendingDelete = INVALID_ID;

                (void)HierarchySelectionChanged(HierarchyList::Linedefs, selectedLinedefs.empty() ? INVALID_ID : selectedLinedefID);

                std::optional<HierarchyDrop> drop;
                const std::vector<HierarchyRow> rows = FlatHierarchyRows(level.linedefs);

                for (const HierarchyRow &row: rows) {
                    const Linedef &linedef = level.linedefs[row.index];
                    const std::string label = LinedefHierarchyLabel(linedef);
                    if (!matches(label)) continue;

                    ImGui::PushID(static_cast<int>(linedef.id));

                    const float rowLeft = ImGui::GetCursorScreenPos().x;

                    DrawHierarchyTypeIcon(ICON_FA_GRIP_LINES_VERTICAL, "[L]", ImVec4(0.53f, 0.81f, 0.98f, 1.00f));

                    ImGui::SameLine(0.0f, 6.0f);

                    if (DrawHierarchyRename(level, HierarchyList::Linedefs, linedef.id)) {
                        ImGui::PopID();
                        continue;
                    }

                    const bool selected = std::ranges::find(selectedLinedefs, linedef.id) != selectedLinedefs.end();
                    if (ImGui::Selectable(label.c_str(), selected)) {
                        // Like a wall row: the mode stays, the rest of the
                        // selection goes, then the same selection helpers
                        // the canvas uses.
                        ClearSelectionsExcept(EventOwnerKind::LINEDEF);

                        if (GetKeyBind(KEYBIND_RANGE_SELECT)) {
                            std::vector<ID> range;
                            if (!filtering && !selectedLinedefs.empty()) range = HierarchyRange(rows, level.linedefs, selectedLinedefID, linedef.id);

                            ExtendLinedefSelectionTo(linedef.id);
                            if (!range.empty()) selectedLinedefs = std::move(range);
                        }
                        else if (GetKeyBind(KEYBIND_MULTI_SELECT))
                            ToggleLinedefSelection(linedef.id);
                        else SelectLinedef(linedef.id);
                    }


                    ScrollToRevealedHierarchyRow(HierarchyList::Linedefs, linedef.id);

                    HierarchyRowDragSource(HierarchyDragPayload(HierarchyList::Linedefs), linedef.id, label, false);
                    if (const auto dropped = HierarchyRowDropTarget(HierarchyList::Linedefs, rows, &row - rows.data(), rowLeft, !filtering, [](ID, ID) { return true; }))
                        drop = dropped;

                    if (ImGui::BeginPopupContextItem()) {
                        HierarchyRenameMenuItem(HierarchyList::Linedefs, linedef.id, linedef.name);
                        if (ImGui::MenuItem(Get("editor.delete").c_str()))
                            linedefPendingDelete = linedef.id;
                        ImGui::EndPopup();
                    }

                    ImGui::PopID();
                }

                ImGui::Unindent();

                if (drop.has_value())
                    MoveHierarchyObjects(level, HierarchyList::Linedefs, DraggedHierarchyObjects(level, HierarchyList::Linedefs, drop->dragged), drop->place);

                if (linedefPendingDelete != INVALID_ID) {
                    // Through the selection, so it is one undo step like Delete.
                    const std::vector<ID> keptSelection = selectedLinedefs;

                    selectedLinedefs = {linedefPendingDelete};
                    DeleteSelectedLinedefs();

                    for (const ID linedefID : keptSelection)
                        if (linedefID != linedefPendingDelete) selectedLinedefs.push_back(linedefID);

                    selectedLinedefID = selectedLinedefs.empty() ? INVALID_ID : selectedLinedefs.front();
                }
            }
        }

        // ---- Entities -----------------------------------------------------
        // Without the UI entities, which also live in level.entities: they
        // have a section of their own, with the UI open in the UI panel.
        {
            int count = 0;
            for (Entity &entity: level.entities)
                if (!entity.HasComponent<ComponentUITransform>()) ++count;

            OpenRenamedHierarchyList(HierarchyList::Entities);
            const bool open = ImGui::CollapsingHeader(Get("editor.hierarchy.entities").c_str(), ImGuiTreeNodeFlags_DefaultOpen);

            // Dropped on the title: nobody's child. A UI entity has a list of
            // its own to be dropped on.
            std::optional<HierarchyDrop> drop;
            if (const auto dropped = HierarchyDropTarget(HierarchyList::Entities, [&](const ID id) {
                    return !level.ui_transforms.Has(id) &&
                           CanSetHierarchyParent(level, HierarchyList::Entities, DraggedHierarchyObjects(level, HierarchyList::Entities, id), INVALID_ID);
                }))
                drop = {*dropped, {}};

            DrawCountBadge(count);

            if (open) {
                ImGui::Indent();

                ID entityPendingDelete = INVALID_ID;
                HierarchyAction pendingAction = HierarchyAction::None;
                ID pendingActionEntity = INVALID_ID;

                if (HierarchySelectionChanged(HierarchyList::Entities, selectedEntities.empty() ? INVALID_ID : selectedEntity.id))
                    UnfoldHierarchyParents(HierarchyList::Entities, level.entities, selectedEntity.id);

                const std::vector<HierarchyRow> rows = BuildHierarchyRows(HierarchyList::Entities, level.entities, filtering, [&](const Entity &entity) {
                    return !level.ui_transforms.Has(entity.id);
                });
                const bool anyParent = std::ranges::any_of(rows, &HierarchyRow::hasChildren);

                for (const HierarchyRow &row: rows) {
                    const Entity &entity = level.entities[row.index];
                    const std::string label = entity.name + "  (#" + std::to_string(entity.id) + ")";
                    if (!matches(label)) continue;

                    ImGui::PushID(static_cast<int>(entity.id));

                    const float rowLeft = ImGui::GetCursorScreenPos().x;
                    IndentHierarchyRow(row.depth);
                    DrawHierarchyFoldArrow(HierarchyList::Entities, entity.id, row.hasChildren, anyParent);
                    DrawHierarchyTypeIcon(ICON_FA_CUBE, "[E]", ImVec4(0.70f, 1.00f, 0.70f, 1.00f));

                    ImGui::SameLine(0.0f, 6.0f);

                    if (DrawHierarchyRename(level, HierarchyList::Entities, entity.id)) {
                        ImGui::PopID();
                        continue;
                    }

                    const auto selectedIt = std::find(selectedEntities.begin(), selectedEntities.end(), entity.id);

                    const bool selected = selectedIt != selectedEntities.end();

                    // Dimmed while it, or a parent, is disabled.
                    const bool dimmed = !level.IsEntityActive(entity);
                    if (dimmed) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
                    const bool clicked = ImGui::Selectable(label.c_str(), selected);
                    if (dimmed) ImGui::PopStyleColor();

                    if (clicked) {
                        ClearSelectionsExcept(EventOwnerKind::ENTITY);

                        // Same routing as the sector and wall lists above.
                        if (GetKeyBind(KEYBIND_RANGE_SELECT)) {
                            std::vector<ID> range;
                            if (!filtering && !selectedEntities.empty())
                                range = HierarchyRange(rows, level.entities, selectedEntity.id, entity.id);

                            ExtendEntitySelectionTo(entity.id);
                            if (!range.empty()) selectedEntities = std::move(range);
                        }
                        else if (GetKeyBind(KEYBIND_MULTI_SELECT))
                            ToggleEntitySelection(entity.id);
                        else SelectEntity(entity.id);

                        editingEntity = !selectedEntities.empty();
                    }

                    ScrollToRevealedHierarchyRow(HierarchyList::Entities, entity.id);

                    HierarchyRowDragSource(HierarchyDragPayload(HierarchyList::Entities), entity.id, label, true);
                    if (const auto dropped = HierarchyRowDropTarget(HierarchyList::Entities, rows, &row - rows.data(), rowLeft, !filtering, [&](const ID id, const ID parent) {
                            return !level.ui_transforms.Has(id) &&
                                   CanHaveHierarchyParent(level, HierarchyList::Entities, DraggedHierarchyObjects(level, HierarchyList::Entities, id), parent);
                        }))
                        drop = dropped;

                    // On a selected row it's about the whole selection.
                    if (ImGui::BeginPopupContextItem()) {
                        const std::vector<ID> targets = selected ? selectedEntities : std::vector<ID>{entity.id};
                        if (const HierarchyAction action = DrawHierarchyEntityMenu(level, HierarchyList::Entities, entity, targets);
                            action != HierarchyAction::None) {
                            pendingAction = action;
                            pendingActionEntity = entity.id;
                        }
                        ImGui::EndPopup();
                    }

                    ImGui::PopID();
                }

                ImGui::Unindent();

                if (pendingAction != HierarchyAction::None) {
                    const bool onSelection = std::ranges::find(selectedEntities, pendingActionEntity) != selectedEntities.end();
                    const std::vector<ID> targets = onSelection ? selectedEntities : std::vector<ID>{pendingActionEntity};

                    switch (pendingAction) {
                        case HierarchyAction::ToggleEnabled: ToggleEntitiesEnabled(level, targets, pendingActionEntity); break;
                        case HierarchyAction::Unparent: MoveHierarchyObjects(level, HierarchyList::Entities, level.TopmostEntities(targets), {}); break;
                        case HierarchyAction::Duplicate:
                            ClearSelectionsExcept(EventOwnerKind::ENTITY);
                            if (!onSelection) SelectEntity(pendingActionEntity);
                            DuplicateSelectedEntities();
                            editingEntity = !selectedEntities.empty();
                            break;
                        case HierarchyAction::Delete:
                            if (targets.size() == 1) {
                                entityPendingDelete = pendingActionEntity;
                                break;
                            }
                            // Like the Delete key, but only the entities.
                            ClearSelectionsExcept(EventOwnerKind::ENTITY);
                            DeleteSelection(level);
                            hasUnsavedChanges = true;
                            break;
                        default: break;
                    }
                }

                if (entityPendingDelete != INVALID_ID) {
                    if (editingEntity && selectedEntity.id == entityPendingDelete) {
                        editingEntity = false;
                        ResetInspectorState();
                    }
                    EntitiesSnapshot before = CaptureEntitiesSnapshot();
                    level.DestroyEntityAndChildren(entityPendingDelete); // children go with their parent
                    PushEntitiesUndo(std::move(before), "editor.history.delete_entities");
                    hasUnsavedChanges = true;
                }
            }

            if (drop.has_value())
                MoveHierarchyObjects(level, HierarchyList::Entities, DraggedHierarchyObjects(level, HierarchyList::Entities, drop->dragged), drop->place);
        }

        if (!uiFirst) DrawUIHierarchySection(matches, filtering);

        // Dots deliberately have no hierarchy section: they are internal
        // snap anchors, not user-facing objects (see EditorInternal.hpp).
        // Walls, above, are what Geometry Mode edits.

        ImGui::PopStyleVar();
        ImGui::End();
    }

    // =========================================================================
    //  Mode switcher — three inline toggle buttons
    // =========================================================================

    void DrawMode() {
        const float buttonWidth = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;

        // Geometry / Wall Edit Mode button (replaced the Dot Mode button)
        {
            const bool active = (currentMode == MODE_GEOMETRY);

            PushToggleStyle(active);

            if (ImGui::Button(Get("mode.geometry").c_str(), ImVec2(buttonWidth, 0.0f))) {
                if (currentMode != MODE_GEOMETRY) {
                    const Mode previousMode = currentMode;
                    currentMode = MODE_GEOMETRY;

                    if (previousMode == MODE_SECTOR) CancelActiveDrawing();
                }
            }

            PopToggleStyle();
        }

        ImGui::SameLine(0.0f, 4.0f);

        // Sector Mode button
        {
            const bool active = (currentMode == MODE_SECTOR);

            PushToggleStyle(active);

            if (ImGui::Button(Get("mode.sector").c_str(), ImVec2(buttonWidth, 0.0f)))
                if (currentMode != MODE_SECTOR) currentMode = MODE_SECTOR;

            PopToggleStyle();
        }

        ImGui::SameLine(0.0f, 4.0f);

        // Entity Mode button
        {
            const bool active = (currentMode == MODE_ENTITY);

            PushToggleStyle(active);

            if (ImGui::Button(Get("mode.entity").c_str(), ImVec2(buttonWidth, 0.0f))) {
                if (currentMode != MODE_ENTITY) {
                    const Mode previousMode = currentMode;
                    currentMode = MODE_ENTITY;

                    if (previousMode == MODE_SECTOR) CancelActiveDrawing();
                }
            }

            PopToggleStyle();
        }

        // In-progress sector chain reminder
        if (currentMode == MODE_SECTOR && !sectorBeingCreated.empty()) {
            const int n = static_cast<int>(sectorBeingCreated.size());
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.80f, 0.30f, 1.00f));

            const std::string placingText = (n == 1)
                                                ? Get("editor.sector_chain_placing_singular")
                                                : Get("editor.sector_chain_placing_plural");

            ImGui::Text(placingText.c_str(), n);
            HintText(Get("editor.sector_chain_hint").c_str());
            ImGui::PopStyleColor();
        }
    }

    // =========================================================================
    //  Multi-edit — fanning one inspector edit out across a selection
    // =========================================================================
    //
    // The inspectors below still edit exactly one object: the primary. What
    // changes with a multi-selection is what happens either side of the
    // draw call - the primary's editable fields are snapshotted before,
    // diffed after, and only the fields that *actually changed* are copied
    // onto the rest of the selection. Fields the user didn't touch keep
    // their per-object values, so selecting five sectors and typing a
    // ceiling height doesn't also flatten their textures to match.
    //
    // Doing it here rather than inside ImGuiDrawFunctions keeps those
    // inspectors completely unaware of multi-selection, which matters
    // because the Runtime Editor shares them.
    //
    // Deliberately NOT propagated, and why:
    //   - Sector vertices/innerLoops and wall start/end. Copying one wall's
    //     coordinates onto four others would stack them. Wall coordinate
    //     edits already go through MoveSharedEndpoint below, which is the
    //     correct shared-corner move.
    //   - Wall frontSector/backSector: per-wall topology links. Writing one
    //     wall's links onto its neighbours corrupts the map.
    //   - Sector floor count (Add/Remove Floor). Per-floor *fields* fan out,
    //     but resizing another sector's floor stack silently discards its
    //     heights and textures.
    //   - Entity name, and component add/remove.

    // Componentwise, because the vector types don't promise an operator==.
    // Exact inequality is deliberate rather than an epsilon compare: these
    // compare a value against the same value one frame later, and the only
    // thing that can have written it in between is an ImGui widget storing
    // an exact float.
    [[nodiscard]] bool ValueChanged(const Vector2 &a, const Vector2 &b) {
        return a.x != b.x || a.y != b.y;
    }

    [[nodiscard]] bool ValueChanged(const Vector3 &a, const Vector3 &b) {
        return a.x != b.x || a.y != b.y || a.z != b.z;
    }

    [[nodiscard]] bool ValueChanged(const Vector4 &a, const Vector4 &b) {
        return a.x != b.x || a.y != b.y || a.z != b.z || a.w != b.w;
    }

    // The Sky tick and its projection, each only when it was the one edited.
    bool ApplySurfaceSkyChange(const SurfaceSky &before, const SurfaceSky &after, SurfaceSky &target) {
        bool wrote = false;

        if (after.enabled != before.enabled) {
            target.enabled = after.enabled;
            wrote = true;
        }

        if (after.projection != before.projection) {
            target.projection = after.projection;
            wrote = true;
        }

        return wrote;
    }

    struct SectorEditSnapshot {
        decltype(Sector::floors) floors;
        Vector3 light{};
    };

    struct WallEditSnapshot {
        Vector4 color{};
        WallSurface top;
        WallSurface bottom;
        WallSurface middle;
        bool middleHasCollision = true;
        bool middleIgnoredByRaycast = false;
        bool upperLowerIgnoredByRaycast = false;
        CollisionFilter collisionFilter;
        bool blocksPathfinders = false;
        bool blocksSound = false;
        bool automapSecret = false;
    };

    struct EntityTransformSnapshot {
        bool valid = false;
        Vector3 position{};
        Quaternion rotation{};
        Vector3 scale{};
        HeightMode heightMode = HeightMode::FREE;
    };

    [[nodiscard]] SectorEditSnapshot CaptureSectorEditSnapshot(const Sector &sector) {
        SectorEditSnapshot snapshot;
        snapshot.floors = sector.floors;
        snapshot.light = sector.light;
        return snapshot;
    }

    bool PropagateSectorEdits(Level &level,
                              const SectorEditSnapshot &before,
                              const Sector &primary,
                              const std::vector<ID> &selection,
                              const ID primaryID) {
        if (selection.size() <= 1) return false;

        // Add/Remove Floor on the primary: per-floor fields stop fanning out
        // for this frame rather than trying to line up two different floor
        // stacks against each other. Lighting below still applies.
        const bool floorCountMatches = before.floors.size() == primary.floors.size();

        // Generic over the floor/ceiling surface type so this file never has
        // to name it - both sides are the same type, whatever Sector.hpp
        // calls it.
        const auto applySurface = [](const auto &surfaceBefore,
                                     const auto &surfaceAfter,
                                     auto &target,
                                     bool &heightWritten) {
            bool wrote = false;

            if (surfaceAfter.height != surfaceBefore.height) {
                target.height = surfaceAfter.height;
                heightWritten = true;
                wrote = true;
            }

            if (surfaceAfter.slopeDirection != surfaceBefore.slopeDirection) {
                target.slopeDirection = surfaceAfter.slopeDirection;
                wrote = true;
            }

            if (surfaceAfter.slopeStrength != surfaceBefore.slopeStrength) {
                target.slopeStrength = surfaceAfter.slopeStrength;
                wrote = true;
            }

            // Frame by frame, field by field.
            if (SurfaceTexture::ApplyChange(surfaceBefore.texture, surfaceAfter.texture, target.texture)) wrote = true;

            if (ApplySurfaceSkyChange(surfaceBefore.sky, surfaceAfter.sky, target.sky)) wrote = true;

            return wrote;
        };

        const bool lightChanged = ValueChanged(before.light, primary.light);

        bool changedAnything = false;

        for (const ID sectorID: selection) {
            if (sectorID == primaryID) continue;

            const auto it = level.sectorIDToIndex.find(sectorID);
            if (it == level.sectorIDToIndex.end()) continue;

            Sector &target = level.sectors[it->second];

            if (lightChanged) {
                target.light = primary.light;
                changedAnything = true;
            }

            if (!floorCountMatches) continue;

            // Floor N of the primary maps to floor N of the target. A sector
            // with fewer floors than the primary simply doesn't receive the
            // edits for the floors it doesn't have.
            const size_t floorCount = std::min(primary.floors.size(), target.floors.size());

            for (size_t floorIndex = 0; floorIndex < floorCount; ++floorIndex) {
                const auto &floorBefore = before.floors[floorIndex];
                const auto &floorAfter = primary.floors[floorIndex];
                auto &floorTarget = target.floors[floorIndex];

                bool heightWritten = false;

                const bool wroteFloor =
                        applySurface(floorBefore.floor, floorAfter.floor, floorTarget.floor, heightWritten);

                const bool wroteCeiling =
                        applySurface(floorBefore.ceiling, floorAfter.ceiling, floorTarget.ceiling, heightWritten);

                if (wroteFloor || wroteCeiling) changedAnything = true;

                // A height copied from a sector with a different stack can
                // land inverted (floor above its own ceiling). Push the
                // ceiling up rather than refusing the edit - refusing would
                // leave the selection half-updated with nothing on screen
                // explaining why.
                if (heightWritten && floorTarget.floor.height >= floorTarget.ceiling.height)
                    floorTarget.ceiling.height = floorTarget.floor.height + MIN_ROOM_HEIGHT;
            }
        }

        return changedAnything;
    }

    [[nodiscard]] WallEditSnapshot CaptureWallEditSnapshot(const Wall &wall) {
        WallEditSnapshot snapshot;
        snapshot.color = wall.color;
        snapshot.top = wall.top;
        snapshot.bottom = wall.bottom;
        snapshot.middle = wall.middle;
        snapshot.middleHasCollision = wall.HasFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION);
        snapshot.middleIgnoredByRaycast = wall.HasFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST);
        snapshot.upperLowerIgnoredByRaycast = wall.HasFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST);
        snapshot.collisionFilter = wall.collisionFilter;
        snapshot.blocksPathfinders = wall.HasFlag(Wall::WallFlag::BLOCKS_PATHFINDERS);
        snapshot.blocksSound = wall.HasFlag(Wall::WallFlag::BLOCKS_SOUND);
        snapshot.automapSecret = wall.IsAutomapSecret();
        return snapshot;
    }

    // Field by field, so an edit to the Top texture's offset doesn't also
    // copy the primary's texture onto every selected wall.
    bool ApplyWallSurfaceChange(const WallSurface &before, const WallSurface &after, WallSurface &target) {
        bool wrote = false;

        // Frame by frame, field by field.
        if (SurfaceTexture::ApplyChange(before.texture, after.texture, target.texture)) wrote = true;

        if (after.anchor != before.anchor) {
            target.anchor = after.anchor;
            wrote = true;
        }

        if (ApplySurfaceSkyChange(before.sky, after.sky, target.sky)) wrote = true;

        return wrote;
    }

    bool PropagateWallEdits(Level &level,
                            const WallEditSnapshot &before,
                            const Wall &primary,
                            const std::vector<ID> &selection,
                            const ID primaryID) {
        if (selection.size() <= 1) return false;

        const bool colorChanged = ValueChanged(before.color, primary.color);

        bool changedAnything = false;

        for (const ID wallID: selection) {
            if (wallID == primaryID) continue;

            const auto it = level.wallIDToIndex.find(wallID);
            if (it == level.wallIDToIndex.end()) continue;

            Wall &target = level.walls[it->second];

            if (colorChanged) {
                target.color = primary.color;
                changedAnything = true;
            }

            if (ApplyWallSurfaceChange(before.top, primary.top, target.top)) changedAnything = true;
            if (ApplyWallSurfaceChange(before.bottom, primary.bottom, target.bottom)) changedAnything = true;
            if (ApplyWallSurfaceChange(before.middle, primary.middle, target.middle)) changedAnything = true;

            if (primary.HasFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION) != before.middleHasCollision) {
                target.SetFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION, primary.HasFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION));
                changedAnything = true;
            }

            if (primary.HasFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST) != before.middleIgnoredByRaycast) {
                target.SetFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST, primary.HasFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST));
                changedAnything = true;
            }

            if (primary.HasFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST) != before.upperLowerIgnoredByRaycast) {
                target.SetFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST, primary.HasFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST));
                changedAnything = true;
            }

            // Mode and tag list each as a whole.
            if (primary.collisionFilter.mode != before.collisionFilter.mode) {
                target.collisionFilter.mode = primary.collisionFilter.mode;
                changedAnything = true;
            }

            if (primary.collisionFilter.tags != before.collisionFilter.tags) {
                target.collisionFilter.tags = primary.collisionFilter.tags;
                changedAnything = true;
            }

            if (primary.HasFlag(Wall::WallFlag::BLOCKS_PATHFINDERS) != before.blocksPathfinders) {
                target.SetFlag(Wall::WallFlag::BLOCKS_PATHFINDERS, primary.HasFlag(Wall::WallFlag::BLOCKS_PATHFINDERS));
                changedAnything = true;
            }

            if (primary.HasFlag(Wall::WallFlag::BLOCKS_SOUND) != before.blocksSound) {
                target.SetFlag(Wall::WallFlag::BLOCKS_SOUND, primary.HasFlag(Wall::WallFlag::BLOCKS_SOUND));
                changedAnything = true;
            }

            if (primary.IsAutomapSecret() != before.automapSecret) {
                target.SetAutomapBit(WALL_AUTOMAP_SECRET, primary.IsAutomapSecret());
                changedAnything = true;
            }
        }

        return changedAnything;
    }

    // Entities: ComponentTransform only for now. Every other component's
    // inspector is hand-written per type, so fanning those out means either a
    // switch that has to grow with each new component or a generic field
    // walk - and the centralised per-component field metadata added for the
    // Lua/JSON refactor is exactly the table that walk should use, which
    // would cover every component at once including ones that don't exist
    // yet.
    //
    // Position fans out as a DELTA, not an absolute: copying the primary's
    // position onto the selection would stack every selected entity on one
    // point. Rotation and scale fan out absolutely, which is what "make them
    // all face the same way / all this big" means.

    [[nodiscard]] EntityTransformSnapshot CaptureEntityTransformSnapshot(Level &level, const ID entityID) {
        EntityTransformSnapshot snapshot;

        const ComponentTransform *transform = level.transforms.Get(entityID);
        if (transform == nullptr) return snapshot;

        snapshot.valid = true;
        snapshot.position = transform->position;
        snapshot.rotation = transform->rotation;
        snapshot.scale = transform->scale;
        snapshot.heightMode = transform->heightMode;
        return snapshot;
    }

    bool PropagateEntityTransformEdits(Level &level,
                                       const EntityTransformSnapshot &before,
                                       const std::vector<ID> &selection,
                                       const ID primaryID) {
        if (!before.valid || selection.size() <= 1) return false;

        const ComponentTransform *primary = level.transforms.Get(primaryID);
        if (primary == nullptr) return false;

        const Vector3 positionDelta = {
            primary->position.x - before.position.x,
            primary->position.y - before.position.y,
            primary->position.z - before.position.z
        };

        const bool moved = positionDelta.x != 0.0f || positionDelta.y != 0.0f || positionDelta.z != 0.0f;

        // Rotation compared through Euler degrees rather than raw quaternion
        // components: the inspector round-trips it through ToEulerDegrees/
        // FromEulerDegrees anyway, so this compares the values the user
        // actually sees and typed.
        const bool rotated = ValueChanged(before.rotation.ToEulerDegrees(), primary->rotation.ToEulerDegrees());

        const bool scaled = ValueChanged(before.scale, primary->scale);

        const bool heightModeChanged = before.heightMode != primary->heightMode;

        if (!moved && !rotated && !scaled && !heightModeChanged) return false;

        // Cached before the loop, because writing through level.transforms
        // below could otherwise invalidate the pointer mid-iteration.
        const Quaternion primaryRotation = primary->rotation;
        const Vector3 primaryScale = primary->scale;
        const HeightMode primaryHeightMode = primary->heightMode;

        for (const ID entityID: selection) {
            if (entityID == primaryID) continue;

            ComponentTransform *target = level.transforms.Get(entityID);
            if (target == nullptr) continue;

            if (moved)
                target->SetPosition({
                    target->position.x + positionDelta.x,
                    target->position.y + positionDelta.y,
                    target->position.z + positionDelta.z
                });

            if (rotated) target->rotation = primaryRotation;
            if (scaled) target->scale = primaryScale;
            if (heightModeChanged) target->heightMode = primaryHeightMode;

            target->isDirty = true;
        }

        return true;
    }

    // =========================================================================
    //  Selection inspectors
    // =========================================================================

    // Fills the Editor Panel's New Sector Properties from an existing sector,
    // so the next sector drawn matches it. Only the bottom floor is copied
    // (new sectors have one), and the wall values come from the first wall
    // in level.walls that borders the sector. DrawEditorPanel() pushes these
    // into pendingSectorParams.
    void CopySectorToNewSectorProperties(const Level &level, const Sector &sector) {
        if (!sector.floors.empty()) {
            const SectorFloor &bottomFloor = sector.floors.front();

            floorHeight = bottomFloor.floor.height;
            floorColor = bottomFloor.floor.texture.FirstFrame().color;
            floorTexture = bottomFloor.floor.texture.First();

            ceilHeight = bottomFloor.ceiling.height;
            ceilColor = bottomFloor.ceiling.texture.FirstFrame().color;
            ceilTexture = bottomFloor.ceiling.texture.First();
        }

        lightValue = sector.light;

        const auto firstWall = std::ranges::find_if(level.walls, [&sector](const Wall &wall) {
            return wall.frontSector == sector.id || wall.backSector == sector.id;
        });

        if (firstWall != level.walls.end()) {
            wallTopTexture = firstWall->top.texture.First();
            wallBottomTexture = firstWall->bottom.texture.First();
            wallColor = firstWall->color;
        }

        hasUnsavedChanges = true;
        ShowNotification(Get("editor.notification.sector_properties_copied").c_str());
    }

    void DrawSelectedSectorInspector(Level &level) {
        if (!editingSector) return;

        const auto it = level.sectorIDToIndex.find(selectedSectorID);
        if (it == level.sectorIDToIndex.end()) {
            selectedSectorID = INVALID_ID;
            editingSector = false;
            return;
        }

        Sector &sector = level.sectors[it->second];

        // Snapshot before / propagate after - see the multi-edit block above.
        const bool multiEdit = selectedSectors.size() > 1;

        const SectorEditSnapshot beforeEdit =
                multiEdit ? CaptureSectorEditSnapshot(sector) : SectorEditSnapshot{};

        // Parent -> child propagation runs after multi-edit, so each edited
        // sector in the selection passes its own change on to its children.
        const auto parentsBeforeEdit = level.SnapshotParentSectorValues();

        bool copyRequested = false;
        ImGuiDrawFunctions::MakeDoorRequest makeDoorRequest;
        makeDoorRequest.teleporterAllowed = true;

        // Before the edit starts, so working the overrides out isn't an edit.
        SectorPreset::Refresh(sector);

        BeginSectorInspectorEdit(sectorInspectorEdit, sector);

        if (ImGuiDrawFunctions::DrawSectorEditor(sector, &editingSector, DRAGGABLE, &copyRequested, &makeDoorRequest,
                                                 MAP_INSPECTOR_WINDOW_ID)) {
            // Delete acts on the whole selection, the way the Delete key
            // already does.
            const std::vector<ID> sectorsToDelete =
                    selectedSectors.empty() ? std::vector<ID>{selectedSectorID} : selectedSectors;

            ClearSectorSelection();

            GeometrySnapshot before = CaptureGeometryUndoSnapshot();
            for (const ID sectorID: sectorsToDelete) DeleteSector(sectorID);
            PushGeometryUndoSnapshot(std::move(before), "editor.history.delete_sectors", static_cast<int>(sectorsToDelete.size()));

            hasUnsavedChanges = true;
            return;
        }

        // Before the propagation below, so the step also holds the rest of
        // the selection and the children as they were.
        RecordGeometryInspectorEdit(level, sectorInspectorEdit, "editor.history.edit_sectors");

        if (multiEdit && PropagateSectorEdits(level, beforeEdit, sector, selectedSectors, selectedSectorID))
            hasUnsavedChanges = true;

        level.PropagateSnapshottedSectorChanges(parentsBeforeEdit);

        if (copyRequested) CopySectorToNewSectorProperties(level, sector);

        // Its own undo step, after the inspector's edit is recorded and
        // passed on, so neither the selection nor the children get the door.
        if (makeDoorRequest.floorIndex >= 0) {
            const std::string tagName = MakeDoor(level, sector.id, makeDoorRequest.floorIndex, makeDoorRequest.lip,
                                                 makeDoorRequest.wait, &makeDoorRequest.textures);
            if (!tagName.empty()) ShowNotification((Get("sector.make_door_done") + " " + tagName).c_str(), false);
        }

        if (makeDoorRequest.liftFloorIndex >= 0) {
            const std::string tagName = MakeLift(level, sector.id, makeDoorRequest.liftFloorIndex, makeLiftSettings);
            if (!tagName.empty()) ShowNotification((Get("sector.make_lift_done") + " " + tagName).c_str(), false);
        }

        // Waits for the destination to be clicked on the map (HandleTeleporterPick).
        if (makeDoorRequest.teleporterFloorIndex >= 0) BeginTeleporterPick(sector.id, makeDoorRequest.teleporterFloorIndex);

        // Its own undo step too: most preset actions change other sectors.
        RunSectorPresetAction(level, sector.id, makeDoorRequest);
    }

    // Geometry Mode's inspector. This is the same
    // ImGuiDrawFunctions::DrawWallEditor panel Dot Mode used to open, just
    // reached from the new mode's selection - there is deliberately no
    // second wall editor.
    void DrawSelectedWallInspector(Level &level) {
        if (!editingWall) return;

        const auto it = level.wallIDToIndex.find(selectedWallID);
        if (it == level.wallIDToIndex.end()) {
            selectedWallID = INVALID_ID;
            editingWall = false;
            return;
        }

        Wall &wall = level.walls[it->second];

        // Typing a coordinate here is a geometry edit exactly like
        // dragging the wall on the canvas, so it has to go through the
        // same shared-endpoint move - otherwise editing a coordinate
        // silently tears the corner away from every other wall attached
        // to it - and trigger the same topology rebuild.
        const Vector2 startBeforeEdit = wall.start;
        const Vector2 endBeforeEdit = wall.end;

        // Appearance/texture fields fan out across the selection; the
        // coordinates just above do not, because they go through the
        // shared-endpoint move below instead.
        const bool multiEdit = selectedWalls.size() > 1;

        const WallEditSnapshot appearanceBeforeEdit =
                multiEdit ? CaptureWallEditSnapshot(wall) : WallEditSnapshot{};

        BeginWallInspectorEdit(wallInspectorEdit, wall);

        ID openSectorRequest = INVALID_ID;
        ImGuiDrawFunctions::GatewayRequest gatewayRequest;

        const bool deleteRequested =
                ImGuiDrawFunctions::DrawWallEditor(wall, &editingWall, DRAGGABLE, MAP_INSPECTOR_WINDOW_ID, &openSectorRequest,
                                                   &gatewayRequest);

        if (deleteRequested) {
            // DeleteSelectedWalls already handles the whole selection as one
            // undoable operation with a single topology rebuild, which is
            // exactly what a multi-selection wants - and it falls back to
            // the single primary when only one wall is selected.
            DeleteSelectedWalls();
            hasUnsavedChanges = true;
            return;
        }

        const Vector2 startAfterEdit = wall.start;
        const Vector2 endAfterEdit = wall.end;

        const bool startMoved = !SamePoint(startBeforeEdit, startAfterEdit);
        const bool endMoved = !SamePoint(endBeforeEdit, endAfterEdit);

        // Before the propagation and the shared-endpoint move below, so the
        // step also holds the rest of the selection and every wall joined to
        // a moved corner as they were.
        RecordGeometryInspectorEdit(level, wallInspectorEdit,
                                    startMoved || endMoved ? "editor.history.edit_wall_points" : "editor.history.edit_walls");

        // Its own undo step: two-way changes the target wall too. `wall` is
        // still this wall - nothing above added or removed walls.
        const ID gatewayWallID = wall.id;
        if (gatewayRequest.set) SetGatewayLink(level, gatewayWallID, gatewayRequest.target, gatewayRequest.twoWay);

        if (multiEdit &&
            PropagateWallEdits(level, appearanceBeforeEdit, wall, selectedWalls, selectedWallID))
            hasUnsavedChanges = true;

        if (startMoved || endMoved) {
            // Put the edited endpoints back first, so MoveSharedEndpoint
            // sees this wall in the same state as everything else joined
            // to that corner. Then move them all together.
            wall.start = startBeforeEdit;
            wall.end = endBeforeEdit;

            if (startMoved) MoveSharedEndpoint(startBeforeEdit, startAfterEdit);
            if (endMoved) MoveSharedEndpoint(endBeforeEdit, endAfterEdit);

            wallGeometryDirtyFromInspector = true;
            hasUnsavedChanges = true;
        }

        if (wallGeometryDirtyFromInspector && !ImGui::IsAnyItemActive()) {
            wallGeometryDirtyFromInspector = false;

            // A coordinate edit moves points, it doesn't change which
            // faces exist - so the sectors MoveSharedEndpoint already
            // moved are kept as they are rather than re-derived.
            RebuildGeometryAfterMove();
        }

        // Last, so the wall's own edit above is already recorded. Same
        // selection a right-click on the sector gives.
        if (openSectorRequest != INVALID_ID && level.sectorIDToIndex.contains(openSectorRequest)) {
            ClearSelectionsExcept(EventOwnerKind::SECTOR);
            SelectSector(openSectorRequest);
            editingSector = true;
        }
    }

    void DrawSelectedEntityInspector(Level &level) {
        if (!editingEntity) return;

        // A canvas drag keeps the inspector on the entity it was showing
        // before the press, so the dragged entity can be dropped onto one of
        // its script fields - see GetCanvasDragPinnedEntity.
        const ID pinnedID = GetCanvasDragPinnedEntity();
        const bool pinnedByCanvasDrag = pinnedID != INVALID_ID;

        Entity *entityPtr = FindEntityById(level, pinnedByCanvasDrag ? pinnedID : selectedEntity.id);
        if (!entityPtr) {
            editingEntity = false;
            ResetInspectorState();
            return;
        }

        Entity &entity = *entityPtr;

        // Transform edits fan out across the selection: position as a delta,
        // rotation and scale absolutely. Captured here and propagated after
        // the component editor below, because that is where the transform
        // fields actually live. Not while pinned: the inspected entity is
        // then not the primary of selectedEntities.
        const bool multiEdit = selectedEntities.size() > 1 && !pinnedByCanvasDrag;

        const EntityTransformSnapshot transformBeforeEdit =
                multiEdit ? CaptureEntityTransformSnapshot(level, entity.id) : EntityTransformSnapshot{};

        {
            using WallSnapStatus = ImGuiDrawFunctions::EntityInspectorState::WallSnapStatus;

            const WallSnap::Snap* snap = WallSnap::Find(entity.id);
            entityInspectorState.wallSnapStatus = WallSnap::IsPicking() ? WallSnapStatus::Picking
                                                : snap != nullptr ? WallSnapStatus::Snapped
                                                : WallSnapStatus::Off;
            if (snap != nullptr) entityInspectorState.wallSnapGap = snap->gap;

            const ComponentTransform* transform = level.transforms.Get(entity.id);
            entityInspectorState.snapToFloorOn = MapQueries::FloorSnapOn(level, entity.id);
            entityInspectorState.snapToFloorBlocked = transform != nullptr && transform->heightMode != HeightMode::FREE;
        }

        BeginInspectorEdit(level, entityInspectorEdit, entity.id);

        // The shared inspector window (see DrawSelectionInspectors).
        // The editor's one Inspector panel, which always stays open.
        entityInspectorState.windowTitle = Get("editor.inspector") + "###" + MAP_INSPECTOR_WINDOW_ID;
        entityInspectorState.closeButton = false;
        // A particle emitter's Play/Stop preview plays in the 3D view.
        entityInspectorState.allowParticlePreview = RuntimeSession::EditorViewRunning();

        const bool deleteRequested =
                ImGuiDrawFunctions::DrawEntityEditor(entity, entityInspectorState, &editingEntity, DRAGGABLE);

        if (deleteRequested) {
            const std::vector<ID> entitiesToDelete =
                    selectedEntities.empty() ? std::vector<ID>{entity.id} : selectedEntities;

            ClearEntitySelection();
            ResetInspectorState();

            EntitiesSnapshot before = CaptureEntitiesSnapshot();
            for (const ID entityID: entitiesToDelete) level.DestroyEntityAndChildren(entityID); // children go with their parent
            PushEntitiesUndo(std::move(before), "editor.history.delete_entities", static_cast<int>(entitiesToDelete.size()));

            hasUnsavedChanges = true;
            return;
        }

        if (!editingEntity) {
            RecordInspectorEdit(level, entityInspectorEdit);
            ResetInspectorState();
            return;
        }

        // Before the propagation below, so the step also holds the rest of
        // the selection as it was.
        RecordInspectorEdit(level, entityInspectorEdit, multiEdit ? selectedEntities : std::vector<ID>{});

        // `entity` may be gone after this: anything else waits a frame.
        if (RunPrefabActionWithUndo()) {
            hasUnsavedChanges = true;
            return;
        }

        if (multiEdit &&
            PropagateEntityTransformEdits(level, transformBeforeEdit, selectedEntities, entity.id))
            hasUnsavedChanges = true;

        // After the propagation above, which would otherwise pass the
        // primary's snap on to the others as a move.
        // Snap to Floor toggles: the selection all takes the primary's new
        // state. Turning it on snaps them now; one undo step puts back both
        // the toggles and where they were.
        if (entityInspectorState.snapToFloorRequested) {
            entityInspectorState.snapToFloorRequested = false;

            ToggleEntitySnapToFloor(level, multiEdit ? selectedEntities : std::vector<ID>{entity.id}, entity.id);
        }

        if (entityInspectorState.centreInSectorRequested) {
            entityInspectorState.centreInSectorRequested = false;

            EntityTransformUndo before;
            int centred = 0;

            for (const ID entityID : multiEdit ? selectedEntities : std::vector<ID>{entity.id}) {
                ComponentTransform* transform = level.transforms.Get(entityID);
                if (transform == nullptr) continue;

                const Vector3 position = transform->position;
                if (!MapQueries::CentreInSector(level, *transform)) continue;

                before.positions.emplace_back(entityID, position);
                ++centred;
            }

            if (centred > 0) {
                PushEntityPositionsUndo(std::move(before), "editor.history.centre_in_sector", centred);
                hasUnsavedChanges = true;
            }
        }

        const std::vector<ID> wallSnapTargets = multiEdit ? selectedEntities : std::vector<ID>{entity.id};

        if (entityInspectorState.wallSnapButtonRequested) {
            entityInspectorState.wallSnapButtonRequested = false;

            using WallSnapStatus = ImGuiDrawFunctions::EntityInspectorState::WallSnapStatus;

            switch (entityInspectorState.wallSnapStatus) {
                case WallSnapStatus::Off:
                    objectPick.reset(); // one pick at a time
                    WallSnap::BeginPicking(wallSnapTargets, entity.id);
                    break;
                case WallSnapStatus::Picking: WallSnap::CancelPicking(); break;
                case WallSnapStatus::Snapped: DisableWallSnapsWithUndo(wallSnapTargets); break;
            }
        }

        if (entityInspectorState.switchSidesRequested) {
            entityInspectorState.switchSidesRequested = false;

            UndoStep step;
            step.kind = UNDO_ENTITIES;
            step.labelKey = "editor.history.switch_wall_side";
            step.entities = CaptureEntitiesSnapshot();
            step.wallSnaps = WallSnap::All();

            step.count = WallSnap::SwitchSides(level, wallSnapTargets);

            if (step.count > 0) {
                PushUndoStep(std::move(step));
                hasUnsavedChanges = true;
            }
        }

        if (entityInspectorState.wallSnapGapChanged) {
            entityInspectorState.wallSnapGapChanged = false;

            SetWallSnapGapWithUndo(level, wallSnapTargets, entityInspectorState.wallSnapGap);
        }
    }

    void DrawSelectedLinedefInspector(Level &level) {
        if (!editingLinedef) return;

        Linedef *linedef = level.GetLinedef(selectedLinedefID);
        if (linedef == nullptr) {
            selectedLinedefID = INVALID_ID;
            editingLinedef = false;
            return;
        }

        BeginLinedefInspectorEdit(linedefInspectorEdit, *linedef);

        const Vector2 startBeforeEdit = linedef->start;
        const Vector2 endBeforeEdit = linedef->end;

        if (ImGuiDrawFunctions::DrawLinedefEditor(*linedef, &editingLinedef, DRAGGABLE, MAP_INSPECTOR_WINDOW_ID)) {
            DeleteSelectedLinedefs();
            return;
        }

        const bool pointsMoved = !SamePoint(startBeforeEdit, linedef->start) || !SamePoint(endBeforeEdit, linedef->end);

        RecordLinedefInspectorEdit(level, linedefInspectorEdit,
                                   pointsMoved ? "editor.history.edit_linedef_points" : "editor.history.edit_linedefs");
    }

    // One inspector, Unity style: whatever was opened last is shown, in any
    // mode. Plenty of places open an inspector (right click, the hierarchy,
    // paint select, undo, ...), so rather than each of them closing the
    // others, a flag that turned on since last frame wins here and the rest
    // are switched off.
    void DrawSelectionInspectors(Level &level) {
        enum InspectorKind { INSPECT_NONE, INSPECT_SECTOR, INSPECT_ENTITY, INSPECT_WALL, INSPECT_LINEDEF, INSPECT_UI };

        static InspectorKind shown = INSPECT_NONE;
        static bool wasOpen[6] = {};

        // A selected UI entity is always inspected, so its flag is its
        // selection. UI and the level's own objects are never selected
        // together: picking one drops the other.
        static ID inspectedUIEntity = INVALID_ID;

        if (selectedUIEntityID != INVALID_ID && selectedUIEntityID != inspectedUIEntity) {
            wasOpen[INSPECT_UI] = false; // just picked: the one to show

            ClearWallSelection();
            ClearSectorSelection();
            ClearLinedefSelection();
            ClearEntitySelection();
        }
        else if (!selectedWalls.empty() || !selectedSectors.empty() || !selectedLinedefs.empty() || !selectedEntities.empty())
            SelectUIEntity(INVALID_ID);

        bool editingUI = selectedUIEntityID != INVALID_ID;

        bool *const flags[6] = {nullptr, &editingSector, &editingEntity, &editingWall, &editingLinedef, &editingUI};

        // Docked as a tab beside other panels, a newly opened inspector is
        // the tab shown, as it was a window of its own on top before (a few
        // frames' tries: its tab exists once the dock node updated).
        static int selectTabTries = 0;

        for (int kind = INSPECT_SECTOR; kind <= INSPECT_UI; ++kind)
            if (*flags[kind] && !wasOpen[kind]) {
                shown = static_cast<InspectorKind>(kind);
                selectTabTries = 3;
            }

        if (selectTabTries > 0) {
            --selectTabTries;

            if (ImGuiWindow* inspector = ImGui::FindWindowByID(ImHashStr((std::string("###") + MAP_INSPECTOR_WINDOW_ID).c_str()));
                inspector != nullptr && inspector->DockNode != nullptr && inspector->DockNode->TabBar != nullptr) {
                inspector->DockNode->TabBar->NextSelectedTabId = inspector->TabId;
                selectTabTries = 0;
            }
        }

        // The shown one was closed: fall back to any still open.
        if (shown == INSPECT_NONE || !*flags[shown]) {
            shown = INSPECT_NONE;

            for (int kind = INSPECT_SECTOR; kind <= INSPECT_UI; ++kind)
                if (*flags[kind]) {
                    shown = static_cast<InspectorKind>(kind);
                    break;
                }
        }

        for (int kind = INSPECT_SECTOR; kind <= INSPECT_UI; ++kind)
            if (kind != shown) *flags[kind] = false;

        if (!editingUI) SelectUIEntity(INVALID_ID);

        switch (shown) {
            case INSPECT_SECTOR: DrawSelectedSectorInspector(level); break;
            case INSPECT_ENTITY: DrawSelectedEntityInspector(level); break;
            case INSPECT_WALL: DrawSelectedWallInspector(level); break;
            case INSPECT_LINEDEF: DrawSelectedLinedefInspector(level); break;
            case INSPECT_UI:
                DrawUISelectionInspector(Get("editor.inspector") + "###" + MAP_INSPECTOR_WINDOW_ID);
                editingUI = selectedUIEntityID != INVALID_ID;
                break;
            default: break;
        }

        // Unity style, the panel always stays open: with nothing to show (or
        // what it showed just went away), it says how to fill it.
        if (!editingSector && !editingEntity && !editingWall && !editingLinedef && !editingUI) {
            ImGui::SetNextWindowSize(ImVec2(320.0f, 0.0f), ImGuiCond_FirstUseEver);
            if (ImGui::Begin((Get("editor.inspector") + "###" + MAP_INSPECTOR_WINDOW_ID).c_str(), nullptr,
                             ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoCollapse)) {
                ImGui::Spacing();
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextDisabled("%s", Get("editor.inspector.empty").c_str());
                ImGui::PopTextWrapPos();
            }
            ImGui::End();
        }

        for (int kind = INSPECT_SECTOR; kind <= INSPECT_UI; ++kind) wasOpen[kind] = *flags[kind];
        inspectedUIEntity = selectedUIEntityID;
    }

    // =========================================================================
    //  Asset Browser panel — project asset file explorer, locked to the
    //  project's Assets folder. See AssetBrowser.{hpp,cpp} for the scanning /
    //  drawing implementation; this just hosts it in its own dockable window.
    // =========================================================================

    void DrawAssetBrowserPanel() {
        // First-frame init: the project is guaranteed to be loaded by the
        // time DrawEditorUI() runs, so this is the safe place to root the
        // browser rather than wiring it through Editor::Start().
        if (!assetBrowserInitialized) {
            assetBrowser.SetRootDirectory(ProjectManager::GetAssetsPath());
            assetBrowserInitialized = true;
        }

        // Every frame, not in the one-time init: the editor's ImGui context
        // (and its fonts) is rebuilt after each play session, and the browser
        // outlives it, so a pointer kept from the first frame dangles.
        assetBrowser.SetIconFont(editorIconFont);

        ImGui::Begin(Get("editor.asset_browser").c_str());

        // Opens the folder the browser is showing, not always Assets.
        if (ImGui::Button(Get("editor.asset_browser.open_explorer").c_str())) {
            const std::filesystem::path& shown = assetBrowser.ShownDirectory();
            const std::filesystem::path folder = shown.empty() ? ProjectManager::GetAssetsPath() : shown;
            const std::u8string utf8 = folder.u8string(); // SDL takes UTF-8
            if (!SDL_OpenURL(reinterpret_cast<const char*>(utf8.c_str()))) spdlog::error("Failed to open file explorer");
        }

        ImGui::SameLine();

        if (ImGui::Button(Get("editor.asset_browser.refresh").c_str())) assetBrowser.Refresh();
        HoverTooltip(Get("editor.tooltip.asset_browser_refresh").c_str());

        ImGui::SameLine();
        if (const std::size_t selected = assetBrowser.SelectedCount(); selected > 1) {
            std::string count = Get("editor.asset_browser.selected_count");
            if (const std::size_t at = count.find("%s"); at != std::string::npos) count.replace(at, 2, std::to_string(selected));
            ImGui::TextUnformatted(count.c_str());
        }
        else ImGui::TextDisabled("%s", Get("editor.asset_browser.select_hint").c_str());

        // Pin button, then the tile size slider at the far right (like Unity's).
        ImGui::SameLine();
        assetBrowser.DrawPinFolderButton(AssetBrowser::TileSizeSliderWidth() + ImGui::GetStyle().ItemSpacing.x);
        ImGui::SameLine();
        assetBrowser.DrawTileSizeSlider();

        ImGui::Spacing();

        // Alt+click: the selection as the panel with the keys shows it - the
        // 3D view's picked floors or ceilings, the map's whole sectors.
        assetBrowser.Draw(&GetPreviewTextureID, [](const AssetKind kind, const std::string& reference) {
            if (kind == AssetKind::Texture && keyboardPanel == EditorPanel::Scene && RuntimeSession::EditorViewRunning())
                return RuntimeEditor::AssignTextureToSelection(reference);
            return AssignAssetToCanvasSelection(kind, reference);
        });

        ImGui::End();

        assetBrowser.DrawTextEditorWindow(scriptEditorFont);
        assetBrowser.DrawFlipbookEditorWindows();
        assetBrowser.DrawPrefabEditorWindows();
        ImGuiDrawFunctions::DrawSectorPresetEditor();
    }
} // anonymous namespace

// =============================================================================
//  MapEditorInternal — public interface
// =============================================================================

namespace MapEditorInternal {
    void MarkUnsavedChanges() {
        // Edits to a UI layout make the layout unsaved, not the level
        // (UILayouts::IsDirty).
        if (UILayouts::IdOf(&LevelManager::CurrentLevel()) != 0) return;
        hasUnsavedChanges = true;
    }

    using namespace Localisation;

    // Shared Asset Browser instance - defined here (not in the anonymous
    // namespace above) so ImGuiDrawFunctions.cpp can reach it too, via the
    // extern declaration in EditorInternal.hpp.
    AssetBrowser assetBrowser;
    bool assetBrowserInitialized = false;

    const EditorTextureCache::Texture *GetEditorTexture(const std::string &textureFileName) {
        if (textureFileName.empty()) {
            return nullptr;
        }

        return EditorTextureCache::Get(textureFileName);
    }

    // Null in the map editor; set by RuntimeEditor::Start(). See EditorInternal.hpp.
    ImTextureID (*previewTextureProvider)(const std::string &textureFileName) = nullptr;

    // Where a texture name becomes an ImTextureID for the inspector widgets.
    ImTextureID GetPreviewTextureID(const std::string &textureFileName) {
        if (textureFileName.empty()) return ImTextureID{};

        // Model pictures are only made by the editor's texture cache.
        if (previewTextureProvider != nullptr && !EditorTextureCache::IsModelPreviewName(textureFileName))
            return previewTextureProvider(textureFileName);

        const EditorTextureCache::Texture *texture = GetEditorTexture(textureFileName);

        return texture != nullptr ? texture->imguiID : ImTextureID{};
    }

    void DrawTextureThumbnailBox(const std::string &textureFileName, const float size) {
        const ImTextureID texture = GetPreviewTextureID(textureFileName);

        if (texture != ImTextureID{}) {
            ImGui::Image(texture, ImVec2(size, size));
            return;
        }

        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(size, size));

        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(
            cursor,
            ImVec2(cursor.x + size, cursor.y + size),
            IM_COL32(90, 90, 90, 255)
        );
        dl->AddRect(
            cursor,
            ImVec2(cursor.x + size, cursor.y + size),
            IM_COL32(150, 150, 150, 255)
        );

        const char *text = textureFileName.empty() ? "-" : "?";
        const ImVec2 textSize = ImGui::CalcTextSize(text);
        dl->AddText(
            ImVec2(
                cursor.x + (size - textSize.x) * 0.5f,
                cursor.y + (size - textSize.y) * 0.5f
            ),
            IM_COL32(220, 220, 220, 255),
            text
        );
    }

    void DrawTextureThumbnailRow(const std::string &textureFileName) {
        constexpr float thumb = 32.0f;

        DrawTextureThumbnailBox(textureFileName, thumb);

        ImGui::SameLine(0.0f, 8.0f);
        ImGui::SetCursorPosY(
            ImGui::GetCursorPosY() +
            (thumb - ImGui::GetTextLineHeight()) * 0.5f
        );

        if (textureFileName.empty()) {
            ImGui::TextDisabled("%s", Get("editor.none").c_str());
            return;
        }

        ImGui::TextUnformatted(textureFileName.c_str());
    }

    // Attaches a drag-drop target AND a click-to-assign consumer (for the
    // Asset Browser's double-click-then-click workflow) to the item drawn
    // IMMEDIATELY before this call. Returns true if `value` was assigned.
    static bool AcceptAssetDropOrClick(std::string &value, const AssetKind kind) {
        bool changed = false;

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *payload =
                    ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(kind))) {
                const std::string droppedAbsolutePath(static_cast<const char *>(payload->Data));
                value = AssetBrowser::ToAssetReference(droppedAbsolutePath, kind);
                changed = true;
            }
            ImGui::EndDragDropTarget();
        }

        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            std::filesystem::path confirmedPath;
            if (assetBrowser.ConsumePendingConfirmedSelection(kind, confirmedPath)) {
                value = AssetBrowser::ToAssetReference(confirmedPath, kind);
                changed = true;
            } else if (!value.empty() && assetBrowserInitialized &&
                       assetBrowser.RevealAsset(AssetBrowser::FromAssetReference(value, kind))) {
                // No pick waiting to be assigned: show where the field's asset lives.
                assetBrowserVisible = true;
                ImGui::SetWindowFocus(Get("editor.asset_browser").c_str());
            }
        }

        return changed;
    }

    bool DrawTextureThumbnailField(std::string &value, const float previewSize, const char *tooltip,
                                   const std::function<void()> &drawButtons) {
        bool changed = false;

        ImGui::PushID("ThumbnailField");
        ImGui::BeginGroup();

        const float size = std::min(previewSize, ImGui::GetContentRegionAvail().x);
        const ImVec2 cursor = ImGui::GetCursorScreenPos();

        if (const ImTextureID preview = GetPreviewTextureID(value); preview != ImTextureID{}) ImGui::Image(preview, ImVec2(size, size));
        else {
            ImGui::Dummy(ImVec2(size, size));
            ImDrawList *dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(cursor, ImVec2(cursor.x + size, cursor.y + size), ImGui::GetColorU32(ImGuiCol_FrameBg), 2.0f);
            dl->AddRect(cursor, ImVec2(cursor.x + size, cursor.y + size), ImGui::GetColorU32(ImGuiCol_Border), 2.0f);
        }

        changed |= AcceptAssetDropOrClick(value, AssetKind::Texture);
        HoverTooltip(tooltip != nullptr ? (Get("editor.asset_field.tooltip") + "\n" + tooltip).c_str() : Get("editor.asset_field.tooltip").c_str());

        // Beside the thumbnail; under it once that leaves too little room.
        if (ImGui::GetContentRegionAvail().x - size > 70.0f) ImGui::SameLine();
        ImGui::BeginGroup();

        // The file name, cut to the space left; its folder is in the tooltip.
        const std::string name = value.empty() ? Get("editor.none") : std::filesystem::path(value).filename().string();
        const ImVec2 textPos = ImGui::GetCursorScreenPos();
        const float textWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x);

        ImGui::Dummy(ImVec2(textWidth, ImGui::GetTextLineHeight()));
        if (value.empty()) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), textPos, ImVec2(textPos.x + textWidth, textPos.y + ImGui::GetTextLineHeight()),
                                  textPos.x + textWidth, name.c_str(), nullptr, nullptr);
        if (value.empty()) ImGui::PopStyleColor();
        else HoverTooltip(value.c_str());

        if (!value.empty()) {
            // The image's size in pixels. The line is kept while it loads, so
            // the buttons don't jump.
            const EditorTextureCache::Texture *texture = GetEditorTexture(value);
            if (texture != nullptr) ImGui::TextDisabled("%d x %d", texture->width, texture->height);
            else ImGui::TextUnformatted("");

            if (ImGui::SmallButton(Get("editor.asset_field.clear").c_str())) {
                value.clear();
                changed = true;
            }
            if (drawButtons) ImGui::SameLine();
        }
        if (drawButtons) drawButtons();

        ImGui::EndGroup();
        ImGui::EndGroup();
        ImGui::PopID();

        return changed;
    }

    bool DrawAssetField(const char *label, std::string &value, const AssetKind kind, const float previewSize) {
        bool changed = false;

        ImGui::PushID(label);
        ImGui::BeginGroup();

        if (previewSize > 0.0f && (kind == AssetKind::Texture || kind == AssetKind::Model)) {
            const ImTextureID preview = kind == AssetKind::Texture ? GetPreviewTextureID(value) : ImTextureID{};
            const ImVec2 cursor = ImGui::GetCursorScreenPos();

            if (preview != ImTextureID{}) ImGui::Image(preview, ImVec2(previewSize, previewSize));
            else {
                ImGui::Dummy(ImVec2(previewSize, previewSize));
                ImDrawList *dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(cursor, ImVec2(cursor.x + previewSize, cursor.y + previewSize),
                                  IM_COL32(35, 35, 40, 255));
                dl->AddRect(cursor, ImVec2(cursor.x + previewSize, cursor.y + previewSize), IM_COL32(90, 90, 100, 255));

                // Models are never rendered into a preview: the box names the file type, same as the asset browser.
                if (kind == AssetKind::Model && !value.empty()) {
                    std::string extension = std::filesystem::path(value).extension().string();
                    std::ranges::transform(extension, extension.begin(), [](const unsigned char ch) {
                        return static_cast<char>(std::tolower(ch));
                    });

                    const ImVec2 textSize = ImGui::CalcTextSize(extension.c_str());
                    dl->AddText(
                        ImVec2(cursor.x + (previewSize - textSize.x) * 0.5f, cursor.y + (previewSize - textSize.y) * 0.5f),
                        IM_COL32(220, 220, 220, 255),
                        extension.c_str()
                    );
                }
            }

            changed |= AcceptAssetDropOrClick(value, kind);
            HoverTooltip(Get("editor.asset_field.tooltip").c_str());

            if (label != nullptr && label[0] != '\0') {
                const ImVec2 labelSize = ImGui::CalcTextSize(label);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (previewSize - labelSize.x) * 0.5f));
                ImGui::TextDisabled("%s", label);
            }

            if (!value.empty() && ImGui::SmallButton(Get("editor.asset_field.clear").c_str())) {
                value.clear();
                changed = true;
            }
        } else {
            // With a label, a row of its own filling the width; without one,
            // a fixed width, as callers put more after it.
            float fieldWidth = 180.0f;
            if (label != nullptr && label[0] != '\0') {
                ImGuiDrawFunctions::RowLabel(label);
                fieldWidth = ImGui::GetContentRegionAvail().x;
                if (!value.empty())
                    fieldWidth -= ImGui::CalcTextSize(Get("editor.asset_field.clear").c_str()).x +
                                  ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x;
            }

            char buf[160];
            snprintf(buf, sizeof(buf), "%s", value.empty() ? "(none)" : value.c_str());
            ImGui::SetNextItemWidth(std::max(60.0f, fieldWidth));
            ImGui::InputText("##value", buf, sizeof(buf), ImGuiInputTextFlags_ReadOnly);

            changed |= AcceptAssetDropOrClick(value, kind);
            HoverTooltip(Get("editor.asset_field.tooltip").c_str());

            if (!value.empty()) {
                ImGui::SameLine();
                if (ImGui::SmallButton(Get("editor.asset_field.clear").c_str())) {
                    value.clear();
                    changed = true;
                }
            }
        }

        ImGui::EndGroup();
        ImGui::PopID();

        return changed;
    }

    void HandleAssetBrowserFileDrop(const SDL_WindowID windowID, const float x, const float y, const char *filePath) {
        if (filePath == nullptr || window == nullptr) return;
        if (windowID != SDL_GetWindowID(window)) return;
        if (!assetBrowser.IsScreenPointInside(x, y)) return;

        const std::filesystem::path source(filePath);

        if (assetBrowser.ImportExternalFile(source))
            ShowNotification((Get("editor.asset_browser.notification.imported") + source.filename().string()).c_str());
    }

    void ChangeMode() {
        const Mode previousMode = currentMode;
        currentMode = static_cast<Mode>((currentMode + 1) % MODE_COUNT);

        if (previousMode == MODE_SECTOR) CancelActiveDrawing();
    }

    void QueueLevelLoad(const std::string &levelName) {
        pendingLevelToLoad = levelName;
        spdlog::info("Queued level load: {}", levelName);
    }

    bool ProcessPendingLevelLoad() {
        if (!pendingLevelToLoad.has_value()) return false;

        const std::string levelToLoad = *pendingLevelToLoad;
        pendingLevelToLoad.reset();

        ResetInspectorState();

        editingSector = false;
        selectedSectorID = INVALID_ID;
        editingEntity = false;

        // Was a bare sectorBeingCreated.clear() - now goes through
        // CancelActiveDrawing() so a Rectangle/Polygon/Circle/Curve tool
        // left mid-shape (not just the freehand chain) is also reset
        // when the level underneath it changes.
        CancelActiveDrawing();
        pendingSectorParams = PendingSectorParams{};
        ClearUndoHistory();

        dots.clear();
        dotIDToIndex.clear();
        nextDotID = 0;

        ClearWallSelection();
        ClearLinedefSelection();
        ClearSectorSelection();
        ClearEntitySelection();
        ForgetLevelUISelection();
        ForgetHierarchyState();
        ForgetUIClipboardOrigin();
        ComponentClipboard::ForgetOrigin(LevelManager::CurrentLevel());

        hasUnsavedChanges = false;

        spdlog::info("Processing queued level load: {}", levelToLoad);
        Editor::LoadLevel(levelToLoad);

        return true;
    }

    // =========================================================================
    //  Map toolbar / Drawing Tools panels
    // =========================================================================
    //
    // All labels go through Get()/Localisation as everything else in this
    // file does. The manual-corner controls reuse the editor.manual_sector.*
    // keys that already existed for this sub-mode; everything else needs the
    // new editor.grid.* / editor.draw.* keys.

    using ImGuiDrawFunctions::CheckboxRow;
    using ImGuiDrawFunctions::LabelRow;
    using ImGuiDrawFunctions::RowLabel;

    // One of the panel's foldouts. Its open state is remembered under `id`.
    bool PanelSection(const char* titleKey, const std::string& id, const bool defaultOpen = true, const int count = -1) {
        return ImGuiDrawFunctions::FoldoutSection(Get(titleKey), "panel/" + id, count, defaultOpen);
    }

    // For a colour field filling the value column: only the swatch when the
    // column is too narrow for four numbers.
    ImGuiColorEditFlags PanelColorFlags() {
        return ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float |
               (ImGui::GetContentRegionAvail().x < 208.0f ? ImGuiColorEditFlags_NoInputs : 0);
    }

    // Checkboxes in two even columns from the cursor on, or one when the
    // labels don't fit.
    struct GridCheckbox { const char* labelKey; bool* value; const char* tooltipKey; };

    bool CheckboxGrid(const std::initializer_list<GridCheckbox> boxes) {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float startX = ImGui::GetCursorPosX();
        const float columnWidth = ImGui::GetContentRegionAvail().x * 0.5f;

        int columns = 2;
        for (const GridCheckbox& box : boxes)
            if (ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(Get(box.labelKey).c_str()).x > columnWidth) columns = 1;

        bool changed = false;
        int index = 0;
        for (const GridCheckbox& box : boxes) {
            const int column = index % columns;
            if (column > 0) ImGui::SameLine();
            if (index > 0) ImGui::SetCursorPosX(startX + columnWidth * static_cast<float>(column));

            changed |= ImGui::Checkbox(Get(box.labelKey).c_str(), box.value);
            HoverTooltip(FormatKeyBinds(Get(box.tooltipKey)).c_str());
            ++index;
        }
        return changed;
    }

    // =========================================================================
    //  Map toolbar: what the map shows and how drawing snaps, in every mode
    // =========================================================================

    constexpr float MAP_TOOLBAR_BUTTON_SIZE = 32.0f;
    constexpr float MAP_TOOLBAR_PADDING = 4.0f;

    // The toolbar's menus, at most one open at a time.
    enum class MapToolbarMenu { None, Grid, Background };
    MapToolbarMenu openMapToolbarMenu = MapToolbarMenu::None;

    // A toolbar button drawn pressed while `active`.
    bool MapToolbarToggle(const char* id, const char* icon, const char* fallback, const std::string& name,
                          const std::string& tooltip, const bool active) {
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        const bool pressed = ToolbarButton(id, icon, fallback, name, tooltip, MAP_TOOLBAR_BUTTON_SIZE);
        if (active) ImGui::PopStyleColor();
        return pressed;
    }

    // A button and the menu it opens below itself, `drawFields` inside. The
    // menu is a window rather than a popup, so an asset can be dragged (or
    // clicked) from the Asset Browser onto its fields; a click anywhere else
    // closes it.
    void MapToolbarMenuButton(const MapToolbarMenu menu, const char* id, const char* icon, const char* fallback,
                              const std::string& name, const std::string& tooltip, void (*drawFields)()) {
        if (MapToolbarToggle(id, icon, fallback, name, tooltip, openMapToolbarMenu == menu))
            openMapToolbarMenu = openMapToolbarMenu == menu ? MapToolbarMenu::None : menu;

        if (openMapToolbarMenu != menu) return;

        // Its own button toggles it, so a click on that isn't "elsewhere".
        const bool buttonHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup);
        const ImVec2 buttonMin = ImGui::GetItemRectMin();
        const ImVec2 buttonMax = ImGui::GetItemRectMax();

        // A set width (the fields fill it), as tall as its fields.
        ImGui::SetNextWindowPos(ImVec2(buttonMin.x, buttonMax.y + ImGui::GetStyle().ItemSpacing.y));
        ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 19.0f, 0.0f));

        constexpr ImGuiWindowFlags menuFlags =
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoDocking;

        if (ImGui::Begin((std::string("##MapToolbarMenu_") + id).c_str(), nullptr, menuFlags)) {
            // A dropdown open from the menu closes first on a click outside.
            const bool anyClick = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                                  ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
            const ImGuiWindow* hovered = ImGui::GetCurrentContext()->HoveredWindow;
            const ImGuiWindow* browser = ImGui::FindWindowByName(Get("editor.asset_browser").c_str());
            const bool browserHovered = hovered != nullptr && browser != nullptr && hovered->RootWindow == browser;

            if (anyClick && !buttonHovered && !browserHovered && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
                !ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByPopup))
                openMapToolbarMenu = MapToolbarMenu::None;

            ImGui::TextUnformatted(name.c_str());
            ImGui::Separator();
            drawFields();
        }
        ImGui::End();
    }

    // What the map fills sectors with. `showName` puts the field's name before
    // its value.
    void DrawViewModeCombo(const float width, const bool showName) {
        // Same order as TextureViewMode.
        static constexpr const char* labelKeys[] = {
            "editor.texture_view_mode.off",
            "editor.texture_view_mode.floor",
            "editor.texture_view_mode.ceiling",
            "editor.texture_view_mode.brightness",
            "editor.texture_view_mode.floor_height",
            "editor.texture_view_mode.ceiling_height",
            "editor.texture_view_mode.room_height",
        };
        static_assert(std::size(labelKeys) == static_cast<size_t>(TextureViewMode::Count));

        const int current = static_cast<int>(textureViewMode);
        const std::string preview = (showName ? Get("editor.texture_view_mode") + ": " : std::string()) + Get(labelKeys[current]);

        ImGui::SetNextItemWidth(width);
        if (SearchCombo::Begin("##MapViewMode", preview.c_str())) {
            for (int mode = 0; mode < static_cast<int>(TextureViewMode::Count); ++mode) {
                const bool selected = mode == current;
                if (SearchCombo::Item(Get(labelKeys[mode]).c_str(), selected))
                    textureViewMode = static_cast<TextureViewMode>(mode);
            }
            SearchCombo::End();
        }
        HoverTooltip(FormatKeyBinds(Get("editor.tooltip.texture_view_mode")).c_str());
    }

    void DrawGridSizeField(const float width, const bool showName) {
        const std::string label = showName ? Get("editor.grid.size") + ": " : std::string();
        ImGui::SetNextItemWidth(width);

        if (gridScalesWithZoom) {
            // Read-only: the zoom decides the size (User Settings > Grid Scales With Zoom).
            double zoomSize = ZoomGridSize();
            ImGui::BeginDisabled();
            ImGui::DragScalar("##EditorGridSize", ImGuiDataType_Double, &zoomSize, 1.0f, nullptr, nullptr, (label + "%g").c_str());
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", Get("editor.tooltip.grid.size_follows_zoom").c_str());
            return;
        }

        if (ImGui::DragScalar("##EditorGridSize", ImGuiDataType_Double, &GRID_SIZE, 1.0f, nullptr, nullptr, (label + "%.1f").c_str()))
            GRID_SIZE = std::max(GRID_SIZE, MIN_GRID_SIZE);
        HoverTooltip(FormatKeyBinds(Get("editor.tooltip.grid.size")).c_str());
    }

    // How the grid is drawn, where its origin is and how it's turned.
    void DrawGridMenuFields() {
        // Same order as GridStyle.
        static constexpr const char* labelKeys[] = {
            "editor.grid.style.dots",
            "editor.grid.style.lines",
        };
        static_assert(std::size(labelKeys) == static_cast<size_t>(GridStyle::Count));

        const int current = static_cast<int>(gridStyle);

        if (SearchCombo::Begin(LabelRow(Get("editor.grid.style")).c_str(), Get(labelKeys[current]).c_str())) {
            for (int style = 0; style < static_cast<int>(GridStyle::Count); ++style) {
                const bool selected = style == current;
                if (SearchCombo::Item(Get(labelKeys[style]).c_str(), selected)) {
                    gridStyle = static_cast<GridStyle>(style);
                    SaveUserSettings();
                }
            }
            SearchCombo::End();
        }
        HoverTooltip(Get("editor.tooltip.grid.style").c_str());

        EditorGridTransform& grid = LevelManager::CurrentLevel().gridTransform;

        if (ImGui::DragFloat2(LabelRow(Get("editor.grid.origin")).c_str(), &grid.origin.x, 0.25f, 0.0f, 0.0f, "%.2f"))
            MarkUnsavedChanges();
        HoverTooltip(FormatKeyBinds(Get("editor.tooltip.grid.origin")).c_str());

        if (ImGui::DragFloat(LabelRow(Get("editor.grid.angle")).c_str(), &grid.angle, 0.25f, -360.0f, 360.0f, "%.2f"))
            MarkUnsavedChanges();
        HoverTooltip(Get("editor.tooltip.grid.angle").c_str());

        ImGui::BeginDisabled(selectedWallID == INVALID_ID);
        if (ImGui::Button((Get("editor.grid.align_to_wall") + "##EditorGridAlign").c_str())) AlignGridToWall(selectedWallID);
        ImGui::EndDisabled();
        HoverTooltip(FormatKeyBinds(Get("editor.tooltip.grid.align_to_wall")).c_str());

        ImGui::SameLine();
        ImGui::BeginDisabled(grid.IsDefault());
        if (ImGui::Button((Get("editor.grid.reset") + "##EditorGridReset").c_str())) ResetGridTransform();
        ImGui::EndDisabled();
        HoverTooltip(FormatKeyBinds(Get("editor.tooltip.grid.reset")).c_str());
    }

    // The background image to trace over.
    void DrawBackgroundImageFields() {
        EditorBackgroundImage& image = LevelManager::CurrentLevel().backgroundImage;

        RowLabel(Get("editor.grid.background_image.texture").c_str());
        if (DrawTextureThumbnailField(image.texture, 48.0f))
            MarkUnsavedChanges();

        if (CheckboxRow((Get("editor.grid.background_image.visible") + "##EditorBackgroundVisible").c_str(), &image.visible))
            MarkUnsavedChanges();

        if (ImGui::DragFloat(LabelRow(Get("editor.grid.background_image.scale")).c_str(), &image.scale, 0.005f, 0.001f, 1000.0f, "%.3f")) {
            image.scale = std::max(image.scale, 0.001f);
            MarkUnsavedChanges();
        }
        HoverTooltip(Get("editor.tooltip.grid.background_image.scale").c_str());

        if (ImGui::SliderFloat(LabelRow(Get("editor.grid.background_image.opacity")).c_str(), &image.opacity, 0.0f, 1.0f, "%.2f"))
            MarkUnsavedChanges();
    }

    // The toolbar's row, `available` wide at most: its two fields shrink in a
    // narrow panel, the buttons keep their size.
    void DrawMapToolbarItems(const float available) {
        constexpr float VIEW_MODE_WIDTH = 210.0f;
        constexpr float GRID_SIZE_WIDTH = 140.0f;
        constexpr float MIN_FIELD_SCALE = 0.3f;
        constexpr float MIN_NAMED_FIELD_SCALE = 0.8f; // narrower fields show only their value
        constexpr float SEPARATOR_WIDTH = 5.0f;
        constexpr int BUTTON_COUNT = 4;
        constexpr int SEPARATOR_COUNT = 2;

        const ImGuiStyle& style = ImGui::GetStyle();
        const bool showReset = !gridScalesWithZoom;
        const int itemCount = BUTTON_COUNT + SEPARATOR_COUNT + 2 + (showReset ? 1 : 0);
        const float fixedWidth = MAP_TOOLBAR_BUTTON_SIZE * BUTTON_COUNT + SEPARATOR_WIDTH * SEPARATOR_COUNT +
                                 (showReset ? ImGui::GetFrameHeight() : 0.0f) + style.ItemSpacing.x * static_cast<float>(itemCount - 1);
        const float fieldScale = std::clamp((available - fixedWidth) / (VIEW_MODE_WIDTH + GRID_SIZE_WIDTH), MIN_FIELD_SCALE, 1.0f);
        const bool showNames = fieldScale >= MIN_NAMED_FIELD_SCALE;

        // Everything is centred on the buttons' height.
        const float rowY = ImGui::GetCursorScreenPos().y;
        const auto centre = [rowY](const float height) {
            ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, rowY + std::floor((MAP_TOOLBAR_BUTTON_SIZE - height) * 0.5f)));
        };
        const auto next = [&centre](const float height) {
            ImGui::SameLine();
            centre(height);
        };
        const auto separator = [&next] {
            constexpr float HEIGHT = 20.0f;
            next(HEIGHT);
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const float x = std::floor(min.x + SEPARATOR_WIDTH * 0.5f);
            ImGui::GetWindowDrawList()->AddLine(ImVec2(x, min.y), ImVec2(x, min.y + HEIGHT), ImGui::GetColorU32(ImGuiCol_Separator));
            ImGui::Dummy(ImVec2(SEPARATOR_WIDTH, HEIGHT));
        };

        // ---- View: what the map shows
        centre(ImGui::GetFrameHeight());
        DrawViewModeCombo(std::floor(VIEW_MODE_WIDTH * fieldScale), showNames);

        separator();

        // ---- Grid & snapping
        next(ImGui::GetFrameHeight());
        DrawGridSizeField(std::floor(GRID_SIZE_WIDTH * fieldScale), showNames);

        if (showReset) {
            next(ImGui::GetFrameHeight());
            ImGui::BeginDisabled(GRID_SIZE == DEFAULT_GRID_SIZE);
            if (ImGuiDrawFunctions::ResetIconButton("##EditorGridSizeDefault")) GRID_SIZE = DEFAULT_GRID_SIZE;
            ImGui::EndDisabled();
        }

        next(MAP_TOOLBAR_BUTTON_SIZE);
        if (MapToolbarToggle("snap_grid", ICON_FA_MAGNET, "SG", Get("editor.grid.snap_to_grid"),
                             FormatKeyBinds(Get("editor.tooltip.grid.snap_to_grid")), gridSnapEnabled))
            gridSnapEnabled = !gridSnapEnabled;

        next(MAP_TOOLBAR_BUTTON_SIZE);
        if (MapToolbarToggle("snap_points", ICON_FA_DRAW_POLYGON, "SP", Get("editor.grid.snap_to_points"),
                             FormatKeyBinds(Get("editor.tooltip.grid.snap_to_points")), vertexSnapEnabled))
            vertexSnapEnabled = !vertexSnapEnabled;

        next(MAP_TOOLBAR_BUTTON_SIZE);
        MapToolbarMenuButton(MapToolbarMenu::Grid, "grid", ICON_FA_BORDER_ALL, "Gr", Get("editor.grid.menu"),
                             Get("editor.tooltip.grid.menu"), &DrawGridMenuFields);

        separator();

        // ---- Background texture
        next(MAP_TOOLBAR_BUTTON_SIZE);
        MapToolbarMenuButton(MapToolbarMenu::Background, "background", ICON_FA_IMAGE, "Bg", Get("editor.grid.background_image"),
                             Get("editor.tooltip.grid.background_image"), &DrawBackgroundImageFields);
    }

    // A strip along the top of the Map panel, above the canvas, so the
    // windows around the panel never cover it.
    void DrawMapToolbar() {
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float height = MAP_TOOLBAR_BUTTON_SIZE + MAP_TOOLBAR_PADDING * 2.0f;

        ImGui::GetWindowDrawList()->AddRectFilled(start, ImVec2(start.x + width, start.y + height), ImGui::GetColorU32(ImGuiCol_MenuBarBg));

        // Centred, by last frame's width.
        static float itemsWidth = 0.0f;
        ImGui::SetCursorScreenPos(ImVec2(start.x + std::floor(std::max(MAP_TOOLBAR_PADDING, (width - itemsWidth) * 0.5f)),
                                         start.y + MAP_TOOLBAR_PADDING));

        ImGui::BeginGroup();
        DrawMapToolbarItems(width - MAP_TOOLBAR_PADDING * 2.0f);
        ImGui::EndGroup();
        itemsWidth = ImGui::GetItemRectSize().x;

        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + height));
    }

    // A localised format string with one %d filled in.
    std::string FormatCount(const std::string& format, const int count) {
        char buffer[256];
        std::snprintf(buffer, sizeof(buffer), format.c_str(), count);
        return buffer;
    }

    std::string Lowercase(std::string text) {
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    }

    // Toast for a panel action: `doneKey` (with the count) when it did
    // something, `nothingKey` when it didn't.
    void NotifyActionResult(const int count, const char* doneKey, const char* nothingKey) {
        if (count > 0) ShowNotification(FormatCount(FormatKeyBinds(Get(doneKey)), count).c_str());
        else ShowNotification(Get(nothingKey).c_str(), /*isError=*/true);
    }

    // Two buttons that share a row equally.
    float HalfButtonWidth() {
        return (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    }

    // Geometry Mode's Rotate row: degrees for the whole selection (positive
    // turns anticlockwise on the map), live, then -90/+90 buttons. Dragging
    // the field steps by 15 degrees while snapping is on (the snap key held
    // turns that off); a typed value is used as it is.
    void DrawGeometryRotateRow() {
        constexpr float SNAP_STEP = 15.0f;

        static bool dragging = false;
        static float rawDrag = 0.0f; // the field's own drag value, before snapping

        const float angle = GeometryRotationAngle();
        const bool snap = gridSnapEnabled && !GetKeyBind(KEYBIND_DISABLE_SNAP);
        const auto snapped = [snap](const float value) { return snap ? std::round(value / SNAP_STEP) * SNAP_STEP : value; };

        RowLabel(Get("editor.geometry.rotate").c_str());

        const ImGuiStyle& style = ImGui::GetStyle();
        const float buttonWidth = ImGui::CalcTextSize("+90").x + style.FramePadding.x * 2.0f;
        ImGui::SetNextItemWidth(std::max(40.0f, ImGui::GetContentRegionAvail().x - (buttonWidth + style.ItemSpacing.x) * 2.0f));

        // While dragging, the field moves its own unsnapped value and shows
        // the snapped one it applies; typing shows and edits the real value.
        float value = dragging ? rawDrag : angle;
        char format[32];
        if (dragging) std::snprintf(format, sizeof(format), "%.1f", snapped(rawDrag));
        else std::snprintf(format, sizeof(format), "%%.1f");

        const bool changed = ImGui::DragFloat("##RotateWalls", &value, 0.5f, 0.0f, 0.0f, format);
        const bool active = ImGui::IsItemActive();
        const bool typing = active && ImGui::TempInputIsActive(ImGui::GetItemID());

        if (active && !typing) {
            dragging = true;
            rawDrag = value;
            if (snapped(rawDrag) != angle) SetGeometryRotation(snapped(rawDrag));
        }
        else {
            dragging = false;
            if (changed && value != angle) SetGeometryRotation(value);
        }

        if (ImGui::IsItemDeactivated()) {
            dragging = false;
            EndGeometryRotation();
        }

        HoverTooltip(Get("editor.tooltip.geometry.rotate").c_str());

        ImGui::SameLine();
        if (ImGui::Button("-90##RotateWalls", ImVec2(buttonWidth, 0.0f))) RotateSelectedWallsBy(-90.0f);
        HoverTooltip(Get("editor.tooltip.geometry.rotate_cw").c_str());

        ImGui::SameLine();
        if (ImGui::Button("+90##RotateWalls", ImVec2(buttonWidth, 0.0f))) RotateSelectedWallsBy(90.0f);
        HoverTooltip(Get("editor.tooltip.geometry.rotate_ccw").c_str());
    }

    // Geometry Mode's switch between walls and linedefs.
    void DrawLinedefModeCheckbox() {
        bool enabled = linedefMode;
        if (ImGui::Checkbox(Get("editor.linedef.mode").c_str(), &enabled)) SetLinedefMode(enabled);
        HoverTooltip(FormatKeyBinds(Get("editor.tooltip.linedef.mode")).c_str());
    }

    // Geometry / Wall Edit Mode's panel: the selection's facts, actions on
    // it, filters and the shortcuts. The wall's own properties stay in the
    // wall inspector, which a right click opens.
    // Geometry Mode's panel while Linedef Mode is on.
    void DrawLinedefModePanel(Level& level) {
        if (PanelSection("editor.linedef.title", "geometry")) {
            DrawLinedefModeCheckbox();

            const int selectedCount = static_cast<int>(selectedLinedefs.size());

            if (selectedCount > 0) {
                const std::string selectedText = (selectedCount == 1)
                                                     ? Get("editor.linedef.selected_singular")
                                                     : Get("editor.linedef.selected_plural");

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
                ImGui::Text(selectedText.c_str(), selectedCount);
                ImGui::PopStyleColor();
            }
            else HintText(Get("editor.linedef.none_selected").c_str());

            // ---- Info -----------------------------------------------------------
            if (selectedCount > 0) {
                float totalLength = 0.0f;
                const Linedef* only = nullptr;

                for (const ID linedefID : selectedLinedefs) {
                    const Linedef* linedef = level.GetLinedef(linedefID);
                    if (linedef == nullptr) continue;

                    totalLength += linedef->length;
                    only = linedef;
                }

                if (selectedCount == 1 && only != nullptr)
                    ImGui::Text("%s %.2f", Get("editor.geometry.info.length").c_str(), only->length);
                else ImGui::Text("%s %.2f", Get("editor.geometry.info.total_length").c_str(), totalLength);
            }

            // ---- Edit -----------------------------------------------------------
            ImGui::Spacing();
            ImGui::BeginDisabled(selectedCount == 0);

            if (ImGui::Button(Get("editor.geometry.split").c_str(), ImVec2(HalfButtonWidth(), 0.0f)))
                NotifyActionResult(SplitSelectedLinedefsAtMidpoint(), "editor.linedef.split_done", "editor.linedef.split_nothing");
            HoverTooltip(FormatKeyBinds(Get("editor.tooltip.linedef.split")).c_str());

            ImGui::SameLine();

            if (ImGui::Button(Get("editor.linedef.flip").c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
                NotifyActionResult(FlipSelectedLinedefs(), "editor.linedef.flip_done", "editor.linedef.nothing_selected");
            HoverTooltip(FormatKeyBinds(Get("editor.tooltip.linedef.flip")).c_str());

            ImGui::EndDisabled();
        }

        // ---- Shortcuts --------------------------------------------------------
        if (PanelSection("editor.shortcuts", "linedef_shortcuts", false)) {
            HintText(Get("editor.linedef.hint.draw").c_str());
            HintText(Get("editor.linedef.hint.select").c_str());
            HintText(Get("editor.linedef.hint.drag").c_str());
            HintText(FormatKeyBinds(Get("editor.linedef.hint.split")).c_str());
            HintText(FormatKeyBinds(Get("editor.linedef.hint.flip")).c_str());
            HintText(FormatKeyBinds(Get("editor.linedef.hint.delete")).c_str());
        }
    }

    void DrawGeometryModePanel() {
        Level& level = LevelManager::CurrentLevel();

        if (linedefMode) {
            DrawLinedefModePanel(level);
            return;
        }

        const int selectedCount = static_cast<int>(selectedWalls.size());

        if (PanelSection("editor.geometry.title", "geometry")) {
            DrawLinedefModeCheckbox();

            ImGui::Checkbox(Get("editor.geometry.drag_carries_entities").c_str(), &dragCarriesEntities);
            HoverTooltip(Get("editor.tooltip.geometry.drag_carries_entities").c_str());

            if (selectedCount > 0) {
                const std::string selectedText = (selectedCount == 1)
                                                     ? Get("editor.geometry.selected_singular")
                                                     : Get("editor.geometry.selected_plural");

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
                ImGui::Text(selectedText.c_str(), selectedCount);
                ImGui::PopStyleColor();
            }
            else HintText(Get("editor.geometry.none_selected").c_str());

            // ---- Info -----------------------------------------------------------
            if (selectedCount > 0) {
                float totalLength = 0.0f;
                const Wall* only = nullptr;

                for (const ID wallID : selectedWalls) {
                    const auto it = level.wallIDToIndex.find(wallID);
                    if (it == level.wallIDToIndex.end()) continue;

                    totalLength += level.walls[it->second].length;
                    only = &level.walls[it->second];
                }

                if (selectedCount == 1 && only != nullptr) {
                    const auto sectorName = [&level](const ID sectorID) {
                        const Sector* sector = level.GetSector(sectorID);
                        return sector != nullptr ? SectorHierarchyLabel(*sector) : Get("editor.geometry.info.no_sector");
                    };

                    ImGui::Text("%s %.2f", Get("editor.geometry.info.length").c_str(), only->length);
                    ImGui::Text("%s %s", Get("editor.geometry.info.type").c_str(),
                                Get(only->IsPortal() ? "editor.geometry.info.portal" : "editor.geometry.info.solid").c_str());
                    ImGui::Text("%s %s", Get("editor.geometry.info.front").c_str(), sectorName(only->frontSector).c_str());
                    ImGui::Text("%s %s", Get("editor.geometry.info.back").c_str(), sectorName(only->backSector).c_str());
                }
                else ImGui::Text("%s %.2f", Get("editor.geometry.info.total_length").c_str(), totalLength);
            }

            // ---- Edit -----------------------------------------------------------
            ImGui::Spacing();
            ImGui::BeginDisabled(selectedCount == 0);

            if (ImGui::Button(Get("editor.geometry.split").c_str(), ImVec2(HalfButtonWidth(), 0.0f)))
                NotifyActionResult(SplitSelectedWallsAtMidpoint(), "editor.geometry.split_done", "editor.geometry.split_nothing");
            HoverTooltip(FormatKeyBinds(Get("editor.tooltip.geometry.split")).c_str());

            ImGui::SameLine();

            ImGui::BeginDisabled(selectedCount < 2);
            if (ImGui::Button(Get("editor.geometry.merge").c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
                NotifyActionResult(MergeSelectedWalls(), "editor.geometry.merge_done", "editor.geometry.merge_nothing");
            ImGui::EndDisabled();
            HoverTooltip(FormatKeyBinds(Get("editor.tooltip.geometry.merge")).c_str());

            DrawGeometryRotateRow();

            ImGui::EndDisabled();
        }

        // ---- Texture alignment ------------------------------------------------
        if (PanelSection("editor.geometry.align", "geometry_align")) {
            ImGui::BeginDisabled(selectedCount == 0);

            ImGui::BeginDisabled(selectedCount < 2);
            if (FullWidthButton(Get("editor.geometry.align.chain").c_str()))
                NotifyActionResult(AlignSelectedWallTextures(), "editor.geometry.align.chain_done", "editor.geometry.align.chain_nothing");
            ImGui::EndDisabled();
            HoverTooltip(Get("editor.tooltip.geometry.align.chain").c_str());

            if (ImGui::Button(Get("editor.geometry.align.reset").c_str(), ImVec2(HalfButtonWidth(), 0.0f)))
                NotifyActionResult(ResetSelectedWallOffsets(), "editor.geometry.align.reset_done", "editor.geometry.nothing_selected");
            HoverTooltip(Get("editor.tooltip.geometry.align.reset").c_str());

            ImGui::SameLine();

            if (ImGui::Button(Get("editor.geometry.align.fit").c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
                NotifyActionResult(FitSelectedWallTexturesToHeight(), "editor.geometry.align.fit_done", "editor.geometry.align.fit_nothing");
            HoverTooltip(Get("editor.tooltip.geometry.align.fit").c_str());

            ImGui::EndDisabled();
        }

        // ---- Apply to selection -----------------------------------------------
        if (PanelSection("editor.geometry.batch", "geometry_batch", false)) {
            static WallBatchValues batch;

            // A tick and a name in the label column, the value to set beside it.
            const auto batchRow = [](const std::string& label, bool& apply) {
                const float valueX = ImGui::GetCursorPosX() + ImGuiDrawFunctions::ValueColumnOffset();
                ImGui::Checkbox(label.c_str(), &apply);
                ImGui::SameLine();
                ImGui::SetCursorPosX(std::max(valueX, ImGui::GetCursorPosX()));
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::BeginDisabled(!apply);
            };

            ImGui::PushID("BatchTop");
            batchRow(Get("editor.geometry.batch.top_texture"), batch.applyTopTexture);
            DrawTextureThumbnailField(batch.topTexture, 40.0f);
            ImGui::EndDisabled();
            ImGui::PopID();

            ImGui::PushID("BatchBottom");
            batchRow(Get("editor.geometry.batch.bottom_texture"), batch.applyBottomTexture);
            DrawTextureThumbnailField(batch.bottomTexture, 40.0f);
            ImGui::EndDisabled();
            ImGui::PopID();

            batchRow(Get("wall.color"), batch.applyColor);
            ImGui::ColorEdit4("##BatchWallColor", &batch.color.x, PanelColorFlags());
            ImGui::EndDisabled();

            ImGui::BeginDisabled(selectedCount == 0 || (!batch.applyTopTexture && !batch.applyBottomTexture && !batch.applyColor));
            PushAccentStyle();
            if (FullWidthButton(FormatCount(Get("editor.geometry.batch.apply"), selectedCount).c_str()))
                NotifyActionResult(ApplyToSelectedWalls(batch), "editor.geometry.batch.done", "editor.geometry.nothing_selected");
            PopAccentStyle();
            ImGui::EndDisabled();
            HoverTooltip(Get("editor.tooltip.geometry.batch").c_str());
        }

        // ---- Filters ----------------------------------------------------------
        if (PanelSection("editor.filters", "geometry_filters", false)) {
            bool wallFilterChanged = ImGui::Checkbox(Get("editor.geometry.filter.solid").c_str(), &showSolidWalls);
            HoverTooltip(Get("editor.tooltip.filters").c_str());
            ImGui::SameLine(0.0f, 16.0f);
            wallFilterChanged |= ImGui::Checkbox(Get("editor.geometry.filter.portal").c_str(), &showPortalWalls);
            HoverTooltip(Get("editor.tooltip.filters").c_str());

            // Hiding walls drops them from the selection, so nothing hidden is edited.
            if (wallFilterChanged) {
                std::erase_if(selectedWalls, [&level](const ID wallID) {
                    const auto it = level.wallIDToIndex.find(wallID);
                    return it != level.wallIDToIndex.end() && !WallPassesFilter(level.walls[it->second]);
                });

                if (std::find(selectedWalls.begin(), selectedWalls.end(), selectedWallID) == selectedWalls.end()) {
                    selectedWallID = selectedWalls.empty() ? INVALID_ID : selectedWalls.front();
                    editingWall = editingWall && selectedWallID != INVALID_ID;
                }
            }
        }

        // ---- Shortcuts --------------------------------------------------------
        if (PanelSection("editor.shortcuts", "geometry_shortcuts", false)) {
            HintText(Get("editor.geometry.hint.select").c_str());
            HintText(Get("editor.geometry.hint.drag").c_str());
            HintText(FormatKeyBinds(Get("editor.geometry.hint.split")).c_str());
            HintText(FormatKeyBinds(Get("editor.geometry.hint.delete")).c_str());
            HintText(FormatKeyBinds(Get("editor.geometry.hint.copy")).c_str());
        }
    }

    // Every world .prefab under Assets, as asset references, for the palette.
    std::vector<std::string> ScanWorldPrefabs() {
        std::vector<std::string> references;

        const fs::path assets = ProjectManager::GetAssetsPath();
        std::error_code ec;

        for (const fs::path& file : *AssetFileIndex::Files(assets)) {
            if (file.extension() != Prefab::kExtension) continue;

            const std::string reference = fs::relative(file, assets, ec).generic_string();
            if (ec) continue;

            // UI prefabs belong in the UI editor.
            const Level* prefab = Prefab::Get(reference);
            if (prefab == nullptr || prefab->ui_transforms.Has(Prefab::RootOf(*prefab).id)) continue;

            references.push_back(reference);
        }

        std::sort(references.begin(), references.end());
        return references;
    }

    // Selects every entity `matches` accepts; the first becomes the primary.
    template<typename F>
    void SelectEntitiesWhere(Level& level, F&& matches) {
        std::vector<ID> matching;

        for (const Entity& entity : level.entities)
            if (level.transforms.Has(entity.id) && matches(entity)) matching.push_back(entity.id);

        if (matching.empty()) {
            ClearEntitySelection();
            return;
        }

        SelectEntity(matching.front());
        selectedEntities = std::move(matching);
    }

    // One filter row: a visibility checkbox, the label with how many world
    // entities match, and a Select button for them.
    template<typename F>
    void DrawEntityFilterRow(Level& level, const char* id, const std::string& label, bool visible, F&& matches,
                             const std::function<void(bool)>& setVisible) {
        int count = 0;
        for (const Entity& entity : level.entities)
            if (level.transforms.Has(entity.id) && matches(entity)) ++count;

        ImGui::PushID(id);

        if (ImGui::Checkbox("##Visible", &visible)) setVisible(visible);
        HoverTooltip(Get("editor.tooltip.filters").c_str());

        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s (%d)", label.c_str(), count);

        const float selectWidth = ImGui::CalcTextSize(Get("editor.entity_mode.filter.select").c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - selectWidth));

        ImGui::BeginDisabled(count == 0 || !visible);
        if (ImGui::SmallButton(Get("editor.entity_mode.filter.select").c_str())) SelectEntitiesWhere(level, matches);
        ImGui::EndDisabled();
        HoverTooltip(Get("editor.tooltip.entity_mode.filter.select").c_str());

        ImGui::PopID();
    }

    // Entity Mode's panel: what E places and how, actions on the selection,
    // filters and the shortcuts.
    // What E places in either editor: an empty entity or one of the
    // project's world prefabs, with a search box (a .prefab dropped on it
    // searches for its name). Both editors share the list, the search and
    // entityPaletteSelection. `hintKey` is the line under it, naming the
    // editor's own key.
    namespace {
        // Cleared to rescan Assets for prefabs on the next draw (Refresh,
        // Make Prefab).
        bool paletteScanned = false;
    }

    void RescanEntityPalette() { paletteScanned = false; }

    void DrawEntityPalette(const char* hintKey) {
        static std::vector<std::string> palettePrefabs;
        static char paletteSearch[64] = "";

        if (!paletteScanned) {
            palettePrefabs = ScanWorldPrefabs();
            paletteScanned = true;
        }

        // A prefab that was deleted or renamed falls back to an empty entity.
        if (!entityPaletteSelection.empty() &&
            std::find(palettePrefabs.begin(), palettePrefabs.end(), entityPaletteSelection) == palettePrefabs.end())
            entityPaletteSelection.clear();

        const float refreshWidth = ImGui::CalcTextSize(Get("editor.entity_mode.palette.refresh").c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - refreshWidth - ImGui::GetStyle().ItemSpacing.x);
        ImGui::InputTextWithHint("##PaletteSearch", Get("editor.entity_mode.palette.search").c_str(), paletteSearch, sizeof(paletteSearch));

        // A .prefab dragged from the Asset Browser searches for its name and
        // becomes what gets placed - like dropping one on a prefab field.
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Prefab))) {
                const std::string reference = AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Prefab);
                const std::string name = fs::path(reference).stem().string();

                std::strncpy(paletteSearch, name.c_str(), sizeof(paletteSearch) - 1);
                paletteSearch[sizeof(paletteSearch) - 1] = '\0';

                // One made since the last scan isn't listed yet.
                if (std::find(palettePrefabs.begin(), palettePrefabs.end(), reference) == palettePrefabs.end())
                    palettePrefabs = ScanWorldPrefabs();

                // UI prefabs aren't in the list and can't be placed.
                if (std::find(palettePrefabs.begin(), palettePrefabs.end(), reference) != palettePrefabs.end())
                    entityPaletteSelection = reference;
            }
            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine();
        if (ImGui::Button(Get("editor.entity_mode.palette.refresh").c_str())) paletteScanned = false;
        HoverTooltip(Get("editor.tooltip.entity_mode.palette.refresh").c_str());

        const std::string search = Lowercase(paletteSearch);
        const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
        const float listHeight = std::min(static_cast<float>(palettePrefabs.size() + 1) * rowHeight, 8.0f * rowHeight) + ImGui::GetStyle().WindowPadding.y * 2.0f;

        if (ImGui::BeginChild("##Palette", ImVec2(0.0f, listHeight), /*border=*/true)) {
            if (ImGui::Selectable(Get("editor.entity_mode.palette.empty").c_str(), entityPaletteSelection.empty()))
                entityPaletteSelection.clear();

            for (const std::string& reference : palettePrefabs) {
                if (!search.empty() && Lowercase(reference).find(search) == std::string::npos) continue;

                // The file name, with the folder dimmed in the tooltip.
                const std::string name = fs::path(reference).stem().string();

                if (ImGui::Selectable((name + "##" + reference).c_str(), entityPaletteSelection == reference))
                    entityPaletteSelection = reference;

                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", reference.c_str());
            }
        }
        ImGui::EndChild();

        HintText(FormatKeyBinds(Get(hintKey)).c_str());
    }

    void DrawEntityModePanel() {
        Level& level = LevelManager::CurrentLevel();

        const int selectedCount = static_cast<int>(selectedEntities.size());

        // ---- Palette ----------------------------------------------------------
        if (PanelSection("editor.entity_mode.palette", "entity_palette")) {
            DrawEntityPalette("editor.entity_mode.palette.hint");
        }

        // ---- Placement --------------------------------------------------------
        if (PanelSection("editor.entity_mode.placement", "entity_placement")) {
            CheckboxGrid({
                {"editor.entity_mode.placement.on_floor", &placeOnFloor, "editor.tooltip.entity_mode.placement.on_floor"},
                {"editor.entity_mode.placement.random_yaw", &placeRandomYaw, "editor.tooltip.entity_mode.placement.random_yaw"},
            });

            static char defaultTagBuf[64] = "";
            if (placeDefaultTag != defaultTagBuf) {
                std::strncpy(defaultTagBuf, placeDefaultTag.c_str(), sizeof(defaultTagBuf) - 1);
                defaultTagBuf[sizeof(defaultTagBuf) - 1] = '\0';
            }

            if (ImGui::InputTextWithHint(LabelRow(Get("editor.entity_mode.placement.tag")).c_str(), Get("editor.entity_mode.placement.tag_none").c_str(),
                                         defaultTagBuf, sizeof(defaultTagBuf)))
                placeDefaultTag = defaultTagBuf;
            HoverTooltip(Get("editor.tooltip.entity_mode.placement.tag").c_str());

            const auto placeTag = TagRegistry::Find(placeDefaultTag);
            if (!placeDefaultTag.empty() && (!placeTag || TagRegistry::GetKind(*placeTag) != TagRegistry::TagKind::NORMAL)) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.65f, 0.30f, 1.00f));
                ImGui::TextWrapped("%s", Get("editor.entity_mode.placement.tag_unknown").c_str());
                ImGui::PopStyleColor();
            }
        }

        // ---- Selection --------------------------------------------------------
        if (PanelSection("editor.entity_mode.selection", "entity_selection")) {
            int worldEntityCount = 0;
            for (const Entity& entity : level.entities)
                if (level.transforms.Has(entity.id)) ++worldEntityCount;

            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(selectedCount > 0 ? ImGuiCol_CheckMark : ImGuiCol_TextDisabled));
            ImGui::Text(Get("editor.entity_mode.counts").c_str(), worldEntityCount, selectedCount);
            ImGui::PopStyleColor();

            ImGui::BeginDisabled(selectedCount == 0);

            const auto alignRow = [](const char* axisKey, const EntityAlignment minimum, const EntityAlignment center, const EntityAlignment maximum) {
                RowLabel(Get(axisKey).c_str());

                const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;
                const std::pair<const char*, EntityAlignment> buttons[] = {
                    {"editor.entity_mode.align.min", minimum},
                    {"editor.entity_mode.align.center", center},
                    {"editor.entity_mode.align.max", maximum},
                };

                for (int i = 0; i < 3; ++i) {
                    if (i > 0) ImGui::SameLine();

                    ImGui::PushID(static_cast<int>(buttons[i].second));
                    if (ImGui::Button(Get(buttons[i].first).c_str(), ImVec2(width, 0.0f)))
                        NotifyActionResult(AlignSelectedEntities(buttons[i].second), "editor.entity_mode.moved", "editor.entity_mode.moved_nothing");
                    ImGui::PopID();
                }
            };

            ImGui::BeginDisabled(selectedCount < 2);
            alignRow("editor.entity_mode.align.x", ALIGN_MIN_X, ALIGN_CENTER_X, ALIGN_MAX_X);
            HoverTooltip(Get("editor.tooltip.entity_mode.align").c_str());
            alignRow("editor.entity_mode.align.z", ALIGN_MIN_Z, ALIGN_CENTER_Z, ALIGN_MAX_Z);
            HoverTooltip(Get("editor.tooltip.entity_mode.align").c_str());
            ImGui::EndDisabled();

            ImGui::BeginDisabled(selectedCount < 3);
            if (ImGui::Button(Get("editor.entity_mode.distribute.x").c_str(), ImVec2(HalfButtonWidth(), 0.0f)))
                NotifyActionResult(DistributeSelectedEntities(true), "editor.entity_mode.moved", "editor.entity_mode.moved_nothing");
            HoverTooltip(Get("editor.tooltip.entity_mode.distribute").c_str());
            ImGui::SameLine();
            if (ImGui::Button(Get("editor.entity_mode.distribute.z").c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
                NotifyActionResult(DistributeSelectedEntities(false), "editor.entity_mode.moved", "editor.entity_mode.moved_nothing");
            HoverTooltip(Get("editor.tooltip.entity_mode.distribute").c_str());
            ImGui::EndDisabled();

            if (ImGui::Button(Get("editor.entity_mode.snap").c_str(), ImVec2(HalfButtonWidth(), 0.0f)))
                NotifyActionResult(SnapSelectedEntitiesToGrid(), "editor.entity_mode.moved", "editor.entity_mode.moved_nothing");
            HoverTooltip(Get("editor.tooltip.entity_mode.snap").c_str());
            ImGui::SameLine();
            if (ImGui::Button(Get("editor.entity_mode.drop").c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
                NotifyActionResult(DropSelectedEntitiesToFloor(), "editor.entity_mode.moved", "editor.entity_mode.moved_nothing");
            HoverTooltip(Get("editor.tooltip.entity_mode.drop").c_str());

            if (FullWidthButton(Get("editor.entity_mode.make_prefab").c_str())) {
                std::string error;
                const int created = CreatePrefabsFromSelectedEntities(&error);

                if (created > 0) {
                    ShowNotification(FormatCount(Get("editor.entity_mode.make_prefab_done"), created).c_str());
                    assetBrowser.Refresh();
                    paletteScanned = false;
                }
                else {
                    spdlog::error("Create prefab from selection failed: {}", error);
                    ShowNotification(Get("editor.entity_mode.make_prefab_failed").c_str(), /*isError=*/true);
                }
            }
            HoverTooltip(Get("editor.tooltip.entity_mode.make_prefab").c_str());

            ImGui::EndDisabled();
        }

        // ---- Filters ----------------------------------------------------------
        if (PanelSection("editor.filters", "entity_filters", false)) {
            bool entityFilterChanged = false;

            const auto toggleListEntry = [&entityFilterChanged]<typename T>(std::vector<T>& hidden, const T& value, const bool visible) {
                if (visible) std::erase(hidden, value);
                else if (std::find(hidden.begin(), hidden.end(), value) == hidden.end()) hidden.push_back(value);
                entityFilterChanged = true;
            };

#define TILKY_ENTITY_FILTER_ROW(Type, Bit, Storage, LabelKey)                                                   \
            if (Bit != CMP_TRANSFORM) {                                                                            \
                const int type = Bit;                                                                              \
                const bool visible = std::find(hiddenEntityComponentTypes.begin(), hiddenEntityComponentTypes.end(), type) \
                                     == hiddenEntityComponentTypes.end();                                          \
                DrawEntityFilterRow(level, #Bit, Get(LabelKey), visible,                                           \
                    [type](const Entity& entity) { return entity.componentsMask.test(static_cast<size_t>(type)); }, \
                    [&, type](const bool show) { toggleListEntry(hiddenEntityComponentTypes, type, show); });      \
            }
            TILKY_NORMAL_COMPONENTS(TILKY_ENTITY_FILTER_ROW)
#undef TILKY_ENTITY_FILTER_ROW

            if (const auto normalTags = TagRegistry::GetAllOfKind(TagRegistry::TagKind::NORMAL); !normalTags.empty()) {
                ImGui::Spacing();
                ImGui::TextDisabled("%s", Get("editor.entity_mode.filter.tags").c_str());

                for (const auto& [tagName, tagId] : normalTags) {
                    const TagId tag = tagId;
                    const bool visible = std::ranges::find(hiddenEntityTags, tag) == hiddenEntityTags.end();

                    DrawEntityFilterRow(level, tagName.c_str(), tagName, visible,
                        [tag](const Entity& entity) { return std::ranges::find(entity.tagIds, tag) != entity.tagIds.end(); },
                        [&, tag](const bool show) { toggleListEntry(hiddenEntityTags, tag, show); });
                }
            }

            // Hiding entities drops them from the selection, so nothing hidden is edited.
            if (entityFilterChanged && std::erase_if(selectedEntities, [&level](const ID id) {
                const Entity* entity = level.GetEntity(id);
                return entity != nullptr && !EntityPassesFilter(*entity);
            }) > 0) {
                if (selectedEntities.empty()) ClearEntitySelection();
                else if (const Entity* primary = level.GetEntity(selectedEntities.front())) selectedEntity = *primary;
            }
        }

        // ---- Shortcuts --------------------------------------------------------
        if (PanelSection("editor.shortcuts", "entity_shortcuts", false)) {
            HintText(FormatKeyBinds(Get("editor.entity_mode.hint.create")).c_str());
            HintText(FormatKeyBinds(Get("editor.entity_mode.hint.edit")).c_str());
            HintText(Get("editor.entity_mode.hint.move").c_str());
            HintText(FormatKeyBinds(Get("editor.entity_mode.hint.gizmo")).c_str());
            HintText(FormatKeyBinds(Get("editor.entity_mode.hint.select")).c_str());
            HintText(FormatKeyBinds(Get("editor.entity_mode.hint.copy")).c_str());
            HintText(FormatKeyBinds(Get("editor.entity_mode.hint.focus")).c_str());
        }
    }

    void DrawToolButton(const char *label, const DrawTool tool, const float width) {
        const bool active = (currentDrawTool == tool);

        PushToggleStyle(active);

        if (ImGui::Button(label, ImVec2(width, 0.0f))) SetActiveDrawTool(tool);

        PopToggleStyle();
    }

    // Staircase tool's settings: calculation mode, only the fields that
    // mode actually uses, direction, Raise Ceiling, and - while a
    // rectangle is in progress - the same calculated values the preview
    // shows (BuildStaircasePlan is the single source of truth for both).
    void DrawStaircaseSettingsPanel() {
        // ---- Calculation Mode -----------------------------------------
        static constexpr const char* calcModes[] = {"step_height", "target_height", "step_count"}; // StaircaseCalculationMode order
        static_assert(STAIRCASE_CALC_STEP_HEIGHT == 0 && STAIRCASE_CALC_TARGET_HEIGHT == 1 && STAIRCASE_CALC_STEP_COUNT == 2);

        const std::string modeKey = "editor.staircase.calc_mode.";
        if (SearchCombo::Begin(LabelRow(Get("editor.staircase.calc_mode")).c_str(), Get(modeKey + calcModes[staircaseCalcMode]).c_str())) {
            for (int mode = 0; mode < 3; ++mode) {
                if (SearchCombo::Item(Get(modeKey + calcModes[mode]), mode == staircaseCalcMode)) staircaseCalcMode = static_cast<StaircaseCalculationMode>(mode);
                HoverTooltip(Get("editor.tooltip.staircase.calc_mode." + std::string(calcModes[mode])).c_str());
            }
            SearchCombo::End();
        }

        // ---- Mode-specific fields - only what the selected mode uses --
        if (staircaseCalcMode == STAIRCASE_CALC_STEP_HEIGHT || staircaseCalcMode == STAIRCASE_CALC_STEP_COUNT) {
            ImGui::DragFloat(LabelRow(Get("editor.staircase.step_height")).c_str(), &staircaseStepHeight, 1.0f, 0.0f, 0.0f, "%.2f");
            HoverTooltip(Get("editor.tooltip.staircase.step_height").c_str());
        }

        if (StaircaseModeUsesStepLength(staircaseCalcMode)) {
            ImGui::DragFloat(LabelRow(Get("editor.staircase.step_length")).c_str(), &staircaseStepLength, 1.0f, 0.0f, 0.0f, "%.2f");
            staircaseStepLength = std::max(staircaseStepLength, 0.0f);
            HoverTooltip(Get("editor.tooltip.staircase.step_length").c_str());
        }

        if (staircaseCalcMode == STAIRCASE_CALC_TARGET_HEIGHT) {
            ImGui::DragFloat(LabelRow(Get("editor.staircase.target_floor_height")).c_str(), &staircaseTargetFloorHeight, 1.0f, 0.0f, 0.0f, "%.2f");
            HoverTooltip(Get("editor.tooltip.staircase.target_floor_height").c_str());
        }

        if (staircaseCalcMode == STAIRCASE_CALC_STEP_COUNT) {
            ImGui::DragInt(LabelRow(Get("editor.staircase.step_count")).c_str(), &staircaseStepCount);
            staircaseStepCount = std::max(staircaseStepCount, 1);
            HoverTooltip(Get("editor.tooltip.staircase.step_count").c_str());
        }

        ImGui::Spacing();

        // ---- Direction ---------------------------------------------------
        RowLabel(Get("editor.staircase.direction").c_str());

        int dirInt = static_cast<int>(staircaseDirection);

        if (ImGui::RadioButton((Get("editor.staircase.direction.horizontal") + "##StaircaseDirHorizontal").c_str(), &dirInt, STAIRCASE_DIR_HORIZONTAL))
            staircaseDirection = STAIRCASE_DIR_HORIZONTAL;
        HoverTooltip(Get("editor.tooltip.staircase.direction.horizontal").c_str());

        ImGui::SameLine();

        if (ImGui::RadioButton((Get("editor.staircase.direction.vertical") + "##StaircaseDirVertical").c_str(), &dirInt, STAIRCASE_DIR_VERTICAL))
            staircaseDirection = STAIRCASE_DIR_VERTICAL;
        HoverTooltip(Get("editor.tooltip.staircase.direction.vertical").c_str());

        ImGui::Spacing();

        CheckboxRow(Get("editor.staircase.raise_ceiling").c_str(), &staircaseRaiseCeiling);
        HoverTooltip(Get("editor.tooltip.staircase.raise_ceiling").c_str());

        // Same flag a single LALT/RALT press toggles (MapEditorInput.cpp) -
        // this checkbox is just another way to flip it, not a separate
        // input path.
        CheckboxRow(Get("editor.staircase.reverse_rise").c_str(), &staircaseReverseRise);
        HoverTooltip(FormatKeyBinds(Get("editor.tooltip.staircase.reverse_rise")).c_str());

        ImGui::Spacing();
        HintText(Get("editor.draw.hint.staircase").c_str());

        // ---- Live calculated values - same plan the preview draws ------
        if (!staircaseHasFirstCorner) return;

        const Vector2 mouseScreen = MapMousePosition();
        const Vector2 mouseWorld = ScreenToWorld(mouseScreen, cameraPos);
        const Vector2 opposite = ResolveStaircaseCorner(mouseWorld);

        const StaircasePlan plan = BuildStaircasePlan(staircaseFirstCorner, opposite);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        SectionHeader(Get("editor.staircase.results.title").c_str());
        ImGui::Spacing();

        if (!plan.valid) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.90f, 0.35f, 0.35f, 1.00f));
            ImGui::TextWrapped("%s", plan.error.c_str());
            ImGui::PopStyleColor();
            return;
        }

        ImGui::Text("%s: %d", Get("editor.staircase.results.step_count").c_str(), plan.stepCount);
        ImGui::Text("%s: %.2f", Get("editor.staircase.results.effective_step_height").c_str(), plan.effectiveStepHeight);
        ImGui::Text("%s: %.2f", Get("editor.staircase.results.effective_step_length").c_str(), plan.effectiveStepLength);
        ImGui::Text("%s: %.2f", Get("editor.staircase.results.starting_floor").c_str(), plan.startingFloorHeight);
        ImGui::Text("%s: %.2f", Get("editor.staircase.results.final_floor").c_str(), plan.finalFloorHeight);

        if (plan.targetSingleSectorNote) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.78f, 0.2f, 1.0f));
            ImGui::TextWrapped("%s", Get("editor.staircase.notice.target_single_step").c_str());
            ImGui::PopStyleColor();
        }

        if (plan.headroomWarning) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.65f, 0.15f, 1.0f));
            ImGui::TextWrapped("%s", Get("editor.staircase.warning.headroom").c_str());
            ImGui::PopStyleColor();
        }
    }

    // Tool-select buttons plus whichever settings/hint text apply to
    // the active tool. Sector Mode only, placed right above the existing
    // "New sector properties" section, since every tool here ultimately
    // produces a sector through that same pending-params pipeline.
    void DrawDrawingTools() {
        // Three per row, so translated tool names have room.
        constexpr float GAP = 4.0f;
        const float toolButtonWidth = (ImGui::GetContentRegionAvail().x - GAP * 2.0f) / 3.0f;

        const std::pair<const char*, DrawTool> tools[] = {
            {"editor.draw.tool.freehand", DRAWTOOL_FREEHAND},
            {"editor.draw.tool.rectangle", DRAWTOOL_RECTANGLE},
            {"editor.draw.tool.polygon", DRAWTOOL_POLYGON},
            {"editor.draw.tool.circle", DRAWTOOL_CIRCLE},
            {"editor.draw.tool.curve", DRAWTOOL_CURVE},
            {"editor.draw.tool.staircase", DRAWTOOL_STAIRCASE},
        };

        for (std::size_t i = 0; i < std::size(tools); ++i) {
            if (i % 3 != 0) ImGui::SameLine(0.0f, GAP);
            DrawToolButton(Get(tools[i].first).c_str(), tools[i].second, toolButtonWidth);
        }

        ImGui::Spacing();

        switch (currentDrawTool) {
            case DRAWTOOL_FREEHAND: {
                ImGui::Checkbox(Get("editor.manual_sector.mode").c_str(), &manualSectorMode);
                HoverTooltip(Get("editor.manual_sector.tooltip.mode").c_str());

                if (manualSectorMode) {
                    const int cornerCount = static_cast<int>(manualSectorDots.size());

                    const std::string cornerText = (cornerCount == 1)
                                                       ? Get("editor.manual_sector.corner_selected")
                                                       : Get("editor.manual_sector.corners_selected");

                    ImGui::Text(cornerText.c_str(), cornerCount);

                    ImGui::BeginDisabled(manualSectorDots.size() < 3);
                    if (ImGui::Button(Get("editor.manual_sector.create").c_str())) CreateManualSector();
                    ImGui::EndDisabled();

                    HoverTooltip(FormatKeyBinds(Get("editor.manual_sector.tooltip.create")).c_str());

                    ImGui::SameLine();

                    ImGui::BeginDisabled(manualSectorDots.empty());
                    if (ImGui::Button(Get("editor.manual_sector.clear_selected_dots").c_str()))
                        ClearManualSectorSelection();
                    ImGui::EndDisabled();
                } else HintText(Get("editor.draw.hint.freehand").c_str());

                break;
            }

            case DRAWTOOL_RECTANGLE:
                HintText(Get("editor.draw.hint.rectangle").c_str());
                break;

            case DRAWTOOL_POLYGON: {
                RowLabel(Get("editor.draw.sides").c_str());
                ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x -
                                                        ImGui::GetStyle().FramePadding.x * 2.0f - ImGui::CalcTextSize(Get("editor.draw.hexagon").c_str()).x));
                ImGui::SliderInt(
                    "##DrawPolygonSides",
                    &polygonSideCount,
                    3,
                    MAX_POLYGON_SIDES
                );
                polygonSideCount = std::clamp(polygonSideCount, 3, MAX_POLYGON_SIDES);
                HoverTooltip(FormatKeyBinds(Get("editor.tooltip.draw.sides")).c_str());

                ImGui::SameLine();

                if (ImGui::Button(Get("editor.draw.hexagon").c_str())) polygonSideCount = 6;
                HoverTooltip(Get("editor.tooltip.draw.hexagon").c_str());

                HintText(Get("editor.draw.hint.polygon").c_str());
                break;
            }

            case DRAWTOOL_CIRCLE:
                ImGui::SliderInt(
                    LabelRow(Get("editor.draw.segments")).c_str(),
                    &circleSegments,
                    3,
                    128
                );
                circleSegments = std::max(circleSegments, 3);
                HoverTooltip(Get("editor.tooltip.draw.segments").c_str());

                HintText(Get("editor.draw.hint.circle").c_str());
                break;

            case DRAWTOOL_CURVE:
                ImGui::SliderInt(
                    LabelRow(Get("editor.draw.subdivisions")).c_str(),
                    &curveSubdivisions,
                    1,
                    64
                );
                curveSubdivisions = std::max(curveSubdivisions, 1);
                HoverTooltip(Get("editor.tooltip.draw.subdivisions").c_str());

                HintText(Get("editor.draw.hint.curve").c_str());
                break;

            case DRAWTOOL_STAIRCASE:
                DrawStaircaseSettingsPanel();
                break;

            default: break;
        }

    }

    void DrawDrawingToolsPanel() {
        if (PanelSection("editor.draw.title", "draw_tools")) DrawDrawingTools();
    }

    // At the very bottom of Sector Mode's panel.
    void DrawDrawingShortcuts() {
        if (!PanelSection("editor.shortcuts", "draw_shortcuts", false)) return;

        HintText(FormatKeyBinds(Get("editor.draw.shortcuts.general")).c_str());
        HintText(FormatKeyBinds(Get("editor.draw.shortcuts.edit_sectors")).c_str());

        // Ctrl's meaning is the same for every tool (temporarily ignore
        // the grid - see ResolveSnapPointExcluding), so it's shown
        // unconditionally; Shift's meaning is tool-specific.
        HintText(FormatKeyBinds(Get("editor.draw.shortcuts.no_snap")).c_str());

        if (currentDrawTool == DRAWTOOL_STAIRCASE) {
            HintText(FormatKeyBinds(Get("editor.draw.shortcuts.staircase_constrain")).c_str());
            HintText(FormatKeyBinds(Get("editor.draw.shortcuts.staircase_reverse")).c_str());
        }
        else HintText(FormatKeyBinds(Get("editor.draw.shortcuts.constrain")).c_str());

        if (currentDrawTool == DRAWTOOL_POLYGON)
            HintText(FormatKeyBinds(Get("editor.draw.shortcuts.sides")).c_str());

        HintText(FormatKeyBinds(Get("editor.draw.shortcuts.tools")).c_str());
    }

    // =========================================================================
    //  Editor Panel
    // =========================================================================

    // The heights, light, textures and colors the next drawn sector gets.
    void DrawNewSectorFields() {
        if (ImGui::DragFloat(LabelRow(Get("sector.floor_height")).c_str(), &floorHeight, 1.0f, 0.0f, 0.0f, "%.2f")) hasUnsavedChanges = true;
        HoverTooltip(Get("editor.tooltip.floor_height").c_str());

        if (ImGui::DragFloat(LabelRow(Get("sector.ceil_height")).c_str(), &ceilHeight, 1.0f, 0.0f, 0.0f, "%.2f")) hasUnsavedChanges = true;
        HoverTooltip(Get("editor.tooltip.ceil_height").c_str());

        if (ceilHeight <= floorHeight) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.6f, 0.1f, 1.0f));
            ImGui::TextWrapped("%s", Get("editor.tooltip.sector.invalid_floor_heights").c_str());
            ImGui::PopStyleColor();
        }

        float lightPicker[3] = {lightValue.x / 255.0f, lightValue.y / 255.0f, lightValue.z / 255.0f};

        RowLabel(Get("sector.light_value").c_str());
        if (ImGui::ColorEdit3("##NewSectorLight", lightPicker, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float | (PanelColorFlags() & ImGuiColorEditFlags_NoInputs))) {
            lightValue = {lightPicker[0] * 255.0f, lightPicker[1] * 255.0f, lightPicker[2] * 255.0f};
            hasUnsavedChanges = true;
        }
        HoverTooltip(Get("editor.tooltip.light_value").c_str());

        const std::pair<const char*, std::string*> textures[] = {
            {"editor.new_sector.wall_top_texture", &wallTopTexture},
            {"editor.new_sector.wall_bottom_texture", &wallBottomTexture},
            {"editor.new_sector.ceil_texture", &ceilTexture},
            {"editor.new_sector.floor_texture", &floorTexture},
        };

        ImGui::Spacing();
        for (const auto& [labelKey, texture] : textures) {
            ImGui::PushID(labelKey);
            RowLabel(Get(labelKey).c_str());
            if (DrawTextureThumbnailField(*texture, 40.0f)) hasUnsavedChanges = true;
            ImGui::PopID();
        }

        const std::pair<const char*, Vector4*> colors[] = {
            {"wall.color", &wallColor},
            {"sector.ceil_color", &ceilColor},
            {"sector.floor_color", &floorColor},
        };

        ImGui::Spacing();
        for (const auto& [labelKey, color] : colors) {
            RowLabel(Get(labelKey).c_str());
            if (ImGui::ColorEdit4((std::string("##") + labelKey).c_str(), &color->x, PanelColorFlags())) hasUnsavedChanges = true;
        }
    }

    void DrawEditorPanel() {
        // Append * to the title bar when the level has unsaved changes. The
        // ### part keeps the window's ID the same either way, so it doesn't
        // jump to a different saved position when the * appears.
        std::string panelTitle = Get("editor.title");
        if (hasUnsavedChanges) panelTitle += "  *";
        panelTitle += "###EditorPanel";

        // Layouts saved before the ### ID still have this panel under its
        // plain title; start it there instead of at the default spot. Only
        // matters until the new ID has saved settings of its own.
        if (const ImGuiWindowSettings *previous = ImGui::FindWindowSettingsByID(ImHashStr(Get("editor.title").c_str()))) {
            // Saved positions are relative to the viewport they were saved in.
            const ImVec2 position(previous->ViewportPos.x + previous->Pos.x, previous->ViewportPos.y + previous->Pos.y);
            ImGui::SetNextWindowPos(position, ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(previous->Size.x, previous->Size.y), ImGuiCond_FirstUseEver);
        }

        ImGui::Begin(panelTitle.c_str());

        // What every mode shares (view, grid, background texture) is on the Map
        // panel's toolbar (DrawMapToolbar).

        // ---- Mode: above its own sections ----
        DrawMode();
        ImGui::Spacing();

        // ---- Geometry Mode hints (only visible in Geometry mode) ---------
        if (currentMode == MODE_GEOMETRY) DrawGeometryModePanel();

        // ---- Entity Mode hints (only visible in Entity mode) -------------
        if (currentMode == MODE_ENTITY) DrawEntityModePanel();

        // ---- Sector creation params (only visible in Sector mode) ---------
        if (currentMode == MODE_SECTOR) {
            DrawDrawingToolsPanel();

            if (PanelSection("editor.new_sector_properties", "new_sector")) DrawNewSectorFields();
            DrawDrawingShortcuts();

            // What the tools create with, whether or not the fields are shown.
            pendingSectorParams.wallTopTexture = wallTopTexture;
            pendingSectorParams.wallBottomTexture = wallBottomTexture;
            pendingSectorParams.lightValue = lightValue;
            pendingSectorParams.wallColor = wallColor;

            if (pendingSectorParams.floors.empty()) pendingSectorParams.floors.resize(1);
            else if (pendingSectorParams.floors.size() > 1) pendingSectorParams.floors.resize(1);

            SectorFloor& pendingFloor = pendingSectorParams.floors.front();
            SectorSurface& floor = pendingFloor.floor;
            SectorSurface& ceiling = pendingFloor.ceiling;

            floor.height = floorHeight;
            floor.texture.Set(floorTexture);
            floor.texture.SetColor(floorColor);

            ceiling.height = std::max(ceilHeight, floorHeight + MIN_ROOM_HEIGHT);

            ceiling.texture.Set(ceilTexture);
            ceiling.texture.SetColor(ceilColor);
        }

        // ---- Floor selector -----------------------------------------------
        //ImGui::SetNextItemWidth(80.0f);
        //ImGui::InputInt(Get("editor.floor").c_str(), &currentFloor);
        //HoverTooltip("Active editor floor / Z-layer.");

        ImGui::End();
    }

    // =========================================================================
    //  History
    // =========================================================================

    void DrawHistoryPanel() {
        ImGui::SetNextWindowSize(ImVec2(260.0f, 320.0f), ImGuiCond_FirstUseEver);

        if (ImGui::Begin(Get("editor.history").c_str(), &historyVisible)) {
            std::vector<std::string> undoLabels;
            std::vector<std::string> redoLabels;

            for (const UndoStep& step : undoSteps) undoLabels.push_back(HistoryLabel(step.labelKey, step.count));
            for (auto it = redoSteps.rbegin(); it != redoSteps.rend(); ++it) redoLabels.push_back(HistoryLabel(it->labelKey, it->count));

            const int position = ImGuiDrawFunctions::DrawHistoryList(undoLabels, redoLabels, Get("editor.history.initial_state"));
            if (position >= 0) JumpToUndoPosition(static_cast<std::size_t>(position));
        }

        ImGui::End();
    }

    Vector2 MapMousePosition() {
        const Vector2 mouse = EditorMousePosition();
        return {mouse.x - mapPanelOrigin.x, mouse.y - mapPanelOrigin.y};
    }

    Vector2 EditorMousePosition() {
        if (ImGui::GetCurrentContext() != nullptr && ImGui::IsMousePosValid()) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            return {mouse.x, mouse.y};
        }

        // No position from ImGui (the mouse left every window): the editor
        // window's, moved to where that window is.
        const Vector2 mouse = InputManager::GetMousePosition();
        const ImVec2 origin = ImGui::GetCurrentContext() != nullptr ? ImGui::GetMainViewport()->Pos : ImVec2(0.0f, 0.0f);
        return {mouse.x + origin.x, mouse.y + origin.y};
    }

    namespace {
        const ImGuiViewport* ViewportOfWindow(const ImGuiID windowID) {
            const ImGuiWindow* window = windowID != 0 ? ImGui::FindWindowByID(windowID) : nullptr;
            return window != nullptr && window->Viewport != nullptr ? window->Viewport : ImGui::GetMainViewport();
        }
    }

    SDL_Window* PanelSdlWindow(const ImGuiID windowID) {
        if (ImGui::GetCurrentContext() == nullptr) return Editor::GetWindow();

        // The SDL3 backend keeps each OS window's SDL ID as its handle.
        const ImGuiViewport* viewport = ViewportOfWindow(windowID);
        SDL_Window* window = SDL_GetWindowFromID(static_cast<SDL_WindowID>(reinterpret_cast<intptr_t>(viewport->PlatformHandle)));
        return window != nullptr ? window : Editor::GetWindow();
    }

    Vector2 MouseInPanelWindow(const ImGuiID windowID) {
        const Vector2 mouse = EditorMousePosition();
        if (ImGui::GetCurrentContext() == nullptr) return mouse;

        const ImVec2 origin = ViewportOfWindow(windowID)->Pos;
        return {mouse.x - origin.x, mouse.y - origin.y};
    }

    ImGuiID ScenePanelWindowID() {
        static const ImGuiID id = ImHashStr(SCENE_PANEL_WINDOW_NAME);
        return id;
    }

    namespace {
        // A FocusEditorPanel request, applied on the next ImGui frame.
        std::optional<EditorPanel> pendingPanelFocus;

        // The panel the mouse was over (0: none) when no button was down.
        ImGuiID lastHoveredPanel = 0;
    }

    void FocusEditorPanel(const EditorPanel panel) {
        keyboardPanel = panel;
        pendingPanelFocus = panel;
        if (panel != EditorPanel::UI) uiPanelMaximized = false;
    }

    void ShowUIPanel() {
        uiPanelVisible = true;
        FocusEditorPanel(EditorPanel::UI);
    }

    namespace {
        // A ShowEditorPanel / ShowInspector request, applied once the panel
        // has been drawn.
        bool editorPanelShowPending = false;
        bool inspectorShowPending = false;

        // Selects a panel's tab and lifts a floating panel above other
        // floating windows. No FocusWindow: the focused window and the
        // keyboard panel stay as they are.
        void ApplyShowPanel(const char* windowName) {
            ImGuiWindow* window = ImGui::FindWindowByName(windowName);
            if (window == nullptr) return;

            ImGuiDockNode* node = window->DockIsActive ? window->DockNode : nullptr;
            if (node != nullptr && node->TabBar != nullptr) node->TabBar->NextSelectedTabId = window->TabId;

            // ImGui re-selects the focused window's tab every frame, so a
            // focused tab in the same node (a clicked Inspector) would take
            // it straight back. Its tab is hidden now: drop the focus rather
            // than moving it to the shown panel, which would give it the
            // arrow keys (keyboard nav). The Map / Scene keys don't follow
            // ImGui focus.
            if (node != nullptr) {
                const ImGuiWindow* focused = GImGui->NavWindow;
                if (focused != nullptr && focused->RootWindow != window && focused->RootWindow->DockNode == node)
                    ImGui::FocusWindow(nullptr);
            }

            // Docked into the main dock space: it's already level with its
            // neighbours, and lifting the dock space host would cover the
            // floating windows. A floating window or dock node comes up.
            if (node == nullptr) ImGui::BringWindowToDisplayFront(window);
            else if (const ImGuiDockNode* root = ImGui::DockNodeGetRootNode(node); !root->IsDockSpace() && root->HostWindow != nullptr)
                ImGui::BringWindowToDisplayFront(root->HostWindow);
        }
    }

    void ShowEditorPanel() {
        editorPanelVisible = true;
        editorPanelShowPending = true;
    }

    // The Inspector always stays open, so this only brings it to the front.
    void ShowInspector() {
        inspectorShowPending = true;
    }

    void UpdateKeyboardPanel(const bool sceneRunning) {
        const auto available = [sceneRunning](const EditorPanel panel) {
            return panel == EditorPanel::Map || (panel == EditorPanel::Scene ? sceneRunning : uiPanelVisible);
        };
        const auto windowIDOf = [](const EditorPanel panel) {
            return panel == EditorPanel::Scene ? ScenePanelWindowID() : panel == EditorPanel::UI ? uiPanelWindowID : mapPanelWindowID;
        };

        if (!available(keyboardPanel)) keyboardPanel = EditorPanel::Map;
        if (pendingPanelFocus.has_value() && !available(*pendingPanelFocus)) pendingPanelFocus.reset();

        if (pendingPanelFocus.has_value()) {
            // By name: the UI panel may never have had its tab in front yet.
            // Closed until now, it has to be drawn once first.
            ImGuiWindow* window = *pendingPanelFocus == EditorPanel::UI && !uiPanelMaximized ? ImGui::FindWindowByName(UI_PANEL_WINDOW_NAME)
                                                                                             : ImGui::FindWindowByID(windowIDOf(*pendingPanelFocus));
            if (window == nullptr || window->WasActive || *pendingPanelFocus != EditorPanel::UI) {
                if (window != nullptr) ImGui::FocusWindow(window);
                if (window != nullptr || *pendingPanelFocus != EditorPanel::UI) pendingPanelFocus.reset();
            }
        }

        // Not mid-drag: a drag that started over one panel keeps the keys
        // until it is let go.
        if (ImGui::IsAnyMouseDown()) return;

        // Hovering the toolbar over a panel isn't the panel.
        const ImGuiWindow* hovered = GImGui->HoveredWindow;
        const ImGuiID hoveredID = hovered != nullptr ? hovered->ID : 0;

        ImGuiID hoveredPanel = 0;
        EditorPanel panelUnderMouse = EditorPanel::Map;
        for (const EditorPanel panel : {EditorPanel::Map, EditorPanel::Scene, EditorPanel::UI}) {
            if (hoveredID == 0 || !available(panel) || hoveredID != windowIDOf(panel)) continue;
            hoveredPanel = hoveredID;
            panelUnderMouse = panel;
        }

        // Only on entering a panel, so the Runtime Editor button (or palette
        // command) used with the mouse over the map hands the keys to the 3D view until the mouse moves there
        // or back.
        if (hoveredPanel != 0 && hoveredPanel != lastHoveredPanel) keyboardPanel = panelUnderMouse;

        lastHoveredPanel = hoveredPanel;
    }

    void DrawEditorUI() {
        const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);

        DrawEditorMenuBar();
        DrawStatusBar();
        const ImGuiID dockSpaceID = DrawDockSpaceHost();
        DrawMapPanel(dockSpaceID);
        DrawDockedUIPanel(dockSpaceID);
        SubmitCanvasEntityDragSource();
        DrawCanvasPickUI();

        Level &level = LevelManager::CurrentLevel();

        if (editorPanelVisible) DrawEditorPanel();

        // After the Begin above, so a panel just reopened exists.
        if (editorPanelShowPending) {
            editorPanelShowPending = false;
            ApplyShowPanel("###EditorPanel");
        }

        // ---- Inspector ----------------------------------------------------
        // Each inspector is a window of its own, so they stay up even when
        // the Editor Panel is hidden.
        DrawSelectionInspectors(level);

        if (inspectorShowPending) {
            inspectorShowPending = false;
            ApplyShowPanel((std::string("###") + MAP_INSPECTOR_WINDOW_ID).c_str());
        }

        // ---- Other panels -------------------------------------------------
        if (worldSettingsVisible) DrawWorldSettings();
        if (hierarchyVisible) DrawHierarchyPanel(level);

        //if (editingEntity || editingSector || editingWall) // This cant work because of sector creation
        if (assetBrowserVisible) DrawAssetBrowserPanel();
        if (historyVisible) DrawHistoryPanel();
        Profiler::DrawMenu();

        // The 2D editor's actions that have no key of their own.
        static const bool paletteCommandsRegistered = [] {
            CommandPalette::Register("command_palette.command.obj_export", KEYSCOPE_MAP, &ShowObjExportDialog);
            CommandPalette::Register("command_palette.command.toggle_tag_explorer", KEYSCOPE_MAP, [] { tagExplorerVisible = !tagExplorerVisible; });
            CommandPalette::Register("command_palette.command.toggle_comments", KEYSCOPE_MAP, [] { commentsVisible = !commentsVisible; });
            CommandPalette::Register("command_palette.command.toggle_history", KEYSCOPE_MAP, [] { historyVisible = !historyVisible; });
            // The paint select brush has no way in any more (its toolbar
            // button went with the Map strip); kept for when it comes back.
            // CommandPalette::Register("command_palette.command.toggle_paint_select", KEYSCOPE_MAP, [] { paintSelectTool = !paintSelectTool; });

            static constexpr const char* VIEW_MODE_COMMANDS[] = {
                "command_palette.command.view_off",
                "command_palette.command.view_floor",
                "command_palette.command.view_ceiling",
                "command_palette.command.view_brightness",
                "command_palette.command.view_floor_height",
                "command_palette.command.view_ceiling_height",
                "command_palette.command.view_room_height",
            };
            static_assert(std::size(VIEW_MODE_COMMANDS) == static_cast<size_t>(TextureViewMode::Count));

            for (int mode = 0; mode < static_cast<int>(TextureViewMode::Count); ++mode)
                CommandPalette::Register(VIEW_MODE_COMMANDS[mode], KEYSCOPE_MAP, [mode] { textureViewMode = static_cast<TextureViewMode>(mode); });

            return true;
        }();
        (void)paletteCommandsRegistered;

        // Every canvas panel's: it runs the commands of whichever panel has
        // the keys, and switching hands them to another.
        const KeyBindScope paletteScope = keyboardPanel == EditorPanel::Scene ? KEYSCOPE_RUNTIME
                                        : keyboardPanel == EditorPanel::UI ? KEYSCOPE_UI : KEYSCOPE_MAP;
        CommandPalette::Draw(paletteScope, [](const KeyBindScope scope) {
            if (scope == KEYSCOPE_RUNTIME) FocusEditorPanel(EditorPanel::Scene);
            else if (scope == KEYSCOPE_MAP) FocusEditorPanel(EditorPanel::Map);
            else if (scope == KEYSCOPE_UI) ShowUIPanel();
        });

        if (tagExplorerVisible)
            TagExplorer::Draw(level, (Get("tag_explorer.title") + "###TagExplorer").c_str(), &tagExplorerVisible, &SelectAndShowObject);

        // A pin centres the view on itself; anything else is selected.
        if (commentsVisible)
            Comments::DrawPanel(level, (Get("comments.title") + "###Comments").c_str(), &commentsVisible, [](const EditorComment& comment) {
                if (comment.target == EditorCommentTarget::PIN) cameraPos = comment.position;
                else SelectAndShowObject(Comments::OwnerKindFor(comment.target), comment.targetID);
            });

        // ---- Sector-geometry rejection toast --------------------------------
        if (!lastGeometryError.empty()) {
            ShowNotification(lastGeometryError.c_str(), true);
            lastGeometryError.clear();
        }

        // ---- Toast notification -------------------------------------------
        DrawNotification(dt);
    }
} // namespace MapEditorInternal

namespace Editor {
    void OpenLevel(const std::string& levelName) {
        // Before saving: Save() rebuilds Editor::maps, which levelName may point into.
        const std::string cleanName = LevelSerialization::CleanLevelName(levelName);

        if (!currentMap.empty()) MapEditorInternal::Save(currentMap);
        MapEditorInternal::QueueLevelLoad(cleanName);
    }
}
