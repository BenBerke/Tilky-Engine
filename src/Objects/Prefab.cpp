#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Objects/Prefab.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/ComponentRegistry.hpp"
#include "Headers/Objects/EntityTransfer.hpp"
#include "Headers/Project/ProjectManager.hpp"

using json = nlohmann::json;

namespace {
    // ── Per-type access ───────────────────────────────────────────────────
    // What the sync code needs from each component type: its storage, its
    // level.bson key, and the fields that always belong to the instance.

    template<typename T> struct Traits;

#define TILKY_PREFAB_TRAITS(Type, Bit, StorageName, Key) \
    template<> struct Traits<Type> { \
        static constexpr int bit = Bit; \
        static constexpr const char* key = Key; \
        static auto& Storage(Level& level) { return level.StorageName; } \
        static const auto& Storage(const Level& level) { return level.StorageName; } \
    };

    TILKY_PREFAB_TRAITS(ComponentTransform, CMP_TRANSFORM, transforms, "transforms")
    TILKY_PREFAB_TRAITS(ComponentSprite, CMP_SPRITE, sprites, "sprites")
    TILKY_PREFAB_TRAITS(ComponentAudioSource, CMP_AUDIO_SOURCE, audioSources, "audioSources")
    TILKY_PREFAB_TRAITS(ComponentScript, CMP_SCRIPT, scripts, "scripts")
    TILKY_PREFAB_TRAITS(ComponentPlayerController, CMP_PLAYER_CONTROLLER, playerControllers, "playerControllers")
    TILKY_PREFAB_TRAITS(ComponentCamera, CMP_CAMERA, cameras, "cameras")
    TILKY_PREFAB_TRAITS(ComponentCollider, CMP_COLLIDER, colliders, "colliders")
    TILKY_PREFAB_TRAITS(ComponentRigidbody, CMP_RIGIDBODY, rigidbodies, "rigidbodies")
    TILKY_PREFAB_TRAITS(ComponentModel, CMP_MODEL, models, "models")
    TILKY_PREFAB_TRAITS(ComponentFlipbook, CMP_FLIPBOOK, flipbooks, "flipbooks")
    TILKY_PREFAB_TRAITS(ComponentPathfinder, CMP_PATHFINDER, pathfinders, "pathfinders")
    TILKY_PREFAB_TRAITS(ComponentMonsterAI, CMP_MONSTER_AI, monsterAIs, "monsterAIs")
    TILKY_PREFAB_TRAITS(ComponentParticleEmitter, CMP_PARTICLE_EMITTER, particleEmitters, "particleEmitters")
    TILKY_PREFAB_TRAITS(ComponentModelAnimation, CMP_MODEL_ANIMATION, modelAnimations, "modelAnimations")
    TILKY_PREFAB_TRAITS(ComponentLight, CMP_LIGHT, lights, "lights")
    TILKY_PREFAB_TRAITS(ComponentUITransform, CMP_UI_TRANSFORM, ui_transforms, "uiTransforms")
    TILKY_PREFAB_TRAITS(ComponentUISprite, CMP_UI_SPRITE, ui_sprites, "uiSprites")
    TILKY_PREFAB_TRAITS(ComponentUIText, CMP_UI_TEXT, ui_texts, "uiTexts")
    TILKY_PREFAB_TRAITS(ComponentUIButton, CMP_UI_BUTTON, ui_buttons, "uiButtons")
    TILKY_PREFAB_TRAITS(ComponentUIToggle, CMP_UI_TOGGLE, ui_toggles, "uiToggles")

#undef TILKY_PREFAB_TRAITS

    // Calls f(T{}) once per component type.
    template<typename F>
    void ForEachComponentType(F&& f) {
#define TILKY_PREFAB_VISIT(Type, Bit, Storage, LabelKey) f(static_cast<Type*>(nullptr));
        TILKY_COMPONENTS(TILKY_PREFAB_VISIT)
#undef TILKY_PREFAB_VISIT
    }

    // The fields that place the instance, so never follow the prefab. A child's
    // place counts from its parent, and does follow it.
    template<typename T>
    bool IsInstanceOwnedField(const std::string& field, const bool child) {
        if constexpr (std::is_same_v<T, ComponentTransform>)
            return field == "sectorIndex" || (!child && (field == "position" || field == "rotation"));
        else if constexpr (std::is_same_v<T, ComponentUITransform>)
            return !child && (field == "position" || field == "rotation");
        else return false;
    }

    template<typename T>
    std::uint64_t InstanceIDOf(const T& component) { return component.instanceID; }

    template<typename T>
    std::vector<std::uint64_t> InstancesOf(const Level& level, const ID owner) {
        std::vector<std::uint64_t> result;
        if constexpr (std::is_same_v<T, ComponentScript>) {
            for (const ComponentScript& script : level.scripts.components)
                if (script.ownerID == owner) result.push_back(script.instanceID);
        }
        else {
            for (const ComponentInstanceID id : Traits<T>::Storage(level).InstancesOf(owner)) result.push_back(id);
        }
        return result;
    }

    template<typename T>
    T* FindInstance(Level& level, const std::uint64_t instanceID) {
        if constexpr (std::is_same_v<T, ComponentScript>) return level.scripts.GetByID(instanceID);
        else return Traits<T>::Storage(level).GetInstance(instanceID);
    }

    template<typename T>
    const T* FindInstance(const Level& level, const std::uint64_t instanceID) {
        if constexpr (std::is_same_v<T, ComponentScript>) return level.scripts.GetByID(instanceID);
        else return Traits<T>::Storage(level).GetInstance(instanceID);
    }

    // Adds a copy of `data` to the entity, with a new instance ID. Returns the ID.
    template<typename T>
    std::uint64_t AddInstance(Level& level, Entity& entity, T data) {
        data.ownerID = entity.id;
        entity.componentsMask.set(Traits<T>::bit);

        if constexpr (std::is_same_v<T, ComponentScript>) {
            ComponentScript& script = level.scripts.Add(entity.id);
            const ScriptInstanceID id = script.instanceID;
            script = std::move(data);
            script.instanceID = id;
            return id;
        }
        else {
            data.instanceID = INVALID_COMPONENT_INSTANCE_ID;
            return Traits<T>::Storage(level).InsertLoaded(data).instanceID;
        }
    }

    template<typename T>
    void RemoveInstance(Level& level, Entity& entity, const std::uint64_t instanceID) {
        if constexpr (std::is_same_v<T, ComponentScript>) level.scripts.Remove(instanceID);
        else Traits<T>::Storage(level).RemoveInstance(instanceID);

        if (InstancesOf<T>(level, entity.id).empty()) entity.componentsMask.reset(Traits<T>::bit);
    }

    template<typename T>
    void MoveInstance(Level& level, const std::uint64_t instanceID, const size_t index) {
        Traits<T>::Storage(level).MoveOnOwner(instanceID, index);
    }

    // Writes `data`'s saved fields over an existing component. Its owner and
    // instance ID stay; collider type/active state go through the storage
    // so its active/inactive regions stay sorted.
    template<typename T>
    void AssignInstance(Level& level, const std::uint64_t instanceID, const T& data) {
        T* existing = FindInstance<T>(level, instanceID);
        if (existing == nullptr) return;

        T updated = data;
        updated.ownerID = existing->ownerID;
        updated.instanceID = existing->instanceID;
        if constexpr (requires { updated.ownerEnabled; }) updated.ownerEnabled = existing->ownerEnabled;

        if constexpr (std::is_same_v<T, ComponentCollider>) {
            updated.type = existing->type;
            updated.isActive = existing->isActive;
            *existing = updated;
            level.colliders.SetType(instanceID, data.type);
            level.colliders.SetActive(instanceID, data.isActive);
        }
        else *existing = std::move(updated);
    }

    // ── Reference remapping ──────────────────────────────────────────────
    // What's in a prefab can point at the rest of it (a Flipbook at its
    // Sprite, a script field or a dispatch at one of its entities). Between
    // the prefab and an instance those IDs differ; IdMap translates one
    // side's IDs to the other's.

    // Set on IDs of anything outside the prefab while the two are compared:
    // the level's entity 2 isn't the prefab's entity 2.
    constexpr ID OUTSIDE_ENTITY = ID{1} << 31;
    constexpr std::uint64_t OUTSIDE_COMPONENT = std::uint64_t{1} << 62;

    struct IdMap {
        // What to do with an ID that isn't listed.
        enum class Others {
            Keep,       // a copy still points at it (at no component, for one of its own)
            Mark,       // into the space both sides are compared in
            Unmark,     // and back out of it
            IntoPrefab  // kept, unless it would mean one of `target`'s own entities
        };

        std::unordered_map<ID, ID> entities;
        std::map<std::pair<int, std::uint64_t>, std::uint64_t> instances;
        Others others = Others::Keep;
        const Level* target = nullptr;

        [[nodiscard]] ID Entity(const ID from) const {
            if (from == INVALID_ID) return INVALID_ID;
            if (const auto it = entities.find(from); it != entities.end()) return it->second;

            switch (others) {
                case Others::Mark: return from | OUTSIDE_ENTITY;
                // Not marked: a prefab child the instance doesn't have.
                case Others::Unmark: return (from & OUTSIDE_ENTITY) != 0 ? from & ~OUTSIDE_ENTITY : INVALID_ID;
                case Others::IntoPrefab: return target != nullptr && target->GetEntity(from) != nullptr ? INVALID_ID : from;
                default: return from;
            }
        }

        [[nodiscard]] std::optional<std::uint64_t> Find(const int type, const std::uint64_t from) const {
            const auto it = instances.find({type, from});
            return it == instances.end() ? std::nullopt : std::optional(it->second);
        }

        // A component of a listed entity. 0 (none) when it has no counterpart.
        [[nodiscard]] std::uint64_t Component(const int type, const std::uint64_t from) const {
            return from == 0 ? 0 : Find(type, from).value_or(Unlisted(from));
        }

        [[nodiscard]] std::uint64_t Unlisted(const std::uint64_t from) const {
            if (others == Others::Mark) return from | OUTSIDE_COMPONENT;
            if (others == Others::Unmark && (from & OUTSIDE_COMPONENT) != 0) return from & ~OUTSIDE_COMPONENT;
            return 0;
        }
    };

    template<typename InstanceID>
    void RemapComponentRef(const int type, ID& owner, InstanceID& instance, const IdMap& map) {
        const bool listed = map.entities.contains(owner);
        owner = map.Entity(owner);
        if (listed) instance = map.Component(type, instance);
        else if (owner == INVALID_ID) instance = 0;
    }

    void RemapScriptValue(ScriptValue& value, const IdMap& map) {
        if (auto* entityRef = std::get_if<EntityRefValue>(&value)) entityRef->entityId = map.Entity(entityRef->entityId);
        else if (auto* componentRef = std::get_if<ComponentRefValue>(&value))
            RemapComponentRef(componentRef->componentType, componentRef->entityId, componentRef->instanceId, map);
        else if (auto* behaviourRef = std::get_if<BehaviourRefValue>(&value))
            RemapComponentRef(CMP_SCRIPT, behaviourRef->entityId, behaviourRef->instanceId, map);
    }

