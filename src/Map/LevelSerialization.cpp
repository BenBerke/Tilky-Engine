#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Engine/BuildVariant.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <unordered_set>
#include <vector>
#include <stdexcept>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include <nlohmann/json.hpp>

#include "Headers/Math/Geometry/Geometry.hpp"
#include "Headers/Objects/Loadables.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Objects/Sector.hpp"
#include "Headers/Objects/Wall.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScripting.hpp"

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {
    const char *ScriptValueTypeToString(const ScriptValueType type) {
        switch (type) {
            case ScriptValueType::Int: return "Int";
            case ScriptValueType::Float: return "Float";
            case ScriptValueType::Bool: return "Bool";
            case ScriptValueType::String: return "String";
            case ScriptValueType::Vector2: return "Vector2";
            case ScriptValueType::Vector3: return "Vector3";
            case ScriptValueType::Vector4: return "Vector4";
            case ScriptValueType::Enum: return "Enum";
            case ScriptValueType::Entity: return "Entity";
            case ScriptValueType::Component: return "Component";
            case ScriptValueType::Behaviour: return "Behaviour";
            case ScriptValueType::Asset: return "Asset";
            case ScriptValueType::Wall: return "Wall";
            case ScriptValueType::Sector: return "Sector";
        }

        return "Unknown";
    }

    ScriptValueType ScriptValueTypeFromString(const std::string &type) {
        if (type == "Int") return ScriptValueType::Int;
        if (type == "Float") return ScriptValueType::Float;
        if (type == "Bool") return ScriptValueType::Bool;
        if (type == "String") return ScriptValueType::String;
        if (type == "Vector2") return ScriptValueType::Vector2;
        if (type == "Vector3") return ScriptValueType::Vector3;
        if (type == "Vector4") return ScriptValueType::Vector4;
        if (type == "Enum") return ScriptValueType::Enum;
        if (type == "Entity") return ScriptValueType::Entity;
        if (type == "Component") return ScriptValueType::Component;
        if (type == "Behaviour") return ScriptValueType::Behaviour;
        if (type == "Asset") return ScriptValueType::Asset;
        if (type == "Wall") return ScriptValueType::Wall;
        if (type == "Sector") return ScriptValueType::Sector;

        return ScriptValueType::String;
    }

    // Serializes one field's runtime ScriptValue. Reference kinds
    // (Entity/Component/Behaviour) store only stable IDs - never a name,
    // never a pointer - so they resolve correctly even after the target
    // entity/script is renamed, and safely fail to resolve (nil in Lua, "None"
    // in the inspector) once the target no longer exists.
    json ScriptValueToJson(const ScriptValue &value) {
        json valueJson;

        std::visit(
            [&]<typename T0>(const T0 &typedValue) {
                using T = std::decay_t<T0>;

                if constexpr (std::is_same_v<T, int>) {
                    valueJson["type"] = "Int";
                    valueJson["value"] = typedValue;
                } else if constexpr (std::is_same_v<T, float>) {
                    valueJson["type"] = "Float";
                    valueJson["value"] = typedValue;
                } else if constexpr (std::is_same_v<T, bool>) {
                    valueJson["type"] = "Bool";
                    valueJson["value"] = typedValue;
                } else if constexpr (std::is_same_v<T, std::string>) {
                    valueJson["type"] = "String";
                    valueJson["value"] = typedValue;
                } else if constexpr (std::is_same_v<T, Vector2>) {
                    valueJson["type"] = "Vector2";
                    valueJson["value"] = {typedValue.x, typedValue.y};
                } else if constexpr (std::is_same_v<T, Vector3>) {
                    valueJson["type"] = "Vector3";
                    valueJson["value"] = {typedValue.x, typedValue.y, typedValue.z};
                } else if constexpr (std::is_same_v<T, Vector4>) {
                    valueJson["type"] = "Vector4";
                    valueJson["value"] = {typedValue.x, typedValue.y, typedValue.z, typedValue.w};
                } else if constexpr (std::is_same_v<T, EntityRefValue>) {
                    valueJson["type"] = "Entity";
                    valueJson["entityId"] = typedValue.entityId;
                    if (!typedValue.prefab.empty()) valueJson["prefab"] = typedValue.prefab;
                } else if constexpr (std::is_same_v<T, ComponentRefValue>) {
                    valueJson["type"] = "Component";
                    valueJson["entityId"] = typedValue.entityId;
                    valueJson["componentType"] = typedValue.componentType;
                    valueJson["instanceId"] = typedValue.instanceId;
                } else if constexpr (std::is_same_v<T, BehaviourRefValue>) {
                    valueJson["type"] = "Behaviour";
                    valueJson["entityId"] = typedValue.entityId;
                    valueJson["instanceId"] = typedValue.instanceId;
                } else if constexpr (std::is_same_v<T, AssetRefValue>) {
                    valueJson["type"] = "Asset";
                    valueJson["path"] = typedValue.path;
                } else if constexpr (std::is_same_v<T, WallRefValue>) {
                    valueJson["type"] = "Wall";
                    valueJson["wallId"] = typedValue.wallId;
                } else if constexpr (std::is_same_v<T, SectorRefValue>) {
                    valueJson["type"] = "Sector";
                    valueJson["sectorId"] = typedValue.sectorId;
                }
            },
            value
        );

        return valueJson;
    }

    // nlohmann::json's value(key, default) overload is for object keys, not
    // array indices, so Vector2/3/4 fields (stored as plain JSON arrays, same
    // convention as ComponentTransform::position elsewhere in this file) are
    // read back through this small bounds-checked helper instead.
    float JsonArrayFloat(const json &array, const std::size_t index) {
        if (!array.is_array() || index >= array.size()) return 0.0f;
        return array[index].get<float>();
    }

    ScriptValue ScriptValueFromJson(const json &valueJson) {
        const std::string typeString = valueJson.value("type", "String");
        const ScriptValueType type = ScriptValueTypeFromString(typeString);

        switch (type) {
            case ScriptValueType::Int:
                return valueJson.value("value", 0);

            case ScriptValueType::Float:
                return valueJson.value("value", 0.0f);

            case ScriptValueType::Bool:
                return valueJson.value("value", false);

            case ScriptValueType::String:
                return valueJson.value("value", std::string{});

            // Enum fields are always stored as a plain int - the option
            // name<->value table lives in the script's schema, not in
            // serialized data.
            case ScriptValueType::Enum:
                return valueJson.value("value", 0);

            case ScriptValueType::Vector2: {
                const json &v = valueJson["value"];
                return Vector2{JsonArrayFloat(v, 0), JsonArrayFloat(v, 1)};
            }

            case ScriptValueType::Vector3: {
                const json &v = valueJson["value"];
                return Vector3{JsonArrayFloat(v, 0), JsonArrayFloat(v, 1), JsonArrayFloat(v, 2)};
            }

            case ScriptValueType::Vector4: {
                const json &v = valueJson["value"];
                return Vector4{JsonArrayFloat(v, 0), JsonArrayFloat(v, 1), JsonArrayFloat(v, 2), JsonArrayFloat(v, 3)};
            }

            case ScriptValueType::Entity:
                return EntityRefValue{valueJson.value("entityId", INVALID_ID), valueJson.value("prefab", std::string{})};

            case ScriptValueType::Component: {
                // References saved before components had instance IDs name
                // only (entity, type); they load empty and need reassigning.
                if (!valueJson.contains("instanceId")) return ComponentRefValue{};
                return ComponentRefValue{
                    valueJson.value("entityId", INVALID_ID),
                    valueJson.value("componentType", -1),
                    valueJson.value("instanceId", INVALID_COMPONENT_INSTANCE_ID)
                };
            }

            case ScriptValueType::Behaviour:
                return BehaviourRefValue{
                    valueJson.value("entityId", INVALID_ID),
                    valueJson.value("instanceId", INVALID_SCRIPT_INSTANCE_ID)
                };

            case ScriptValueType::Asset:
                return AssetRefValue{valueJson.value("path", std::string{})};

            case ScriptValueType::Wall:
                return WallRefValue{valueJson.value("wallId", INVALID_ID)};

            case ScriptValueType::Sector:
                return SectorRefValue{valueJson.value("sectorId", INVALID_ID)};
        }

        return std::string{};
    }

    json ScriptPublicValuesToJson(const std::unordered_map<std::string, ScriptValue> &publicValues) {
        json publicValuesJson = json::object();

        for (const auto &[name, value]: publicValues)
            publicValuesJson[name] = ScriptValueToJson(value);

        return publicValuesJson;
    }

    std::unordered_map<std::string, ScriptValue> ScriptPublicValuesFromJson(const json &publicValuesJson) {
        std::unordered_map<std::string, ScriptValue> publicValues;

        if (!publicValuesJson.is_object()) return publicValues;

        for (const auto &[name, valueJson]: publicValuesJson.items())
            publicValues[name] = ScriptValueFromJson(valueJson);

        return publicValues;
    }

    // The owner-agnostic part of one attached script. Shared by entity
    // scripts ("components"/"scripts", which add "ownerID") and sector
    // scripts ("sectors"[i]/"scripts", owned by the enclosing sector object).
    json ScriptAttachmentToJson(const ScriptAttachmentData &script) {
        return json{
            {"instanceID", script.instanceID},
            {"fileName", script.fileName},
            {"enabled", script.enabled},
            {"schemaHash", script.schemaHash},
            {"publicValues", ScriptPublicValuesToJson(script.publicValues)}
        };
    }

    // Loads everything ScriptAttachmentToJson writes except instanceID and
    // fileName, which the two callers treat differently.
    void ScriptAttachmentSettingsFromJson(const json &scriptJson, ScriptAttachmentData &script) {
        script.enabled = scriptJson.value("enabled", true);
        script.schemaHash = scriptJson.value("schemaHash", std::uint64_t{0});

        if (scriptJson.contains("publicValues"))
            script.publicValues = ScriptPublicValuesFromJson(scriptJson["publicValues"]);
        else script.publicValues.clear();
    }
}

namespace {
    ID LoadIDField(const json& object, const char* key, const ID fallback = INVALID_ID) {
        if (!object.contains(key)) return fallback;

        const json& value = object[key];

        if (value.is_number_integer()) {
            const std::int64_t signedValue = value.get<std::int64_t>();

            if (signedValue < 0)  return INVALID_ID;

            if (signedValue > static_cast<std::int64_t>(std::numeric_limits<ID>::max())) return fallback;

            return static_cast<ID>(signedValue);
        }

        if (value.is_number_unsigned()) {
            const std::uint64_t unsignedValue = value.get<std::uint64_t>();

            if (unsignedValue > static_cast<std::uint64_t>(std::numeric_limits<ID>::max())) return fallback;

            return static_cast<ID>(unsignedValue);
        }

        return fallback;
    }

    // A level's own event variables: [{id, name, value}]. Broken entries,
    // global-scope IDs and duplicates are skipped with a warning.
    // MessageStyle enums by name, in enum order, so files never depend on enum values.
    constexpr const char* kMessageAnchorNames[] = {
        "top_left", "top_center", "top_right",
        "middle_left", "center", "middle_right",
        "bottom_left", "bottom_center", "bottom_right"
    };
    constexpr const char* kMessageTextAlignNames[] = {"left", "center", "right"};

    template <typename Enum, size_t N>
    void ReadEnumByName(const json& j, const char* key, const char* const (&names)[N], Enum& out) {
        if (!j.contains(key)) return;
        const std::string name = j.at(key).get<std::string>();
        for (size_t i = 0; i < N; ++i)
            if (name == names[i]) {
                out = static_cast<Enum>(i);
                return;
            }
        spdlog::warn("worldSettings: unknown {} \"{}\", ignored", key, name);
    }

    constexpr std::pair<MusicSettings::Mode, const char*> kMusicModeNames[] = {
        {MusicSettings::ONCE, "once"},
        {MusicSettings::LOOP, "loop"},
        {MusicSettings::PING_PONG, "ping_pong"},
        {MusicSettings::SHUFFLE, "shuffle"}
    };

    const char* MusicModeName(const MusicSettings::Mode mode) {
        for (const auto& [value, name] : kMusicModeNames)
            if (value == mode) return name;
        return "loop";
    }

    json MusicSettingsToJson(const MusicSettings& music) {
        return {
            {"tracks", music.tracks},
            {"playOnStart", music.playOnStart},
            {"mode", MusicModeName(music.mode)},
            {"volume", music.volume},
            {"fade", music.fade},
            {"gap", music.gap}
        };
    }

    MusicSettings MusicSettingsFromJson(const json& j) {
        MusicSettings music;
        music.tracks = j.value("tracks", std::vector<std::string>{});
        music.playOnStart = j.value("playOnStart", true);
        if (j.contains("mode")) {
            const std::string mode = j.at("mode").get<std::string>();
            for (const auto& [value, name] : kMusicModeNames)
                if (mode == name) music.mode = value;
        }
        music.volume = j.value("volume", 1.0f);
        music.fade = j.value("fade", 0.0f);
        music.gap = j.value("gap", 0.0f);
        return music;
    }

    json MessageStyleToJson(const MessageStyle& style) {
        const auto vec2 = [](const Vector2& v) { return json::array({v.x, v.y}); };
        const auto vec4 = [](const Vector4& v) { return json::array({v.x, v.y, v.z, v.w}); };

        return {
            {"font", style.font},
            {"fontSize", style.fontSize},
            {"anchor", kMessageAnchorNames[static_cast<size_t>(style.anchor)]},
            {"offset", vec2(style.offset)},
            {"align", kMessageTextAlignNames[static_cast<size_t>(style.align)]},
            {"wrapWidth", style.wrapWidth},
            {"background", style.background},
            {"backgroundColor", vec4(style.backgroundColor)},
            {"backgroundTexture", style.backgroundTexture},
            {"padding", vec2(style.padding)},
            {"shadow", style.shadow},
            {"shadowColor", vec4(style.shadowColor)},
            {"shadowOffset", vec2(style.shadowOffset)},
            {"outline", style.outline},
            {"outlineColor", vec4(style.outlineColor)},
            {"outlineThickness", style.outlineThickness},
            {"fadeIn", style.fadeIn},
            {"fadeOut", style.fadeOut},
            {"stack", style.stack},
            {"maxMessages", style.maxMessages},
            {"spacing", style.spacing}
        };
    }

    // Missing fields keep their defaults; a bad one is skipped with a warning.
    MessageStyle MessageStyleFromJson(const json& j) {
        MessageStyle style;

        const auto read = [&](const char* key, auto&& apply) {
            if (!j.contains(key)) return;
            try { apply(j.at(key)); }
            catch (const std::exception& exception) {
                spdlog::warn("worldSettings: message style \"{}\" skipped: {}", key, exception.what());
            }
        };
        const auto vec2 = [](const json& v) { return Vector2{v.at(0).get<float>(), v.at(1).get<float>()}; };
        const auto vec4 = [](const json& v) {
            return Vector4{v.at(0).get<float>(), v.at(1).get<float>(), v.at(2).get<float>(), v.at(3).get<float>()};
        };

        read("font", [&](const json& v) { style.font = v.get<std::string>(); });
        read("fontSize", [&](const json& v) { style.fontSize = std::max(1.0f, v.get<float>()); });
        read("anchor", [&](const json&) { ReadEnumByName(j, "anchor", kMessageAnchorNames, style.anchor); });
        read("offset", [&](const json& v) { style.offset = vec2(v); });
        read("align", [&](const json&) { ReadEnumByName(j, "align", kMessageTextAlignNames, style.align); });
        read("wrapWidth", [&](const json& v) { style.wrapWidth = std::max(0.0f, v.get<float>()); });
        read("background", [&](const json& v) { style.background = v.get<bool>(); });
        read("backgroundColor", [&](const json& v) { style.backgroundColor = vec4(v); });
        read("backgroundTexture", [&](const json& v) { style.backgroundTexture = v.get<std::string>(); });
        read("padding", [&](const json& v) { style.padding = vec2(v); });
        read("shadow", [&](const json& v) { style.shadow = v.get<bool>(); });
        read("shadowColor", [&](const json& v) { style.shadowColor = vec4(v); });
        read("shadowOffset", [&](const json& v) { style.shadowOffset = vec2(v); });
        read("outline", [&](const json& v) { style.outline = v.get<bool>(); });
        read("outlineColor", [&](const json& v) { style.outlineColor = vec4(v); });
        read("outlineThickness", [&](const json& v) { style.outlineThickness = std::max(0.0f, v.get<float>()); });
        read("fadeIn", [&](const json& v) { style.fadeIn = std::max(0.0f, v.get<float>()); });
        read("fadeOut", [&](const json& v) { style.fadeOut = std::max(0.0f, v.get<float>()); });
        read("stack", [&](const json& v) { style.stack = v.get<bool>(); });
        read("maxMessages", [&](const json& v) { style.maxMessages = std::max(1, v.get<int>()); });
        read("spacing", [&](const json& v) { style.spacing = v.get<float>(); });

        return style;
    }

    void LoadEventVariables(const json& worldSettingsJson, WorldSettings& worldSettings) {
        worldSettings.eventVariables.clear();
        worldSettings.eventVariableNames.clear();
        worldSettings.eventVariableIdsByName.clear();
        worldSettings.nextEventVariableID = 1;

        if (!worldSettingsJson.contains("eventVariables")) return;

        const json& variables = worldSettingsJson.at("eventVariables");

        if (!variables.is_array()) {
            spdlog::warn("worldSettings: \"eventVariables\" is not an array, ignored");
            return;
        }

        // Never hand out an ID at or below one already saved, even if
        // nextEventVariableId is missing or too low.
        EventVariableID minimumNextId = 1;

        for (size_t i = 0; i < variables.size(); ++i) {
            try {
                const json& variable = variables[i];

                const auto id = variable.at("id").get<EventVariableID>();
                const auto name = variable.at("name").get<std::string>();
                const float value = variable.value("value", 0.0f);

                if (id == 0 || id >= FIRST_RESERVED_EVENT_VARIABLE) throw std::runtime_error("id is not a level event variable id");
                if (name.empty()) throw std::runtime_error("empty name");
                if (worldSettings.eventVariables.contains(id)) throw std::runtime_error("duplicate id");
                if (worldSettings.eventVariableIdsByName.contains(name)) throw std::runtime_error("duplicate name \"" + name + "\"");

                worldSettings.eventVariables[id] = value;
                worldSettings.eventVariableNames[id] = name;
                worldSettings.eventVariableIdsByName[name] = id;
                minimumNextId = std::max(minimumNextId, id + 1);
            }
            catch (const std::exception& exception) {
                spdlog::warn("worldSettings: skipped event variable {}: {}", i, exception.what());
            }
        }

        worldSettings.nextEventVariableID = std::max(
            worldSettingsJson.value("nextEventVariableId", minimumNextId), minimumNextId);
    }

    json SaveEventVariables(const WorldSettings& worldSettings) {
        json variables = json::array();

        for (const auto& [id, name] : worldSettings.eventVariableNames) {
            const auto value = worldSettings.eventVariables.find(id);

            variables.push_back({
                {"id", id},
                {"name", name},
                {"value", value != worldSettings.eventVariables.end() ? value->second : 0.0f}
            });
        }

        return variables;
    }

    // Object State ("state"): only written when it isn't 0, so objects that
    // never use it save as before. Kept in -128..127 on load.
    // "saveState" (Save Permanently) likewise, only when ticked.
    template <typename Object>
    void LoadObjectState(const json& objectJson, Object& object) {
        object.state = 0;
        const auto it = objectJson.find("state");
        if (it != objectJson.end() && it->is_number())
            object.state = static_cast<int8_t>(std::clamp(it->get<int>(), -128, 127));
        object.saveState = objectJson.value("saveState", false);
    }

    template <typename Object>
    void SaveObjectState(json& objectJson, const Object& object) {
        if (object.state != 0) objectJson["state"] = static_cast<int>(object.state);
        if (object.saveState) objectJson["saveState"] = true;
    }

    // Loads the "tagIds" array shared by sectors, walls and entities into
    // outTagIds (names live only in TagRegistry). A missing field produces
    // an empty vector; malformed entries (wrong JSON type) are skipped and
    // logged, keeping whatever parsed cleanly.
    void LoadTagIds(const json& objectJson, const char* kind, const ID objectId, std::vector<uint16_t>& outTagIds) {
        outTagIds.clear();

        if (!objectJson.contains("tagIds")) return;

        bool malformedEntry = false;

        if (objectJson.at("tagIds").is_array()) {
            for (const json& tagIdJson : objectJson.at("tagIds")) {
                if (tagIdJson.is_number_unsigned() || tagIdJson.is_number_integer())
                    outTagIds.push_back(tagIdJson.get<uint16_t>());
                else malformedEntry = true;
            }
        } else malformedEntry = true;

        if (malformedEntry)
            spdlog::warn("{} {}: malformed tag data - invalid entries were skipped", kind, objectId);
    }

    void SetError(std::string* errorMessage, const std::string& message) {
        if (errorMessage != nullptr) {
            *errorMessage = message;
        }
    }

    ALenum ValidateDistanceModel(const int model) {
        switch (model) {
            case AL_INVERSE_DISTANCE:
            case AL_INVERSE_DISTANCE_CLAMPED:
            case AL_LINEAR_DISTANCE:
            case AL_LINEAR_DISTANCE_CLAMPED:
            case AL_EXPONENT_DISTANCE:
            case AL_EXPONENT_DISTANCE_CLAMPED:
            case AL_NONE: return static_cast<ALenum>(model);
            default: return AL_INVERSE_DISTANCE_CLAMPED;
        }
    }

    void RebuildNextEntityID(Level& level) {
        ID highestID = 0;

        for (const Entity& entity : level.entities) {
            highestID = std::max(highestID, entity.id);
        }

        level.nextEntityID = std::max(level.nextEntityID, highestID + 1);
    }

    void LoadExtraData(const json& levelData, LevelSerialization::LevelExtraData* outExtraData) {
        if (outExtraData == nullptr) return;

        *outExtraData = LevelSerialization::LevelExtraData{};
    }

    void SaveExtraData(json &levelData, const LevelSerialization::LevelExtraData *extraData) {
        if (extraData == nullptr) return;

        levelData["levelVars"] = json::object();
    }

