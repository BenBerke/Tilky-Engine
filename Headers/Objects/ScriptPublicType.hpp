//
// Created by berke on 6/23/2026.
//

#ifndef TILKY_ENGINE_SCRIPTPUBLICTYPE_HPP
#define TILKY_ENGINE_SCRIPTPUBLICTYPE_HPP

#include <cstdint>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

#include "Types.hpp"
#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Math/Vector/Vector4.hpp"

// Every type a serialized script field can have. Primitive/math types store
// their value directly in ScriptValue below; the reference kinds store only
// a stable ID or path (never a name, never a pointer) so they survive
// renames and (for Entity/Component/Behaviour/Wall/Sector) resolve safely to
// nil once their target no longer exists. See EntityRefValue/
// ComponentRefValue/BehaviourRefValue/AssetRefValue/WallRefValue/
// SectorRefValue.
enum class ScriptValueType : std::uint8_t {
    Int,
    Float,
    Bool,
    String,
    Vector2,
    Vector3,
    Vector4,
    Enum,       // stored as int; see ScriptPublicField::enumOptions for the name<->value table
    Entity, // -> EntityRefValue
    Component,  // -> ComponentRefValue
    Behaviour,  // -> BehaviourRefValue (another script attached somewhere in the level)
    Asset,      // -> AssetRefValue (a path-based asset reference, e.g. a texture)
    Wall,       // -> WallRefValue
    Sector,     // -> SectorRefValue
    List,       // -> ScriptListValue, `number[]`
    Dictionary  // -> ScriptDictionaryValue, `Dictionary<string, number>`
};

// A serialized reference to an Entity, by stable ID only - or to a prefab,
// by its asset reference ("Prefabs/Goblin.prefab"), when `prefab` is set.
// Resolves to an Entity in Lua, or nil if entityId no longer exists. A
// prefab resolves to a copy of the prefab's entity that isn't in the level
// (see Prefab::GetScriptCopy); Game.CreateEntity(it) spawns an instance.
struct EntityRefValue {
    ID entityId = INVALID_ID;
    std::string prefab;

    friend bool operator==(const EntityRefValue&, const EntityRefValue&) = default;
};

// A serialized reference to one engine component on one entity. componentType
// is a ComponentType (Components.hpp) value, stored as int here to avoid a
// circular include - Components.hpp already includes this header for
// ScriptValue itself. instanceId picks which of the entity's components of
// that type (ComponentInstanceID; unused for Transform, which is one per entity).
struct ComponentRefValue {
    ID entityId = INVALID_ID;
    int componentType = -1;
    ComponentInstanceID instanceId = INVALID_COMPONENT_INSTANCE_ID;

    friend bool operator==(const ComponentRefValue&, const ComponentRefValue&) = default;
};

// A serialized reference to one specific Behaviour (script) instance attached
// to one entity. instanceId is the ComponentScript's globally-unique
// ScriptInstanceID - never a filename - so it stays unambiguous even when the
// target entity has several scripts, including duplicates of the same script.
struct BehaviourRefValue {
    ID entityId = INVALID_ID;
    ScriptInstanceID instanceId = INVALID_SCRIPT_INSTANCE_ID;

    friend bool operator==(const BehaviourRefValue&, const BehaviourRefValue&) = default;
};

// A serialized reference to a non-component asset (currently just textures -
// see AssetKind in AssetBrowser.hpp). Stores the same kind-appropriate
// reference string AssetBrowser::ToAssetReference() already produces
// (relative path, extension rules depending on kind), so it round-trips
// through the exact same rename-propagation path textures/sounds/scripts
// already use.
struct AssetRefValue {
    std::string path;

    friend bool operator==(const AssetRefValue&, const AssetRefValue&) = default;
};

// A serialized reference to a Wall, by stable ID only.
// Resolves to a Wall in Lua, or nil if wallId no longer exists.
struct WallRefValue {
    ID wallId = INVALID_ID;

    friend bool operator==(const WallRefValue&, const WallRefValue&) = default;
};

// A serialized reference to a Sector, by stable ID only.
// Resolves to a Sector in Lua, or nil if sectorId no longer exists.
struct SectorRefValue {
    ID sectorId = INVALID_ID;

    friend bool operator==(const SectorRefValue&, const SectorRefValue&) = default;
};