    template<typename T>
    void RemapRefs(T& component, const IdMap& map) {
        if constexpr (std::is_same_v<T, ComponentScript>) {
            for (auto& [name, value] : component.publicValues) RemapScriptValue(value, map);
        }
        else if constexpr (std::is_same_v<T, ComponentFlipbook>) {
            // A world entity's flipbook drives a Sprite, a UI entity's a UI Sprite.
            if (component.spriteInstanceID == 0) return;
            std::optional<std::uint64_t> mapped = map.Find(CMP_SPRITE, component.spriteInstanceID);
            if (!mapped) mapped = map.Find(CMP_UI_SPRITE, component.spriteInstanceID);
            component.spriteInstanceID = mapped.value_or(map.Unlisted(component.spriteInstanceID));
        }
        else if constexpr (std::is_same_v<T, ComponentModelAnimation>) {
            component.modelInstanceID = map.Component(CMP_MODEL, component.modelInstanceID);
        }
        else if constexpr (std::is_same_v<T, ComponentPathfinder>) {
            component.targetEntityID = map.Entity(component.targetEntityID);
        }
        else if constexpr (std::is_same_v<T, ComponentPlayerController>) {
            component.cameraEntityID = map.Entity(component.cameraEntityID);
        }
    }

    void RemapEvents(std::vector<Event>& events, std::vector<Dispatch>& dispatches, const IdMap& map) {
        EntityTransfer::ReferenceVisitor visitor;
        visitor.entity = [&map](ID& id) { id = map.Entity(id); };
        EntityTransfer::VisitEvents(events, dispatches, visitor);
    }

    // ── Instances ────────────────────────────────────────────────────────

    // Whether a child the instance's top entity lists is still part of it.
    // A copy of the child isn't (the list names the original), nor is one
    // that was moved out from under the top entity.
    bool IsMember(const Level& level, const Entity& root, const PrefabEntityLink& child) {
        const Entity* entity = level.GetEntity(child.entityID);
        return entity != nullptr && entity->prefabLink.rootID == root.id && entity->prefabLink.prefabEntityID == child.prefabEntityID &&
               entity->prefabLink.prefab == root.prefabLink.prefab && level.IsEntityAncestor(root.id, entity->id);
    }

    const PrefabEntityLink* FindChild(const PrefabLink& link, const ID prefabEntityID) {
        const auto it = std::ranges::find(link.entities, prefabEntityID, &PrefabEntityLink::prefabEntityID);
        return it != link.entities.end() ? &*it : nullptr;
    }

    // The instance `entity` is part of: its top entity, or null.
    const Entity* RootOfInstance(const Level& level, const Entity& entity) {
        if (!entity.prefabLink.IsInstance()) return nullptr;
        if (!entity.prefabLink.IsChild()) return &entity;

        const Entity* root = level.GetEntity(entity.prefabLink.rootID);
        if (root == nullptr || !root->prefabLink.IsInstance() || root->prefabLink.IsChild()) return nullptr;

        const PrefabEntityLink* child = FindChild(root->prefabLink, entity.prefabLink.prefabEntityID);
        return child != nullptr && child->entityID == entity.id && IsMember(level, *root, *child) ? root : nullptr;
    }

    // Prefab entity -> the instance's, top one first and parents before their
    // children. Only those it has.
    std::vector<PrefabEntityLink> MembersOf(const Level& level, const Entity& root, const Level& prefab) {
        const ID prefabRoot = Prefab::RootOf(prefab).id;
        std::vector<PrefabEntityLink> members{{root.id, prefabRoot}};
        if (root.prefabLink.entities.empty()) return members;

        for (const ID prefabID : prefab.GetEntityDescendants(prefabRoot))
            if (const PrefabEntityLink* child = FindChild(root.prefabLink, prefabID); child != nullptr && IsMember(level, root, *child))
                members.push_back(*child);
        return members;
    }

    // instance -> prefab (`toPrefab`) or prefab -> instance, from the links.
    IdMap MakeIdMap(const Level& level, const ID rootID, const Level& prefab, const bool toPrefab) {
        const Entity& root = *level.GetEntity(rootID);
        IdMap map;
        map.others = toPrefab ? IdMap::Others::Mark : IdMap::Others::Unmark;

        for (const PrefabEntityLink& member : MembersOf(level, root, prefab)) {
            if (toPrefab) map.entities[member.entityID] = member.prefabEntityID;
            else map.entities[member.prefabEntityID] = member.entityID;

            for (const PrefabComponentLink& link : level.GetEntity(member.entityID)->prefabLink.components) {
                if (toPrefab) map.instances[{link.componentType, link.instanceID}] = link.prefabInstanceID;
                else map.instances[{link.componentType, link.prefabInstanceID}] = link.instanceID;
            }
        }

        // What still points at a child that was deleted means that child, so
        // it isn't an override, and is right again once it's restored.
        for (const PrefabEntityLink& child : root.prefabLink.entities) {
            if (child.entityID == INVALID_ID || level.GetEntity(child.entityID) != nullptr) continue;
            if (toPrefab) map.entities.try_emplace(child.entityID, child.prefabEntityID);
            else map.entities.try_emplace(child.prefabEntityID, child.entityID);
        }
        return map;
    }

    // The prefab's own IDs, for comparing it with an instance.
    IdMap MakeSelfMap(const Level& prefab) {
        IdMap map;
        map.others = IdMap::Others::Mark;
        for (const Entity& entity : prefab.entities) map.entities[entity.id] = entity.id;
        ForEachComponentType([&]<typename T>(T*) {
            for (const T& component : Traits<T>::Storage(prefab).components)
                map.instances[{Traits<T>::bit, component.instanceID}] = component.instanceID;
        });
        return map;
    }

    // instance -> prefab, for values that are written into `edited`.
    IdMap MakeApplyMap(const Level& level, const ID rootID, const Level& edited) {
        IdMap map = MakeIdMap(level, rootID, edited, true);
        map.others = IdMap::Others::IntoPrefab;
        map.target = &edited;
        return map;
    }

    void SetLocal(ComponentTransform& transform, const Level::LocalTransform& local) {
        transform.position = local.position;
        transform.rotation = local.rotation;
        transform.scale = local.scale;
    }

    Level::LocalTransform LocalIn(const ComponentTransform& transform) {
        return {transform.position, transform.rotation, transform.scale};
    }

    // Working out a place relative to the parent and back doesn't give the
    // same numbers, further off the further from the origin: those that are
    // as good as `other`'s become them. `world`: where the entity stands.
    void SnapLocal(ComponentTransform& local, const ComponentTransform& other, const ComponentTransform& world, const Vector3& parentScale) {
        const float furthest = std::max({std::abs(world.position.x), std::abs(world.position.y), std::abs(world.position.z)});
        const auto near = [](const float a, const float b, const float tolerance) { return std::abs(a - b) <= tolerance; };
        const auto positionTolerance = [&](const float scale) { return std::max(0.002f, furthest * 2e-6f) / std::max(std::abs(scale), 1e-3f); };

        // Height Mode moves it up and down by itself.
        const bool ownHeight = local.heightMode == HeightMode::FREE;
        if (near(local.position.x, other.position.x, positionTolerance(parentScale.x)) &&
            (!ownHeight || near(local.position.y, other.position.y, positionTolerance(parentScale.y))) &&
            near(local.position.z, other.position.z, positionTolerance(parentScale.z))) local.position = other.position;

        const Quaternion& a = local.rotation;
        const Quaternion& b = other.rotation;
        const float dot = std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
        // q and -q are the same rotation.
        if (1.0f - dot < 1e-6f) local.rotation = other.rotation;

        const auto scaleTolerance = [](const float scale) { return std::max(1e-5f, std::abs(scale) * 1e-4f); };
        if (near(local.scale.x, other.scale.x, scaleTolerance(other.scale.x)) &&
            near(local.scale.y, other.scale.y, scaleTolerance(other.scale.y)) &&
            near(local.scale.z, other.scale.z, scaleTolerance(other.scale.z))) local.scale = other.scale;
    }

    // One component as it is compared: a child's Transform counts from its
    // parent (a UI Transform always does).
    template<typename T>
    T Comparable(const Level& level, const ID entityID, const bool child, const T& component) {
        T result = component;
        if constexpr (std::is_same_v<T, ComponentTransform>)
            if (child) SetLocal(result, level.GetEntityLocalTransform(entityID));
        return result;
    }

    // The same for an instance's, next to the prefab's one it follows.
    template<typename T>
    T Comparable(const Level& level, const ID entityID, const bool child, const T& component, const T& prefabComponent) {
        T result = Comparable(level, entityID, child, component);
        if constexpr (std::is_same_v<T, ComponentTransform>) {
            if (child) {
                const Entity* entity = level.GetEntity(entityID);
                const ComponentTransform* parent = entity != nullptr ? level.transforms.Get(entity->parentID) : nullptr;
                SnapLocal(result, prefabComponent, component, parent != nullptr ? parent->scale : Vector3{1.0f, 1.0f, 1.0f});
            }
        }
        return result;
    }

    // A component's saved fields with its references translated, so an
    // instance and its prefab compare equal when nothing was changed.
    template<typename T>
    json ComparableJson(T component, const IdMap& map) {
        RemapRefs(component, map);
        return LevelSerialization::ComponentFieldsToJson(component);
    }

    // Everything under an entity stays where it is relative to its parent
    // while the parents, and some of their own places, change.
    class Placement {
    public:
        Placement(Level& level, const ID rootID) : level(level), rootID(rootID) {
            for (const ID id : level.WithEntityDescendants({rootID})) Capture(id);
        }

        [[nodiscard]] Level::LocalTransform LocalOf(const ID id) const {
            const auto it = items.find(id);
            return it != items.end() ? it->second.local : level.GetEntityLocalTransform(id);
        }

        void Set(const ID id, const Level::LocalTransform& local) {
            if (!level.transforms.Has(id)) return;
            Item& item = items[id];
            item.local = local;
            item.changed = true;
        }

        // Keeps where it is in the world.
        void Reparent(const ID id, const ID parentID) {
            if (level.SetEntityParent(id, parentID, true)) Set(id, level.GetEntityLocalTransform(id));
        }

        // Call once everything has its final values.
        void Apply() {
            std::unordered_set<ID> moved;
            if (const auto root = items.find(rootID); root != items.end() && !SameWorld(root->second, *level.transforms.Get(rootID))) moved.insert(rootID);

            for (const ID id : level.GetEntityDescendants(rootID)) {
                const auto it = items.find(id);
                if (it == items.end()) continue;
                if (!it->second.changed && !moved.contains(level.GetEntity(id)->parentID)) continue;

                level.SetEntityLocalTransform(id, it->second.local);
                moved.insert(id);
            }
        }

