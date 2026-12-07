//
// Created by berke on 5/15/2026.
//

#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"

#include "Headers/Runtime/ObjectStateSaves.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Engine/BuildVariant.hpp"
#include "Headers/Engine/GameTime.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/Types.hpp"
#include "Headers/Objects/LuaWrappers.hpp"
#include "Headers/Objects/ScriptPublicType.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/RuntimeEditor/EditorFunctions.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptRuntime.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaWrapperCache.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"
#include "Headers/Runtime/Sound/AudioSystem.hpp"
#include "Headers/Runtime/EventSystem.hpp"
#include "Headers/Objects/EventFields.hpp"

#include <sol/sol.hpp>
#include <spdlog/spdlog.h>
#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <regex>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "tracy/Tracy.hpp"

// ============================================================================
// Tilky Lua scripting runtime
//
// Every Lua script attached to an Entity (ComponentScript) OR to a sector
// (Sector::scripts) runs in its own sol::environment - a Behaviour instance -
// sharing one sol::state. Entity and sector scripts go through the very same
// load / reconcile / lifecycle code; the only differences are the owner
// context (ScriptOwnerKind) and the owner globals injected into the
// environment (`entity` for entities, `sector` + an unbound `entity`
// for sectors - see InjectOwnerGlobals). A script's PUBLIC FIELDS are
// declared with `public <Type> <name> = <value>` at its top level.
// LuaScriptCompiler turns the script into plain Lua plus that field schema
// (name/type/default/display name) *without ever executing the script*; the
// editor compiles from source (cached per file revision, see
// LoadOrRefreshScriptAsset), the exported game loads the bytecode and field
// manifest the exporter precompiled.
//
// Example script:
//
//   public number maxHealth = 100
//   public Entity target = nil
//
//   function Start()
//       print(entity.name .. " has " .. maxHealth .. " HP")
//   end
//
// Lifecycle: Start, Update, FixedUpdate, OnEnable, OnDisable, OnDestroy.
// Sector scripts also get OnEntityEnter(entity) / OnEntityExit(entity) - see
// DispatchSectorOccupancyEvents. Entity scripts also get
// OnCollisionEnter(other) / OnCollision(other) / OnCollisionExit(other), the
// same three as OnTrigger* for trigger colliders - see DispatchContactEvents -
// and OnSectorChange(sector) - see DispatchSectorChangeEvents.
// ============================================================================

namespace {
    namespace fs = std::filesystem;

    struct ScriptAsset {
        std::string assetId; // full relative path, no extension, posix separators - see NormalizeScriptId
        fs::path path;

        std::vector<ScriptPublicField> publicFields;
        // `public function` names; the editor only (compiled from source).
        std::vector<std::string> publicFunctions;

        fs::file_time_type lastWriteTime {};
        std::uint64_t schemaHash = 0;

        // What Lua loads: the compiled plain-Lua source in the editor, the
        // exported bytecode in the standalone game.
        std::string chunk;

        // LuaScriptCompiler's errors ("Scripts/Foo.lua:3: unknown type ..."),
        // or the reason the exported files couldn't be read. Empty if fine.
        std::string compileError;

        // Result of loading (not running) the chunk, computed lazily for the
        // inspector - see GetScriptLoadError. Reset whenever the asset is
        // refreshed from disk.
        bool loadErrorChecked = false;
        std::string loadError;
    };

    enum class ScriptOwnerKind : std::uint8_t {
        Entity,
        Sector
    };

    // What an Invoke's countdown is measured in: Invoke (scaled seconds),
    // InvokeReal (real seconds) or InvokeFrame (frames).
    enum class InvokeClock : std::uint8_t {
        Scaled,
        Real,
        Frames
    };

    // One call waiting to happen, kept by the script that scheduled it - see
    // TickInvokes.
    struct PendingInvoke {
        std::int64_t handle = 0;
        InvokeClock clock = InvokeClock::Scaled;
        double remaining = 0.0; // seconds, or frames for InvokeClock::Frames
        double interval = -1.0; // InvokeRepeating's seconds between calls; below 0 = call once
        std::uint64_t createdTick = 0; // never called on the tick it was scheduled in

        sol::protected_function function;
        std::vector<sol::object> arguments;
    };

    struct ScriptInstance {
        ScriptOwnerKind ownerKind = ScriptOwnerKind::Entity;

        // Entity ID or sector ID depending on ownerKind. Always a stable ID,
        // never an index or pointer - the owner is re-resolved from the
        // Level every time this instance is touched.
        ID ownerID = INVALID_ENTITY_ID;
        ScriptInstanceID instanceID = INVALID_SCRIPT_INSTANCE_ID;
        std::string scriptId; // for diagnostics only - identity is instanceID

        sol::environment environment;

        // Unique for the whole play session, sector scripts included, so the
        // Invoke functions bound into the environment can find their instance.
        std::uint64_t serial = 0;

        // Scheduled by this script, so they go when it does.
        std::vector<PendingInvoke> invokes;

        sol::protected_function startFunction;
        sol::protected_function updateFunction;
        sol::protected_function fixedUpdateFunction;
        sol::protected_function onEnableFunction;
        sol::protected_function onDisableFunction;
        sol::protected_function onDestroyFunction;

        // Sector scripts only.
        sol::protected_function onEntityEnterFunction;
        sol::protected_function onEntityExitFunction;

        // Entity scripts only.
        sol::protected_function onCollisionEnterFunction;
        sol::protected_function onCollisionFunction;
        sol::protected_function onCollisionExitFunction;
        sol::protected_function onTriggerEnterFunction;
        sol::protected_function onTriggerFunction;
        sol::protected_function onTriggerExitFunction;
        sol::protected_function onSectorChangeFunction;

        // Entity scripts carried into a new level (LevelTransfer).
        sol::protected_function onLevelLoadedFunction;

        // Scripts on a UI entity with a UI Button.
        sol::protected_function onClickFunction;
        sol::protected_function onReleaseFunction;
        sol::protected_function onHoverEnterFunction;
        sol::protected_function onPathfinderArrivedFunction;
        sol::protected_function onPathfinderBlockedFunction;
        sol::protected_function onPathfinderStuckFunction;
        sol::protected_function onPathfinderStartedMovingFunction;
        sol::protected_function onPathfinderStoppedMovingFunction;
        sol::protected_function onTargetSpottedFunction;
        sol::protected_function onTargetLostFunction;
        sol::protected_function onMeleeReadyFunction;
        sol::protected_function onMissileReadyFunction;
        sol::protected_function onPainFunction;
        sol::protected_function onActiveFunction;
        sol::protected_function onDeathFunction;
        sol::protected_function onTeleportFunction;
        sol::protected_function onHoverExitFunction;

        bool started = false;   // Start() has run at least once
        bool enabled = false;   // last computed effective-enabled state (script.enabled && owner.enabled)
        bool destroyed = false; // OnDestroy has already fired - guards against double teardown

        // Its script's `expose` field names (usually none), copied when it was
        // made, so a Behaviour read checks this instead of looking up the asset.
        std::vector<std::string> exposedFields;
    };

    struct ScriptGameTime {};

    sol::state lua;

    std::vector<ScriptInstance> scriptInstances;

    // Entities spawned while scripts run (Game.CreateEntity) whose scripts
    // still need instances - see LuaScriptRuntime::QueueEntityScriptsStart.
    std::vector<ID> pendingScriptStarts;

    // Entity:AddComponent("Script") instances, live straight away (their
    // Behaviour references and Invoke functions work) but kept out of
    // scriptInstances until RegisterAddedInstances, since the call can come
    // from inside a loop over it. A deque, so OnEnable adding another
    // script can't move the one it runs on.
    std::deque<ScriptInstance> addedInstances;

    // Sector ID -> the entities that were inside it the last time
    // DispatchSectorOccupancyEvents ran. Diffed against
    // Sector::entitiesInside to find who entered and who left.
    std::unordered_map<ID, std::vector<ID>> lastSectorOccupants;

    // Entity ID -> the sector ID (INVALID_ID = outside the map) it was in the
    // last time DispatchSectorChangeEvents ran. Only entities that own a
    // script are tracked.
    std::unordered_map<ID, ID> lastEntitySectors;

    // Last frame's contacts, sorted and unique - see DispatchContactEvents.
    std::vector<PhysicsSystem::CollisionPair> lastCollisions;
    std::vector<PhysicsSystem::CollisionPair> lastTriggers;
    std::unordered_map<std::string, ScriptAsset> scriptAssets; // keyed by assetId

    // Entity instances only. An entity script's ScriptInstanceID is unique
    // across the whole level and is what Behaviour references resolve
    // through; sector script IDs are only unique within their sector, so
    // sector instances are deliberately kept out of this index (and thus
    // out of reach of Behaviour references).
    std::unordered_map<ScriptInstanceID, std::size_t> instanceIndexById;

    // Entity:Destroy() queues here; flushed once per Update() after every
    // instance has ticked. See LuaScriptRuntime::QueueEntityDestroy and
    // ProcessPendingDestroys.
    std::vector<ID> pendingDestroys;

    // FixedUpdate runs on its own fixed-step accumulator, independent from
    // the variable-dt Update() loop. NOTE: engine physics (see
    // LevelSystem::Update / PhysicsSystem::Run) still integrates at the
    // per-frame variable dt today - migrating physics itself onto this fixed
    // step is a separate, larger change that has NOT been made as part of
    // this pass. FixedUpdate is available to scripts now; it just doesn't
    // yet drive physics.
    // The step comes from the project's Fixed Update Rate (35 Hz, Doom's tic
    // rate, unless the project sets another).
    float FixedTimeStep() { return 1.0f / ProjectManager::GetFixedUpdateRate(); }
    constexpr int kMaxFixedStepsPerFrame = 5; // avoids a spiral of death after a long stall
    float fixedUpdateAccumulator = 0.0f;

    std::uint64_t nextInstanceSerial = 1;
    std::int64_t nextInvokeHandle = 1;

    // Counts LuaScriptSystem::Update calls (0 during Start), so an invoke
    // never runs in the frame it was scheduled in - see PendingInvoke::createdTick.
    std::uint64_t invokeTick = 0;

    // ------------------------------------------------------------------
    // Script identity
    //
    // A script's identity (ComponentScript::fileName) is its path relative
    // to Assets, without extension, using forward slashes - exactly what
    // AssetBrowser::ToAssetReference(kind=Script) already produces. Scripts
    // can live in any folder under Assets. NormalizeScriptId only defends
    // against callers that pass a raw OS path, backslashes, or a trailing
    // ".lua" - it must NEVER reduce the value to just its filename stem,
    // which was the previous bug that made "Player/Health.lua" and
    // "Enemies/Health.lua" collide into the same identity ("Health").
    // ------------------------------------------------------------------

    std::string NormalizeScriptId(const std::string& rawId) {
        if (rawId.empty()) return "";

        fs::path p(rawId);
        p.replace_extension();
        return p.generic_string();
    }

    // The source script in the editor, the exporter's precompiled bytecode in
    // the standalone game (its field manifest sits next to it, see
    // GetScriptFieldsPathFromId).
    fs::path GetScriptPathFromId(const std::string& assetId) {
        return ProjectManager::GetAssetsPath() / (assetId + (BuildVariant::IsStandalone() ? ".luac" : ".lua"));
    }

    fs::path GetScriptFieldsPathFromId(const std::string& assetId) {
        return ProjectManager::GetAssetsPath() / (assetId + ".fields.json");
    }

    // Entity:AddComponent's script name: "Scripts/Enemies/Imp", "Enemies/Imp"
    // or just "Imp", with or without .lua - the whole path from Assets, or its
    // end from a folder boundary. Raises a Lua error unless exactly one
    // script matches.
    std::string FindScriptIdByName(const std::string& rawName) {
        std::string name = rawName;
        std::ranges::replace(name, '\\', '/');
        if (name.ends_with(".lua")) name.resize(name.size() - 4);

        if (name.empty()) throw sol::error("AddComponent: the script name is empty");
        if (AssetFS::Exists(GetScriptPathFromId(name))) return name;

        const fs::path extension = BuildVariant::IsStandalone() ? ".luac" : ".lua";
        const fs::path assets = ProjectManager::GetAssetsPath();
        std::vector<std::string> matches;

        if (AssetFS::IsPacked()) {
            for (const fs::path& file : AssetFS::ListPackedFiles(assets, true)) {
                if (file.extension() != extension) continue;

                const std::string id = NormalizeScriptId(file.lexically_relative(assets).generic_string());
                if (id.ends_with("/" + name)) matches.push_back(id);
            }
        }
        else {
            for (const fs::path& file : *AssetFileIndex::Files(assets)) {
                if (file.extension() != extension) continue;

                const std::string id = NormalizeScriptId(file.lexically_relative(assets).generic_string());
                if (id.ends_with("/" + name)) matches.push_back(id);
            }
        }

        if (matches.empty()) throw sol::error(fmt::format("AddComponent: there is no script \"{}\" under Assets", rawName));

        if (matches.size() > 1) {
            std::ranges::sort(matches);
            throw sol::error(fmt::format("AddComponent: \"{}\" matches several scripts ({}) - write more of its path",
                                         rawName, fmt::join(matches, ", ")));
        }

        return matches.front();
    }

    // The name Lua errors use for a script: its Assets-relative path.
    std::string ScriptChunkName(const std::string& assetId) {
        return assetId + ".lua";
    }

    // `expose` fields belong to their own script; reaching one through a
    // Behaviour reference is a Lua error.
    bool IsExposedField(const ScriptInstance& instance, const std::string_view key) {
        return std::ranges::any_of(instance.exposedFields, [key](const std::string& name) { return name == key; });
    }

    void ThrowIfExposedField(const ScriptInstance& instance, const std::string& key) {
        if (IsExposedField(instance, key))
            throw sol::error(fmt::format("'{}' is an exposed field of script '{}' - other scripts can't read or write it (declare it public instead)",
                                         key, ScriptChunkName(instance.scriptId)));
    }

