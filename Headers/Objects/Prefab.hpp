#ifndef TILKY_ENGINE_PREFAB_HPP
#define TILKY_ENGINE_PREFAB_HPP

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Headers/Objects/Level.hpp"

// Prefabs: an entity with everything under it, saved on its own in a .prefab
// file (level.bson's layout, cut to those entities - see
// LevelSerialization::SavePrefabToFile). In memory a prefab is a Level holding
// exactly those, the top one first.
//
// An entity placed from a prefab is a normal entity that also carries a
// PrefabLink (Entity::prefabLink): which .prefab it came from, which of its
// components came from which prefab component, the prefab components it
// removed, and the fields it overrides. So does each child placed with it,
// and the top one lists which child came from which prefab child. Everything
// else follows the prefab: SyncInstance copies the prefab's current values
// over every field that isn't overridden. A field counts as overridden
// whenever its value differs from the prefab's (RefreshOverrides), so setting
// it back to the prefab's value clears it. The top entity's name and its
// position and rotation (Transform, or UITransform for UI entities) are always
// the instance's own. A child's follow the prefab, its place counted from its
// parent. Entities put under an instance by hand are added children, like
// added components.
//
// A prefab can contain instances of other prefabs, and those follow their own
// .prefab. An instance in a level only links to the outermost one: the inner
// one's changes reach it through that one, which is brought up to date first.
//
// Override paths: "entity/enabled" (with the name, on a child), "entity/tags",
// "entity/events", "entity/dispatches" (each list as a whole),
// "entity/persistent", "entity/persistenceKey", "entity/parent" (children), and
// "<components key>/<prefab instance ID>/<field>" using level.bson's keys,
// e.g. "sprites/2/color". A script's public fields are one level deeper:
// "scripts/3/publicValues/speed".
//
// Functions that sync, revert or apply can add and remove entities: pointers
// and references to entities, their `instance` argument included, may be
// invalid after them.
namespace Prefab {
    inline constexpr std::string_view kExtension = ".prefab";

    // The loaded prefab for an asset reference (Assets-relative path with
    // extension, e.g. "Prefabs/Goblin.prefab"), cached. nullptr if the file
    // is missing or broken (logged once until invalidated).
    const Level* Get(const std::string& reference);

    // Replaces the cached copy (the editor saved the file) and brings every
    // instance in `level` and the other open levels up to date, and the
    // prefabs it's inside of: their overrides are worked out against the old
    // version, then everything else takes the new one.
    void Replace(const std::string& reference, const Level& newPrefab, Level& level);

    // Whether prefab `reference` is `other` or has it inside. Putting an
    // instance of `reference` into `other` would then make `other` contain itself.
    bool Uses(const std::string& reference, const std::string& other);

    // For the editor: every other level Replace brings up to date (the open
    // level, prefabs being edited), and what to do once it has.
    void SetOpenLevels(std::function<std::vector<Level*>()> levels, std::function<void(const std::string& reference)> synced);

    // A copy of the prefab for scripts (an Entity field holding a prefab
    // gives its entity): changing it never touches the file or the cached
    // prefab, only what Game.CreateEntity(it) spawns. Kept until
    // ClearScriptCopies (each play session starts fresh). nullptr if the
    // prefab can't be loaded.
    Level* GetScriptCopy(const std::string& reference);
    // The prefab a script copy is of, or "" when `level` isn't one.
    std::string ScriptCopyReference(const Level* level);
    void ClearScriptCopies();

    // The .prefab moved or was renamed: the prefab files that name it (one
    // inside them, a script field, a dispatch) follow.
    void RenameReferenceInProject(const std::string& oldReference, const std::string& newReference);

    // Forgets one prefab (and those it's inside of), or all, so the next Get
    // reloads the file.
    void Invalidate(const std::string& reference);
    void Clear();

    // The prefab's top entity.
    const Entity& RootOf(const Level& prefab);

    // A new prefab file's contents: an entity named after the file with just
    // a Transform (or a UITransform for a UI prefab).
    Level MakeEmpty(const std::string& name, bool uiEntity);

    // Copies the prefab's entities into `level` as new ones, components in
    // the prefab's order, references among them pointed at the copies. With
    // `reference` non-empty the copy is a linked instance of that prefab.
    // Returns the new top entity's ID. The children follow it when it's placed
    // (Level::UpdateEntityParenting, or at once: PlaceEntityDescendants).
    ID Instantiate(Level& level, const Level& prefab, const std::string& reference);

    // Same, loading the prefab by reference. INVALID_ID if it can't be loaded.
    ID Instantiate(Level& level, const std::string& reference);

    // Saves a copy of the level entity and everything under it as a new prefab at `reference`
    // (relative to Assets, with extension; an existing file is overwritten),
    // at the origin, and makes the entity a linked instance of it.
    bool CreateFromEntity(Level& level, ID entityID, const std::string& reference, std::string* errorMessage = nullptr);