    private:
        struct Item {
            Level::LocalTransform local;
            Vector3 position, scale;
            Quaternion rotation;
            bool changed = false;
        };

        static bool SameWorld(const Item& item, const ComponentTransform& transform) {
            return item.position == transform.position && item.rotation == transform.rotation && item.scale == transform.scale;
        }

        void Capture(const ID id) {
            if (const ComponentTransform* transform = level.transforms.Get(id))
                items[id] = {level.GetEntityLocalTransform(id), transform->position, transform->scale, transform->rotation, false};
        }

        Level& level;
        ID rootID;
        std::unordered_map<ID, Item> items;
    };

    std::string ComponentPath(const char* key, const std::uint64_t prefabInstanceID, const std::string& field) {
        return std::string(key) + "/" + std::to_string(prefabInstanceID) + "/" + field;
    }

    bool HasOverride(const PrefabLink& link, const std::string& path) {
        return std::ranges::find(link.overrides, path) != link.overrides.end();
    }

    // Calls f(field path, instance value or null, prefab value or null) for
    // every comparable field of one linked component.
    template<typename F>
    void ForEachField(const char* key, const std::uint64_t prefabInstanceID, const json& instanceJson,
                      const json& prefabJson, F&& f, bool (*instanceOwned)(const std::string&, bool), const bool child) {
        static const json null;

        std::vector<std::string> fields;
        for (const auto& [field, value] : prefabJson.items()) fields.push_back(field);
        for (const auto& [field, value] : instanceJson.items())
            if (!prefabJson.contains(field)) fields.push_back(field);

        for (const std::string& field : fields) {
            if (instanceOwned(field, child)) continue;

            const json& instanceValue = instanceJson.contains(field) ? instanceJson[field] : null;
            const json& prefabValue = prefabJson.contains(field) ? prefabJson[field] : null;

            // A script's public fields are overridden one by one.
            if (field == "publicValues" && instanceValue.is_object() && prefabValue.is_object()) {
                std::vector<std::string> names;
                for (const auto& [name, value] : prefabValue.items()) names.push_back(name);
                for (const auto& [name, value] : instanceValue.items())
                    if (!prefabValue.contains(name)) names.push_back(name);

                for (const std::string& name : names)
                    f(ComponentPath(key, prefabInstanceID, "publicValues/" + name),
                      instanceValue.contains(name) ? instanceValue[name] : null,
                      prefabValue.contains(name) ? prefabValue[name] : null);
                continue;
            }

            f(ComponentPath(key, prefabInstanceID, field), instanceValue, prefabValue);
        }
    }

    const PrefabComponentLink* FindLinkByPrefabID(const PrefabLink& link, const int type, const std::uint64_t prefabInstanceID) {
        for (const PrefabComponentLink& c : link.components)
            if (c.componentType == type && c.prefabInstanceID == prefabInstanceID) return &c;
        return nullptr;
    }

    bool IsRemoved(const PrefabLink& link, const int type, const std::uint64_t prefabInstanceID) {
        return std::ranges::find(link.removed, PrefabRemovedComponent{type, prefabInstanceID}) != link.removed.end();
    }

    // ── Library ──────────────────────────────────────────────────────────

    struct LibraryEntry {
        std::unique_ptr<Level> prefab; // null: the file couldn't be loaded
    };

    std::unordered_map<std::string, LibraryEntry>& LoadedPrefabs() {
        static std::unordered_map<std::string, LibraryEntry> loaded;
        return loaded;
    }

    std::unordered_map<std::string, std::unique_ptr<Level>>& ScriptCopies() {
        static std::unordered_map<std::string, std::unique_ptr<Level>> copies;
        return copies;
    }

    // ── Sync ─────────────────────────────────────────────────────────────

    // An entity's own fields that differ from the prefab entity's, as the part
    // of the override path after "entity/".
    std::vector<std::string> EntityFieldOverrides(const Entity& instance, const Entity& prefabEntity, const bool child,
                                                  const IdMap& toPrefab, const IdMap& self) {
        using Flag = Entity::EntityFlag;
        const auto flagDiffers = [&](const Flag flag) { return instance.HasFlag(flag) != prefabEntity.HasFlag(flag); };

        std::vector<std::string> fields;
        // A child's name is in the same row as its Enabled box: one override.
        if (flagDiffers(Flag::ENABLED) || (child && instance.name != prefabEntity.name)) fields.emplace_back("enabled");
        if (instance.tagIds != prefabEntity.tagIds) fields.emplace_back("tags");
        if (instance.state != prefabEntity.state || flagDiffers(Flag::SAVE_STATE)) fields.emplace_back("state");
        if (instance.shaderMask != prefabEntity.shaderMask || flagDiffers(Flag::MASK_ONLY)) fields.emplace_back("shaderMask");
        if (flagDiffers(Flag::PERSISTENT)) fields.emplace_back("persistent");
        if (flagDiffers(Flag::AFFECTED_BY_POST_SHADERS)) fields.emplace_back("affectedByPostShaders");
        if (instance.persistenceKey != prefabEntity.persistenceKey) fields.emplace_back("persistenceKey");
        if (child && toPrefab.Entity(instance.parentID) != self.Entity(prefabEntity.parentID)) fields.emplace_back("parent");

        if (instance.events.empty() && prefabEntity.events.empty() && instance.dispatches.empty() && prefabEntity.dispatches.empty()) return fields;

        std::vector<Event> events = instance.events, prefabEvents = prefabEntity.events;
        std::vector<Dispatch> dispatches = instance.dispatches, prefabDispatches = prefabEntity.dispatches;
        RemapEvents(events, dispatches, toPrefab);
        RemapEvents(prefabEvents, prefabDispatches, self);
        if (events != prefabEvents) fields.emplace_back("events");
        if (dispatches != prefabDispatches) fields.emplace_back("dispatches");
        return fields;
    }

    // One of an entity's rows, by its name above. `map` translates `from`'s
    // references to `to`'s side. Not "parent", which moves the entity.
    void CopyEntityField(const Entity& from, Entity& to, const std::string& field, const bool child, const IdMap& map) {
        using Flag = Entity::EntityFlag;
        const auto copyFlag = [&](const Flag flag) { to.SetFlag(flag, from.HasFlag(flag)); };

        if (field == "enabled") {
            copyFlag(Flag::ENABLED);
            if (child) to.name = from.name;
        }
        else if (field == "tags") to.tagIds = from.tagIds;
        // Object State and its Save Permanently box are one row, one override.
        else if (field == "state") {
            to.state = from.state;
            copyFlag(Flag::SAVE_STATE);
        }
        // Shader Mask and its Draw Only To Mask box: one row, one override.
        else if (field == "shaderMask") {
            to.shaderMask = from.shaderMask;
            copyFlag(Flag::MASK_ONLY);
        }
        else if (field == "persistent") copyFlag(Flag::PERSISTENT);
        else if (field == "affectedByPostShaders") copyFlag(Flag::AFFECTED_BY_POST_SHADERS);
        else if (field == "persistenceKey") to.persistenceKey = from.persistenceKey;
        else if (field == "events") {
            std::vector<Dispatch> none;
            to.events = from.events;
            RemapEvents(to.events, none, map);
        }
        else if (field == "dispatches") {
            std::vector<Event> none;
            to.dispatches = from.dispatches;
            RemapEvents(none, to.dispatches, map);
        }
    }

    constexpr const char* ENTITY_FIELDS[] = {
        "enabled", "tags", "state", "shaderMask", "persistent", "affectedByPostShaders", "persistenceKey", "events", "dispatches"
    };

    template<typename T>
    void RefreshComponentOverrides(const Level& level, const Entity& instance, const Level& prefab, const ID prefabEntityID,
                                   const IdMap& toPrefab, const IdMap& self,
                                   std::vector<std::string>& overrides, std::vector<PrefabRemovedComponent>& removed) {
        constexpr int bit = Traits<T>::bit;
        const bool child = instance.prefabLink.IsChild();

        for (const std::uint64_t prefabID : InstancesOf<T>(prefab, prefabEntityID)) {
            const PrefabComponentLink* link = FindLinkByPrefabID(instance.prefabLink, bit, prefabID);
            const T* instanceComponent = link != nullptr ? FindInstance<T>(level, link->instanceID) : nullptr;

            if (instanceComponent == nullptr) {
                removed.push_back({bit, prefabID});
                continue;
            }

            const T prefabComponent = Comparable(prefab, prefabEntityID, child, *FindInstance<T>(prefab, prefabID));

            ForEachField(Traits<T>::key, prefabID,
                ComparableJson(Comparable(level, instance.id, child, *instanceComponent, prefabComponent), toPrefab),
                ComparableJson(prefabComponent, self),
                [&overrides](const std::string& path, const json& instanceValue, const json& prefabValue) {
                    if (instanceValue != prefabValue) overrides.push_back(path);
                }, &IsInstanceOwnedField<T>, child);
        }
    }

    // {CMP_*, instance ID} of components that were only just added.
    using NewComponents = std::set<std::pair<int, std::uint64_t>>;

    // Gives the entity the components the prefab's has and takes away those
    // it no longer has. Their values come after, once every link is in place.
    template<typename T>
    void LinkComponents(Level& level, const ID entityID, const Level& prefab, const ID prefabEntityID, NewComponents& added) {
        constexpr int bit = Traits<T>::bit;
        Entity& instance = *level.GetEntity(entityID);
        PrefabLink& link = instance.prefabLink;

        const std::vector<std::uint64_t> prefabIDs = InstancesOf<T>(prefab, prefabEntityID);

        // Links to prefab components that no longer exist: the prefab
        // removed them, so the instance loses them too. Links whose instance
        // component is gone were removed on the instance.
        std::erase_if(link.components, [&](const PrefabComponentLink& c) {
            if (c.componentType != bit) return false;

            if (std::ranges::find(prefabIDs, c.prefabInstanceID) == prefabIDs.end()) {
                if (FindInstance<T>(level, c.instanceID) != nullptr) RemoveInstance<T>(level, instance, c.instanceID);
                return true;
            }

            if (FindInstance<T>(level, c.instanceID) == nullptr) {
                if (!IsRemoved(link, bit, c.prefabInstanceID)) link.removed.push_back({bit, c.prefabInstanceID});
                return true;
            }
            return false;
        });

        std::erase_if(link.removed, [&](const PrefabRemovedComponent& r) {
            return r.componentType == bit && std::ranges::find(prefabIDs, r.prefabInstanceID) == prefabIDs.end();
        });

        // New prefab components the instance never had.
        for (const std::uint64_t prefabID : prefabIDs) {
            if (FindLinkByPrefabID(link, bit, prefabID) != nullptr || IsRemoved(link, bit, prefabID)) continue;

            // Transform/UITransform: there's only ever one, so link the one
            // the entity has instead of adding another.
            std::uint64_t instanceID;
            if constexpr (IsSingleComponent<T>) {
                const std::vector<std::uint64_t> existing = InstancesOf<T>(level, entityID);
                if (existing.empty()) continue;
                instanceID = existing.front();
            }
            else instanceID = AddInstance<T>(level, instance, *FindInstance<T>(prefab, prefabID));

            link.components.push_back({bit, instanceID, prefabID});
            added.insert({bit, instanceID});
        }
    }

