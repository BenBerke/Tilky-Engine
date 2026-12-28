#include "Headers/Map/LevelSerialization.hpp"
#include "src/Map/LevelSerializationEvents.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Engine/BuildVariant.hpp"

#include <algorithm>
#include <cmath>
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
#include "Headers/Map/EntityScaleUpgrade.hpp"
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
    // never use it save as before. Clamped into the int32 range on load.
    // "saveState" (Save Permanently) likewise, only when ticked. Returns
    // saveState.
    bool LoadObjectState(const json& objectJson, ObjectState& state) {
        state = 0;
        const auto it = objectJson.find("state");
        if (it != objectJson.end() && it->is_number())
            state = ClampObjectState(static_cast<int64_t>(std::llround(std::clamp(it->get<double>(), -9.0e18, 9.0e18))));
        return objectJson.value("saveState", false);
    }

    void SaveObjectState(json& objectJson, const ObjectState state, const bool saveState) {
        if (state != 0) objectJson["state"] = state;
        if (saveState) objectJson["saveState"] = true;
    }

    // Shader Mask ("shaderMask", 0-255) and Draw Only To Mask ("maskOnly"):
    // only written when set, so files saved without them stay the same.
    // Returns maskOnly.
    bool LoadShaderMask(const json& objectJson, uint8_t& shaderMask) {
        shaderMask = 0;
        const auto it = objectJson.find("shaderMask");
        if (it != objectJson.end() && it->is_number())
            shaderMask = static_cast<uint8_t>(std::clamp(std::llround(std::clamp(it->get<double>(), -1.0e9, 1.0e9)), 0LL, 255LL));
        return objectJson.value("maskOnly", false);
    }

    void SaveShaderMask(json& objectJson, const uint8_t shaderMask, const bool maskOnly) {
        if (shaderMask != 0) objectJson["shaderMask"] = shaderMask;
        if (maskOnly) objectJson["maskOnly"] = true;
    }

    // Loads the "tagIds" array shared by sectors, walls and entities into
    // outTagIds (names live only in TagRegistry). A missing field produces
    // an empty vector; malformed entries (wrong JSON type) are skipped and
    // logged, keeping whatever parsed cleanly.
    // "collisionFilter": {"mode": "ignore" | "only", "tagIds": [...]}. Missing:
    // the owner's default stays.
    void LoadCollisionFilter(const json& objectJson, const char* kind, const ID objectId, CollisionFilter& filter) {
        if (!objectJson.contains("collisionFilter") || !objectJson.at("collisionFilter").is_object()) return;

        const json& filterJson = objectJson.at("collisionFilter");

        if (filterJson.contains("mode") && filterJson.at("mode").is_string()) {
            if (const std::optional<CollisionFilterMode> mode = CollisionFilterModeFromName(filterJson.at("mode").get<std::string>()))
                filter.mode = *mode;
            else spdlog::warn("{} {}: unknown collision filter mode - kept the default", kind, objectId);
        }

        filter.tags.clear();

        if (!filterJson.contains("tagIds")) return;

        if (!filterJson.at("tagIds").is_array()) {
            spdlog::warn("{} {}: malformed collision filter tags - skipped", kind, objectId);
            return;
        }

        for (const json& tagIdJson : filterJson.at("tagIds"))
            if (tagIdJson.is_number_unsigned() || tagIdJson.is_number_integer()) filter.tags.push_back(tagIdJson.get<uint16_t>());
    }

    json SaveCollisionFilter(const CollisionFilter& filter) {
        return {{"mode", CollisionFilterModeName(filter.mode)}, {"tagIds", filter.tags}};
    }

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

        sky.upFaceTurns = skyJson.value("upFaceTurns", 0) & 3;
        sky.downFaceTurns = skyJson.value("downFaceTurns", 0) & 3;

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
            {"upFaceTurns", sky.upFaceTurns},
            {"downFaceTurns", sky.downFaceTurns},
            {"rotation", sky.rotation},
            {"rotationSpeed", sky.rotationSpeed},
            {"horizonOffset", sky.horizonOffset},
            {"tint", {sky.tint.x, sky.tint.y, sky.tint.z}},
            {"fallbackColor", {sky.fallbackColor.x, sky.fallbackColor.y, sky.fallbackColor.z}}
        };
    }

    // Defined below, by LoadList.
    void LoadEventsAndDispatches(const json& objectJson, const char* ownerKind, ID ownerID,
                                 std::vector<Event>& events, std::vector<Dispatch>& dispatches);
    // Events and dispatches: LevelSerializationEvents.cpp.
    using LevelSerializationEvents::EventFromJson;
    using LevelSerializationEvents::DispatchFromJson;
    using LevelSerializationEvents::SaveEventsAndDispatches;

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

    // The project's renderer, which picks the live member of a level's
    // CustomRendererSettings::backend.
    RendererBackend ProjectRendererBackend() {
        return RendererBackendFromName(ProjectManager::GetRenderer());
    }

    // An enum saved as an int, or `fallback` when the int is not one of [first, last].
    template<typename E>
    E EnumFromJson(const json &object, const char *key, const E fallback, const int first, const int last) {
        if (!object.contains(key) || !object.at(key).is_number_integer()) return fallback;
        const int value = object.at(key).get<int>();
        return value >= first && value <= last ? static_cast<E>(value) : fallback;
    }

    bool IsGLCompareFunc(const GLenum func) { return func >= GL_NEVER && func <= GL_ALWAYS; }

    // Only the live backend member is saved, under its own key, so a level
    // opened with the other renderer gets that renderer's defaults.
    json CustomRendererSettingsToJson(const CustomRendererSettings &custom) {
        json result = {
            {"generateMipmaps", custom.generateMipmaps},
            {"magFilter", static_cast<int>(custom.magFilter)},
            {"minFilter", static_cast<int>(custom.minFilter)},
            {"mipmapMode", static_cast<int>(custom.mipmapMode)},
            {"addressU", static_cast<int>(custom.addressU)},
            {"addressV", static_cast<int>(custom.addressV)},
            {"addressW", static_cast<int>(custom.addressW)},
            {"anisotropy", custom.aniostropy},
            {"lodBias", custom.lodBias},
            {"minLod", custom.minLoad},
            {"maxLod", custom.maxLoad}
        };

        if (custom.backendType == RendererBackend::VULKAN) {
            const CustomRendererSettings::Vulkan &vk = custom.backend.vk;
            result["vulkan"] = {
                {"compareEnable", vk.compareEnable == VK_TRUE},
                {"compareOp", static_cast<int>(vk.compareOp)},
                {"borderColor", static_cast<int>(vk.borderColor)},
                {"unnormalizedCoordinates", vk.unnormalizedCoordinates == VK_TRUE}
            };
        } else {
            const CustomRendererSettings::OpenGL &gl = custom.backend.gl;
            result["opengl"] = {
                {"baseLevel", gl.baseLevel},
                {"maxLevel", gl.maxLevel},
                {"borderColor", {gl.borderColor[0], gl.borderColor[1], gl.borderColor[2], gl.borderColor[3]}},
                {"compareMode", gl.compareMode},
                {"compareFunc", gl.compareFunc}
            };
        }
        return result;
    }

    CustomRendererSettings CustomRendererSettingsFromJson(const json &object) {
        using Custom = CustomRendererSettings;
        const Custom defaults;
        Custom custom;

        custom.generateMipmaps = object.value("generateMipmaps", defaults.generateMipmaps);
        custom.magFilter = EnumFromJson(object, "magFilter", defaults.magFilter, 0, 1);
        custom.minFilter = EnumFromJson(object, "minFilter", defaults.minFilter, 0, 1);
        custom.mipmapMode = EnumFromJson(object, "mipmapMode", defaults.mipmapMode, 0, static_cast<int>(Custom::MipmapMode::LINEAR));
        constexpr int lastWrap = static_cast<int>(Custom::WrapMode::MIRROR_CLAMP_TO_EDGE);
        custom.addressU = EnumFromJson(object, "addressU", defaults.addressU, 0, lastWrap);
        custom.addressV = EnumFromJson(object, "addressV", defaults.addressV, 0, lastWrap);
        custom.addressW = EnumFromJson(object, "addressW", defaults.addressW, 0, lastWrap);
        custom.aniostropy = std::max(object.value("anisotropy", defaults.aniostropy), 1.0f);
        custom.lodBias = object.value("lodBias", defaults.lodBias);
        custom.minLoad = std::max(object.value("minLod", defaults.minLoad), 0.0f);
        custom.maxLoad = std::max(object.value("maxLod", defaults.maxLoad), custom.minLoad);

        custom.UseBackend(ProjectRendererBackend());
        if (custom.backendType == RendererBackend::VULKAN) {
            if (object.contains("vulkan") && object.at("vulkan").is_object()) {
                const json &vkJson = object.at("vulkan");
                const Custom::Vulkan vkDefaults;
                Custom::Vulkan &vk = custom.backend.vk;
                vk.compareEnable = vkJson.value("compareEnable", vkDefaults.compareEnable == VK_TRUE) ? VK_TRUE : VK_FALSE;
                vk.compareOp = EnumFromJson(vkJson, "compareOp", vkDefaults.compareOp, VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS);
                vk.borderColor = EnumFromJson(vkJson, "borderColor", vkDefaults.borderColor,
                                              VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, VK_BORDER_COLOR_INT_OPAQUE_WHITE);
                // Integer colours aren't offered any more (the textures are RGBA8): their float twin.
                if (vk.borderColor % 2 == 1) vk.borderColor = static_cast<VkBorderColor>(vk.borderColor - 1);
                vk.unnormalizedCoordinates = vkJson.value("unnormalizedCoordinates", vkDefaults.unnormalizedCoordinates == VK_TRUE)
                                                 ? VK_TRUE : VK_FALSE;
            }
        } else if (object.contains("opengl") && object.at("opengl").is_object()) {
            const json &glJson = object.at("opengl");
            const Custom::OpenGL glDefaults;
            Custom::OpenGL &gl = custom.backend.gl;
            gl.baseLevel = std::max(glJson.value("baseLevel", glDefaults.baseLevel), 0);
            gl.maxLevel = std::max(glJson.value("maxLevel", glDefaults.maxLevel), gl.baseLevel);
            if (glJson.contains("borderColor") && glJson.at("borderColor").is_array() && glJson.at("borderColor").size() == 4)
                for (int i = 0; i < 4; ++i)
                    if (glJson.at("borderColor").at(i).is_number()) gl.borderColor[i] = glJson.at("borderColor").at(i).get<GLfloat>();
            const GLenum compareMode = glJson.value("compareMode", glDefaults.compareMode);
            gl.compareMode = compareMode == GL_COMPARE_REF_TO_TEXTURE ? GL_COMPARE_REF_TO_TEXTURE : GL_NONE;
            const GLenum compareFunc = glJson.value("compareFunc", glDefaults.compareFunc);
            gl.compareFunc = IsGLCompareFunc(compareFunc) ? compareFunc : glDefaults.compareFunc;
        }
        return custom;
    }

    // A TextureFilterSetting's two keys, by TextureUse. The walls' are the
    // oldest: levels from before the others existed used them for everything.
    struct TextureFilterKeys {
        const char *preset;
        const char *custom;
    };
    constexpr std::array<TextureFilterKeys, TEXTURE_USE_COUNT> TEXTURE_FILTER_KEYS = {{
        {"textureSetting", "customSettings"},
        {"flatTextureSetting", "flatCustomSettings"},
        {"spriteTextureSetting", "spriteCustomSettings"},
        {"modelTextureSetting", "modelCustomSettings"},
    }};

    TextureFilterSetting TextureFilterFromJson(const json &object, const TextureFilterKeys &keys) {
        TextureFilterSetting setting;
        setting.preset = EnumFromJson(object, keys.preset, PIXEL_ART_SHIMMERY, PIXEL_ART_SHIMMERY, CUSTOM);
        // Retired presets that drew exactly like these: they look the same.
        if (setting.preset == RETRO) setting.preset = PIXEL_ART_SMOOTH_DISTANCE;
        else if (setting.preset == LOW_RES) setting.preset = REALISTIC_NORMAL;

        if (object.contains(keys.custom) && object[keys.custom].is_object())
            setting.custom = CustomRendererSettingsFromJson(object[keys.custom]);
        else if (setting.preset == CUSTOM) {
            setting.custom.emplace();
            setting.custom->UseBackend(ProjectRendererBackend());
        }
        return setting;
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

            for (size_t use = 0; use < TEXTURE_USE_COUNT; ++use) {
                const bool saved = use == 0 || rendererSettingsJson.contains(TEXTURE_FILTER_KEYS[use].preset);
                rendererSettings.textureFilters[use] = saved ? TextureFilterFromJson(rendererSettingsJson, TEXTURE_FILTER_KEYS[use])
                                                             : rendererSettings.Filter(TextureUse::Walls);
            }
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
            rendererSettings.lightSteps = std::clamp(rendererSettingsJson.value("lightSteps", RendererSettings{}.lightSteps), 0, MAX_LIGHT_STEPS);
            rendererSettings.shadowEdges = static_cast<ShadowEdges>(std::clamp(rendererSettingsJson.value("shadowEdges", 0), 0, 1));
            rendererSettings.shadowResolution = std::clamp(rendererSettingsJson.value("shadowResolution", RendererSettings{}.shadowResolution),
                                                           MIN_SHADOW_RESOLUTION, MAX_SHADOW_RESOLUTION);
            rendererSettings.maxParticles = std::max(rendererSettingsJson.value("maxParticles", RendererSettings{}.maxParticles), 0);
            rendererSettings.maxStains = std::max(rendererSettingsJson.value("maxStains", RendererSettings{}.maxStains), 0);
            rendererSettings.gatewayDepth = std::clamp(
                rendererSettingsJson.value("gatewayDepth", RendererSettings{}.gatewayDepth), 0, MAX_GATEWAY_DEPTH);
            rendererSettings.wallBackfaceCulling = rendererSettingsJson.value("wallBackfaceCulling", true);
            rendererSettings.flatBackfaceCulling = rendererSettingsJson.value("flatBackfaceCulling", true);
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
                    {"wallContrast", rendererSettings.wallContrast},
                    {"distanceLightStart", rendererSettings.distanceLightStart},
                    {"distanceLightEnd", rendererSettings.distanceLightEnd},
                    {"distanceLightDarkest", rendererSettings.distanceLightDarkest},
                    {"wallEdgeShading", rendererSettings.wallEdgeShading},
                    {"lightSteps", rendererSettings.lightSteps},
                    {"shadowEdges", static_cast<int>(rendererSettings.shadowEdges)},
                    {"shadowResolution", rendererSettings.shadowResolution},
                    {"maxParticles", rendererSettings.maxParticles},
                    {"maxStains", rendererSettings.maxStains},
                    {"gatewayDepth", rendererSettings.gatewayDepth},
                    {"wallBackfaceCulling", rendererSettings.wallBackfaceCulling},
                    {"flatBackfaceCulling", rendererSettings.flatBackfaceCulling}
                }
            },
            {"sky", SaveSky(level.sky)}
        };

        json &rendererJson = levelData["levelStats"]["rendererSettings"];
        for (size_t use = 0; use < TEXTURE_USE_COUNT; ++use) {
            const TextureFilterSetting &setting = rendererSettings.textureFilters[use];
            rendererJson[TEXTURE_FILTER_KEYS[use].preset] = setting.preset;
            if (setting.custom) rendererJson[TEXTURE_FILTER_KEYS[use].custom] = CustomRendererSettingsToJson(*setting.custom);
        }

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

        json linkJson = {
            {"path", link.prefab},
            {"components", components},
            {"removed", removed},
            {"overrides", link.overrides}
        };

        // Only with children, so files without any stay the same.
        if (!link.entities.empty()) {
            json& entities = linkJson["entities"] = json::array();
            for (const PrefabEntityLink& e : link.entities) entities.push_back({e.entityID, e.prefabEntityID});
        }
        if (link.IsChild()) {
            linkJson["root"] = link.rootID;
            linkJson["entity"] = link.prefabEntityID;
        }
        return linkJson;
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

        if (linkJson.contains("entities"))
            for (const json& e : linkJson["entities"]) link.entities.push_back({e[0].get<ID>(), e[1].get<ID>()});
        link.rootID = linkJson.value("root", INVALID_ID);
        link.prefabEntityID = linkJson.value("entity", INVALID_ID);
        return link;
    }

    // ── Events and dispatches ───────────────────────────────────────────────
    // Saved as {"payload": {"type": <saveName>, ...fields}, "tag", ...}.
    // Every field is optional on load (missing = the struct's default); an
    // entry with an unknown type or a field of the wrong type is skipped
    // with a warning, and the rest of the level still loads.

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
            entity.SetFlag(Entity::EntityFlag::ENABLED, entityJson.value("enabled", true));
            entity.SetFlag(Entity::EntityFlag::PERSISTENT, entityJson.value("persistent", false));
            entity.SetFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS, entityJson.value("affectedByPostShaders", false));
            entity.persistenceKey = entityJson.value("persistenceKey", std::string{});
            entity.attachedLevelId = level.id;

            LoadTagIds(entityJson, "Entity", entity.id, entity.tagIds);
            entity.SetFlag(Entity::EntityFlag::SAVE_STATE, LoadObjectState(entityJson, entity.state));
            entity.SetFlag(Entity::EntityFlag::MASK_ONLY, LoadShaderMask(entityJson, entity.shaderMask));
            LoadEventsAndDispatches(entityJson, "Entity", entity.id, entity.events, entity.dispatches);

            if (entityJson.contains("prefab")) entity.prefabLink = PrefabLinkFromJson(entityJson["prefab"]);

            // Measured against the parent at the first update.
            if (const auto parent = entityJson.find("parent"); parent != entityJson.end() && parent->is_number_integer())
                entity.parentID = parent->get<ID>();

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
                {"enabled", entity->HasFlag(Entity::EntityFlag::ENABLED)},
                {"persistent", entity->HasFlag(Entity::EntityFlag::PERSISTENT)},
                {"persistenceKey", entity->persistenceKey},
                {"tagIds", entity->tagIds}
            };

            SaveObjectState(entityJson, entity->state, entity->HasFlag(Entity::EntityFlag::SAVE_STATE));
            SaveShaderMask(entityJson, entity->shaderMask, entity->HasFlag(Entity::EntityFlag::MASK_ONLY));
            // Only when ticked, so files saved without it stay the same.
            if (entity->HasFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS)) entityJson["affectedByPostShaders"] = true;
            if (entity->prefabLink.IsInstance()) entityJson["prefab"] = PrefabLinkToJson(entity->prefabLink);
            // Only with one, so files without parenting stay the same.
            if (entity->parentID != INVALID_ID) entityJson["parent"] = entity->parentID;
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

    // A sky surface (SurfaceSky): only written when it differs from the
    // default, so levels without one stay as they were.
    void SaveSurfaceSky(json &surfaceJson, const SurfaceSky &sky) {
        if (sky.enabled) surfaceJson["sky"] = true;
        if (sky.projection != SurfaceSkyProjection::Cylinder) {
            const SurfaceSkyProjectionInfo *info = FindSurfaceSkyProjection(sky.projection);
            if (info != nullptr) surfaceJson["skyProjection"] = info->name;
        }
    }

    void LoadSurfaceSky(const json &surfaceJson, SurfaceSky &sky) {
        sky = {};

        if (const auto it = surfaceJson.find("sky"); it != surfaceJson.end() && it->is_boolean()) sky.enabled = it->get<bool>();

        if (const auto it = surfaceJson.find("skyProjection"); it != surfaceJson.end() && it->is_string()) {
            const std::string name = it->get<std::string>();
            if (const std::optional<SurfaceSkyProjection> projection = FindSurfaceSkyProjectionByName(name)) sky.projection = *projection;
            else spdlog::warn("Unknown sky projection '{}', using {}", name, SURFACE_SKY_PROJECTIONS[0].name);
        }
    }

    // [r, g, b, a] or `defaultValue`.
    Vector4 ReadColor4(const json &owner, const char *key, const Vector4 defaultValue) {
        const auto it = owner.find(key);
        if (it == owner.end() || !it->is_array() || it->size() != 4) return defaultValue;
        for (const json &value: *it) if (!value.is_number()) return defaultValue;
        return {it->at(0).get<float>(), it->at(1).get<float>(), it->at(2).get<float>(), it->at(3).get<float>()};
    }

    // Each frame's own color; a level from before per-frame colors keeps
    // one "color" on the surface itself, which goes on every frame (an
    // untextured surface gets an empty frame to hold it).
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
                frame.color = ReadColor4(frameJson, "color", {1.0f, 1.0f, 1.0f, 1.0f});
                texture.frames.push_back(std::move(frame));
            }
        }

        if (surfaceJson.contains("color")) texture.SetColor(ReadColor4(surfaceJson, "color", {1.0f, 1.0f, 1.0f, 1.0f}));

        const std::string modeName = surfaceJson.value("animation", std::string{TEXTURE_ANIMATION_MODES[0].name});

        if (const std::optional<TextureAnimationMode> mode = FindTextureAnimationModeByName(modeName)) texture.animation = *mode;
        else spdlog::warn("Unknown texture animation '{}', using {}", modeName, TEXTURE_ANIMATION_MODES[0].name);

        texture.phaseOffset = surfaceJson.value("phaseOffset", 0.0f);
    }

    void SaveSurfaceTexture(json &surfaceJson, const SurfaceTexture &texture) {
        json frames = json::array();
        for (const TextureFrame &frame: texture.frames) {
            json frameJson = {
                {"texture", frame.texture},
                {"duration", frame.duration},
                {"offset", {frame.textureOffset.x, frame.textureOffset.y}},
                {"scale", {frame.textureScale.x, frame.textureScale.y}},
                {"flipX", frame.flipTextureX},
                {"flipY", frame.flipTextureY},
                {"offsetPerSecond", {frame.offsetPerSecond.x, frame.offsetPerSecond.y}},
            };
            // Only when set, so white frames stay as they were.
            if (!frame.HasDefaultColor()) frameJson["color"] = {frame.color.x, frame.color.y, frame.color.z, frame.color.w};
            frames.push_back(std::move(frameJson));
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

        LoadSurfaceSky(surfaceJson, surface.sky);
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
            wall.SetFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION, wallJson.value("middleHasCollision", wall.HasFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION)));
            wall.SetFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST, wallJson.value("middleIgnoredByRaycast", wall.HasFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST)));
            wall.SetFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST, wallJson.value("upperLowerIgnoredByRaycast", false));
            wall.SetFlag(Wall::WallFlag::BLOCKS_PATHFINDERS, wallJson.value("blocksPathfinders", wall.HasFlag(Wall::WallFlag::BLOCKS_PATHFINDERS)));
            wall.SetFlag(Wall::WallFlag::BLOCKS_SOUND, wallJson.value("blocksSound", wall.HasFlag(Wall::WallFlag::BLOCKS_SOUND)));
            wall.automap = static_cast<uint8_t>(wallJson.value("automap", 0) & WALL_AUTOMAP_SAVED_BITS);
            wall.SetFlag(Wall::WallFlag::FRONT_VOID, wallJson.value("frontVoid", false));
            wall.SetFlag(Wall::WallFlag::BACK_VOID, wallJson.value("backVoid", false));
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
            LoadCollisionFilter(wallJson, "Wall", wall.id, wall.collisionFilter);
            wall.SetFlag(Wall::WallFlag::SAVE_STATE, LoadObjectState(wallJson, wall.state));
            wall.SetFlag(Wall::WallFlag::MASK_ONLY, LoadShaderMask(wallJson, wall.shaderMask));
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
        SaveSurfaceSky(surfaceJson, surface.sky);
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
                {"middleHasCollision", wall.HasFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION)},
                {"middleIgnoredByRaycast", wall.HasFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST)},
                {"blocksPathfinders", wall.HasFlag(Wall::WallFlag::BLOCKS_PATHFINDERS)},
                {"blocksSound", wall.HasFlag(Wall::WallFlag::BLOCKS_SOUND)},
                {"gatewayTarget", wall.gatewayTarget},
                {"gatewaySide", GATEWAY_SIDE_NAMES[static_cast<int>(wall.gatewaySide)]},
                {"frontSector", wall.frontSector},
                {"backSector", wall.backSector},
                {"tagIds", wall.tagIds},
                {"angle", wall.angle}
            };

            // Always written, even at their defaults: the runtime editor's
            // multi-edit mirrors changed keys and can't mirror a removed one.
            wallJson["upperLowerIgnoredByRaycast"] = wall.HasFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST);
            wallJson["collisionFilter"] = SaveCollisionFilter(wall.collisionFilter);

            // Only written on a wall next to a hole, which most never are.
            if (wall.HasFlag(Wall::WallFlag::FRONT_VOID)) wallJson["frontVoid"] = true;
            if (wall.HasFlag(Wall::WallFlag::BACK_VOID)) wallJson["backVoid"] = true;
            // Only the saved bits (Secret), and only when there are any.
            if (const int automap = wall.automap & WALL_AUTOMAP_SAVED_BITS; automap != 0) wallJson["automap"] = automap;
            SaveObjectState(wallJson, wall.state, wall.HasFlag(Wall::WallFlag::SAVE_STATE));
            SaveShaderMask(wallJson, wall.shaderMask, wall.HasFlag(Wall::WallFlag::MASK_ONLY));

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
            linedef.blocksRays = linedefJson.value("blocksRays", false);
            LoadCollisionFilter(linedefJson, "Linedef", linedef.id, linedef.collisionFilter);
            linedef.saveState = LoadObjectState(linedefJson, linedef.state);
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
                {"blocksPathfinders", linedef.blocksPathfinders},
                {"blocksRays", linedef.blocksRays},
                {"collisionFilter", SaveCollisionFilter(linedef.collisionFilter)}
            };

            SaveObjectState(linedefJson, linedef.state, linedef.saveState);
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
            LoadSurfaceTexture(surfaceJson, surface.texture);
            LoadSurfaceSky(surfaceJson, surface.sky);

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
                    sectorFloor.SetFlag(SectorFloor::SectorFloorFlag::SAVE_STATE, LoadObjectState(floorJson, sectorFloor.state));
                    sectorFloor.SetFlag(SectorFloor::SectorFloorFlag::MASK_ONLY, LoadShaderMask(floorJson, sectorFloor.shaderMask));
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
                        {}
                    },
                    {
                        40.0f,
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

            sector.RecalculateBounds();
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
                    "slopeDirection",
                    static_cast<int>(surface.slopeDirection)
                },
                {"slopeStrength", surface.slopeStrength}
            };

            SaveSurfaceTexture(surfaceJson, surface.texture);
            SaveSurfaceSky(surfaceJson, surface.sky);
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
                SaveObjectState(floorJson, sectorFloor.state, sectorFloor.HasFlag(SectorFloor::SectorFloorFlag::SAVE_STATE));
                SaveShaderMask(floorJson, sectorFloor.shaderMask, sectorFloor.HasFlag(SectorFloor::SectorFloorFlag::MASK_ONLY));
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

    // Sprites and Models. Older levels have none: the default.
    ShadowMode ShadowModeFromJson(const json& j) {
        return static_cast<ShadowMode>(std::clamp(j.value("shadow", static_cast<int>(ShadowMode::OUTLINE)), 0, 2));
    }

    json ComponentOwnFieldsToJson(const ComponentSprite& c) {
        return {
            {"offset", Vec3Json(c.offset)},
            {"textureFileNames", c.textureFileNames},
            {"sideCount", static_cast<int>(c.sideCount)},
            {"color", {c.color.x, c.color.y, c.color.z, c.color.w}},
            {"isStatic", c.isStatic},
            {"shadow", static_cast<int>(c.shadow)},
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
        c.shadow = ShadowModeFromJson(j);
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
            {"rotation", c.rotation},
            {"opacity", c.opacity}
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
        c.opacity = j.value("opacity", c.opacity);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentUISprite& c) {
        return {
            {"texture", c.texture},
            {"color", {c.color.x, c.color.y, c.color.z, c.color.w}},
            {"isActive", c.isActive},
            {"drawOrder", c.drawOrder},
            {"fillWhenEmpty", c.fillWhenEmpty},
            {"fillMode", static_cast<int>(c.fillMode)},
            {"fillOrigin", static_cast<int>(c.fillOrigin)},
            {"fillClockwise", c.fillClockwise},
            {"fillAmount", c.fillAmount},
            {"fillVariable", c.fillVariable},
            {"fillMaxVariable", c.fillMaxVariable},
            {"fillMax", c.fillMax},
            {"keepAspect", c.keepAspect},
            {"tiled", c.tiled},
            {"tileScale", c.tileScale},
            {"flipX", c.flipX},
            {"flipY", c.flipY},
            {"scrollSpeed", {c.scrollSpeed.x, c.scrollSpeed.y}}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentUISprite& c) {
        c.texture = j.value("texture", "");
        c.isActive = j.value("isActive", true);
        c.drawOrder = j.value("drawOrder", 0);
        c.fillWhenEmpty = j.value("fillWhenEmpty", true);

        c.fillMode = static_cast<UIFillMode>(std::clamp(j.value("fillMode", 0), 0, static_cast<int>(UIFillMode::RADIAL)));
        c.fillOrigin = static_cast<UIFillOrigin>(std::clamp(j.value("fillOrigin", 0), 0, static_cast<int>(UIFillOrigin::TOP)));
        c.fillClockwise = j.value("fillClockwise", c.fillClockwise);
        c.fillAmount = j.value("fillAmount", c.fillAmount);
        c.fillVariable = j.value("fillVariable", EventVariableID{0});
        c.fillMaxVariable = j.value("fillMaxVariable", EventVariableID{0});
        c.fillMax = j.value("fillMax", c.fillMax);
        c.keepAspect = j.value("keepAspect", c.keepAspect);
        c.tiled = j.value("tiled", c.tiled);
        c.tileScale = j.value("tileScale", c.tileScale);
        c.flipX = j.value("flipX", c.flipX);
        c.flipY = j.value("flipY", c.flipY);
        if (const auto it = j.find("scrollSpeed"); it != j.end() && it->is_array() && it->size() == 2)
            c.scrollSpeed = {(*it)[0].get<float>(), (*it)[1].get<float>()};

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
            {"suffix", c.suffix},
            {"alignX", static_cast<int>(c.alignX)},
            {"alignY", static_cast<int>(c.alignY)},
            {"wordWrap", c.wordWrap},
            {"shrinkToFit", c.shrinkToFit},
            {"shadow", c.shadow},
            {"shadowColor", {c.shadowColor.x, c.shadowColor.y, c.shadowColor.z, c.shadowColor.w}},
            {"shadowOffset", {c.shadowOffset.x, c.shadowOffset.y}},
            {"outline", c.outline},
            {"outlineColor", {c.outlineColor.x, c.outlineColor.y, c.outlineColor.z, c.outlineColor.w}},
            {"outlineThickness", c.outlineThickness},
            {"drawOrder", c.drawOrder}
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

        c.alignX = static_cast<UITextAlignX>(std::clamp(j.value("alignX", 0), 0, static_cast<int>(UITextAlignX::RIGHT)));
        c.alignY = static_cast<UITextAlignY>(std::clamp(j.value("alignY", 0), 0, static_cast<int>(UITextAlignY::BOTTOM)));
        c.wordWrap = j.value("wordWrap", c.wordWrap);
        c.shrinkToFit = j.value("shrinkToFit", c.shrinkToFit);
        c.shadow = j.value("shadow", c.shadow);
        c.outline = j.value("outline", c.outline);
        c.outlineThickness = j.value("outlineThickness", c.outlineThickness);
        c.drawOrder = j.value("drawOrder", c.drawOrder); // without one: see LoadComponents

        const auto readColor = [&j](const char* key, Vector4& out) {
            const auto it = j.find(key);
            if (it == j.end() || !it->is_array() || it->size() != 4) return;
            out = {(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>(), (*it)[3].get<float>()};
        };
        readColor("shadowColor", c.shadowColor);
        readColor("outlineColor", c.outlineColor);
        if (const auto it = j.find("shadowOffset"); it != j.end() && it->is_array() && it->size() == 2)
            c.shadowOffset = {(*it)[0].get<float>(), (*it)[1].get<float>()};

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

    // One flat field per look (offHoverColor, onNormalTexture...), so a prefab
    // instance can override each on its own.
    json ComponentOwnFieldsToJson(const ComponentUIToggle& c) {
        json j = {
            {"interactable", c.interactable},
            {"state", c.state},
            {"variable", c.variable},
            {"hoverSound", c.hoverSound},
            {"clickSound", c.clickSound}
        };

        const auto writeLooks = [&j](const std::string& prefix, const UIToggleLooks& looks) {
            const auto write = [&](const char* name, const Vector4& color, const std::string& texture) {
                j[prefix + name + "Color"] = {color.x, color.y, color.z, color.w};
                j[prefix + name + "Texture"] = texture;
            };
            write("Normal", looks.normalColor, looks.normalTexture);
            write("Hover", looks.hoverColor, looks.hoverTexture);
            write("Pressed", looks.pressedColor, looks.pressedTexture);
            write("Disabled", looks.disabledColor, looks.disabledTexture);
        };
        writeLooks("off", c.off);
        writeLooks("on", c.on);
        return j;
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentUIToggle& c) {
        c.interactable = j.value("interactable", true);
        c.state = j.value("state", false);
        c.variable = j.value("variable", EventVariableID{0});
        c.hoverSound = j.value("hoverSound", "");
        c.clickSound = j.value("clickSound", "");

        const auto readLooks = [&j](const std::string& prefix, UIToggleLooks& looks) {
            const auto read = [&](const char* name, Vector4& color, std::string& texture) {
                if (const auto it = j.find(prefix + name + "Color"); it != j.end() && it->is_array() && it->size() == 4)
                    color = {(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>(), (*it)[3].get<float>()};
                texture = j.value(prefix + name + "Texture", "");
            };
            read("Normal", looks.normalColor, looks.normalTexture);
            read("Hover", looks.hoverColor, looks.hoverTexture);
            read("Pressed", looks.pressedColor, looks.pressedTexture);
            read("Disabled", looks.disabledColor, looks.disabledTexture);
        };
        readLooks("off", c.off);
        readLooks("on", c.on);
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
            {"cameraEntityID", c.cameraEntityID},
            {"view", static_cast<int>(c.view)},
            {"cameraDistance", c.cameraDistance},
            {"cameraHeight", c.cameraHeight},
            {"shoulderOffset", c.shoulderOffset},
            {"cameraCollision", c.cameraCollision},
            {"bodyFacing", static_cast<int>(c.bodyFacing)},
            {"turnSpeed", c.turnSpeed},
            {"turnBodyWithView", c.turnBodyWithView},
            {"hideOwnBody", c.hideOwnBody},
            {"idleAnimation", c.animations.idle},
            {"walkAnimation", c.animations.walk},
            {"runAnimation", c.animations.run},
            {"crouchAnimation", c.animations.crouch},
            {"crouchWalkAnimation", c.animations.crouchWalk},
            {"jumpAnimation", c.animations.jump},
            {"fallAnimation", c.animations.fall},
            {"interactAnimation", c.animations.interact},
            {"viewBob", c.viewBob},
            {"viewBobAmount", c.viewBobAmount},
            {"viewBobSpeed", c.viewBobSpeed},
            {"coyoteTimeMs", c.coyoteTimeMs},
            {"airJumps", c.airJumps},
            {"airJumpPower", c.airJumpPower},
            {"variableJumpHeight", c.variableJumpHeight},
            {"shortJumpMultiplier", c.shortJumpMultiplier},
            {"canCrouch", c.canCrouch},
            {"toggleCrouch", c.toggleCrouch},
            {"crouchHeight", c.crouchHeight},
            {"crouchSpeed", c.crouchSpeed},
            {"crouchSpeedInUnits", true},
            {"crouchTime", c.crouchTime},
            {"strafeTilt", c.strafeTilt},
            {"strafeTiltAmount", c.strafeTiltAmount},
            {"turnTilt", c.turnTilt},
            {"turnTiltAmount", c.turnTiltAmount},
            {"tiltSpeed", c.tiltSpeed},
            {"sideBob", c.sideBob},
            {"sideBobAmount", c.sideBobAmount},
            {"fallTilt", c.fallTilt},
            {"fallTiltAmount", c.fallTiltAmount},
            {"fallSway", c.fallSway},
            {"fallSwayAmount", c.fallSwayAmount},
            {"fallSwaySpeed", c.fallSwaySpeed},
            {"landingKick", c.landingKick},
            {"landingKickAmount", c.landingKickAmount},
            {"landingKickSpeed", c.landingKickSpeed},
            {"fullFallSpeed", c.fullFallSpeed},
            {"runFov", c.runFov},
            {"runFovAmount", c.runFovAmount},
            {"runFovSpeed", c.runFovSpeed},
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
            {"crouchKey", static_cast<int>(c.crouch)},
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
        c.cameraEntityID = j.value("cameraEntityID", INVALID_ID);
        c.view = static_cast<PlayerView>(std::clamp(j.value("view", 0), 0, static_cast<int>(PlayerView::THIRD_PERSON)));
        c.cameraDistance = j.value("cameraDistance", c.cameraDistance);
        c.cameraHeight = j.value("cameraHeight", c.cameraHeight);
        c.shoulderOffset = j.value("shoulderOffset", c.shoulderOffset);
        c.cameraCollision = j.value("cameraCollision", c.cameraCollision);
        c.bodyFacing = static_cast<PlayerBodyFacing>(std::clamp(j.value("bodyFacing", 0), 0, static_cast<int>(PlayerBodyFacing::MOVEMENT)));
        c.turnSpeed = j.value("turnSpeed", c.turnSpeed);
        c.turnBodyWithView = j.value("turnBodyWithView", c.turnBodyWithView);
        // Off for files from before it: a model on the player was always drawn.
        c.hideOwnBody = j.value("hideOwnBody", false);
        c.animations.idle = j.value("idleAnimation", 0u);
        c.animations.walk = j.value("walkAnimation", 0u);
        c.animations.run = j.value("runAnimation", 0u);
        c.animations.crouch = j.value("crouchAnimation", 0u);
        c.animations.crouchWalk = j.value("crouchWalkAnimation", 0u);
        c.animations.jump = j.value("jumpAnimation", 0u);
        c.animations.fall = j.value("fallAnimation", 0u);
        c.animations.interact = j.value("interactAnimation", 0u);
        // Off for files from before the view bob, so they look the same.
        c.viewBob = j.value("viewBob", false);
        c.viewBobAmount = j.value("viewBobAmount", 8.0f);
        c.viewBobSpeed = j.value("viewBobSpeed", 1.75f);
        // Files from before these have none of them, and their defaults are
        // off, so they play and look the same.
        c.coyoteTimeMs = j.value("coyoteTimeMs", c.coyoteTimeMs);
        c.airJumps = j.value("airJumps", c.airJumps);
        c.airJumpPower = j.value("airJumpPower", c.airJumpPower);
        c.variableJumpHeight = j.value("variableJumpHeight", c.variableJumpHeight);
        c.shortJumpMultiplier = j.value("shortJumpMultiplier", c.shortJumpMultiplier);
        c.canCrouch = j.value("canCrouch", c.canCrouch);
        c.toggleCrouch = j.value("toggleCrouch", c.toggleCrouch);
        c.crouchHeight = j.value("crouchHeight", c.crouchHeight);
        // It used to multiply the movement speeds: the one the player normally had.
        c.crouchSpeed = j.value("crouchSpeedInUnits", false) ? j.value("crouchSpeed", c.crouchSpeed)
                                                             : j.value("crouchSpeed", 0.5f) * (c.alwaysRun ? c.runningSpeed : c.speed);
        c.crouchTime = j.value("crouchTime", c.crouchTime);
        c.strafeTilt = j.value("strafeTilt", c.strafeTilt);
        c.strafeTiltAmount = j.value("strafeTiltAmount", c.strafeTiltAmount);
        c.turnTilt = j.value("turnTilt", c.turnTilt);
        c.turnTiltAmount = j.value("turnTiltAmount", c.turnTiltAmount);
        c.tiltSpeed = j.value("tiltSpeed", c.tiltSpeed);
        c.sideBob = j.value("sideBob", c.sideBob);
        c.sideBobAmount = j.value("sideBobAmount", c.sideBobAmount);
        c.fallTilt = j.value("fallTilt", c.fallTilt);
        c.fallTiltAmount = j.value("fallTiltAmount", c.fallTiltAmount);
        c.fallSway = j.value("fallSway", c.fallSway);
        c.fallSwayAmount = j.value("fallSwayAmount", c.fallSwayAmount);
        c.fallSwaySpeed = j.value("fallSwaySpeed", c.fallSwaySpeed);
        c.landingKick = j.value("landingKick", c.landingKick);
        c.landingKickAmount = j.value("landingKickAmount", c.landingKickAmount);
        c.landingKickSpeed = j.value("landingKickSpeed", c.landingKickSpeed);
        c.fullFallSpeed = j.value("fullFallSpeed", c.fullFallSpeed);
        c.runFov = j.value("runFov", c.runFov);
        c.runFovAmount = j.value("runFovAmount", c.runFovAmount);
        c.runFovSpeed = j.value("runFovSpeed", c.runFovSpeed);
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
        c.crouch = static_cast<SDL_Scancode>(j.value("crouchKey", static_cast<int>(SDL_SCANCODE_LCTRL)));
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
            {"positionOffset", Vec3Json(c.positionOffset)},
            {"rotationOffset", Vec3Json(c.rotationOffset)},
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
        if (j.contains("positionOffset")) c.positionOffset = Vec3FromJson(j["positionOffset"]);
        if (j.contains("rotationOffset")) c.rotationOffset = Vec3FromJson(j["rotationOffset"]);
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
            {"maxSlope", c.maxSlope},
            {"meshFile", c.meshFile},
            {"simplify", c.simplify}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentCollider& c) {
        c.isActive = j.value("isActive", true);
        c.isTrigger = j.value("isTrigger", false);
        c.type = j.value("type", COLLIDERTYPE_SPHERE);
        c.stepSize = j.value("stepSize", c.stepSize);
        c.maxSlope = j.value("maxSlope", c.maxSlope);
        c.meshFile = j.value("meshFile", std::string{});
        c.simplify = std::clamp(j.value("simplify", 0), 0, ComponentCollider::MAX_SIMPLIFY);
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
            {"fileName", c.fileName},
            {"color", Vec3Json(c.color)},
            {"culling", static_cast<int>(c.culling)},
            {"shadow", static_cast<int>(c.shadow)}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentModel& c) {
        c.fileName = j.value("fileName", std::string{});
        if (j.contains("offset")) c.offset = Vec3FromJson(j["offset"]);
        // Older levels have none: white, as before.
        if (j.contains("color")) c.color = Vec3FromJson(j["color"]);
        // Was an on/off "backfaceCulling" at first.
        const ModelCulling before = j.value("backfaceCulling", true) ? ModelCulling::BACKFACE : ModelCulling::NONE;
        c.culling = static_cast<ModelCulling>(std::clamp(j.value("culling", static_cast<int>(before)), 0, MODEL_CULLING_COUNT - 1));
        c.shadow = ShadowModeFromJson(j);
        return true;
    }

    // The list and its settings are written only when used, so a component
    // with one flipbook saves as it always did.
    json ComponentOwnFieldsToJson(const ComponentFlipbook& c) {
        json out = {
            {"flipbookFileName", c.flipbookFileName},
            {"spriteInstanceID", c.spriteInstanceID},
            {"speed", c.speed}
        };

        if (!c.flipbooks.empty()) {
            json rows = json::array();
            for (const FlipbookEntry& entry : c.flipbooks)
                rows.push_back({
                    {"id", entry.id}, {"name", entry.name}, {"file", entry.fileName}, {"loopMode", entry.loopMode},
                    {"speed", entry.speed}, {"thenPlay", entry.thenPlay}
                });
            out["flipbooks"] = std::move(rows);
            out["startWith"] = c.startWith;
        }

        if (c.playOnStart != FlipbookPlayOnStart::SAME_AS_FILE) out["playOnStart"] = static_cast<int>(c.playOnStart);
        if (c.usePriority) out["usePriority"] = true;
        return out;
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentFlipbook& c) {
        c.flipbookFileName = j.value("flipbookFileName", std::string{});
        c.spriteInstanceID = j.value("spriteInstanceID", INVALID_COMPONENT_INSTANCE_ID);
        c.speed = j.value("speed", 1.0f);

        c.flipbooks.clear();
        if (const auto rows = j.find("flipbooks"); rows != j.end() && rows->is_array()) {
            for (const json& row : *rows) {
                FlipbookEntry entry;
                entry.id = row.value("id", 0u);
                entry.name = row.value("name", std::string{});
                entry.fileName = row.value("file", std::string{});
                entry.loopMode = std::clamp(row.value("loopMode", FLIPBOOK_LOOP_SAME_AS_FILE), FLIPBOOK_LOOP_SAME_AS_FILE, 2);
                entry.speed = row.value("speed", 1.0f);
                entry.thenPlay = row.value("thenPlay", 0u);
                c.flipbooks.push_back(std::move(entry));
            }
        }
        c.startWith = j.value("startWith", 0u);
        c.playOnStart = static_cast<FlipbookPlayOnStart>(std::clamp(j.value("playOnStart", 0), 0, 2));
        c.usePriority = j.value("usePriority", false);
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentModelAnimation& c) {
        json rows = json::array();
        for (const ModelAnimationEntry& entry : c.clips)
            rows.push_back({
                {"id", entry.id}, {"name", entry.name}, {"file", entry.animationFile}, {"clip", entry.clip}, {"loopMode", entry.loopMode},
                {"speed", entry.speed}, {"thenPlay", entry.thenPlay}
            });

        return {
            {"animationFile", c.animationFile}, {"clip", c.clip}, {"clips", std::move(rows)}, {"startWith", c.startWith},
            {"playOnStart", c.playOnStart}, {"usePriority", c.usePriority}, {"modelInstanceID", c.modelInstanceID}, {"speed", c.speed}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentModelAnimation& c) {
        c.animationFile = j.value("animationFile", std::string{});
        c.clip = j.value("clip", std::string{});
        c.startWith = j.value("startWith", 0u);
        c.playOnStart = j.value("playOnStart", true);
        c.usePriority = j.value("usePriority", false);
        c.modelInstanceID = j.value("modelInstanceID", INVALID_COMPONENT_INSTANCE_ID);
        c.speed = j.value("speed", 1.0f);

        c.clips.clear();
        for (const json& row : j.value("clips", json::array())) {
            ModelAnimationEntry entry;
            entry.id = row.value("id", 0u);
            entry.name = row.value("name", std::string{});
            // Rows used to share the component's file.
            if (row.contains("file")) entry.animationFile = row.value("file", std::string{});
            else entry.animationFile = row.value("animationFile", std::string{});
            if (entry.animationFile.empty() && !row.contains("file")) entry.animationFile = c.animationFile;
            entry.clip = row.value("clip", std::string{});
            entry.loopMode = std::clamp(row.value("loopMode", FLIPBOOK_LOOP_SAME_AS_FILE), FLIPBOOK_LOOP_SAME_AS_FILE, 2);
            entry.speed = row.value("speed", 1.0f);
            entry.thenPlay = row.value("thenPlay", 0u);
            c.clips.push_back(std::move(entry));
        }
        return true;
    }

    json ComponentOwnFieldsToJson(const ComponentLight& c) {
        return {
            {"isActive", c.isActive}, {"type", static_cast<int>(c.type)}, {"color", Vec3Json(c.color)},
            {"intensity", c.intensity}, {"range", c.range},
            {"innerAngle", c.innerAngle}, {"outerAngle", c.outerAngle}, {"offset", Vec3Json(c.offset)},
            {"castShadows", c.castShadows}
        };
    }

    bool ComponentOwnFieldsFromJson(const json& j, ComponentLight& c) {
        const ComponentLight d{};
        c.isActive = j.value("isActive", d.isActive);
        c.type = static_cast<LightType>(std::clamp(j.value("type", 0), 0, 1));
        if (j.contains("color")) c.color = Vec3FromJson(j["color"]);
        c.intensity = std::max(j.value("intensity", d.intensity), 0.0f);
        c.range = std::max(j.value("range", d.range), 0.0f);
        c.outerAngle = std::clamp(j.value("outerAngle", d.outerAngle), MIN_SPOT_ANGLE, MAX_SPOT_ANGLE);
        c.innerAngle = std::clamp(j.value("innerAngle", d.innerAngle), 0.0f, c.outerAngle);
        c.castShadows = j.value("castShadows", d.castShadows);
        if (j.contains("offset")) c.offset = Vec3FromJson(j["offset"]);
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

    // UI Texts saved before they had a Draw Order were drawn on top of every
    // image: they get the file's highest one, so they still are.
    void KeepOldUITextsOnTop(const json& componentsJson, Level& level) {
        const auto texts = componentsJson.find("uiTexts");
        if (texts == componentsJson.end()) return;

        int top = 0;
        for (const ComponentUISprite& sprite : level.ui_sprites.components) top = std::max(top, sprite.drawOrder);
        if (top == 0) return;

        for (const json& textJson : *texts) {
            if (textJson.contains("drawOrder")) continue;

            ComponentUIText* text = level.ui_texts.GetInstance(textJson.value("instanceID", INVALID_COMPONENT_INSTANCE_ID));
            if (text == nullptr) continue;
            text->drawOrder = top;

            // Kept when the entity is brought up to date with its prefab. If
            // the prefab's is the same, that also drops the override again.
            Entity* entity = level.GetEntity(text->ownerID);
            if (entity == nullptr) continue;
            for (const PrefabComponentLink& link : entity->prefabLink.components)
                if (link.componentType == CMP_UI_TEXT && link.instanceID == text->instanceID)
                    entity->prefabLink.overrides.push_back("uiTexts/" + std::to_string(link.prefabInstanceID) + "/drawOrder");
        }
    }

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
        KeepOldUITextsOnTop(componentsJson, level);
        LoadComponentArray<ComponentUIButton>(componentsJson, "uiButtons", level, level.ui_buttons, CMP_UI_BUTTON);
        LoadComponentArray<ComponentUIToggle>(componentsJson, "uiToggles", level, level.ui_toggles, CMP_UI_TOGGLE);
        LoadComponentArray<ComponentPlayerController>(componentsJson, "playerControllers", level, level.playerControllers, CMP_PLAYER_CONTROLLER);
        LoadComponentArray<ComponentCamera>(componentsJson, "cameras", level, level.cameras, CMP_CAMERA);
        LoadComponentArray<ComponentCollider>(componentsJson, "colliders", level, level.colliders, CMP_COLLIDER);
        LoadComponentArray<ComponentRigidbody>(componentsJson, "rigidbodies", level, level.rigidbodies, CMP_RIGIDBODY);
        LoadComponentArray<ComponentModel>(componentsJson, "models", level, level.models, CMP_MODEL);
        LoadComponentArray<ComponentFlipbook>(componentsJson, "flipbooks", level, level.flipbooks, CMP_FLIPBOOK);
        LoadComponentArray<ComponentPathfinder>(componentsJson, "pathfinders", level, level.pathfinders, CMP_PATHFINDER);
        LoadComponentArray<ComponentMonsterAI>(componentsJson, "monsterAIs", level, level.monsterAIs, CMP_MONSTER_AI);
        LoadComponentArray<ComponentParticleEmitter>(componentsJson, "particleEmitters", level, level.particleEmitters, CMP_PARTICLE_EMITTER);
        LoadComponentArray<ComponentModelAnimation>(componentsJson, "modelAnimations", level, level.modelAnimations, CMP_MODEL_ANIMATION);
        LoadComponentArray<ComponentLight>(componentsJson, "lights", level, level.lights, CMP_LIGHT);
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
        SaveComponentArray(componentsJson, "uiToggles", entities, level.ui_toggles);
        SaveComponentArray(componentsJson, "playerControllers", entities, level.playerControllers);
        SaveComponentArray(componentsJson, "cameras", entities, level.cameras);
        SaveComponentArray(componentsJson, "colliders", entities, level.colliders);
        SaveComponentArray(componentsJson, "rigidbodies", entities, level.rigidbodies);
        SaveComponentArray(componentsJson, "models", entities, level.models);
        SaveComponentArray(componentsJson, "flipbooks", entities, level.flipbooks);
        SaveComponentArray(componentsJson, "pathfinders", entities, level.pathfinders);
        SaveComponentArray(componentsJson, "monsterAIs", entities, level.monsterAIs);
        SaveComponentArray(componentsJson, "particleEmitters", entities, level.particleEmitters);
        SaveComponentArray(componentsJson, "modelAnimations", entities, level.modelAnimations);
        SaveComponentArray(componentsJson, "lights", entities, level.lights);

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

            // Snap to Floor turned off; missing means every entity snaps.
            if (metadatajson.contains("floorSnapOff") && metadatajson["floorSnapOff"].is_array())
                for (const json& id : metadatajson["floorSnapOff"])
                    if (id.is_number_integer()) level.floorSnapOff.insert(id.get<ID>());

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

        // Sorted, so saving twice writes the same file.
        std::vector<ID> floorSnapOff;
        for (const ID entityID : level.floorSnapOff)
            if (level.GetEntity(entityID) != nullptr) floorSnapOff.push_back(entityID);
        std::ranges::sort(floorSnapOff);
        metadatajson["floorSnapOff"] = floorSnapOff;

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

    namespace {
        // The shared body of LoadLevelFromFile and LevelFromJson. `source`
        // names the data in error messages.
        bool ReadLevelData(const json& levelData, const std::string& name, const std::string& source, Level& outLevel,
                           LevelExtraData* outExtraData, std::string* errorMessage, const bool syncLinks) {
            Level loadedLevel;
            loadedLevel.id = levelData.value("id", 0);
            loadedLevel.name = name;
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

                // BACKWARD COMPATIBILITY (remove in 3.0.0): see EntityScaleUpgrade.hpp.
                // Before the prefab sync below, which loads (and so upgrades) the prefabs.
                if (levelData.value(FORMAT_VERSION_KEY, 1) < 2) EntityScaleUpgrade::Apply(loadedLevel);
            }
            catch (const nlohmann::json::exception& e) {
                SetError(errorMessage, "Level BSON schema error while loading " + source + ": " + e.what());
                return false;
            }
            catch (const std::exception& e) {
                SetError(errorMessage, "Unexpected error while loading level " + source + ": " + e.what());
                return false;
            }

            RebuildNextEntityID(loadedLevel);
            MapQueries::RebuildSectorRuntimeLinks(loadedLevel);

            // Prefab instances take whatever changed in their .prefab since the
            // level was saved, and preset sectors whatever changed in their
            // .sectorpreset.
            if (syncLinks) {
                Prefab::SyncAllInstances(loadedLevel);
                SectorPreset::SyncAll(loadedLevel);
            }

            outLevel = std::move(loadedLevel);
            return true;
        }
    }

    bool LoadLevelFromFile(const fs::path& levelFile, Level& outLevel, LevelExtraData* outExtraData,std::string* errorMessage) {
        json levelData;
        if (!ReadBsonFile(levelFile, "level", levelData, errorMessage)) return false;

        // Always the file's name: that's what identifies a level, and the saved
        // one is out of date once the file is copied or renamed.
        return ReadLevelData(levelData, CleanLevelName(levelFile.stem().string()), levelFile.string(), outLevel,
                             outExtraData, errorMessage, true);
    }

    bool LoadRenderSettingsFromFile(const fs::path& levelFile, RendererSettings& outRendererSettings, SkySettings& outSky,
                                    std::string* errorMessage) {
        json levelData;
        if (!ReadBsonFile(levelFile, "level", levelData, errorMessage)) return false;

        Level settingsOnly;
        try {
            LoadLevelStats(levelData, settingsOnly);
        }
        catch (const std::exception& e) {
            SetError(errorMessage, "Could not read the settings in " + levelFile.string() + ": " + e.what());
            return false;
        }

        outRendererSettings = std::move(settingsOnly.rendererSettings);
        outSky = std::move(settingsOnly.sky);
        return true;
    }

    bool LevelFromJson(const json& levelData, Level& outLevel, std::string* errorMessage) {
        return ReadLevelData(levelData, levelData.value("name", std::string()), "a saved game", outLevel, nullptr,
                             errorMessage, false);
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

    namespace {
        json BuildLevelData(const Level& level, const LevelExtraData* extraData) {
            json levelData;

            levelData[FORMAT_VERSION_KEY] = FORMAT_VERSION;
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
            return levelData;
        }
    }

    json LevelToJson(const Level& level) {
        return BuildLevelData(level, nullptr);
    }

    bool SaveLevelToFile(const fs::path& levelFile, const Level& level, const LevelExtraData* extraData, std::string* errorMessage) {
        return WriteBsonFile(levelFile, "level", BuildLevelData(level, extraData), errorMessage);
    }

    json EntitiesToJson(const Level& level, const std::vector<ID>& entityIDs) {
        std::vector<const Entity*> entities;
        for (const ID entityID : entityIDs)
            if (const Entity* entity = level.GetEntity(entityID)) entities.push_back(entity);

        json data;
        data[FORMAT_VERSION_KEY] = FORMAT_VERSION;
        SaveEntities(data, entities);
        SaveComponents(data, level, entities);
        return data;
    }

    bool EntitiesFromJson(const json& data, Level& outLevel, std::string* errorMessage) {
        const std::size_t firstNewEntity = outLevel.entities.size();

        try {
            LoadEntities(data, outLevel);
            LoadComponents(data, outLevel);

            // BACKWARD COMPATIBILITY (remove in 3.0.0): see EntityScaleUpgrade.hpp.
            if (data.value(FORMAT_VERSION_KEY, 1) < 2) EntityScaleUpgrade::Apply(outLevel, firstNewEntity);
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

        if (loaded.entities.empty()) {
            SetError(errorMessage, "A prefab must hold an entity: " + prefabFile.string());
            return false;
        }

        // The first entity is the prefab's top one: never itself an instance
        // of another prefab, nor anyone's child. The others are under it.
        const ID rootID = loaded.entities.front().id;
        loaded.entities.front().prefabLink = {};
        loaded.entities.front().parentID = INVALID_ID;

        std::vector<ID> outside;
        for (const Entity& entity : loaded.entities)
            if (!loaded.IsEntityAncestor(rootID, entity.id) ||
                loaded.ui_transforms.Has(entity.id) != loaded.ui_transforms.Has(rootID)) outside.push_back(entity.id);

        if (!outside.empty()) {
            spdlog::warn("Prefab {} held {} entities that aren't under its top one; they were left out", prefabFile.string(), outside.size());
            for (const ID id : outside) loaded.DestroyEntity(id);
        }

        // So a deleted child's ID isn't given to another one, which instances
        // in levels that aren't open would take for the old one.
        loaded.nextEntityID = std::max(loaded.nextEntityID, data.value("nextEntityID", ID{0}));

        outPrefab = std::move(loaded);
        return true;
    }

    bool SavePrefabToFile(const fs::path& prefabFile, const Level& prefab, std::string* errorMessage) {
        if (prefab.entities.empty()) {
            SetError(errorMessage, "A prefab must hold an entity: " + prefabFile.string());
            return false;
        }

        const std::vector<ID> ids = prefab.WithEntityDescendants({prefab.entities.front().id});
        json data = EntitiesToJson(prefab, ids);

        // Only when it says something, so a prefab without children stays the same.
        if (ids.size() > 1 || prefab.nextEntityID > *std::ranges::max_element(ids) + 1) data["nextEntityID"] = prefab.nextEntityID;
        return WriteBsonFile(prefabFile, "prefab", data, errorMessage);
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
            {SECTOR_PRESET_SCRIPTS, "scripts"},
            {SECTOR_PRESET_SECRET_WALLS, "secretWalls"}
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
