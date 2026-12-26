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
struct PayloadDispatchSectorLift;
struct TeleportSettings;
struct ComponentUIText;
struct ComponentUIButton;
struct ComponentUIToggle;

namespace DefaultAssets {
    // ProjectSettings.json key, never change.
    inline constexpr const char* SETTINGS_KEY = "defaultAssets";

    struct Settings {
        // Sounds (paths in Assets, as the asset fields store them); empty: none.
        std::string doorOpenSound;
        std::string doorCloseSound;
        std::string lockedSound; // doors and lifts
        std::string liftStartSound;
        std::string liftStopSound;
        std::string teleportSound; // Teleport and Teleport Entities Inside
        std::string buttonHoverSound;
        std::string buttonClickSound;

        // Font (path in Assets, with its extension); empty: the engine's.
        std::string uiTextFont;

        // New sector textures (as the texture fields store them); empty: none.
        // Filled into the Editor Panel's New Sector Properties when the
        // project's settings load.
        std::string sectorWallTopTexture;
        std::string sectorWallBottomTexture;
        std::string sectorCeilingTexture;
        std::string sectorFloorTexture;

        // Make Door's textures (as the texture fields store them); empty:
        // that part keeps what it has. The window fills them in each time it
        // opens: door = walls with a sector behind them, track = one-sided
        // walls, ceiling / floor = the door floor's own surfaces.
        std::string doorTexture;
        std::string doorTrackTexture;
        std::string doorCeilingTexture;
        std::string doorFloorTexture;
    };

    Settings& Current();
    bool LoadFromProjectSettings(const std::filesystem::path& settingsPath);
    void WriteToProjectSettings(nlohmann::json& settings);

    // Fill a new object's fields with the defaults.
    void ApplyTo(PayloadDispatchSectorDoor& door);
    void ApplyTo(PayloadDispatchSectorLift& lift);
    void ApplyTo(TeleportSettings& teleport);
    void ApplyTo(ComponentUIText& text);
    void ApplyTo(ComponentUIButton& button);
    void ApplyTo(ComponentUIToggle& toggle); // the button sounds

    // An asset was renamed or moved. True if a default named it.
    bool RenameSoundReference(const std::string& oldReference, const std::string& newReference);
    bool RenameFontReference(const std::string& oldReference, const std::string& newReference);
    bool RenameTextureReference(const std::string& oldReference, const std::string& newReference);
}

#endif