    // The prefab's values for every field that isn't overridden, and the
    // prefab's order. A child's place goes to `placement`.
    template<typename T>
    void SyncComponents(Level& level, const ID entityID, const Level& prefab, const ID prefabEntityID, const NewComponents& added,
                        const IdMap& toPrefab, const IdMap& self, const IdMap& toInstance, Placement& placement) {
        constexpr int bit = Traits<T>::bit;
        Entity& instance = *level.GetEntity(entityID);
        const PrefabLink& link = instance.prefabLink;
        const bool child = link.IsChild();

        const std::vector<std::uint64_t> prefabIDs = InstancesOf<T>(prefab, prefabEntityID);

        for (const std::uint64_t prefabID : prefabIDs) {
            const PrefabComponentLink* c = FindLinkByPrefabID(link, bit, prefabID);
            if (c == nullptr) continue;

            const T* instanceComponent = FindInstance<T>(level, c->instanceID);
            const T prefabComponent = Comparable(prefab, prefabEntityID, child, *FindInstance<T>(prefab, prefabID));
            const bool isNew = added.contains({bit, c->instanceID});

            T current = *instanceComponent;
            // Not worked out from where it stands now: its parent may have a
            // new scale already.
            if constexpr (std::is_same_v<T, ComponentTransform>) if (child) SetLocal(current, placement.LocalOf(entityID));

            json merged = ComparableJson(current, toPrefab);
            const json prefabJson = ComparableJson(prefabComponent, self);

            ForEachField(Traits<T>::key, prefabID, json(merged), prefabJson,
                [&](const std::string& path, const json&, const json& prefabValue) {
                    if (!isNew && HasOverride(link, path)) return;

                    // path is "<key>/<id>/<field>" or ".../publicValues/<name>"
                    const std::string field = path.substr(path.find('/', path.find('/') + 1) + 1);
                    json* target = &merged;
                    std::string leaf = field;
                    if (const size_t slash = field.find('/'); slash != std::string::npos) {
                        target = &merged[field.substr(0, slash)];
                        leaf = field.substr(slash + 1);
                    }

                    if (prefabValue.is_null()) target->erase(leaf);
                    else (*target)[leaf] = prefabValue;
                }, &IsInstanceOwnedField<T>, child);

            T updated = *instanceComponent; // keeps runtime-only state
            if (!LevelSerialization::ComponentFieldsFromJson(merged, updated)) continue;
            RemapRefs(updated, toInstance);

            if constexpr (std::is_same_v<T, ComponentTransform>) {
                if (child) {
                    // Only where it moved: working out the place it has again
                    // would nudge it.
                    ComponentTransform snapped = updated;
                    SnapLocal(snapped, current, *instanceComponent, {1.0f, 1.0f, 1.0f});
                    if (isNew || snapped.position != current.position || snapped.rotation != current.rotation || snapped.scale != current.scale)
                        placement.Set(entityID, LocalIn(updated));
                    SetLocal(updated, LocalIn(*instanceComponent));
                }
            }
            AssignInstance<T>(level, c->instanceID, updated);
        }

        // Order: the prefab's components in the prefab's order, then the
        // ones added on the instance.
        if constexpr (!IsSingleComponent<T>) {
            std::vector<std::uint64_t> order;
            for (const std::uint64_t prefabID : prefabIDs)
                if (const PrefabComponentLink* c = FindLinkByPrefabID(link, bit, prefabID)) order.push_back(c->instanceID);
            for (const std::uint64_t id : InstancesOf<T>(level, entityID))
                if (std::ranges::find(order, id) == order.end()) order.push_back(id);

            for (size_t i = 0; i < order.size(); ++i) MoveInstance<T>(level, order[i], i);
        }
    }

    // SyncInstance, for the instance's top entity. Can add and remove
    // entities, so nothing here keeps a pointer to one.
    void Sync(Level& level, const ID rootID, const Level& prefab) {
        const ID prefabRoot = Prefab::RootOf(prefab).id;
        const std::string reference = level.GetEntity(rootID)->prefabLink.prefab;

        Placement placement(level, rootID);
        NewComponents added;

        // Children the prefab no longer has.
        std::vector<ID> doomed;
        {
            Entity& root = *level.GetEntity(rootID);
            for (const PrefabEntityLink& child : root.prefabLink.entities)
                if (prefab.GetEntity(child.prefabEntityID) == nullptr && IsMember(level, root, child)) doomed.push_back(child.entityID);
            std::erase_if(root.prefabLink.entities, [&](const PrefabEntityLink& child) { return prefab.GetEntity(child.prefabEntityID) == nullptr; });
        }

        // Children it has and the instance never had. One under a child the
        // instance removed counts as removed with it.
        std::unordered_map<ID, ID> toLevel{{prefabRoot, rootID}};
        std::vector<PrefabEntityLink> members{{rootID, prefabRoot}};
        std::unordered_set<ID> newEntities;

        for (const ID prefabID : prefab.GetEntityDescendants(prefabRoot)) {
            const Entity& root = *level.GetEntity(rootID);

            if (const PrefabEntityLink* child = FindChild(root.prefabLink, prefabID)) {
                if (!IsMember(level, root, *child)) continue;
                toLevel[prefabID] = child->entityID;
                members.push_back(*child);
                continue;
            }

            const auto parent = toLevel.find(prefab.GetEntity(prefabID)->parentID);
            if (parent == toLevel.end()) {
                level.GetEntity(rootID)->prefabLink.entities.push_back({INVALID_ID, prefabID});
                continue;
            }

            const ID newID = level.CreateEntity(prefab.ui_transforms.Has(prefabID));
            PrefabLink& link = level.GetEntity(newID)->prefabLink;
            link.prefab = reference;
            link.rootID = rootID;
            link.prefabEntityID = prefabID;
            level.GetEntity(rootID)->prefabLink.entities.push_back({newID, prefabID});
            level.SetEntityParent(newID, parent->second, true);

            toLevel[prefabID] = newID;
            members.push_back({newID, prefabID});
            newEntities.insert(newID);
        }

        // Moved to another parent in the prefab. Parents come first, so the
        // new one is never still under the child.
        for (const PrefabEntityLink& member : members) {
            if (member.entityID == rootID || newEntities.contains(member.entityID)) continue;

            const Entity& entity = *level.GetEntity(member.entityID);
            if (HasOverride(entity.prefabLink, "entity/parent")) continue;

            const auto parent = toLevel.find(prefab.GetEntity(member.prefabEntityID)->parentID);
            if (parent == toLevel.end() || parent->second == entity.parentID) continue;

            // Its place relative to the new parent comes from the prefab,
            // or stays the numbers it has if that's overridden.
            const Level::LocalTransform local = placement.LocalOf(member.entityID);
            placement.Reparent(member.entityID, parent->second);
            placement.Set(member.entityID, local);
        }

        // What was put under a child that goes moves up to its parent.
        for (const ID id : doomed) {
            const ID parentID = level.GetEntity(id)->parentID;
            for (const ID childID : level.GetEntityChildren(id)) placement.Reparent(childID, parentID);
            level.DestroyEntity(id);
        }

        for (const PrefabEntityLink& member : members)
            ForEachComponentType([&]<typename T>(T*) { LinkComponents<T>(level, member.entityID, prefab, member.prefabEntityID, added); });

        // Every link is in place now, so references can be translated.
        const IdMap toPrefab = MakeIdMap(level, rootID, prefab, true);
        const IdMap toInstance = MakeIdMap(level, rootID, prefab, false);
        const IdMap self = MakeSelfMap(prefab);

        for (const PrefabEntityLink& member : members) {
            Entity& entity = *level.GetEntity(member.entityID);
            Entity source = *prefab.GetEntity(member.prefabEntityID);
            RemapEvents(source.events, source.dispatches, self);

            const bool child = entity.prefabLink.IsChild();
            for (const char* field : ENTITY_FIELDS)
                if (newEntities.contains(entity.id) || !HasOverride(entity.prefabLink, std::string("entity/") + field))
                    CopyEntityField(source, entity, field, child, toInstance);

            ForEachComponentType([&]<typename T>(T*) {
                SyncComponents<T>(level, member.entityID, prefab, member.prefabEntityID, added, toPrefab, self, toInstance, placement);
            });
        }

        placement.Apply();
    }

    // RefreshOverrides, for the instance's top entity.
    void Refresh(Level& level, const ID rootID, const Level& prefab) {
        const std::vector<PrefabEntityLink> members = MembersOf(level, *level.GetEntity(rootID), prefab);

        // Links whose instance component was removed on the instance.
        for (const PrefabEntityLink& member : members)
            std::erase_if(level.GetEntity(member.entityID)->prefabLink.components, [&](const PrefabComponentLink& c) {
                bool exists = false;
                ForEachComponentType([&]<typename T>(T*) {
                    if (Traits<T>::bit == c.componentType) exists = FindInstance<T>(level, c.instanceID) != nullptr;
                });
                return !exists;
            });

        const IdMap toPrefab = MakeIdMap(level, rootID, prefab, true);
        const IdMap self = MakeSelfMap(prefab);

        for (const PrefabEntityLink& member : members) {
            Entity& entity = *level.GetEntity(member.entityID);
            std::vector<std::string> overrides;
            std::vector<PrefabRemovedComponent> removed;

            for (const std::string& field : EntityFieldOverrides(entity, *prefab.GetEntity(member.prefabEntityID), entity.prefabLink.IsChild(), toPrefab, self))
                overrides.push_back("entity/" + field);

            ForEachComponentType([&]<typename T>(T*) {
                RefreshComponentOverrides<T>(level, entity, prefab, member.prefabEntityID, toPrefab, self, overrides, removed);
            });

            entity.prefabLink.overrides = std::move(overrides);
            entity.prefabLink.removed = std::move(removed);
        }
    }

    // Calls f(T*) for the component type whose CMP_* value is `bit`.
    template<typename F>
    void WithComponentType(const int bit, F&& f) {
        ForEachComponentType([&]<typename T>(T* tag) { if (Traits<T>::bit == bit) f(tag); });
    }

    int ComponentTypeOfKey(const std::string& key) {
        int result = -1;
        ForEachComponentType([&]<typename T>(T*) { if (key == Traits<T>::key) result = Traits<T>::bit; });
        return result;
    }

    // `field` is "color" or "publicValues/speed".
    void SetJsonField(json& object, const std::string& field, const json& value) {
        json* target = &object;
        std::string leaf = field;
        if (const size_t slash = field.find('/'); slash != std::string::npos) {
            target = &object[field.substr(0, slash)];
            leaf = field.substr(slash + 1);
        }

        if (value.is_null()) target->erase(leaf);
        else (*target)[leaf] = value;
    }