    ScriptInstance* FindInstanceById(const ScriptInstanceID instanceId) {
        const auto it = instanceIndexById.find(instanceId);
        if (it != instanceIndexById.end()) return it->second < scriptInstances.size() ? &scriptInstances[it->second] : nullptr;

        // Only entity scripts are ever added from Lua.
        for (ScriptInstance& instance : addedInstances)
            if (instance.instanceID == instanceId) return &instance;

        return nullptr;
    }

    void RebuildInstanceIndex() {
        instanceIndexById.clear();
        for (std::size_t i = 0; i < scriptInstances.size(); ++i)
            if (scriptInstances[i].ownerKind == ScriptOwnerKind::Entity)
                instanceIndexById[scriptInstances[i].instanceID] = i;
    }

    // "entity 5" / "sector 2" - for logs and error messages.
    std::string DescribeOwner(const ScriptOwnerKind kind, const ID ownerID) {
        return fmt::format("{} {}", kind == ScriptOwnerKind::Sector ? "sector" : "entity", ownerID);
    }

    // The serialized attachment an instance was created from, or nullptr if
    // it (or its owner) no longer exists - e.g. the script was removed, the
    // entity was destroyed, or the sector was deleted.
    ScriptAttachmentData* ResolveAttachment(Level& level, const ScriptInstance& instance) {
        switch (instance.ownerKind) {
            case ScriptOwnerKind::Entity:
                return level.scripts.GetByID(instance.instanceID);

            case ScriptOwnerKind::Sector: {
                // Same ID -> sector lookup every Sector uses.
                Sector* sector = ScriptSector{&level, instance.ownerID}.GetSector();
                return sector == nullptr ? nullptr : sector->GetScript(instance.instanceID);
            }
        }

        return nullptr;
    }

    sol::protected_function GetOptionalScriptFunction(
        sol::environment environment,
        const char* functionName,
        const std::string& scriptId
    ) {
        const sol::object value = environment[functionName];

        if (value.get_type() == sol::type::lua_nil) return {};

        if (value.get_type() != sol::type::function) {
            spdlog::warn(
                "Lua '{}' in script '{}' is not a function and will be ignored",
                functionName,
                scriptId
            );

            return {};
        }

        return value.as<sol::protected_function>();
    }

    // Every callback a script can define. LoadScriptIntoInstance() looks
    // them up from this table and RegisterScriptEnvironmentMetadata()
    // documents them from it, so adding an entry here is all a new
    // callback needs to show up in autocomplete, tooltips, reserved-name
    // checks and the LuaLS stub.
    struct LifecycleCallback {
        sol::protected_function ScriptInstance::* function;
        LuaBindingMetadata::CallbackDoc doc;
    };

    const std::vector<LifecycleCallback>& LifecycleCallbacks() {
        using LuaBindingMetadata::CallbackOwner;
        using LuaBindingMetadata::Param;

        static const std::vector<LifecycleCallback> callbacks = {
            {&ScriptInstance::startFunction, {"Start", CallbackOwner::Any, {},
                "Called once, the first time the script is active. Every script in the level is loaded before any Start runs."}},
            {&ScriptInstance::updateFunction, {"Update", CallbackOwner::Any, {},
                "Called every frame while the script is active. GameTime.deltaTime is the time since the last frame."}},
            {&ScriptInstance::fixedUpdateFunction, {"FixedUpdate", CallbackOwner::Any, {},
                "Called on a fixed step (the project's Fixed Update Rate, 35 Hz by default) while the script is active. GameTime.fixedDeltaTime is the step length."}},
            {&ScriptInstance::onEnableFunction, {"OnEnable", CallbackOwner::Any, {},
                "Called when the script becomes active, including right before Start."}},
            {&ScriptInstance::onDisableFunction, {"OnDisable", CallbackOwner::Any, {},
                "Called when the script stops being active."}},
            {&ScriptInstance::onDestroyFunction, {"OnDestroy", CallbackOwner::Any, {},
                "Called when the script is torn down, if Start has run."}},

            {&ScriptInstance::onEntityEnterFunction, {"OnEntityEnter", CallbackOwner::Sector, {Param("entity", "Entity")},
                "Called when an entity enters this sector."}},
            {&ScriptInstance::onEntityExitFunction, {"OnEntityExit", CallbackOwner::Sector, {Param("entity", "Entity")},
                "Called when an entity leaves this sector."}},

            {&ScriptInstance::onCollisionEnterFunction, {"OnCollisionEnter", CallbackOwner::Entity, {Param("other", "Entity")},
                "Called when another solid collider starts touching this entity."}},
            {&ScriptInstance::onCollisionFunction, {"OnCollision", CallbackOwner::Entity, {Param("other", "Entity")},
                "Called every frame while another solid collider touches this entity."}},
            {&ScriptInstance::onCollisionExitFunction, {"OnCollisionExit", CallbackOwner::Entity, {Param("other", "Entity")},
                "Called when another solid collider stops touching this entity."}},
            {&ScriptInstance::onTriggerEnterFunction, {"OnTriggerEnter", CallbackOwner::Entity, {Param("other", "Entity")},
                "Called when this entity and another collider start overlapping, where one of them is a trigger."}},
            {&ScriptInstance::onTriggerFunction, {"OnTrigger", CallbackOwner::Entity, {Param("other", "Entity")},
                "Called every frame while this entity and another collider overlap, where one of them is a trigger."}},
            {&ScriptInstance::onTriggerExitFunction, {"OnTriggerExit", CallbackOwner::Entity, {Param("other", "Entity")},
                "Called when this entity and another collider stop overlapping, where one of them is a trigger."}},
            {&ScriptInstance::onSectorChangeFunction, {"OnSectorChange", CallbackOwner::Entity, {Param("sector", "Sector?")},
                "Called when this entity moves into a different sector. sector is nil when it is outside every sector."}},

            {&ScriptInstance::onLevelLoadedFunction, {"OnLevelLoaded", CallbackOwner::Entity, {},
                "Called when this script's entity is carried into a new level by Game.LoadLevel or a Load Level dispatch "
                "(Persist Between Levels, or a UI layout the new level uses too), after the new level's scripts ran Start. "
                "The script keeps running: Start doesn't run again."}},

            {&ScriptInstance::onClickFunction, {"OnClick", CallbackOwner::Entity, {},
                "UI Button: called when the left mouse button goes down on this entity's button. "
                "Only while the cursor is unlocked and visible, and the button is interactable."}},
            {&ScriptInstance::onReleaseFunction, {"OnRelease", CallbackOwner::Entity, {},
                "UI Button: called when the left mouse button is let go after a click on this button, wherever the cursor is by then."}},
            {&ScriptInstance::onHoverEnterFunction, {"OnHoverEnter", CallbackOwner::Entity, {},
                "UI Button: called when the cursor comes onto this button (the topmost one under it)."}},
            {&ScriptInstance::onHoverExitFunction, {"OnHoverExit", CallbackOwner::Entity, {},
                "UI Button: called when the cursor leaves this button, or another button comes on top of it there."}},

            {&ScriptInstance::onPathfinderArrivedFunction, {"OnPathfinderArrived", CallbackOwner::Entity, {},
                "Pathfinder: called each time this entity's Pathfinder gets to its destination (within Range when ranged). "
                "Following an entity, it is called again every time it catches up after the target moved away."}},
            {&ScriptInstance::onPathfinderBlockedFunction, {"OnPathfinderBlocked", CallbackOwner::Entity, {},
                "Pathfinder: called when the direction it is walking in gets blocked, at most once per chase step."}},
            {&ScriptInstance::onPathfinderStuckFunction, {"OnPathfinderStuck", CallbackOwner::Entity, {},
                "Pathfinder: called when it has made no progress for its Stuck Time."}},
            {&ScriptInstance::onPathfinderStartedMovingFunction, {"OnPathfinderStartedMoving", CallbackOwner::Entity, {},
                "Pathfinder: called when it starts walking. Good for switching to a walk flipbook."}},
            {&ScriptInstance::onPathfinderStoppedMovingFunction, {"OnPathfinderStoppedMoving", CallbackOwner::Entity, {},
                "Pathfinder: called when it stops walking, for any reason. Good for switching to an idle flipbook."}},

            {&ScriptInstance::onTargetSpottedFunction, {"OnTargetSpotted", CallbackOwner::Entity, {Param("target", "Entity")},
                "Monster AI: called when it wakes up and starts chasing target, by sight, sound or Wake."}},
            {&ScriptInstance::onTargetLostFunction, {"OnTargetLost", CallbackOwner::Entity, {},
                "Monster AI: called when it goes back to idle, having nothing left to chase."}},
            {&ScriptInstance::onMeleeReadyFunction, {"OnMeleeReady", CallbackOwner::Entity, {Param("target", "Entity")},
                "Monster AI: called when it decides on a melee attack. Do the attack here: the AI does none itself."}},
            {&ScriptInstance::onMissileReadyFunction, {"OnMissileReady", CallbackOwner::Entity, {Param("target", "Entity")},
                "Monster AI: called when it decides on a ranged attack. Do the attack here: the AI does none itself."}},
            {&ScriptInstance::onPainFunction, {"OnPain", CallbackOwner::Entity, {Param("attacker", "Entity?")},
                "Monster AI: called when Hurt passes its Pain Chance roll. attacker is nil if nobody did it."}},
            {&ScriptInstance::onActiveFunction, {"OnActive", CallbackOwner::Entity, {},
                "Monster AI: called now and then while chasing, Doom's active sound. See activeChance."}},
            {&ScriptInstance::onDeathFunction, {"OnDeath", CallbackOwner::Entity, {Param("attacker", "Entity?")},
                "Monster AI: called when its health reaches 0. attacker is nil if nobody did it."}},
            {&ScriptInstance::onTeleportFunction, {"OnTeleport", CallbackOwner::Entity, {Param("from", "Vector3")},
                "Called right after a Teleport, Teleport Entities Inside or Teleport Entity dispatch moved this entity. "
                "from is where it stood before. Not called for scripts that set the position themselves."}},
        };

        return callbacks;
    }

    bool CallbackAppliesTo(const LuaBindingMetadata::CallbackOwner owner, const ScriptOwnerKind kind) {
        switch (owner) {
            case LuaBindingMetadata::CallbackOwner::Any: return true;
            case LuaBindingMetadata::CallbackOwner::Entity: return kind == ScriptOwnerKind::Entity;
            case LuaBindingMetadata::CallbackOwner::Sector: return kind == ScriptOwnerKind::Sector;
        }
        return false;
    }

    // Every Lua script error goes through here: logged via spdlog (for the
    // engine's own logs/console window) AND pushed to the in-game console
    // in red (EditorFunctions::Print), so a broken script is visible to
    // whoever is playtesting, not just whoever is watching the log file.
    void ReportScriptError(const std::string& message) {
        const Vector3 kScriptErrorColor = {200.0f, 60.0f, 60.0f};
        spdlog::error("{}", message);
        EditorFunctions::Print(message, kScriptErrorColor, 15.0f);
    }

    template<typename... Args>
    void CallLifecycle(const ScriptInstance& instance, const sol::protected_function& fn, const char* stageName,
                       Args&&... args) {
        if (!fn.valid()) return;

        const sol::protected_function_result result = fn(std::forward<Args>(args)...);

        if (!result.valid()) {
            const sol::error error = result;

            ReportScriptError(fmt::format(
                "Lua {} error in script '{}' on {} (instance {}): {}",
                stageName,
                instance.scriptId,
                DescribeOwner(instance.ownerKind, instance.ownerID),
                instance.instanceID,
                error.what()
            ));
        }
    }

    void CallDestroy(ScriptInstance& instance) {
        if (instance.destroyed) return;
        instance.destroyed = true;

        // Never activated (e.g. the script errored during load, or the
        // Entity/script was disabled for its entire lifetime) - nothing
        // to tear down.
        if (!instance.started) return;

        CallLifecycle(instance, instance.onDestroyFunction, "OnDestroy");
    }

    // ------------------------------------------------------------------
    // Field/schema value plumbing
    // ------------------------------------------------------------------

    const char* ScriptValueTypeToString(const ScriptValueType type) {
        switch (type) {
            case ScriptValueType::Int:        return "Int";
            case ScriptValueType::Float:      return "Float";
            case ScriptValueType::Bool:       return "Bool";
            case ScriptValueType::String:     return "String";
            case ScriptValueType::Vector2:    return "Vector2";
            case ScriptValueType::Vector3:    return "Vector3";
            case ScriptValueType::Vector4:    return "Vector4";
            case ScriptValueType::Enum:       return "Enum";
            case ScriptValueType::Entity: return "Entity";
            case ScriptValueType::Component:  return "Component";
            case ScriptValueType::Behaviour:  return "Behaviour";
            case ScriptValueType::Asset:      return "Asset";
            case ScriptValueType::Wall:       return "Wall";
            case ScriptValueType::Sector:     return "Sector";
        }

        return "Unknown";
    }

    bool IsScriptValueTypeValid(const ScriptValue& value, const ScriptValueType type) {
        switch (type) {
            case ScriptValueType::Int:        return std::holds_alternative<int>(value);
            case ScriptValueType::Float:      return std::holds_alternative<float>(value);
            case ScriptValueType::Bool:       return std::holds_alternative<bool>(value);
            case ScriptValueType::String:     return std::holds_alternative<std::string>(value);
            case ScriptValueType::Vector2:    return std::holds_alternative<Vector2>(value);
            case ScriptValueType::Vector3:    return std::holds_alternative<Vector3>(value);
            case ScriptValueType::Vector4:    return std::holds_alternative<Vector4>(value);
            case ScriptValueType::Enum:       return std::holds_alternative<int>(value);
            case ScriptValueType::Entity: return std::holds_alternative<EntityRefValue>(value);
            case ScriptValueType::Component:  return std::holds_alternative<ComponentRefValue>(value);
            case ScriptValueType::Behaviour:  return std::holds_alternative<BehaviourRefValue>(value);
            case ScriptValueType::Asset:      return std::holds_alternative<AssetRefValue>(value);
            case ScriptValueType::Wall:       return std::holds_alternative<WallRefValue>(value);
            case ScriptValueType::Sector:     return std::holds_alternative<SectorRefValue>(value);
        }

        return false;
    }

