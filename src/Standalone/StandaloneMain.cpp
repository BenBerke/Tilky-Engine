//
// StandaloneMain.cpp
//

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Engine/WadRebuild.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Project/AssetSets.hpp"
#include "Headers/Project/AutomapSettings.hpp"
#include "Headers/Project/MessageTemplates.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"
#include "Headers/Runtime/RuntimeSession.hpp"
#include "Headers/TagRegistry.hpp"
#include "Headers/GlobalEventVariables.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include "tracy/Tracy.hpp"

int main(int argc, char* argv[]) {
    // An exported game reads everything from its encrypted Data.pak; a
    // runtime that was never exported (no key patched in) reads from disk.
    // A .pak dropped on the executable (its first argument) is played
    // instead of the one beside it. SDL hands argv over as UTF-8.
    fs::path droppedPack;
    if (argc >= 2 && argv[1] != nullptr) {
        const fs::path argument(reinterpret_cast<const char8_t*>(argv[1]));
        std::string extension = argument.extension().string();
        std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::error_code ec;
        if (extension == ".pak") droppedPack = fs::absolute(argument, ec);
        if (ec) droppedPack = argument;
    }

    std::string packError;
    if (AssetFS::MountExportedPack(ProjectManager::GetEngineBasePath(), &packError, droppedPack) == AssetFS::MountResult::Failed) {
        std::cerr << packError << "\n";
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Can't start the game", packError.c_str(), nullptr);
        return 1;
    }

    const fs::path projectFile = ProjectManager::GetEngineBasePath() / "project.tilky";

    if (!AssetFS::IsFile(projectFile)) {
        std::cerr << "Missing project.tilky beside executable:\n" << projectFile.string() << "\n";
        return 1;
    }

    if (!ProjectManager::LoadProjectMetaData(projectFile)) {
        std::cerr << "Failed to load project metadata\n";
        return 1;
    }

    // Engine text the game itself shows (the no-camera screen).
    if (!Localisation::LoadLanguage("en"))
        std::cerr << "Failed to load the English localisation; engine text will show as <missing>\n";

    // Art from a copyrighted WAD isn't in Data.pak: rebuild it from the
    // player's own copy next to the executable, once, before anything loads.
    std::vector<WadRebuild::MissingWad> missing;
    bool freedoomAllowed = false;
    if (!WadRebuild::RebuildFromPlayerWads(ProjectManager::GetEngineBasePath(), missing, &freedoomAllowed)) {
        std::string list;
        for (const WadRebuild::MissingWad& wad : missing)
            list += "\n    " + wad.file + (wad.game.empty() ? std::string() : " (" + wad.game + ")");

        std::string message = Localisation::Get("game.wad_missing.text");
        if (const std::size_t at = message.find("%s"); at != std::string::npos) message.replace(at, 2, list);
        if (freedoomAllowed) message += Localisation::Get("game.wad_missing.freedoom");

        std::cerr << message << "\n";
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, Localisation::Get("game.wad_missing.title").c_str(), message.c_str(), nullptr);
        return 1;
    }

    // Tag names, for entity:HasTag and Game.FindEntitiesWithTag.
    if (!TagRegistry::LoadFromProjectSettings(ProjectManager::GetProjectFolder() / "ProjectSettings.json"))
        std::cerr << "Failed to load ProjectSettings.json; tags won't be found by name\n";

    // Project-wide event variables, read by event conditions.
    if (!GlobalEventVariables::LoadFromProjectSettings(ProjectManager::GetProjectFolder() / "ProjectSettings.json"))
        std::cerr << "Failed to load global event variables from ProjectSettings.json\n";

    // The loading screen and its progress variable.
    if (!AssetSets::LoadFromProjectSettings(ProjectManager::GetProjectFolder() / "ProjectSettings.json"))
        std::cerr << "Failed to load the asset loading settings from ProjectSettings.json\n";

    // The automap's key and look.
    if (!AutomapSettings::LoadFromProjectSettings(ProjectManager::GetProjectFolder() / "ProjectSettings.json"))
        std::cerr << "Failed to load the automap settings from ProjectSettings.json\n";

    // The looks messages can have.
    if (!MessageTemplates::LoadFromProjectSettings(ProjectManager::GetProjectFolder() / "ProjectSettings.json"))
        std::cerr << "Failed to load the message templates from ProjectSettings.json\n";

    // The post shaders every level starts with.
    if (!PostShaders::LoadFromProjectSettings(ProjectManager::GetProjectFolder() / "ProjectSettings.json"))
        std::cerr << "Failed to load the post shader settings from ProjectSettings.json\n";

    LevelSerialization::LevelExtraData extraData;

    if (!LevelManager::LoadStartLevel(&extraData)) {
        std::cerr << "Failed to load startup level for the project\n";
        return 1;
    }

    // Project Settings > Game Window: its title, or the project name.
    if (!RuntimeSession::Start(ProjectManager::GetGameWindowTitle())) {
        std::cerr << "Failed to start standalone runtime session.\n";
        return 1;
    }

    InputManager::Initialize(nullptr);

    while (!InputManager::QuitRequested() && !LevelSystem::QuitRequested()) {
        {
            ZoneScopedN("Input");
            InputManager::BeginFrame();
        }

        RuntimeSession::Update();

        // One frame for Tracy: everything since the last mark, swap included.
        FrameMark;
    }

    RuntimeSession::Shutdown();

    return 0;
}