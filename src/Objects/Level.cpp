//
// Created by berke on 5/26/2026.
//

#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Engine/BuildVariant.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Objects/ComponentRegistry.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/UISystem.hpp"

#include <algorithm>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <tuple>

#include <spdlog/spdlog.h>

namespace {
    ID EntityIDOf(const Entity& entity) { return entity.id; }
}

Entity* Level::GetEntity(const ID entityID) {
    const size_t index = entityIndexCache.Find(entities, entityID, EntityIDOf);
    return index == VectorIndexCache<ID>::npos ? nullptr : &entities[index];
}

const Entity* Level::GetEntity(const ID entityID) const {
    const size_t index = entityIndexCache.Find(entities, entityID, EntityIDOf);
    return index == VectorIndexCache<ID>::npos ? nullptr : &entities[index];
}

namespace {
    // Once per object and level switch, so a script reading it every frame
    // doesn't flood the log.
    void WarnStaleHandle(const char* kind, const ID id, const std::uint32_t epoch) {
        static std::set<std::tuple<std::string, ID, std::uint32_t>> warned;
        if (!warned.emplace(kind, id, epoch).second) return;

        spdlog::warn("A script used {} #{} from an earlier level. It wasn't carried into this level "
                     "(Persist Between Levels is off), so it is treated as gone.", kind, id);
    }
}

Entity* Level::GetEntityForHandle(const ID entityID, const std::uint32_t epoch) {
    Entity* entity = GetEntity(entityID);
    if (epoch == LevelEpoch::current || entityID == INVALID_ID) return entity;
    if (entity != nullptr && entity->sinceEpoch <= epoch) return entity;

    WarnStaleHandle("entity", entityID, epoch);
    return nullptr;
}

bool Level::IsEntityHandleCurrent(const ID entityID, const std::uint32_t epoch) const {
    // Made in this level: nothing of an earlier level can be behind it.
    if (epoch == LevelEpoch::current || entityID == INVALID_ID) return true;

    const Entity* entity = GetEntity(entityID);
    if (entity != nullptr && entity->sinceEpoch <= epoch) return true;

    WarnStaleHandle("entity", entityID, epoch);
    return false;
}

bool Level::IsGeometryHandleCurrent(const std::uint32_t epoch, const char* kind, const ID id) const {
    if (epoch >= geometryEpoch) return true;

    WarnStaleHandle(kind, id, epoch);
    return false;
}

bool Level::IsUIHidden(const ID entityID) const {
    if (hiddenUILayouts.empty()) return false;

    const Entity* entity = GetEntity(entityID);
    return entity != nullptr && entity->layoutID != 0 && std::ranges::find(hiddenUILayouts, entity->layoutID) != hiddenUILayouts.end();
}

ID Level::CreateEntity(const bool uiEntity) {
    Entity entity;
    entity.id = nextEntityID++;
    entity.sinceEpoch = LevelEpoch::current;
    entity.name = "Entity";
    entity.attachedLevelId = id;

    entities.push_back(entity);
    entityIndexCache.Set(entity.id, entities.size() - 1);

    const ID newId = entity.id;

    if (uiEntity) [[unlikely]] {
        ui_transforms.Add(newId);
        GetEntity(newId)->componentsMask.set(CMP_UI_TRANSFORM);
    }
    else [[likely]] {
        transforms.Add(newId);
        GetEntity(newId)->componentsMask.set(CMP_TRANSFORM);
    }

    return newId;
}

namespace {
    // Runtime-only state a copy starts without. Everything else is copied.
    template<typename T>
    void ResetCopiedRuntimeState(T&) {}

    void ResetCopiedRuntimeState(ComponentAudioSource& audio) {
        audio.name.clear(); // names the original's OpenAL source; the copy gets its own when started
        audio.isHeld = false;
        audio.applied = {};
    }

    void ResetCopiedRuntimeState(ComponentPlayerController& controller) {
        controller.isActive = false; // the original stays the active one
        controller.velocity = {};
        controller.currentSpeed = 0.0f;
        controller.currentEyeHeight = 0.0f;
        controller.viewBobTime = 0.0f;
        controller.viewBobCurrent = 0.0f;
        controller.viewBobOffset = 0.0f;
        controller.secondsSinceGrounded = 1000.0f;
        controller.jumpedSinceGrounded = false;
        controller.jumpRising = false;
        controller.airJumpsUsed = 0;
        controller.crouchAmount = 0.0f;
        controller.crouchToggled = false;
        controller.crouchScale = 1.0f;
        controller.landedSpeed = 0.0f;
        controller.viewEffects = {};
        controller.cameraReach = -1.0f;
        controller.isMoving = false;
        controller.isRunning = false;
        controller.shownAnimation = 0;
    }

    void ResetCopiedRuntimeState(ComponentCollider& collider) {
        collider.heightScale = 1.0f; // the copy starts standing
    }

    void ResetCopiedRuntimeState(ComponentCamera& camera) {
        camera.isActive = false; // the original stays the active one
        camera.stepOffsetY = 0.0f;
        camera.stepOffsetSpeed = 0.0f;
    }

    void ResetCopiedRuntimeState(ComponentRigidbody& rigidbody) {
        rigidbody.velocity = {};
        rigidbody.isGrounded = false;
        rigidbody.slideNormal = {};
        rigidbody.steppedThisFrame = 0.0f;
        rigidbody.landedSpeedThisFrame = 0.0f;
    }

    void ResetCopiedRuntimeState(ComponentUITransform& transform) {
        transform.resolvedPosition = {};
        transform.resolvedSize = {};
        transform.resolvedRotation = 0.0f;
        transform.resolvedOpacity = 1.0f;
    }

    void ResetCopiedRuntimeState(ComponentUIToggle& toggle) {
        toggle.hovered = false;
        toggle.pressed = false;
        toggle.started = false;
    }

    void ResetCopiedRuntimeState(ComponentUIButton& button) {
        button.hovered = false;
        button.pressed = false;
    }

    void ResetCopiedRuntimeState(ComponentFlipbook& flipbook) {
        flipbook.currentEntryID = 0;
        flipbook.currentFrame = 0;
        flipbook.frameTime = 0.0f;
        flipbook.pingPongDirection = 1;
        flipbook.playing = false;
        flipbook.applyPending = false;
        flipbook.eventPending = false;
        flipbook.started = flipbook.controlled = false;
    }

    void ResetCopiedRuntimeState(ComponentPathfinder& pathfinder) {
        pathfinder.moveDirection = 8;
        pathfinder.facingOctant = 8;
        pathfinder.moveTimer = pathfinder.turnTimer = pathfinder.pauseTimer = 0.0f;
        pathfinder.stuckTimer = pathfinder.blockedCooldown = pathfinder.expectedStep = 0.0f;
        pathfinder.pushX = pathfinder.pushZ = 0.0f;
        pathfinder.driving = pathfinder.arrived = pathfinder.moving = pathfinder.stuck = false;
    }

    void ResetCopiedRuntimeState(ComponentMonsterAI& ai) {
        ai.state = MonsterAIState::IDLE;
        ai.targetID = INVALID_ID;
        ai.lookTimer = ai.chaseTimer = ai.reactionLeft = ai.lockLeft = ai.attackLeft = 0.0f;
        ai.justAttacked = ai.justHit = ai.started = ai.flipbookWasPlaying = false;
        ai.animation = MonsterAIAnimation::NONE;
        ai.beforeAttackFlipbook.clear();
    }