    void HashCombine(std::uint64_t& seed, const std::uint64_t value) {
        seed ^= value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U);
    }

    void HashScriptValue(std::uint64_t& seed, const ScriptValue& value) {
        std::visit(
            [&seed](const auto& typedValue) {
                using T = std::decay_t<decltype(typedValue)>;

                if constexpr (std::is_same_v<T, int>)
                    HashCombine(seed, std::hash<int>{}(typedValue));
                else if constexpr (std::is_same_v<T, float>)
                    HashCombine(seed, std::hash<float>{}(typedValue));
                else if constexpr (std::is_same_v<T, bool>)
                    HashCombine(seed, std::hash<bool>{}(typedValue));
                else if constexpr (std::is_same_v<T, std::string>)
                    HashCombine(seed, std::hash<std::string>{}(typedValue));
                else if constexpr (std::is_same_v<T, Vector2>) {
                    HashCombine(seed, std::hash<float>{}(typedValue.x));
                    HashCombine(seed, std::hash<float>{}(typedValue.y));
                }
                else if constexpr (std::is_same_v<T, Vector3>) {
                    HashCombine(seed, std::hash<float>{}(typedValue.x));
                    HashCombine(seed, std::hash<float>{}(typedValue.y));
                    HashCombine(seed, std::hash<float>{}(typedValue.z));
                }
                else if constexpr (std::is_same_v<T, Vector4>) {
                    HashCombine(seed, std::hash<float>{}(typedValue.x));
                    HashCombine(seed, std::hash<float>{}(typedValue.y));
                    HashCombine(seed, std::hash<float>{}(typedValue.z));
                    HashCombine(seed, std::hash<float>{}(typedValue.w));
                }
                else if constexpr (std::is_same_v<T, EntityRefValue>) {
                    HashCombine(seed, std::hash<ID>{}(typedValue.entityId));
                    HashCombine(seed, std::hash<std::string>{}(typedValue.prefab));
                }
                else if constexpr (std::is_same_v<T, ComponentRefValue>) {
                    HashCombine(seed, std::hash<ID>{}(typedValue.entityId));
                    HashCombine(seed, std::hash<int>{}(typedValue.componentType));
                    HashCombine(seed, std::hash<std::uint64_t>{}(typedValue.instanceId));
                }
                else if constexpr (std::is_same_v<T, BehaviourRefValue>) {
                    HashCombine(seed, std::hash<ID>{}(typedValue.entityId));
                    HashCombine(seed, std::hash<std::uint64_t>{}(typedValue.instanceId));
                }
                else if constexpr (std::is_same_v<T, AssetRefValue>)
                    HashCombine(seed, std::hash<std::string>{}(typedValue.path));
                else if constexpr (std::is_same_v<T, WallRefValue>)
                    HashCombine(seed, std::hash<ID>{}(typedValue.wallId));
                else if constexpr (std::is_same_v<T, SectorRefValue>)
                    HashCombine(seed, std::hash<ID>{}(typedValue.sectorId));
            },
            value
        );
    }

    std::uint64_t HashPublicFields(const std::vector<ScriptPublicField>& fields) {
        std::uint64_t hash = 1469598103934665603ULL;

        for (const ScriptPublicField& field : fields) {
            HashCombine(hash, std::hash<std::string>{}(field.name));
            HashCombine(hash, static_cast<std::uint64_t>(field.type));
            HashCombine(hash, static_cast<std::uint64_t>(field.componentType + 1));
            // Only non-texture kinds, so existing scripts keep their hash.
            if (field.assetKind != ScriptAssetKind::Texture)
                HashCombine(hash, static_cast<std::uint64_t>(field.assetKind) + 1);
            // Same for `expose` fields.
            if (field.isPrivate) HashCombine(hash, 0x9E3779B97F4A7C15ULL);
            HashScriptValue(hash, field.defaultValue);

            for (const ScriptEnumOption& option : field.enumOptions) {
                HashCombine(hash, std::hash<std::string>{}(option.name));
                HashCombine(hash, std::hash<int>{}(option.value));
            }
        }

        return hash;
    }

    // ------------------------------------------------------------------
    // Script assets (compiled once per file revision, never executed here)
    // ------------------------------------------------------------------

    bool ReadWholeFile(const fs::path& path, std::string& out) {
        return AssetFS::ReadFile(path, out);
    }

    // The editor compiles the source script.
    void CompileScriptAsset(ScriptAsset& asset) {
        std::string source;
        if (!ReadWholeFile(asset.path, source)) {
            asset.compileError = fmt::format("{}: could not open the file", ScriptChunkName(asset.assetId));
            return;
        }

        LuaScriptCompiler::Result compiled = LuaScriptCompiler::Compile(source, LuaScriptCompiler::Target::Editor);

        std::vector<std::string> errors;
        for (const LuaScriptCompiler::Diagnostic& error : compiled.errors)
            errors.push_back(fmt::format("{}:{}: {}", ScriptChunkName(asset.assetId), error.line, error.message));

        asset.compileError = fmt::format("{}", fmt::join(errors, "\n"));
        asset.publicFields = std::move(compiled.publicFields);
        asset.publicFunctions = std::move(compiled.publicFunctions);
        asset.chunk = std::move(compiled.luaSource);
    }

    // The game loads the exporter's bytecode and field manifest.
    void LoadExportedScriptAsset(ScriptAsset& asset) {
        std::string fieldsText;
        std::string error;

        if (!ReadWholeFile(asset.path, asset.chunk)) {
            asset.compileError = fmt::format("{}: could not open {}", ScriptChunkName(asset.assetId), asset.path.string());
        } else if (!ReadWholeFile(GetScriptFieldsPathFromId(asset.assetId), fieldsText)) {
            asset.compileError = fmt::format("{}: missing field manifest", ScriptChunkName(asset.assetId));
        } else if (!LevelSerialization::ScriptPublicFieldsFromJsonText(fieldsText, asset.publicFields, &error)) {
            asset.compileError = fmt::format("{}: bad field manifest: {}", ScriptChunkName(asset.assetId), error);
        }
    }

    ScriptAsset& LoadOrRefreshScriptAsset(const std::string& assetId, const fs::path& path) {
        // Throws for a missing file, as fs::last_write_time(path) did.
        fs::file_time_type lastWriteTime;
        if (!AssetFS::WriteTime(path, lastWriteTime))
            throw fs::filesystem_error("last_write_time", path, std::make_error_code(std::errc::no_such_file_or_directory));

        const auto it = scriptAssets.find(assetId);

        if (it != scriptAssets.end() && it->second.lastWriteTime == lastWriteTime) return it->second;

        ScriptAsset asset;
        asset.assetId = assetId;
        asset.path = path;
        asset.lastWriteTime = lastWriteTime;
        if (BuildVariant::IsStandalone()) LoadExportedScriptAsset(asset);
        else CompileScriptAsset(asset);
        asset.schemaHash = HashPublicFields(asset.publicFields);
        // loadErrorChecked/loadError stay at their defaults - see GetScriptLoadError.

        scriptAssets[assetId] = std::move(asset);

        return scriptAssets[assetId];
    }

    void ReconcilePublicValues(ScriptAttachmentData& script, const ScriptAsset& asset, const std::string& ownerLabel) {
        // A script that doesn't compile has an incomplete field list; keep
        // the saved values until it's fixed instead of dropping them.
        if (!asset.compileError.empty()) return;

        for (const ScriptPublicField& field : asset.publicFields) {
            const auto valueIt = script.publicValues.find(field.name);

            if (valueIt == script.publicValues.end()) {
                script.publicValues[field.name] = field.defaultValue;
                continue;
            }

            if (!IsScriptValueTypeValid(valueIt->second, field.type)) {
                spdlog::warn(
                    "Public field '{}.{}' on {} had wrong type. Expected {}. Resetting to default.",
                    script.fileName,
                    field.name,
                    ownerLabel,
                    ScriptValueTypeToString(field.type)
                );

                valueIt->second = field.defaultValue;
            }
        }

        // Drop values for fields the script no longer declares.
        std::erase_if(script.publicValues, [&asset](const auto& entry) {
            return std::ranges::none_of(asset.publicFields, [&entry](const ScriptPublicField& field) {
                return field.name == entry.first;
            });
        });

        script.schemaHash = asset.schemaHash;
    }

    // ------------------------------------------------------------------
    // Reference resolution: serialized ScriptValue -> live Lua object
    // ------------------------------------------------------------------

    // The referenced component, as long as it still exists on that entity.
    template<typename Wrapper, typename Storage>
    sol::object ResolveInstanceRef(const sol::state_view luaView, Level& level, Storage& storage, const ComponentRefValue& ref) {
        const auto* component = storage.GetInstance(ref.instanceId);
        if (component == nullptr || component->ownerID != ref.entityId) return sol::make_object(luaView, sol::lua_nil);
        return sol::make_object(luaView, Wrapper{&level, ref.entityId, ref.instanceId});
    }

    sol::object ResolveComponentRef(const sol::state_view luaView, Level& level, const ComponentRefValue& ref) {
        if (ref.entityId == INVALID_ID) return sol::make_object(luaView, sol::lua_nil);

        switch (ref.componentType) {
            case CMP_TRANSFORM:
                if (!level.transforms.Has(ref.entityId)) break;
                return sol::make_object(luaView, ScriptTransform{&level, ref.entityId});

            case CMP_SPRITE: return ResolveInstanceRef<ScriptSprite>(luaView, level, level.sprites, ref);
            case CMP_AUDIO_SOURCE: return ResolveInstanceRef<ScriptAudioSource>(luaView, level, level.audioSources, ref);
            case CMP_PLAYER_CONTROLLER: return ResolveInstanceRef<ScriptPlayerController>(luaView, level, level.playerControllers, ref);
            case CMP_CAMERA: return ResolveInstanceRef<ScriptCamera>(luaView, level, level.cameras, ref);
            case CMP_COLLIDER: return ResolveInstanceRef<ScriptCollider>(luaView, level, level.colliders, ref);
            case CMP_RIGIDBODY: return ResolveInstanceRef<ScriptRigidbody>(luaView, level, level.rigidbodies, ref);
            case CMP_MODEL: return ResolveInstanceRef<ScriptModel>(luaView, level, level.models, ref);
            case CMP_FLIPBOOK: return ResolveInstanceRef<ScriptFlipbook>(luaView, level, level.flipbooks, ref);
            case CMP_PATHFINDER: return ResolveInstanceRef<ScriptPathfinder>(luaView, level, level.pathfinders, ref);
            case CMP_MONSTER_AI: return ResolveInstanceRef<ScriptMonsterAI>(luaView, level, level.monsterAIs, ref);
            case CMP_PARTICLE_EMITTER: return ResolveInstanceRef<ScriptParticleEmitter>(luaView, level, level.particleEmitters, ref);

            default: break;
        }

        return sol::make_object(luaView, sol::lua_nil);
    }

    sol::object ResolveScriptValueImpl(const sol::state_view luaView, Level& level, const ScriptValue& value) {
        return std::visit(
            [&](const auto& typedValue) -> sol::object {
                using T = std::decay_t<decltype(typedValue)>;

                if constexpr (std::is_same_v<T, EntityRefValue>) {
                    if (!typedValue.prefab.empty()) {
                        Level* copy = Prefab::GetScriptCopy(typedValue.prefab);
                        if (copy == nullptr) return sol::make_object(luaView, sol::lua_nil);
                        return sol::make_object(luaView, ScriptEntity{copy, Prefab::RootOf(*copy).id});
                    }

                    if (typedValue.entityId == INVALID_ID || level.GetEntity(typedValue.entityId) == nullptr)
                        return sol::make_object(luaView, sol::lua_nil);

                    return sol::make_object(luaView, ScriptEntity{&level, typedValue.entityId});
                }
                else if constexpr (std::is_same_v<T, ComponentRefValue>) return ResolveComponentRef(luaView, level, typedValue);
                else if constexpr (std::is_same_v<T, BehaviourRefValue>) {
                    if (typedValue.entityId == INVALID_ID || typedValue.instanceId == INVALID_SCRIPT_INSTANCE_ID)
                        return sol::make_object(luaView, sol::lua_nil);

                    if (!LuaScriptRuntime::IsInstanceValid(typedValue.entityId, typedValue.instanceId))
                        return sol::make_object(luaView, sol::lua_nil);

                    return sol::make_object(luaView, ScriptBehaviourRef{&level, typedValue.entityId, typedValue.instanceId});
                }
                else if constexpr (std::is_same_v<T, AssetRefValue>) return sol::make_object(luaView, typedValue.path);
                else if constexpr (std::is_same_v<T, WallRefValue>) {
                    const ScriptWall wall{&level, typedValue.wallId};
                    if (!wall.IsValid()) return sol::make_object(luaView, sol::lua_nil);

                    return sol::make_object(luaView, wall);
                }
                else if constexpr (std::is_same_v<T, SectorRefValue>) {
                    const ScriptSector sector{&level, typedValue.sectorId};
                    if (!sector.IsValid()) return sol::make_object(luaView, sol::lua_nil);

                    return sol::make_object(luaView, sector);
                }
                else return sol::make_object(luaView, typedValue);
            },
            value
        );
    }

    // ------------------------------------------------------------------
    // Instance load / lifecycle
    // ------------------------------------------------------------------

    struct LoadedChunk {
        std::optional<sol::protected_function> function;
        std::string error;
    };

    // Loads (doesn't run) a script asset's chunk. The editor only accepts
    // source and the standalone game only bytecode, so a stray file of the
    // other kind is an error rather than something run unchecked.
    LoadedChunk LoadScriptChunk(const ScriptAsset& asset) {
        if (!asset.compileError.empty()) return {std::nullopt, asset.compileError};

        const sol::load_mode mode = BuildVariant::IsStandalone() ? sol::load_mode::binary : sol::load_mode::text;
        const sol::load_result loaded = lua.load(asset.chunk, "@" + ScriptChunkName(asset.assetId), mode);

        if (!loaded.valid()) {
            const sol::error error = loaded;
            return {std::nullopt, error.what()};
        }

        return {loaded.get<sol::protected_function>(), {}};
    }

    bool IsSectorOwnerGlobal(const std::string& name) {
        return name == "sector" || name == "entity";
    }

    // Injects the globals that identify what a script is attached to. Done
    // before the script body runs so top-level code can already use them.
    void InjectOwnerGlobals(Level& level, ScriptInstance& instance) {
        switch (instance.ownerKind) {
            case ScriptOwnerKind::Entity:
                instance.environment["entity"] = ScriptEntity{&level, instance.ownerID};
                break;

            case ScriptOwnerKind::Sector:
                // The one Sector type used everywhere else, bound to the
                // sector that owns THIS instance (by ID).
                instance.environment["sector"] = ScriptSector{&level, instance.ownerID};

                // Same environment shape as an entity script, but bound to
                // nothing: an invalid Entity (isValid == false) that can
                // never resolve to any entity. It goes through ScriptEntity's
                // ordinary invalid-reference handling - see LuaEntityBindings.cpp.
                instance.environment["entity"] = ScriptEntity{&level, INVALID_ENTITY_ID};
                break;
        }
    }

    // ------------------------------------------------------------------
    // Invoke
    //
    // Invoke, InvokeReal, InvokeFrame and InvokeRepeating call a function
    // later. Each script's environment gets its own copies, bound to that
    // instance by serial, so whatever a script schedules belongs to it: it
    // waits while the script is disabled and is dropped with it.
    // ------------------------------------------------------------------

    // The instance whose Invoke functions are being called. The script's top
    // level runs before its instance is registered, so it can't schedule.
    ScriptInstance& InvokeOwner(const std::uint64_t serial, const char* function) {
        for (ScriptInstance& instance : scriptInstances)
            if (instance.serial == serial) return instance;
        for (ScriptInstance& instance : addedInstances)
            if (instance.serial == serial) return instance;

        throw sol::error(fmt::format("{} can't be called from a script's top level - call it from Start or later", function));
    }

    sol::type ArgumentType(const sol::variadic_args& args, const std::size_t index) {
        if (index >= args.size()) return sol::type::none;
        return args.get<sol::object>(static_cast<int>(index)).get_type();
    }

    // "nothing" when the argument wasn't passed at all.
    std::string ArgumentTypeName(const sol::variadic_args& args, const std::size_t index) {
        if (index >= args.size()) return "nothing";
        return sol::type_name(args.lua_state(), ArgumentType(args, index));
    }

    double InvokeNumber(const sol::variadic_args& args, const std::size_t index, const char* function, const char* name) {
        if (ArgumentType(args, index) != sol::type::number)
            throw sol::error(fmt::format("{}: {} must be a number, got {}", function, name, ArgumentTypeName(args, index)));

        const sol::object value = args.get<sol::object>(static_cast<int>(index));

        const double number = value.as<double>();
        if (!std::isfinite(number)) throw sol::error(fmt::format("{}: {} must be a finite number", function, name));

        return std::max(number, 0.0);
    }

    // args: the function, the delay, InvokeRepeating's interval, then the
    // arguments to call the function with.
    std::int64_t ScheduleInvoke(const std::uint64_t serial, const char* function, const InvokeClock clock,
                                const bool repeating, const sol::variadic_args& args) {
        ScriptInstance& instance = InvokeOwner(serial, function);

        if (ArgumentType(args, 0) != sol::type::function)
            throw sol::error(fmt::format("{}: the first argument must be a function, got {}", function, ArgumentTypeName(args, 0)));

        PendingInvoke invoke;
        invoke.handle = nextInvokeHandle++;
        invoke.clock = clock;
        invoke.remaining = InvokeNumber(args, 1, function, clock == InvokeClock::Frames ? "frames" : "delay");
        if (clock == InvokeClock::Frames) invoke.remaining = std::floor(invoke.remaining);
        if (repeating) invoke.interval = InvokeNumber(args, 2, function, "interval");
        invoke.createdTick = invokeTick;
        invoke.function = args.get<sol::protected_function>(0);

        for (std::size_t i = repeating ? 3 : 2; i < args.size(); ++i)
            invoke.arguments.push_back(args.get<sol::object>(static_cast<int>(i)));

        instance.invokes.push_back(std::move(invoke));
        return instance.invokes.back().handle;
    }

    // The invoke whose handle is the first argument, or invokes.end() once it
    // has been called (one-shot) or cancelled.
    std::vector<PendingInvoke>::iterator FindInvoke(ScriptInstance& instance, const sol::variadic_args& args, const char* function) {
        if (ArgumentType(args, 0) != sol::type::number)
            throw sol::error(fmt::format("{}: expected a handle returned by an Invoke function, got {}", function, ArgumentTypeName(args, 0)));

        return std::ranges::find(instance.invokes, args.get<std::int64_t>(0), &PendingInvoke::handle);
    }

    void BindInvokeFunctions(ScriptInstance& instance) {
        const std::uint64_t serial = instance.serial;

        instance.environment.set_function("Invoke", [serial](const sol::variadic_args args) {
            return ScheduleInvoke(serial, "Invoke", InvokeClock::Scaled, false, args);
        });

        instance.environment.set_function("InvokeReal", [serial](const sol::variadic_args args) {
            return ScheduleInvoke(serial, "InvokeReal", InvokeClock::Real, false, args);
        });

        instance.environment.set_function("InvokeFrame", [serial](const sol::variadic_args args) {
            return ScheduleInvoke(serial, "InvokeFrame", InvokeClock::Frames, false, args);
        });

        instance.environment.set_function("InvokeRepeating", [serial](const sol::variadic_args args) {
            return ScheduleInvoke(serial, "InvokeRepeating", InvokeClock::Scaled, true, args);
        });

        instance.environment.set_function("CancelInvoke", [serial](const sol::variadic_args args) {
            ScriptInstance& owner = InvokeOwner(serial, "CancelInvoke");

            if (args.size() == 0) {
                owner.invokes.clear();
                return;
            }

            const auto it = FindInvoke(owner, args, "CancelInvoke");
            if (it != owner.invokes.end()) owner.invokes.erase(it);
        });

        instance.environment.set_function("IsInvoking", [serial](const sol::variadic_args args) {
            ScriptInstance& owner = InvokeOwner(serial, "IsInvoking");

            if (args.size() == 0) return !owner.invokes.empty();
            return FindInvoke(owner, args, "IsInvoking") != owner.invokes.end();
        });
    }

    // Counts down every active script's invokes and calls the ones that are
    // due. Runs once per frame, after Update and FixedUpdate.
    void TickInvokes() {
        // By index, and the instance looked up again after every call: a
        // called function can do anything another script callback can.
        for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
            ScriptInstance& instance = scriptInstances[i];

            // Disabled scripts' invokes wait, without counting down.
            if (instance.destroyed || !instance.enabled || instance.invokes.empty()) continue;

            std::vector<std::int64_t> due;

            for (PendingInvoke& invoke : instance.invokes) {
                if (invoke.createdTick == invokeTick) continue;

                // Paused: even ones already due wait for time to run again.
                if (invoke.clock == InvokeClock::Scaled && GameTime::timeScale <= 0.0f) continue;

                switch (invoke.clock) {
                    case InvokeClock::Scaled: invoke.remaining -= GameTime::deltaTime; break;
                    case InvokeClock::Real:   invoke.remaining -= GameTime::unscaledDeltaTime; break;
                    case InvokeClock::Frames: invoke.remaining -= 1.0; break;
                }

                if (invoke.remaining <= 0.0) due.push_back(invoke.handle);
            }

            for (const std::int64_t handle : due) {
                ScriptInstance& owner = scriptInstances[i];
                if (owner.destroyed || !owner.enabled) break;

                // An earlier call this tick can have cancelled it.
                const auto it = std::ranges::find(owner.invokes, handle, &PendingInvoke::handle);
                if (it == owner.invokes.end()) continue;

                const sol::protected_function function = it->function;
                const std::vector<sol::object> arguments = it->arguments;

                // At most one call per tick, however short the interval.
                if (it->interval >= 0.0) it->remaining = std::max(it->remaining + it->interval, 0.0);
                else owner.invokes.erase(it);

                const std::string scriptId = owner.scriptId;
                const std::string ownerLabel = DescribeOwner(owner.ownerKind, owner.ownerID);
                const ScriptInstanceID instanceID = owner.instanceID;

                const sol::protected_function_result result = function(sol::as_args(arguments));

                if (!result.valid()) {
                    const sol::error error = result;
                    ReportScriptError(fmt::format("Lua Invoke error in script '{}' on {} (instance {}): {}",
                                                  scriptId, ownerLabel, instanceID, error.what()));
                }
            }
        }
    }

    void RegisterInvokeMetadata() {
        using LuaBindingMetadata::Method;
        using LuaBindingMetadata::Param;

        LuaBindingMetadata::RegisterScriptFunction(Method("Invoke",
            {Param("fn", "function"), Param("delay", "number"), Param("...", "any")}, "integer",
            "Calls fn(...) after delay seconds of game time (follows GameTime.timeScale). A delay of 0 calls it next frame. "
            "Returns a handle for CancelInvoke and IsInvoking."));
        LuaBindingMetadata::RegisterScriptFunction(Method("InvokeReal",
            {Param("fn", "function"), Param("delay", "number"), Param("...", "any")}, "integer",
            "Like Invoke, but delay is real seconds: GameTime.timeScale doesn't slow or stop it."));
        LuaBindingMetadata::RegisterScriptFunction(Method("InvokeFrame",
            {Param("fn", "function"), Param("frames", "integer"), Param("...", "any")}, "integer",
            "Calls fn(...) after this many frames. 0 and 1 both mean next frame."));
        LuaBindingMetadata::RegisterScriptFunction(Method("InvokeRepeating",
            {Param("fn", "function"), Param("delay", "number"), Param("interval", "number"), Param("...", "any")}, "integer",
            "Calls fn(...) after delay seconds of game time, then every interval seconds until cancelled. At most once per frame."));
        LuaBindingMetadata::RegisterScriptFunction(Method("CancelInvoke",
            {Param("handle", "integer?")}, "",
            "Cancels the invoke with this handle. With no handle, cancels everything this script has scheduled."));
        LuaBindingMetadata::RegisterScriptFunction(Method("IsInvoking",
            {Param("handle", "integer?")}, "boolean",
            "True if the invoke with this handle is still waiting (a repeating one until it is cancelled). "
            "With no handle, true if this script has anything scheduled."));
    }

    bool LoadScriptIntoInstance(
        Level& level,
        const ScriptOwnerKind ownerKind,
        const ID ownerID,
        ScriptAttachmentData& script,
        const ScriptAsset& asset,
        ScriptInstance& instance
    ) {
        const std::string& assetId = asset.assetId;

        instance.ownerKind = ownerKind;
        instance.ownerID = ownerID;
        instance.instanceID = script.instanceID;
        instance.scriptId = assetId;
        instance.started = false;
        instance.enabled = false;
        instance.destroyed = false;

        instance.environment = sol::environment(lua, sol::create, lua.globals());
        instance.serial = nextInstanceSerial++;
        instance.invokes.clear();

        InjectOwnerGlobals(level, instance);
        instance.environment["Global"] = lua["Global"];
        BindInvokeFunctions(instance);

        LoadedChunk loadedScript = LoadScriptChunk(asset);

        if (!loadedScript.function) {
            ReportScriptError(fmt::format("Failed to load Lua script '{}': {}", ScriptChunkName(assetId), loadedScript.error));
            return false;
        }

        sol::protected_function scriptFunction = std::move(*loadedScript.function);
        sol::set_environment(instance.environment, scriptFunction);

        // Running the script body sets every field to its own inline default
        // (`maxHealth = 100`) and defines its lifecycle functions. The
        // serialized (possibly inspector-edited) values are applied AFTER
        // this, overwriting those inline defaults - see the loop below. This
        // ordering is what lets fields stay plain Lua variables instead of a
        // Public.Float(...)-style declarative call: the variable has to
        // actually be assigned by the script for it to exist at all, so the
        // serialized override necessarily has to come second.
        const sol::protected_function_result result = scriptFunction();

        if (!result.valid()) {
            const sol::error error = result;
            ReportScriptError(fmt::format("Failed to run Lua script '{}': {}", ScriptChunkName(assetId), error.what()));
            return false;
        }

        instance.exposedFields.clear();
        const auto assetIt = scriptAssets.find(assetId);

        if (assetIt != scriptAssets.end()) {
            for (const ScriptPublicField& field : assetIt->second.publicFields)
                if (field.isPrivate) instance.exposedFields.push_back(field.name);

            for (const ScriptPublicField& field : assetIt->second.publicFields) {
                const auto valueIt = script.publicValues.find(field.name);
                if (valueIt == script.publicValues.end()) continue;

                // Would overwrite the sector/entity binding injected above.
                if (ownerKind == ScriptOwnerKind::Sector && IsSectorOwnerGlobal(field.name)) {
                    spdlog::warn(
                        "Lua script '{}' declares public field '{}', which is reserved on sector scripts - ignoring its value",
                        assetId, field.name
                    );
                    continue;
                }

                instance.environment[field.name] = ResolveScriptValueImpl(lua, level, valueIt->second);
            }
        }

        for (const LifecycleCallback& callback : LifecycleCallbacks())
            if (CallbackAppliesTo(callback.doc.owner, ownerKind))
                instance.*callback.function = GetOptionalScriptFunction(instance.environment, callback.doc.name.c_str(), assetId);

        return true;
    }

    // `script` is what ResolveAttachment returned for `instance`.
    bool EffectiveEnabled(Level& level, const ScriptInstance& instance, const ScriptAttachmentData* script) {
        if (script == nullptr || !script->enabled) return false;

        switch (instance.ownerKind) {
            case ScriptOwnerKind::Entity: {
                const Entity* owner = level.GetEntity(instance.ownerID);
                return owner != nullptr && owner->HasFlag(Entity::EntityFlag::ENABLED);
            }

            // A sector has no enabled flag of its own, and a resolved
            // attachment already proves the sector still exists.
            case ScriptOwnerKind::Sector:
                return true;
        }

        return false;
    }

    // Creates (loads + runs the body of) one script instance for `script`,
    // owned by the entity/sector `ownerID`, without registering it.
    // Everything that can go wrong is logged and returns nullopt.
    std::optional<ScriptInstance> CreateScriptInstance(Level& level, const ScriptOwnerKind ownerKind, const ID ownerID,
                                                       ScriptAttachmentData& script) {
        const std::string ownerLabel = DescribeOwner(ownerKind, ownerID);
        const std::string assetId = NormalizeScriptId(script.fileName);

        if (assetId.empty()) {
            spdlog::warn("Skipping script component with empty file name on {}", ownerLabel);
            return std::nullopt;
        }

        const fs::path path = GetScriptPathFromId(assetId);

        if (!AssetFS::Exists(path)) {
            spdlog::error("Lua script does not exist: {}", path.string());
            return std::nullopt;
        }

        ScriptAsset& asset = LoadOrRefreshScriptAsset(assetId, path);
        ReconcilePublicValues(script, asset, ownerLabel);

        ScriptInstance instance;

        if (!LoadScriptIntoInstance(level, ownerKind, ownerID, script, asset, instance)) return std::nullopt;

        return instance;
    }

    void RegisterInstance(ScriptInstance&& instance) {
        if (instance.ownerKind == ScriptOwnerKind::Entity) instanceIndexById[instance.instanceID] = scriptInstances.size();
        scriptInstances.push_back(std::move(instance));
    }

    // Creates one script instance and registers it. Never while
    // scriptInstances is being looped over - see addedInstances.
    void InstantiateScript(Level& level, const ScriptOwnerKind ownerKind, const ID ownerID, ScriptAttachmentData& script) {
        if (std::optional<ScriptInstance> instance = CreateScriptInstance(level, ownerKind, ownerID, script))
            RegisterInstance(std::move(*instance));
    }

    // Moves Entity:AddComponent("Script") instances into scriptInstances.
    // Only where nothing is looping over scriptInstances.
    void RegisterAddedInstances() {
        for (ScriptInstance& instance : addedInstances) RegisterInstance(std::move(instance));
        addedInstances.clear();
    }

    // Flushes Entity:Destroy() requests queued this frame, AND drops any
    // instance already marked destroyed (e.g. Update() found its
    // ComponentScript had been removed directly, outside Entity:Destroy)
    // from the registry. Always safe to call even with nothing queued.
    void ProcessPendingDestroys(Level& level) {
        // So a script added this frame to an entity destroyed this frame
        // is torn down with it.
        RegisterAddedInstances();

        // By index: an Entity Destroyed event's dispatches can queue more.
        for (size_t i = 0; i < pendingDestroys.size(); ++i) {
            const ID entityId = pendingDestroys[i];

            // Before anything is torn down, so its own dispatches still run.
            EventSystem::FireEntityDestroyed(level, entityId);

            // Its saved Object State goes with it.
            if (const Entity* entity = level.GetEntity(entityId); entity != nullptr && entity->HasFlag(Entity::EntityFlag::SAVE_STATE))
                ObjectStateSaves::ForgetEntity(level, entityId);

            for (ScriptInstance& instance : scriptInstances) {
                // ownerID is a sector ID for sector scripts - it must never
                // be mistaken for an entity ID here.
                if (instance.ownerKind != ScriptOwnerKind::Entity || instance.ownerID != entityId) continue;
                CallDestroy(instance);
            }

            // Otherwise its OpenAL source outlives it and keeps playing where
            // the entity died.
            for (ComponentAudioSource* audio : level.audioSources.GetAll(entityId)) AudioSystem::DestroySource(*audio);

            level.DestroyEntity(entityId);
        }

        pendingDestroys.clear();

        if (std::ranges::any_of(scriptInstances, [](const ScriptInstance& instance) { return instance.destroyed; })) {
            std::erase_if(scriptInstances, [](const ScriptInstance& instance) { return instance.destroyed; });
            RebuildInstanceIndex();
        }
    }

    // The ID of the sector the entity is in, or INVALID_ID when it is outside
    // the map or has no transform.
    ID GetEntitySectorID(Level& level, const ID entityID) {
        const ComponentTransform* transform = level.transforms.Get(entityID);

        if (transform == nullptr || transform->sectorIndex < 0 ||
            transform->sectorIndex >= static_cast<int>(level.sectors.size()))
            return INVALID_ID;

        return level.sectors[transform->sectorIndex].id;
    }

    bool CollisionPairLess(const PhysicsSystem::CollisionPair& lhs, const PhysicsSystem::CollisionPair& rhs) {
        return lhs.a != rhs.a ? lhs.a < rhs.a : lhs.b < rhs.b;
    }

    using ContactCallback = sol::protected_function ScriptInstance::*;

    // One Enter/every-frame/Exit callback family, e.g. OnCollision*.
    struct ContactCallbacks {
        ContactCallback enter;
        ContactCallback stay;
        ContactCallback exit;
        const char* enterName;
        const char* stayName;
        const char* exitName;
    };

    constexpr ContactCallbacks kCollisionCallbacks = {
        &ScriptInstance::onCollisionEnterFunction,
        &ScriptInstance::onCollisionFunction,
        &ScriptInstance::onCollisionExitFunction,
        "OnCollisionEnter", "OnCollision", "OnCollisionExit"
    };

    constexpr ContactCallbacks kTriggerCallbacks = {
        &ScriptInstance::onTriggerEnterFunction,
        &ScriptInstance::onTriggerFunction,
        &ScriptInstance::onTriggerExitFunction,
        "OnTriggerEnter", "OnTrigger", "OnTriggerExit"
    };

    // Diffs this frame's `contacts` against `last` (then replaces it) and
    // fires `callbacks` on both entities of every pair, each getting the
    // other one as its argument.
    void DispatchContactSet(
        Level& level,
        const std::vector<PhysicsSystem::CollisionPair>& contacts,
        std::vector<PhysicsSystem::CollisionPair>& last,
        const ContactCallbacks& callbacks
    ) {
        if (contacts.empty() && last.empty()) return;

        std::vector<PhysicsSystem::CollisionPair> now = contacts;
        std::ranges::sort(now, CollisionPairLess);
        now.erase(std::unique(now.begin(), now.end()), now.end());

        std::vector<PhysicsSystem::CollisionPair> entered;
        std::vector<PhysicsSystem::CollisionPair> exited;
        std::ranges::set_difference(now, last, std::back_inserter(entered), CollisionPairLess);
        std::ranges::set_difference(last, now, std::back_inserter(exited), CollisionPairLess);

        last = now;

        // A contact that ended because one side was disabled is dropped
        // without an Exit; it gets a fresh Enter once that side is back.
        std::erase_if(exited, [&](const PhysicsSystem::CollisionPair& pair) {
            const Entity* a = level.GetEntity(pair.a);
            const Entity* b = level.GetEntity(pair.b);
            return (a != nullptr && !a->HasFlag(Entity::EntityFlag::ENABLED)) || (b != nullptr && !b->HasFlag(Entity::EntityFlag::ENABLED));
        });

        // Entity ID -> indices of its scripts that define any of these
        // callbacks, so entities without one cost nothing below.
        std::unordered_map<ID, std::vector<size_t>> listeners;

        for (size_t i = 0; i < scriptInstances.size(); ++i) {
            const ScriptInstance& instance = scriptInstances[i];
            if (instance.ownerKind != ScriptOwnerKind::Entity) continue;

            if ((instance.*callbacks.enter).valid() ||
                (instance.*callbacks.stay).valid() ||
                (instance.*callbacks.exit).valid())
                listeners[instance.ownerID].push_back(i);
        }

        if (listeners.empty()) return;

        const auto notify = [&](const ID self, const ID other, const ContactCallback callback, const char* stageName) {
            const auto it = listeners.find(self);
            if (it == listeners.end()) return;

            for (const size_t index : it->second) {
                const ScriptInstance& instance = scriptInstances[index];
                if (instance.destroyed || !instance.enabled) continue;

                CallLifecycle(instance, instance.*callback, stageName, ScriptEntity{&level, other});
            }
        };

        const auto notifyBoth = [&](const std::vector<PhysicsSystem::CollisionPair>& pairs,
                                    const ContactCallback callback, const char* stageName) {
            for (const PhysicsSystem::CollisionPair& pair : pairs) {
                notify(pair.a, pair.b, callback, stageName);
                notify(pair.b, pair.a, callback, stageName);
            }
        };

        // Exits first, then enters, then every contact that is touching this
        // frame (enter frame included).
        notifyBoth(exited, callbacks.exit, callbacks.exitName);
        notifyBoth(entered, callbacks.enter, callbacks.enterName);
        notifyBoth(now, callbacks.stay, callbacks.stayName);
    }

    // The callbacks a script can define and the globals InjectOwnerGlobals()
    // / LoadScriptIntoInstance() put into its environment.
    void RegisterScriptEnvironmentMetadata() {
        for (const LifecycleCallback& callback : LifecycleCallbacks())
            LuaBindingMetadata::RegisterCallback(callback.doc);

        LuaBindingMetadata::RegisterScriptGlobal(LuaBindingMetadata::Prop("entity", "Entity", true,
            "The Entity this script is attached to. Invalid in sector scripts."));
        LuaBindingMetadata::RegisterScriptGlobal(LuaBindingMetadata::Prop("sector", "Sector", true,
            "Sector scripts only: the sector this script is attached to."));
        LuaBindingMetadata::RegisterScriptGlobal(LuaBindingMetadata::Prop("Global", "table", false,
            "One table shared by every script. Kept across level changes, empty again each time the game starts."));
    }

    void RegisterGameTimeMetadata() {
        LuaBindingMetadata::RegisterType(LuaBindingMetadata::GlobalTable("GameTime", "Global frame-timing table.", {
            LuaBindingMetadata::Prop("deltaTime", "number", true, "Seconds since the last Update(), times timeScale."),
            LuaBindingMetadata::Prop("unscaledDeltaTime", "number", true, "Real seconds since the last Update(), ignoring timeScale."),
            LuaBindingMetadata::Prop("timeScale", "number", false,
                "How fast game time runs: 1 normal, 0.5 half speed, 0 paused. Never negative. Back to 1 when the game starts; kept across level changes."),
            LuaBindingMetadata::Prop("time", "number", true, "Seconds of game time since the game started, following timeScale."),
            LuaBindingMetadata::Prop("unscaledTime", "number", true, "Real seconds the game has run since it started, ignoring timeScale."),
            LuaBindingMetadata::Prop("frameCount", "integer", true, "Frames the game has run since it started."),
            LuaBindingMetadata::Prop("fixedDeltaTime", "number", true, "The fixed step FixedUpdate() runs on: 1 / the project's Fixed Update Rate (1/35 by default)."),
            LuaBindingMetadata::Prop("osTime", "integer", true, "Wall-clock time: whole seconds since the Unix epoch (1970-01-01 UTC)."),
            LuaBindingMetadata::Prop("fps", "integer", true, "Get the current frames-per-second"),
            LuaBindingMetadata::Prop("timeInSeconds", "integer", true, "Get the time in seconds since the engine started")
        }));
    }

    void RegisterGameTimeBindings(sol::state& luaState) {
        RegisterGameTimeMetadata();

        luaState.new_usertype<ScriptGameTime>(
            "ScriptGameTime",
            sol::no_constructor,

            "deltaTime",
            sol::property([](const ScriptGameTime&) { return GameTime::deltaTime; }),

            "unscaledDeltaTime",
            sol::property([](const ScriptGameTime&) { return GameTime::unscaledDeltaTime; }),

            "timeScale",
            sol::property(
                [](const ScriptGameTime&) { return GameTime::timeScale; },
                [](ScriptGameTime&, const sol::object& value) {
                    if (value.get_type() != sol::type::number)
                        throw sol::error("GameTime.timeScale must be a number");
                    GameTime::SetTimeScale(value.as<float>());
                }),

            "time",
            sol::property([](const ScriptGameTime&) { return GameTime::time; }),

            "unscaledTime",
            sol::property([](const ScriptGameTime&) { return GameTime::unscaledTime; }),

            "frameCount",
            sol::property([](const ScriptGameTime&) { return static_cast<std::int64_t>(GameTime::frameCount); }),

            // Matches Unity's Time.fixedDeltaTime - the fixed step FixedUpdate
            // runs on. See the FixedTimeStep comment above for why engine
            // physics doesn't use it yet.
            "fixedDeltaTime",
            sol::property([](const ScriptGameTime&) { return FixedTimeStep(); }),

            "osTime",
            sol::property([](const ScriptGameTime&) {
                const auto now = std::chrono::system_clock::now();

                // Convert duration since epoch to integer seconds
                const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
                return seconds;
            }),

            "fps",
            sol::property([](const ScriptGameTime&) {
                return GameTime::GetFPS();
            }),

            "timeInSeconds",
            sol::property([](const ScriptGameTime&) {
                return GameTime::timeInSeconds;
            })
        );

        luaState["GameTime"] = ScriptGameTime {};
    }

    // Registers the "Behaviour" usertype (ScriptBehaviourRef). Only
    // __index/__newindex are bound - see the comment on
    // ScriptBehaviourRef::LuaGet/LuaSet in LuaWrappers.hpp for why isValid/
    // entity/enabled are handled inside those two functions instead of
    // being registered as ordinary usertype properties.
    // behaviour.field / behaviour:Function(): ScriptBehaviourRef::LuaGet as a
    // plain C function. Through sol2 every read copied the key into a
    // std::string and the value into a registry reference (~340 ns for
    // `isValid`, measured 2026-12-06). Same results and the same error.
    int BehaviourIndex(lua_State* L) {
        // Arg 1 is always a Behaviour: this is its own metatable's __index.
        const ScriptBehaviourRef& ref = *sol::stack::get<ScriptBehaviourRef*>(L, 1);

        const int keyType = lua_type(L, 2);
        if (keyType != LUA_TSTRING && keyType != LUA_TNUMBER) {
            lua_pushnil(L);
            return 1;
        }
        std::size_t length = 0;
        const char* keyText = lua_tolstring(L, 2, &length); // a number key becomes its text, as before
        const std::string_view key(keyText, length);

        if (key == "isValid") {
            lua_pushboolean(L, ref.IsValid());
            return 1;
        }
        if (key == "entity") return sol::stack::push(L, ref.GetEntity());
        if (key == "enabled") {
            lua_pushboolean(L, ref.GetEnabled());
            return 1;
        }

        const ScriptInstance* instance = ref.OwnerCurrent() ? FindInstanceById(ref.instanceID) : nullptr;
        if (instance == nullptr || instance->ownerID != ref.ownerID || instance->destroyed || !instance->environment.valid()) {
            lua_pushnil(L);
            return 1;
        }

        if (IsExposedField(*instance, key)) {
            lua_pushfstring(L, "'%s' is an exposed field of script '%s.lua' - other scripts can't read or write it (declare it public instead)",
                            keyText, instance->scriptId.c_str());
            return lua_error(L); // nothing with a destructor is alive here
        }

        // Not raw: like before, a name the script doesn't have reads the globals.
        instance->environment.push(L);
        lua_pushvalue(L, 2);
        lua_gettable(L, -2);
        return 1;
    }

    // __index wrapper for sol2 usertypes: remembers each method it hands out.
    // sol2 makes a new C closure for every method lookup (~180 ns and 64
    // bytes of garbage for `e:HasTag(...)`, measured 2026-12-06), though a
    // type's methods never change. Upvalue 1 is sol2's own __index, upvalue 2
    // the type's table of methods found so far. Only C functions are kept:
    // sol2 methods are C closures, while properties give values; no engine
    // property returns a C function.
    int CachedUsertypeIndex(lua_State* L) {
        const bool stringKey = lua_type(L, 2) == LUA_TSTRING;
        if (stringKey) {
            lua_pushvalue(L, 2);
            if (lua_rawget(L, lua_upvalueindex(2)) != LUA_TNIL) return 1;
            lua_pop(L, 1);
        }

        lua_pushvalue(L, lua_upvalueindex(1));
        lua_pushvalue(L, 1);
        lua_pushvalue(L, 2);
        lua_call(L, 2, 1);

        if (stringKey && lua_iscfunction(L, -1)) {
            lua_pushvalue(L, 2);
            lua_pushvalue(L, -2);
            lua_rawset(L, lua_upvalueindex(2));
        }
        return 1;
    }

    // Puts CachedUsertypeIndex in front of every sol2 usertype metatable's
    // __index (sol2 keeps them in the registry under "sol.<type>..." names).
    // Behaviour's __index is dynamic (another script's fields) and is left alone.
    void CacheUsertypeMethods(lua_State* L) {
        std::vector<int> metatables;
        lua_pushnil(L);
        while (lua_next(L, LUA_REGISTRYINDEX) != 0) {
            // Key at -2, value at -1. Never lua_tolstring a non-string key here: it would break lua_next.
            if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TTABLE) {
                const std::string_view name = lua_tostring(L, -2);
                if (name.starts_with("sol.")) {
                    lua_pushvalue(L, -1);
                    metatables.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
                }
            }
            lua_pop(L, 1);
        }

        for (const int ref : metatables) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
            const int meta = lua_gettop(L);
            lua_pushliteral(L, "__index");
            lua_rawget(L, meta);
            const lua_CFunction index = lua_tocfunction(L, -1);
            if (index != nullptr && index != BehaviourIndex && index != CachedUsertypeIndex) {
                // Stack: meta, original __index.
                lua_createtable(L, 0, 16);
                lua_pushcclosure(L, CachedUsertypeIndex, 2);
                lua_pushliteral(L, "__index");
                lua_insert(L, -2);
                lua_rawset(L, meta);
            }
            lua_settop(L, meta - 1);
            luaL_unref(L, LUA_REGISTRYINDEX, ref);
        }
    }

    void RegisterBehaviourRefBindings(sol::state& luaState) {
        luaState.new_usertype<ScriptBehaviourRef>(
            "Behaviour",
            sol::no_constructor,

            sol::meta_function::index, &ScriptBehaviourRef::LuaGet,
            sol::meta_function::new_index, &ScriptBehaviourRef::LuaSet
        );

        // Reads go straight to BehaviourIndex instead of through sol2.
        lua_State* L = luaState.lua_state();
        for (const std::string* name : {&sol::usertype_traits<ScriptBehaviourRef>::metatable(),
                                        &sol::usertype_traits<ScriptBehaviourRef*>::metatable(),
                                        &sol::usertype_traits<sol::d::u<ScriptBehaviourRef>>::metatable()}) {
            luaL_getmetatable(L, name->c_str());
            if (lua_istable(L, -1)) {
                lua_pushliteral(L, "__index");
                lua_pushcfunction(L, BehaviourIndex);
                lua_rawset(L, -3);
            }
            lua_pop(L, 1);
        }

        // Behaviour's real shape is dynamic (see LuaGet/LuaSet) so LuaLS
        // cannot infer its fields the way it can a normal usertype - this at
        // least documents the three names LuaGet/LuaSet special-case.
        // Anything else read/written through a Behaviour reference is
        // whatever the target script itself declares.
        LuaBindingMetadata::RegisterType({
            .name = "Behaviour",
            .doc = "A safe reference to one script instance, anywhere in the level. "
                   "Indexing it (behaviour.someField, behaviour:SomeFunction()) forwards "
                   "into that script's own fields/functions.",
            .properties = {
                {.name = "isValid", .luaType = "boolean", .readOnly = true, .doc = "False once the target script/Entity no longer exists."},
                {.name = "entity", .luaType = "Entity", .readOnly = true, .doc = "The Entity this script is attached to."},
                {.name = "enabled", .luaType = "boolean", .doc = "This script instance's own enabled flag."},
            }
        });
    }

    void RegisterBindings(LuaScriptSystem& scriptSystem) {
        scriptSystem.RegisterMathBindings(lua);
        scriptSystem.RegisterVectorBindings(lua);
        scriptSystem.RegisterComponentBindings(lua);
        scriptSystem.RegisterEntityBindings(lua);
        scriptSystem.RegisterInputBindings(lua);
        scriptSystem.RegisterEditorFunctionBindings(lua);
        scriptSystem.RegisterGameBindings(lua);
        scriptSystem.RegisterWallBindings(lua);
        scriptSystem.RegisterSectorBindings(lua);
        scriptSystem.RegisterSavingBindings(lua);
        scriptSystem.RegisterMusicBindings(lua);
        scriptSystem.RegisterRendererBindings(lua);

        RegisterGameTimeBindings(lua);
        RegisterBehaviourRefBindings(lua);
        RegisterScriptEnvironmentMetadata();
        RegisterInvokeMetadata();
    }
}