struct ScriptListItem;
struct ScriptDictionaryEntry;

// The values of a `Type[]` field, in order. Lists and dictionaries can hold
// each other to any depth; ForEachScriptValue below reaches everything inside.
struct ScriptListValue {
    std::vector<ScriptListItem> items;

    friend bool operator==(const ScriptListValue& a, const ScriptListValue& b);
};

// The entries of a `Dictionary<Key, Value>` field, in the order the Inspector
// shows them. A key is a string or an int (enum and Key too). While one is
// being typed two entries can have the same key: scripts get the first.
struct ScriptDictionaryValue {
    std::vector<ScriptDictionaryEntry> entries;

    friend bool operator==(const ScriptDictionaryValue& a, const ScriptDictionaryValue& b);
};

using ScriptValue = std::variant<
    int,
    float,
    bool,
    std::string,
    Vector2,
    Vector3,
    Vector4,
    EntityRefValue,
    ComponentRefValue,
    BehaviourRefValue,
    AssetRefValue,
    WallRefValue,
    SectorRefValue,
    ScriptListValue,
    ScriptDictionaryValue
>;

struct ScriptListItem {
    ScriptValue value;

    friend bool operator==(const ScriptListItem&, const ScriptListItem&) = default;
};

struct ScriptDictionaryEntry {
    ScriptValue key;
    ScriptValue value;

    friend bool operator==(const ScriptDictionaryEntry&, const ScriptDictionaryEntry&) = default;
};

inline bool operator==(const ScriptListValue& a, const ScriptListValue& b) { return a.items == b.items; }
inline bool operator==(const ScriptDictionaryValue& a, const ScriptDictionaryValue& b) { return a.entries == b.entries; }

// Calls visit(value) for `value`, or for everything in it if it's a list or a
// dictionary (keys too). What follows references or asset paths goes through
// this, so it also finds the ones inside lists.
template<typename Value, typename Visit>
    requires std::is_same_v<std::remove_const_t<Value>, ScriptValue>
void ForEachScriptValue(Value& value, Visit&& visit) {
    if (auto* list = std::get_if<ScriptListValue>(&value)) {
        for (auto& item : list->items) ForEachScriptValue(item.value, visit);
    }
    else if (auto* dictionary = std::get_if<ScriptDictionaryValue>(&value)) {
        for (auto& entry : dictionary->entries) {
            ForEachScriptValue(entry.key, visit);
            ForEachScriptValue(entry.value, visit);
        }
    }
    else visit(value);
}

// Which kind of file an Asset-typed field accepts: `public Texture t` or
// `public FlipbookAsset f`. Picks the Inspector's drag-drop kind; the stored
// value is an AssetRefValue path either way.
enum class ScriptAssetKind : std::uint8_t {
    Texture,
    Flipbook,
    Shader // a post or vertex shader (.glsl), for Renderer.AddPostShader / SetVertexShader
};

// One named option of an Enum-typed field, e.g. `enum(Idle,Walk,Run)` parses
// to {{"Idle",0},{"Walk",1},{"Run",2}}. The underlying ScriptValue is always
// a plain int (the option's value).
struct ScriptEnumOption {
    std::string name;
    int value = 0;
};

// What a field holds, or the items of a list or dictionary.
struct ScriptFieldType {
    ScriptValueType type = ScriptValueType::Float;

    // As written, for a type that isn't a list or dictionary: "number", "Key".
    std::string typeName;

    // Only meaningful when type == Enum. Ordered name<->value table parsed
    // from the field's `enum(...)` type.
    std::vector<ScriptEnumOption> enumOptions;

    // Only meaningful when type == Component. Which ComponentType
    // (Components.hpp) the field accepts, e.g. CMP_RIGIDBODY for a field
    // declared `public Rigidbody body`. -1 if unresolved/invalid.
    int componentType = -1;

    // Only meaningful when type == Asset.
    ScriptAssetKind assetKind = ScriptAssetKind::Texture;

    // List: the items' type. Dictionary: the keys' type, then the values'.
    std::vector<ScriptFieldType> arguments;
};

