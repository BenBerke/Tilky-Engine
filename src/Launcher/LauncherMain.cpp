//
// Created by berke on 5/3/2026.
//

#include <iostream>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <chrono>
#include <spdlog/sinks/basic_file_sink.h>

#include "Headers/Launcher/LauncherApp.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "spdlog/spdlog.h"
#include "spdlog/sinks/stdout_color_sinks.h"
// #include "spdlog/sinks/rotating_file_sink.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
    // Central definition of what a fresh launcher-variables file looks like, used both
    // when the file is missing and when it fails to parse. Keeping this in one place
    // means the two fallback paths in main() can never quietly drift apart.
    json DefaultLauncherVariables() {
        return {
            {"lang", "en"},
            {"projectCount", 0},
            {"window", {{"width", 1080}, {"height", 960}}},
            {"sortMode", "recent"},
            {"importedProjects", json::array()},
            {"projectMeta", json::object()},
            {"storageFolder", ""},
            {"proxyEnabled", false},
            {"proxyUrl", ""}
        };
    }

    bool RepairLauncherVariables(json& data) {
        const json defaults = DefaultLauncherVariables();
        bool repaired = false;

        if (!data.is_object()) {
            data = defaults;
            return true;
        }

        const auto repairField = [&](const char* key, const auto& validator) {
            if (!data.contains(key) || !validator(data[key])) {
                data[key] = defaults[key];
                repaired = true;
            }
        };

        repairField("lang", [](const json& value) {
            return value.is_string();
        });

        repairField("projectCount", [](const json& value) {
            return value.is_number_integer();
        });

        repairField("sortMode", [](const json& value) {
            return value.is_string();
        });

        repairField("importedProjects", [](const json& value) {
            return value.is_array();
        });

        repairField("projectMeta", [](const json& value) {
            return value.is_object();
        });

        repairField("storageFolder", [](const json& value) {
            return value.is_string();
        });

        repairField("proxyEnabled", [](const json& value) {
            return value.is_boolean();
        });

        repairField("proxyUrl", [](const json& value) {
            return value.is_string();
        });

        if (!data.contains("window") || !data["window"].is_object()) {
            data["window"] = defaults["window"];
            repaired = true;
        }
        else {
            if (!data["window"].contains("width") ||
                !data["window"]["width"].is_number_integer()) {
                data["window"]["width"] = defaults["window"]["width"];
                repaired = true;
                }

            if (!data["window"].contains("height") ||
                !data["window"]["height"].is_number_integer()) {
                data["window"]["height"] = defaults["window"]["height"];
                repaired = true;
                }
        }

        return repaired;
    }
}

bool WriteLauncherVariablesJson(const json &launcherVariablesData) {
    const fs::path launcherVarsPath = ProjectManager::GetLauncherVariables();

    try {
        fs::create_directories(launcherVarsPath.parent_path());
    } catch (std::exception &e) {
        spdlog::critical("Could not create launcher variables folder {}", e.what());
        return false;
    }

    std::ofstream file(launcherVarsPath);

    if (!file.is_open()) {
        spdlog::critical("Failed to open launcher variables file for writing");
        return false;
    }

    file << launcherVariablesData.dump(4);
    file.close();

    return true;
}

#include <SDL3/SDL_main.h>