// ============================================================================
// LuaScriptRuntime - the seam LuaWrappers.hpp's header-only wrapper structs
// call into. See LuaScriptRuntime.hpp for the contract.
// ============================================================================

namespace LuaScriptRuntime {
    void QueueEntityScriptsStart(const ID entityId) {
        pendingScriptStarts.push_back(entityId);
    }

    sol::object AddEntityScript(Level& level, const ID entityId, const std::string& name, const sol::this_state state) {
        const std::string assetId = FindScriptIdByName(name);

        Entity* entity = level.GetEntity(entityId);
        if (entity == nullptr) return sol::make_object(state, sol::lua_nil);

        ComponentScript& attached = entity->AddScript();
        attached.fileName = assetId;
        const ScriptInstanceID instanceID = attached.instanceID;

        // A copy: the script's top-level code can spawn entities, which can
        // move level.scripts. Its reconciled field values are copied back.
        ComponentScript loaded = attached;
        std::optional<ScriptInstance> instance = CreateScriptInstance(level, ScriptOwnerKind::Entity, entityId, loaded);

        ComponentScript* script = level.scripts.GetByID(instanceID);
        if (!instance || script == nullptr) {
            // Already reported; a script that can't run isn't left attached.
            if (Entity* owner = level.GetEntity(entityId)) owner->RemoveScript(instanceID);
            return sol::make_object(state, sol::lua_nil);
        }

        script->publicValues = std::move(loaded.publicValues);
        script->schemaHash = loaded.schemaHash;

        ScriptInstance& added = addedInstances.emplace_back(std::move(*instance));

        // Like a script that was there from the start: OnEnable now, and
        // Start before its first Update - see LuaScriptSystem::Update.
        if (EffectiveEnabled(level, added, script)) {
            added.enabled = true;
            CallLifecycle(added, added.onEnableFunction, "OnEnable");
        }

        return sol::make_object(state, ScriptBehaviourRef{&level, entityId, instanceID});
    }

