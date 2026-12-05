#ifndef TILKY_PROJECT_AUTOMAPSETTINGS_HPP
#define TILKY_PROJECT_AUTOMAPSETTINGS_HPP

// Project Settings > Automap: the engine's built-in top-down map, opened
// with a key while playing (ProjectSettings.json, "automap"). Read by the
// editor and the exported game alike; drawn by AutomapSystem.

#include <filesystem>

#include <SDL3/SDL_scancode.h>

#include <nlohmann/json_fwd.hpp>

#include "Headers/Math/Vector/Vector4.hpp"

namespace AutomapSettings {
    // ProjectSettings.json key, never change.
    inline constexpr const char* SETTINGS_KEY = "automap";

    // Which walls are on the map. Saved by name (REVEAL_NAMES).
    enum class Reveal : int {
        StartHidden = 0,            // only walls the player has seen (Doom)
        Everything = 1,             // every wall from the start
        EverythingExceptSecret = 2, // every wall but Secret ones, which show once seen
    };

    inline constexpr const char* REVEAL_NAMES[] = {"startHidden", "everything", "everythingExceptSecret"};
    inline constexpr int REVEAL_COUNT = 3;

    // Defaults are Doom's automap.
    struct Settings {
        SDL_Scancode key = SDL_SCANCODE_TAB; // SDL_SCANCODE_UNKNOWN: no automap
        // Move the open map around (it centres on the player again each time
        // it opens). SDL_SCANCODE_UNKNOWN: that direction has no key.
        SDL_Scancode panUp = SDL_SCANCODE_UP;
        SDL_Scancode panDown = SDL_SCANCODE_DOWN;
        SDL_Scancode panLeft = SDL_SCANCODE_LEFT;
        SDL_Scancode panRight = SDL_SCANCODE_RIGHT;
        bool showPlayer = true;
        bool showRotation = true; // the player marker is an arrow facing where they look, else a dot
        Vector4 wallColor = {1.0f, 0.0f, 0.0f, 1.0f};       // rgba 0..1
        Vector4 backgroundColor = {0.0f, 0.0f, 0.0f, 1.0f}; // rgba 0..1; alpha below 1 shows the game through
        bool showSectorTextures = false; // each sector's lowest floor texture under the walls
        bool showEntities = false;
        Reveal reveal = Reveal::StartHidden;
    };

    Settings& Current();

    // A project without ProjectSettings.json yet is new and gets the
    // defaults. One whose file has no "automap" (made before the automap
    // existed) gets them too, but with no key, so nothing it already does
    // with that key changes.
    bool LoadFromProjectSettings(const std::filesystem::path& settingsPath);
    void WriteToProjectSettings(nlohmann::json& settings);

    // Whether walls need the renderer's seen tracking under these settings.
    [[nodiscard]] bool TracksSeenWalls(const Settings& settings);
}

#endif