    json GetJsonField(const json& object, const std::string& field) {
        const json* source = &object;
        std::string leaf = field;
        if (const size_t slash = field.find('/'); slash != std::string::npos) {
            const std::string parent = field.substr(0, slash);
            if (!object.contains(parent)) return nullptr;
            source = &object[parent];
            leaf = field.substr(slash + 1);
        }
        return source->contains(leaf) ? (*source)[leaf] : json(nullptr);
    }

    const PrefabComponentLink* FindLinkByInstanceID(const PrefabLink& link, const int type, const std::uint64_t instanceID) {
        for (const PrefabComponentLink& c : link.components)
            if (c.componentType == type && c.instanceID == instanceID) return &c;
        return nullptr;
    }

    // ── Copying entities between levels ──────────────────────────────────

    struct EntityCopies {
        IdMap map; // source -> copy
        std::vector<PrefabEntityLink> entities; // {the copy, its source}
        // Of each copy, by its ID: {type, the copy's component, its source's}.
        std::unordered_map<ID, std::vector<PrefabComponentLink>> components;
    };

    // Copies entities of `from` into `to`, parents before their children, with
    // the same components in the same order. What they point at among
    // themselves, or that `known` lists, follows. A copy whose parent isn't
    // copied or known gets none. Prefab links are kept, as links between the
    // copies.
    EntityCopies CopyEntities(Level& to, const Level& from, const std::vector<ID>& ids, IdMap known = {}) {
        EntityCopies copies;
        copies.map = std::move(known);

        for (const ID sourceID : ids) {
            const Entity& source = *from.GetEntity(sourceID);

            // CreateEntity gives the new entity its Transform (or UITransform);
            // the source's is copied into it below.
            const ID newID = to.CreateEntity(from.ui_transforms.Has(sourceID));
            Entity& entity = *to.GetEntity(newID);
            entity.name = source.name;
            entity.tagIds = source.tagIds;
            entity.state = source.state;
            entity.shaderMask = source.shaderMask;
            for (const auto flag : {Entity::EntityFlag::ENABLED, Entity::EntityFlag::SAVE_STATE, Entity::EntityFlag::MASK_ONLY,
                                    Entity::EntityFlag::PERSISTENT, Entity::EntityFlag::AFFECTED_BY_POST_SHADERS})
                entity.SetFlag(flag, source.HasFlag(flag));
            entity.persistenceKey = source.persistenceKey;
            entity.events = source.events;
            entity.dispatches = source.dispatches;
            entity.prefabLink = source.prefabLink;

            copies.map.entities[sourceID] = newID;
            copies.entities.push_back({newID, sourceID});
            std::vector<PrefabComponentLink>& links = copies.components[newID];

            ForEachComponentType([&]<typename T>(T*) {
                for (const std::uint64_t componentID : InstancesOf<T>(from, sourceID)) {
                    const T& data = *FindInstance<T>(from, componentID);
                    std::uint64_t copyID;

                    if constexpr (IsSingleComponent<T>) {
                        copyID = InstancesOf<T>(to, newID).front();
                        AssignInstance<T>(to, copyID, data);
                    }
                    else copyID = AddInstance<T>(to, entity, data);

                    copies.map.instances[{Traits<T>::bit, componentID}] = copyID;
                    links.push_back({Traits<T>::bit, copyID, componentID});
                }
            });
        }

        // References and parents, now that everything exists.
        for (const PrefabEntityLink& copy : copies.entities) {
            Entity& entity = *to.GetEntity(copy.entityID);
            RemapEvents(entity.events, entity.dispatches, copies.map);

            PrefabLink& link = entity.prefabLink;
            const auto copyOf = [&](const ID id) {
                const auto it = copies.map.entities.find(id);
                return it != copies.map.entities.end() ? it->second : INVALID_ID;
            };
            for (PrefabComponentLink& c : link.components) c.instanceID = copies.map.Find(c.componentType, c.instanceID).value_or(0);
            for (PrefabEntityLink& child : link.entities) child.entityID = copyOf(child.entityID);
            link.rootID = copyOf(link.rootID);

            for (const PrefabComponentLink& c : copies.components[copy.entityID])
                WithComponentType(c.componentType, [&]<typename T>(T*) {
                    if (T* component = FindInstance<T>(to, c.instanceID)) RemapRefs(*component, copies.map);
                });

            // They stand where their sources do, so a world entity keeps its
            // place, and a UI entity's already counts from its parent.
            const ID parentID = copyOf(from.GetEntity(copy.prefabEntityID)->parentID);
            if (parentID != INVALID_ID) to.SetEntityParent(copy.entityID, parentID, to.transforms.Has(copy.entityID));
        }

        return copies;
    }

    // ── Applying to the prefab ───────────────────────────────────────────

    // One instance and the version of its prefab being edited.
    struct Edit {
        Level& level;
        ID rootID;
        std::string reference;
        Level edited;
        Placement placement; // of `edited`

        Edit(Level& level, const ID rootID, const Level& prefab)
            : level(level), rootID(rootID), reference(level.GetEntity(rootID)->prefabLink.prefab), edited(prefab),
              placement(edited, Prefab::RootOf(edited).id) {}
        Edit(const Edit&) = delete;

        [[nodiscard]] ID PrefabEntityOf(const ID entityID) const {
            return entityID == rootID ? Prefab::RootOf(edited).id : level.GetEntity(entityID)->prefabLink.prefabEntityID;
        }

        // Copies fields of one of the entity's linked components into the
        // matching component of the prefab. All of them when `fields` is empty.
        template<typename T>
        void CopyFields(const ID entityID, const PrefabComponentLink& link, const std::vector<std::string>& fields, const IdMap& map) {
            const T* instanceComponent = FindInstance<T>(level, link.instanceID);
            T* prefabComponent = FindInstance<T>(edited, link.prefabInstanceID);
            if (instanceComponent == nullptr || prefabComponent == nullptr) return;

            const ID prefabID = PrefabEntityOf(entityID);
            const bool child = entityID != rootID;

            T current = *prefabComponent;
            if constexpr (std::is_same_v<T, ComponentTransform>) if (child) SetLocal(current, placement.LocalOf(prefabID));

            const json instanceJson = ComparableJson(Comparable(level, entityID, child, *instanceComponent, current), map);
            json prefabJson = LevelSerialization::ComponentFieldsToJson(current);

            if (fields.empty()) {
                for (const auto& [field, value] : instanceJson.items())
                    if (!IsInstanceOwnedField<T>(field, child)) prefabJson[field] = value;
            }
            else {
                for (const std::string& field : fields) SetJsonField(prefabJson, field, GetJsonField(instanceJson, field));
            }

            T updated = *prefabComponent;
            if (!LevelSerialization::ComponentFieldsFromJson(prefabJson, updated)) return;

            if constexpr (std::is_same_v<T, ComponentTransform>) {
                if (child) {
                    placement.Set(prefabID, LocalIn(updated));
                    SetLocal(updated, LocalIn(*prefabComponent));
                }
            }
            AssignInstance<T>(edited, link.prefabInstanceID, updated);
        }

        // Gives the prefab one of the entity's added components and links it.
        // Its values come with CopyFields.
        template<typename T>
        PrefabComponentLink AddComponent(const ID entityID, const std::uint64_t instanceID) {
            const std::uint64_t prefabID = AddInstance<T>(edited, *edited.GetEntity(PrefabEntityOf(entityID)), *FindInstance<T>(level, instanceID));
            return level.GetEntity(entityID)->prefabLink.components.emplace_back(PrefabComponentLink{Traits<T>::bit, instanceID, prefabID});
        }

        void ApplyPath(const ID entityID, const std::string& path, const IdMap& map) {
            const Entity& instance = *level.GetEntity(entityID);
            const ID prefabID = PrefabEntityOf(entityID);
            const bool child = entityID != rootID;

            if (path == "entity/parent") {
                const auto parent = map.entities.find(instance.parentID);
                if (!child || parent == map.entities.end()) return;
                placement.Reparent(prefabID, parent->second);
                if (level.transforms.Has(entityID)) placement.Set(prefabID, level.GetEntityLocalTransform(entityID));
                return;
            }
            if (path.starts_with("entity/")) {
                CopyEntityField(instance, *edited.GetEntity(prefabID), path.substr(7), child, map);
                return;
            }

            const size_t first = path.find('/');
            const size_t second = first == std::string::npos ? std::string::npos : path.find('/', first + 1);
            if (second == std::string::npos) return;

            const int type = ComponentTypeOfKey(path.substr(0, first));
            const std::uint64_t componentID = std::stoull(path.substr(first + 1, second - first - 1));

            const PrefabComponentLink* found = FindLinkByPrefabID(instance.prefabLink, type, componentID);
            if (found == nullptr) return;

            const PrefabComponentLink link = *found;
            WithComponentType(type, [&]<typename T>(T*) { CopyFields<T>(entityID, link, {path.substr(second + 1)}, map); });
        }

        // Gives the prefab entities that were added under the instance
        // (parents first) and makes them part of it. False: one is this
        // prefab again.
        bool AddEntities(const std::vector<ID>& ids, std::string* errorMessage) {
            for (const ID id : ids) {
                const PrefabLink& link = level.GetEntity(id)->prefabLink;
                if (!link.IsInstance() || !Prefab::Uses(link.prefab, reference)) continue;
                if (errorMessage) *errorMessage = "'" + level.GetEntity(id)->name + "' is an instance of " + link.prefab +
                                                  ", and a prefab can't contain itself.";
                return false;
            }
            if (ids.empty()) return true;

            EntityCopies copies = CopyEntities(edited, level, ids, MakeApplyMap(level, rootID, edited));

            for (const PrefabEntityLink& copy : copies.entities) {
                const ID levelID = copy.prefabEntityID; // the source, here in the level
                if (level.transforms.Has(levelID)) placement.Set(copy.entityID, level.GetEntityLocalTransform(levelID));

                PrefabLink link;
                link.prefab = reference;
                link.rootID = rootID;
                link.prefabEntityID = copy.entityID;
                for (const PrefabComponentLink& c : copies.components[copy.entityID])
                    link.components.push_back({c.componentType, c.prefabInstanceID, c.instanceID});

                level.GetEntity(levelID)->prefabLink = std::move(link);
                level.GetEntity(rootID)->prefabLink.entities.push_back({levelID, copy.entityID});
            }
            return true;
        }

        // Writes the prefab's file and brings every instance up to date.
        bool Save(std::string* errorMessage) {
            placement.Apply();
            Prefab::RefreshAllOverrides(edited); // of the prefabs inside it

            if (!LevelSerialization::SavePrefabToFile(ProjectManager::GetAssetsPath() / reference, edited, errorMessage)) return false;
            Prefab::Replace(reference, edited, level);
            return true;
        }
    };

    // The prefab links of an entity and everything under it, to put back when
    // a file couldn't be written.
    struct SavedLinks {
        std::vector<std::pair<ID, PrefabLink>> links;

