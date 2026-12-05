#include "Headers/Project/AutomapSettings.hpp"

#include <string>

#include <SDL3/SDL_keyboard.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"

namespace AutomapSettings {
namespace {
    using json = nlohmann::json;

    Settings settings;

    json ColorToJson(const Vector4& color) {
        return json::array({color.x, color.y, color.z, color.w});
    }

    void ColorFromJson(const json& value, Vector4& color) {
        if (!value.is_array() || value.size() != 4) return;
        for (const json& channel : value) if (!channel.is_number()) return;
        color = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>(), value[3].get<float>()};
    }
}

Settings& Current() { return settings; }

bool LoadFromProjectSettings(const std::filesystem::path& settingsPath) {
    settings = {};

    try {
        if (!AssetFS::Exists(settingsPath)) return true; // a new project: Doom's automap

        std::string text;
        if (!AssetFS::ReadFile(settingsPath, text)) {
            spdlog::error("Failed to open project settings: {}", settingsPath.string());
            return false;
        }

        const json root = json::parse(text);
        const auto it = root.find(SETTINGS_KEY);
        if (it == root.end() || !it->is_object()) {
            // Made before the automap: it stays off until a key is given.
            settings.key = SDL_SCANCODE_UNKNOWN;
            return true;
        }

        const json& data = *it;

        // By name, as SDL calls it; "" = no key.
        if (const auto key = data.find("key"); key != data.end() && key->is_string()) {
            const std::string name = key->get<std::string>();
            settings.key = name.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(name.c_str());
        }

        settings.showPlayer = data.value("showPlayer", settings.showPlayer);
        settings.showRotation = data.value("showRotation", settings.showRotation);
        if (const auto color = data.find("wallColor"); color != data.end()) ColorFromJson(*color, settings.wallColor);
        if (const auto color = data.find("backgroundColor"); color != data.end()) ColorFromJson(*color, settings.backgroundColor);
        settings.showSectorTextures = data.value("showSectorTextures", settings.showSectorTextures);
        settings.showEntities = data.value("showEntities", settings.showEntities);

        const std::string reveal = data.value("reveal", std::string(REVEAL_NAMES[0]));
        for (int index = 0; index < REVEAL_COUNT; ++index)
            if (reveal == REVEAL_NAMES[index]) settings.reveal = static_cast<Reveal>(index);

        return true;
    }
    catch (const std::exception& error) {
        spdlog::error("Project settings: couldn't read \"{}\": {}", SETTINGS_KEY, error.what());
        return false;
    }
}

void WriteToProjectSettings(json& out) {
    const char* keyName = settings.key == SDL_SCANCODE_UNKNOWN ? "" : SDL_GetScancodeName(settings.key);

    out[SETTINGS_KEY] = {
        {"key", keyName != nullptr ? keyName : ""},
        {"showPlayer", settings.showPlayer},
        {"showRotation", settings.showRotation},
        {"wallColor", ColorToJson(settings.wallColor)},
        {"backgroundColor", ColorToJson(settings.backgroundColor)},
        {"showSectorTextures", settings.showSectorTextures},
        {"showEntities", settings.showEntities},
        {"reveal", REVEAL_NAMES[static_cast<int>(settings.reveal)]},
    };
}

bool TracksSeenWalls(const Settings& current) {
    return current.key != SDL_SCANCODE_UNKNOWN && current.reveal != Reveal::Everything;
}
}
