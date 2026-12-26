#include "Headers/Project/DefaultAssets.hpp"

#include <utility>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/Event.hpp"

namespace DefaultAssets {
namespace {
    using json = nlohmann::json;

    Settings settings;

    enum class Kind { SOUND, FONT, TEXTURE };

    struct Field {
        const char* key; // ProjectSettings.json name, never change
        std::string Settings::* member;
        Kind kind;
    };

    constexpr Field FIELDS[] = {
        {"doorOpenSound", &Settings::doorOpenSound, Kind::SOUND},
        {"doorCloseSound", &Settings::doorCloseSound, Kind::SOUND},
        {"lockedSound", &Settings::lockedSound, Kind::SOUND},
        {"liftStartSound", &Settings::liftStartSound, Kind::SOUND},
        {"liftStopSound", &Settings::liftStopSound, Kind::SOUND},
        {"teleportSound", &Settings::teleportSound, Kind::SOUND},
        {"buttonHoverSound", &Settings::buttonHoverSound, Kind::SOUND},
        {"buttonClickSound", &Settings::buttonClickSound, Kind::SOUND},
        {"uiTextFont", &Settings::uiTextFont, Kind::FONT},
        {"sectorWallTopTexture", &Settings::sectorWallTopTexture, Kind::TEXTURE},
        {"sectorWallBottomTexture", &Settings::sectorWallBottomTexture, Kind::TEXTURE},
        {"sectorCeilingTexture", &Settings::sectorCeilingTexture, Kind::TEXTURE},
        {"sectorFloorTexture", &Settings::sectorFloorTexture, Kind::TEXTURE},
        {"doorTexture", &Settings::doorTexture, Kind::TEXTURE},
        {"doorTrackTexture", &Settings::doorTrackTexture, Kind::TEXTURE},
        {"doorCeilingTexture", &Settings::doorCeilingTexture, Kind::TEXTURE},
        {"doorFloorTexture", &Settings::doorFloorTexture, Kind::TEXTURE},
    };

    bool Rename(const Kind kind, const std::string& oldReference, const std::string& newReference) {
        bool changed = false;
        for (const Field& field : FIELDS) {
            std::string& value = settings.*field.member;
            if (field.kind != kind || value != oldReference) continue;
            value = newReference;
            changed = true;
        }
        return changed;
    }
}

Settings& Current() { return settings; }

bool LoadFromProjectSettings(const std::filesystem::path& settingsPath) {
    settings = {};

    try {
        if (!AssetFS::Exists(settingsPath)) return true;

        std::string text;
        if (!AssetFS::ReadFile(settingsPath, text)) {
            spdlog::error("Failed to open project settings: {}", settingsPath.string());
            return false;
        }

        const json root = json::parse(text);
        const auto it = root.find(SETTINGS_KEY);
        if (it == root.end() || !it->is_object()) return true; // older project: no defaults

        for (const Field& field : FIELDS)
            if (const auto value = it->find(field.key); value != it->end() && value->is_string())
                settings.*field.member = value->get<std::string>();
        return true;
    }
    catch (const std::exception& error) {
        spdlog::error("Project settings: couldn't read \"{}\": {}", SETTINGS_KEY, error.what());
        return false;
    }
}

void WriteToProjectSettings(json& out) {
    json data = json::object();
    for (const Field& field : FIELDS) data[field.key] = settings.*field.member;
    out[SETTINGS_KEY] = std::move(data);
}

void ApplyTo(PayloadDispatchSectorDoor& door) {
    door.openSound = settings.doorOpenSound;
    door.closeSound = settings.doorCloseSound;
    door.lockedSound = settings.lockedSound;
}

void ApplyTo(PayloadDispatchSectorLift& lift) {
    lift.startSound = settings.liftStartSound;
    lift.stopSound = settings.liftStopSound;
    lift.lockedSound = settings.lockedSound;
}

void ApplyTo(TeleportSettings& teleport) {
    teleport.sound = settings.teleportSound;
}

void ApplyTo(ComponentUIText& text) {
    text.font = settings.uiTextFont;
}

void ApplyTo(ComponentUIButton& button) {
    button.hoverSound = settings.buttonHoverSound;
    button.clickSound = settings.buttonClickSound;
}

void ApplyTo(ComponentUIToggle& toggle) {
    toggle.hoverSound = settings.buttonHoverSound;
    toggle.clickSound = settings.buttonClickSound;
}

bool RenameSoundReference(const std::string& oldReference, const std::string& newReference) {
    return Rename(Kind::SOUND, oldReference, newReference);
}

bool RenameFontReference(const std::string& oldReference, const std::string& newReference) {
    return Rename(Kind::FONT, oldReference, newReference);
}

bool RenameTextureReference(const std::string& oldReference, const std::string& newReference) {
    return Rename(Kind::TEXTURE, oldReference, newReference);
}
}