    // Re-works out instance.prefabLink's overrides and removed components by
    // comparing the instance with `prefab`, the version it follows. `instance`
    // is any entity of it; so is SyncInstance's.
    void RefreshOverrides(Level& level, Entity& instance, const Level& prefab);

    // Copies `prefab`'s values over every field of `instance` that isn't
    // overridden, removes components whose prefab component is gone, and
    // adds prefab components the instance doesn't have (unless it removed
    // them). The same for children.
    void SyncInstance(Level& level, Entity& instance, const Level& prefab);

    // Every instance in the level: SyncInstance with its prefab's current
    // file. Called after a level loads. Instances whose prefab can't be
    // loaded keep their saved data.
    void SyncAllInstances(Level& level);

    // Every instance in the level: RefreshOverrides. Called before a save so
    // the saved override lists are current.
    void RefreshAllOverrides(Level& level);

    // Entities that say they are part of an instance but no longer are (a
    // copy of one child, one moved out from under it) are taken out of it. One
    // from a prefab inside the prefab becomes an instance of that. Sync and
    // Refresh do this for the whole level.
    void CleanLinks(Level& level);
    void CleanLinks(Level& level, const std::vector<ID>& entityIDs);

    // After an instance and its children were copied (original -> copy): what
    // the copies point at among the originals becomes the copies, as in a
    // newly placed instance.
    void PointCopiesAtEachOther(Level& level, const std::unordered_map<ID, ID>& copies);

    // Whether the entity follows a prefab: an instance's top entity, or a
    // child that came with it.
    bool IsLinked(const Level& level, const Entity& entity);
    // The top entity of the instance it's part of, or INVALID_ID.
    ID InstanceOf(const Level& level, const Entity& entity);
    // The top entity of the instance it was put under by hand, or INVALID_ID.
    ID AddedTo(const Level& level, const Entity& entity);

    // Turns the whole instance back into plain entities. Instances of prefabs
    // inside the prefab stay linked to those.
    void Unpack(Level& level, Entity& instance);

    // Sets one overridden field back to the prefab's value.
    void RevertOverride(Level& level, Entity& instance, const std::string& path);

    // Removes every override, added component and removed component. On the
    // top entity: of the whole instance, with added and removed children. On a
    // child: only its own.
    void RevertAll(Level& level, Entity& instance);

    // ── For the inspector ────────────────────────────────────────────────
    // `componentType` is a CMP_* value, `instanceID` the instance's component
    // (a ScriptInstanceID for scripts).

    // The level.bson key of a component type ("sprites"), or "" if unknown.
    const char* ComponentKey(int componentType);

    // The prefab component one of the instance's components came from, or 0
    // when the instance added it.
    std::uint64_t PrefabInstanceIDOf(const Entity& instance, int componentType, std::uint64_t instanceID);

    // The fields of one linked component that differ from the prefab, as
    // the part of the override path after "<key>/<id>/" ("color",
    // "publicValues/speed"). Empty for added components.
    std::vector<std::string> ComponentOverrides(const Level& level, const Entity& instance, int componentType, std::uint64_t instanceID);

    // "enabled", "tags", "events" and the other "entity/" fields that differ from the prefab.
    std::vector<std::string> EntityOverrides(const Level& level, const Entity& instance);

    // Prefab children the instance removed (given its top entity). Those
    // under a removed one come back with it and aren't listed.
    struct RemovedEntity {
        ID prefabEntityID = INVALID_ID;
        std::string name;
    };
    std::vector<RemovedEntity> RemovedEntities(const Level& level, const Entity& instance);
    void RestoreEntity(Level& level, Entity& instance, ID prefabEntityID);

    // Writes the instance's value of one overridden field into the .prefab
    // (saving the file), so it and every other instance follow it.
    bool ApplyOverride(Level& level, Entity& instance, const std::string& path, std::string* errorMessage = nullptr);

    // A linked component: all its overrides into the .prefab. An added one:
    // adds it to the .prefab.
    bool ApplyComponent(Level& level, Entity& instance, int componentType, std::uint64_t instanceID, std::string* errorMessage = nullptr);

    // A linked component: back to the prefab's values. An added one: removed.
    void RevertComponent(Level& level, Entity& instance, int componentType, std::uint64_t instanceID);

    // Brings back a prefab component the instance removed.
    void RestoreComponent(Level& level, Entity& instance, int componentType, std::uint64_t prefabInstanceID);

    // Puts an added child into the .prefab, with everything added under it.
    bool ApplyAddedEntity(Level& level, ID entityID, std::string* errorMessage = nullptr);

    // Every override, added and removed component into the .prefab. On the
    // top entity: the whole instance's, with added and removed children. On a
    // child: only its own.
    bool ApplyAll(Level& level, Entity& instance, std::string* errorMessage = nullptr);
}

#endif //TILKY_ENGINE_PREFAB_HPP