    // Same [x, y, z] array form sector lights use.
    Vector3 LoadSkyColor(const json &skyJson, const char *field, const Vector3 &defaultValue) {
        if (!skyJson.contains(field)) return defaultValue;

        const json &vectorJson = skyJson.at(field);
        if (!vectorJson.is_array() || vectorJson.size() != 3) return defaultValue;

        return {vectorJson[0].get<float>(), vectorJson[1].get<float>(), vectorJson[2].get<float>()};
    }

    void LoadSky(const json &skyJson, SkySettings &sky) {
        sky = SkySettings{};

        if (const std::optional<SkyMode> mode = FindSkyModeByName(skyJson.value("mode", std::string())))
            sky.mode = *mode;

        sky.texture = skyJson.value("texture", std::string());

        if (skyJson.contains("cubemapFaces") && skyJson["cubemapFaces"].is_object()) {
            const json &facesJson = skyJson["cubemapFaces"];
            for (const SkyFaceInfo &face : SKY_FACES)
                sky.Face(face.face) = facesJson.value(face.name, std::string());
        }

        sky.rotation = skyJson.value("rotation", 0.0f);
        sky.rotationSpeed = skyJson.value("rotationSpeed", 0.0f);
        sky.horizonOffset = skyJson.value("horizonOffset", 0.0f);

        sky.tint = LoadSkyColor(skyJson, "tint", sky.tint);
        sky.fallbackColor = LoadSkyColor(skyJson, "fallbackColor", sky.fallbackColor);
    }

    json SaveSky(const SkySettings &sky) {
        json facesJson = json::object();
        for (const SkyFaceInfo &face : SKY_FACES) facesJson[face.name] = sky.Face(face.face);

        const SkyModeInfo *mode = FindSkyMode(sky.mode);

        return {
            {"mode", mode != nullptr ? mode->name : SKY_MODES[0].name},
            {"texture", sky.texture},
            {"cubemapFaces", facesJson},
            {"rotation", sky.rotation},
            {"rotationSpeed", sky.rotationSpeed},
            {"horizonOffset", sky.horizonOffset},
            {"tint", {sky.tint.x, sky.tint.y, sky.tint.z}},
            {"fallbackColor", {sky.fallbackColor.x, sky.fallbackColor.y, sky.fallbackColor.z}}
        };
    }

    // Defined with the rest of the event code below.
    void LoadEventsAndDispatches(const json& objectJson, const char* ownerKind, ID ownerID,
                                 std::vector<Event>& events, std::vector<Dispatch>& dispatches);
    void SaveEventsAndDispatches(json& objectJson, const std::vector<Event>& events, const std::vector<Dispatch>& dispatches);

    // A link to a .sectorpreset (SectorPreset.hpp) under "preset", only
    // there when linked.
    void SavePresetLink(json& objectJson, const SectorPresetLink& link) {
        if (!link.IsLinked()) return;
        objectJson["preset"] = {
            {"path", link.preset},
            {"overrides", link.overrides},
            {"added", link.added}
        };
    }

    void LoadPresetLink(const json& objectJson, SectorPresetLink& link) {
        if (!objectJson.contains("preset") || !objectJson["preset"].is_object()) return;
        const json& presetJson = objectJson["preset"];
        link.preset = presetJson.value("path", std::string{});
        link.overrides = presetJson.value("overrides", std::vector<std::string>{});
        link.added = presetJson.value("added", std::vector<std::string>{});
    }

    void LoadLevelStats(const json &levelData, Level &level) {
        if (!levelData.contains("levelStats") ||
            !levelData["levelStats"].is_object()) {
            return;
        }

        const json &levelStatsJson = levelData["levelStats"];

        if (levelStatsJson.contains("listenerSettings") && levelStatsJson["listenerSettings"].is_object()) {
            const json &listenerJson = levelStatsJson["listenerSettings"];
            ListenerSettings &listenerSettings = level.listenerSettings;

            listenerSettings.masterGain = listenerJson.value("masterGain", 1.0f);
            listenerSettings.dopplerFactor = listenerJson.value("dopplerFactor", 0.0f);
            listenerSettings.speedOfSound = listenerJson.value("speedOfSound", 343.3f);

            const int distanceModel = listenerJson.value(
                "distanceModel",
                static_cast<int>(AL_INVERSE_DISTANCE_CLAMPED)
            );

            listenerSettings.distanceModel = ValidateDistanceModel(distanceModel);
            listenerSettings.oneShotReferenceDistance = std::max(
                listenerJson.value("oneShotReferenceDistance", ListenerSettings{}.oneShotReferenceDistance), 0.0f);
            listenerSettings.oneShotMaxDistance = std::max(
                listenerJson.value("oneShotMaxDistance", ListenerSettings{}.oneShotMaxDistance),
                listenerSettings.oneShotReferenceDistance);

            listenerSettings.masterGain = std::max(0.0f, listenerSettings.masterGain);
            listenerSettings.dopplerFactor = std::max(0.0f, listenerSettings.dopplerFactor);
            listenerSettings.speedOfSound = std::max(1.0f, listenerSettings.speedOfSound);
        }

        if (levelStatsJson.contains("worldSettings") && levelStatsJson["worldSettings"].is_object()) {
            const json &worldSettingsJson = levelStatsJson["worldSettings"];
            WorldSettings &worldSettings = level.worldSettings;

            worldSettings.gravity = worldSettingsJson.value("gravity", 9.8f);
            worldSettings.maxPhysicsSubsteps = std::clamp(worldSettingsJson.value("maxPhysicsSubsteps", 8), 1, 64);
            worldSettings.lockCursorOnStart = worldSettingsJson.value("lockCursorOnStart", true);
            worldSettings.hideCursorOnStart = worldSettingsJson.value("hideCursorOnStart", true);

            LoadEventVariables(worldSettingsJson, worldSettings);
            worldSettings.messageStyle = worldSettingsJson.contains("messageStyle")
                ? MessageStyleFromJson(worldSettingsJson.at("messageStyle"))
                : MessageStyle{};
            worldSettings.music = worldSettingsJson.contains("music")
                ? MusicSettingsFromJson(worldSettingsJson.at("music"))
                : MusicSettings{};
            worldSettings.uiLayouts.clear();
            if (worldSettingsJson.contains("uiLayouts") && worldSettingsJson.at("uiLayouts").is_array())
                for (const json& layoutID : worldSettingsJson.at("uiLayouts"))
                    if (layoutID.is_number_integer()) worldSettings.uiLayouts.push_back(layoutID.get<std::uint64_t>());
            LoadEventsAndDispatches(worldSettingsJson, "Level", 0, worldSettings.events, worldSettings.dispatches);
        }

        if (levelStatsJson.contains("rendererSettings") && levelStatsJson["rendererSettings"].is_object()) {
            const json &rendererSettingsJson = levelStatsJson["rendererSettings"];
            RendererSettings &rendererSettings = level.rendererSettings;

            rendererSettings.textureSetting = rendererSettingsJson.value("textureSetting", PIXEL_ART_SHIMMERY);
            rendererSettings.wallContrast = std::clamp(
                rendererSettingsJson.value("wallContrast", RendererSettings{}.wallContrast),
                0.0f,
                MAX_WALL_CONTRAST
            );
            rendererSettings.distanceLightStart = std::max(
                rendererSettingsJson.value("distanceLightStart", RendererSettings{}.distanceLightStart), 0.0f);
            rendererSettings.distanceLightEnd = std::max(
                rendererSettingsJson.value("distanceLightEnd", RendererSettings{}.distanceLightEnd), 0.0f);
            rendererSettings.distanceLightDarkest = std::clamp(
                rendererSettingsJson.value("distanceLightDarkest", RendererSettings{}.distanceLightDarkest), 0.0f, 1.0f);
            rendererSettings.wallEdgeShading = std::clamp(
                rendererSettingsJson.value("wallEdgeShading", RendererSettings{}.wallEdgeShading), 0.0f, 1.0f);
            rendererSettings.maxParticles = std::max(rendererSettingsJson.value("maxParticles", RendererSettings{}.maxParticles), 0);
            rendererSettings.maxStains = std::max(rendererSettingsJson.value("maxStains", RendererSettings{}.maxStains), 0);
            rendererSettings.gatewayDepth = std::clamp(
                rendererSettingsJson.value("gatewayDepth", RendererSettings{}.gatewayDepth), 0, MAX_GATEWAY_DEPTH);
        }

        if (levelStatsJson.contains("sky") && levelStatsJson["sky"].is_object()) LoadSky(levelStatsJson["sky"], level.sky);
        else level.sky = SkySettings{};
    }

    void SaveLevelStats(json &levelData, const Level &level) {
        const ListenerSettings &listenerSettings = level.listenerSettings;
        const WorldSettings &worldSettings = level.worldSettings;
        const RendererSettings &rendererSettings = level.rendererSettings;

        levelData["levelStats"] = {
            {
                "listenerSettings", {
                    {"masterGain", listenerSettings.masterGain},
                    {"dopplerFactor", listenerSettings.dopplerFactor},
                    {"speedOfSound", listenerSettings.speedOfSound},
                    {"distanceModel", static_cast<int>(listenerSettings.distanceModel)},
                    {"oneShotReferenceDistance", listenerSettings.oneShotReferenceDistance},
                    {"oneShotMaxDistance", listenerSettings.oneShotMaxDistance}
                }
            },
            {
                "worldSettings", {
                    {"gravity", worldSettings.gravity},
                    {"maxPhysicsSubsteps", worldSettings.maxPhysicsSubsteps},
                    {"lockCursorOnStart", worldSettings.lockCursorOnStart},
                    {"hideCursorOnStart", worldSettings.hideCursorOnStart},
                    {"eventVariables", SaveEventVariables(worldSettings)},
                    {"nextEventVariableId", worldSettings.nextEventVariableID},
                    {"messageStyle", MessageStyleToJson(worldSettings.messageStyle)},
                    {"music", MusicSettingsToJson(worldSettings.music)},
                    {"uiLayouts", worldSettings.uiLayouts}
                }
            },
            {
                "rendererSettings", {
                    {"textureSetting", rendererSettings.textureSetting},
                    {"wallContrast", rendererSettings.wallContrast},
                    {"distanceLightStart", rendererSettings.distanceLightStart},
                    {"distanceLightEnd", rendererSettings.distanceLightEnd},
                    {"distanceLightDarkest", rendererSettings.distanceLightDarkest},
                    {"wallEdgeShading", rendererSettings.wallEdgeShading},
                    {"maxParticles", rendererSettings.maxParticles},
                    {"maxStains", rendererSettings.maxStains},
                    {"gatewayDepth", rendererSettings.gatewayDepth}
                }
            },
            {"sky", SaveSky(level.sky)}
        };

        SaveEventsAndDispatches(levelData["levelStats"]["worldSettings"], worldSettings.events, worldSettings.dispatches);
    }

    // An instance's link to its .prefab, saved on the entity as "prefab".
    json PrefabLinkToJson(const PrefabLink& link) {
        json components = json::array();
        for (const PrefabComponentLink& c : link.components)
            components.push_back({c.componentType, c.instanceID, c.prefabInstanceID});

        json removed = json::array();
        for (const PrefabRemovedComponent& r : link.removed)
            removed.push_back({r.componentType, r.prefabInstanceID});

        return {
            {"path", link.prefab},
            {"components", components},
            {"removed", removed},
            {"overrides", link.overrides}
        };
    }

    PrefabLink PrefabLinkFromJson(const json& linkJson) {
        PrefabLink link;
        link.prefab = linkJson.value("path", std::string{});

        if (linkJson.contains("components"))
            for (const json& c : linkJson["components"])
                link.components.push_back({c[0].get<int>(), c[1].get<std::uint64_t>(), c[2].get<std::uint64_t>()});

        if (linkJson.contains("removed"))
            for (const json& r : linkJson["removed"])
                link.removed.push_back({r[0].get<int>(), r[1].get<std::uint64_t>()});

        link.overrides = linkJson.value("overrides", std::vector<std::string>{});
        return link;
    }

    // ── Events and dispatches ───────────────────────────────────────────────
    // Saved as {"payload": {"type": <saveName>, ...fields}, "tag", ...}.
    // Every field is optional on load (missing = the struct's default); an
    // entry with an unknown type or a field of the wrong type is skipped
    // with a warning, and the rest of the level still loads.

    // Enum <-> name tables, so files never depend on enum values.
    template <typename Enum, size_t N>
    const char* EnumName(const std::pair<Enum, const char*> (&names)[N], const Enum value) {
        for (const auto& [enumValue, name] : names)
            if (enumValue == value) return name;
        return names[0].second;
    }

    template <typename Enum, size_t N>
    Enum EnumFromName(const std::pair<Enum, const char*> (&names)[N], const std::string& name) {
        for (const auto& [enumValue, enumName] : names)
            if (name == enumName) return enumValue;
        throw std::runtime_error("unknown value \"" + name + "\"");
    }

    constexpr std::pair<TagType, const char*> kTagTypeNames[] = {
        {TagType::INCLUDE, "include"}, {TagType::EXCLUDE, "exclude"}, {TagType::ALL, "all"}
    };

    constexpr std::pair<PayloadLineEntityCross::EntityCrossDirection, const char*> kCrossDirectionNames[] = {
        {PayloadLineEntityCross::FORWARD, "forward"},
        {PayloadLineEntityCross::BACKWARD, "backward"},
        {PayloadLineEntityCross::EITHER, "either"}
    };

    constexpr std::pair<SectorCollision, const char*> kSectorCollisionNames[] = {
        {SECTOR_FORCE_MOVE, "force_move"}, {SECTOR_STOP, "stop"}, {SECTOR_RETRACT, "retract"}, {SECTOR_DONT_MOVE, "dont_move"}
    };

    constexpr std::pair<Condition::ConditionType, const char*> kConditionTypeNames[] = {
        {Condition::NONE, "none"},
        {Condition::EQUAL, "equal"},
        {Condition::LESS_THAN, "less_than"},
        {Condition::GREATER_THAN, "greater_than"},
        {Condition::LESS_THAN_OR_EQUAL, "less_than_or_equal"},
        {Condition::GREATER_THAN_OR_EQUAL, "greater_than_or_equal"}
    };

    constexpr std::pair<PayloadDispatchChangeVariable::Operation, const char*> kVariableOperationNames[] = {
        {PayloadDispatchChangeVariable::SET, "set"},
        {PayloadDispatchChangeVariable::ADD, "add"},
        {PayloadDispatchChangeVariable::SUBTRACT, "subtract"},
        {PayloadDispatchChangeVariable::MULTIPLY, "multiply"},
        {PayloadDispatchChangeVariable::DIVIDE, "divide"}
    };

    constexpr std::pair<LineSide, const char*> kLineSideNames[] = {
        {LineSide::FRONT, "front"}, {LineSide::BACK, "back"}, {LineSide::EITHER, "either"}
    };

    constexpr std::pair<SectorSurfacePick, const char*> kSurfacePickNames[] = {
        {SectorSurfacePick::FLOOR, "floor"}, {SectorSurfacePick::CEILING, "ceiling"}, {SectorSurfacePick::BOTH, "both"}
    };

    constexpr std::pair<ToggleMode, const char*> kToggleModeNames[] = {
        {ToggleMode::ON, "on"}, {ToggleMode::OFF, "off"}, {ToggleMode::TOGGLE, "toggle"}
    };

    constexpr std::pair<TeleportTarget, const char*> kTeleportTargetNames[] = {
        {TeleportTarget::COORDINATES, "coordinates"},
        {TeleportTarget::ENTITY, "entity"},
        {TeleportTarget::SECTOR, "sector"}
    };

    constexpr std::pair<TeleportFacing, const char*> kTeleportFacingNames[] = {
        {TeleportFacing::SET, "set"},
        {TeleportFacing::KEEP, "keep"},
        {TeleportFacing::TARGET, "target"}
    };

    constexpr std::pair<KeyEventInput, const char*> kKeyEventInputNames[] = {
        {KeyEventInput::KEY, "key"},
        {KeyEventInput::MOUSE_LEFT, "mouse_left"},
        {KeyEventInput::MOUSE_RIGHT, "mouse_right"},
        {KeyEventInput::MOUSE_MIDDLE, "mouse_middle"},
        {KeyEventInput::MOUSE_BACK, "mouse_back"},
        {KeyEventInput::MOUSE_FORWARD, "mouse_forward"}
    };

    constexpr std::pair<RayType, const char*> kRayTypeNames[] = {
        {RayType::GENERAL, "general"},
        {RayType::INTERACT, "interact"},
        {RayType::LINE_OF_SIGHT, "line_of_sight"},
        {RayType::BULLET, "bullet"},
        {RayType::CUSTOM, "custom"}
    };

    constexpr std::pair<PayloadSectorMoveFinished::Reason, const char*> kMoveEndReasonNames[] = {
        {PayloadSectorMoveFinished::ANY, "any"},
        {PayloadSectorMoveFinished::REACHED, "reached"},
        {PayloadSectorMoveFinished::STOPPED, "stopped"},
        {PayloadSectorMoveFinished::RETRACTED, "retracted"}
    };

    constexpr std::pair<WallPiece, const char*> kWallPieceNames[] = {
        {WallPiece::TOP, "top"}, {WallPiece::MIDDLE, "middle"}, {WallPiece::BOTTOM, "bottom"}
    };