    void ResetCopiedRuntimeState(ComponentParticleEmitter& emitter) {
        emitter.started = false;
        emitter.clock = {};
    }

    void ResetCopiedRuntimeState(ComponentModelAnimation& animation) {
        animation.currentClip.clear();
        animation.currentEntryID = 0;
        animation.time = 0.0f;
        animation.direction = 1;
        animation.playing = animation.atStart = animation.started = animation.controlled = false;
        animation.poseDirty = true;
        animation.blendRequested = false;
        animation.blendLength = animation.blendElapsed = 0.0f;
        animation.blendFrom.clear();
        animation.shownPose.clear();
    }

    void ResetCopiedRuntimeState(ComponentModel& model) {
        model.pose.clear();
    }

    // The owner's component instance IDs (script instance IDs for scripts), in order.
    template<typename Storage>
    std::vector<std::uint64_t> OwnerInstanceIDs(const Storage& storage, const ID owner) {
        const auto& ids = storage.InstancesOf(owner);
        return {ids.begin(), ids.end()};
    }

    std::vector<std::uint64_t> OwnerInstanceIDs(const ScriptComponentStorage& storage, const ID owner) {
        std::vector<std::uint64_t> ids;
        for (const ComponentScript& script : storage.components)
            if (script.ownerID == owner) ids.push_back(script.instanceID);
        return ids;
    }

    // Copies every component of one type, in order, each with a new instance ID.
    template<typename Storage>
    void CopyComponents(Storage& storage, const ID from, const ID to, ComponentMask& mask, const int bit) {
        const std::vector<ComponentInstanceID> instances = storage.InstancesOf(from);
        for (const ComponentInstanceID instanceID : instances) {
            auto component = *storage.GetInstance(instanceID); // copy first: inserting can reallocate
            component.ownerID = to;
            component.instanceID = INVALID_COMPONENT_INSTANCE_ID;
            ResetCopiedRuntimeState(component);
            storage.InsertLoaded(component);
            mask.set(bit);
        }
    }
}

// Create entity through copy-paste. Copies every component (all instances of
// each type) whole, minus runtime-only state - see ResetCopiedRuntimeState.
ID Level::CreateEntity(Entity& copy) {
    Entity entity;
    entity.id = nextEntityID++;
    entity.name = copy.name + "Copy";
    entity.SetFlag(Entity::EntityFlag::ENABLED, copy.HasFlag(Entity::EntityFlag::ENABLED));
    entity.SetFlag(Entity::EntityFlag::PERSISTENT, copy.HasFlag(Entity::EntityFlag::PERSISTENT));
    entity.SetFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS, copy.HasFlag(Entity::EntityFlag::AFFECTED_BY_POST_SHADERS));
    entity.persistenceKey = copy.persistenceKey;
    entity.layoutID = copy.layoutID;
    entity.sinceEpoch = LevelEpoch::current;
    entity.attachedLevelId = id;
    entity.tagIds = copy.tagIds;
    entity.state = copy.state;
    entity.SetFlag(Entity::EntityFlag::SAVE_STATE, copy.HasFlag(Entity::EntityFlag::SAVE_STATE));
    entity.dispatches = copy.dispatches;
    entity.events = copy.events;

    // Under the same parent. Measured against it at the next update, from
    // wherever the copy is put by then.
    entity.parentID = copy.parentID;

    // Runtime-only: the copy's events haven't fired yet.
    for (Event& event : entity.events) event.triggerCount = 0;

    // A copy of a snapped entity is snapped to the same wall too (see
    // WallSnap::Enforce, which puts it on the wall). Editor only.
    if (!BuildVariant::IsStandalone()) {
        if (const auto snap = wallSnaps.find(copy.id); snap != wallSnaps.end()) {
            const WallSnapData data = snap->second; // the insert below can rehash
            wallSnaps[entity.id] = data;
        }
        if (floorSnapOff.contains(copy.id)) floorSnapOff.insert(entity.id);
    }

    CopyComponents(transforms, copy.id, entity.id, entity.componentsMask, CMP_TRANSFORM);
    CopyComponents(sprites, copy.id, entity.id, entity.componentsMask, CMP_SPRITE);
    CopyComponents(audioSources, copy.id, entity.id, entity.componentsMask, CMP_AUDIO_SOURCE);
    CopyComponents(playerControllers, copy.id, entity.id, entity.componentsMask, CMP_PLAYER_CONTROLLER);
    CopyComponents(cameras, copy.id, entity.id, entity.componentsMask, CMP_CAMERA);
    CopyComponents(colliders, copy.id, entity.id, entity.componentsMask, CMP_COLLIDER);
    CopyComponents(rigidbodies, copy.id, entity.id, entity.componentsMask, CMP_RIGIDBODY);
    CopyComponents(models, copy.id, entity.id, entity.componentsMask, CMP_MODEL);
    CopyComponents(flipbooks, copy.id, entity.id, entity.componentsMask, CMP_FLIPBOOK);
    CopyComponents(pathfinders, copy.id, entity.id, entity.componentsMask, CMP_PATHFINDER);
    CopyComponents(monsterAIs, copy.id, entity.id, entity.componentsMask, CMP_MONSTER_AI);
    CopyComponents(particleEmitters, copy.id, entity.id, entity.componentsMask, CMP_PARTICLE_EMITTER);
    CopyComponents(modelAnimations, copy.id, entity.id, entity.componentsMask, CMP_MODEL_ANIMATION);
    CopyComponents(lights, copy.id, entity.id, entity.componentsMask, CMP_LIGHT);
    CopyComponents(ui_transforms, copy.id, entity.id, entity.componentsMask, CMP_UI_TRANSFORM);
    CopyComponents(ui_sprites, copy.id, entity.id, entity.componentsMask, CMP_UI_SPRITE);
    CopyComponents(ui_texts, copy.id, entity.id, entity.componentsMask, CMP_UI_TEXT);
    CopyComponents(ui_buttons, copy.id, entity.id, entity.componentsMask, CMP_UI_BUTTON);
    CopyComponents(ui_toggles, copy.id, entity.id, entity.componentsMask, CMP_UI_TOGGLE);

    // A copied flipbook still names the original's sprite (a UI Sprite on a
    // UI entity). Point it at the copy's sprite in the same position instead.
    {
        const bool uiEntity = ui_transforms.Has(copy.id);
        const std::vector<ComponentInstanceID> originalSprites =
            uiEntity ? ui_sprites.InstancesOf(copy.id) : sprites.InstancesOf(copy.id);
        const std::vector<ComponentInstanceID> copiedSprites =
            uiEntity ? ui_sprites.InstancesOf(entity.id) : sprites.InstancesOf(entity.id);

        for (ComponentFlipbook* flipbook : flipbooks.GetAll(entity.id)) {
            const auto it = std::ranges::find(originalSprites, flipbook->spriteInstanceID);
            const size_t index = static_cast<size_t>(it - originalSprites.begin());

            flipbook->spriteInstanceID = index < copiedSprites.size()
                ? copiedSprites[index]
                : INVALID_COMPONENT_INSTANCE_ID;
        }
    }

    // The same for a copied model animation and the original's model.
    {
        const std::vector<ComponentInstanceID> originalModels = models.InstancesOf(copy.id);
        const std::vector<ComponentInstanceID> copiedModels = models.InstancesOf(entity.id);

        for (ComponentModelAnimation* animation : modelAnimations.GetAll(entity.id)) {
            const size_t index = static_cast<size_t>(std::ranges::find(originalModels, animation->modelInstanceID) - originalModels.begin());
            animation->modelInstanceID = index < copiedModels.size() ? copiedModels[index] : INVALID_COMPONENT_INSTANCE_ID;
        }
    }

    // Copies every attached script (not just the first), each getting its
    // own new instance ID via AddScript()/ScriptComponentStorage::Add - see
    // the class-level comment on Entity-to-script duplication. Public
    // field values are copied as-is; an Entity/Behaviour reference field
    // that pointed at `copy` itself still points at the original entity
    // after duplication rather than being remapped to the new copy - the
    // same "self-reference doesn't retarget" caveat most engines have for
    // duplicate/copy-paste.
    // Copied by value first: AddScript grows the script storage, which
    // would leave pointers to the originals dangling.
    std::vector<ComponentScript> originalScripts;
    for (const ComponentScript* originalScript : copy.GetScripts()) originalScripts.push_back(*originalScript);

    for (const ComponentScript& originalScript : originalScripts) {
        ComponentScript& s = entity.AddScript();

        s.fileName = originalScript.fileName;
        s.enabled = originalScript.enabled;
        s.publicValues = originalScript.publicValues;
        s.schemaHash = originalScript.schemaHash;
        s.takeFromLevelCopy = originalScript.takeFromLevelCopy;
    }

    // A copy of a prefab instance is an instance too, with the same
    // overrides. Components were copied in order, so the n-th copy of each
    // type stands in for the n-th original.
    if (copy.prefabLink.IsInstance()) {
        entity.prefabLink = copy.prefabLink;

        auto remap = [&](const int type, const std::vector<std::uint64_t>& from, const std::vector<std::uint64_t>& to) {
            for (PrefabComponentLink& link : entity.prefabLink.components) {
                if (link.componentType != type) continue;
                const auto it = std::ranges::find(from, link.instanceID);
                if (it != from.end() && static_cast<size_t>(it - from.begin()) < to.size())
                    link.instanceID = to[static_cast<size_t>(it - from.begin())];
            }
        };

#define REMAP_PREFAB_LINKS(Type, Bit, Storage, LabelKey) remap(Bit, OwnerInstanceIDs(Storage, copy.id), OwnerInstanceIDs(Storage, entity.id));
        TILKY_COMPONENTS(REMAP_PREFAB_LINKS)
#undef REMAP_PREFAB_LINKS
    }

    entities.push_back(entity);
    entityIndexCache.Set(entity.id, entities.size() - 1);

    return entity.id;
}