int main(int argc, char** argv) {
    // Load the stable launcher configuration before resolving user data paths.
    // The selected storage folder affects projects, engine versions, caches and logs.
    json bootstrapVariables = DefaultLauncherVariables();
    {
        std::ifstream bootstrapFile(ProjectManager::GetLauncherVariables());
        if (bootstrapFile.is_open()) {
            try {
                bootstrapFile >> bootstrapVariables;
                if (!bootstrapVariables.is_object()) bootstrapVariables = DefaultLauncherVariables();
            } catch (const std::exception&) {
                bootstrapVariables = DefaultLauncherVariables();
            }
        }
    }

    if (bootstrapVariables.contains("storageFolder") && bootstrapVariables["storageFolder"].is_string()) {
        const std::string storageFolder = bootstrapVariables["storageFolder"].get<std::string>();
        if (!storageFolder.empty()) ProjectManager::SetEngineFolderOverride(fs::path(storageFolder));
    }

    const fs::path projectsPath = ProjectManager::GetDefaultProjectsFolder();

    fs::path logPath = projectsPath.parent_path() / "Logs" / "launcher_log.txt";

    try {
        fs::create_directories(logPath.parent_path());

        auto consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
        consoleSink->set_level(spdlog::level::trace);

        // Rotating file sink instead of a truncating one: each launch starts a fresh
        // launcher_log.txt (rotate_on_open = true) but the last few runs are kept as
        // launcher_log.1.txt, launcher_log.2.txt, etc., so a crash can still be diagnosed
        // after the fact instead of being wiped by the very next launch.
        // constexpr size_t maxLogFileSize = 5 * 1024 * 1024; // 5 MB
        // constexpr size_t maxLogFileCount = 3;
        // auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
        //     logPath.string(), maxLogFileSize, maxLogFileCount, /*rotate_on_open=*/true);

        // BASIC SINK FILE BECAUSE WE DONT NEED ROTATING RIGHT NOW
        auto fileSink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(),true);

        std::vector<spdlog::sink_ptr> sinks{consoleSink, fileSink};
        auto logger = std::make_shared<spdlog::logger>("Launcher", sinks.begin(), sinks.end());

        spdlog::set_default_logger(logger);

        spdlog::flush_on(spdlog::level::warn);
    } catch (const spdlog::spdlog_ex &ex) {
        std::cerr << ex.what() << std::endl;
    }

    spdlog::info("Engine started");

    try {
        fs::create_directories(projectsPath);
        spdlog::info("Projects folder ready at: {}", projectsPath.string());
    }
    catch (std::exception &e) {
        spdlog::critical("Failed to create projects directory {}", e.what());
        return 1;
    }

    // Launcher variables JSON (language, window geometry, sort mode, imported projects,
    // and per-project pin/last-opened metadata all live in this one file).
    const fs::path launcherVarsPath = ProjectManager::GetLauncherVariables();

    try {
        fs::create_directories(launcherVarsPath.parent_path());
    } catch (std::exception &e) {
        spdlog::critical("Could not create launcher variables folder {}", e.what());
        return 1;
    }

    json launcherVariablesData;

    std::ifstream launcherVars(launcherVarsPath);

    if (launcherVars.is_open()) {
        try {
            launcherVars >> launcherVariablesData;

            if (RepairLauncherVariables(launcherVariablesData)) {
                spdlog::warn("Invalid launcher variables were repaired and reset to safe values");

                WriteLauncherVariablesJson(launcherVariablesData);
            }
        }
        catch (const std::exception& e) {
            spdlog::warn("Launcher variables could not load. Falling back to defaults: {}", e.what());

            launcherVariablesData = DefaultLauncherVariables();
            WriteLauncherVariablesJson(launcherVariablesData);
        }

        launcherVars.close();
    }
    else {
        launcherVariablesData = DefaultLauncherVariables();

        std::ofstream varFile(launcherVarsPath);

        if (varFile.is_open()) {
            varFile << launcherVariablesData.dump(4);
            varFile.close();

            spdlog::info("Created launcher vars at: {}", launcherVarsPath.string());
        }
        else  spdlog::critical("Failed to create launcher variables at: {}", launcherVarsPath.string());
    }

    int exitCode = 0;

    LauncherApp::Destroy();

    // Everything below can touch the filesystem, SDL, or a scripted project file, so it's
    // wrapped in one top-level handler: an uncaught exception now gets logged (to the file
    // sink too, not just a console window that vanishes on a GUI app) instead of silently
    // crashing with no diagnostic trail.
    try {
        LauncherApp::Start(launcherVariablesData);
        spdlog::info("Starting the launcher app");

        while (!LauncherApp::QuitRequested()) LauncherApp::Update();

        spdlog::info("Quitting the launcher app");

        const fs::path projectToOpen = LauncherApp::GetPendingProjectToOpen();

        launcherVariablesData["lang"] = Localisation::CurrentLanguage();

        if (!WriteLauncherVariablesJson(launcherVariablesData))
            spdlog::warn("Failed to persist launcher variables on exit");

        if (!projectToOpen.empty()) {
            spdlog::info("Opening project at {}", projectToOpen.string());

            if (!ProjectManager::OpenProject(projectToOpen)) {
                // Shouldn't normally happen - the launcher UI only offers "Open" once
                // EngineVersionManager reports the project's pinned version as
                // installed - but ProjectManager::OpenProject() re-checks before
                // launching, so surface it rather than silently discarding a failure.
                spdlog::critical("Failed to open project at {} (see the preceding log line for why)", projectToOpen.string());
                exitCode = 1;
            }
        }
        else spdlog::info("Launcher closed without selecting a project");
    }
    catch (const std::exception &e) {
        spdlog::critical("Unhandled exception in launcher: {}", e.what());
        exitCode = 1;
    }
    catch (...) {
        spdlog::critical("Unhandled non-standard exception in launcher");
        exitCode = 1;
    }

    return exitCode;
}