    constexpr std::pair<SectorHeightMode, const char*> kHeightModeNames[] = {
        {SectorHeightMode::ABSOLUTE_HEIGHT, "absolute"},
        {SectorHeightMode::RELATIVE_OFFSET, "relative"},
        {SectorHeightMode::LOWEST_NEIGHBOR_FLOOR, "lowest_neighbor_floor"},
        {SectorHeightMode::HIGHEST_NEIGHBOR_FLOOR, "highest_neighbor_floor"},
        {SectorHeightMode::LOWEST_NEIGHBOR_CEILING, "lowest_neighbor_ceiling"},
        {SectorHeightMode::HIGHEST_NEIGHBOR_CEILING, "highest_neighbor_ceiling"},
        {SectorHeightMode::NEXT_HIGHER_NEIGHBOR_FLOOR, "next_higher_neighbor_floor"},
        {SectorHeightMode::NEXT_LOWER_NEIGHBOR_FLOOR, "next_lower_neighbor_floor"},
        {SectorHeightMode::NEXT_HIGHER_NEIGHBOR_CEILING, "next_higher_neighbor_ceiling"},
        {SectorHeightMode::NEXT_LOWER_NEIGHBOR_CEILING, "next_lower_neighbor_ceiling"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::Type, const char*> kDoorTypeNames[] = {
        {PayloadDispatchSectorDoor::OPEN_WAIT_CLOSE, "open_wait_close"},
        {PayloadDispatchSectorDoor::OPEN_STAY, "open_stay"},
        {PayloadDispatchSectorDoor::CLOSE_WAIT_OPEN, "close_wait_open"},
        {PayloadDispatchSectorDoor::CLOSE_STAY, "close_stay"},
        {PayloadDispatchSectorDoor::OPEN_CLOSE_TOGGLE, "toggle"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::OpenMode, const char*> kDoorOpenModeNames[] = {
        {PayloadDispatchSectorDoor::LOWEST_NEIGHBOR_CEILING, "lowest_neighbor_ceiling"},
        {PayloadDispatchSectorDoor::FIXED_HEIGHT, "fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::FloorOpenMode, const char*> kDoorFloorOpenModeNames[] = {
        {PayloadDispatchSectorDoor::LOWEST_NEIGHBOR_FLOOR, "lowest_neighbor_floor"},
        {PayloadDispatchSectorDoor::FIXED_FLOOR_HEIGHT, "fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::Retrigger, const char*> kDoorRetriggerNames[] = {
        {PayloadDispatchSectorDoor::RESTART, "restart"},
        {PayloadDispatchSectorDoor::TOGGLE, "toggle"},
        {PayloadDispatchSectorDoor::IGNORE_WHILE_OPEN, "ignore"}
    };

    constexpr std::pair<ToggleableComponent, const char*> kToggleableComponentNames[] = {
        {ToggleableComponent::SPRITE, "sprite"},
        {ToggleableComponent::SCRIPT, "script"},
        {ToggleableComponent::PLAYER_CONTROLLER, "player_controller"},
        {ToggleableComponent::CAMERA, "camera"},
        {ToggleableComponent::COLLIDER, "collider"},
        {ToggleableComponent::UI_SPRITE, "ui_sprite"},
        {ToggleableComponent::PATHFINDER, "pathfinder"},
        {ToggleableComponent::MONSTER_AI, "monster_ai"},
        {ToggleableComponent::PARTICLE_EMITTER, "particle_emitter"}
    };

    constexpr std::pair<PathfinderAction, const char*> kPathfinderActionNames[] = {
        {PathfinderAction::GO_TO_COORDINATES, "go_to_coordinates"},
        {PathfinderAction::GO_TO_SECTOR, "go_to_sector"},
        {PathfinderAction::FOLLOW_ENTITY, "follow_entity"},
        {PathfinderAction::FOLLOW_INSTIGATOR, "follow_instigator"},
        {PathfinderAction::STOP, "stop"},
        {PathfinderAction::RESUME, "resume"},
        {PathfinderAction::PAUSE, "pause"},
        {PathfinderAction::PICK_NEW_DIRECTION, "pick_new_direction"}
    };

    constexpr std::pair<MonsterAIAction, const char*> kMonsterAIActionNames[] = {
        {MonsterAIAction::WAKE_ON_PLAYER, "wake_on_player"},
        {MonsterAIAction::WAKE_ON_INSTIGATOR, "wake_on_instigator"},
        {MonsterAIAction::WAKE_ON_ENTITY, "wake_on_entity"},
        {MonsterAIAction::SLEEP, "sleep"},
        {MonsterAIAction::HURT, "hurt"}
    };

    constexpr std::pair<NoiseTarget, const char*> kNoiseTargetNames[] = {
        {NoiseTarget::PLAYER, "player"},
        {NoiseTarget::INSTIGATOR, "instigator"},
        {NoiseTarget::SELF, "self"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::Type, const char*> kLiftTypeNames[] = {
        {PayloadDispatchSectorLift::DOWN_WAIT_UP, "down_wait_up"},
        {PayloadDispatchSectorLift::PERPETUAL, "perpetual"},
        {PayloadDispatchSectorLift::UP_WAIT_DOWN, "up_wait_down"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::LowMode, const char*> kLiftLowModeNames[] = {
        {PayloadDispatchSectorLift::LOWEST_NEIGHBOR_FLOOR, "lowest_neighbor_floor"},
        {PayloadDispatchSectorLift::FIXED_LOW, "fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::HighMode, const char*> kLiftHighModeNames[] = {
        {PayloadDispatchSectorLift::HIGHEST_NEIGHBOR_FLOOR, "highest_neighbor_floor"},
        {PayloadDispatchSectorLift::FIXED_HIGH, "fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorLightEffect::Type, const char*> kLightEffectTypeNames[] = {
        {PayloadDispatchSectorLightEffect::NONE, "none"},
        {PayloadDispatchSectorLightEffect::FLICKER, "flicker"},
        {PayloadDispatchSectorLightEffect::STROBE, "strobe"},
        {PayloadDispatchSectorLightEffect::GLOW, "glow"},
        {PayloadDispatchSectorLightEffect::FIRE_FLICKER, "fire_flicker"}
    };

    constexpr std::pair<PayloadDispatchSectorLightEffect::DimMode, const char*> kLightDimModeNames[] = {
        {PayloadDispatchSectorLightEffect::COLOR, "color"},
        {PayloadDispatchSectorLightEffect::LOWEST_NEIGHBOR, "lowest_neighbor"}
    };

    constexpr std::pair<FieldComponent, const char*> kFieldComponentNames[] = {
        {FieldComponent::TRANSFORM, "transform"},
        {FieldComponent::SPRITE, "sprite"},
        {FieldComponent::AUDIO_SOURCE, "audio_source"},
        {FieldComponent::SCRIPT, "script"},
        {FieldComponent::PLAYER_CONTROLLER, "player_controller"},
        {FieldComponent::CAMERA, "camera"},
        {FieldComponent::COLLIDER, "collider"},
        {FieldComponent::RIGIDBODY, "rigidbody"},
        {FieldComponent::MODEL, "model"},
        {FieldComponent::FLIPBOOK, "flipbook"},
        {FieldComponent::UI_TRANSFORM, "ui_transform"},
        {FieldComponent::UI_SPRITE, "ui_sprite"},
        {FieldComponent::UI_TEXT, "ui_text"},
        {FieldComponent::UI_BUTTON, "ui_button"},
        {FieldComponent::PATHFINDER, "pathfinder"},
        {FieldComponent::MONSTER_AI, "monster_ai"},
        {FieldComponent::PARTICLE_EMITTER, "particle_emitter"}
    };

    constexpr std::pair<PayloadDispatchEntitySetField::Operation, const char*> kSetFieldOperationNames[] = {
        {PayloadDispatchEntitySetField::SET, "set"},
        {PayloadDispatchEntitySetField::ADD, "add"},
        {PayloadDispatchEntitySetField::MULTIPLY, "multiply"},
        {PayloadDispatchEntitySetField::TOGGLE, "toggle"}
    };

    constexpr std::pair<PayloadDispatchSetUIText::Part, const char*> kUITextPartNames[] = {
        {PayloadDispatchSetUIText::TEXT, "text"},
        {PayloadDispatchSetUIText::PREFIX, "prefix"},
        {PayloadDispatchSetUIText::SUFFIX, "suffix"}
    };

    constexpr std::pair<PayloadDispatchMusic::Action, const char*> kMusicActionNames[] = {
        {PayloadDispatchMusic::PLAY, "play"},
        {PayloadDispatchMusic::STOP, "stop"},
        {PayloadDispatchMusic::PAUSE, "pause"},
        {PayloadDispatchMusic::SWITCH_TO_TRACK, "switch_to_track"},
        {PayloadDispatchMusic::SET_VOLUME, "set_volume"}
    };

    constexpr std::pair<CallTarget, const char*> kCallTargetNames[] = {
        {CallTarget::SELF, "self"},
        {CallTarget::INSTIGATOR, "instigator"},
        {CallTarget::ENTITY, "entity"},
        {CallTarget::SECTOR, "sector"},
        {CallTarget::WALL, "wall"},
        {CallTarget::LINEDEF, "linedef"},
        {CallTarget::TAGGED, "tagged"}
    };

    // Reads `key` into `out` if present; throws on a value of the wrong type.
    template <typename T>
    void ReadOptional(const json& j, const char* key, T& out) {
        if (j.contains(key)) out = j.at(key).get<T>();
    }

    template <typename Enum, size_t N>
    void ReadOptionalEnum(const json& j, const char* key, const std::pair<Enum, const char*> (&names)[N], Enum& out) {
        if (j.contains(key)) out = EnumFromName(names, j.at(key).get<std::string>());
    }

    void ReadOptionalVector3(const json& j, const char* key, Vector3& out) {
        if (!j.contains(key)) return;
        const json& v = j.at(key);
        out = {v.at(0).get<float>(), v.at(1).get<float>(), v.at(2).get<float>()};
    }

    // One side of a condition: {"variable": id} or {"number": value}.
    json ConditionFieldToJson(const Condition::InputField& field) {
        if (const float* number = std::get_if<float>(&field)) return {{"number", *number}};
        return {{"variable", std::get<EventVariableID>(field)}};
    }

    Condition::InputField ConditionFieldFromJson(const json& j) {
        if (j.contains("variable")) return j.at("variable").get<EventVariableID>();
        if (j.contains("number")) return j.at("number").get<float>();
        throw std::runtime_error("condition side has neither \"variable\" nor \"number\"");
    }

    json ConditionToJson(const Condition& condition) {
        return {
            {"type", EnumName(kConditionTypeNames, condition.type)},
            {"left", ConditionFieldToJson(condition.left)},
            {"right", ConditionFieldToJson(condition.right)}
        };
    }

    Condition ConditionFromJson(const json& j) {
        Condition condition;
        ReadOptionalEnum(j, "type", kConditionTypeNames, condition.type);
        if (j.contains("left")) condition.left = ConditionFieldFromJson(j.at("left"));
        if (j.contains("right")) condition.right = ConditionFieldFromJson(j.at("right"));
        return condition;
    }

    json TagFilterToJson(const TagFilter& filter) {
        return {{"type", EnumName(kTagTypeNames, filter.tagType)}, {"tags", filter.tags}};
    }

    void TagFilterFromJson(const json& j, TagFilter& filter) {
        ReadOptionalEnum(j, "type", kTagTypeNames, filter.tagType);
        ReadOptional(j, "tags", filter.tags);
    }

    json DirectCallToJson(const DirectCall& call) {
        json j = {{"target", EnumName(kCallTargetNames, call.target)}, {"dispatch", call.dispatch}};
        if (call.targetID != INVALID_ID) j["id"] = call.targetID;
        if (call.target == CallTarget::TAGGED) j["tag"] = call.targetTag;
        return j;
    }

    DirectCall DirectCallFromJson(const json& j) {
        DirectCall call;
        ReadOptionalEnum(j, "target", kCallTargetNames, call.target);
        ReadOptional(j, "id", call.targetID);
        ReadOptional(j, "tag", call.targetTag);
        ReadOptional(j, "dispatch", call.dispatch);
        return call;
    }

    // Per payload type: its fields (without "type").
    template <typename Payload>
    json PayloadFieldsToJson(const Payload& payload) {
        json j = json::object();

        if constexpr (requires { payload.filter; }) j["filter"] = TagFilterToJson(payload.filter);

        if constexpr (std::is_same_v<Payload, PayloadLineEntityCross>)
            j["direction"] = EnumName(kCrossDirectionNames, payload.direction);

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetColor>) {
            j["color"] = {payload.color.x, payload.color.y, payload.color.z};
            j["speed"] = payload.speed;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveFloorToCeiling> ||
                      std::is_same_v<Payload, PayloadDispatchSectorMoveCeilingToFloor>) {
            j["gap"] = payload.gap;
            j["speed"] = payload.speed;
            j["floorIndex"] = payload.floorIndex;
            j["collision"] = EnumName(kSectorCollisionNames, payload.collisionType);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorTeleportInside>) {
            j["insideFloor"] = payload.insideFloor;
        }

        if constexpr (std::is_base_of_v<TeleportSettings, Payload>) {
            j["target"] = EnumName(kTeleportTargetNames, payload.target);
            j["position"] = {payload.position.x, payload.position.y, payload.position.z};
            j["targetID"] = payload.targetID;
            j["floorIndex"] = payload.floorIndex;
            j["facing"] = EnumName(kTeleportFacingNames, payload.facing);
            j["rotation"] = {payload.rotation.x, payload.rotation.y, payload.rotation.z, payload.rotation.w};
            j["stopVelocity"] = payload.stopVelocity;
            j["sound"] = payload.sound;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityCallFunction>)
            j["functionName"] = payload.functionName;

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPathfinder>) {
            j["action"] = EnumName(kPathfinderActionNames, payload.action);
            j["position"] = {payload.position.x, payload.position.y, payload.position.z};
            j["targetID"] = payload.targetID;
            j["floorIndex"] = payload.floorIndex;
            j["offset"] = {payload.offset.x, payload.offset.y, payload.offset.z};
            j["seconds"] = payload.seconds;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMonsterAI>) {
            j["action"] = EnumName(kMonsterAIActionNames, payload.action);
            j["targetID"] = payload.targetID;
            j["damage"] = payload.damage;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchNoiseAlert>)
            j["target"] = EnumName(kNoiseTargetNames, payload.target);

        if constexpr (std::is_same_v<Payload, PayloadDispatchChangeVariable>) {
            j["variable"] = payload.variable;
            j["operation"] = EnumName(kVariableOperationNames, payload.operation);
            j["value"] = payload.value;
        }

        if constexpr (std::is_same_v<Payload, PayloadLineEntityCollide>)
            j["side"] = EnumName(kLineSideNames, payload.side);

        if constexpr (std::is_same_v<Payload, PayloadSectorEntityStay>)
            j["interval"] = payload.interval;

        if constexpr (std::is_same_v<Payload, PayloadSectorMoveFinished>) {
            j["surface"] = EnumName(kSurfacePickNames, payload.surface);
            j["floorIndex"] = payload.floorIndex;
            j["reason"] = EnumName(kMoveEndReasonNames, payload.reason);
        }

        if constexpr (std::is_same_v<Payload, PayloadReceiveRay>) {
            j["rayType"] = EnumName(kRayTypeNames, payload.rayType);
            j["firstHitOnly"] = payload.firstHitOnly;
            j["side"] = EnumName(kLineSideNames, payload.side);
        }

        if constexpr (std::is_same_v<Payload, PayloadTimer>) {
            j["interval"] = payload.interval;
            j["firstDelay"] = payload.firstDelay;
        }

        if constexpr (std::is_same_v<Payload, PayloadLuaSignal>)
            j["name"] = payload.name;

        if constexpr (std::is_same_v<Payload, PayloadKeyPress> || std::is_same_v<Payload, PayloadKeyRelease>) {
            j["input"] = EnumName(kKeyEventInputNames, payload.input);
            j["key"] = static_cast<int>(payload.key); // SDL scancode, like the Player Controller's keys
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetTexture>) {
            j["piece"] = EnumName(kWallPieceNames, payload.piece);
            j["texture"] = payload.texture;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetCollision> ||
                      std::is_same_v<Payload, PayloadDispatchLinedefSetEnabled>)
            j["mode"] = EnumName(kToggleModeNames, payload.mode);

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveToHeight>) {
            j["ceiling"] = payload.ceiling;
            j["mode"] = EnumName(kHeightModeNames, payload.mode);
            j["height"] = payload.height;
            j["speed"] = payload.speed;
            j["floorIndex"] = payload.floorIndex;
            j["collision"] = EnumName(kSectorCollisionNames, payload.collisionType);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorDoor>) {
            j["doorType"] = EnumName(kDoorTypeNames, payload.type);
            j["openMode"] = EnumName(kDoorOpenModeNames, payload.openMode);
            j["lip"] = payload.lip;
            j["openHeight"] = payload.openHeight;
            j["split"] = payload.split;
            j["floorOpenMode"] = EnumName(kDoorFloorOpenModeNames, payload.floorOpenMode);
            j["floorLip"] = payload.floorLip;
            j["floorOpenHeight"] = payload.floorOpenHeight;
            j["openSpeed"] = payload.openSpeed;
            j["closeSpeed"] = payload.closeSpeed;
            j["wait"] = payload.wait;
            j["floorIndex"] = payload.floorIndex;
            j["closeCollision"] = EnumName(kSectorCollisionNames, payload.closeCollision);
            j["retrigger"] = EnumName(kDoorRetriggerNames, payload.retrigger);
            j["openSound"] = payload.openSound;
            j["closeSound"] = payload.closeSound;
            j["soundGain"] = payload.soundGain;
            j["soundPitch"] = payload.soundPitch;
            j["locked"] = payload.locked;
            j["requiredTag"] = payload.requiredTag;
            if (payload.lockedByState) j["lockedByState"] = true;
            j["lockedSound"] = payload.lockedSound;
            j["lockedMessage"] = payload.lockedMessage;
            j["lockedMessageDuration"] = payload.lockedMessageDuration;
            j["lockedMessageColor"] = {payload.lockedMessageColor.x, payload.lockedMessageColor.y, payload.lockedMessageColor.z};
            j["pathfindersCanOpen"] = payload.pathfindersCanOpen;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorStopMovement>) {
            j["surface"] = EnumName(kSurfacePickNames, payload.surface);
            j["floorIndex"] = payload.floorIndex;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetLight>) {
            j["light"] = {payload.light.x, payload.light.y, payload.light.z};
            j["speed"] = payload.speed;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLift>) {
            j["liftType"] = EnumName(kLiftTypeNames, payload.type);
            j["lowMode"] = EnumName(kLiftLowModeNames, payload.lowMode);
            j["lowLip"] = payload.lowLip;
            j["lowHeight"] = payload.lowHeight;
            j["highMode"] = EnumName(kLiftHighModeNames, payload.highMode);
            j["highLip"] = payload.highLip;
            j["highHeight"] = payload.highHeight;
            j["speed"] = payload.speed;
            j["wait"] = payload.wait;
            j["floorIndex"] = payload.floorIndex;
            j["collision"] = EnumName(kSectorCollisionNames, payload.collision);
            j["retrigger"] = EnumName(kDoorRetriggerNames, payload.retrigger);
            j["startSound"] = payload.startSound;
            j["stopSound"] = payload.stopSound;
            j["soundGain"] = payload.soundGain;
            j["soundPitch"] = payload.soundPitch;
            j["locked"] = payload.locked;
            j["requiredTag"] = payload.requiredTag;
            j["lockedSound"] = payload.lockedSound;
            j["lockedMessage"] = payload.lockedMessage;
            j["lockedMessageDuration"] = payload.lockedMessageDuration;
            j["lockedMessageColor"] = {payload.lockedMessageColor.x, payload.lockedMessageColor.y, payload.lockedMessageColor.z};
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorRaiseStairs>) {
            j["stepHeight"] = payload.stepHeight;
            j["speed"] = payload.speed;
            j["floorIndex"] = payload.floorIndex;
            j["ignoreTexture"] = payload.ignoreTexture;
            j["collision"] = EnumName(kSectorCollisionNames, payload.collision);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLightEffect>) {
            j["effect"] = EnumName(kLightEffectTypeNames, payload.type);
            j["dimMode"] = EnumName(kLightDimModeNames, payload.dimMode);
            j["dimLight"] = {payload.dimLight.x, payload.dimLight.y, payload.dimLight.z};
            j["brightTime"] = payload.brightTime;
            j["dimTime"] = payload.dimTime;
            j["speed"] = payload.speed;
            j["interval"] = payload.interval;
            j["sync"] = payload.sync;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetField>) {
            j["component"] = EnumName(kFieldComponentNames, payload.component);
            j["componentIndex"] = payload.componentIndex;
            j["field"] = payload.field;
            j["operation"] = EnumName(kSetFieldOperationNames, payload.operation);
            j["fromVariable"] = payload.fromVariable;
            j["variable"] = payload.variable;
            j["number"] = {payload.value.number.x, payload.value.number.y, payload.value.number.z, payload.value.number.w};
            j["flag"] = payload.value.flag;
            j["text"] = payload.value.text;
            j["overTime"] = payload.overTime;
            j["speed"] = payload.speed;
            j["revert"] = payload.revert;
            j["revertAfter"] = payload.revertAfter;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetTexture>) {
            j["surface"] = EnumName(kSurfacePickNames, payload.surface);
            j["floorIndex"] = payload.floorIndex;
            j["texture"] = payload.texture;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchChangeTag>) {
            j["remove"] = payload.remove;
            j["tag"] = payload.tag;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityChangeVelocity>) {
            j["set"] = payload.set;
            j["velocity"] = {payload.velocity.x, payload.velocity.y, payload.velocity.z};
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMoveTo>) {
            j["position"] = {payload.position.x, payload.position.y, payload.position.z};
            j["relative"] = payload.relative;
            j["useDuration"] = payload.useDuration;
            j["speed"] = payload.speed;
            j["duration"] = payload.duration;
            j["rotate"] = payload.rotate;
            j["rotation"] = {payload.rotation.x, payload.rotation.y, payload.rotation.z};
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetComponent>) {
            j["component"] = EnumName(kToggleableComponentNames, payload.component);
            j["mode"] = EnumName(kToggleModeNames, payload.mode);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetSprite>) {
            j["textures"] = payload.textures;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSpawnPrefab>) {
            j["prefab"] = payload.prefab;
            j["offset"] = {payload.offset.x, payload.offset.y, payload.offset.z};
            j["rotation"] = {payload.rotation.x, payload.rotation.y, payload.rotation.z};
            j["worldPosition"] = payload.worldPosition;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEmitParticles>) {
            j["prefab"] = payload.prefab;
            j["count"] = payload.count;
            j["offset"] = {payload.offset.x, payload.offset.y, payload.offset.z};
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchPlaySound>) {
            j["sound"] = payload.sound;
            j["gain"] = payload.gain;
            j["pitch"] = payload.pitch;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchShowMessage>) {
            j["text"] = payload.text;
            j["duration"] = payload.duration;
            j["color"] = {payload.color.x, payload.color.y, payload.color.z};
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchRelay> || std::is_same_v<Payload, PayloadDispatchResetEvent>)
            j["target"] = payload.target;

        if constexpr (std::is_same_v<Payload, PayloadDispatchRelay>) {
            if (payload.direct) {
                j["direct"] = true;
                j["call"] = DirectCallToJson(payload.call);
            }
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLoadLevel>) {
            j["levelName"] = payload.levelName;
            if (payload.nextLevel) j["nextLevel"] = true;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSetUIText>) {
            j["text"] = payload.text;
            if (payload.part != PayloadDispatchSetUIText::TEXT) j["part"] = EnumName(kUITextPartNames, payload.part);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchMusic>) {
            j["action"] = EnumName(kMusicActionNames, payload.action);
            j["track"] = payload.track;
            j["volume"] = payload.volume;
        }

        return j;
    }

    template <typename Payload>
    void PayloadFieldsFromJson(const json& j, Payload& payload) {
        if constexpr (requires { payload.filter; })
            if (j.contains("filter")) TagFilterFromJson(j.at("filter"), payload.filter);

        if constexpr (std::is_same_v<Payload, PayloadLineEntityCross>)
            ReadOptionalEnum(j, "direction", kCrossDirectionNames, payload.direction);

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetColor>) {
            ReadOptionalVector3(j, "color", payload.color);
            ReadOptional(j, "speed", payload.speed);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveFloorToCeiling> ||
                      std::is_same_v<Payload, PayloadDispatchSectorMoveCeilingToFloor>) {
            ReadOptional(j, "gap", payload.gap);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "collision", kSectorCollisionNames, payload.collisionType);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorTeleportInside>) {
            ReadOptional(j, "insideFloor", payload.insideFloor);
            payload.insideFloor = std::max(-1, payload.insideFloor);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPathfinder>) {
            ReadOptionalEnum(j, "action", kPathfinderActionNames, payload.action);
            ReadOptionalVector3(j, "position", payload.position);
            ReadOptional(j, "targetID", payload.targetID);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            payload.floorIndex = std::max(0, payload.floorIndex);
            ReadOptionalVector3(j, "offset", payload.offset);
            ReadOptional(j, "seconds", payload.seconds);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMonsterAI>) {
            ReadOptionalEnum(j, "action", kMonsterAIActionNames, payload.action);
            ReadOptional(j, "targetID", payload.targetID);
            ReadOptional(j, "damage", payload.damage);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchNoiseAlert>)
            ReadOptionalEnum(j, "target", kNoiseTargetNames, payload.target);

        if constexpr (std::is_base_of_v<TeleportSettings, Payload>) {
            // Older levels have only position and rotation: Coordinates, Set.
            ReadOptionalEnum(j, "target", kTeleportTargetNames, payload.target);
            ReadOptional(j, "targetID", payload.targetID);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            payload.floorIndex = std::max(0, payload.floorIndex);
            ReadOptionalEnum(j, "facing", kTeleportFacingNames, payload.facing);
            ReadOptional(j, "stopVelocity", payload.stopVelocity);
            ReadOptional(j, "sound", payload.sound);
            ReadOptionalVector3(j, "position", payload.position);
            if (j.contains("rotation")) {
                const json& r = j.at("rotation");
                payload.rotation = Quaternion{
                    r.at(0).get<float>(), r.at(1).get<float>(), r.at(2).get<float>(), r.at(3).get<float>()
                }.Normalized();
            }
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityCallFunction>)
            ReadOptional(j, "functionName", payload.functionName);

        if constexpr (std::is_same_v<Payload, PayloadDispatchChangeVariable>) {
            ReadOptional(j, "variable", payload.variable);
            ReadOptionalEnum(j, "operation", kVariableOperationNames, payload.operation);
            ReadOptional(j, "value", payload.value);
        }

        if constexpr (std::is_same_v<Payload, PayloadLineEntityCollide>)
            ReadOptionalEnum(j, "side", kLineSideNames, payload.side);

        if constexpr (std::is_same_v<Payload, PayloadSectorEntityStay>)
            ReadOptional(j, "interval", payload.interval);

        if constexpr (std::is_same_v<Payload, PayloadSectorMoveFinished>) {
            ReadOptionalEnum(j, "surface", kSurfacePickNames, payload.surface);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "reason", kMoveEndReasonNames, payload.reason);
        }

        if constexpr (std::is_same_v<Payload, PayloadReceiveRay>) {
            ReadOptionalEnum(j, "rayType", kRayTypeNames, payload.rayType);
            ReadOptional(j, "firstHitOnly", payload.firstHitOnly);
            ReadOptionalEnum(j, "side", kLineSideNames, payload.side);
        }

        if constexpr (std::is_same_v<Payload, PayloadTimer>) {
            ReadOptional(j, "interval", payload.interval);
            ReadOptional(j, "firstDelay", payload.firstDelay);
        }

        if constexpr (std::is_same_v<Payload, PayloadLuaSignal>)
            ReadOptional(j, "name", payload.name);

        if constexpr (std::is_same_v<Payload, PayloadKeyPress> || std::is_same_v<Payload, PayloadKeyRelease>) {
            ReadOptionalEnum(j, "input", kKeyEventInputNames, payload.input);
            int key = static_cast<int>(payload.key);
            ReadOptional(j, "key", key);
            payload.key = key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT ? static_cast<SDL_Scancode>(key) : SDL_SCANCODE_UNKNOWN;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetTexture>) {
            ReadOptionalEnum(j, "piece", kWallPieceNames, payload.piece);
            ReadOptional(j, "texture", payload.texture);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetCollision> ||
                      std::is_same_v<Payload, PayloadDispatchLinedefSetEnabled>)
            ReadOptionalEnum(j, "mode", kToggleModeNames, payload.mode);

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveToHeight>) {
            ReadOptional(j, "ceiling", payload.ceiling);
            ReadOptionalEnum(j, "mode", kHeightModeNames, payload.mode);
            ReadOptional(j, "height", payload.height);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "collision", kSectorCollisionNames, payload.collisionType);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorDoor>) {
            ReadOptionalEnum(j, "doorType", kDoorTypeNames, payload.type);
            ReadOptionalEnum(j, "openMode", kDoorOpenModeNames, payload.openMode);
            ReadOptional(j, "lip", payload.lip);
            ReadOptional(j, "openHeight", payload.openHeight);
            ReadOptional(j, "split", payload.split);
            ReadOptionalEnum(j, "floorOpenMode", kDoorFloorOpenModeNames, payload.floorOpenMode);
            ReadOptional(j, "floorLip", payload.floorLip);
            ReadOptional(j, "floorOpenHeight", payload.floorOpenHeight);
            ReadOptional(j, "openSpeed", payload.openSpeed);
            ReadOptional(j, "closeSpeed", payload.closeSpeed);
            ReadOptional(j, "wait", payload.wait);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "closeCollision", kSectorCollisionNames, payload.closeCollision);
            ReadOptionalEnum(j, "retrigger", kDoorRetriggerNames, payload.retrigger);
            ReadOptional(j, "openSound", payload.openSound);
            ReadOptional(j, "closeSound", payload.closeSound);
            ReadOptional(j, "soundGain", payload.soundGain);
            ReadOptional(j, "soundPitch", payload.soundPitch);
            ReadOptional(j, "locked", payload.locked);
            ReadOptional(j, "requiredTag", payload.requiredTag);
            ReadOptional(j, "lockedSound", payload.lockedSound);
            ReadOptional(j, "lockedMessage", payload.lockedMessage);
            ReadOptional(j, "lockedMessageDuration", payload.lockedMessageDuration);
            ReadOptionalVector3(j, "lockedMessageColor", payload.lockedMessageColor);
            ReadOptional(j, "lockedByState", payload.lockedByState);
            ReadOptional(j, "pathfindersCanOpen", payload.pathfindersCanOpen);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorStopMovement>) {
            ReadOptionalEnum(j, "surface", kSurfacePickNames, payload.surface);
            ReadOptional(j, "floorIndex", payload.floorIndex);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetLight>) {
            ReadOptionalVector3(j, "light", payload.light);
            ReadOptional(j, "speed", payload.speed);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLift>) {
            ReadOptionalEnum(j, "liftType", kLiftTypeNames, payload.type);
            ReadOptionalEnum(j, "lowMode", kLiftLowModeNames, payload.lowMode);
            ReadOptional(j, "lowLip", payload.lowLip);
            ReadOptional(j, "lowHeight", payload.lowHeight);
            ReadOptionalEnum(j, "highMode", kLiftHighModeNames, payload.highMode);
            ReadOptional(j, "highLip", payload.highLip);
            ReadOptional(j, "highHeight", payload.highHeight);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "wait", payload.wait);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "collision", kSectorCollisionNames, payload.collision);
            ReadOptionalEnum(j, "retrigger", kDoorRetriggerNames, payload.retrigger);
            ReadOptional(j, "startSound", payload.startSound);
            ReadOptional(j, "stopSound", payload.stopSound);
            ReadOptional(j, "soundGain", payload.soundGain);
            ReadOptional(j, "soundPitch", payload.soundPitch);
            ReadOptional(j, "locked", payload.locked);
            ReadOptional(j, "requiredTag", payload.requiredTag);
            ReadOptional(j, "lockedSound", payload.lockedSound);
            ReadOptional(j, "lockedMessage", payload.lockedMessage);
            ReadOptional(j, "lockedMessageDuration", payload.lockedMessageDuration);
            ReadOptionalVector3(j, "lockedMessageColor", payload.lockedMessageColor);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorRaiseStairs>) {
            ReadOptional(j, "stepHeight", payload.stepHeight);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptional(j, "ignoreTexture", payload.ignoreTexture);
            ReadOptionalEnum(j, "collision", kSectorCollisionNames, payload.collision);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLightEffect>) {
            ReadOptionalEnum(j, "effect", kLightEffectTypeNames, payload.type);
            ReadOptionalEnum(j, "dimMode", kLightDimModeNames, payload.dimMode);
            ReadOptionalVector3(j, "dimLight", payload.dimLight);
            ReadOptional(j, "brightTime", payload.brightTime);
            ReadOptional(j, "dimTime", payload.dimTime);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "interval", payload.interval);
            ReadOptional(j, "sync", payload.sync);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetField>) {
            ReadOptionalEnum(j, "component", kFieldComponentNames, payload.component);
            ReadOptional(j, "componentIndex", payload.componentIndex);
            ReadOptional(j, "field", payload.field);
            ReadOptionalEnum(j, "operation", kSetFieldOperationNames, payload.operation);
            ReadOptional(j, "fromVariable", payload.fromVariable);
            ReadOptional(j, "variable", payload.variable);
            if (j.contains("number")) {
                const json& n = j.at("number");
                payload.value.number = {n.at(0).get<float>(), n.at(1).get<float>(), n.at(2).get<float>(), n.at(3).get<float>()};
            }
            ReadOptional(j, "flag", payload.value.flag);
            ReadOptional(j, "text", payload.value.text);
            ReadOptional(j, "overTime", payload.overTime);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "revert", payload.revert);
            ReadOptional(j, "revertAfter", payload.revertAfter);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetTexture>) {
            ReadOptionalEnum(j, "surface", kSurfacePickNames, payload.surface);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptional(j, "texture", payload.texture);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchChangeTag>) {
            ReadOptional(j, "remove", payload.remove);
            ReadOptional(j, "tag", payload.tag);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityChangeVelocity>) {
            ReadOptional(j, "set", payload.set);
            ReadOptionalVector3(j, "velocity", payload.velocity);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMoveTo>) {
            ReadOptionalVector3(j, "position", payload.position);
            ReadOptional(j, "relative", payload.relative);
            ReadOptional(j, "useDuration", payload.useDuration);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "duration", payload.duration);
            ReadOptional(j, "rotate", payload.rotate);
            ReadOptionalVector3(j, "rotation", payload.rotation);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetComponent>) {
            ReadOptionalEnum(j, "component", kToggleableComponentNames, payload.component);
            ReadOptionalEnum(j, "mode", kToggleModeNames, payload.mode);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetSprite>) {
            ReadOptional(j, "textures", payload.textures);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEmitParticles>) {
            ReadOptional(j, "prefab", payload.prefab);
            ReadOptional(j, "count", payload.count);
            ReadOptionalVector3(j, "offset", payload.offset);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSpawnPrefab>) {
            ReadOptional(j, "prefab", payload.prefab);
            ReadOptionalVector3(j, "offset", payload.offset);
            ReadOptionalVector3(j, "rotation", payload.rotation);
            ReadOptional(j, "worldPosition", payload.worldPosition);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchPlaySound>) {
            ReadOptional(j, "sound", payload.sound);
            ReadOptional(j, "gain", payload.gain);
            ReadOptional(j, "pitch", payload.pitch);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchShowMessage>) {
            ReadOptional(j, "text", payload.text);
            ReadOptional(j, "duration", payload.duration);
            ReadOptionalVector3(j, "color", payload.color);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchRelay> || std::is_same_v<Payload, PayloadDispatchResetEvent>)
            ReadOptional(j, "target", payload.target);

        if constexpr (std::is_same_v<Payload, PayloadDispatchRelay>) {
            ReadOptional(j, "direct", payload.direct);
            if (j.contains("call")) payload.call = DirectCallFromJson(j.at("call"));
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLoadLevel>) {
            ReadOptional(j, "levelName", payload.levelName);
            ReadOptional(j, "nextLevel", payload.nextLevel);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSetUIText>) {
            ReadOptional(j, "text", payload.text);
            ReadOptionalEnum(j, "part", kUITextPartNames, payload.part);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchMusic>) {
            ReadOptionalEnum(j, "action", kMusicActionNames, payload.action);
            ReadOptional(j, "track", payload.track);
            ReadOptional(j, "volume", payload.volume);
        }
    }

    template <typename Variant>
    json PayloadToJson(const Variant& payload) {
        return std::visit([](const auto& p) {
            json j = PayloadFieldsToJson(p);
            j["type"] = std::decay_t<decltype(p)>::saveName;
            return j;
        }, payload);
    }

    // Plain function templates instead of a fold over lambdas inside a template
    // lambda: Apple clang 17 (Xcode 16) segfaults instantiating that form.
    template <typename Payload, typename Variant>
    void TryPayloadFromJson(const json& j, const std::string& type, std::optional<Variant>& result) {
        if (result || type != Payload::saveName) return;

        Payload payload;
        PayloadFieldsFromJson(j, payload);
        result = std::move(payload);
    }

    template <typename Variant, size_t... I>
    void PayloadFromJsonEach(const json& j, const std::string& type, std::optional<Variant>& result,
                             std::index_sequence<I...>) {
        (TryPayloadFromJson<std::variant_alternative_t<I, Variant>>(j, type, result), ...);
    }

    // Throws if the type is unknown or a field is malformed.
    template <typename Variant>
    Variant PayloadFromJson(const json& j) {
        const std::string type = j.at("type").get<std::string>();
        std::optional<Variant> result;

        PayloadFromJsonEach(j, type, result, std::make_index_sequence<std::variant_size_v<Variant>>{});

        if (!result) throw std::runtime_error("unknown type \"" + type + "\"");
        return std::move(*result);
    }

    json EventToJson(const Event& event) {
        json j = {
            {"payload", PayloadToJson(event.payload)},
            {"tag", event.tagId},
            {"maxTriggers", event.maxTriggers},
            {"chance", event.chance}
        };

        // Only written when there is one, so events without a condition save as before.
        if (event.condition.type != Condition::NONE) j["condition"] = ConditionToJson(event.condition);
        if (!event.useTag) j["useTag"] = false;

        if (!event.calls.empty()) {
            json calls = json::array();
            for (const DirectCall& call : event.calls) calls.push_back(DirectCallToJson(call));
            j["calls"] = std::move(calls);
        }

        return j;
    }

    Event EventFromJson(const json& j) {
        Event event;
        event.payload = PayloadFromJson<EventPayload>(j.at("payload"));
        ReadOptional(j, "tag", event.tagId);
        ReadOptional(j, "maxTriggers", event.maxTriggers);
        ReadOptional(j, "chance", event.chance);
        if (j.contains("condition")) event.condition = ConditionFromJson(j.at("condition"));
        ReadOptional(j, "useTag", event.useTag);

        if (j.contains("calls"))
            for (const json& call : j.at("calls")) event.calls.push_back(DirectCallFromJson(call));

        return event;
    }

    json FlowToJson(const DispatchFlow& flow) {
        json j = {{"call", DirectCallToJson(flow.call)}};
        if (flow.wait > 0.0f) j["wait"] = flow.wait;

        j["condition"] = std::visit([]<typename Kind>(const Kind& kind) {
            json c = json::object();
            if constexpr (std::is_same_v<Kind, FlowVariable>) {
                // The comparison's own "type" is saved as "comparison".
                c = ConditionToJson(kind.condition);
                c["comparison"] = std::move(c["type"]);
            }
            else if constexpr (std::is_same_v<Kind, FlowChance>) c["chance"] = kind.chance;

            c["type"] = Kind::saveName;
            return c;
        }, flow.condition);

        return j;
    }

    // Throws on an unknown condition type or a malformed field.
    DispatchFlow FlowFromJson(const json& j) {
        DispatchFlow flow;
        flow.call = DirectCallFromJson(j.at("call"));
        ReadOptional(j, "wait", flow.wait);
        flow.wait = std::max(0.0f, flow.wait);

        if (j.contains("condition")) {
            const json& c = j.at("condition");
            const std::string type = c.at("type").get<std::string>();

            if (type == FlowAlways::saveName) flow.condition = FlowAlways{};
            else if (type == FlowVariable::saveName) {
                json comparison = c;
                comparison.erase("type");
                if (c.contains("comparison")) comparison["type"] = c.at("comparison");
                flow.condition = FlowVariable{ConditionFromJson(comparison)};
            }
            else if (type == FlowChance::saveName) {
                FlowChance chance;
                ReadOptional(c, "chance", chance.chance);
                flow.condition = chance;
            }
            else throw std::runtime_error("unknown flow condition \"" + type + "\"");
        }

        return flow;
    }

    json DispatchToJson(const Dispatch& dispatch) {
        json j = {{"payload", PayloadToJson(dispatch.payload)}, {"tag", dispatch.tagId}};

        // Only written when there is one, so dispatches without a delay save as before.
        if (dispatch.delay > 0.0f) j["delay"] = dispatch.delay;
        if (dispatch.cooldown > 0.0f) j["cooldown"] = dispatch.cooldown;
        if (dispatch.cooldownTriggers != 1) j["cooldownTriggers"] = dispatch.cooldownTriggers;
        if (!dispatch.name.empty()) j["name"] = dispatch.name;
        if (!dispatch.useTag) j["useTag"] = false;

        if (!dispatch.flows.empty()) {
            json flows = json::array();
            for (const DispatchFlow& flow : dispatch.flows) flows.push_back(FlowToJson(flow));
            j["flows"] = std::move(flows);
        }

        return j;
    }

    Dispatch DispatchFromJson(const json& j) {
        Dispatch dispatch;
        dispatch.payload = PayloadFromJson<DispatchPayload>(j.at("payload"));
        ReadOptional(j, "tag", dispatch.tagId);
        ReadOptional(j, "delay", dispatch.delay);
        ReadOptional(j, "cooldown", dispatch.cooldown);
        ReadOptional(j, "cooldownTriggers", dispatch.cooldownTriggers);
        ReadOptional(j, "name", dispatch.name);
        ReadOptional(j, "useTag", dispatch.useTag);
        dispatch.cooldownTriggers = std::max(1, dispatch.cooldownTriggers);

        if (j.contains("flows")) {
            const json& flows = j.at("flows");
            for (size_t i = 0; i < flows.size(); ++i) {
                try {
                    dispatch.flows.push_back(FlowFromJson(flows[i]));
                } catch (const std::exception& exception) {
                    spdlog::warn("Dispatch '{}': skipped flow {}: {}", dispatch.name, i, exception.what());
                }
            }
        }

        return dispatch;
    }

    // Only written when there is something to write, so objects without
    // events save exactly as before.
    void SaveEventsAndDispatches(json& objectJson, const std::vector<Event>& events, const std::vector<Dispatch>& dispatches) {
        if (!events.empty()) {
            json eventArray = json::array();
            for (const Event& event : events) eventArray.push_back(EventToJson(event));
            objectJson["events"] = std::move(eventArray);
        }

        if (!dispatches.empty()) {
            json dispatchArray = json::array();
            for (const Dispatch& dispatch : dispatches) dispatchArray.push_back(DispatchToJson(dispatch));
            objectJson["dispatches"] = std::move(dispatchArray);
        }
    }

    template <typename T, typename FromJson>
    void LoadList(const json& objectJson, const char* key, const char* ownerKind, const ID ownerID,
                  std::vector<T>& out, FromJson&& fromJson) {
        out.clear();
        if (!objectJson.contains(key)) return;

        const json& array = objectJson.at(key);
        if (!array.is_array()) {
            spdlog::warn("{} {}: \"{}\" is not an array, ignored", ownerKind, ownerID, key);
            return;
        }

        for (size_t i = 0; i < array.size(); ++i) {
            try {
                out.push_back(fromJson(array[i]));
            } catch (const std::exception& exception) {
                spdlog::warn("{} {}: skipped {} entry {}: {}", ownerKind, ownerID, key, i, exception.what());
            }
        }
    }

    void LoadEventsAndDispatches(const json& objectJson, const char* ownerKind, const ID ownerID,
                                 std::vector<Event>& events, std::vector<Dispatch>& dispatches) {
        LoadList(objectJson, "events", ownerKind, ownerID, events, EventFromJson);
        LoadList(objectJson, "dispatches", ownerKind, ownerID, dispatches, DispatchFromJson);
    }

    void LoadEntities(const json& levelData, Level& level) {
        level.entities.clear();

        if (!levelData.contains("entities")) {
            return;
        }

        ID highestEntityID = 0;

        for (const json& entityJson : levelData["entities"]) {
            Entity entity;

            entity.id = entityJson.at("id").get<ID>();
            entity.name = entityJson.value("name", "Entity");
            entity.enabled = entityJson.value("enabled", true);
            entity.persistent = entityJson.value("persistent", false);
            entity.persistenceKey = entityJson.value("persistenceKey", std::string{});
            entity.attachedLevelId = level.id;

            LoadTagIds(entityJson, "Entity", entity.id, entity.tagIds);
            LoadObjectState(entityJson, entity);
            LoadEventsAndDispatches(entityJson, "Entity", entity.id, entity.events, entity.dispatches);

            if (entityJson.contains("prefab")) entity.prefabLink = PrefabLinkFromJson(entityJson["prefab"]);

            highestEntityID = std::max(highestEntityID, entity.id);
            level.entities.push_back(entity);
        }

        level.nextEntityID = highestEntityID + 1;
    }

    void SaveEntities(json& levelData, const std::vector<const Entity*>& entities) {
        levelData["entities"] = json::array();

        for (const Entity* entity : entities) {
            json entityJson = {
                {"id", entity->id},
                {"name", entity->name},
                {"enabled", entity->enabled},
                {"persistent", entity->persistent},
                {"persistenceKey", entity->persistenceKey},
                {"tagIds", entity->tagIds}
            };

            SaveObjectState(entityJson, *entity);
            if (entity->prefabLink.IsInstance()) entityJson["prefab"] = PrefabLinkToJson(entity->prefabLink);
            SaveEventsAndDispatches(entityJson, entity->events, entity->dispatches);

            levelData["entities"].push_back(std::move(entityJson));
        }
    }

    void LoadTextures(const json& levelData, Level& level) {
        level.textures.clear();

        if (!levelData.contains("textures")) {
            return;
        }

        for (const json& textureJson : levelData["textures"]) {
            Texture texture;

            if (textureJson.is_object()) {
                texture.fileName = textureJson.value("fileName", "");
            }

            if (!texture.fileName.empty()) {
                level.textures.push_back(texture);
            }
        }
    }

    void SaveTextures(json& levelData, const Level& level) {
        levelData["textures"] = json::array();

        for (const Texture& texture : level.textures) {
            if (texture.fileName.empty()) {
                continue;
            }

            levelData["textures"].push_back({
                {"fileName", texture.fileName}
            });
        }
    }

    void LoadSounds(const json& levelData, Level& level) {
        level.sounds.clear();

        if (!levelData.contains("sounds")) {
            return;
        }

        for (const json& soundJson : levelData["sounds"]) {
            Sound sound;

            if (soundJson.is_object()) {
                sound.fileName = soundJson.value("fileName", "");
            }
            else if (soundJson.is_string()) {
                sound.fileName = fs::path(soundJson.get<std::string>()
                ).stem().string();
            }

            if (!sound.fileName.empty()) level.sounds.push_back(sound);
        }
    }

    void SaveSounds(json &levelData, const Level &level) {
        levelData["sounds"] = json::array();

        for (const Sound &sound: level.sounds) {
            if (sound.fileName.empty()) continue;

            levelData["sounds"].push_back({{"fileName", sound.fileName}});
        }
    }

    // A surface's animation mode and frames, each frame with its own
    // placement, stored on the surface's own object.
    Vector2 ReadVector2(const json &parent, const char *key, const Vector2 fallback) {
        if (!parent.contains(key)) return fallback;
        const json &value = parent.at(key);
        if (!value.is_array() || value.size() < 2) return fallback;
        return {value.at(0).get<float>(), value.at(1).get<float>()};
    }

    void LoadSurfaceTexture(const json &surfaceJson, SurfaceTexture &texture) {
        texture = {};

        if (surfaceJson.contains("frames") && surfaceJson.at("frames").is_array()) {
            for (const json &frameJson: surfaceJson.at("frames")) {
                if (!frameJson.is_object()) continue;

                TextureFrame frame;
                frame.texture = frameJson.value("texture", std::string{});
                frame.duration = frameJson.value("duration", SurfaceTexture::DEFAULT_FRAME_DURATION);
                frame.textureOffset = ReadVector2(frameJson, "offset", {0.0f, 0.0f});
                frame.textureScale = ReadVector2(frameJson, "scale", {1.0f, 1.0f});
                frame.flipTextureX = frameJson.value("flipX", false);
                frame.flipTextureY = frameJson.value("flipY", false);
                frame.offsetPerSecond = ReadVector2(frameJson, "offsetPerSecond", {0.0f, 0.0f});
                texture.frames.push_back(std::move(frame));
            }
        }

        const std::string modeName = surfaceJson.value("animation", std::string{TEXTURE_ANIMATION_MODES[0].name});

        if (const std::optional<TextureAnimationMode> mode = FindTextureAnimationModeByName(modeName)) texture.animation = *mode;
        else spdlog::warn("Unknown texture animation '{}', using {}", modeName, TEXTURE_ANIMATION_MODES[0].name);

        texture.phaseOffset = surfaceJson.value("phaseOffset", 0.0f);
    }

    void SaveSurfaceTexture(json &surfaceJson, const SurfaceTexture &texture) {
        json frames = json::array();
        for (const TextureFrame &frame: texture.frames) {
            frames.push_back({
                {"texture", frame.texture},
                {"duration", frame.duration},
                {"offset", {frame.textureOffset.x, frame.textureOffset.y}},
                {"scale", {frame.textureScale.x, frame.textureScale.y}},
                {"flipX", frame.flipTextureX},
                {"flipY", frame.flipTextureY},
                {"offsetPerSecond", {frame.offsetPerSecond.x, frame.offsetPerSecond.y}},
            });
        }

        const TextureAnimationModeInfo *mode = FindTextureAnimationMode(texture.animation);

        surfaceJson["frames"] = std::move(frames);
        surfaceJson["animation"] = mode != nullptr ? mode->name : TEXTURE_ANIMATION_MODES[0].name;
        // Only when set, so levels without one stay as they were.
        if (texture.phaseOffset != 0.0f) surfaceJson["phaseOffset"] = texture.phaseOffset;
    }

    void LoadWallSurface(const json &surfaceJson, WallSurface &surface) {
        if (!surfaceJson.is_object()) return;

        LoadSurfaceTexture(surfaceJson, surface.texture);

        const std::string anchorName = surfaceJson.value("anchor", std::string{WALL_TEXTURE_ANCHORS[0].name});

        if (const std::optional<WallTextureAnchor> anchor = FindWallTextureAnchorByName(anchorName)) surface.anchor = *anchor;
        else spdlog::warn("Unknown wall texture anchor '{}', using {}", anchorName, WALL_TEXTURE_ANCHORS[0].name);
    }

    void LoadWalls(const json &levelData, Level &level) {
        level.walls.clear();

        if (!levelData.contains("walls") || !levelData.at("walls").is_array()) return;

        ID highestWallID = 0;
        std::unordered_set<ID> seenWallIDs;

        const json &wallsJson = levelData.at("walls");

        for (int i = 0; i < static_cast<int>(wallsJson.size()); ++i) {
            const json &wallJson = wallsJson.at(i);

            const Vector2 start = {
                wallJson.at("start").at(0).get<float>(),
                wallJson.at("start").at(1).get<float>()
            };

            const Vector2 end = {
                wallJson.at("end").at(0).get<float>(),
                wallJson.at("end").at(1).get<float>()
            };

            Vector4 color = {1.0f, 1.0f, 1.0f,1.0f};

            if (wallJson.contains("color")) {
                const json &colorJson = wallJson.at("color");

                if (colorJson.is_array() && colorJson.size() >= 4) {
                    color = {
                        colorJson.at(0).get<float>(),
                        colorJson.at(1).get<float>(),
                        colorJson.at(2).get<float>(),
                        colorJson.at(3).get<float>()
                    };
                }
            }

            Wall wall(
                start,
                end,
                color,
                LoadIDField(wallJson, "frontSector", INVALID_ID),
                LoadIDField(wallJson, "backSector", INVALID_ID)
            );

            if (wallJson.contains("top")) LoadWallSurface(wallJson.at("top"), wall.top);
            if (wallJson.contains("bottom")) LoadWallSurface(wallJson.at("bottom"), wall.bottom);
            if (wallJson.contains("middle")) LoadWallSurface(wallJson.at("middle"), wall.middle);
            wall.middleHasCollision = wallJson.value("middleHasCollision", wall.middleHasCollision);
            wall.middleIgnoredByRaycast = wallJson.value("middleIgnoredByRaycast", wall.middleIgnoredByRaycast);
            wall.blocksPathfinders = wallJson.value("blocksPathfinders", wall.blocksPathfinders);
            wall.blocksSound = wallJson.value("blocksSound", wall.blocksSound);
            wall.frontVoid = wallJson.value("frontVoid", false);
            wall.backVoid = wallJson.value("backVoid", false);
            wall.gatewayTarget = LoadIDField(wallJson, "gatewayTarget", INVALID_ID);
            {
                const std::string sideName = wallJson.value("gatewaySide", std::string{GATEWAY_SIDE_NAMES[0]});
                for (int side = 0; side < 3; ++side)
                    if (sideName == GATEWAY_SIDE_NAMES[side]) wall.gatewaySide = static_cast<GatewaySide>(side);
            }
            wall.angle = wallJson.value("angle", 0.0f);

            wall.id = LoadIDField(wallJson,"id",static_cast<ID>(i));

            if (wall.id == INVALID_ID) wall.id = static_cast<ID>(i);

            if (seenWallIDs.contains(wall.id)) {
                const ID reassigned = highestWallID + 1;

                spdlog::warn(
                    "LoadWalls: duplicate wall id {} at array index {} - "
                    "reassigning to {}",
                    wall.id,
                    i,
                    reassigned
                );

                wall.id = reassigned;
            }

            seenWallIDs.insert(wall.id);
            highestWallID = std::max(highestWallID, wall.id);

            wall.name = wallJson.value("name", std::string{});

            LoadTagIds(wallJson, "Wall", wall.id, wall.tagIds);
            LoadObjectState(wallJson, wall);
            LoadEventsAndDispatches(wallJson, "Wall", wall.id, wall.events, wall.dispatches);

            level.walls.push_back(std::move(wall));
        }

        level.nextWallID = std::max(level.nextWallID,highestWallID + 1);
    }

    json SaveWallSurface(const WallSurface &surface) {
        const WallTextureAnchorInfo *anchor = FindWallTextureAnchor(surface.anchor);

        json surfaceJson = {
            {"anchor", anchor != nullptr ? anchor->name : WALL_TEXTURE_ANCHORS[0].name}
        };

        SaveSurfaceTexture(surfaceJson, surface.texture);
        return surfaceJson;
    }

    void SaveWalls(json &levelData, const Level &level) {
        levelData["walls"] = json::array();

        for (const Wall &wall: level.walls) {
            json wallJson = {
                {"id", wall.id},
                {"name", wall.name},
                {
                    "start", {
                        wall.start.x,
                        wall.start.y
                    }
                },
                {
                    "end", {
                        wall.end.x,
                        wall.end.y
                    }
                },
                {
                    "color", {
                        wall.color.x,
                        wall.color.y,
                        wall.color.z,
                        wall.color.w
                    }
                },
                {"top", SaveWallSurface(wall.top)},
                {"bottom", SaveWallSurface(wall.bottom)},
                {"middle", SaveWallSurface(wall.middle)},
                {"middleHasCollision", wall.middleHasCollision},
                {"middleIgnoredByRaycast", wall.middleIgnoredByRaycast},
                {"blocksPathfinders", wall.blocksPathfinders},
                {"blocksSound", wall.blocksSound},
                {"gatewayTarget", wall.gatewayTarget},
                {"gatewaySide", GATEWAY_SIDE_NAMES[static_cast<int>(wall.gatewaySide)]},
                {"frontSector", wall.frontSector},
                {"backSector", wall.backSector},
                {"tagIds", wall.tagIds},
                {"angle", wall.angle}
            };

            // Only written on a wall next to a hole, which most never are.
            if (wall.frontVoid) wallJson["frontVoid"] = true;
            if (wall.backVoid) wallJson["backVoid"] = true;
            SaveObjectState(wallJson, wall);

            SaveEventsAndDispatches(wallJson, wall.events, wall.dispatches);
            levelData["walls"].push_back(std::move(wallJson));
        }
    }

    void LoadLinedefs(const json &levelData, Level &level) {
        level.linedefs.clear();

        if (!levelData.contains("linedefs") || !levelData.at("linedefs").is_array()) return;

        ID highestLinedefID = 0;
        std::unordered_set<ID> seenLinedefIDs;

        const json &linedefsJson = levelData.at("linedefs");

        for (int i = 0; i < static_cast<int>(linedefsJson.size()); ++i) {
            const json &linedefJson = linedefsJson.at(i);

            Linedef linedef(
                {linedefJson.at("start").at(0).get<float>(), linedefJson.at("start").at(1).get<float>()},
                {linedefJson.at("end").at(0).get<float>(), linedefJson.at("end").at(1).get<float>()}
            );

            linedef.id = LoadIDField(linedefJson, "id", static_cast<ID>(i));
            if (linedef.id == INVALID_ID) linedef.id = static_cast<ID>(i);

            if (seenLinedefIDs.contains(linedef.id)) {
                const ID reassigned = highestLinedefID + 1;
                spdlog::warn("LoadLinedefs: duplicate linedef id {} at array index {} - reassigning to {}",
                             linedef.id, i, reassigned);
                linedef.id = reassigned;
            }

            seenLinedefIDs.insert(linedef.id);
            highestLinedefID = std::max(highestLinedefID, linedef.id);

            linedef.name = linedefJson.value("name", std::string{});
            linedef.enabled = linedefJson.value("enabled", true);
            linedef.blocksPathfinders = linedefJson.value("blocksPathfinders", false);
            LoadObjectState(linedefJson, linedef);
            LoadEventsAndDispatches(linedefJson, "Linedef", linedef.id, linedef.events, linedef.dispatches);

            level.linedefs.push_back(std::move(linedef));
        }

        level.nextLinedefID = std::max(level.nextLinedefID, highestLinedefID + 1);
    }

    void SaveLinedefs(json &levelData, const Level &level) {
        levelData["linedefs"] = json::array();

        for (const Linedef &linedef: level.linedefs) {
            json linedefJson = {
                {"id", linedef.id},
                {"name", linedef.name},
                {"start", {linedef.start.x, linedef.start.y}},
                {"end", {linedef.end.x, linedef.end.y}},
                {"enabled", linedef.enabled},
                {"blocksPathfinders", linedef.blocksPathfinders}
            };

            SaveObjectState(linedefJson, linedef);
            SaveEventsAndDispatches(linedefJson, linedef.events, linedef.dispatches);
            levelData["linedefs"].push_back(std::move(linedefJson));
        }
    }

    // Loads a sector's optional "scripts" array. Levels saved before sector
    // scripts existed simply have no such key and load with none attached.
    // Unlike entity scripts, the file name is kept exactly as saved (a
    // project-relative path, no extension) rather than reduced to its stem.
    void LoadSectorScripts(const json &sectorJson, Sector &sector) {
        sector.scripts.clear();
        sector.nextScriptInstanceID = 1;

        if (!sectorJson.contains("scripts")) return;

        const json &scriptArray = sectorJson.at("scripts");

        if (!scriptArray.is_array()) {
            spdlog::warn("LoadSectors: sector {} 'scripts' is not an array - ignoring", sector.id);
            return;
        }

        std::unordered_set<ScriptInstanceID> usedInstanceIDs;

        for (const json &scriptJson: scriptArray) {
            if (!scriptJson.is_object()) {
                spdlog::warn("LoadSectors: sector {} has a script entry that is not an object - skipping", sector.id);
                continue;
            }

            SectorScript script;

            if (scriptJson.contains("fileName") && scriptJson.at("fileName").is_string())
                script.fileName = scriptJson.at("fileName").get<std::string>();

            // is_number_integer(), not is_number_unsigned(): BSON has no
            // unsigned types, so a saved (unsigned) ID comes back from
            // from_bson() as a plain signed integer.
            if (scriptJson.contains("instanceID") && scriptJson.at("instanceID").is_number_integer()) {
                const std::int64_t savedID = scriptJson.at("instanceID").get<std::int64_t>();
                if (savedID > 0) script.instanceID = static_cast<ScriptInstanceID>(savedID);
            }

            ScriptAttachmentSettingsFromJson(scriptJson, script);

            // Instance IDs must be unique within the sector; a missing or
            // duplicated one is replaced below, once every valid ID is known.
            if (script.instanceID != INVALID_SCRIPT_INSTANCE_ID && !usedInstanceIDs.insert(script.instanceID).second)
                script.instanceID = INVALID_SCRIPT_INSTANCE_ID;

            sector.scripts.push_back(std::move(script));
        }

        for (const SectorScript &script: sector.scripts)
            sector.nextScriptInstanceID = std::max(sector.nextScriptInstanceID, script.instanceID + 1);

        for (SectorScript &script: sector.scripts)
            if (script.instanceID == INVALID_SCRIPT_INSTANCE_ID) script.instanceID = sector.nextScriptInstanceID++;
    }

    void LoadSectors(const json &levelData, Level &level) {
        level.sectors.clear();

        if (!levelData.contains("sectors") || !levelData.at("sectors").is_array()) return;

        ID highestSectorID = 0;
        std::unordered_set<ID> seenSectorIDs;

        const auto loadVector2 = [](const json &parentJson,
                                    const char *field,
                                    const Vector2 &defaultValue) -> Vector2 {
            if (!parentJson.contains(field)) return defaultValue;

            const json &vectorJson = parentJson.at(field);

            if (!vectorJson.is_array() || vectorJson.size() != 2 ||
                !vectorJson[0].is_number() || !vectorJson[1].is_number()) {
                return defaultValue;
            }

            return {vectorJson[0].get<float>(),vectorJson[1].get<float>()};
        };

        const auto loadVector3 = [](const json &parentJson,
                                    const char *field,
                                    const Vector3 &defaultValue) -> Vector3 {
            if (!parentJson.contains(field)) return defaultValue;

            const json &vectorJson = parentJson.at(field);

            if (!vectorJson.is_array() || vectorJson.size() != 3) return defaultValue;

            return {
                vectorJson[0].get<float>(),
                vectorJson[1].get<float>(),
                vectorJson[2].get<float>()
            };
        };

        const auto loadSurface = [&loadVector2](const json &surfaceJson,
                                                const float defaultHeight) -> SectorSurface {
            SectorSurface surface;

            surface.height = surfaceJson.value("height", defaultHeight);
            surface.color = {
                surfaceJson["color"][0].get<float>(),
                surfaceJson["color"][1].get<float>(),
                surfaceJson["color"][2].get<float>(),
                surfaceJson["color"][3].get<float>(),
            };
            LoadSurfaceTexture(surfaceJson, surface.texture);

            const int slopeDirection = surfaceJson.value(
                "slopeDirection",
                static_cast<int>(PLUS_X)
            );

            if (slopeDirection >= static_cast<int>(PLUS_X) && slopeDirection <= static_cast<int>(MINUS_Z))
                surface.slopeDirection = static_cast<SlopeDirection>(slopeDirection);

            surface.slopeStrength = surfaceJson.value("slopeStrength", 0.0f);

            return surface;
        };

        const auto loadLoop = [](const json &loopJson) {
            std::vector<Vector2> loop;

            if (!loopJson.is_array()) return loop;

            loop.reserve(loopJson.size());

            for (const json &pointJson: loopJson) {
                if (!pointJson.is_object() ||
                    !pointJson.contains("x") ||
                    !pointJson.contains("y")) {
                    continue;
                }

                loop.emplace_back(
                    pointJson.at("x").get<float>(),
                    pointJson.at("y").get<float>()
                );
            }

            return loop;
        };

        const json &sectorArray = levelData.at("sectors");
        level.sectors.reserve(sectorArray.size());

        for (int sectorIndex = 0; sectorIndex < static_cast<int>(sectorArray.size()); ++sectorIndex) {
            const json &sectorJson = sectorArray[sectorIndex];

            if (!sectorJson.is_object()) {
                spdlog::warn("LoadSectors: sector at array index {} is not an object", sectorIndex);
                continue;
            }

            Sector sector;
            sector.vertices.clear();
            sector.innerLoops.clear();
            sector.triangles.clear();
            sector.floors.clear();

            sector.id = LoadIDField(sectorJson, "id", static_cast<ID>(sectorIndex));
            sector.parentID = LoadIDField(sectorJson, "parentID", static_cast<ID>(INVALID_ID));

            if (sector.id == INVALID_ID) sector.id = static_cast<ID>(sectorIndex);

            if (seenSectorIDs.contains(sector.id)) {
                ID reassignedID = highestSectorID + 1;

                while (seenSectorIDs.contains(reassignedID) || reassignedID == INVALID_ID) ++reassignedID;

                spdlog::warn(
                    "LoadSectors: duplicate sector id {} at array index {} "
                    "- reassigning to {}",
                    sector.id,
                    sectorIndex,
                    reassignedID
                );

                sector.id = reassignedID;
            }

            seenSectorIDs.insert(sector.id);
            highestSectorID = std::max(highestSectorID, sector.id);

            // Outer boundary
            if (sectorJson.contains("corners")) sector.vertices = loadLoop(sectorJson.at("corners"));

            // Hole boundaries
            if (sectorJson.contains("innerLoops") && sectorJson.at("innerLoops").is_array()) {
                const json &innerLoopArray = sectorJson.at("innerLoops");
                sector.innerLoops.reserve(innerLoopArray.size());

                for (int loopIndex = 0; loopIndex < static_cast<int>(innerLoopArray.size()); ++loopIndex) {
                    std::vector<Vector2> loop = loadLoop(innerLoopArray[loopIndex]);

                    if (loop.size() < 3) {
                        spdlog::warn(
                            "LoadSectors: sector {} inner loop {} has fewer "
                            "than three valid vertices - skipping",
                            sector.id,
                            loopIndex
                        );
                        continue;
                    }

                    sector.innerLoops.push_back(std::move(loop));
                }
            }

            if (sectorJson.contains("floors") && sectorJson.at("floors").is_array()) {
                const json &floorArray = sectorJson.at("floors");
                sector.floors.reserve(floorArray.size());

                for (int floorIndex = 0; floorIndex < static_cast<int>(floorArray.size()); ++floorIndex) {
                    const json &floorJson = floorArray[floorIndex];

                    if (!floorJson.is_object() ||
                        !floorJson.contains("floor") ||
                        !floorJson.at("floor").is_object() ||
                        !floorJson.contains("ceiling") ||
                        !floorJson.at("ceiling").is_object()) {
                        spdlog::warn(
                            "LoadSectors: sector {} floor {} is missing "
                            "floor or ceiling data",
                            sector.id,
                            floorIndex
                        );
                        continue;
                    }

                    SectorFloor sectorFloor;
                    sectorFloor.floor = loadSurface(floorJson.at("floor"), 0.0f);
                    sectorFloor.ceiling = loadSurface(floorJson.at("ceiling"), 40.0f);

                    // The floor's own layer; levels from before it have none.
                    LoadTagIds(floorJson, "Sector floor", sector.id, sectorFloor.tagIds);
                    LoadObjectState(floorJson, sectorFloor);
                    LoadEventsAndDispatches(floorJson, "Sector floor", sector.id, sectorFloor.events, sectorFloor.dispatches);
                    LoadPresetLink(floorJson, sectorFloor.presetLink);

                    // Equal heights are valid: that's a shut door.
                    if (sectorFloor.floor.height > sectorFloor.ceiling.height) {
                        spdlog::warn(
                            "LoadSectors: sector {} floor {} has invalid "
                            "heights [{}, {}] - skipping",
                            sector.id,
                            floorIndex,
                            sectorFloor.floor.height,
                            sectorFloor.ceiling.height
                        );
                        continue;
                    }

                    sector.floors.push_back(std::move(sectorFloor));
                }
            }

            std::ranges::sort(
                sector.floors,
                {},
                [](const SectorFloor &floor) {
                    return floor.floor.height;
                }
            );

            for (int floorIndex = 1; floorIndex < static_cast<int>(sector.floors.size()); ++floorIndex) {
                const SectorFloor &previous = sector.floors[floorIndex - 1];
                const SectorFloor &current = sector.floors[floorIndex];

                if (previous.ceiling.height > current.floor.height) {
                    spdlog::warn(
                        "LoadSectors: sector {} floors {} and {} overlap",
                        sector.id,
                        floorIndex - 1,
                        floorIndex
                    );
                }
            }

            if (sector.floors.empty()) {
                spdlog::warn(
                    "LoadSectors: sector {} has no valid floors - "
                    "inserting one default floor",
                    sector.id
                );

                sector.floors.push_back({
                    {
                        0.0f,
                        {1.0f, 1.0f, 1.0f, 1.0f},
                        {}
                    },
                    {
                        40.0f,
                        {1.0f, 1.0f, 1.0f, 1.0f},
                        {}
                    }
                });
            }

            sector.light = loadVector3(
                sectorJson,
                "light",
                {255.0f, 255.0f, 255.0f}
            );

            // Triangles are derived rather than serialized.
            sector.triangles = Geometry::Triangulate(
                sector.vertices,
                sector.innerLoops
            );

            sector.name = sectorJson.at("name");

            // Levels from before floors had them: the sector's own tags,
            // events and dispatches go onto floor 1, ahead of its own.
            std::vector<uint16_t> oldTagIds;
            if (sectorJson.contains("tagIds")) {
                LoadTagIds(sectorJson, "Sector", sector.id, oldTagIds);
            } else if (sectorJson.contains("tagId")) {
                // Legacy single-tag format (pre-multi-tag) - load as a
                // one-element vector rather than dropping the tag.
                const json &legacyTagId = sectorJson.at("tagId");

                if (legacyTagId.is_number_unsigned() || legacyTagId.is_number_integer())
                    oldTagIds.push_back(legacyTagId.get<uint16_t>());
                else
                    spdlog::warn("Sector {}: malformed legacy tag data - skipping", sector.id);
            }

            LoadSectorScripts(sectorJson, sector);

            std::vector<Event> oldEvents;
            std::vector<Dispatch> oldDispatches;
            LoadEventsAndDispatches(sectorJson, "Sector", sector.id, oldEvents, oldDispatches);

            if (!sector.floors.empty()) {
                SectorFloor &first = sector.floors.front();
                SectorPresetLink &link = first.presetLink;

                if (!link.IsLinked()) {
                    // Ahead of floor 1's own, so a whole-sector preset link's
                    // event rows still line up.
                    for (const uint16_t tag: first.tagIds)
                        if (std::ranges::find(oldTagIds, tag) == oldTagIds.end()) oldTagIds.push_back(tag);
                    first.tagIds = std::move(oldTagIds);
                    first.events.insert(first.events.begin(), oldEvents.begin(), oldEvents.end());
                    first.dispatches.insert(first.dispatches.begin(), oldDispatches.begin(), oldDispatches.end());
                } else {
                    // Floor 1 follows a preset of its own: the sector's come
                    // after its rows, as the floor's own additions, so
                    // syncing with the preset keeps them.
                    bool newTag = false;
                    for (const uint16_t tag: oldTagIds)
                        if (std::ranges::find(first.tagIds, tag) == first.tagIds.end()) {
                            first.tagIds.push_back(tag);
                            newTag = true;
                        }
                    if (newTag && std::ranges::find(link.overrides, std::string("tags")) == link.overrides.end())
                        link.overrides.emplace_back("tags");

                    const size_t eventsBefore = first.events.size();
                    first.events.insert(first.events.end(), oldEvents.begin(), oldEvents.end());
                    for (size_t i = eventsBefore; i < first.events.size(); ++i) link.added.push_back("events/" + std::to_string(i));

                    const size_t dispatchesBefore = first.dispatches.size();
                    first.dispatches.insert(first.dispatches.end(), oldDispatches.begin(), oldDispatches.end());
                    const std::vector<std::string> keys = SectorPreset::DispatchKeys(first.dispatches);
                    for (size_t i = dispatchesBefore; i < keys.size(); ++i) link.added.push_back("dispatches/" + keys[i]);
                }
            }

            LoadPresetLink(sectorJson, sector.presetLink);

            level.sectors.push_back(std::move(sector));
        }

        level.nextSectorID = std::max(
            level.nextSectorID,
            highestSectorID + 1
        );
    }

    void SaveSectors(json &levelData, const Level &level) {
        const auto saveLoop = [](const std::vector<Vector2> &loop) {
            json loopJson = json::array();

            for (const Vector2 &point: loop) {
                loopJson.push_back({
                    {"x", point.x},
                    {"y", point.y}
                });
            }

            return loopJson;
        };

        const auto saveSurface = [](const SectorSurface &surface) {
            json surfaceJson{
                {"height", surface.height},
                {
                    "color",
                    {surface.color.x, surface.color.y, surface.color.z, surface.color.w},
                },
                {
                    "slopeDirection",
                    static_cast<int>(surface.slopeDirection)
                },
                {"slopeStrength", surface.slopeStrength}
            };

            SaveSurfaceTexture(surfaceJson, surface.texture);
            return surfaceJson;
        };

        json sectorArray = json::array();

        for (const Sector &sector: level.sectors) {
            json innerLoopArray = json::array();

            for (const std::vector<Vector2> &innerLoop:
                 sector.innerLoops) {
                innerLoopArray.push_back(saveLoop(innerLoop));
            }

            json floorArray = json::array();

            // The override lists are worked out here, against the preset as it
            // is now: whoever saves, loading must know which events are the
            // sector's own, or it would drop the ones the sector added.
            Sector refreshed = sector;
            SectorPreset::Refresh(refreshed);

            for (const SectorFloor &sectorFloor: refreshed.floors) {
                json floorJson = {
                    {"floor", saveSurface(sectorFloor.floor)},
                    {"ceiling", saveSurface(sectorFloor.ceiling)}
                };

                // Only written when there is something, so floors without a
                // layer save as before.
                if (!sectorFloor.tagIds.empty()) floorJson["tagIds"] = sectorFloor.tagIds;
                SaveObjectState(floorJson, sectorFloor);
                SaveEventsAndDispatches(floorJson, sectorFloor.events, sectorFloor.dispatches);
                SavePresetLink(floorJson, sectorFloor.presetLink);

                floorArray.push_back(std::move(floorJson));
            }

            json sectorJson = {
                {"id", sector.id},
                {"corners", saveLoop(sector.vertices)},
                {"innerLoops", std::move(innerLoopArray)},
                {"floors", std::move(floorArray)},
                {
                    "light",
                    {
                        sector.light.x,
                        sector.light.y,
                        sector.light.z
                    }
                },
                {"name", sector.name},
                    {"parentID", sector.parentID}
            };

            // Only written when there is something to write, so levels
            // without sector scripts save exactly as they did before.
            if (!sector.scripts.empty()) {
                json scriptArray = json::array();

                for (const SectorScript &script: sector.scripts)
                    scriptArray.push_back(ScriptAttachmentToJson(script));

                sectorJson["scripts"] = std::move(scriptArray);
            }

            // Only written for linked sectors, so other levels save as before.
            SavePresetLink(sectorJson, refreshed.presetLink);

            sectorArray.push_back(std::move(sectorJson));
        }

        levelData["sectors"] = std::move(sectorArray);
    }

    json Vec3Json(const Vector3& v) { return {v.x, v.y, v.z}; }
    Vector3 Vec3FromJson(const json& j) { return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()}; }
}

