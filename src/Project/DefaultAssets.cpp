#include "Headers/Project/DefaultAssets.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Objects/Event.hpp"

namespace DefaultAssets {
namespace {
    using json = nlohmann::json;

    Settings settings;

    void ReadString(const json& data, const char* key, std::string& out) {
        if (const auto it = data.find(key); it != data.end() && it->is_string()) out = it->get<std::string>();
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

        ReadString(*it, "doorOpenSound", settings.doorOpenSound);
        ReadString(*it, "doorCloseSound", settings.doorCloseSound);
        return true;
    }
    catch (const std::exception& error) {
        spdlog::error("Project settings: couldn't read \"{}\": {}", SETTINGS_KEY, error.what());
        return false;
    }
}

void WriteToProjectSettings(json& out) {
    out[SETTINGS_KEY] = {
        {"doorOpenSound", settings.doorOpenSound},
        {"doorCloseSound", settings.doorCloseSound},
    };
}

void ApplyTo(PayloadDispatchSectorDoor& door) {
    door.openSound = settings.doorOpenSound;
    door.closeSound = settings.doorCloseSound;
}

bool RenameSoundReference(const std::string& oldReference, const std::string& newReference) {
    bool changed = false;
    for (std::string* sound : {&settings.doorOpenSound, &settings.doorCloseSound})
        if (*sound == oldReference) {
            *sound = newReference;
            changed = true;
        }
    return changed;
}
}