        SavedLinks(const Level& level, const ID entityID) {
            for (const ID id : level.WithEntityDescendants({entityID}))
                if (const Entity* entity = level.GetEntity(id)) links.emplace_back(id, entity->prefabLink);
        }

        void Restore(Level& level) const {
            for (const auto& [id, link] : links)
                if (Entity* entity = level.GetEntity(id)) entity->prefabLink = link;
        }
    };

    // Everything under the instance that didn't come from its prefab, parents first.
    std::vector<ID> AddedEntities(const Level& level, const ID rootID) {
        std::vector<ID> added;
        for (const ID id : level.GetEntityDescendants(rootID)) {
            const Entity* root = RootOfInstance(level, *level.GetEntity(id));
            if (root == nullptr || root->id != rootID) added.push_back(id);
        }
        return added;
    }

    // Takes children out of the instance they are linked to. One that came
    // from a prefab inside that prefab follows the inner one from now on.
    void Detach(Level& level, std::vector<ID> ids) {
        while (!ids.empty()) {
            // Prefab entity -> level entity, per instance they were part of.
            std::map<ID, std::unordered_map<ID, ID>> together;
            for (const ID id : ids) {
                const PrefabLink& link = level.GetEntity(id)->prefabLink;
                together[link.rootID][link.prefabEntityID] = id;
            }

            for (const ID id : ids) {
                Entity& entity = *level.GetEntity(id);
                const PrefabLink outer = std::move(entity.prefabLink);
                entity.prefabLink = {};

                const Level* prefab = Prefab::Get(outer.prefab);
                const Entity* source = prefab != nullptr ? prefab->GetEntity(outer.prefabEntityID) : nullptr;
                if (source == nullptr || !source->prefabLink.IsInstance()) continue;

                const std::unordered_map<ID, ID>& levelIDs = together[outer.rootID];
                const auto levelID = [&levelIDs](const ID prefabID) {
                    const auto it = levelIDs.find(prefabID);
                    return it != levelIDs.end() ? it->second : INVALID_ID;
                };

                PrefabLink inner = source->prefabLink;
                std::erase_if(inner.components, [&](PrefabComponentLink& c) {
                    const PrefabComponentLink* own = FindLinkByPrefabID(outer, c.componentType, c.instanceID);
                    if (own != nullptr) c.instanceID = own->instanceID;
                    return own == nullptr;
                });
                for (PrefabEntityLink& child : inner.entities) child.entityID = levelID(child.entityID);
                inner.rootID = levelID(inner.rootID);
                entity.prefabLink = std::move(inner);
            }

            // A part of the inner prefab whose top one didn't come along:
            // maybe there's one inside that.
            std::erase_if(ids, [&](const ID id) {
                const Entity& entity = *level.GetEntity(id);
                return !entity.prefabLink.IsChild() || RootOfInstance(level, entity) != nullptr;
            });
        }

    }

    // The override lists of the instances among `ids`.
    void RefreshAmong(Level& level, const std::vector<ID>& ids) {
        for (const ID id : ids) {
            const Entity* entity = level.GetEntity(id);
            if (entity == nullptr || !entity->prefabLink.IsInstance() || entity->prefabLink.IsChild()) continue;
            if (const Level* prefab = Prefab::Get(entity->prefabLink.prefab)) Refresh(level, id, *prefab);
        }
    }

    // The top entities of the level's instances of any of these prefabs, or
    // of every prefab.
    std::vector<ID> InstanceRoots(const Level& level, const std::unordered_set<std::string>* references = nullptr) {
        std::vector<ID> roots;
        for (const Entity& entity : level.entities)
            if (entity.prefabLink.IsInstance() && !entity.prefabLink.IsChild() &&
                (references == nullptr || references->contains(entity.prefabLink.prefab))) roots.push_back(entity.id);
        return roots;
    }

    struct OpenLevels {
        std::function<std::vector<Level*>()> levels;
        std::function<void(const std::string&)> synced;
    };

    // Set while the program's globals are built: not one of them itself.
    OpenLevels& Open() {
        static OpenLevels open;
        return open;
    }

    // The prefabs being loaded right now: one that contains itself (a file
    // copied over another) isn't loaded again inside itself.
    std::unordered_set<std::string> loadingPrefabs;
}

namespace Prefab {
    const Level* Get(const std::string& reference) {
        if (reference.empty()) return nullptr;

        auto& loaded = LoadedPrefabs();
        if (const auto found = loaded.find(reference); found != loaded.end()) return found->second.prefab.get();
        if (loadingPrefabs.contains(reference)) return nullptr;

        auto prefab = std::make_unique<Level>();
        std::string error;

        loadingPrefabs.insert(reference);
        if (LevelSerialization::LoadPrefabFromFile(ProjectManager::GetAssetsPath() / reference, *prefab, &error))
            SyncAllInstances(*prefab); // the prefabs inside it
        else {
            spdlog::error("Prefab '{}' could not be loaded: {}", reference, error);
            prefab.reset();
        }
        loadingPrefabs.erase(reference);

        return loaded.emplace(reference, LibraryEntry{std::move(prefab)}).first->second.prefab.get();
    }

    bool Uses(const std::string& reference, const std::string& other) {
        if (reference == other) return true;

        std::unordered_set<std::string> seen;
        std::vector<std::string> pending{reference};
        while (!pending.empty()) {
            const std::string current = std::move(pending.back());
            pending.pop_back();
            if (current == other) return true;
            if (!seen.insert(current).second) continue;

            if (const Level* prefab = Get(current))
                for (const Entity& entity : prefab->entities)
                    if (entity.prefabLink.IsInstance()) pending.push_back(entity.prefabLink.prefab);
        }
        return false;
    }

    void SetOpenLevels(std::function<std::vector<Level*>()> levels, std::function<void(const std::string&)> synced) {
        Open() = {std::move(levels), std::move(synced)};
    }

    void Replace(const std::string& reference, const Level& newPrefab, Level& level) {
        Get(reference); // the old version

        // It, and the loaded prefabs it's inside of, each after those inside it.
        std::vector<std::string> outer;
        std::unordered_set<std::string> affected{reference};
        for (bool found = true; found;) {
            found = false;
            for (const auto& [name, entry] : LoadedPrefabs()) {
                if (entry.prefab == nullptr || affected.contains(name)) continue;

                const bool holdsOne = std::ranges::any_of(entry.prefab->entities, [&](const Entity& e) { return affected.contains(e.prefabLink.prefab); });
                if (!holdsOne) continue;
                affected.insert(name);
                outer.push_back(name);
                found = true;
                break;
            }
        }
        std::ranges::stable_sort(outer, [](const std::string& a, const std::string& b) { return a != b && Uses(b, a) && !Uses(a, b); });

        std::vector<Level*> levels{&level};
        if (Open().levels)
            for (Level* open : Open().levels())
                if (open != &newPrefab && std::ranges::find(levels, open) == levels.end()) levels.push_back(open);

        // Overrides are what differs from the old versions, so all of them
        // are worked out before anything changes.
        const auto refresh = [&](Level& target) {
            CleanLinks(target);
            for (const ID id : InstanceRoots(target, &affected))
                if (const Level* old = Get(target.GetEntity(id)->prefabLink.prefab)) Refresh(target, id, *old);
        };
        const auto sync = [&](Level& target) {
            for (const ID id : InstanceRoots(target, &affected)) {
                // Gone with a parent that an earlier one removed.
                const Entity* entity = target.GetEntity(id);
                if (entity == nullptr) continue;
                if (const Level* current = Get(entity->prefabLink.prefab)) Sync(target, id, *current);
            }
        };

        for (const std::string& name : outer) refresh(*LoadedPrefabs().at(name).prefab);
        for (Level* target : levels) refresh(*target);

        LoadedPrefabs()[reference] = LibraryEntry{std::make_unique<Level>(newPrefab)};

        for (const std::string& name : outer) sync(*LoadedPrefabs().at(name).prefab);
        for (Level* target : levels) sync(*target);

        if (Open().synced) Open().synced(reference);
    }

    Level* GetScriptCopy(const std::string& reference) {
        auto& copies = ScriptCopies();
        if (const auto found = copies.find(reference); found != copies.end()) return found->second.get();

        const Level* prefab = Get(reference);
        if (prefab == nullptr) return nullptr;
        return copies.emplace(reference, std::make_unique<Level>(*prefab)).first->second.get();
    }

    std::string ScriptCopyReference(const Level* level) {
        for (const auto& [reference, copy] : ScriptCopies())
            if (copy.get() == level) return reference;
        return {};
    }

    void ClearScriptCopies() {
        ScriptCopies().clear();
    }

    void RenameReferenceInProject(const std::string& oldReference, const std::string& newReference) {
        if (oldReference == newReference) return;
        const std::filesystem::path assetsPath = ProjectManager::GetAssetsPath();

        const std::shared_ptr<const AssetFileIndex::FileList> files = AssetFileIndex::Files(assetsPath);
        for (const std::filesystem::path& file : *files) {
            if (file.extension() != ".prefab") continue;

            Level prefab;
            std::string error;
            if (!LevelSerialization::LoadPrefabFromFile(file, prefab, &error)) {
                spdlog::warn("Prefab rename: skipped a prefab that could not be read: {}", error);
                continue;
            }
            if (!LevelManager::RenamePrefabReference(prefab, oldReference, newReference)) continue;

            if (!LevelSerialization::SavePrefabToFile(file, prefab, &error)) spdlog::error("Prefab rename: {}", error);
            Invalidate(file.lexically_relative(assetsPath).generic_string());
        }
    }

    void Invalidate(const std::string& reference) {
        auto& loaded = LoadedPrefabs();

        // The prefabs it's inside of hold its values too.
        std::vector<std::string> pending{reference};
        while (!pending.empty()) {
            const std::string current = std::move(pending.back());
            pending.pop_back();
            loaded.erase(current);

            for (const auto& [name, entry] : loaded)
                if (entry.prefab != nullptr && std::ranges::any_of(entry.prefab->entities, [&](const Entity& e) { return e.prefabLink.prefab == current; }))
                    pending.push_back(name);
        }
    }

    void Clear() {
        LoadedPrefabs().clear();
    }

    const Entity& RootOf(const Level& prefab) {
        return prefab.entities.front();
    }

    Level MakeEmpty(const std::string& name, const bool uiEntity) {
        Level prefab;
        prefab.name = name;
        const ID id = prefab.CreateEntity(uiEntity);
        prefab.GetEntity(id)->name = name;
        return prefab;
    }

    ID Instantiate(Level& level, const Level& prefab, const std::string& reference) {
        EntityCopies copies = CopyEntities(level, prefab, prefab.WithEntityDescendants({RootOf(prefab).id}));
        const ID rootID = copies.entities.front().entityID;
        if (reference.empty()) return rootID;

        for (const PrefabEntityLink& copy : copies.entities) {
            PrefabLink& link = level.GetEntity(copy.entityID)->prefabLink;
            link = {};
            link.prefab = reference;
            link.components = std::move(copies.components[copy.entityID]);

            if (copy.entityID == rootID) link.entities.assign(copies.entities.begin() + 1, copies.entities.end());
            else {
                link.rootID = rootID;
                link.prefabEntityID = copy.prefabEntityID;
            }
        }

        return rootID;
    }