    bool IsInstanceValid(const ID entityId, const ScriptInstanceID instanceId) {
        const ScriptInstance* instance = FindInstanceById(instanceId);
        return instance != nullptr && instance->ownerID == entityId && !instance->destroyed;
    }

    bool GetInstanceEnabled(Level& level, const ID entityId, const ScriptInstanceID instanceId) {
        const ComponentScript* script = level.scripts.GetByID(instanceId);
        return script != nullptr && script->ownerID == entityId && script->enabled;
    }

    void SetInstanceEnabled(Level& level, const ID entityId, const ScriptInstanceID instanceId, const bool enabled) {
        ComponentScript* script = level.scripts.GetByID(instanceId);
        if (script == nullptr || script->ownerID != entityId) return;
        script->enabled = enabled;
    }

    sol::object GetInstanceField(const ID entityId, const ScriptInstanceID instanceId, const std::string& key, const sol::this_state state) {
        const sol::state_view luaView(state);

        const ScriptInstance* instance = FindInstanceById(instanceId);

        if (instance == nullptr || instance->ownerID != entityId || instance->destroyed || !instance->environment.valid())
            return sol::make_object(luaView, sol::lua_nil);

        ThrowIfExposedField(*instance, key);
        return instance->environment.get<sol::object>(key);
    }