void Level::DestroyEntity(const ID entityID) {
    if (entityID == INVALID_ID) return;

    for (Sector& sector : sectors) std::erase(sector.entitiesInside, entityID);

    colliders.RemoveAll(entityID);
    rigidbodies.RemoveAll(entityID);

    sprites.RemoveAll(entityID);
    models.RemoveAll(entityID);
    flipbooks.RemoveAll(entityID);
    pathfinders.RemoveAll(entityID);
    monsterAIs.RemoveAll(entityID);
    particleEmitters.RemoveAll(entityID);
    modelAnimations.RemoveAll(entityID);
    lights.RemoveAll(entityID);
    audioSources.RemoveAll(entityID);
    scripts.RemoveAll(entityID);
    playerControllers.RemoveAll(entityID);
    cameras.RemoveAll(entityID);
    transforms.RemoveAll(entityID);

    // UI components.
    ui_sprites.RemoveAll(entityID);
    ui_texts.RemoveAll(entityID);
    ui_buttons.RemoveAll(entityID);
    ui_toggles.RemoveAll(entityID);
    ui_transforms.RemoveAll(entityID);

    std::erase_if(entities, [entityID](const Entity& entity) {
        return entity.id == entityID;
    });
    entityIndexCache.Clear();
}

void Level::ActivateCamera(const ComponentCamera& camera) {
    const ComponentInstanceID instanceID = camera.instanceID;
    for (ComponentCamera& other : cameras.components) other.isActive = other.instanceID == instanceID;
}

void Level::ActivatePlayerController(const ComponentPlayerController& controller) {
    const ComponentInstanceID instanceID = controller.instanceID;
    for (ComponentPlayerController& other : playerControllers.components)
        other.isActive = other.instanceID == instanceID;
}

namespace {
    template<typename Storage>
    void SetOwnerEnabled(Storage& storage, const ID ownerID, const bool enabled) {
        for (const ComponentInstanceID instanceID : storage.InstancesOf(ownerID))
            storage.GetInstance(instanceID)->ownerEnabled = enabled;
    }
}

void Level::SetEntityEnabled(Entity& entity, const bool enabled) {
    entity.SetFlag(Entity::EntityFlag::ENABLED, enabled);
    const ID entityID = entity.id;
    ApplyEntityEnabled(entity);

    // Its children are in or out of the game with it.
    for (const ID childID : GetEntityDescendants(entityID))
        if (Entity* child = GetEntity(childID)) ApplyEntityEnabled(*child);
}

void Level::ApplyEntityEnabled(Entity& entity) {
    // Its own flag and every parent's: a disabled parent takes it out too.
    const bool enabled = IsEntityActive(entity);

    SetOwnerEnabled(sprites, entity.id, enabled);
    SetOwnerEnabled(audioSources, entity.id, enabled);
    SetOwnerEnabled(playerControllers, entity.id, enabled);
    SetOwnerEnabled(cameras, entity.id, enabled);
    SetOwnerEnabled(rigidbodies, entity.id, enabled);
    SetOwnerEnabled(models, entity.id, enabled);
    SetOwnerEnabled(flipbooks, entity.id, enabled);
    SetOwnerEnabled(pathfinders, entity.id, enabled);
    SetOwnerEnabled(monsterAIs, entity.id, enabled);
    SetOwnerEnabled(particleEmitters, entity.id, enabled);
    SetOwnerEnabled(modelAnimations, entity.id, enabled);
    SetOwnerEnabled(lights, entity.id, enabled);
    SetOwnerEnabled(ui_sprites, entity.id, enabled);
    SetOwnerEnabled(ui_texts, entity.id, enabled);
    SetOwnerEnabled(ui_buttons, entity.id, enabled);
    SetOwnerEnabled(ui_toggles, entity.id, enabled);

    // Through the storage, which moves them in or out of physics. That
    // reorders `components` but not the owner's instance list.
    for (const ComponentInstanceID instanceID : colliders.InstancesOf(entity.id))
        colliders.SetOwnerEnabled(instanceID, enabled);

    entity.SetFlag(Entity::EntityFlag::APPLIED_ENABLED, enabled);
}

