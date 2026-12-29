// Headers/Objects/Types.hpp

#ifndef TILKY_ENGINE_TYPES_HPP
#define TILKY_ENGINE_TYPES_HPP

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using ID = uint32_t;
using LevelID = ID;
using UIElementID = ID;

using TagId = uint16_t;
constexpr TagId NO_TAG = std::numeric_limits<TagId>::max(); // a tag field set to nothing
using EventId = TagId;
using DispatchId = EventId;
using EventVariableID = ID;

constexpr ID INVALID_ID = std::numeric_limits<ID>::max();

// Set on the IDs of project-wide event variables (GlobalEventVariables),
// clear on a level's own (WorldSettings). Both count up from 1, so the bit is
// what tells a condition which table to read.
constexpr EventVariableID GLOBAL_EVENT_VARIABLE_BIT = EventVariableID{1} << 31;

// Object State (walls, linedefs, floors, entities) is an int32. Values from
// files, Lua and Set Variable are clamped into its range.
using ObjectState = int32_t;

[[nodiscard]] constexpr ObjectState ClampObjectState(const int64_t value) noexcept {
    constexpr int64_t lowest = std::numeric_limits<ObjectState>::min();
    constexpr int64_t highest = std::numeric_limits<ObjectState>::max();
    return static_cast<ObjectState>(value < lowest ? lowest : value > highest ? highest : value);
}

[[nodiscard]] constexpr bool IsGlobalEventVariable(const EventVariableID id) noexcept {
    return (id & GLOBAL_EVENT_VARIABLE_BIT) != 0;
}

// Two reserved variable IDs, at the top of the level range (level IDs stop
// below them), that mean an object's own state instead of a variable:
// Object State is the event's or dispatch's own object (wall, linedef,
// floor, entity), Instigator State the entity that started it. Saved as
// these numbers, so never change them.
constexpr EventVariableID OBJECT_STATE_VARIABLE = GLOBAL_EVENT_VARIABLE_BIT - 1;
constexpr EventVariableID INSTIGATOR_STATE_VARIABLE = GLOBAL_EVENT_VARIABLE_BIT - 2;
constexpr EventVariableID FIRST_RESERVED_EVENT_VARIABLE = INSTIGATOR_STATE_VARIABLE;

[[nodiscard]] constexpr bool IsStateVariable(const EventVariableID id) noexcept {
    return id == OBJECT_STATE_VARIABLE || id == INSTIGATOR_STATE_VARIABLE;
}
constexpr ID INVALID_ENTITY_ID = INVALID_ID;

// Counts the level switches of the running game (Game.LoadLevel, the Load
// Level dispatch). Script handles (Entity, components, Wall, Sector...)
// remember the count they were made at, so one kept from an earlier level
// never reaches something of this level that happens to have the same ID:
// see Entity::sinceEpoch and Level::geometryEpoch.
namespace LevelEpoch {
    inline std::uint32_t current = 0;
}

using ScriptInstanceID = std::uint64_t;
constexpr ScriptInstanceID INVALID_SCRIPT_INSTANCE_ID = 0;

// Identifies one component among all components of its type in a level
// (see ComponentStorage). Saved with the level.
using ComponentInstanceID = std::uint64_t;
constexpr ComponentInstanceID INVALID_COMPONENT_INSTANCE_ID = 0;

// Ties one of a prefab instance's components to the component in the
// .prefab it came from. instanceID/prefabInstanceID are ComponentInstanceIDs,
// or ScriptInstanceIDs for scripts (componentType == CMP_SCRIPT).
struct PrefabComponentLink {
    int componentType = -1;
    std::uint64_t instanceID = 0;
    std::uint64_t prefabInstanceID = 0;

    friend bool operator==(const PrefabComponentLink&, const PrefabComponentLink&) = default;
};

// A prefab component the instance doesn't have (it was removed on the instance).
struct PrefabRemovedComponent {
    int componentType = -1;
    std::uint64_t prefabInstanceID = 0;

    friend bool operator==(const PrefabRemovedComponent&, const PrefabRemovedComponent&) = default;
};

// Ties one of a prefab instance's children to the prefab's child it came
// from. Kept by the instance's top entity. One whose entity is no longer part
// of the instance is a child the instance removed.
struct PrefabEntityLink {
    ID entityID = INVALID_ID;
    ID prefabEntityID = INVALID_ID;

    friend bool operator==(const PrefabEntityLink&, const PrefabEntityLink&) = default;
};

// Set on an entity placed from a .prefab (see Prefab.hpp), and on each of the
// prefab's children placed with it. Everything not listed in `overrides`, and
// every linked component, follows the prefab. Components without a link were
// added on the instance.
struct PrefabLink {
    std::string prefab; // asset reference, e.g. "Prefabs/Goblin.prefab"; empty = not an instance
    std::vector<PrefabComponentLink> components;
    std::vector<PrefabRemovedComponent> removed;
    // Field paths whose value differs from the prefab - see Prefab.hpp.
    std::vector<std::string> overrides;

    // On the instance's top entity: every prefab child it has or had.
    std::vector<PrefabEntityLink> entities;
    // On a child: the instance's top entity, and which of the prefab's
    // entities this one is.
    ID rootID = INVALID_ID;
    ID prefabEntityID = INVALID_ID;

    [[nodiscard]] bool IsInstance() const { return !prefab.empty(); }
    [[nodiscard]] bool IsChild() const { return prefabEntityID != INVALID_ID; }
};

#endif // TILKY_ENGINE_TYPES_HPP