    void SetInstanceField(const ID entityId, const ScriptInstanceID instanceId, const std::string& key, sol::object value) {
        ScriptInstance* instance = FindInstanceById(instanceId);

        if (instance == nullptr || instance->ownerID != entityId || instance->destroyed || !instance->environment.valid())
            return;

        ThrowIfExposedField(*instance, key);
        instance->environment[key] = std::move(value);
    }

    void QueueEntityDestroy(const ID entityId) {
        if (entityId == INVALID_ENTITY_ID) return;
        if (std::ranges::find(pendingDestroys, entityId) == pendingDestroys.end())
            pendingDestroys.push_back(entityId);
    }

    sol::object ResolveScriptValue(const sol::state_view luaView, Level& level, const ScriptValue& value) {
        return ResolveScriptValueImpl(luaView, level, value);
    }
}

// ============================================================================
// LuaScriptSystem
// ============================================================================

bool LuaScriptSystem::Initialize() {
    try {
        lua.open_libraries(
            sol::lib::base,
            sol::lib::math,
            sol::lib::table,
            sol::lib::string
        );

        RegisterBindings(*this);
        // After every usertype exists.
        CacheUsertypeMethods(lua.lua_state());

        // Shared by every script. Made here and not in Start() so it lives as
        // long as this Lua state - the whole game session, across level
        // changes - and starts empty again only on the next Initialize().
        lua["Global"] = lua.create_table();

        // Best-effort: regenerate the LuaLS stub file every time scripting
        // initializes, so it never drifts from the metadata registered
        // above. Only covers Entity/Behaviour today - see
        // LuaBindingMetadata.hpp's scope note. Failure here (e.g. no project
        // loaded yet) is non-fatal - it only affects editor autocomplete.
        if (ProjectManager::HasProject()) {
            // Project root, not Assets, so it is never exported or shown as an asset.
            const fs::path stubDirectory = ProjectManager::GetProjectFolder() / ".luals";
            std::error_code ec;
            fs::create_directories(stubDirectory, ec);

            if (!ec) LuaBindingMetadata::GenerateLuaLSStub((stubDirectory / "tilky_api.lua").string());
        }

        spdlog::info("Lua scripting initialized");
        return true;
    }
    catch (const std::exception &e) {
        spdlog::critical("Failed to initialize Lua scripting {}", e.what());
        return false;
    }
}

void LuaScriptSystem::Start(Level& level) {

    ZoneScopedN("Scripting::Start");
    {
        ZoneScopedN("Scripting::Clear");
        scriptInstances.clear();
        instanceIndexById.clear();
        pendingDestroys.clear();
        pendingScriptStarts.clear();
        addedInstances.clear();
        // A new play session reads fresh copies of any prefab in an Entity field.
        Prefab::ClearScriptCopies();
        fixedUpdateAccumulator = 0.0f;
        invokeTick = 0;
        // Handles from the last session point at a level that is gone.
        LuaWrapperCache::Reset();
    }
    {
        ZoneScopedN("Scripting::Init");
        for (ComponentScript& script : level.scripts.components)
            InstantiateScript(level, ScriptOwnerKind::Entity, script.ownerID, script);

        // Sector scripts come after every entity script, in sector order.
        for (Sector& sector : level.sectors)
            for (SectorScript& script : sector.scripts)
                InstantiateScript(level, ScriptOwnerKind::Sector, sector.id, script);
    }
    // Whoever is already inside a sector when the level starts is the
    // baseline - no OnEntityEnter for them.
    lastSectorOccupants.clear();
    for (const Sector& sector : level.sectors) lastSectorOccupants[sector.id] = sector.entitiesInside;

    // Same for OnSectorChange: the sector an entity starts in is the baseline.
    lastEntitySectors.clear();
    for (const ScriptInstance& instance : scriptInstances)
        if (instance.ownerKind == ScriptOwnerKind::Entity)
            lastEntitySectors[instance.ownerID] = GetEntitySectorID(level, instance.ownerID);

    lastCollisions.clear();
    lastTriggers.clear();

    // First activation: OnEnable before Start, matching Unity's ordering on
    // an object's first activation.
    {
        ZoneScopedN("Scripting::CallStart");
        for (ScriptInstance& instance : scriptInstances) {
            const ScriptAttachmentData* script = ResolveAttachment(level, instance);
            if (!EffectiveEnabled(level, instance, script)) continue;

            instance.enabled = true;
            CallLifecycle(instance, instance.onEnableFunction, "OnEnable");
            CallLifecycle(instance, instance.startFunction, "Start");
            instance.started = true;
        }
    }
}