void Level::SyncEntityEnabledStates() {
    for (Entity& entity : entities) {
        // A parent's flag written directly changes its children's state too.
        const bool active = IsEntityActive(entity);
        if (!active || active != entity.HasFlag(Entity::EntityFlag::APPLIED_ENABLED)) ApplyEntityEnabled(entity);
    }
}

void Level::ApplyAllEntityEnabled() {
    for (Entity& entity : entities) ApplyEntityEnabled(entity);
}

void Level::DestroyEntity(const Entity& entity) {
    DestroyEntity(entity.id);
}

// ---- Entity parenting ------------------------------------------------------

namespace {
    // A chain longer than this is a cycle (SetEntityParent refuses those,
    // but a hand-edited file could hold one).
    constexpr int MAX_PARENT_DEPTH = 256;

    struct WorldTRS {
        Vector3 position;
        Quaternion rotation;
        Vector3 scale;

        [[nodiscard]] bool operator==(const WorldTRS& other) const {
            return position == other.position && rotation == other.rotation && scale == other.scale;
        }
    };

    WorldTRS ReadTRS(const ComponentTransform& transform) {
        return {transform.position, transform.rotation, transform.scale};
    }

    Vector3 Multiply(const Vector3& a, const Vector3& b) {
        return {a.x * b.x, a.y * b.y, a.z * b.z};
    }

    // a / b per axis; `fallback`'s axis where b's is 0 (a parent scaled to
    // nothing can't tell where its child was).
    Vector3 Divide(const Vector3& a, const Vector3& b, const Vector3& fallback) {
        return {
            b.x != 0.0f ? a.x / b.x : fallback.x,
            b.y != 0.0f ? a.y / b.y : fallback.y,
            b.z != 0.0f ? a.z / b.z : fallback.z
        };
    }

    // Parent then local: the local offset is scaled and turned by the
    // parent, rotations and scales combine.
    WorldTRS Compose(const WorldTRS& parent, const Level::LocalTransform& local) {
        return {
            parent.position + QuaternionMath::Rotate(parent.rotation, Multiply(parent.scale, local.position)),
            (parent.rotation * local.rotation).Normalized(),
            Multiply(parent.scale, local.scale)
        };
    }

    // The inverse of Compose.
    Level::LocalTransform Decompose(const WorldTRS& parent, const WorldTRS& world, const Level::LocalTransform& fallback) {
        const Quaternion inverse = parent.rotation.Inversed();
        return {
            Divide(QuaternionMath::Rotate(inverse, world.position - parent.position), parent.scale, fallback.position),
            (inverse * world.rotation).Normalized(),
            Divide(world.scale, parent.scale, fallback.scale)
        };
    }

    Level::LocalTransform LocalOf(const Entity::ParentLink& link) {
        return {link.localPosition, link.localRotation, link.localScale};
    }

    void StoreLocal(Entity::ParentLink& link, const Level::LocalTransform& local) {
        link.localPosition = local.position;
        link.localRotation = local.rotation;
        link.localScale = local.scale;
    }

    void StoreParent(Entity::ParentLink& link, const WorldTRS& parent) {
        link.parentPosition = parent.position;
        link.parentRotation = parent.rotation;
        link.parentScale = parent.scale;
    }

    void StoreWorld(Entity::ParentLink& link, const WorldTRS& world) {
        link.worldPosition = world.position;
        link.worldRotation = world.rotation;
        link.worldScale = world.scale;
    }

    WorldTRS ParentOf(const Entity::ParentLink& link) {
        return {link.parentPosition, link.parentRotation, link.parentScale};
    }

    WorldTRS LastWorldOf(const Entity::ParentLink& link) {
        return {link.worldPosition, link.worldRotation, link.worldScale};
    }

    void WriteTRS(ComponentTransform& transform, const WorldTRS& world) {
        transform.SetPosition(world.position); // marks it dirty: its sector may change
        transform.rotation = world.rotation;
        transform.scale = world.scale;
    }

    // Measures the link from the two transforms as they are now.
    void MeasureLink(Entity& entity, const WorldTRS& parent, const WorldTRS& world) {
        Entity::ParentLink& link = entity.parentLink;
        StoreLocal(link, Decompose(parent, world, {}));
        StoreParent(link, parent);
        StoreWorld(link, world);
        link.linkedParent = entity.parentID;
    }

    // Children lists for every entity that has one.
    std::unordered_map<ID, std::vector<ID>> ChildrenMap(const std::vector<Entity>& entities) {
        std::unordered_map<ID, std::vector<ID>> children;
        for (const Entity& entity : entities)
            if (entity.parentID != INVALID_ID) children[entity.parentID].push_back(entity.id);
        return children;
    }

    void AppendDescendants(const std::unordered_map<ID, std::vector<ID>>& children, const ID entityID,
                           std::vector<ID>& out, std::unordered_set<ID>& seen) {
        const auto it = children.find(entityID);
        if (it == children.end()) return;

        for (const ID childID : it->second) {
            if (!seen.insert(childID).second) continue; // a cycle in a hand-edited file
            out.push_back(childID);
            AppendDescendants(children, childID, out, seen);
        }
    }
}

bool Level::IsEntityActive(const Entity& entity) const {
    const Entity* current = &entity;

    for (int depth = 0; depth < MAX_PARENT_DEPTH; ++depth) {
        if (!current->HasFlag(Entity::EntityFlag::ENABLED)) return false;
        if (current->parentID == INVALID_ID) return true;

        current = GetEntity(current->parentID);
        if (current == nullptr) return true;
    }

    return true;
}

bool Level::IsEntityActive(const ID entityID) const {
    const Entity* entity = GetEntity(entityID);
    return entity != nullptr && IsEntityActive(*entity);
}

bool Level::IsEntityAncestor(const ID ancestor, const ID entityID) const {
    if (ancestor == INVALID_ID) return false;

    ID current = entityID;
    for (int depth = 0; depth < MAX_PARENT_DEPTH && current != INVALID_ID; ++depth) {
        if (current == ancestor) return true;

        const Entity* entity = GetEntity(current);
        if (entity == nullptr) return false;
        current = entity->parentID;
    }

    return false;
}

bool Level::CanParentEntity(const ID childID, const ID parentID) const {
    if (GetEntity(childID) == nullptr) return false;

    // World entities with world entities, UI with UI.
    const bool ui = ui_transforms.Has(childID);
    if (!ui && !transforms.Has(childID)) return false;
    if (parentID == INVALID_ID) return true;
    if (GetEntity(parentID) == nullptr || !(ui ? ui_transforms.Has(parentID) : transforms.Has(parentID))) return false;

    // Not itself, and not under itself.
    return !IsEntityAncestor(childID, parentID);
}

