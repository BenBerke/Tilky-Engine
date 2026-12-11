#ifndef TILKY_ENGINE_ENTITY_H
#define TILKY_ENGINE_ENTITY_H

#include <bitset>
#include <cstdint>
#include <string>
#include <vector>

#include "Components.hpp"
#include "Types.hpp"

#define MAX_COMPONENTS 128
using ComponentMask = std::bitset<MAX_COMPONENTS>;

struct Entity {
    std::string name;
    ID id = static_cast<ID>(-1);
    ID attachedLevelId = static_cast<ID>(-1);

    // TagRegistry IDs; names are looked up with TagRegistry::GetName.
    std::vector<uint16_t> tagIds;

    // Object State: a number of its own that events read and set
    // (Set Variable's Object State / Instigator State). Starts at 0.
    ObjectState state = 0;

    // Runtime only, not saved: the LevelEpoch the entity came into the
    // running level in. A script handle made before then can't mean it:
    // the handle is from an earlier level and this entity wasn't carried.
    std::uint32_t sinceEpoch = 0;

    // The entity's on/off settings, one bit each (EntityFlag).
    enum class EntityFlag : uint8_t {
        // Entity-level active state (Lua: Entity.enabled / Entity:SetEnabled()).
        // Distinct from any single component's own enabled flag (e.g. ComponentScript::enabled):
        // a disabled entity is out of the game - no scripts, drawing, physics,
        // rays, flipbooks, sounds or events - without touching each component's
        // own flag, so re-enabling it restores every component exactly as it was.
        // Components see it through their ownerEnabled copy; change it with
        // Level::SetEntityEnabled so they see it at once (a direct write is
        // picked up by Level::SyncEntityEnabledStates the next frame).
        ENABLED = 1u << 0,
        // Runtime only, not saved: the active state (ENABLED and every
        // parent enabled, Level::IsEntityActive) last copied to the components.
        APPLIED_ENABLED = 1u << 1,
        // Save Permanently: Object State changes made while playing are written
        // to disk and come back when the level starts again (ObjectStateSaves).
        SAVE_STATE = 1u << 2,
        // Persist Between Levels: Game.LoadLevel and the Load Level dispatch keep
        // the entity, with its running scripts, and add it to the next level.
        // When that level has an entity with the same non-empty persistenceKey,
        // that entity (the level copy) is merged into this one and removed: each
        // component whose takeFromLevelCopy is set takes the copy's values,
        // components only the copy has are added. See LevelTransfer.
        PERSISTENT = 1u << 3,
        // UI entities only: drawn before the post shaders (PostShaders.hpp)
        // with the world, so they get the effect too. Always under the UI
        // without it, whatever the Draw Order.
        AFFECTED_BY_POST_SHADERS = 1u << 4,
        // Draw Only To Mask: its sprite or model (or UI sprite) isn't painted,
        // it only writes its shaderMask, for a post shader to draw it from
        // what's behind it (a see-through fuzz). Nothing to see without one.
        MASK_ONLY = 1u << 5,
    };

    uint8_t flags = static_cast<uint8_t>(EntityFlag::ENABLED) | static_cast<uint8_t>(EntityFlag::APPLIED_ENABLED);

    // Shader Mask: 0-255 written for each of its pixels (sprite, model or UI
    // sprite) into the mask post shaders read with SurfaceMask(). 0 = none.
    uint8_t shaderMask = 0;

    void SetFlag(const EntityFlag flag, const bool on) {
        const auto bit = static_cast<uint8_t>(flag);
        flags = static_cast<uint8_t>(on ? flags | bit : flags & ~bit);
    }

    [[nodiscard]] bool HasFlag(const EntityFlag flag) const {
        return (flags & static_cast<uint8_t>(flag)) != 0;
    }

    std::vector<Event> events;
    std::vector<Dispatch> dispatches;

    ComponentMask componentsMask;

    // Which .prefab this entity is an instance of, if any.
    PrefabLink prefabLink;

    // Persist Between Levels (EntityFlag::PERSISTENT): the key that matches
    // this entity to its level copy in the next level.
    std::string persistenceKey;

    // Runtime only, not saved: the UI layout (UILayouts) this entity was
    // created from while playing, 0 for the level's own entities.
    std::uint64_t layoutID = 0;

    // Parenting (world entities only): the entity this one follows, or
    // INVALID_ID. Its Transform stays the world transform every system
    // reads; Level::UpdateEntityParenting moves it with the parent.
    // Change it with Level::SetEntityParent, which refuses cycles.
    ID parentID = static_cast<ID>(-1);

    // Not saved: where the entity sits relative to its parent, and the
    // parent's world transform that was measured against. `linkedParent`
    // differing from parentID means it hasn't been measured yet, and the
    // next update measures it from the two world transforms as they are.
    struct ParentLink {
        ID linkedParent = static_cast<ID>(-1);
        Vector3 localPosition = {0.0f, 0.0f, 0.0f};
        Quaternion localRotation = Quaternion::Identity();
        Vector3 localScale = {1.0f, 1.0f, 1.0f};
        Vector3 parentPosition = {0.0f, 0.0f, 0.0f};
        Quaternion parentRotation = Quaternion::Identity();
        Vector3 parentScale = {1.0f, 1.0f, 1.0f};
        // The entity's own world transform after the last update: a
        // difference means something else moved it since.
        Vector3 worldPosition = {0.0f, 0.0f, 0.0f};
        Quaternion worldRotation = Quaternion::Identity();
        Vector3 worldScale = {1.0f, 1.0f, 1.0f};
    };
    ParentLink parentLink;

    void Start();
    void Update();

    // An entity can have several components of a type (except Transform and
    // UITransform). GetComponent returns the first one; the order is the
    // inspector's.
    template<typename T>
    T* GetComponent();

    // All of this entity's components of type T, in order. Only valid until
    // the next component is added or removed.
    template<typename T>
    std::vector<T*> GetComponents();

    // The component with this instance ID, if this entity owns it.
    template<typename T>
    T* GetComponentInstance(ComponentInstanceID instanceID);

    // Adds a new component after the existing ones. Transform and UITransform
    // are one per entity: for those it returns the existing one.
    template<typename T>
    T* AddComponent();

    // Removes every component of type T. False if there was none.
    template<typename T>
    bool RemoveComponent();

    // Removes the one component with this instance ID, if this entity owns it.
    template<typename T>
    bool RemoveComponentInstance(ComponentInstanceID instanceID);

    template<typename T>
    bool HasComponent();

    ComponentScript& AddScript();

    ComponentScript* GetScript(ScriptInstanceID instanceID);

    std::vector<ComponentScript*> GetScripts();

    bool RemoveScript(ScriptInstanceID instanceID);

    bool RemoveAllScripts();
};

#endif