void LuaScriptSystem::Update(Level& level) {
    // First, so whatever this frame's callbacks schedule waits for the next one.
    ++invokeTick;

    // Before the spawned entities below, which skip scripts that already have one.
    RegisterAddedInstances();

    // Spawned since the last frame: their scripts get instances now, outside
    // any loop over scriptInstances, and Start below like any other.
    for (const ID entityId : std::exchange(pendingScriptStarts, {})) {
        for (ComponentScript* script : level.scripts.GetAll(entityId))
            if (FindInstanceById(script->instanceID) == nullptr)
                InstantiateScript(level, ScriptOwnerKind::Entity, entityId, *script);
    }

    for (ScriptInstance& instance : scriptInstances) {
        if (instance.destroyed) continue;

        const ScriptAttachmentData* script = ResolveAttachment(level, instance);

        // The attachment disappeared out from under this instance (a
        // ComponentScript removed directly rather than through
        // Entity:Destroy(), or a sector script whose script or whole
        // sector was deleted) - tear it down the same way a queued destroy
        // would. destroyed instances are skipped from here on and dropped at
        // the end of the frame by ProcessPendingDestroys.
        if (script == nullptr) {
            CallDestroy(instance);
            continue;
        }

        const bool effectiveEnabled = EffectiveEnabled(level, instance, script);

        if (effectiveEnabled != instance.enabled) {
            instance.enabled = effectiveEnabled;

            if (effectiveEnabled) {
                CallLifecycle(instance, instance.onEnableFunction, "OnEnable");

                if (!instance.started) {
                    CallLifecycle(instance, instance.startFunction, "Start");
                    instance.started = true;
                }
            }
            else CallLifecycle(instance, instance.onDisableFunction, "OnDisable");
        }

        // Added with Entity:AddComponent, which already ran OnEnable.
        if (instance.enabled && !instance.started) {
            CallLifecycle(instance, instance.startFunction, "Start");
            instance.started = true;
        }

        if (!instance.enabled) continue;
        {
            ZoneScopedN("Scripting::CallUpdate");
            ZoneText(instance.scriptId.c_str(), instance.scriptId.size());
            CallLifecycle(instance, instance.updateFunction, "Update");
        }
    }

    {
        ZoneScopedN("Scripting::FixedUpdate");
        const float fixedTimeStep = FixedTimeStep();
        fixedUpdateAccumulator += GameTime::deltaTime;
        int fixedSteps = 0;

        while (fixedUpdateAccumulator >= fixedTimeStep && fixedSteps < kMaxFixedStepsPerFrame) {
            for (ScriptInstance& instance : scriptInstances) {
                if (instance.destroyed || !instance.enabled) continue;
                CallLifecycle(instance, instance.fixedUpdateFunction, "FixedUpdate");
            }

            fixedUpdateAccumulator -= fixedTimeStep;
            ++fixedSteps;
        }
    }

    {
        ZoneScopedN("Scripting::Invokes");
        TickInvokes();
    }

    // Deliberately NOT flushing pendingDestroys here - see
    // FlushPendingDestroys's declaration comment in LuaScripting.hpp.
    // LevelSystem::Update() calls it once, after this frame's physics and
    // transform-sync work has finished.
}

void LuaScriptSystem::DispatchSectorOccupancyEvents(Level& level) {
    for (const Sector& sector : level.sectors) {
        std::vector<ID>& before = lastSectorOccupants[sector.id];

        // Compared before copying: most sectors don't change in a frame.
        if (sector.entitiesInside == before) continue;

        // Copied: a handler can move entities, which rewrites entitiesInside.
        const std::vector<ID> now = sector.entitiesInside;

        std::vector<ID> entered;
        std::vector<ID> exited;

        for (const ID id : now)
            if (std::ranges::find(before, id) == before.end()) entered.push_back(id);
        for (const ID id : before)
            if (std::ranges::find(now, id) == now.end()) exited.push_back(id);

        before = now;

        const ID sectorID = sector.id;

        // By index: a handler can't add instances, but keep it safe anyway.
        for (size_t i = 0; i < scriptInstances.size(); ++i) {
            const ScriptInstance& instance = scriptInstances[i];

            if (instance.ownerKind != ScriptOwnerKind::Sector || instance.ownerID != sectorID) continue;
            if (instance.destroyed || !instance.enabled) continue;

            // Exits first, so a script counting occupants never sees one
            // entity in two places.
            for (const ID id : exited)
                CallLifecycle(instance, instance.onEntityExitFunction, "OnEntityExit", ScriptEntity{&level, id});
            for (const ID id : entered)
                CallLifecycle(instance, instance.onEntityEnterFunction, "OnEntityEnter", ScriptEntity{&level, id});
        }
    }
}

void LuaScriptSystem::DispatchSectorChangeEvents(Level& level) {
    // Entity ID -> its new sector ID. Collected first, so an entity with
    // several scripts is only compared once and every script sees the change.
    std::vector<std::pair<ID, ID>> changed;

    for (const ScriptInstance& instance : scriptInstances) {
        if (instance.ownerKind != ScriptOwnerKind::Entity || instance.destroyed) continue;

        const ID sectorID = GetEntitySectorID(level, instance.ownerID);
        const auto [it, inserted] = lastEntitySectors.try_emplace(instance.ownerID, sectorID);

        // First time this entity is seen: its current sector is the baseline.
        if (inserted || it->second == sectorID) continue;

        it->second = sectorID;
        changed.emplace_back(instance.ownerID, sectorID);
    }

    for (const auto& [entityID, sectorID] : changed) {
        const sol::object sectorObject = sectorID == INVALID_ID
            ? sol::make_object(lua, sol::lua_nil)
            : sol::make_object(lua, ScriptSector{&level, sectorID});

        // By index: a handler can't add instances, but keep it safe anyway.
        for (size_t i = 0; i < scriptInstances.size(); ++i) {
            const ScriptInstance& instance = scriptInstances[i];

            if (instance.ownerKind != ScriptOwnerKind::Entity || instance.ownerID != entityID) continue;
            if (instance.destroyed || !instance.enabled) continue;

            CallLifecycle(instance, instance.onSectorChangeFunction, "OnSectorChange", sectorObject);
        }
    }
}

void LuaScriptSystem::DispatchContactEvents(Level& level, const PhysicsSystem::Contacts& contacts) {
    DispatchContactSet(level, contacts.collisions, lastCollisions, kCollisionCallbacks);
    DispatchContactSet(level, contacts.triggers, lastTriggers, kTriggerCallbacks);
}

namespace {
    template<typename Argument>
    bool DispatchToEntityScripts(const ID entityID, const std::string& functionName, const Argument& argument) {
        bool defined = false;

        // By index: a handler can attach a script, which can grow the vector.
        for (size_t i = 0; i < scriptInstances.size(); ++i) {
            if (scriptInstances[i].ownerKind != ScriptOwnerKind::Entity || scriptInstances[i].ownerID != entityID) continue;
            if (scriptInstances[i].destroyed) continue;

            const sol::object value = scriptInstances[i].environment[functionName];
            if (value.get_type() != sol::type::function) continue;

            defined = true;
            if (!scriptInstances[i].enabled) continue;

            // Copied: the instance can move while the handler runs.
            const sol::protected_function function = value.as<sol::protected_function>();
            const ScriptInstance instance = scriptInstances[i];
            CallLifecycle(instance, function, functionName.c_str(), argument);
        }

        return defined;
    }
}

bool LuaScriptSystem::DispatchEntityEvent(Level&, const ID entityID, const std::string& functionName,
                                          const std::string& argument) {
    return DispatchToEntityScripts(entityID, functionName, argument);
}

bool LuaScriptSystem::DispatchEntityEvent(Level& level, const ID entityID, const std::string& functionName,
                                          const ID argumentEntityID) {
    const sol::object argument = level.GetEntity(argumentEntityID) == nullptr
        ? sol::make_object(lua, sol::lua_nil)
        : sol::make_object(lua, ScriptEntity{&level, argumentEntityID});

    return DispatchToEntityScripts(entityID, functionName, argument);
}

namespace {
    // `public function F()` compiles to `function F(__self)`, so a function is
    // public when its first parameter has that name. Read from the debug info,
    // which the exporter's bytecode keeps.
    bool IsPublicFunction(const sol::protected_function& function) {
        lua_State* state = function.lua_state();
        function.push(state);
        const char* firstParameter = lua_getlocal(state, nullptr, 1); // pops the function
        return firstParameter != nullptr && std::string_view(firstParameter) == LuaScriptCompiler::kSelfParameter;
    }
}

void LuaScriptSystem::CallPublicFunction(Level& level, const bool onSector, const ID ownerID, const std::string& script,
                                         const std::string& functionName) {
    const ScriptOwnerKind ownerKind = onSector ? ScriptOwnerKind::Sector : ScriptOwnerKind::Entity;
    const std::string where = fmt::format("Call Lua Function dispatch on {}", DescribeOwner(ownerKind, ownerID));

    if (script.empty() || functionName.empty()) {
        ReportScriptError(fmt::format("{}: {}", where, script.empty() ? "no script picked" : "no function name given"));
        return;
    }

    // Every copy of the script on the owner, by instance ID (the handlers
    // below can change the script lists).
    const std::string scriptId = NormalizeScriptId(script);
    std::vector<std::pair<ScriptInstanceID, bool>> attached; // instance, enabled

    if (onSector) {
        if (const Sector* sector = level.GetSector(ownerID))
            for (const SectorScript& attachment : sector->scripts)
                if (NormalizeScriptId(attachment.fileName) == scriptId) attached.emplace_back(attachment.instanceID, attachment.enabled);
    }
    else {
        for (const ComponentScript* attachment : level.scripts.GetAll(ownerID))
            if (NormalizeScriptId(attachment->fileName) == scriptId) attached.emplace_back(attachment->instanceID, attachment->enabled);
    }

    if (attached.empty()) {
        ReportScriptError(fmt::format("{}: it has no script '{}'", where, script));
        return;
    }

    for (const auto& [instanceID, attachmentEnabled] : attached) {
        if (!attachmentEnabled) continue;

        // By index: the instance list can grow while a handler runs.
        for (size_t i = 0; i < scriptInstances.size(); ++i) {
            const ScriptInstance& instance = scriptInstances[i];
            if (instance.ownerKind != ownerKind || instance.ownerID != ownerID || instance.instanceID != instanceID) continue;
            if (instance.destroyed || !instance.enabled) break;

            const sol::object value = instance.environment[functionName];
            if (value.get_type() != sol::type::function) {
                ReportScriptError(fmt::format("{}: script '{}' has no function '{}'", where, script, functionName));
                break;
            }

            const sol::protected_function function = value.as<sol::protected_function>();
            if (!IsPublicFunction(function)) {
                ReportScriptError(fmt::format("{}: '{}' in script '{}' is not a public function (declare it `public function {}()`)",
                                              where, functionName, script, functionName));
                break;
            }

            // Copied: the instance can move while the function runs. The
            // hidden __self parameter gets nil, as the script's own calls do.
            const ScriptInstance copy = instance;
            CallLifecycle(copy, function, functionName.c_str(), sol::lua_nil);
            break;
        }
    }
}

namespace {
    // The running instance of the entity's `scriptIndex`-th script, nullptr if there isn't one.
    ScriptInstance* FindEntityScriptInstance(Level& level, const ID entityID, const int scriptIndex,
                                             const ComponentScript** scriptOut) {
        const std::vector<ComponentScript*> scripts = level.scripts.GetAll(entityID);
        if (scriptIndex < 0 || scriptIndex >= static_cast<int>(scripts.size())) return nullptr;

        const ComponentScript* script = scripts[scriptIndex];
        *scriptOut = script;

        for (ScriptInstance& instance : scriptInstances)
            if (instance.ownerKind == ScriptOwnerKind::Entity && instance.ownerID == entityID &&
                instance.instanceID == script->instanceID && !instance.destroyed)
                return &instance;

        return nullptr;
    }
}

std::optional<std::pair<FieldValueKind, FieldValue>> LuaScriptSystem::GetScriptField(
    Level& level, const ID entityID, const int scriptIndex, const std::string& field) {
    const ComponentScript* script = nullptr;
    ScriptInstance* instance = FindEntityScriptInstance(level, entityID, scriptIndex, &script);
    if (!instance) return std::nullopt;

    const std::vector<ScriptPublicField>* fields = GetPublicFieldsForScript(script->fileName);
    if (!fields) return std::nullopt;

    const auto declared = std::ranges::find(*fields, field, &ScriptPublicField::name);
    if (declared == fields->end()) return std::nullopt;

    const std::optional<FieldValueKind> kind = ScriptFieldKindOf(*declared);
    if (!kind) return std::nullopt;

    const sol::object object = instance->environment[field];
    FieldValue value;

    switch (*kind) {
        case FieldValueKind::INT:
        case FieldValueKind::FLOAT:
        case FieldValueKind::ENUM:
            if (object.is<double>()) value.number.x = static_cast<float>(object.as<double>());
            break;
        case FieldValueKind::BOOL:
            value.flag = object.is<bool>() && object.as<bool>();
            break;
        case FieldValueKind::STRING:
        case FieldValueKind::TEXTURE:
            if (object.is<std::string>()) value.text = object.as<std::string>();
            break;
        case FieldValueKind::VECTOR2:
            if (object.is<Vector2>()) {
                const Vector2 v = object.as<Vector2>();
                value.number = {v.x, v.y, 0.0f, 0.0f};
            }
            break;
        case FieldValueKind::VECTOR3:
            if (object.is<Vector3>()) {
                const Vector3 v = object.as<Vector3>();
                value.number = {v.x, v.y, v.z, 0.0f};
            }
            break;
        case FieldValueKind::VECTOR4:
            if (object.is<Vector4>()) value.number = object.as<Vector4>();
            break;
        default:
            return std::nullopt;
    }

    return std::pair{*kind, value};
}