// ── Per-component JSON ───────────────────────────────────────────────────────
// Each component's own fields, keyed exactly as level.bson stores them, but
// without "ownerID"/"instanceID" - the level save adds those, and prefab
// syncing compares these objects field by field (see Prefab.cpp).
namespace LevelSerialization {
    json ComponentOwnFieldsToJson(const ComponentTransform& c) {
        return {
            {"position", Vec3Json(c.position)},
            {"rotation", {c.rotation.x, c.rotation.y, c.rotation.z, c.rotation.w}},
            {"sectorIndex", c.sectorIndex},
            {"scale", Vec3Json(c.scale)},
            {"heightMode", static_cast<int>(c.heightMode)}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentTransform& c) {
        c.position = Vec3FromJson(j["position"]);
        c.rotation = Quaternion{
            j["rotation"][0].get<float>(),
            j["rotation"][1].get<float>(),
            j["rotation"][2].get<float>(),
            j["rotation"][3].get<float>()
        }.Normalized();
        c.sectorIndex = j["sectorIndex"].get<int>();
        c.scale = Vec3FromJson(j["scale"]);

        // Missing in levels and prefabs saved before Height Mode: Free.
        c.heightMode = HeightMode::FREE;
        if (const auto it = j.find("heightMode"); it != j.end() && it->is_number_integer()) {
            const int mode = it->get<int>();
            if (mode >= static_cast<int>(HeightMode::FREE) && mode <= static_cast<int>(HeightMode::CEILING))
                c.heightMode = static_cast<HeightMode>(mode);
        }
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentSprite& c) {
        return {
            {"offset", Vec3Json(c.offset)},
            {"textureFileNames", c.textureFileNames},
            {"sideCount", static_cast<int>(c.sideCount)},
            {"color", {c.color.x, c.color.y, c.color.z, c.color.w}},
            {"isStatic", c.isStatic},
            {"isActive", c.isActive}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentSprite& c) {
        const auto textureFileNames = j.at("textureFileNames").get<std::array<std::string, 8>>();
        const int sideCountValue = j.at("sideCount").get<int>();

        if (sideCountValue != SIDECOUNT_SINGLE &&
            sideCountValue != SIDECOUNT_90 &&
            sideCountValue != SIDECOUNT_45) return false;

        c.textureFileNames = textureFileNames;
        c.sideCount = static_cast<SideCount>(sideCountValue);
        c.color = {
            j["color"][0].get<float>(),
            j["color"][1].get<float>(),
            j["color"][2].get<float>(),
            j["color"][3].get<float>()
        };
        c.isStatic = j.value("isStatic", false);
        c.isActive = j.value("isActive", true);
        if (j.contains("offset")) c.offset = Vec3FromJson(j["offset"]);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentAudioSource& c) {
        return {
            {"offset", Vec3Json(c.offset)},
            {"soundFileName", c.soundFileName},
            {"pitch", c.pitch},
            {"gain", c.gain},
            {"looping", c.looping},
            {"playOnStart", c.playOnStart},
            {"referenceDistance", c.referenceDistance},
            {"maxDistance", c.maxDistance},
            {"rollOffFactor", c.rollOffFactor},
            {"innerConeAngle", c.innerConeAngle},
            {"outerConeAngle", c.outerConeAngle},
            {"outerGain", c.outerGain}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentAudioSource& c) {
        c.soundFileName = j.value("soundFileName", std::string{});
        c.pitch = j.value("pitch", 1.0f);
        c.gain = j.value("gain", 1.0f);
        c.looping = j.value("looping", false);
        c.playOnStart = j.value("playOnStart", false);
        c.referenceDistance = j.value("referenceDistance", 1.0f);
        c.maxDistance = j.value("maxDistance", 10000.0f);
        c.rollOffFactor = j.value("rollOffFactor", 1.0f);
        c.innerConeAngle = j.value("innerConeAngle", 360.0f);
        c.outerConeAngle = j.value("outerConeAngle", 360.0f);
        c.outerGain = j.value("outerGain", 0.0f);
        if (j.contains("offset")) c.offset = Vec3FromJson(j["offset"]);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentScript& c) {
        json scriptJson = ScriptAttachmentToJson(c);
        scriptJson.erase("instanceID");
        return scriptJson;
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentScript& c) {
        ScriptAttachmentSettingsFromJson(j, c);

        // Keep the full saved path (Assets-relative, no extension) - NOT
        // just its stem. Reducing to the stem used to drop any subfolder
        // ("Scripts/Doors/Switch" -> "Switch"), so on the next load
        // LuaScriptSystem would look for "Switch.lua" directly under Assets
        // and silently fail to find every script organized into a subfolder.
        c.fileName = j.value("fileName", std::string{});
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentUITransform& c) {
        return {
            {"anchorMin", {c.anchorMin.x, c.anchorMin.y}},
            {"anchorMax", {c.anchorMax.x, c.anchorMax.y}},
            {"pivot", {c.pivot.x, c.pivot.y}},
            {"position", {c.position.x, c.position.y}},
            {"scale", {c.scale.x, c.scale.y}},
            {"rotation", c.rotation}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentUITransform& c) {
        auto readVector2 = [&j](const char* key, Vector2& out) {
            if (j.contains(key)) out = {j[key][0].get<float>(), j[key][1].get<float>()};
        };

        readVector2("anchorMin", c.anchorMin);
        readVector2("anchorMax", c.anchorMax);
        readVector2("pivot", c.pivot);
        readVector2("position", c.position);
        readVector2("scale", c.scale);
        c.rotation = j.value("rotation", c.rotation);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentUISprite& c) {
        return {
            {"texture", c.texture},
            {"color", {c.color.x, c.color.y, c.color.z, c.color.w}},
            {"isActive", c.isActive},
            {"drawOrder", c.drawOrder},
            {"fillWhenEmpty", c.fillWhenEmpty}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentUISprite& c) {
        c.texture = j.value("texture", "");
        c.isActive = j.value("isActive", true);
        c.drawOrder = j.value("drawOrder", 0);
        c.fillWhenEmpty = j.value("fillWhenEmpty", true);

        if (j.contains("color") && j["color"].is_array() && j["color"].size() == 4) {
            const json& colorJson = j["color"];
            c.color = {
                colorJson[0].get<float>(),
                colorJson[1].get<float>(),
                colorJson[2].get<float>(),
                colorJson[3].get<float>()
            };
        }
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentUIText& c) {
        json j = {
            {"text", c.text},
            {"font", c.font},
            {"fontSize", c.fontSize},
            {"color", {c.color.x, c.color.y, c.color.z, c.color.w}},
            {"variable", c.variable},
            {"prefix", c.prefix},
            {"suffix", c.suffix}
        };
        return j;
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentUIText& c) {
        c.text = j.value("text", "");
        c.font = j.value("font", "");
        c.fontSize = j.value("fontSize", DEFAULT_UI_FONT_SIZE);
        c.variable = j.value("variable", EventVariableID{0});
        c.prefix = j.value("prefix", "");
        c.suffix = j.value("suffix", "");

        if (j.contains("color") && j["color"].is_array() && j["color"].size() == 4) {
            const json& colorJson = j["color"];
            c.color = {
                colorJson[0].get<float>(),
                colorJson[1].get<float>(),
                colorJson[2].get<float>(),
                colorJson[3].get<float>()
            };
        }
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentUIButton& c) {
        const auto color = [](const Vector4& v) { return json::array({v.x, v.y, v.z, v.w}); };
        return {
            {"interactable", c.interactable},
            {"normalColor", color(c.normalColor)},
            {"hoverColor", color(c.hoverColor)},
            {"pressedColor", color(c.pressedColor)},
            {"disabledColor", color(c.disabledColor)},
            {"normalTexture", c.normalTexture},
            {"hoverTexture", c.hoverTexture},
            {"pressedTexture", c.pressedTexture},
            {"disabledTexture", c.disabledTexture},
            {"hoverSound", c.hoverSound},
            {"clickSound", c.clickSound}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentUIButton& c) {
        const auto readColor = [&](const char* key, Vector4& out) {
            if (!j.contains(key) || !j[key].is_array() || j[key].size() != 4) return;
            const json& v = j[key];
            out = {v[0].get<float>(), v[1].get<float>(), v[2].get<float>(), v[3].get<float>()};
        };

        c.interactable = j.value("interactable", true);
        readColor("normalColor", c.normalColor);
        readColor("hoverColor", c.hoverColor);
        readColor("pressedColor", c.pressedColor);
        readColor("disabledColor", c.disabledColor);
        c.normalTexture = j.value("normalTexture", "");
        c.hoverTexture = j.value("hoverTexture", "");
        c.pressedTexture = j.value("pressedTexture", "");
        c.disabledTexture = j.value("disabledTexture", "");
        c.hoverSound = j.value("hoverSound", "");
        c.clickSound = j.value("clickSound", "");
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentPlayerController& c) {
        return {
            {"isActive", c.isActive},
            {"velocity", Vec3Json(c.velocity)},
            {"speed", c.speed},
            {"jumpPower", c.jumpPower},
            {"runningSpeed", c.runningSpeed},
            {"strafeSpeed", c.strafeSpeed},
            {"runningStrafeSpeed", c.runningStrafeSpeed},
            {"canOnlyRunForwards", c.canOnlyRunForwards},
            {"alwaysRun", c.alwaysRun},
            {"canJump", c.canJump},
            {"eyeHeight", c.eyeHeight},
            {"viewBob", c.viewBob},
            {"viewBobAmount", c.viewBobAmount},
            {"viewBobSpeed", c.viewBobSpeed},
            {"sensitivityX", c.sensitivityX},
            {"sensitivityY", c.sensitivityY},
            {"minPitch", c.minPitch},
            {"maxPitch", c.maxPitch},
            {"minYaw", c.minYaw},
            {"maxYaw", c.maxYaw},
            {"jumpBufferMs", c.jumpBufferMs},
            {"friction", c.friction},
            {"airControl", c.airControl},
            {"useKey", static_cast<int>(c.useKey)},
            {"forwardKey", static_cast<int>(c.forward)},
            {"backwardsKey", static_cast<int>(c.backwards)},
            {"leftKey", static_cast<int>(c.left)},
            {"rightKey", static_cast<int>(c.right)},
            {"jumpKey", static_cast<int>(c.jump)},
            {"runKey", static_cast<int>(c.run)},
            {"useReach", c.useReach},
            {"useRayType", static_cast<int>(c.useRayType)}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentPlayerController& c) {
        c.isActive = j.value("isActive", true);
        c.speed = j.value("speed", 46.0f);
        c.runningSpeed = j.value("runningSpeed", 90.0f);
        // Files from before strafing had its own speeds: Doom's side/forward
        // ratios (24/25 walking, 40/50 running), and running stays forward
        // only, as it was then.
        c.strafeSpeed = j.value("strafeSpeed", c.speed * (24.0f / 25.0f));
        c.runningStrafeSpeed = j.value("runningStrafeSpeed", c.runningSpeed * (40.0f / 50.0f));
        c.canOnlyRunForwards = j.value("canOnlyRunForwards", true);
        // Off for files from before Always Run, so they play the same.
        c.alwaysRun = j.value("alwaysRun", false);
        // On for files from before Can Jump: they could always jump.
        c.canJump = j.value("canJump", true);
        c.jumpPower = j.value("jumpPower", 100.0f);
        c.eyeHeight = j.value("eyeHeight", 12.0f);
        // Off for files from before the view bob, so they look the same.
        c.viewBob = j.value("viewBob", false);
        c.viewBobAmount = j.value("viewBobAmount", 8.0f);
        c.viewBobSpeed = j.value("viewBobSpeed", 1.75f);
        c.sensitivityX = j.value("sensitivityX", 0.5f);
        c.sensitivityY = j.value("sensitivityY", 0.5f);
        c.maxPitch = j.value("maxPitch", 89.0f);
        c.minPitch = j.value("minPitch", -89.0f);
        c.maxYaw = j.value("maxYaw", 360.0f);
        c.minYaw = j.value("minYaw", .0f);
        c.jumpBufferMs = j.value("jumpBufferMs", 100.0f);
        // Older files' acceleration/deceleration are ignored: movement is
        // Doom's friction now.
        c.friction = j.value("friction", 3.445f);
        c.airControl = j.value("airControl", .3f);
        c.useKey = static_cast<SDL_Scancode>(j.value("useKey", static_cast<int>(SDL_SCANCODE_E)));
        c.forward = static_cast<SDL_Scancode>(j.value("forwardKey", static_cast<int>(SDL_SCANCODE_W)));
        c.backwards = static_cast<SDL_Scancode>(j.value("backwardsKey", static_cast<int>(SDL_SCANCODE_S)));
        c.left = static_cast<SDL_Scancode>(j.value("leftKey", static_cast<int>(SDL_SCANCODE_A)));
        c.right = static_cast<SDL_Scancode>(j.value("rightKey", static_cast<int>(SDL_SCANCODE_D)));
        c.jump = static_cast<SDL_Scancode>(j.value("jumpKey", static_cast<int>(SDL_SCANCODE_SPACE)));
        c.run = static_cast<SDL_Scancode>(j.value("runKey", static_cast<int>(SDL_SCANCODE_LSHIFT)));
        c.useReach = j.value("useReach", 16.0f);
        c.useRayType = static_cast<RayType>(std::clamp(j.value("useRayType", static_cast<int>(RayType::INTERACT)),
                                                       0, static_cast<int>(RayType::COUNT) - 1));
        if (j.contains("velocity")) c.velocity = Vec3FromJson(j["velocity"]);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentCamera& c) {
        return {
            {"isActive", c.isActive},
            {"yaw", c.yaw},
            {"pitch", c.pitch},
            {"forward", Vec3Json(c.forward)},
            {"target", Vec3Json(c.target)},
            {"fov", c.fov},
            {"aspectRatio", c.aspectRatio},
            {"nearPlane", c.nearPlane},
            {"farPlane", c.farPlane},
            {"smoothStep", c.smoothStep},
            {"smoothingSpeed", c.smoothingSpeed}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentCamera& c) {
        c.isActive = j.value("isActive", true);
        c.yaw = j.value("yaw", 0.0f);
        c.pitch = j.value("pitch", 0.0f);
        if (j.contains("forward")) c.forward = Vec3FromJson(j["forward"]);
        if (j.contains("target")) c.target = Vec3FromJson(j["target"]);
        c.fov = j.value("fov", 90.0f);
        c.aspectRatio = j.value("aspectRatio", 1680.0f / 960.0f);
        c.nearPlane = j.value("nearPlane", 0.1f);
        c.farPlane = j.value("farPlane", 10000.0f);
        c.smoothStep = j.value("smoothStep", false);
        // Replaces "smoothingStrength" (an exponential rate, default 4.8),
        // which has no Doom equivalent: old levels get Doom's speed.
        c.smoothingSpeed = j.value("smoothingSpeed", 1.0f);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentCollider& c) {
        return {
            {"offset", Vec3Json(c.offset)},
            {"isActive", c.isActive},
            {"isTrigger", c.isTrigger},
            {"type", c.type},
            {"scale", Vec3Json(c.scale)},
            {"stepSize", c.stepSize},
            {"maxSlope", c.maxSlope}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentCollider& c) {
        c.isActive = j.value("isActive", true);
        c.isTrigger = j.value("isTrigger", false);
        c.type = j.value("type", COLLIDERTYPE_SPHERE);
        c.stepSize = j.value("stepSize", c.stepSize);
        c.maxSlope = j.value("maxSlope", c.maxSlope);
        if (j.contains("scale")) c.scale = Vec3FromJson(j["scale"]);
        if (j.contains("offset")) c.offset = Vec3FromJson(j["offset"]);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentRigidbody& c) {
        return {
            {"isStatic", c.isStatic},
            {"mass", c.mass},
            {"gravityScale", c.gravityScale},
            {"friction", c.friction}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentRigidbody& c) {
        c.isStatic = j.value("isStatic", true);
        c.mass = j.value("mass", 1.0f);
        c.gravityScale = j.value("gravityScale", 1.0f);
        c.friction = j.value("friction", 1.0f);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentModel& c) {
        return {
            {"offset", Vec3Json(c.offset)},
            {"fileName", c.fileName}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentModel& c) {
        c.fileName = j.value("fileName", std::string{});
        if (j.contains("offset")) c.offset = Vec3FromJson(j["offset"]);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentFlipbook& c) {
        return {
            {"flipbookFileName", c.flipbookFileName},
            {"spriteInstanceID", c.spriteInstanceID},
            {"speed", c.speed}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentFlipbook& c) {
        c.flipbookFileName = j.value("flipbookFileName", std::string{});
        c.spriteInstanceID = j.value("spriteInstanceID", INVALID_COMPONENT_INSTANCE_ID);
        c.speed = j.value("speed", 1.0f);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentParticleEmitter& c) {
        const auto color = [](const Vector4& v) { return json::array({v.x, v.y, v.z, v.w}); };
        return {
            {"isActive", c.isActive}, {"playOnStart", c.playOnStart}, {"loop", c.loop}, {"duration", c.duration}, {"rate", c.rate},
            {"burstMin", c.burstMin}, {"burstMax", c.burstMax},
            {"textures", c.textures}, {"animate", c.animate},
            {"offset", Vec3Json(c.offset)}, {"direction", Vec3Json(c.direction)}, {"spread", c.spread},
            {"speedMin", c.speedMin}, {"speedMax", c.speedMax}, {"gravity", c.gravity}, {"drag", c.drag},
            {"lifetimeMin", c.lifetimeMin}, {"lifetimeMax", c.lifetimeMax},
            {"sizeMin", c.sizeMin}, {"sizeMax", c.sizeMax}, {"sizeEnd", c.sizeEnd},
            {"colorStart", color(c.colorStart)}, {"colorEnd", color(c.colorEnd)},
            {"collision", static_cast<int>(c.collision)}, {"bounciness", c.bounciness},
            {"stainTextures", c.stainTextures}, {"stainChance", c.stainChance},
            {"stainSizeMin", c.stainSizeMin}, {"stainSizeMax", c.stainSizeMax}, {"stainLifetime", c.stainLifetime},
            {"stainColor", color(c.stainColor)}, {"noStainTag", c.noStainTag}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentParticleEmitter& c) {
        const ComponentParticleEmitter d{};
        const auto color = [&j](const char* key, const Vector4& fallback) {
            if (!j.contains(key)) return fallback;
            const json& v = j[key];
            return Vector4{v[0].get<float>(), v[1].get<float>(), v[2].get<float>(), v[3].get<float>()};
        };
        c.isActive = j.value("isActive", d.isActive);
        c.playOnStart = j.value("playOnStart", d.playOnStart);
        c.loop = j.value("loop", d.loop);
        c.duration = j.value("duration", d.duration);
        c.rate = j.value("rate", d.rate);
        c.burstMin = j.value("burstMin", d.burstMin);
        c.burstMax = j.value("burstMax", d.burstMax);
        c.textures = j.value("textures", d.textures);
        c.animate = j.value("animate", d.animate);
        if (j.contains("offset")) c.offset = Vec3FromJson(j["offset"]);
        if (j.contains("direction")) c.direction = Vec3FromJson(j["direction"]);
        c.spread = j.value("spread", d.spread);
        c.speedMin = j.value("speedMin", d.speedMin);
        c.speedMax = j.value("speedMax", d.speedMax);
        c.gravity = j.value("gravity", d.gravity);
        c.drag = j.value("drag", d.drag);
        c.lifetimeMin = j.value("lifetimeMin", d.lifetimeMin);
        c.lifetimeMax = j.value("lifetimeMax", d.lifetimeMax);
        c.sizeMin = j.value("sizeMin", d.sizeMin);
        c.sizeMax = j.value("sizeMax", d.sizeMax);
        c.sizeEnd = j.value("sizeEnd", d.sizeEnd);
        c.colorStart = color("colorStart", d.colorStart);
        c.colorEnd = color("colorEnd", d.colorEnd);
        c.collision = static_cast<ParticleCollision>(std::clamp(j.value("collision", 0), 0, 2));
        c.bounciness = j.value("bounciness", d.bounciness);
        c.stainTextures = j.value("stainTextures", d.stainTextures);
        c.stainChance = j.value("stainChance", d.stainChance);
        c.stainSizeMin = j.value("stainSizeMin", d.stainSizeMin);
        c.stainSizeMax = j.value("stainSizeMax", d.stainSizeMax);
        c.stainLifetime = j.value("stainLifetime", d.stainLifetime);
        c.stainColor = color("stainColor", d.stainColor);
        c.noStainTag = j.value("noStainTag", d.noStainTag);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentPathfinder& c) {
        return {
            {"input", static_cast<int>(c.input)},
            {"destination", Vec3Json(c.destination)},
            {"targetEntityID", c.targetEntityID},
            {"offset", Vec3Json(c.offset)},
            {"speed", c.speed},
            {"range", c.range},
            {"metadata", c.metadata},
            {"isActive", c.isActive},
            {"facing", static_cast<int>(c.facing)},
            {"turning", static_cast<int>(c.turning)},
            {"chaseStep", c.chaseStep},
            {"holdMinSteps", c.holdMinSteps},
            {"holdMaxSteps", c.holdMaxSteps},
            {"deadzone", c.deadzone},
            {"swapChance", c.swapChance},
            {"floatSpeed", c.floatSpeed},
            {"floatRatio", c.floatRatio},
            {"pushFriction", c.pushFriction},
            {"stuckTime", c.stuckTime}
        };
    }

    json ComponentOwnFieldsToJson(const ComponentMonsterAI& c) {
        return {
            {"isActive", c.isActive},
            {"targetTags", c.targetTags},
            {"health", c.health},
            {"walkFlipbook", c.walkFlipbook},
            {"attackFlipbook", c.attackFlipbook},
            {"dieFlipbook", c.dieFlipbook},
            {"sightFov", c.sightFov},
            {"sightRange", c.sightRange},
            {"nearRange", c.nearRange},
            {"lookInterval", c.lookInterval},
            {"chaseStep", c.chaseStep},
            {"reactionTime", c.reactionTime},
            {"meleeRange", c.meleeRange},
            {"missileMinRange", c.missileMinRange},
            {"missileMaxRange", c.missileMaxRange},
            {"missileDistanceOffset", c.missileDistanceOffset},
            {"missileDistanceScale", c.missileDistanceScale},
            {"missileDistanceCap", c.missileDistanceCap},
            {"attackPause", c.attackPause},
            {"painChance", c.painChance},
            {"painPause", c.painPause},
            {"targetLockTime", c.targetLockTime},
            {"activeChance", c.activeChance},
            {"hasMelee", c.hasMelee},
            {"hasMissile", c.hasMissile},
            {"hearing", c.hearing},
            {"ambush", c.ambush},
            {"startAwake", c.startAwake},
            {"aggressive", c.aggressive},
            {"infights", c.infights},
            {"drivePathfinder", c.drivePathfinder},
            {"faceTargetOnAttack", c.faceTargetOnAttack}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentMonsterAI& c) {
        const ComponentMonsterAI d{};
        c.isActive = j.value("isActive", d.isActive);
        c.targetTags = j.value("targetTags", std::vector<TagId>{});
        c.health = j.value("health", d.health);
        c.walkFlipbook = j.value("walkFlipbook", d.walkFlipbook);
        c.attackFlipbook = j.value("attackFlipbook", d.attackFlipbook);
        c.dieFlipbook = j.value("dieFlipbook", d.dieFlipbook);
        c.sightFov = j.value("sightFov", d.sightFov);
        c.sightRange = j.value("sightRange", d.sightRange);
        c.nearRange = j.value("nearRange", d.nearRange);
        c.lookInterval = j.value("lookInterval", d.lookInterval);
        c.chaseStep = j.value("chaseStep", d.chaseStep);
        c.reactionTime = j.value("reactionTime", d.reactionTime);
        c.meleeRange = j.value("meleeRange", d.meleeRange);
        c.missileMinRange = j.value("missileMinRange", d.missileMinRange);
        c.missileMaxRange = j.value("missileMaxRange", d.missileMaxRange);
        c.missileDistanceOffset = j.value("missileDistanceOffset", d.missileDistanceOffset);
        c.missileDistanceScale = j.value("missileDistanceScale", d.missileDistanceScale);
        c.missileDistanceCap = j.value("missileDistanceCap", d.missileDistanceCap);
        c.attackPause = j.value("attackPause", d.attackPause);
        c.painChance = j.value("painChance", d.painChance);
        c.painPause = j.value("painPause", d.painPause);
        c.targetLockTime = j.value("targetLockTime", d.targetLockTime);
        c.activeChance = j.value("activeChance", d.activeChance);
        c.hasMelee = j.value("hasMelee", d.hasMelee);
        c.hasMissile = j.value("hasMissile", d.hasMissile);
        c.hearing = j.value("hearing", d.hearing);
        c.ambush = j.value("ambush", d.ambush);
        c.startAwake = j.value("startAwake", d.startAwake);
        c.aggressive = j.value("aggressive", d.aggressive);
        c.infights = j.value("infights", d.infights);
        c.drivePathfinder = j.value("drivePathfinder", d.drivePathfinder);
        c.faceTargetOnAttack = j.value("faceTargetOnAttack", d.faceTargetOnAttack);
        return true;
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentPathfinder& c) {
        const ComponentPathfinder defaults{};
        c.input = j.value("input", 0) == static_cast<int>(PathfinderInput::ENTITY) ? PathfinderInput::ENTITY : PathfinderInput::POSITION;
        if (j.contains("destination")) c.destination = Vec3FromJson(j["destination"]);
        c.targetEntityID = j.value("targetEntityID", INVALID_ID);
        if (j.contains("offset")) c.offset = Vec3FromJson(j["offset"]);
        c.speed = j.value("speed", defaults.speed);
        c.range = j.value("range", defaults.range);
        // Saved before these existed: Keep Moving In Range and Opens Doors off,
        // since metadata has no bit for them, and turning at once.
        c.metadata = j.value("metadata", std::uint8_t{0});
        c.isActive = j.value("isActive", true);
        c.facing = static_cast<PathfinderFacing>(std::clamp(j.value("facing", 0), 0, 2));
        c.turning = static_cast<PathfinderTurning>(std::clamp(j.value("turning", static_cast<int>(PathfinderTurning::SNAP)), 0, 1));
        c.chaseStep = j.value("chaseStep", defaults.chaseStep);
        c.holdMinSteps = j.value("holdMinSteps", defaults.holdMinSteps);
        c.holdMaxSteps = j.value("holdMaxSteps", defaults.holdMaxSteps);
        c.deadzone = j.value("deadzone", defaults.deadzone);
        c.swapChance = j.value("swapChance", defaults.swapChance);
        c.floatSpeed = j.value("floatSpeed", defaults.floatSpeed);
        c.floatRatio = j.value("floatRatio", defaults.floatRatio);
        c.pushFriction = j.value("pushFriction", defaults.pushFriction);
        c.stuckTime = j.value("stuckTime", defaults.stuckTime);
        return true;
    }

    // What every component has besides its own fields: Persist Between
    // Levels' takeFromLevelCopy (each type has its own default).
#define TILKY_DEFINE_COMPONENT_JSON(Type, Bit, Storage, LabelKey) \
    json ComponentFieldsToJson(const Type& c) { \
        json j = ComponentOwnFieldsToJson(c); \
        j["takeFromLevelCopy"] = c.takeFromLevelCopy; \
        return j; \
    } \
    bool ComponentFieldsFromJson(const json& j, Type& c) { \
        if (!ComponentOwnFieldsFromJson(j, c)) return false; \
        c.takeFromLevelCopy = j.value("takeFromLevelCopy", Type{}.takeFromLevelCopy); \
        return true; \
    }
    TILKY_COMPONENTS(TILKY_DEFINE_COMPONENT_JSON)
#undef TILKY_DEFINE_COMPONENT_JSON
}

namespace {
    using LevelSerialization::ComponentFieldsFromJson;
    using LevelSerialization::ComponentFieldsToJson;

    // Loads one storage's array. Components whose owner isn't in the level
    // (or whose data is invalid) are skipped; Transform/UITransform keep
    // only the first per entity.
    template<typename T, typename Storage>
    void LoadComponentArray(const json& componentsJson, const char* key, Level& level, Storage& storage, const int bit) {
        if (!componentsJson.contains(key)) return;

        for (const json& componentJson : componentsJson[key]) {
            const ID ownerID = componentJson.value("ownerID", INVALID_ENTITY_ID);
            if (ownerID == INVALID_ENTITY_ID) continue;

            Entity* entity = level.GetEntity(ownerID);
            if (entity == nullptr) continue;

            if constexpr (IsSingleComponent<T>) if (storage.Has(ownerID)) continue;

            // Built whole and handed to InsertLoaded, which (for colliders)
            // files it under the right part of the storage for its type and
            // active state.
            T c{};
            if (!ComponentFieldsFromJson(componentJson, c)) continue;
            c.ownerID = ownerID;
            c.instanceID = componentJson.value("instanceID", INVALID_COMPONENT_INSTANCE_ID);
            storage.InsertLoaded(c);

            entity->componentsMask.set(bit);
        }
    }

    // Systems never check whether a world entity has a Transform, so one
    // missing from the file (an old or hand-edited level) is given a default.
    void EnsureWorldTransforms(Level& level) {
        for (Entity& entity : level.entities) {
            if (level.transforms.Has(entity.id) || level.ui_transforms.Has(entity.id)) continue;

            spdlog::warn("Entity {} ('{}') had no Transform in the level file - gave it a default one", entity.id, entity.name);
            level.transforms.Add(entity.id);
            entity.componentsMask.set(CMP_TRANSFORM);
        }
    }

    void LoadComponentsFromJson(const json &levelData, Level &level);

    void LoadComponents(const json &levelData, Level &level) {
        LoadComponentsFromJson(levelData, level);
        EnsureWorldTransforms(level);
    }

    void LoadComponentsFromJson(const json &levelData, Level &level) {
#define CLEAR_STORAGE(Type, Bit, Storage, LabelKey) level.Storage.Clear();
        TILKY_COMPONENTS(CLEAR_STORAGE)
#undef CLEAR_STORAGE

        if (!levelData.contains("components")) return;

        const json &componentsJson = levelData["components"];

        LoadComponentArray<ComponentTransform>(componentsJson, "transforms", level, level.transforms, CMP_TRANSFORM);
        LoadComponentArray<ComponentSprite>(componentsJson, "sprites", level, level.sprites, CMP_SPRITE);
        LoadComponentArray<ComponentAudioSource>(componentsJson, "audioSources", level, level.audioSources, CMP_AUDIO_SOURCE);

        if (componentsJson.contains("scripts")) {
            for (const json& scriptJson : componentsJson["scripts"]) {
                const ID ownerID = scriptJson.value("ownerID", INVALID_ENTITY_ID);
                if (ownerID == INVALID_ENTITY_ID) continue;

                Entity* entity = level.GetEntity(ownerID);
                if (entity == nullptr) continue;

                ComponentScript& c = level.scripts.Add(ownerID, scriptJson.value("instanceID", INVALID_SCRIPT_INSTANCE_ID));
                ComponentFieldsFromJson(scriptJson, c);

                entity->componentsMask.set(CMP_SCRIPT);
            }
        }

        LoadComponentArray<ComponentUITransform>(componentsJson, "uiTransforms", level, level.ui_transforms, CMP_UI_TRANSFORM);
        LoadComponentArray<ComponentUISprite>(componentsJson, "uiSprites", level, level.ui_sprites, CMP_UI_SPRITE);
        LoadComponentArray<ComponentUIText>(componentsJson, "uiTexts", level, level.ui_texts, CMP_UI_TEXT);
        LoadComponentArray<ComponentUIButton>(componentsJson, "uiButtons", level, level.ui_buttons, CMP_UI_BUTTON);
        LoadComponentArray<ComponentPlayerController>(componentsJson, "playerControllers", level, level.playerControllers, CMP_PLAYER_CONTROLLER);
        LoadComponentArray<ComponentCamera>(componentsJson, "cameras", level, level.cameras, CMP_CAMERA);
        LoadComponentArray<ComponentCollider>(componentsJson, "colliders", level, level.colliders, CMP_COLLIDER);
        LoadComponentArray<ComponentRigidbody>(componentsJson, "rigidbodies", level, level.rigidbodies, CMP_RIGIDBODY);
        LoadComponentArray<ComponentModel>(componentsJson, "models", level, level.models, CMP_MODEL);
        LoadComponentArray<ComponentFlipbook>(componentsJson, "flipbooks", level, level.flipbooks, CMP_FLIPBOOK);
        LoadComponentArray<ComponentPathfinder>(componentsJson, "pathfinders", level, level.pathfinders, CMP_PATHFINDER);
        LoadComponentArray<ComponentMonsterAI>(componentsJson, "monsterAIs", level, level.monsterAIs, CMP_MONSTER_AI);
        LoadComponentArray<ComponentParticleEmitter>(componentsJson, "particleEmitters", level, level.particleEmitters, CMP_PARTICLE_EMITTER);
    }

    // A storage's components grouped by entity, each entity's in their own
    // order, so the order (which one is "first") survives a save and load.
    // Only the given entities' components are included.
    template<typename Storage>
    auto InOwnerOrder(const std::vector<const Entity*>& entities, const Storage& storage) {
        using T = std::remove_cvref_t<decltype(storage.components.front())>;
        std::vector<std::reference_wrapper<const T>> result;
        result.reserve(storage.components.size());
        for (const Entity* entity : entities)
            for (const T* component : storage.GetAll(entity->id)) result.emplace_back(*component);
        return result;
    }

    template<typename Storage>
    void SaveComponentArray(json& componentsJson, const char* key, const std::vector<const Entity*>& entities, const Storage& storage) {
        json& array = componentsJson[key] = json::array();

        for (const auto& component : InOwnerOrder(entities, storage)) {
            json componentJson = ComponentFieldsToJson(component.get());
            componentJson["ownerID"] = component.get().ownerID;
            componentJson["instanceID"] = component.get().instanceID;
            array.push_back(std::move(componentJson));
        }
    }

    void SaveComponents(json &levelData, const Level &level, const std::vector<const Entity*>& entities) {
        json componentsJson;

        SaveComponentArray(componentsJson, "transforms", entities, level.transforms);
        SaveComponentArray(componentsJson, "sprites", entities, level.sprites);
        SaveComponentArray(componentsJson, "audioSources", entities, level.audioSources);

        std::unordered_set<ID> owners;
        for (const Entity* entity : entities) owners.insert(entity->id);

        componentsJson["scripts"] = json::array();
        for (const ComponentScript& c : level.scripts.components) {
            if (!owners.contains(c.ownerID)) continue;

            json scriptJson = ScriptAttachmentToJson(c);
            scriptJson["ownerID"] = c.ownerID;
            scriptJson["takeFromLevelCopy"] = c.takeFromLevelCopy;

            componentsJson["scripts"].push_back(std::move(scriptJson));
        }

        SaveComponentArray(componentsJson, "uiTransforms", entities, level.ui_transforms);
        SaveComponentArray(componentsJson, "uiSprites", entities, level.ui_sprites);
        SaveComponentArray(componentsJson, "uiTexts", entities, level.ui_texts);
        SaveComponentArray(componentsJson, "uiButtons", entities, level.ui_buttons);
        SaveComponentArray(componentsJson, "playerControllers", entities, level.playerControllers);
        SaveComponentArray(componentsJson, "cameras", entities, level.cameras);
        SaveComponentArray(componentsJson, "colliders", entities, level.colliders);
        SaveComponentArray(componentsJson, "rigidbodies", entities, level.rigidbodies);
        SaveComponentArray(componentsJson, "models", entities, level.models);
        SaveComponentArray(componentsJson, "flipbooks", entities, level.flipbooks);
        SaveComponentArray(componentsJson, "pathfinders", entities, level.pathfinders);
        SaveComponentArray(componentsJson, "monsterAIs", entities, level.monsterAIs);
        SaveComponentArray(componentsJson, "particleEmitters", entities, level.particleEmitters);

        levelData["components"] = componentsJson;
    }

    // `what` names the kind of file in error messages ("level", "prefab").
    bool ReadBsonFile(const fs::path& path, const std::string& what, json& outData, std::string* errorMessage) {
        if (!AssetFS::Exists(path)) {
            SetError(errorMessage, what + " file does not exist: " + path.string());
            return false;
        }

        std::vector<std::uint8_t> bsonData;
        if (!AssetFS::ReadFile(path, bsonData)) {
            SetError(errorMessage, "Could not open BSON " + what + " file: " + path.string());
            return false;
        }

        try {
            outData = json::from_bson(bsonData);
        }
        catch (const std::exception& e) {
            SetError(errorMessage, "Failed to parse BSON " + what + " file " + path.string() + ": " + e.what());
            return false;
        }

        return true;
    }

    bool WriteBsonFile(const fs::path& path, const std::string& what, const json& data, std::string* errorMessage) {
        std::error_code ec;
        if (!path.parent_path().empty()) fs::create_directories(path.parent_path(), ec);
        if (ec) {
            SetError(errorMessage, "Failed to create " + what + " folder " + path.parent_path().string() + ": " + ec.message());
            return false;
        }

        const std::vector<std::uint8_t> bsonData = json::to_bson(data);

        std::ofstream file(path, std::ios::binary);

        if (!file.is_open()) {
            SetError(errorMessage, "Failed to open BSON " + what + " for saving: " + path.string());
            return false;
        }

        file.write(reinterpret_cast<const char*>(bsonData.data()), static_cast<std::streamsize>(bsonData.size()));
        return true;
    }

    std::vector<const Entity*> AllEntities(const Level& level) {
        std::vector<const Entity*> result;
        result.reserve(level.entities.size());
        for (const Entity& entity : level.entities) result.push_back(&entity);
        return result;
    }

    // The editor's metadata (camera, wall snaps, comments...). The game
    // neither loads nor saves it.
    void LoadMetadata(const json& levelData, Level& level) {
        if (levelData.contains("metadata")) {
            const json& metadatajson = levelData["metadata"];

            if (metadatajson.contains("editorCamPos") && metadatajson["editorCamPos"].is_array()) {
                level.editorCamPos.x = metadatajson["editorCamPos"][0];
                level.editorCamPos.y = metadatajson["editorCamPos"][1];
            }

            if (metadatajson.contains("runtimeCamPos") && metadatajson["runtimeCamPos"].is_array()) {
                level.runtimeCamPos.x = metadatajson["runtimeCamPos"][0];
                level.runtimeCamPos.y = metadatajson["runtimeCamPos"][1];
                level.runtimeCamPos.z = metadatajson["runtimeCamPos"][2];
            }

            if (metadatajson.contains("runtimeCamRot") && metadatajson["runtimeCamRot"].is_array()) {
                level.runtimeCamRot.x = metadatajson["runtimeCamRot"][0];
                level.runtimeCamRot.y = metadatajson["runtimeCamRot"][1];
            }

            // BSON has no unsigned ints, so IDs come back signed.
            if (metadatajson.contains("wallSnaps") && metadatajson["wallSnaps"].is_array()) {
                for (const json& snapJson : metadatajson["wallSnaps"]) {
                    if (!snapJson.is_object() ||
                        !snapJson.contains("entity") || !snapJson["entity"].is_number_integer() ||
                        !snapJson.contains("wall") || !snapJson["wall"].is_number_integer())
                        continue;

                    WallSnapData snap;
                    snap.wallID = snapJson["wall"].get<ID>();
                    snap.side = snapJson.value("flipped", false) ? -1.0f : 1.0f;
                    snap.gap = std::max(0.0f, snapJson.value("gap", WallSnapData::DEFAULT_GAP));

                    level.wallSnaps[snapJson["entity"].get<ID>()] = snap;
                }
            }

            const auto loadIDs = [](const json& groupJson, const char* key, std::vector<ID>& out) {
                if (!groupJson.contains(key) || !groupJson[key].is_array()) return;

                for (const json& id : groupJson[key])
                    if (id.is_number_integer()) out.push_back(id.get<ID>());
            };

            if (metadatajson.contains("selectionGroups") && metadatajson["selectionGroups"].is_array()) {
                const json& groupsJson = metadatajson["selectionGroups"];

                for (std::size_t i = 0; i < groupsJson.size() && i < level.selectionGroups.size(); ++i) {
                    if (!groupsJson[i].is_object()) continue;

                    EditorSelectionGroup& group = level.selectionGroups[i];
                    loadIDs(groupsJson[i], "walls", group.walls);
                    loadIDs(groupsJson[i], "sectors", group.sectors);
                    loadIDs(groupsJson[i], "linedefs", group.linedefs);
                    loadIDs(groupsJson[i], "entities", group.entities);
                }
            }

            if (metadatajson.contains("comments") && metadatajson["comments"].is_array()) {
                for (const json& commentJson : metadatajson["comments"]) {
                    if (!commentJson.is_object() || !commentJson.contains("id") || !commentJson["id"].is_number_integer()) continue;

                    EditorComment comment;
                    comment.id = commentJson["id"].get<ID>();
                    comment.target = static_cast<EditorCommentTarget>(std::clamp(commentJson.value("target", 0), 0, static_cast<int>(EditorCommentTarget::ENTITY)));
                    comment.targetID = commentJson.value("targetID", static_cast<int64_t>(INVALID_ID));
                    comment.text = commentJson.value("text", std::string());

                    if (commentJson.contains("position") && commentJson["position"].is_array() && commentJson["position"].size() == 2)
                        comment.position = {commentJson["position"][0].get<float>(), commentJson["position"][1].get<float>()};

                    level.nextCommentID = std::max(level.nextCommentID, comment.id + 1);
                    level.comments.push_back(std::move(comment));
                }
            }

            if (metadatajson.contains("grid") && metadatajson["grid"].is_object()) {
                const json& gridJson = metadatajson["grid"];

                if (gridJson.contains("origin") && gridJson["origin"].is_array() && gridJson["origin"].size() == 2)
                    level.gridTransform.origin = {gridJson["origin"][0].get<float>(), gridJson["origin"][1].get<float>()};

                level.gridTransform.angle = gridJson.value("angle", 0.0f);
            }

            if (metadatajson.contains("backgroundImage") && metadatajson["backgroundImage"].is_object()) {
                const json& imageJson = metadatajson["backgroundImage"];
                EditorBackgroundImage& image = level.backgroundImage;

                image.texture = imageJson.value("texture", std::string());
                image.scale = std::max(imageJson.value("scale", 1.0f), 0.0001f);
                image.opacity = std::clamp(imageJson.value("opacity", 0.5f), 0.0f, 1.0f);
                image.visible = imageJson.value("visible", true);

            }
        }
    }

    void SaveMetadata(json &levelData, const Level &level) {
        json metadatajson;

        metadatajson["editorCamPos"] = {
            level.editorCamPos.x,
            level.editorCamPos.y,
        };

        metadatajson["runtimeCamPos"] = {
            level.runtimeCamPos.x,
            level.runtimeCamPos.y,
            level.runtimeCamPos.z,
        };

        metadatajson["runtimeCamRot"] = {
            level.runtimeCamRot.x,
            level.runtimeCamRot.y,
        };

        // Snaps of entities deleted since the editor last checked are left out.
        json wallSnapsJson = json::array();

        for (const auto& [entityID, snap] : level.wallSnaps) {
            if (level.GetEntity(entityID) == nullptr) continue;

            wallSnapsJson.push_back({
                {"entity", entityID},
                {"wall", snap.wallID},
                {"flipped", snap.side < 0.0f}, // on the other side of the wall's normal
                {"gap", snap.gap}
            });
        }

        metadatajson["wallSnaps"] = std::move(wallSnapsJson);

        json groupsJson = json::array();

        for (const EditorSelectionGroup& group : level.selectionGroups) {
            groupsJson.push_back({
                {"walls", group.walls},
                {"sectors", group.sectors},
                {"linedefs", group.linedefs},
                {"entities", group.entities}
            });
        }

        metadatajson["selectionGroups"] = std::move(groupsJson);

        // Comments on objects deleted since are left out.
        json commentsJson = json::array();

        for (const EditorComment& comment : level.comments) {
            const bool targetExists =
                comment.target == EditorCommentTarget::PIN ||
                (comment.target == EditorCommentTarget::WALL && level.wallIDToIndex.contains(comment.targetID)) ||
                (comment.target == EditorCommentTarget::SECTOR && level.GetSector(comment.targetID) != nullptr) ||
                (comment.target == EditorCommentTarget::LINEDEF && level.GetLinedef(comment.targetID) != nullptr) ||
                (comment.target == EditorCommentTarget::ENTITY && level.GetEntity(comment.targetID) != nullptr);

            if (!targetExists) continue;

            commentsJson.push_back({
                {"id", comment.id},
                {"target", static_cast<int>(comment.target)},
                {"targetID", comment.targetID},
                {"position", {comment.position.x, comment.position.y}},
                {"text", comment.text}
            });
        }

        metadatajson["comments"] = std::move(commentsJson);

        metadatajson["grid"] = {
            {"origin", {level.gridTransform.origin.x, level.gridTransform.origin.y}},
            {"angle", level.gridTransform.angle}
        };

        const EditorBackgroundImage& image = level.backgroundImage;

        metadatajson["backgroundImage"] = {
            {"texture", image.texture},
            {"scale", image.scale},
            {"opacity", image.opacity},
            {"visible", image.visible}
        };

        levelData["metadata"] = metadatajson;
    }

    void SaveProjectWideInformation() {

    }

    void LoadProjectWideInformation() {
    }
}

namespace LevelSerialization {
    std::string CleanLevelName(const std::string& levelName) {
        if (levelName.ends_with(".json")) {
            return levelName.substr(0, levelName.size() - 5);
        }

        if (levelName.ends_with(".bson")) {
            return levelName.substr(0, levelName.size() - 5);
        }

        return levelName;
    }

    std::vector<fs::path> ListLevelFiles() {
        std::vector<fs::path> levelFiles;
        const fs::path assetsPath = ProjectManager::GetAssetsPath();

        if (AssetFS::IsPacked()) {
            for (fs::path& file : AssetFS::ListPackedFiles(assetsPath, true))
                if (file.extension() == ".bson") levelFiles.push_back(std::move(file));
        }
        else {
            for (const fs::path& file : *AssetFileIndex::Files(assetsPath))
                if (file.extension() == ".bson") levelFiles.push_back(file);
        }

        std::ranges::sort(levelFiles);
        return levelFiles;
    }

    std::vector<fs::path> FindLevelFiles(const std::string& levelName) {
        const std::string cleanName = CleanLevelName(levelName);

        std::vector<fs::path> matches;
        for (fs::path& levelFile : ListLevelFiles())
            if (levelFile.stem().string() == cleanName) matches.push_back(std::move(levelFile));

        return matches;
    }

    fs::path FindLevelPath(const std::string& levelName, std::string* errorMessage) {
        const std::string cleanName = CleanLevelName(levelName);
        const std::vector<fs::path> matches = FindLevelFiles(cleanName);

        if (matches.empty()) {
            SetError(errorMessage, "There is no level called \"" + cleanName + "\" in the Assets folder");
            return {};
        }

        if (matches.size() > 1) {
            std::string message = "More than one level is called \"" + cleanName + "\"; rename all but one:";
            for (const fs::path& match : matches) message += "\n  " + match.string();

            SetError(errorMessage, message);
            return {};
        }

        return matches.front();
    }

    fs::path ResolveLevelSavePath(const std::string& levelName, std::string* errorMessage) {
        const std::string cleanName = CleanLevelName(levelName);
        const std::vector<fs::path> matches = FindLevelFiles(cleanName);

        if (matches.empty()) return ProjectManager::GetAssetsPath() / (cleanName + ".bson");
        if (matches.size() == 1) return matches.front();

        return FindLevelPath(cleanName, errorMessage); // reports the duplicates
    }

    bool LoadLevelFromFile(const fs::path& levelFile, Level& outLevel, LevelExtraData* outExtraData,std::string* errorMessage) {
        json levelData;
        if (!ReadBsonFile(levelFile, "level", levelData, errorMessage)) return false;

        const std::string cleanName = CleanLevelName(levelFile.stem().string());

        Level loadedLevel;
        loadedLevel.id = levelData.value("id", 0);
        // Always the file's name: that's what identifies a level, and the saved
        // one is out of date once the file is copied or renamed.
        loadedLevel.name = cleanName;
        loadedLevel.nextEntityID = levelData.value("nextEntityID", 1);

        try {
            LoadExtraData(levelData, outExtraData);

            LoadEntities(levelData, loadedLevel);
            LoadWalls(levelData, loadedLevel);
            LoadLinedefs(levelData, loadedLevel);
            LoadSectors(levelData, loadedLevel);
            LoadComponents(levelData, loadedLevel);
            LoadTextures(levelData, loadedLevel);
            LoadSounds(levelData, loadedLevel);
            LoadLevelStats(levelData, loadedLevel);

            if (!BuildVariant::IsStandalone()) LoadMetadata(levelData, loadedLevel);
        }
        catch (const nlohmann::json::exception& e) {
            SetError(
                errorMessage,
                "Level BSON schema error while loading " +
                levelFile.string() + ": " + e.what()
            );
            return false;
        }
        catch (const std::exception& e) {
            SetError(
                errorMessage,
                "Unexpected error while loading level " +
                levelFile.string() + ": " + e.what()
            );
            return false;
        }

        RebuildNextEntityID(loadedLevel);
        MapQueries::RebuildSectorRuntimeLinks(loadedLevel);

        // Prefab instances take whatever changed in their .prefab since the
        // level was saved, and preset sectors whatever changed in their
        // .sectorpreset.
        Prefab::SyncAllInstances(loadedLevel);
        SectorPreset::SyncAll(loadedLevel);

        outLevel = std::move(loadedLevel);

        return true;
    }

    bool StripEditorData(const fs::path& levelFile, bool* removed, std::string* errorMessage) {
        if (removed != nullptr) *removed = false;

        json levelData;
        if (!ReadBsonFile(levelFile, "level", levelData, errorMessage)) return false;

        // Everything SaveMetadata writes lives under this one key.
        if (!levelData.is_object() || !levelData.contains("metadata")) return true;

        levelData.erase("metadata");
        if (!WriteBsonFile(levelFile, "level", levelData, errorMessage)) return false;

        if (removed != nullptr) *removed = true;
        return true;
    }

    bool SaveLevelToFile(const fs::path& levelFile, const Level& level, const LevelExtraData* extraData, std::string* errorMessage) {
        json levelData;

        levelData["id"] = level.id;
        levelData["name"] = level.name;
        levelData["nextEntityID"] = level.nextEntityID;

        SaveExtraData(levelData, extraData);
        SaveLevelStats(levelData, level);
        const std::vector<const Entity*> entities = AllEntities(level);
        SaveEntities(levelData, entities);
        SaveComponents(levelData, level, entities);
        SaveWalls(levelData, level);
        SaveLinedefs(levelData, level);
        SaveSectors(levelData, level);
        SaveTextures(levelData, level);
        SaveSounds(levelData, level);

        if (!BuildVariant::IsStandalone()) SaveMetadata(levelData, level);
        return WriteBsonFile(levelFile, "level", levelData, errorMessage);
    }

    json EntitiesToJson(const Level& level, const std::vector<ID>& entityIDs) {
        std::vector<const Entity*> entities;
        for (const ID entityID : entityIDs)
            if (const Entity* entity = level.GetEntity(entityID)) entities.push_back(entity);

        json data;
        SaveEntities(data, entities);
        SaveComponents(data, level, entities);
        return data;
    }

    bool EntitiesFromJson(const json& data, Level& outLevel, std::string* errorMessage) {
        try {
            LoadEntities(data, outLevel);
            LoadComponents(data, outLevel);
        }
        catch (const std::exception& e) {
            SetError(errorMessage, std::string("Entity data schema error: ") + e.what());
            return false;
        }

        RebuildNextEntityID(outLevel);
        return true;
    }

    bool LoadPrefabFromFile(const fs::path& prefabFile, Level& outPrefab, std::string* errorMessage) {
        json data;
        if (!ReadBsonFile(prefabFile, "prefab", data, errorMessage)) return false;

        Level loaded;
        loaded.name = prefabFile.stem().string();

        std::string error;
        if (!EntitiesFromJson(data, loaded, &error)) {
            SetError(errorMessage, error + " (" + prefabFile.string() + ")");
            return false;
        }

        if (loaded.entities.size() != 1) {
            SetError(errorMessage, "A prefab must hold exactly one entity, found " +
                     std::to_string(loaded.entities.size()) + ": " + prefabFile.string());
            return false;
        }

        // A prefab is never itself an instance of another prefab.
        loaded.entities.front().prefabLink = {};

        outPrefab = std::move(loaded);
        return true;
    }

    bool SavePrefabToFile(const fs::path& prefabFile, const Level& prefab, std::string* errorMessage) {
        if (prefab.entities.size() != 1) {
            SetError(errorMessage, "A prefab must hold exactly one entity: " + prefabFile.string());
            return false;
        }

        return WriteBsonFile(prefabFile, "prefab", EntitiesToJson(prefab, {prefab.entities.front().id}), errorMessage);
    }

    bool ReadUILayoutID(const fs::path& layoutFile, std::uint64_t& outID, std::string* errorMessage) {
        json data;
        if (!ReadBsonFile(layoutFile, "UI layout", data, errorMessage)) return false;

        if (!data.contains("layoutId") || !data.at("layoutId").is_number_integer()) {
            SetError(errorMessage, "UI layout file has no layout ID: " + layoutFile.string());
            return false;
        }

        outID = data.at("layoutId").get<std::uint64_t>();
        return true;
    }

    bool LoadUILayoutFromFile(const fs::path& layoutFile, Level& outLayout, std::uint64_t& outID, std::string* errorMessage) {
        json data;
        if (!ReadBsonFile(layoutFile, "UI layout", data, errorMessage)) return false;

        if (!data.contains("layoutId") || !data.at("layoutId").is_number_integer()) {
            SetError(errorMessage, "UI layout file has no layout ID: " + layoutFile.string());
            return false;
        }

        Level loaded;
        loaded.name = layoutFile.stem().string();

        std::string error;
        if (!EntitiesFromJson(data, loaded, &error)) {
            SetError(errorMessage, error + " (" + layoutFile.string() + ")");
            return false;
        }

        // A layout only holds UI entities.
        std::vector<ID> worldEntities;
        for (const Entity& entity : loaded.entities)
            if (!loaded.ui_transforms.Has(entity.id)) worldEntities.push_back(entity.id);

        if (!worldEntities.empty()) {
            spdlog::warn("UI layout {} held {} entities that aren't UI entities; they were left out",
                         layoutFile.string(), worldEntities.size());
            for (const ID id : worldEntities) loaded.DestroyEntity(id);
        }

        Prefab::SyncAllInstances(loaded);

        outID = data.at("layoutId").get<std::uint64_t>();
        outLayout = std::move(loaded);
        return true;
    }

    bool SaveUILayoutToFile(const fs::path& layoutFile, const Level& layout, const std::uint64_t layoutID, std::string* errorMessage) {
        std::vector<ID> ids;
        for (const Entity& entity : layout.entities) ids.push_back(entity.id);

        json data = EntitiesToJson(layout, ids);
        data["layoutId"] = layoutID;
        return WriteBsonFile(layoutFile, "UI layout", data, errorMessage);
    }
}

namespace LevelSerialization {
    std::string ScriptPublicFieldsToJsonText(const std::vector<ScriptPublicField>& fields) {
        json fieldsJson = json::array();

        for (const ScriptPublicField& field : fields) {
            json options = json::array();
            for (const ScriptEnumOption& option : field.enumOptions)
                options.push_back(json{{"name", option.name}, {"value", option.value}});

            fieldsJson.push_back(json{
                {"name", field.name},
                {"type", ScriptValueTypeToString(field.type)},
                {"default", ScriptValueToJson(field.defaultValue)},
                {"displayName", field.displayName},
                {"enumOptions", options},
                {"componentType", field.componentType},
                {"assetKind", static_cast<int>(field.assetKind)},
                {"private", field.isPrivate},
            });
        }

        return fieldsJson.dump(1, '	');
    }

    bool ScriptPublicFieldsFromJsonText(const std::string& text, std::vector<ScriptPublicField>& outFields, std::string* errorMessage) {
        outFields.clear();

        try {
            for (const json& fieldJson : json::parse(text)) {
                ScriptPublicField field;
                field.name = fieldJson.at("name").get<std::string>();
                field.type = ScriptValueTypeFromString(fieldJson.at("type").get<std::string>());
                field.defaultValue = ScriptValueFromJson(fieldJson.at("default"));
                field.displayName = fieldJson.value("displayName", field.name);
                field.componentType = fieldJson.value("componentType", -1);
                field.assetKind = static_cast<ScriptAssetKind>(fieldJson.value("assetKind", 0));
                field.isPrivate = fieldJson.value("private", false);

                for (const json& option : fieldJson.value("enumOptions", json::array()))
                    field.enumOptions.push_back({option.at("name").get<std::string>(), option.at("value").get<int>()});

                outFields.push_back(std::move(field));
            }
        } catch (const std::exception& exception) {
            if (errorMessage != nullptr) *errorMessage = exception.what();
            outFields.clear();
            return false;
        }

        return true;
    }
}

namespace LevelSerialization {
    // One-element levels, so these stay exactly the save format's per-wall
    // and per-sector objects instead of a second copy of it.
    json WallToJson(const Wall& wall) {
        Level level;
        level.walls.push_back(wall);

        json levelData;
        SaveWalls(levelData, level);

        return levelData.at("walls").at(0);
    }

    bool WallFromJson(const json& data, Wall& outWall) {
        try {
            Level level;
            LoadWalls(json{{"walls", json::array({data})}}, level);
            if (level.walls.size() != 1) return false;

            outWall = std::move(level.walls.front());
            return true;
        } catch (const std::exception& exception) {
            spdlog::warn("WallFromJson: {}", exception.what());
            return false;
        }
    }

    json SectorToJson(const Sector& sector) {
        Level level;
        level.sectors.push_back(sector);

        json levelData;
        SaveSectors(levelData, level);

        return levelData.at("sectors").at(0);
    }

    bool SectorFromJson(const json& data, Sector& outSector) {
        try {
            Level level;
            LoadSectors(json{{"sectors", json::array({data})}}, level);
            if (level.sectors.size() != 1) return false;

            outSector = std::move(level.sectors.front());
            return true;
        } catch (const std::exception& exception) {
            spdlog::warn("SectorFromJson: {}", exception.what());
            return false;
        }
    }
}

// ── .sectorpreset files ─────────────────────────────────────────────────────
// {"version": 1, "parts": ["events", "tags", ...], "sector": <one sector in
// level.bson's form, holding the captured values>, "parameters": []}.
// "parameters" is kept empty for now: the place for values asked when a
// preset is applied. Unknown part names are ignored, so newer files still
// load what they can.
namespace LevelSerialization {
    namespace {
        constexpr std::pair<std::uint32_t, const char*> kSectorPresetPartNames[] = {
            {SECTOR_PRESET_EVENTS, "events"},
            {SECTOR_PRESET_TAGS, "tags"},
            {SECTOR_PRESET_FLOOR, "floor"},
            {SECTOR_PRESET_CEILING, "ceiling"},
            {SECTOR_PRESET_LIGHT, "light"},
            {SECTOR_PRESET_SCRIPTS, "scripts"}
        };
    }

    bool LoadSectorPresetFromFile(const fs::path& presetFile, Sector& outSector, std::uint32_t& outParts, std::string* errorMessage,
                                  bool* outFromFloor) {
        json data;
        if (!ReadBsonFile(presetFile, "sector preset", data, errorMessage)) return false;

        try {
            std::uint32_t parts = 0;
            if (data.contains("parts") && data["parts"].is_array())
                for (const json& name : data["parts"])
                    if (name.is_string())
                        for (const auto& [bit, partName] : kSectorPresetPartNames)
                            if (name.get<std::string>() == partName) parts |= bit;

            Sector sector;
            if (!data.contains("sector") || !SectorFromJson(data["sector"], sector)) {
                SetError(errorMessage, "The sector preset holds no sector: " + presetFile.string());
                return false;
            }

            sector.presetLink = {};
            outSector = std::move(sector);
            outParts = parts;
            if (outFromFloor != nullptr) *outFromFloor = data.value("from", std::string{}) == "floor";
            return true;
        } catch (const std::exception& exception) {
            SetError(errorMessage, std::string(exception.what()) + " (" + presetFile.string() + ")");
            return false;
        }
    }

    bool SaveSectorPresetToFile(const fs::path& presetFile, const Sector& sector, const std::uint32_t parts, std::string* errorMessage,
                                const bool fromFloor) {
        json partNames = json::array();
        for (const auto& [bit, name] : kSectorPresetPartNames)
            if ((parts & bit) != 0) partNames.push_back(name);

        Sector stored = sector;
        stored.presetLink = {};

        json data = {
            {"version", 1},
            {"parts", std::move(partNames)},
            {"sector", SectorToJson(stored)},
            {"parameters", json::array()}
        };
        if (fromFloor) data["from"] = "floor";

        return WriteBsonFile(presetFile, "sector preset", data, errorMessage);
    }
}