bool Level::SetEntityParent(const ID childID, const ID parentID, const bool keepWorld) {
    if (!CanParentEntity(childID, parentID)) return false;

    Entity* entity = GetEntity(childID);
    if (entity->parentID == parentID) return true;

    if (ui_transforms.Has(childID)) {
        if (keepWorld) UISystem::ReparentInPlace(*this, childID, parentID);
        else entity->parentID = parentID;

        entity->parentLink.linkedParent = INVALID_ID;
    }
    else if (parentID == INVALID_ID) {
        entity->parentID = INVALID_ID;
        entity->parentLink.linkedParent = INVALID_ID;
    }
    else {
        ComponentTransform& transform = *transforms.Get(childID);
        entity->parentID = parentID;

        const WorldTRS parent = ReadTRS(*transforms.Get(parentID));

        if (keepWorld) MeasureLink(*entity, parent, ReadTRS(transform));
        else {
            // Its values now count from the parent.
            const LocalTransform local{transform.position, transform.rotation, transform.scale};
            const WorldTRS world = Compose(parent, local);
            WriteTRS(transform, world);

            Entity::ParentLink& link = entity->parentLink;
            StoreLocal(link, local);
            StoreParent(link, parent);
            StoreWorld(link, world);
            link.linkedParent = parentID;
        }

        anyEntityParented = true;
    }

    // In or out of the game with its new parent.
    ApplyEntityEnabled(*entity);
    for (const ID descendantID : GetEntityDescendants(childID))
        if (Entity* descendant = GetEntity(descendantID)) ApplyEntityEnabled(*descendant);

    return true;
}

std::vector<ID> Level::GetEntityChildren(const ID entityID) const {
    std::vector<ID> children;
    if (entityID == INVALID_ID) return children;

    for (const Entity& entity : entities)
        if (entity.parentID == entityID) children.push_back(entity.id);
    return children;
}

std::vector<ID> Level::GetEntityDescendants(const ID entityID) const {
    std::vector<ID> descendants;
    if (entityID == INVALID_ID || std::ranges::none_of(entities, [](const Entity& entity) { return entity.parentID != INVALID_ID; }))
        return descendants;

    std::unordered_set<ID> seen{entityID};
    AppendDescendants(ChildrenMap(entities), entityID, descendants, seen);
    return descendants;
}

std::vector<ID> Level::WithEntityDescendants(const std::vector<ID>& entityIDs) const {
    std::vector<ID> result;
    std::unordered_set<ID> seen;

    for (const ID id : entityIDs)
        if (seen.insert(id).second) result.push_back(id);

    if (std::ranges::none_of(entities, [](const Entity& entity) { return entity.parentID != INVALID_ID; })) return result;

    const auto children = ChildrenMap(entities);
    for (const ID id : entityIDs) AppendDescendants(children, id, result, seen);
    return result;
}

std::vector<ID> Level::TopmostEntities(const std::vector<ID>& entityIDs) const {
    const std::unordered_set<ID> listed(entityIDs.begin(), entityIDs.end());
    std::vector<ID> result;

    for (const ID id : entityIDs) {
        const Entity* entity = GetEntity(id);
        bool under = false;

        ID current = entity != nullptr ? entity->parentID : INVALID_ID;
        for (int depth = 0; depth < MAX_PARENT_DEPTH && current != INVALID_ID && !under; ++depth) {
            if (listed.contains(current)) under = true;

            const Entity* parent = GetEntity(current);
            current = parent != nullptr ? parent->parentID : INVALID_ID;
        }

        if (!under) result.push_back(id);
    }

    return result;
}

void Level::DestroyEntityAndChildren(const ID entityID) {
    const std::vector<ID> descendants = GetEntityDescendants(entityID);

    DestroyEntity(entityID);
    for (const ID id : descendants) DestroyEntity(id);
}

std::vector<ID> Level::CopyEntityWithChildren(const ID originalID) {
    std::vector<ID> copies;
    if (GetEntity(originalID) == nullptr) return copies;

    const std::vector<ID> descendants = GetEntityDescendants(originalID);

    // CreateEntity can grow the entity list, so copy before calling it.
    Entity root = *GetEntity(originalID);
    copies.push_back(CreateEntity(root));

    std::unordered_map<ID, ID> copied{{originalID, copies.front()}};

    for (const ID id : descendants) {
        const Entity* source = GetEntity(id);
        if (source == nullptr) continue;

        Entity original = *source;
        const ID copyID = CreateEntity(original);
        copied[id] = copyID;
        copies.push_back(copyID);

        Entity& copy = *GetEntity(copyID);
        // A child keeps its name: only the copied top entity is "...Copy".
        copy.name = original.name;

        // Under the parent's copy, measured now while both sit where the
        // originals do, so a move of the top copy takes the children along.
        if (const auto parent = copied.find(original.parentID); parent != copied.end()) {
            copy.parentID = parent->second;

            const ComponentTransform* parentTransform = transforms.Get(parent->second);
            const ComponentTransform* transform = transforms.Get(copyID);
            if (parentTransform != nullptr && transform != nullptr) MeasureLink(copy, ReadTRS(*parentTransform), ReadTRS(*transform));
        }
    }

    // A copied prefab instance is one with the copied children.
    const auto copyOf = [&copied](ID& id) {
        if (const auto it = copied.find(id); it != copied.end()) id = it->second;
    };

    // A copied player sees through its own copy of the camera entity.
    for (const ID id : copies)
        for (ComponentPlayerController* controller : playerControllers.GetAll(id)) copyOf(controller->cameraEntityID);

    bool linkedChildren = false;
    for (const ID id : copies) {
        PrefabLink& link = GetEntity(id)->prefabLink;
        for (PrefabEntityLink& child : link.entities) copyOf(child.entityID);
        copyOf(link.rootID);
        linkedChildren |= link.IsChild();
    }
    // Copied without the rest of its instance.
    if (linkedChildren) {
        Prefab::PointCopiesAtEachOther(*this, copied);
        Prefab::CleanLinks(*this, copies);
    }

    return copies;
}

namespace {
    // One child, its parent already up to date this frame. Idempotent: a
    // second call with nothing moved since changes nothing.
    void StepParentLink(Level& level, Entity& entity, const bool keepMovedChildren) {
        Entity::ParentLink& link = entity.parentLink;

        ComponentTransform* transform = level.transforms.Get(entity.id);
        const ComponentTransform* parentTransform = level.transforms.Get(entity.parentID);
        if (transform == nullptr || parentTransform == nullptr) return;

        const WorldTRS parentNow = ReadTRS(*parentTransform);
        const WorldTRS world = ReadTRS(*transform);

        if (link.linkedParent != entity.parentID) {
            MeasureLink(entity, parentNow, world);
            return;
        }

        // In the game, a body physics moves doesn't follow: it only keeps
        // its place relative to the parent up to date.
        if (!keepMovedChildren) {
            if (const ComponentRigidbody* body = level.rigidbodies.Get(entity.id); body != nullptr && body->ownerEnabled && !body->isStatic) {
                StoreLocal(link, Decompose(parentNow, world, LocalOf(link)));
                StoreParent(link, parentNow);
                StoreWorld(link, world);
                return;
            }
        }

        const WorldTRS parentBefore = ParentOf(link);
        const bool moved = !(world == LastWorldOf(link));
        const bool parentMoved = !(parentNow == parentBefore);

        if (!moved && !parentMoved) return;

        // Where it was put, relative to the parent: as the parent is now (the
        // editor), or as it was when the child was last placed (the game, so
        // the parent's move this frame is added on top).
        if (moved) StoreLocal(link, Decompose(keepMovedChildren ? parentNow : parentBefore, world, LocalOf(link)));

        WorldTRS result = world;
        if (parentMoved && !(moved && keepMovedChildren)) {
            result = Compose(parentNow, LocalOf(link));
            WriteTRS(*transform, result);
        }

        StoreParent(link, parentNow);
        StoreWorld(link, result);
    }
}