void LuaScriptSystem::SetScriptField(Level& level, const ID entityID, const int scriptIndex, const std::string& field,
                                     const FieldValueKind kind, const FieldValue& value) {
    const ComponentScript* script = nullptr;
    ScriptInstance* instance = FindEntityScriptInstance(level, entityID, scriptIndex, &script);
    if (!instance) return;

    sol::environment& environment = instance->environment;

    switch (kind) {
        case FieldValueKind::INT:
        case FieldValueKind::ENUM:
            environment[field] = static_cast<int>(value.number.x);
            break;
        case FieldValueKind::FLOAT:
            environment[field] = value.number.x;
            break;
        case FieldValueKind::BOOL:
            environment[field] = value.flag;
            break;
        case FieldValueKind::STRING:
        case FieldValueKind::TEXTURE:
            environment[field] = value.text;
            break;
        case FieldValueKind::VECTOR2:
            environment[field] = Vector2{value.number.x, value.number.y};
            break;
        case FieldValueKind::VECTOR3:
            environment[field] = Vector3{value.number.x, value.number.y, value.number.z};
            break;
        case FieldValueKind::VECTOR4:
            environment[field] = value.number;
            break;
        default:
            break;
    }
}

void LuaScriptSystem::DispatchUIButtonCallback(Level&, const ID entityID, const EventSystem::UIButtonEvent kind) {
    using Callback = sol::protected_function ScriptInstance::*;

    Callback callback = nullptr;
    const char* name = "";
    switch (kind) {
        case EventSystem::UIButtonEvent::CLICK: callback = &ScriptInstance::onClickFunction; name = "OnClick"; break;
        case EventSystem::UIButtonEvent::RELEASE: callback = &ScriptInstance::onReleaseFunction; name = "OnRelease"; break;
        case EventSystem::UIButtonEvent::HOVER_ENTER: callback = &ScriptInstance::onHoverEnterFunction; name = "OnHoverEnter"; break;
        case EventSystem::UIButtonEvent::HOVER_EXIT: callback = &ScriptInstance::onHoverExitFunction; name = "OnHoverExit"; break;
    }

    // By index: a handler can attach a script, which can grow the vector.
    for (size_t i = 0; i < scriptInstances.size(); ++i) {
        const ScriptInstance& candidate = scriptInstances[i];
        if (candidate.ownerKind != ScriptOwnerKind::Entity || candidate.ownerID != entityID) continue;
        if (candidate.destroyed || !candidate.enabled || !(candidate.*callback).valid()) continue;

        // Copied: the instance can move while the handler runs.
        const ScriptInstance instance = candidate;
        CallLifecycle(instance, instance.*callback, name);
    }
}

void LuaScriptSystem::DispatchPathfinderNotice(Level&, const ID entityID, const PathfinderSystem::NoticeKind kind) {
    using Callback = sol::protected_function ScriptInstance::*;

    Callback callback = nullptr;
    const char* name = "";
    switch (kind) {
        case PathfinderSystem::NoticeKind::ARRIVED: callback = &ScriptInstance::onPathfinderArrivedFunction; name = "OnPathfinderArrived"; break;
        case PathfinderSystem::NoticeKind::BLOCKED: callback = &ScriptInstance::onPathfinderBlockedFunction; name = "OnPathfinderBlocked"; break;
        case PathfinderSystem::NoticeKind::STUCK: callback = &ScriptInstance::onPathfinderStuckFunction; name = "OnPathfinderStuck"; break;
        case PathfinderSystem::NoticeKind::STARTED_MOVING: callback = &ScriptInstance::onPathfinderStartedMovingFunction; name = "OnPathfinderStartedMoving"; break;
        case PathfinderSystem::NoticeKind::STOPPED_MOVING: callback = &ScriptInstance::onPathfinderStoppedMovingFunction; name = "OnPathfinderStoppedMoving"; break;
    }

    // By index: a handler can attach a script, which can grow the vector.
    for (size_t i = 0; i < scriptInstances.size(); ++i) {
        const ScriptInstance& candidate = scriptInstances[i];
        if (candidate.ownerKind != ScriptOwnerKind::Entity || candidate.ownerID != entityID) continue;
        if (candidate.destroyed || !candidate.enabled || !(candidate.*callback).valid()) continue;

        // Copied: the instance can move while the handler runs.
        const ScriptInstance instance = candidate;
        CallLifecycle(instance, instance.*callback, name);
    }
}

void LuaScriptSystem::DispatchMonsterNotice(Level& level, const ID entityID, const MonsterAISystem::NoticeKind kind, const ID otherID) {
    using Callback = sol::protected_function ScriptInstance::*;

    Callback callback = nullptr;
    const char* name = "";
    bool passesEntity = false;
    switch (kind) {
        case MonsterAISystem::NoticeKind::TARGET_SPOTTED: callback = &ScriptInstance::onTargetSpottedFunction; name = "OnTargetSpotted"; passesEntity = true; break;
        case MonsterAISystem::NoticeKind::TARGET_LOST: callback = &ScriptInstance::onTargetLostFunction; name = "OnTargetLost"; break;
        case MonsterAISystem::NoticeKind::MELEE_READY: callback = &ScriptInstance::onMeleeReadyFunction; name = "OnMeleeReady"; passesEntity = true; break;
        case MonsterAISystem::NoticeKind::MISSILE_READY: callback = &ScriptInstance::onMissileReadyFunction; name = "OnMissileReady"; passesEntity = true; break;
        case MonsterAISystem::NoticeKind::PAIN: callback = &ScriptInstance::onPainFunction; name = "OnPain"; passesEntity = true; break;
        case MonsterAISystem::NoticeKind::ACTIVE: callback = &ScriptInstance::onActiveFunction; name = "OnActive"; break;
        case MonsterAISystem::NoticeKind::DIED: callback = &ScriptInstance::onDeathFunction; name = "OnDeath"; passesEntity = true; break;
    }

    // By index: a handler can attach a script, which can grow the vector.
    for (size_t i = 0; i < scriptInstances.size(); ++i) {
        const ScriptInstance& candidate = scriptInstances[i];
        if (candidate.ownerKind != ScriptOwnerKind::Entity || candidate.ownerID != entityID) continue;
        if (candidate.destroyed || !candidate.enabled || !(candidate.*callback).valid()) continue;

        // Copied: the instance can move while the handler runs.
        const ScriptInstance instance = candidate;

        if (!passesEntity) CallLifecycle(instance, instance.*callback, name);
        else if (level.GetEntity(otherID) != nullptr) CallLifecycle(instance, instance.*callback, name, ScriptEntity{&level, otherID});
        else CallLifecycle(instance, instance.*callback, name, sol::lua_nil);
    }
}

void LuaScriptSystem::DispatchTeleport(Level&, const ID entityID, const Vector3& from) {
    // By index: a handler can attach a script, which can grow the vector.
    for (size_t i = 0; i < scriptInstances.size(); ++i) {
        const ScriptInstance& candidate = scriptInstances[i];
        if (candidate.ownerKind != ScriptOwnerKind::Entity || candidate.ownerID != entityID) continue;
        if (candidate.destroyed || !candidate.enabled || !candidate.onTeleportFunction.valid()) continue;

        // Copied: the instance can move while the handler runs.
        const ScriptInstance instance = candidate;
        CallLifecycle(instance, instance.onTeleportFunction, "OnTeleport", from);
    }
}

void LuaScriptSystem::Stop(Level&) {
    for (ScriptInstance& instance : scriptInstances) CallDestroy(instance);
}

void LuaScriptSystem::StopExcept(Level&, const std::unordered_set<ID>& keepEntities) {
    // So one added this frame ends (or carries on) with its entity.
    RegisterAddedInstances();

    for (ScriptInstance& instance : scriptInstances) {
        if (instance.ownerKind == ScriptOwnerKind::Entity && keepEntities.contains(instance.ownerID)) continue;
        CallDestroy(instance);
    }
}

void LuaScriptSystem::ContinueIntoLevel(Level& level, const std::vector<ScriptInstanceID>& restart) {
    ZoneScopedN("Scripting::ContinueIntoLevel");

    RegisterAddedInstances();

    // They start over with the values their level copy had.
    for (const ScriptInstanceID id : restart)
        if (ScriptInstance* instance = FindInstanceById(id)) CallDestroy(*instance);

    // Before any new instance: a destroyed one can have the same ID.
    std::erase_if(scriptInstances, [](const ScriptInstance& instance) { return instance.destroyed; });
    RebuildInstanceIndex();
    pendingDestroys.clear();
    pendingScriptStarts.clear();

    const size_t carriedCount = scriptInstances.size();

    for (ComponentScript& script : level.scripts.components)
        if (FindInstanceById(script.instanceID) == nullptr)
            InstantiateScript(level, ScriptOwnerKind::Entity, script.ownerID, script);

    for (Sector& sector : level.sectors)
        for (SectorScript& script : sector.scripts)
            InstantiateScript(level, ScriptOwnerKind::Sector, sector.id, script);

    // The same baselines as Start: nobody entered a sector or changed one yet.
    lastSectorOccupants.clear();
    for (const Sector& sector : level.sectors) lastSectorOccupants[sector.id] = sector.entitiesInside;

    lastEntitySectors.clear();
    for (const ScriptInstance& instance : scriptInstances)
        if (instance.ownerKind == ScriptOwnerKind::Entity)
            lastEntitySectors[instance.ownerID] = GetEntitySectorID(level, instance.ownerID);

    lastCollisions.clear();
    lastTriggers.clear();

    // By index: the callbacks can only add instances to addedInstances.
    for (size_t i = carriedCount; i < scriptInstances.size(); ++i) {
        ScriptInstance& instance = scriptInstances[i];
        const ScriptAttachmentData* script = ResolveAttachment(level, instance);
        if (!EffectiveEnabled(level, instance, script)) continue;

        instance.enabled = true;
        CallLifecycle(instance, instance.onEnableFunction, "OnEnable");
        CallLifecycle(instance, instance.startFunction, "Start");
        instance.started = true;
    }

    for (size_t i = 0; i < carriedCount; ++i) {
        if (scriptInstances[i].destroyed || !scriptInstances[i].enabled) continue;

        // Copied: the instance can move while the handler runs.
        const ScriptInstance instance = scriptInstances[i];
        CallLifecycle(instance, instance.onLevelLoadedFunction, "OnLevelLoaded");
    }
}

void LuaScriptSystem::FlushPendingDestroys(Level& level) {
    ProcessPendingDestroys(level);
}

void LuaScriptSystem::Shutdown() {
    scriptInstances.clear();
    addedInstances.clear();
    lastEntitySectors.clear();
    lastCollisions.clear();
    lastTriggers.clear();
    instanceIndexById.clear();
    pendingDestroys.clear();
    scriptAssets.clear();

    // Before the state goes: the cache holds a reference into it.
    LuaWrapperCache::Reset();
    lua = sol::state {};

    spdlog::info("Lua scripting shutdown");
}

const std::vector<ScriptPublicField>* LuaScriptSystem::GetPublicFieldsForScript(const std::string& fileName) {
    const std::string assetId = NormalizeScriptId(fileName);
    if (assetId.empty()) return nullptr;

    const fs::path path = GetScriptPathFromId(assetId);
    if (!AssetFS::Exists(path)) return nullptr;

    ScriptAsset& asset = LoadOrRefreshScriptAsset(assetId, path);
    return &asset.publicFields;
}

const std::vector<std::string>* LuaScriptSystem::GetPublicFunctionsForScript(const std::string& fileName) {
    const std::string assetId = NormalizeScriptId(fileName);
    if (assetId.empty()) return nullptr;

    const fs::path path = GetScriptPathFromId(assetId);
    if (!AssetFS::Exists(path)) return nullptr;

    return &LoadOrRefreshScriptAsset(assetId, path).publicFunctions;
}

bool LuaScriptSystem::ReconcileScriptPublicValues(ComponentScript& script) {
    return ReconcileScriptPublicValues(script, DescribeOwner(ScriptOwnerKind::Entity, script.ownerID));
}

bool LuaScriptSystem::ReconcileScriptPublicValues(ScriptAttachmentData& script, const std::string& ownerLabel) {
    const std::string assetId = NormalizeScriptId(script.fileName);
    if (assetId.empty()) return false;

    const fs::path path = GetScriptPathFromId(assetId);
    if (!AssetFS::Exists(path)) return false;

    ScriptAsset& asset = LoadOrRefreshScriptAsset(assetId, path);
    ReconcilePublicValues(script, asset, ownerLabel);

    return true;
}

void LuaScriptSystem::RefreshScriptAssets(Level& level) {
    scriptAssets.clear();

    for (ComponentScript& script : level.scripts.components) ReconcileScriptPublicValues(script);

    for (Sector& sector : level.sectors)
        for (SectorScript& script : sector.scripts)
            ReconcileScriptPublicValues(script, DescribeOwner(ScriptOwnerKind::Sector, sector.id));
}

const std::string* LuaScriptSystem::GetScriptLoadError(const std::string& fileName) {
    const std::string assetId = NormalizeScriptId(fileName);
    if (assetId.empty()) return nullptr;

    const fs::path path = GetScriptPathFromId(assetId);
    if (!AssetFS::Exists(path)) return nullptr;

    ScriptAsset& asset = LoadOrRefreshScriptAsset(assetId, path);

    // Compile only - loading never runs the chunk - and only once per
    // on-disk revision, so polling this from the inspector every frame is
    // cheap.
    if (!asset.loadErrorChecked) {
        asset.loadErrorChecked = true;

        asset.loadError = LoadScriptChunk(asset).error;
    }

    return asset.loadError.empty() ? nullptr : &asset.loadError;
}