// The value a new field or list item of the type starts with.
[[nodiscard]] inline ScriptValue EmptyScriptValue(const ScriptFieldType& type) {
    switch (type.type) {
        case ScriptValueType::Int:        return 0;
        case ScriptValueType::Float:      return 0.0f;
        case ScriptValueType::Bool:       return false;
        case ScriptValueType::String:     return std::string{};
        case ScriptValueType::Vector2:    return Vector2{0.0f, 0.0f};
        case ScriptValueType::Vector3:    return Vector3{0.0f, 0.0f, 0.0f};
        case ScriptValueType::Vector4:    return Vector4{0.0f, 0.0f, 0.0f, 0.0f};
        case ScriptValueType::Enum:       return type.enumOptions.empty() ? 0 : type.enumOptions.front().value;
        case ScriptValueType::Entity:     return EntityRefValue{};
        case ScriptValueType::Component:  return ComponentRefValue{};
        case ScriptValueType::Behaviour:  return BehaviourRefValue{};
        case ScriptValueType::Asset:      return AssetRefValue{};
        case ScriptValueType::Wall:       return WallRefValue{};
        case ScriptValueType::Sector:     return SectorRefValue{};
        case ScriptValueType::List:       return ScriptListValue{};
        case ScriptValueType::Dictionary: return ScriptDictionaryValue{};
    }
    return 0;
}

// Whether the type is, or holds, something only the Inspector can pick: an
// Entity, a Texture... A script can't write one as a starting value.
[[nodiscard]] inline bool HoldsScriptReferences(const ScriptFieldType& type) {
    switch (type.type) {
        case ScriptValueType::Entity:
        case ScriptValueType::Component:
        case ScriptValueType::Behaviour:
        case ScriptValueType::Asset:
        case ScriptValueType::Wall:
        case ScriptValueType::Sector: return true;
        default: break;
    }
    for (const ScriptFieldType& argument : type.arguments) if (HoldsScriptReferences(argument)) return true;
    return false;
}

// Whether the value is of the type, with everything in it.
[[nodiscard]] inline bool ScriptValueFits(const ScriptValue& value, const ScriptFieldType& type) {
    if (value.index() != EmptyScriptValue(type).index()) return false;

    if (const auto* list = std::get_if<ScriptListValue>(&value)) {
        if (type.arguments.size() != 1) return false;
        for (const ScriptListItem& item : list->items)
            if (!ScriptValueFits(item.value, type.arguments[0])) return false;
    }
    if (const auto* dictionary = std::get_if<ScriptDictionaryValue>(&value)) {
        if (type.arguments.size() != 2) return false;
        for (const ScriptDictionaryEntry& entry : dictionary->entries)
            if (!ScriptValueFits(entry.key, type.arguments[0]) || !ScriptValueFits(entry.value, type.arguments[1])) return false;
    }
    return true;
}

// One field of a script's schema, from its `public <Type> <name> = <value>`
// declarations (see LuaScriptCompiler) - never by executing the script. This is intentionally plain data: the editor inspector, the
// serializer, and the future LuaLS stub generator all read the same struct.
struct ScriptPublicField : ScriptFieldType {
    std::string name;
    ScriptValue defaultValue;
    std::string displayName;
    std::string tooltip; // from the @tooltip lines above it. The editor's only: exported games don't have it

    // Declared `expose` instead of `public`: shown in the Inspector, but other
    // scripts can't read or write it through a Behaviour reference.
    bool isPrivate = false;
};

// The owner-agnostic, serialized half of one attached script: which script
// file, whether it is enabled, and its inspector-edited public values. Both
// kinds of script owner build on it - ComponentScript (Components.hpp) adds
// an entity ownerID, and Sector::scripts (Sector.hpp) stores it as-is, keyed
// by the owning sector's stable ID. Sharing the struct is what lets the
// runtime (LuaSystem.cpp), the serializer and the inspector treat entity
// and sector scripts through one implementation.
struct ScriptAttachmentData {
    // Unique among the scripts of one owner (globally unique for entities,
    // see ScriptComponentStorage; unique per sector for sector scripts).
    ScriptInstanceID instanceID = INVALID_SCRIPT_INSTANCE_ID;

    std::string fileName;
    bool enabled = true;

    // Serialized separately for each attached script.
    std::unordered_map<std::string, ScriptValue> publicValues;

    std::uint64_t schemaHash = 0;
};

#endif //TILKY_ENGINE_SCRIPTPUBLICTYPE_HPP