void Level::UpdateEntityParenting(const bool keepMovedChildren) {
    bool any = false;

    // A parent is brought up to date before its children.
    const auto update = [&](auto& self, Entity& entity, const int depth) -> void {
        if (entity.parentID == INVALID_ID) {
            entity.parentLink.linkedParent = INVALID_ID;
            return;
        }

        any = true;

        Entity* parent = GetEntity(entity.parentID);
        if (parent == nullptr) {
            // Its parent went without it (destroyed on its own): it stays
            // where it is, without one.
            entity.parentID = INVALID_ID;
            entity.parentLink.linkedParent = INVALID_ID;
            return;
        }

        if (depth < MAX_PARENT_DEPTH) self(self, *parent, depth + 1);
        StepParentLink(*this, entity, keepMovedChildren);
    };

    // By index: nothing here adds or removes entities.
    for (size_t i = 0; i < entities.size(); ++i) update(update, entities[i], 0);

    anyEntityParented = any;
}

void Level::SyncEntityToParent(const ID entityID) {
    if (!anyEntityParented) return;

    std::vector<ID> chain;
    for (ID current = entityID; current != INVALID_ID && chain.size() < MAX_PARENT_DEPTH;) {
        const Entity* entity = GetEntity(current);
        if (entity == nullptr) break;
        chain.push_back(current);
        current = entity->parentID;
    }

    // From the top down, so each parent is current before its child reads it.
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        Entity* entity = GetEntity(*it);
        if (entity != nullptr && entity->parentID != INVALID_ID && GetEntity(entity->parentID) != nullptr)
            StepParentLink(*this, *entity, false);
    }
}

Level::LocalTransform Level::GetEntityLocalTransform(const ID entityID) const {
    const Entity* entity = GetEntity(entityID);
    const ComponentTransform* transform = transforms.Get(entityID);
    if (entity == nullptr || transform == nullptr) return {};

    const ComponentTransform* parentTransform = entity->parentID != INVALID_ID ? transforms.Get(entity->parentID) : nullptr;
    if (parentTransform == nullptr) return {transform->position, transform->rotation, transform->scale};

    // Measured now rather than read from the link: correct even before the
    // link's first update.
    const Entity::ParentLink& link = entity->parentLink;
    const LocalTransform fallback = link.linkedParent == entity->parentID ? LocalOf(link) : LocalTransform{};
    return Decompose(ReadTRS(*parentTransform), ReadTRS(*transform), fallback);
}

void Level::SetEntityLocalTransform(const ID entityID, const LocalTransform& local) {
    Entity* entity = GetEntity(entityID);
    ComponentTransform* transform = transforms.Get(entityID);
    if (entity == nullptr || transform == nullptr) return;

    const ComponentTransform* parentTransform = entity->parentID != INVALID_ID ? transforms.Get(entity->parentID) : nullptr;
    if (parentTransform == nullptr) {
        WriteTRS(*transform, {local.position, local.rotation.Normalized(), local.scale});
        return;
    }

    const WorldTRS parent = ReadTRS(*parentTransform);
    const LocalTransform normalized{local.position, local.rotation.Normalized(), local.scale};
    const WorldTRS world = Compose(parent, normalized);
    WriteTRS(*transform, world);

    Entity::ParentLink& link = entity->parentLink;
    StoreLocal(link, normalized);
    StoreParent(link, parent);
    StoreWorld(link, world);
    link.linkedParent = entity->parentID;
}

void Level::PlaceEntityDescendants(const ID entityID) {
    for (const ID id : GetEntityDescendants(entityID)) {
        const Entity* entity = GetEntity(id);
        if (entity->parentLink.linkedParent == entity->parentID) SetEntityLocalTransform(id, LocalOf(entity->parentLink));
    }
}

Sector* Level::GetSector(const ID sectorID) {
    const auto it = sectorIDToIndex.find(sectorID);
    if (it == sectorIDToIndex.end()) return nullptr;
    return &sectors[it->second];
}

const Sector* Level::GetSector(const ID sectorID) const {
    const auto it = sectorIDToIndex.find(sectorID);
    if (it == sectorIDToIndex.end()) return nullptr;
    return &sectors[it->second];
}

Linedef* Level::GetLinedef(const ID linedefID) {
    const auto it = linedefIDToIndex.find(linedefID);
    if (it == linedefIDToIndex.end() || it->second < 0 || it->second >= static_cast<int>(linedefs.size())) return nullptr;
    return &linedefs[it->second];
}

const Linedef* Level::GetLinedef(const ID linedefID) const {
    const auto it = linedefIDToIndex.find(linedefID);
    if (it == linedefIDToIndex.end() || it->second < 0 || it->second >= static_cast<int>(linedefs.size())) return nullptr;
    return &linedefs[it->second];
}

bool Level::IsSectorAncestor(const ID ancestor, ID sectorID) const {
    // Bounded by the sector count so a corrupted parent loop can't hang us.
    for (size_t steps = 0; sectorID != INVALID_ID && steps <= sectors.size(); ++steps) {
        if (sectorID == ancestor) return true;
        const Sector* sector = GetSector(sectorID);
        if (!sector) return false;
        sectorID = sector->parentID;
    }
    return false;
}

bool Level::SetSectorParent(const ID childID, const ID newParentID) {
    Sector* child = GetSector(childID);
    if (!child) return false;
    if (child->parentID == newParentID) return true;

    if (newParentID != INVALID_ID) {
        if (!GetSector(newParentID)) return false;
        // Covers childID == newParentID too.
        if (IsSectorAncestor(childID, newParentID)) return false;
    }

    if (Sector* oldParent = GetSector(child->parentID)) std::erase(oldParent->children, childID);

    child->parentID = newParentID;

    if (Sector* newParent = GetSector(newParentID)) newParent->children.push_back(childID);

    return true;
}

void Level::RebuildSectorChildren() {
    for (Sector& sector : sectors) sector.children.clear();

    for (Sector& sector : sectors) {
        if (sector.parentID == INVALID_ID) continue;

        Sector* parent = GetSector(sector.parentID);
        if (!parent || parent == &sector) {
            sector.parentID = INVALID_ID;
            continue;
        }
        parent->children.push_back(sector.id);
    }

    // Break any cycle left by bad data so every chain ends at a root.
    for (Sector& sector : sectors) {
        if (sector.parentID == INVALID_ID) continue;
        if (Sector* parent = GetSector(sector.parentID); IsSectorAncestor(sector.id, parent->id)) {
            std::erase(parent->children, sector.id);
            sector.parentID = INVALID_ID;
        }
    }
}

