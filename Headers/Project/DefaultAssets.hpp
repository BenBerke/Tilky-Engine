#ifndef TILKY_PROJECT_DEFAULTASSETS_HPP
#define TILKY_PROJECT_DEFAULTASSETS_HPP

// Project Settings > Default Assets: assets the editor fills in when a new
// object is made (ProjectSettings.json, "defaultAssets"). Only new objects
// get them; existing ones keep what they have. Editor-only: the exported game
// never reads them, and they don't make anything Always Loaded.

#include <filesystem>
#include <string>

#include <nlohmann/json_fwd.hpp>

struct PayloadDispatchSectorDoor;

namespace DefaultAssets {
    // ProjectSettings.json key, never change.
    inline constexpr const char* SETTINGS_KEY = "defaultAssets";

    struct Settings {
        // Sounds (paths in Assets, as the asset fields store them); empty: none.
        std::string doorOpenSound;
        std::string doorCloseSound;
    };

    Settings& Current();
    bool LoadFromProjectSettings(const std::filesystem::path& settingsPath);
    void WriteToProjectSettings(nlohmann::json& settings);

    // A new Door dispatch: the default open / close sounds.
    void ApplyTo(PayloadDispatchSectorDoor& door);

    // A sound was renamed or moved. True if a default named it.
    bool RenameSoundReference(const std::string& oldReference, const std::string& newReference);
}

#endif