    bool CreateFromEntity(Level& level, const ID entityID, const std::string& reference, std::string* errorMessage) {
        if (level.GetEntity(entityID) == nullptr) {
            if (errorMessage) *errorMessage = "the entity no longer exists";
            return false;
        }

        const std::vector<ID> ids = level.WithEntityDescendants({entityID});
        const SavedLinks before(level, entityID);

        // They become this prefab's: no longer parts of an instance they are
        // inside of, and the top one no instance of another prefab.
        CleanLinks(level, ids);
        while (level.GetEntity(entityID)->prefabLink.IsInstance()) {
            if (Entity& source = *level.GetEntity(entityID); !source.prefabLink.IsChild()) {
                Unpack(level, source);
                continue;
            }

            std::vector<ID> parts;
            for (const ID id : ids) {
                const PrefabLink& link = level.GetEntity(id)->prefabLink;
                if (link.IsChild() && std::ranges::find(ids, link.rootID) == ids.end()) parts.push_back(id);
            }
            Detach(level, parts);
        }

        for (const ID id : ids) {
            const PrefabLink link = level.GetEntity(id)->prefabLink;
            if (!link.IsInstance() || !Uses(link.prefab, reference)) continue;
            if (errorMessage) *errorMessage = link.prefab + " is part of it, and a prefab can't contain itself";
            before.Restore(level);
            return false;
        }

        Level prefab;
        prefab.name = std::filesystem::path(reference).stem().string();

        EntityCopies copies = CopyEntities(prefab, level, ids);
        const ID rootID = copies.entities.front().entityID;

        // Where an instance stands is its own, so the prefab sits at the origin.
        if (ComponentTransform* transform = prefab.transforms.Get(rootID)) {
            Placement placement(prefab, rootID);
            transform->SetPosition({0.0f, 0.0f, 0.0f});
            transform->rotation = Quaternion::Identity();
            placement.Apply();
        }

        RefreshAllOverrides(prefab);
        if (!LevelSerialization::SavePrefabToFile(ProjectManager::GetAssetsPath() / reference, prefab, errorMessage)) {
            before.Restore(level);
            return false;
        }

        Invalidate(reference);

        // The entity becomes an instance of the file it was saved as.
        std::vector<PrefabEntityLink> children;
        for (const PrefabEntityLink& copy : copies.entities) {
            const ID levelID = copy.prefabEntityID; // the source, here in the level
            PrefabLink link;
            link.prefab = reference;
            for (const PrefabComponentLink& c : copies.components[copy.entityID])
                link.components.push_back({c.componentType, c.prefabInstanceID, c.instanceID});

            if (levelID != entityID) {
                link.rootID = entityID;
                link.prefabEntityID = copy.entityID;
                children.push_back({levelID, copy.entityID});
            }
            level.GetEntity(levelID)->prefabLink = std::move(link);
        }
        level.GetEntity(entityID)->prefabLink.entities = std::move(children);

        if (const Level* saved = Get(reference)) Refresh(level, entityID, *saved);

        return true;
    }

    ID Instantiate(Level& level, const std::string& reference) {
        const Level* prefab = Get(reference);
        if (prefab == nullptr) return INVALID_ID;
        return Instantiate(level, *prefab, reference);
    }

    void RefreshOverrides(Level& level, Entity& instance, const Level& prefab) {
        if (const Entity* root = RootOfInstance(level, instance)) Refresh(level, root->id, prefab);
    }

    void SyncInstance(Level& level, Entity& instance, const Level& prefab) {
        if (const Entity* root = RootOfInstance(level, instance)) Sync(level, root->id, prefab);
    }

    void SyncAllInstances(Level& level) {
        CleanLinks(level);

        for (const ID id : InstanceRoots(level)) {
            const Entity* entity = level.GetEntity(id);
            if (entity == nullptr) continue;
            if (const Level* prefab = Get(entity->prefabLink.prefab)) Sync(level, id, *prefab);
        }
    }

    void RefreshAllOverrides(Level& level) {
        CleanLinks(level);

        for (const ID id : InstanceRoots(level))
            if (const Level* prefab = Get(level.GetEntity(id)->prefabLink.prefab)) Refresh(level, id, *prefab);
    }

    void CleanLinks(Level& level, const std::vector<ID>& entityIDs) {
        std::vector<ID> loose;
        for (const ID id : entityIDs) {
            const Entity* entity = level.GetEntity(id);
            if (entity != nullptr && entity->prefabLink.IsChild() && RootOfInstance(level, *entity) == nullptr) loose.push_back(id);
        }
        if (loose.empty()) return;

        Detach(level, loose);
        RefreshAmong(level, loose);
    }

    void CleanLinks(Level& level) {
        std::vector<ID> children;
        for (const Entity& entity : level.entities)
            if (entity.prefabLink.IsChild()) children.push_back(entity.id);
        CleanLinks(level, children);
    }

    void PointCopiesAtEachOther(Level& level, const std::unordered_map<ID, ID>& copies) {
        IdMap map;
        map.entities = copies;
        for (const auto& [original, copy] : copies)
            ForEachComponentType([&]<typename T>(T*) {
                const std::vector<std::uint64_t> from = InstancesOf<T>(level, original), to = InstancesOf<T>(level, copy);
                for (size_t i = 0; i < std::min(from.size(), to.size()); ++i) {
                    map.instances[{Traits<T>::bit, from[i]}] = to[i];
                    map.instances[{Traits<T>::bit, to[i]}] = to[i]; // one that points at its own already
                }
            });

        for (const ID copy : copies | std::views::values) {
            Entity& entity = *level.GetEntity(copy);
            if (RootOfInstance(level, entity) == nullptr) continue;

            RemapEvents(entity.events, entity.dispatches, map);
            ForEachComponentType([&]<typename T>(T*) {
                for (const std::uint64_t id : InstancesOf<T>(level, copy)) RemapRefs(*FindInstance<T>(level, id), map);
            });
        }
    }

    bool IsLinked(const Level& level, const Entity& entity) {
        return RootOfInstance(level, entity) != nullptr;
    }

    ID InstanceOf(const Level& level, const Entity& entity) {
        const Entity* root = RootOfInstance(level, entity);
        return root != nullptr ? root->id : INVALID_ID;
    }

    ID AddedTo(const Level& level, const Entity& entity) {
        // Part of an instance, but not its top entity: not added.
        if (const Entity* root = RootOfInstance(level, entity); root != nullptr && root->id != entity.id) return INVALID_ID;

        for (const Entity* parent = level.GetEntity(entity.parentID); parent != nullptr; parent = level.GetEntity(parent->parentID))
            if (const Entity* root = RootOfInstance(level, *parent)) return root->id;
        return INVALID_ID;
    }

    void Unpack(Level& level, Entity& instance) {
        const Entity* found = RootOfInstance(level, instance);
        if (found == nullptr) return;

        const Entity& root = *found;
        std::vector<ID> children;
        for (const PrefabEntityLink& child : root.prefabLink.entities)
            if (IsMember(level, root, child)) children.push_back(child.entityID);

        level.GetEntity(root.id)->prefabLink = {};
        Detach(level, children);
        RefreshAmong(level, children);
    }

    void RevertOverride(Level& level, Entity& instance, const std::string& path) {
        const Entity* root = RootOfInstance(level, instance);
        const Level* prefab = root != nullptr ? Get(root->prefabLink.prefab) : nullptr;
        if (prefab == nullptr) return;

        const ID rootID = root->id;
        Refresh(level, rootID, *prefab);
        std::erase(instance.prefabLink.overrides, path);
        Sync(level, rootID, *prefab);
    }

    void RevertAll(Level& level, Entity& instance) {
        const Entity* root = RootOfInstance(level, instance);
        const Level* prefab = root != nullptr ? Get(root->prefabLink.prefab) : nullptr;
        if (prefab == nullptr) return;

        const ID rootID = root->id;
        const bool whole = instance.id == rootID;

        std::vector<PrefabEntityLink> members = MembersOf(level, *root, *prefab);
        if (!whole) std::erase_if(members, [&](const PrefabEntityLink& member) { return member.entityID != instance.id; });

        // Components added on the instance go; removed ones come back.
        for (const PrefabEntityLink& member : members)
            ForEachComponentType([&]<typename T>(T*) {
                if constexpr (IsSingleComponent<T>) return;
                Entity& entity = *level.GetEntity(member.entityID);
                for (const std::uint64_t id : InstancesOf<T>(level, entity.id))
                    if (FindLinkByInstanceID(entity.prefabLink, Traits<T>::bit, id) == nullptr) RemoveInstance<T>(level, entity, id);
            });

        Refresh(level, rootID, *prefab);
        for (const PrefabEntityLink& member : members) {
            level.GetEntity(member.entityID)->prefabLink.overrides.clear();
            level.GetEntity(member.entityID)->prefabLink.removed.clear();
        }
        if (whole) {
            Entity& top = *level.GetEntity(rootID);
            std::erase_if(top.prefabLink.entities, [&](const PrefabEntityLink& child) { return !IsMember(level, top, child); });
        }
        Sync(level, rootID, *prefab);

        // So do added children, now that the prefab's own are back in place.
        if (whole)
            for (const ID id : AddedEntities(level, rootID)) level.DestroyEntity(id);
    }
}

namespace Prefab {
    const char* ComponentKey(const int componentType) {
        const char* key = "";
        WithComponentType(componentType, [&]<typename T>(T*) { key = Traits<T>::key; });
        return key;
    }

    std::uint64_t PrefabInstanceIDOf(const Entity& instance, const int componentType, const std::uint64_t instanceID) {
        const PrefabComponentLink* link = FindLinkByInstanceID(instance.prefabLink, componentType, instanceID);
        return link != nullptr ? link->prefabInstanceID : 0;
    }

    std::vector<std::string> ComponentOverrides(const Level& level, const Entity& instance, const int componentType,
                                                const std::uint64_t instanceID) {
        std::vector<std::string> fields;

        const PrefabComponentLink* link = FindLinkByInstanceID(instance.prefabLink, componentType, instanceID);
        const Entity* root = link != nullptr ? RootOfInstance(level, instance) : nullptr;
        const Level* prefab = root != nullptr ? Get(instance.prefabLink.prefab) : nullptr;
        if (prefab == nullptr) return fields;

        WithComponentType(componentType, [&]<typename T>(T*) {
            const T* instanceComponent = FindInstance<T>(level, instanceID);
            const T* found = FindInstance<T>(*prefab, link->prefabInstanceID);
            if (instanceComponent == nullptr || found == nullptr) return;

            const bool child = instance.prefabLink.IsChild();
            const T prefabComponent = Comparable(*prefab, found->ownerID, child, *found);
            const std::string prefix = ComponentPath(Traits<T>::key, link->prefabInstanceID, "");

            ForEachField(Traits<T>::key, link->prefabInstanceID,
                ComparableJson(Comparable(level, instance.id, child, *instanceComponent, prefabComponent), MakeIdMap(level, root->id, *prefab, true)),
                ComparableJson(prefabComponent, MakeSelfMap(*prefab)),
                [&](const std::string& path, const json& instanceValue, const json& prefabValue) {
                    if (instanceValue != prefabValue) fields.push_back(path.substr(prefix.size()));
                }, &IsInstanceOwnedField<T>, child);
        });

        return fields;
    }