namespace {
    void ApplySurfaceChange(const SectorSurface& before, const SectorSurface& after, SectorSurface& child) {
        // Adding a zero delta leaves the child's value bit-for-bit unchanged,
        // so there's no need to test which numeric fields actually moved.
        child.height += after.height - before.height;
        child.slopeStrength += after.slopeStrength - before.slopeStrength;

        if (after.slopeDirection != before.slopeDirection) child.slopeDirection = after.slopeDirection;

        // Frame by frame, offsets and scales move by the same delta (the
        // child keeps its own alignment); the rest is copied when it changed.
        const size_t frameCount = before.texture.frames.size();
        const bool sameShape = after.texture.frames.size() == frameCount && child.texture.frames.size() == frameCount;

        if (!sameShape) {
            SurfaceTexture::ApplyChange(before.texture, after.texture, child.texture);
            return;
        }

        if (after.texture.animation != before.texture.animation) {
            child.texture.animation = after.texture.animation;
            child.texture.ResetTiming();
        }
        if (after.texture.phaseOffset != before.texture.phaseOffset) child.texture.phaseOffset = after.texture.phaseOffset;

        for (size_t i = 0; i < frameCount; ++i) {
            const TextureFrame& a = after.texture.frames[i];
            const TextureFrame& b = before.texture.frames[i];
            TextureFrame& c = child.texture.frames[i];

            c.textureOffset += a.textureOffset - b.textureOffset;
            c.textureScale += a.textureScale - b.textureScale;
            c.color += a.color - b.color;

            if (a.texture != b.texture) c.texture = a.texture;
            if (a.duration != b.duration) c.duration = a.duration;
            if (a.flipTextureX != b.flipTextureX) c.flipTextureX = a.flipTextureX;
            if (a.flipTextureY != b.flipTextureY) c.flipTextureY = a.flipTextureY;
            if (a.offsetPerSecond.x != b.offsetPerSecond.x || a.offsetPerSecond.y != b.offsetPerSecond.y) c.offsetPerSecond = a.offsetPerSecond;
        }
    }

    // Exact compares on purpose: this spots whether an edit wrote a field
    // since the snapshot, not whether two values are close.
    bool SameSurface(const SectorSurface& a, const SectorSurface& b) {
        return a.height == b.height &&
               a.texture == b.texture &&
               a.slopeDirection == b.slopeDirection &&
               a.slopeStrength == b.slopeStrength;
    }

    bool SameValues(const Level::SectorValuesSnapshot& snapshot, const Sector& sector) {
        if (snapshot.light.x != sector.light.x || snapshot.light.y != sector.light.y || snapshot.light.z != sector.light.z)
            return false;

        if (snapshot.floors.size() != sector.floors.size()) return false;

        for (size_t i = 0; i < sector.floors.size(); ++i) {
            if (!SameSurface(snapshot.floors[i].floor, sector.floors[i].floor)) return false;
            if (!SameSurface(snapshot.floors[i].ceiling, sector.floors[i].ceiling)) return false;
        }

        return true;
    }
}

void Level::PropagateSectorChanges(const ID sectorID, const std::vector<SectorFloor>& floorsBefore,
                                   const Vector3& lightBefore, const std::vector<ID>& skip) {
    const Sector* parent = GetSector(sectorID);
    if (!parent || parent->children.empty()) return;

    // Descendants never include the parent itself, and propagating doesn't
    // touch the sectors vector, so these stay valid for the whole walk.
    const std::vector<SectorFloor>& floorsAfter = parent->floors;
    const Vector3 lightDelta = parent->light - lightBefore;
    const bool floorCountMatches = floorsBefore.size() == floorsAfter.size();

    std::vector<ID> pending = parent->children;

    while (!pending.empty()) {
        const ID childID = pending.back();
        pending.pop_back();

        if (std::ranges::find(skip, childID) != skip.end()) continue;

        Sector* child = GetSector(childID);
        if (!child) continue;

        child->light += lightDelta;

        if (floorCountMatches) {
            const size_t floorCount = std::min(floorsAfter.size(), child->floors.size());

            for (size_t floorIndex = 0; floorIndex < floorCount; ++floorIndex) {
                SectorFloor& childFloor = child->floors[floorIndex];

                ApplySurfaceChange(floorsBefore[floorIndex].floor, floorsAfter[floorIndex].floor, childFloor.floor);
                ApplySurfaceChange(floorsBefore[floorIndex].ceiling, floorsAfter[floorIndex].ceiling, childFloor.ceiling);

                // Moving only the parent's floor can push a child's floor
                // through its own ceiling. Raise the ceiling rather than
                // leave the room inverted.
                if (childFloor.floor.height >= childFloor.ceiling.height)
                    childFloor.ceiling.height = childFloor.floor.height + MIN_ROOM_HEIGHT;
            }
        }

        pending.insert(pending.end(), child->children.begin(), child->children.end());
    }
}

namespace {
    // One collider of an entity inside a moving sector, measured before the
    // sector moves.
    struct SectorBody {
        Vector2 point; // map (x, z) of the collider's bottom
        float bottom = 0.0f;
        float height = 0.0f;
        int floorIndex = -1; // the floor interval it is in
    };

    std::vector<SectorBody> CollectSectorBodies(const Level& level, const Sector& sector) {
        std::vector<SectorBody> bodies;

        for (const ID entityID : sector.entitiesInside) {
            const ComponentTransform* transform = level.transforms.Get(entityID);
            if (transform == nullptr) continue;

            for (const ComponentInstanceID instanceID : level.colliders.InstancesOf(entityID)) {
                const ComponentCollider* collider = level.colliders.GetInstance(instanceID);
                if (!collider->InPhysics() || collider->isTrigger) continue;

                const Vector3 base = collider->Base(*transform);
                const Vector2 point = {base.x, base.z};

                bodies.push_back({point, base.y, collider->Height(*transform),MapQueries::FindFloorAtHeight(sector, point, base.y)});
            }
        }

        return bodies;
    }

    // How far `body` pokes through the ceiling with the floor and ceiling at
    // these heights (slopes kept). A floor that has risen into the body
    // carries it up first, so a lift only hits a body once it squeezes it.
    float CeilingOverlap(const Sector& sector, const SectorFloor& floor, const SectorBody& body,
                         const float floorHeight, const float ceilingHeight) {
        const float floorAt = floorHeight + MapQueries::SurfaceHeightAt(sector, floor.floor, body.point) - floor.floor.height;
        const float ceilingAt = ceilingHeight + MapQueries::SurfaceHeightAt(sector, floor.ceiling, body.point) - floor.ceiling.height;
        return std::max(body.bottom, floorAt) + body.height - ceilingAt;
    }

    // True if moving from the `before` heights to the `after` heights pushes
    // any body in floor interval `floorIndex` further into its ceiling.
    bool MoveHitsBody(const Sector& sector, const SectorFloor& floor, const int floorIndex,
                      const std::vector<SectorBody>& bodies,
                      const float floorBefore, const float ceilingBefore,
                      const float floorAfter, const float ceilingAfter) {
        return std::ranges::any_of(bodies, [&](const SectorBody& body) {
            if (body.floorIndex != floorIndex) return false;

            const float after = CeilingOverlap(sector, floor, body, floorAfter, ceilingAfter);
            return after > Constants::LargeEpsilon &&
                   after > CeilingOverlap(sector, floor, body, floorBefore, ceilingBefore);
        });
    }

    // Undoes this frame's step of a blocked move, then reacts per its mode.
    void BlockMove(SurfaceMove& move, float& height, const float heightBefore) {
        height = heightBefore;

        switch (move.collision) {
            case SECTOR_STOP: move.active = false; break;
            case SECTOR_RETRACT: SectorFloor::Retract(move); break;
            // Waits in place and tries again next frame. Still active even
            // if this step would have finished the move.
            case SECTOR_DONT_MOVE: move.active = true; break;
            case SECTOR_FORCE_MOVE: break;
        }
    }

    bool ChecksEntities(const SurfaceMove& move) {
        return move.active && move.collision != SECTOR_FORCE_MOVE;
    }
}

void Level::UpdateSurfaceAnimations(const float deltaTime) {
    surfaceClock += static_cast<double>(deltaTime);

    for (Wall& wall : walls)
        for (const WallSurfaceSlot slot : WALL_SURFACE_SLOTS) wall.Surface(slot).texture.Sync(surfaceClock);

    for (Sector& sector : sectors) {
        for (SectorFloor& floor : sector.floors) {
            floor.floor.texture.Sync(surfaceClock);
            floor.ceiling.texture.Sync(surfaceClock);
        }
    }
}

void Level::RestartSurfaceAnimations() {
    surfaceClock = 0.0;

    const auto restart = [](SurfaceTexture& texture) { texture.ResetToLevelStart(); };

    for (Wall& wall : walls)
        for (const WallSurfaceSlot slot : WALL_SURFACE_SLOTS) restart(wall.Surface(slot).texture);

    for (Sector& sector : sectors) {
        for (SectorFloor& floor : sector.floors) {
            restart(floor.floor.texture);
            restart(floor.ceiling.texture);
        }
    }
}

void Level::UpdateSectorMovement(const float deltaTime) {
    // Holds each floor's height before this frame until the deltas are
    // worked out below. Every sector, since a parent's move also moves its
    // children's floors.
    for (Sector& sector : sectors)
        for (SectorFloor& floor : sector.floors) floor.floorDelta = floor.floor.height;

    for (Sector& sector : sectors) {
        const bool floorsMoving = std::ranges::any_of(sector.floors, &SectorFloor::IsMoving);
        if (!floorsMoving && !sector.lightFade.active) continue;

        std::vector<SectorFloor> floorsBefore;
        if (!sector.children.empty()) floorsBefore = sector.floors;
        const Vector3 lightBefore = sector.light;

        bool changed = sector.UpdateLightFade(deltaTime);

        // Measured before anything moves, and only if some move cares.
        const bool checksEntities = std::ranges::any_of(sector.floors, [](const SectorFloor& floor) {
            return ChecksEntities(floor.floorMove) || ChecksEntities(floor.ceilingMove);
        });
        const std::vector<SectorBody> bodies = checksEntities ? CollectSectorBodies(*this, sector) : std::vector<SectorBody>{};

        for (size_t i = 0; i < sector.floors.size(); ++i) {
            SectorFloor& floor = sector.floors[i];

            const float lowest = i > 0
                ? sector.floors[i - 1].ceiling.height
                : -std::numeric_limits<float>::infinity();
            const float highest = i + 1 < sector.floors.size()
                ? sector.floors[i + 1].floor.height
                : std::numeric_limits<float>::infinity();

            const float floorBefore = floor.floor.height;
            const float ceilingBefore = floor.ceiling.height;
            const bool checkFloor = ChecksEntities(floor.floorMove);
            const bool checkCeiling = ChecksEntities(floor.ceilingMove);
            const SurfaceMove floorMoveBefore = floor.floorMove;
            const SurfaceMove ceilingMoveBefore = floor.ceilingMove;

            floor.UpdateMovement(deltaTime, lowest, highest);

            // Each surface is judged on its own step, the other held still.
            // Only a rising floor or a lowering ceiling can hit a body.
            const int floorIndex = static_cast<int>(i);
            bool floorBlocked = false;
            bool ceilingBlocked = false;

            if (checkFloor && floor.floor.height > floorBefore &&
                MoveHitsBody(sector, floor, floorIndex, bodies, floorBefore, ceilingBefore, floor.floor.height, ceilingBefore)) {
                BlockMove(floor.floorMove, floor.floor.height, floorBefore);
                floorBlocked = true;
            }

            if (checkCeiling && floor.ceiling.height < ceilingBefore &&
                MoveHitsBody(sector, floor, floorIndex, bodies, floorBefore, ceilingBefore, floorBefore, floor.ceiling.height)) {
                BlockMove(floor.ceilingMove, floor.ceiling.height, ceilingBefore);
                ceilingBlocked = true;
            }

            // A move that was running and isn't any more ended this frame.
            // Only SECTOR_STOP ends a move when blocked.
            const auto recordEnd = [&](const SurfaceMove& before, const SurfaceMove& after, const bool blocked, const bool ceiling) {
                if (!before.active || after.active) return;

                SectorMoveEndReason reason = SectorMoveEndReason::REACHED;
                if (blocked) reason = SectorMoveEndReason::STOPPED;
                else if (before.retracting) reason = SectorMoveEndReason::RETRACTED;

                sectorMoveEnds.push_back({sector.id, floorIndex, ceiling, reason});
            };

            recordEnd(floorMoveBefore, floor.floorMove, floorBlocked, false);
            recordEnd(ceilingMoveBefore, floor.ceilingMove, ceilingBlocked, true);

            changed |= floor.floor.height != floorBefore || floor.ceiling.height != ceilingBefore;
        }

        if (changed && !sector.children.empty())
            PropagateSectorChanges(sector.id, floorsBefore, lightBefore);
    }

    for (Sector& sector : sectors)
        for (SectorFloor& floor : sector.floors) floor.floorDelta = floor.floor.height - floor.floorDelta;
}

void Level::StopSectorMoves(const ID sectorID, const int floorIndex, const bool floor, const bool ceiling) {
    Sector* sector = GetSector(sectorID);
    if (!sector || floorIndex < 0 || floorIndex >= static_cast<int>(sector->floors.size())) return;

    SectorFloor& sectorFloor = sector->floors[floorIndex];

    const auto stop = [&](SurfaceMove& move, const bool isCeiling) {
        if (!move.active) return;
        move.active = false;
        sectorMoveEnds.push_back({sectorID, floorIndex, isCeiling, SectorMoveEndReason::STOPPED});
    };

    if (floor) stop(sectorFloor.floorMove, false);
    if (ceiling) stop(sectorFloor.ceilingMove, true);
}

std::vector<Level::SectorValuesSnapshot> Level::SnapshotParentSectorValues() const {
    std::vector<SectorValuesSnapshot> snapshots;

    for (const Sector& sector : sectors) {
        if (sector.children.empty()) continue;
        snapshots.push_back({sector.id, sector.floors, sector.light});
    }

    return snapshots;
}

void Level::PropagateSnapshottedSectorChanges(const std::vector<SectorValuesSnapshot>& before) {
    // Collect every directly edited sector first. Propagating as we go would
    // make a changed child look edited by its parent's walk too.
    std::vector<const SectorValuesSnapshot*> changed;
    std::vector<ID> changedIDs;

    for (const SectorValuesSnapshot& snapshot : before) {
        const Sector* sector = GetSector(snapshot.id);
        if (!sector || SameValues(snapshot, *sector)) continue;

        changed.push_back(&snapshot);
        changedIDs.push_back(snapshot.id);
    }

    for (const SectorValuesSnapshot* snapshot : changed)
        PropagateSectorChanges(snapshot->id, snapshot->floors, snapshot->light, changedIDs);
}