    std::vector<std::string> EntityOverrides(const Level& level, const Entity& instance) {
        const Entity* root = RootOfInstance(level, instance);
        const Level* prefab = root != nullptr ? Get(root->prefabLink.prefab) : nullptr;
        if (prefab == nullptr) return {};

        const bool child = instance.prefabLink.IsChild();
        const Entity* prefabEntity = child ? prefab->GetEntity(instance.prefabLink.prefabEntityID) : &RootOf(*prefab);
        if (prefabEntity == nullptr) return {};

        return EntityFieldOverrides(instance, *prefabEntity, child, MakeIdMap(level, root->id, *prefab, true), MakeSelfMap(*prefab));
    }

    std::vector<RemovedEntity> RemovedEntities(const Level& level, const Entity& instance) {
        std::vector<RemovedEntity> removed;
        const Level* prefab = Get(instance.prefabLink.prefab);
        if (prefab == nullptr || instance.prefabLink.IsChild()) return removed;

        const auto isRemoved = [&](const ID prefabID) {
            const PrefabEntityLink* child = FindChild(instance.prefabLink, prefabID);
            return child != nullptr && !IsMember(level, instance, *child);
        };

        for (const PrefabEntityLink& child : instance.prefabLink.entities) {
            const Entity* entity = prefab->GetEntity(child.prefabEntityID);
            if (entity != nullptr && isRemoved(entity->id) && !isRemoved(entity->parentID)) removed.push_back({entity->id, entity->name});
        }
        return removed;
    }

    void RestoreEntity(Level& level, Entity& instance, const ID prefabEntityID) {
        const Level* prefab = Get(instance.prefabLink.prefab);
        if (prefab == nullptr || instance.prefabLink.IsChild()) return;

        const ID rootID = instance.id;
        Refresh(level, rootID, *prefab);

        // With everything under it. Forgotten, they are new again for Sync.
        std::vector<ID> back = prefab->WithEntityDescendants({prefabEntityID});
        std::erase_if(instance.prefabLink.entities, [&](const PrefabEntityLink& child) {
            return std::ranges::find(back, child.prefabEntityID) != back.end() && !IsMember(level, instance, child);
        });
        Sync(level, rootID, *prefab);
    }

    namespace {
        // The instance the entity is part of and its prefab, or an error.
        const Level* PrefabFor(const Level& level, const Entity& entity, ID& rootID, std::string* errorMessage) {
            const Entity* root = RootOfInstance(level, entity);
            const Level* prefab = root != nullptr ? Get(root->prefabLink.prefab) : nullptr;
            if (prefab == nullptr) {
                if (errorMessage) *errorMessage = "The prefab " + entity.prefabLink.prefab + " could not be loaded.";
                return nullptr;
            }
            rootID = root->id;
            return prefab;
        }
    }

    bool ApplyOverride(Level& level, Entity& instance, const std::string& path, std::string* errorMessage) {
        ID rootID = INVALID_ID;
        const Level* prefab = PrefabFor(level, instance, rootID, errorMessage);
        if (prefab == nullptr) return false;

        Edit edit(level, rootID, *prefab);
        edit.ApplyPath(instance.id, path, MakeApplyMap(level, rootID, edit.edited));
        return edit.Save(errorMessage);
    }

    bool ApplyComponent(Level& level, Entity& instance, const int componentType, const std::uint64_t instanceID,
                        std::string* errorMessage) {
        ID rootID = INVALID_ID;
        const Level* prefab = PrefabFor(level, instance, rootID, errorMessage);
        if (prefab == nullptr) return false;

        const SavedLinks before(level, rootID);
        Edit edit(level, rootID, *prefab);

        WithComponentType(componentType, [&]<typename T>(T*) {
            std::optional<PrefabComponentLink> link;
            if (const PrefabComponentLink* found = FindLinkByInstanceID(instance.prefabLink, componentType, instanceID)) link = *found;
            else if constexpr (!IsSingleComponent<T>) {
                if (FindInstance<T>(level, instanceID) != nullptr) link = edit.AddComponent<T>(instance.id, instanceID);
            }
            if (link) edit.CopyFields<T>(instance.id, *link, {}, MakeApplyMap(level, rootID, edit.edited));
        });

        if (edit.Save(errorMessage)) return true;
        before.Restore(level);
        return false;
    }

    void RevertComponent(Level& level, Entity& instance, const int componentType, const std::uint64_t instanceID) {
        const Entity* root = RootOfInstance(level, instance);
        const Level* prefab = root != nullptr ? Get(root->prefabLink.prefab) : nullptr;
        if (prefab == nullptr) return;

        const PrefabComponentLink* found = FindLinkByInstanceID(instance.prefabLink, componentType, instanceID);

        if (found == nullptr) {
            WithComponentType(componentType, [&]<typename T>(T*) {
                if constexpr (!IsSingleComponent<T>) RemoveInstance<T>(level, instance, instanceID);
            });
            return;
        }

        const ID rootID = root->id;
        const std::string prefix = ComponentPath(ComponentKey(componentType), found->prefabInstanceID, "");
        Refresh(level, rootID, *prefab);
        std::erase_if(instance.prefabLink.overrides, [&](const std::string& path) { return path.starts_with(prefix); });
        Sync(level, rootID, *prefab);
    }

    void RestoreComponent(Level& level, Entity& instance, const int componentType, const std::uint64_t prefabInstanceID) {
        const Entity* root = RootOfInstance(level, instance);
        const Level* prefab = root != nullptr ? Get(root->prefabLink.prefab) : nullptr;
        if (prefab == nullptr) return;

        const ID rootID = root->id;
        Refresh(level, rootID, *prefab);
        std::erase(instance.prefabLink.removed, PrefabRemovedComponent{componentType, prefabInstanceID});
        Sync(level, rootID, *prefab);
    }

    bool ApplyAddedEntity(Level& level, const ID entityID, std::string* errorMessage) {
        CleanLinks(level);

        // With what it needs to be under, and everything added under it.
        const Entity* entity = level.GetEntity(entityID);
        const ID rootID = entity != nullptr ? AddedTo(level, *entity) : INVALID_ID;
        if (rootID == INVALID_ID) {
            if (errorMessage) *errorMessage = "the entity isn't under a prefab instance";
            return false;
        }

        ID ignored = INVALID_ID;
        const Level* prefab = PrefabFor(level, *level.GetEntity(rootID), ignored, errorMessage);
        if (prefab == nullptr) return false;

        std::vector<ID> ids = AddedEntities(level, rootID);
        std::erase_if(ids, [&](const ID id) { return !level.IsEntityAncestor(entityID, id) && !level.IsEntityAncestor(id, entityID); });

        const SavedLinks before(level, rootID);
        Edit edit(level, rootID, *prefab);
        if (edit.AddEntities(ids, errorMessage) && edit.Save(errorMessage)) return true;
        before.Restore(level);
        return false;
    }

    bool ApplyAll(Level& level, Entity& instance, std::string* errorMessage) {
        CleanLinks(level);

        ID rootID = INVALID_ID;
        const Level* prefab = PrefabFor(level, instance, rootID, errorMessage);
        if (prefab == nullptr) return false;

        const ID instanceID = instance.id;
        const bool whole = instanceID == rootID;
        const SavedLinks before(level, rootID);

        Refresh(level, rootID, *prefab);
        Edit edit(level, rootID, *prefab);

        // Added children become the prefab's.
        const std::vector<ID> added = whole ? AddedEntities(level, rootID) : std::vector<ID>{};
        std::vector<PrefabEntityLink> members = MembersOf(level, *level.GetEntity(rootID), *prefab);
        if (!whole) std::erase_if(members, [&](const PrefabEntityLink& member) { return member.entityID != instanceID; });

        if (!edit.AddEntities(added, errorMessage)) {
            before.Restore(level);
            return false;
        }

        // Added components: every one first, so they can point at each other.
        std::vector<std::pair<ID, PrefabComponentLink>> addedComponents;
        for (const PrefabEntityLink& member : members)
            ForEachComponentType([&]<typename T>(T*) {
                if constexpr (!IsSingleComponent<T>) {
                    for (const std::uint64_t id : InstancesOf<T>(level, member.entityID))
                        if (FindLinkByInstanceID(level.GetEntity(member.entityID)->prefabLink, Traits<T>::bit, id) == nullptr)
                            addedComponents.emplace_back(member.entityID, edit.AddComponent<T>(member.entityID, id));
                }
            });

        const IdMap map = MakeApplyMap(level, rootID, edit.edited);
        for (const auto& [entityID, link] : addedComponents)
            WithComponentType(link.componentType, [&]<typename T>(T*) { edit.CopyFields<T>(entityID, link, {}, map); });

        for (const PrefabEntityLink& member : members)
            for (const std::string& path : std::vector<std::string>(level.GetEntity(member.entityID)->prefabLink.overrides))
                edit.ApplyPath(member.entityID, path, map);

        // Removed on the instance: removed from the prefab, and nothing left
        // to remember.
        for (const PrefabEntityLink& member : members) {
            for (const PrefabRemovedComponent& removed : level.GetEntity(member.entityID)->prefabLink.removed)
                WithComponentType(removed.componentType, [&]<typename T>(T*) {
                    if constexpr (!IsSingleComponent<T>)
                        if (FindInstance<T>(edit.edited, removed.prefabInstanceID) != nullptr)
                            RemoveInstance<T>(edit.edited, *edit.edited.GetEntity(member.prefabEntityID), removed.prefabInstanceID);
                });
            level.GetEntity(member.entityID)->prefabLink.removed.clear();
        }

        if (whole) {
            Entity& root = *level.GetEntity(rootID);
            std::erase_if(root.prefabLink.entities, [&](const PrefabEntityLink& child) {
                if (IsMember(level, root, child)) return false;

                if (const Entity* gone = edit.edited.GetEntity(child.prefabEntityID)) {
                    const ID parentID = gone->parentID;
                    for (const ID childID : edit.edited.GetEntityChildren(child.prefabEntityID)) edit.placement.Reparent(childID, parentID);
                    edit.edited.DestroyEntity(child.prefabEntityID);
                }
                return true;
            });
        }

        if (edit.Save(errorMessage)) return true;
        before.Restore(level);
        return false;
    }
}
