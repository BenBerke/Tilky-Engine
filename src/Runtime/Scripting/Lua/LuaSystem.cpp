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
#include "Headers/Editor/VS/VSFile.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptRuntime.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaWrapperCache.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"
#include "Headers/Runtime/Sound/AudioSystem.hpp"
#include "Headers/Runtime/EventSystem.hpp"
#include "Headers/Objects/EventFields.hpp"

#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"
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
// (Sector::scripts) runs in its own luau::environment - a Behaviour instance -
// sharing one luau::state. Entity and sector scripts go through the very same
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

        // Its classes as {name, base} (base empty: none). LoadClassScripts runs
        // every script that has one, once, to make them.
        std::vector<std::pair<std::string, std::string>> classes;

        // Global variables its instances started with. One a script set to
        // nil since is saved as nil, or loading would bring it back.
        std::unordered_set<std::string> startingGlobals;

        fs::file_time_type lastWriteTime {};
        std::uint64_t schemaHash = 0;

        // What Luau loads: the compiled plain source in the editor, the
        // exported bytecode in the standalone game.
        std::string chunk;

        // The chunk once loaded (not run), in the current Lua state. Every
        // instance runs a clone of it, so they share one copy of the code.
        std::optional<luau::protected_function> loaded;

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

        luau::protected_function function;
        std::vector<luau::object> arguments;
    };

    struct ScriptInstance {
        ScriptOwnerKind ownerKind = ScriptOwnerKind::Entity;

        // Entity ID or sector ID depending on ownerKind. Always a stable ID,
        // never an index or pointer - the owner is re-resolved from the
        // Level every time this instance is touched.
        ID ownerID = INVALID_ENTITY_ID;
        ScriptInstanceID instanceID = INVALID_SCRIPT_INSTANCE_ID;
        std::string scriptId; // for diagnostics only - identity is instanceID

        luau::environment environment;

        // Unique for the whole play session, sector scripts included, so the
        // Invoke functions bound into the environment can find their instance.
        std::uint64_t serial = 0;

        // Scheduled by this script, so they go when it does.
        std::vector<PendingInvoke> invokes;

        luau::protected_function startFunction;
        luau::protected_function updateFunction;
        luau::protected_function fixedUpdateFunction;
        luau::protected_function onEnableFunction;
        luau::protected_function onDisableFunction;
        luau::protected_function onDestroyFunction;

        // Sector scripts only.
        luau::protected_function onEntityEnterFunction;
        luau::protected_function onEntityExitFunction;

        // Entity scripts only.
        luau::protected_function onCollisionEnterFunction;
        luau::protected_function onCollisionFunction;
        luau::protected_function onCollisionExitFunction;
        luau::protected_function onTriggerEnterFunction;
        luau::protected_function onTriggerFunction;
        luau::protected_function onTriggerExitFunction;
        luau::protected_function onSectorChangeFunction;

        // Entity scripts carried into a new level (LevelTransfer).
        luau::protected_function onLevelLoadedFunction;

        // Scripts on a UI entity with a UI Button.
        luau::protected_function onClickFunction;
        luau::protected_function onReleaseFunction;
        luau::protected_function onHoverEnterFunction;
        luau::protected_function onPathfinderArrivedFunction;
        luau::protected_function onPathfinderBlockedFunction;
        luau::protected_function onPathfinderStuckFunction;
        luau::protected_function onPathfinderStartedMovingFunction;
        luau::protected_function onPathfinderStoppedMovingFunction;
        luau::protected_function onTargetSpottedFunction;
        luau::protected_function onTargetLostFunction;
        luau::protected_function onMeleeReadyFunction;
        luau::protected_function onMissileReadyFunction;
        luau::protected_function onPainFunction;
        luau::protected_function onActiveFunction;
        luau::protected_function onDeathFunction;
        luau::protected_function onTeleportFunction;
        luau::protected_function onHoverExitFunction;

        // Saved games (GameSaves).
        luau::protected_function onSaveGameFunction;
        luau::protected_function onLoadGameFunction;

        bool started = false;   // Start() has run at least once
        bool enabled = false;   // last computed effective-enabled state (script.enabled && owner.enabled)
        bool destroyed = false; // OnDestroy has already fired - guards against double teardown

        // Its script's `expose` field names (usually none), copied when it was
        // made, so a Behaviour read checks this instead of looking up the asset.
        std::vector<std::string> exposedFields;
    };

    struct ScriptGameTime {};

    luau::state lua;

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

    // StartFromSave's OnLoadGame calls, by instance serial, with their data.
    std::vector<std::pair<std::uint64_t, luau::table>> pendingLoadGameCalls;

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
        if (BuildVariant::IsStandalone()) return ProjectManager::GetAssetsPath() / (assetId + ".luac");
        return VS::FindScriptFile(ProjectManager::GetAssetsPath() / assetId);
    }

    // A file GetScriptPathFromId can return.
    bool IsScriptFile(const fs::path& file) {
        return BuildVariant::IsStandalone() ? file.extension() == ".luac" : file.extension() == ".lua" || VS::IsVisualScript(file);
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
        for (const std::string_view extension : {std::string_view(".lua"), VS::kExtension})
            if (name.ends_with(extension)) name.resize(name.size() - extension.size());

        if (name.empty()) throw luau::error("AddComponent: the script name is empty");
        if (AssetFS::Exists(GetScriptPathFromId(name))) return name;

        const fs::path assets = ProjectManager::GetAssetsPath();
        std::vector<std::string> matches;

        if (AssetFS::IsPacked()) {
            for (const fs::path& file : AssetFS::ListPackedFiles(assets, true)) {
                if (!IsScriptFile(file)) continue;

                const std::string id = NormalizeScriptId(file.lexically_relative(assets).generic_string());
                if (id.ends_with("/" + name)) matches.push_back(id);
            }
        }
        else {
            for (const fs::path& file : *AssetFileIndex::Files(assets)) {
                if (!IsScriptFile(file)) continue;

                const std::string id = NormalizeScriptId(file.lexically_relative(assets).generic_string());
                if (id.ends_with("/" + name)) matches.push_back(id);
            }
        }

        // A .lua and a Visual Script of the same name are one script (the .lua).
        std::ranges::sort(matches);
        matches.erase(std::ranges::unique(matches).begin(), matches.end());

        if (matches.empty()) throw luau::error(fmt::format("AddComponent: there is no script \"{}\" under Assets", rawName));

        if (matches.size() > 1) {
            throw luau::error(fmt::format("AddComponent: \"{}\" matches several scripts ({}) - write more of its path",
                                         rawName, fmt::join(matches, ", ")));
        }

        return matches.front();
    }

    // The name Lua errors use for a script: its Assets-relative path.
    std::string ScriptChunkName(const std::string& assetId) {
        const bool visual = !BuildVariant::IsStandalone() && VS::IsVisualScript(GetScriptPathFromId(assetId));
        return assetId + (visual ? std::string(VS::kExtension) : ".lua");
    }

    // `expose` fields belong to their own script; reaching one through a
    // Behaviour reference is a Lua error.
    bool IsExposedField(const ScriptInstance& instance, const std::string_view key) {
        return std::ranges::any_of(instance.exposedFields, [key](const std::string& name) { return name == key; });
    }

    void ThrowIfExposedField(const ScriptInstance& instance, const std::string& key) {
        if (IsExposedField(instance, key))
            throw luau::error(fmt::format("'{}' is an exposed field of script '{}' - other scripts can't read or write it (declare it public instead)",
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

    luau::protected_function GetOptionalScriptFunction(
        luau::environment environment,
        const char* functionName,
        const std::string& scriptId
    ) {
        const luau::object value = environment[functionName];

        if (value.get_type() == luau::type::lua_nil) return {};

        if (value.get_type() != luau::type::function) {
            spdlog::warn(
                "Lua '{}' in script '{}' is not a function and will be ignored",
                functionName,
                scriptId
            );

            return {};
        }

        return value.as<luau::protected_function>();
    }

    // Every callback a script can define. LoadScriptIntoInstance() looks
    // them up from this table and RegisterScriptEnvironmentMetadata()
    // documents them from it, so adding an entry here is all a new
    // callback needs to show up in autocomplete, tooltips, reserved-name
    // checks and the LuaLS stub.
    struct LifecycleCallback {
        luau::protected_function ScriptInstance::* function;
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
                "UI Button or UI Toggle: called when the left mouse button goes down on this entity's button. "
                "Only while the cursor is unlocked and visible, and the button is interactable."}},
            {&ScriptInstance::onReleaseFunction, {"OnRelease", CallbackOwner::Entity, {},
                "UI Button or UI Toggle: called when the left mouse button is let go after a click on this button, wherever the cursor is by then."}},
            {&ScriptInstance::onHoverEnterFunction, {"OnHoverEnter", CallbackOwner::Entity, {},
                "UI Button or UI Toggle: called when the cursor comes onto this button (the topmost one under it)."}},
            {&ScriptInstance::onHoverExitFunction, {"OnHoverExit", CallbackOwner::Entity, {},
                "UI Button or UI Toggle: called when the cursor leaves this button, or another button comes on top of it there."}},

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

            {&ScriptInstance::onSaveGameFunction, {"OnSaveGame", CallbackOwner::Any, {Param("data", "table")},
                "Called when Game.SaveGame saves, at the end of the frame. Public fields, top-level locals, Global and "
                "Invokes of named functions are saved without it: put anything else the script needs into data "
                "(numbers, strings, booleans, vectors, entities, tables of them). OnLoadGame gets it back."}},
            {&ScriptInstance::onLoadGameFunction, {"OnLoadGame", CallbackOwner::Any, {Param("data", "table")},
                "Called when a saved game loads, after every script's state is back. Start doesn't run again for a "
                "loaded script. data is what OnSaveGame put in it (an empty table without OnSaveGame)."}},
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
    void CallLifecycle(const ScriptInstance& instance, const luau::protected_function& fn, const char* stageName,
                       Args&&... args) {
        if (!fn.valid()) return;

        const luau::protected_function_result result = fn(std::forward<Args>(args)...);

        if (!result.valid()) {
            const luau::error error = result;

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
            case ScriptValueType::List:       return "List";
            case ScriptValueType::Dictionary: return "Dictionary";
        }

        return "Unknown";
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
                else if constexpr (std::is_same_v<T, ScriptListValue>) {
                    HashCombine(seed, typedValue.items.size());
                    for (const ScriptListItem& item : typedValue.items) HashScriptValue(seed, item.value);
                }
                else if constexpr (std::is_same_v<T, ScriptDictionaryValue>) {
                    HashCombine(seed, typedValue.entries.size());
                    for (const ScriptDictionaryEntry& entry : typedValue.entries) {
                        HashScriptValue(seed, entry.key);
                        HashScriptValue(seed, entry.value);
                    }
                }
            },
            value
        );
    }

    // The types in a list or dictionary.
    void HashTypeArguments(std::uint64_t& seed, const ScriptFieldType& type) {
        for (const ScriptFieldType& argument : type.arguments) {
            HashCombine(seed, static_cast<std::uint64_t>(argument.type));
            HashCombine(seed, static_cast<std::uint64_t>(argument.componentType + 1));
            HashCombine(seed, static_cast<std::uint64_t>(argument.assetKind));
            for (const ScriptEnumOption& option : argument.enumOptions) {
                HashCombine(seed, std::hash<std::string>{}(option.name));
                HashCombine(seed, std::hash<int>{}(option.value));
            }
            HashTypeArguments(seed, argument);
        }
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
            HashTypeArguments(hash, field);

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
        if (VS::IsVisualScript(asset.path)) {
            if (std::string error; !VS::ReadScriptSource(asset.path, source, &error)) {
                asset.compileError = fmt::format("{}: {}", ScriptChunkName(asset.assetId), error);
                return;
            }
        }
        else if (!ReadWholeFile(asset.path, source)) {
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
        for (const LuaScriptCompiler::ClassInfo& info : compiled.classes) asset.classes.emplace_back(info.name, info.base);
        asset.chunk = std::move(compiled.luaSource);
    }

    fs::path GetScriptClassesPathFromId(const std::string& assetId) {
        return ProjectManager::GetAssetsPath() / (assetId + ".classes.json");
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

        // Only class scripts have one: [{"name": "Shotgun", "base": "Weapon"}, ...]
        std::string classesText;
        const fs::path classesPath = GetScriptClassesPathFromId(asset.assetId);
        if (AssetFS::Exists(classesPath) && ReadWholeFile(classesPath, classesText)) {
            const nlohmann::json classes = nlohmann::json::parse(classesText, nullptr, false);
            if (classes.is_array()) {
                for (const nlohmann::json& entry : classes)
                    if (entry.is_object() && entry.contains("name"))
                        asset.classes.emplace_back(entry.value("name", std::string()), entry.value("base", std::string()));
            } else {
                asset.compileError = fmt::format("{}: bad class manifest", ScriptChunkName(asset.assetId));
            }
        }
    }

    ScriptAsset& LoadOrRefreshScriptAsset(const std::string& assetId, const fs::path& path) {
        // Throws for a missing file, as fs::last_write_time(path) did.
        fs::file_time_type lastWriteTime;
        if (!AssetFS::WriteTime(path, lastWriteTime))
            throw fs::filesystem_error("last_write_time", path, std::make_error_code(std::errc::no_such_file_or_directory));

        const auto it = scriptAssets.find(assetId);

        if (it != scriptAssets.end() && it->second.lastWriteTime == lastWriteTime && it->second.path == path) return it->second;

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

            if (!ScriptValueFits(valueIt->second, field)) {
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
    luau::object ResolveInstanceRef(const luau::state_view luaView, Level& level, Storage& storage, const ComponentRefValue& ref) {
        const auto* component = storage.GetInstance(ref.instanceId);
        if (component == nullptr || component->ownerID != ref.entityId) return luau::make_object(luaView, luau::lua_nil);
        return luau::make_object(luaView, Wrapper{&level, ref.entityId, ref.instanceId});
    }

    luau::object ResolveComponentRef(const luau::state_view luaView, Level& level, const ComponentRefValue& ref) {
        if (ref.entityId == INVALID_ID) return luau::make_object(luaView, luau::lua_nil);

        switch (ref.componentType) {
            case CMP_TRANSFORM:
                if (!level.transforms.Has(ref.entityId)) break;
                return luau::make_object(luaView, ScriptTransform{&level, ref.entityId});

            case CMP_SPRITE: return ResolveInstanceRef<ScriptSprite>(luaView, level, level.sprites, ref);
            case CMP_AUDIO_SOURCE: return ResolveInstanceRef<ScriptAudioSource>(luaView, level, level.audioSources, ref);
            case CMP_PLAYER_CONTROLLER: return ResolveInstanceRef<ScriptPlayerController>(luaView, level, level.playerControllers, ref);
            case CMP_CAMERA: return ResolveInstanceRef<ScriptCamera>(luaView, level, level.cameras, ref);
            case CMP_COLLIDER: return ResolveInstanceRef<ScriptCollider>(luaView, level, level.colliders, ref);
            case CMP_RIGIDBODY: return ResolveInstanceRef<ScriptRigidbody>(luaView, level, level.rigidbodies, ref);
            case CMP_MODEL: return ResolveInstanceRef<ScriptModel>(luaView, level, level.models, ref);
            case CMP_FLIPBOOK: return ResolveInstanceRef<ScriptFlipbook>(luaView, level, level.flipbooks, ref);
            case CMP_MODEL_ANIMATION: return ResolveInstanceRef<ScriptModelAnimation>(luaView, level, level.modelAnimations, ref);
            case CMP_PATHFINDER: return ResolveInstanceRef<ScriptPathfinder>(luaView, level, level.pathfinders, ref);
            case CMP_MONSTER_AI: return ResolveInstanceRef<ScriptMonsterAI>(luaView, level, level.monsterAIs, ref);
            case CMP_PARTICLE_EMITTER: return ResolveInstanceRef<ScriptParticleEmitter>(luaView, level, level.particleEmitters, ref);
            case CMP_LIGHT: return ResolveInstanceRef<ScriptLight>(luaView, level, level.lights, ref);

            default: break;
        }

        return luau::make_object(luaView, luau::lua_nil);
    }

    luau::object ResolveScriptValueImpl(const luau::state_view luaView, Level& level, const ScriptValue& value) {
        return std::visit(
            [&](const auto& typedValue) -> luau::object {
                using T = std::decay_t<decltype(typedValue)>;

                if constexpr (std::is_same_v<T, EntityRefValue>) {
                    if (!typedValue.prefab.empty()) {
                        Level* copy = Prefab::GetScriptCopy(typedValue.prefab);
                        if (copy == nullptr) return luau::make_object(luaView, luau::lua_nil);
                        return luau::make_object(luaView, ScriptEntity{copy, Prefab::RootOf(*copy).id});
                    }

                    if (typedValue.entityId == INVALID_ID || level.GetEntity(typedValue.entityId) == nullptr)
                        return luau::make_object(luaView, luau::lua_nil);

                    return luau::make_object(luaView, ScriptEntity{&level, typedValue.entityId});
                }
                else if constexpr (std::is_same_v<T, ComponentRefValue>) return ResolveComponentRef(luaView, level, typedValue);
                else if constexpr (std::is_same_v<T, BehaviourRefValue>) {
                    if (typedValue.entityId == INVALID_ID || typedValue.instanceId == INVALID_SCRIPT_INSTANCE_ID)
                        return luau::make_object(luaView, luau::lua_nil);

                    if (!LuaScriptRuntime::IsInstanceValid(typedValue.entityId, typedValue.instanceId))
                        return luau::make_object(luaView, luau::lua_nil);

                    return luau::make_object(luaView, ScriptBehaviourRef{&level, typedValue.entityId, typedValue.instanceId});
                }
                else if constexpr (std::is_same_v<T, AssetRefValue>) return luau::make_object(luaView, typedValue.path);
                else if constexpr (std::is_same_v<T, WallRefValue>) {
                    const ScriptWall wall{&level, typedValue.wallId};
                    if (!wall.IsValid()) return luau::make_object(luaView, luau::lua_nil);

                    return luau::make_object(luaView, wall);
                }
                else if constexpr (std::is_same_v<T, SectorRefValue>) {
                    const ScriptSector sector{&level, typedValue.sectorId};
                    if (!sector.IsValid()) return luau::make_object(luaView, luau::lua_nil);

                    return luau::make_object(luaView, sector);
                }
                else if constexpr (std::is_same_v<T, ScriptListValue>) {
                    // A new table every time, so no two scripts share one.
                    // Empty references are left out: a nil would end the list early.
                    const luau::table list = luaView.create_table(static_cast<int>(typedValue.items.size()));
                    int count = 0;
                    for (const ScriptListItem& item : typedValue.items)
                        if (const luau::object itemObject = ResolveScriptValueImpl(luaView, level, item.value); itemObject.valid())
                            list.raw_set(++count, itemObject);
                    return luau::make_object(luaView, list);
                }
                else if constexpr (std::is_same_v<T, ScriptDictionaryValue>) {
                    const luau::table dictionary = luaView.create_table(0, static_cast<int>(typedValue.entries.size()));
                    // Backwards: of two entries with one key, the first counts.
                    for (const ScriptDictionaryEntry& entry : typedValue.entries | std::views::reverse)
                        dictionary.raw_set(ResolveScriptValueImpl(luaView, level, entry.key), ResolveScriptValueImpl(luaView, level, entry.value));
                    return luau::make_object(luaView, dictionary);
                }
                else return luau::make_object(luaView, typedValue);
            },
            value
        );
    }

    // ------------------------------------------------------------------
    // Instance load / lifecycle
    // ------------------------------------------------------------------

    luau::table classRuntime;   // {begin, finish, new, validate, classes, ...} - see RegisterClassRuntime

    // The classes by name. Scripts look a name up in their own environment,
    // then here, then in the engine's globals (which are read-only).
    luau::table classGlobals;

    luau::environment MakeScriptEnvironment() { return {lua, luau::create, classGlobals}; }

    // What the engine puts into every script's environment, never saved.
    bool IsInjectedEnvName(const std::string_view name) {
        static const std::unordered_set<std::string_view> names = {
            "entity", "sector", "Global", "Invoke", "InvokeReal", "InvokeFrame", "InvokeRepeating",
            "CancelInvoke", "IsInvoking"
        };
        return names.contains(name);
    }

    // Runs a script's top level. Its class blocks need to know which
    // environment they run in; a top level can make another script run its own.
    luau::protected_function_result RunTopLevel(const luau::protected_function& script, const luau::environment& environment) {
        const luau::protected_function setEnvironment = classRuntime["setEnvironment"];
        const luau::object previous = setEnvironment(environment);
        luau::protected_function_result result = luau::instantiate(script, environment)();
        setEnvironment(previous);
        return result;
    }

    struct LoadedChunk {
        std::optional<luau::protected_function> function;
        std::string error;
    };

    // Loads (doesn't run) a script asset's chunk, once. The standalone game
    // only has bytecode and the editor only source.
    LoadedChunk LoadScriptChunk(ScriptAsset& asset) {
        if (!asset.compileError.empty()) return {std::nullopt, asset.compileError};
        if (asset.loaded) return {asset.loaded, {}};

        const luau::load_result loaded = luau::load(lua, BuildVariant::IsStandalone() ? asset.chunk : luau::compile(asset.chunk),
                                                    ScriptChunkName(asset.assetId));
        if (!loaded.valid()) return {std::nullopt, loaded.error_message()};

        asset.loaded = loaded.get<luau::protected_function>();
        return {asset.loaded, {}};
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

        throw luau::error(fmt::format("{} can't be called from a script's top level - call it from Start or later", function));
    }

    luau::type ArgumentType(const luau::variadic_args& args, const std::size_t index) {
        if (index >= args.size()) return luau::type::none;
        return args.get<luau::object>(static_cast<int>(index)).get_type();
    }

    // "nothing" when the argument wasn't passed at all.
    std::string ArgumentTypeName(const luau::variadic_args& args, const std::size_t index) {
        if (index >= args.size()) return "nothing";
        return luau::type_name(args.lua_state(), ArgumentType(args, index));
    }

    double InvokeNumber(const luau::variadic_args& args, const std::size_t index, const char* function, const char* name) {
        if (ArgumentType(args, index) != luau::type::number)
            throw luau::error(fmt::format("{}: {} must be a number, got {}", function, name, ArgumentTypeName(args, index)));

        const luau::object value = args.get<luau::object>(static_cast<int>(index));

        const double number = value.as<double>();
        if (!std::isfinite(number)) throw luau::error(fmt::format("{}: {} must be a finite number", function, name));

        return std::max(number, 0.0);
    }

    // args: the function, the delay, InvokeRepeating's interval, then the
    // arguments to call the function with.
    std::int64_t ScheduleInvoke(const std::uint64_t serial, const char* function, const InvokeClock clock,
                                const bool repeating, const luau::variadic_args& args) {
        ScriptInstance& instance = InvokeOwner(serial, function);

        if (ArgumentType(args, 0) != luau::type::function)
            throw luau::error(fmt::format("{}: the first argument must be a function, got {}", function, ArgumentTypeName(args, 0)));

        PendingInvoke invoke;
        invoke.handle = nextInvokeHandle++;
        invoke.clock = clock;
        invoke.remaining = InvokeNumber(args, 1, function, clock == InvokeClock::Frames ? "frames" : "delay");
        if (clock == InvokeClock::Frames) invoke.remaining = std::floor(invoke.remaining);
        if (repeating) invoke.interval = InvokeNumber(args, 2, function, "interval");
        invoke.createdTick = invokeTick;
        invoke.function = args.get<luau::protected_function>(0);

        for (std::size_t i = repeating ? 3 : 2; i < args.size(); ++i)
            invoke.arguments.push_back(args.get<luau::object>(static_cast<int>(i)));

        instance.invokes.push_back(std::move(invoke));
        return instance.invokes.back().handle;
    }

    // The invoke whose handle is the first argument, or invokes.end() once it
    // has been called (one-shot) or cancelled.
    std::vector<PendingInvoke>::iterator FindInvoke(ScriptInstance& instance, const luau::variadic_args& args, const char* function) {
        if (ArgumentType(args, 0) != luau::type::number)
            throw luau::error(fmt::format("{}: expected a handle returned by an Invoke function, got {}", function, ArgumentTypeName(args, 0)));

        return std::ranges::find(instance.invokes, args.get<std::int64_t>(0), &PendingInvoke::handle);
    }

    void BindInvokeFunctions(ScriptInstance& instance) {
        const std::uint64_t serial = instance.serial;

        instance.environment.set_function("Invoke", [serial](const luau::variadic_args args) {
            return ScheduleInvoke(serial, "Invoke", InvokeClock::Scaled, false, args);
        });

        instance.environment.set_function("InvokeReal", [serial](const luau::variadic_args args) {
            return ScheduleInvoke(serial, "InvokeReal", InvokeClock::Real, false, args);
        });

        instance.environment.set_function("InvokeFrame", [serial](const luau::variadic_args args) {
            return ScheduleInvoke(serial, "InvokeFrame", InvokeClock::Frames, false, args);
        });

        instance.environment.set_function("InvokeRepeating", [serial](const luau::variadic_args args) {
            return ScheduleInvoke(serial, "InvokeRepeating", InvokeClock::Scaled, true, args);
        });

        instance.environment.set_function("CancelInvoke", [serial](const luau::variadic_args args) {
            ScriptInstance& owner = InvokeOwner(serial, "CancelInvoke");

            if (args.size() == 0) {
                owner.invokes.clear();
                return;
            }

            const auto it = FindInvoke(owner, args, "CancelInvoke");
            if (it != owner.invokes.end()) owner.invokes.erase(it);
        });

        instance.environment.set_function("IsInvoking", [serial](const luau::variadic_args args) {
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

                const luau::protected_function function = it->function;
                const std::vector<luau::object> arguments = it->arguments;

                // At most one call per tick, however short the interval.
                if (it->interval >= 0.0) it->remaining = std::max(it->remaining + it->interval, 0.0);
                else owner.invokes.erase(it);

                const std::string scriptId = owner.scriptId;
                const std::string ownerLabel = DescribeOwner(owner.ownerKind, owner.ownerID);
                const ScriptInstanceID instanceID = owner.instanceID;

                const luau::protected_function_result result = function.call(arguments);

                if (!result.valid()) {
                    const luau::error error = result;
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
        ScriptAsset& asset,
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

        instance.environment = MakeScriptEnvironment();
        instance.serial = nextInstanceSerial++;
        instance.invokes.clear();

        InjectOwnerGlobals(level, instance);
        instance.environment["Global"] = lua["Global"];
        BindInvokeFunctions(instance);

        const LoadedChunk loadedScript = LoadScriptChunk(asset);

        if (!loadedScript.function) {
            ReportScriptError(fmt::format("Failed to load Lua script '{}': {}", ScriptChunkName(assetId), loadedScript.error));
            return false;
        }

        // Running the script body sets every field to its own inline default
        // (`maxHealth = 100`) and defines its lifecycle functions. The
        // serialized (possibly inspector-edited) values are applied AFTER
        // this, overwriting those inline defaults - see the loop below. This
        // ordering is what lets fields stay plain Lua variables instead of a
        // Public.Float(...)-style declarative call: the variable has to
        // actually be assigned by the script for it to exist at all, so the
        // serialized override necessarily has to come second.
        const luau::protected_function_result result = RunTopLevel(*loadedScript.function, instance.environment);

        // Its class blocks made throwaway tables under the class names; from
        // now on those names are the real classes again.
        if (!asset.classes.empty()) {
            const luau::protected_function endAttachedRun = classRuntime["endAttachedRun"];
            endAttachedRun(instance.environment);
        }

        if (!result.valid()) {
            const luau::error error = result;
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

        if (assetIt != scriptAssets.end()) {
            lua_State* L = lua.lua_state();
            instance.environment.push(L);
            lua_pushnil(L);
            while (lua_next(L, -2) != 0) {
                if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) != LUA_TFUNCTION) {
                    const char* name = lua_tostring(L, -2);
                    if (!IsInjectedEnvName(name)) assetIt->second.startingGlobals.insert(name);
                }
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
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
                return owner != nullptr && level.IsEntityActive(*owner);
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

    // ------------------------------------------------------------------
    // Classes
    //
    // A script that declares a class (see LuaScriptCompiler.hpp) is a class
    // script. Every class script of the project runs once, in its own
    // environment, before the first level's scripts, base classes' scripts
    // first; its classes become names every script can see. In the editor
    // they run again when one of them changed on disk; a class keeps its
    // table, so objects made before see the new methods.
    // ------------------------------------------------------------------

    bool classScriptsLoaded = false;
    std::vector<std::pair<std::string, fs::file_time_type>> classScriptsSignature;
    std::vector<std::string> loadedClassNames;
    std::vector<luau::environment> classScriptEnvironments;

    void RegisterClassRuntime() {
        const luau::protected_function make = lua.safe_script(R"lua(
            return function(classGlobals, describe)
                local setmetatable, getmetatable, rawget, rawset, next, type, error, select, tostring, ipairs =
                      setmetatable, getmetatable, rawget, rawset, next, type, error, select, tostring, ipairs

                local classes = {}
                -- class -> {abstract = bool, abstractMethods = {names}, overrides = {names}}
                local details = setmetatable({}, {__mode = "k"})
                local metamethods = {"__tostring", "__eq", "__lt", "__le", "__add", "__sub", "__mul", "__div",
                                     "__mod", "__pow", "__unm", "__idiv", "__concat", "__len"}

                -- Runs class's constructor on obj; a class without one runs its
                -- parent's with no arguments, like Java's default constructor.
                local function construct(class, obj, ...)
                    local ctor = rawget(class, "__ctor")
                    if ctor ~= nil then return ctor(obj, ...) end
                    if select("#", ...) > 0 then
                        error("class " .. class.__name .. " has no constructor, so it can't take arguments - " ..
                              "give it a constructor, or call new " .. class.__name .. "() / super() without any", 3)
                    end
                    local base = rawget(class, "__base")
                    if base ~= nil then return construct(base, obj) end
                end

                -- Base class fields first, so a subclass's default wins.
                local function initFields(class, obj)
                    local base = rawget(class, "__base")
                    if base ~= nil then initFields(base, obj) end
                    local fields = rawget(class, "__fields")
                    for i = 1, #fields do
                        local field = fields[i]
                        local make = field[3]
                        if make ~= nil then obj[field[1]] = make(obj) else obj[field[1]] = field[2] end
                    end
                end

                -- Classes are only made while LoadClassScripts runs the scripts
                -- that declare them. The same script attached to an entity runs
                -- its class blocks again; those go into a throwaway table.
                local defining = false
                -- Class names of the running script that another script's class has.
                local taken = {}
                local function nothing() end
                local throwaway = setmetatable({}, {__mode = "k"})
                -- The environment of the script whose top level is running.
                local environment = nil
                local function setEnvironment(env)
                    local previous = environment
                    environment = env
                    return previous
                end

                local function begin(name, baseName, isAbstract)
                    if not defining or taken[name] then
                        -- So `function Name.Count()` outside the class doesn't
                        -- replace the real one with this copy's version. Removed
                        -- again once the file ran (EndAttachedRun).
                        local dummy = {__fields = {}}
                        throwaway[dummy] = true
                        if environment ~= nil then rawset(environment, name, dummy) end
                        return dummy, nil, nothing, nothing, nothing, nothing
                    end
                    local base = nil
                    if baseName ~= nil then
                        base = classes[baseName]
                        if base == nil then
                            error("class " .. name .. " inherits " .. baseName .. ", but there is no class " .. baseName, 2)
                        end
                    end

                    -- Same table on a reload, so objects already made keep working.
                    local class = classes[name]
                    if class == nil then
                        class = {}
                        classes[name] = class
                    else
                        setmetatable(class, nil)
                        for key in next, class do class[key] = nil end
                    end

                    class.__index = class
                    class.__name = name
                    class.__base = base
                    class.__fields = {}
                    if base ~= nil then setmetatable(class, {__index = base}) end
                    rawset(classGlobals, name, class)

                    local detail = {abstract = isAbstract == true, abstractMethods = {}, overrides = {}}
                    details[class] = detail

                    local function super(obj, ...) return construct(base, obj, ...) end
                    local function field(fieldName, value, make)
                        local fields = class.__fields
                        fields[#fields + 1] = {fieldName, value, make}
                    end
                    -- Never runs on a valid object: the class checks make sure
                    -- every non-abstract subclass writes its own.
                    local function abstract(methodName)
                        detail.abstractMethods[#detail.abstractMethods + 1] = methodName
                        class[methodName] = function(obj)
                            error(tostring(rawget(getmetatable(obj) or {}, "__name")) .. " doesn't write abstract function " ..
                                  methodName .. " of " .. name, 2)
                        end
                    end
                    local function override(methodName)
                        detail.overrides[#detail.overrides + 1] = methodName
                    end
                    return class, base, super, field, abstract, override
                end

                -- Metamethods aren't found through __index, so a subclass gets
                -- its parent's copied.
                local function finish(class)
                    local base = rawget(class, "__base")
                    if base ~= nil then
                        for _, key in ipairs(metamethods) do
                            if rawget(class, key) == nil and base[key] ~= nil then rawset(class, key, base[key]) end
                        end
                    end
                    if rawget(class, "__tostring") == nil then rawset(class, "__tostring", describe) end
                end

                local function new(name, ...)
                    local class = classes[name]
                    if class == nil then error("new " .. tostring(name) .. "(): there is no class " .. tostring(name), 2) end
                    if details[class].abstract then
                        error("new " .. name .. "(): " .. name .. " is abstract - make an object of a class that inherits it", 2)
                    end
                    local obj = setmetatable({}, class)
                    initFields(class, obj)
                    construct(class, obj, ...)
                    return obj
                end

                -- After every class script ran: {className, message} for each
                -- override with nothing to override and each abstract function
                -- a non-abstract class doesn't write.
                local function validate()
                    local problems = {}
                    for name, class in next, classes do
                        local detail = details[class]

                        for _, methodName in ipairs(detail.overrides) do
                            local parent = rawget(class, "__base")
                            while parent ~= nil and rawget(parent, methodName) == nil do parent = rawget(parent, "__base") end
                            if parent == nil then
                                problems[#problems + 1] = {name, methodName .. " is marked override, but no class " .. name ..
                                                                 " inherits has a " .. methodName}
                            end
                        end

                        if not detail.abstract then
                            local ancestor = rawget(class, "__base")
                            while ancestor ~= nil do
                                for _, methodName in ipairs(details[ancestor].abstractMethods) do
                                    -- Written somewhere between this class and the one declaring it?
                                    local c = class
                                    while c ~= ancestor and rawget(c, methodName) == nil do c = rawget(c, "__base") end
                                    if c == ancestor then
                                        problems[#problems + 1] = {name, "it must write abstract function " .. methodName ..
                                            " of " .. rawget(ancestor, "__name") .. ", or be declared abstract class " .. name}
                                    end
                                end
                                ancestor = rawget(ancestor, "__base")
                            end
                        end
                    end
                    return problems
                end

                local function setDefining(on, takenNames)
                    defining = on
                    taken = takenNames or {}
                end

                -- After an attached copy's file ran: its class names see the real
                -- classes again.
                local function endAttachedRun(env)
                    for key, value in next, env do
                        if throwaway[value] then rawset(env, key, nil) end
                    end
                end

                return {begin = begin, finish = finish, new = new, validate = validate, classes = classes,
                        setDefining = setDefining, endAttachedRun = endAttachedRun,
                        setEnvironment = setEnvironment}
            end
        )lua", "(classes)");

        // Names that aren't a class go on to the globals.
        classGlobals = lua.create_table();
        luau::table meta = lua.create_table();
        meta[luau::meta_function::index] = lua.globals();
        classGlobals[luau::metatable_key] = meta;

        // tostring(object) of a class without a __tostring: "Shotgun: 0x...".
        lua_State* L = lua.lua_state();
        lua_pushcfunction(L, [](lua_State* state) -> int {
            const char* name = luaL_getmetafield(state, 1, "__name") ? lua_tostring(state, -1) : nullptr;
            luau::stack::push(state, fmt::format("{}: {}", name != nullptr ? name : "table", lua_topointer(state, 1)));
            return 1;
        }, "tostring");
        const luau::object describe(L, -1);
        lua_pop(L, 1);

        classRuntime = make(classGlobals, describe).get<luau::table>();
        lua[LuaScriptCompiler::kClassBeginFunction] = classRuntime["begin"];
        lua[LuaScriptCompiler::kClassEndFunction] = classRuntime["finish"];
        lua[LuaScriptCompiler::kNewFunction] = classRuntime["new"];
    }

    // Every script id under Assets ("Scripts/Weapon"), sorted.
    std::vector<std::string> AllScriptIds() {
        const fs::path assets = ProjectManager::GetAssetsPath();
        std::vector<std::string> ids;

        const auto add = [&](const fs::path& file) {
            if (IsScriptFile(file)) ids.push_back(NormalizeScriptId(file.lexically_relative(assets).generic_string()));
        };
        if (AssetFS::IsPacked()) for (const fs::path& file : AssetFS::ListPackedFiles(assets, true)) add(file);
        else for (const fs::path& file : *AssetFileIndex::Files(assets)) add(file);

        std::ranges::sort(ids);
        ids.erase(std::ranges::unique(ids).begin(), ids.end());
        return ids;
    }

    // Runs every class script, parents' scripts first. Cheap when nothing
    // changed: the exported game does it once, the editor when a class
    // script was added, removed or edited.
    void LoadClassScripts() {
        if (classScriptsLoaded && BuildVariant::IsStandalone()) return;
        if (!ProjectManager::HasProject()) return;
        ZoneScopedN("Scripting::LoadClassScripts");

        std::vector<ScriptAsset*> scripts;
        std::vector<std::pair<std::string, fs::file_time_type>> signature;
        for (const std::string& id : AllScriptIds()) {
            ScriptAsset* asset = nullptr;
            try { asset = &LoadOrRefreshScriptAsset(id, GetScriptPathFromId(id)); }
            catch (const std::exception&) { continue; }
            if (asset->classes.empty()) continue;

            scripts.push_back(asset);
            signature.emplace_back(id, asset->lastWriteTime);
        }

        if (classScriptsLoaded && signature == classScriptsSignature) return;
        classScriptsLoaded = true;
        classScriptsSignature = signature;

        // Which script each class comes from; the first one wins a clash.
        std::unordered_map<std::string, ScriptAsset*> owner;
        for (ScriptAsset* script : scripts) {
            for (const auto& [name, base] : script->classes) {
                const auto [it, added] = owner.try_emplace(name, script);
                if (!added && it->second != script)
                    ReportScriptError(fmt::format("class {} is declared in both {} and {} - the one in {} is used",
                                                  name, ScriptChunkName(it->second->assetId), ScriptChunkName(script->assetId),
                                                  ScriptChunkName(it->second->assetId)));
            }
        }

        // Classes gone from every script stop being visible.
        for (const std::string& name : loadedClassNames) {
            if (owner.contains(name)) continue;
            classRuntime["classes"][name] = luau::lua_nil;
            classGlobals[name] = luau::lua_nil;
        }
        loadedClassNames.clear();
        for (const auto& [name, script] : owner) loadedClassNames.push_back(name);

        // Parents' scripts first (depth first); a cycle is reported once.
        std::vector<ScriptAsset*> order;
        std::unordered_map<const ScriptAsset*, int> state; // 1 visiting, 2 done
        std::function<void(ScriptAsset*)> visit = [&](ScriptAsset* script) {
            int& mark = state[script];
            if (mark == 2) return;
            if (mark == 1) {
                ReportScriptError(fmt::format("{}: its classes inherit in a circle", ScriptChunkName(script->assetId)));
                return;
            }
            mark = 1;
            for (const auto& [name, base] : script->classes) {
                if (base.empty()) continue;
                const auto it = owner.find(base);
                if (it != owner.end() && it->second != script) visit(it->second);
            }
            state[script] = 2;
            order.push_back(script);
        };
        for (ScriptAsset* script : scripts) visit(script);

        classScriptEnvironments.clear();
        const luau::protected_function setDefining = classRuntime["setDefining"];
        for (ScriptAsset* script : order) {
            const LoadedChunk chunk = LoadScriptChunk(*script);
            if (!chunk.function) {
                ReportScriptError(fmt::format("Failed to load class script '{}': {}", ScriptChunkName(script->assetId), chunk.error));
                continue;
            }

            luau::environment environment = MakeScriptEnvironment();
            luau::table taken = lua.create_table();
            for (const auto& [name, base] : script->classes)
                if (owner[name] != script) taken[name] = true;
            setDefining(true, taken);
            const luau::protected_function_result result = RunTopLevel(*chunk.function, environment);
            const luau::protected_function endAttachedRun = classRuntime["endAttachedRun"];
            endAttachedRun(environment);
            if (!result.valid()) {
                const luau::error error = result;
                // The whole file runs here once, with no entity or sector, to make
                // its classes - attached copies of it run again on their own.
                ReportScriptError(fmt::format("Making the classes of '{}' failed: {} (its code outside functions runs once more "
                                              "when the classes are made, with no entity or sector)",
                                              ScriptChunkName(script->assetId), error.what()));
            }
            classScriptEnvironments.push_back(std::move(environment));
        }
        setDefining(false);

        // Overrides and abstract functions span files, so they're checked now.
        const luau::protected_function validate = classRuntime["validate"];
        const luau::protected_function_result checked = validate();
        if (!checked.valid()) {
            const luau::error error = checked;
            ReportScriptError(fmt::format("Checking the classes failed: {}", error.what()));
            return;
        }
        const luau::table problems = checked;
        for (std::size_t i = 1; i <= problems.size(); ++i) {
            const luau::table problem = problems[i];
            const std::string name = problem[1];
            const std::string message = problem[2];
            const auto it = owner.find(name);
            const std::string where = it != owner.end() ? ScriptChunkName(it->second->assetId) : std::string("?");
            ReportScriptError(fmt::format("{}: class {}: {}", where, name, message));
        }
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

            // Its children go with it, each as if destroyed itself (their
            // Entity Destroyed events, OnDestroy), after it.
            for (const ID childID : level.GetEntityChildren(entityId))
                if (std::ranges::find(pendingDestroys, childID) == pendingDestroys.end()) pendingDestroys.push_back(childID);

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

    using ContactCallback = luau::protected_function ScriptInstance::*;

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
            return (a != nullptr && !level.IsEntityActive(*a)) || (b != nullptr && !level.IsEntityActive(*b));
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

    void RegisterGameTimeBindings(luau::state& luaState) {
        RegisterGameTimeMetadata();

        luaState.new_usertype<ScriptGameTime>(
            "ScriptGameTime",
            "deltaTime",
            luau::property([](const ScriptGameTime&) { return GameTime::deltaTime; }),

            "unscaledDeltaTime",
            luau::property([](const ScriptGameTime&) { return GameTime::unscaledDeltaTime; }),

            "timeScale",
            luau::property(
                [](const ScriptGameTime&) { return GameTime::timeScale; },
                [](ScriptGameTime&, const luau::object& value) {
                    if (value.get_type() != luau::type::number)
                        throw luau::error("GameTime.timeScale must be a number");
                    GameTime::SetTimeScale(value.as<float>());
                }),

            "time",
            luau::property([](const ScriptGameTime&) { return GameTime::time; }),

            "unscaledTime",
            luau::property([](const ScriptGameTime&) { return GameTime::unscaledTime; }),

            "frameCount",
            luau::property([](const ScriptGameTime&) { return static_cast<std::int64_t>(GameTime::frameCount); }),

            // Matches Unity's Time.fixedDeltaTime - the fixed step FixedUpdate
            // runs on. See the FixedTimeStep comment above for why engine
            // physics doesn't use it yet.
            "fixedDeltaTime",
            luau::property([](const ScriptGameTime&) { return FixedTimeStep(); }),

            "osTime",
            luau::property([](const ScriptGameTime&) {
                const auto now = std::chrono::system_clock::now();

                // Convert duration since epoch to integer seconds
                const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
                return seconds;
            }),

            "fps",
            luau::property([](const ScriptGameTime&) {
                return GameTime::GetFPS();
            }),

            "timeInSeconds",
            luau::property([](const ScriptGameTime&) {
                return GameTime::timeInSeconds;
            })
        );

        luaState["GameTime"] = ScriptGameTime {};
    }

    // behaviour.field / behaviour:Function(): ScriptBehaviourRef::LuaGet
    // without copying the key or the value.
    void BehaviourGet(lua_State* L) {
        const ScriptBehaviourRef& ref = luau::stack::get<ScriptBehaviourRef>(L, 1);
        if (!luau::stack::check<std::string>(L, 2)) {
            lua_pushnil(L);
            return;
        }

        const std::string_view key = luau::stack::get<std::string_view>(L, 2);
        if (key == "isValid") return lua_pushboolean(L, ref.IsValid());
        if (key == "entity") {
            luau::stack::push(L, ref.GetEntity());
            return;
        }
        if (key == "enabled") return lua_pushboolean(L, ref.GetEnabled());

        const ScriptInstance* instance = ref.OwnerCurrent() ? FindInstanceById(ref.instanceID) : nullptr;
        if (instance == nullptr || instance->ownerID != ref.ownerID || instance->destroyed || !instance->environment.valid()) {
            lua_pushnil(L);
            return;
        }
        ThrowIfExposedField(*instance, std::string(key));

        // Not raw: a name the script doesn't have reads the globals.
        instance->environment.push(L);
        lua_pushvalue(L, 2);
        lua_gettable(L, -2);
        lua_remove(L, -2);
    }

    void BehaviourSet(lua_State* L) {
        luau::stack::get<ScriptBehaviourRef>(L, 1).LuaSet(luau::stack::get<std::string>(L, 2), luau::object(L, 3));
    }

    // Registers the "Behaviour" type (ScriptBehaviourRef). Its members are the
    // other script's, so every read and write goes through the two above.
    void RegisterBehaviourRefBindings(const luau::state& luaState) {
        luau::detail::type_data& type = luau::detail::type_of<ScriptBehaviourRef>();
        type.dynamic_get = BehaviourGet;
        type.dynamic_set = BehaviourSet;
        luaState.new_usertype<ScriptBehaviourRef>("Behaviour");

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

    luau::object AddEntityScript(Level& level, const ID entityId, const std::string& name, const luau::this_state state) {
        const std::string assetId = FindScriptIdByName(name);

        Entity* entity = level.GetEntity(entityId);
        if (entity == nullptr) return luau::make_object(state, luau::lua_nil);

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
            return luau::make_object(state, luau::lua_nil);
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

        return luau::make_object(state, ScriptBehaviourRef{&level, entityId, instanceID});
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

    luau::object GetInstanceField(const ID entityId, const ScriptInstanceID instanceId, const std::string& key, const luau::this_state state) {
        const luau::state_view luaView(state);

        const ScriptInstance* instance = FindInstanceById(instanceId);

        if (instance == nullptr || instance->ownerID != entityId || instance->destroyed || !instance->environment.valid())
            return luau::make_object(luaView, luau::lua_nil);

        ThrowIfExposedField(*instance, key);
        return instance->environment.get<luau::object>(key);
    }

    void SetInstanceField(const ID entityId, const ScriptInstanceID instanceId, const std::string& key, luau::object value) {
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

    luau::object ResolveScriptValue(const luau::state_view luaView, Level& level, const ScriptValue& value) {
        return ResolveScriptValueImpl(luaView, level, value);
    }
}

// ============================================================================
// LuaScriptSystem
// ============================================================================

bool LuaScriptSystem::Initialize() {
    try {
        lua.open_libraries();
        RegisterBindings(*this);
        RegisterClassRuntime();

        // Shared by every script. Made here and not in Start() so it lives as
        // long as this Lua state - the whole game session, across level
        // changes - and starts empty again only on the next Initialize().
        const luau::table global = lua.create_table();
        lua["Global"] = global;

        // From here on scripts can read the engine's tables but not change them.
        lua.sandbox(global);

        // Loaded into another state, or before the engine's globals were there.
        for (auto& [id, asset] : scriptAssets) asset.loaded.reset();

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
    // Before any script that may use a class.
    LoadClassScripts();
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

        // Behind by more than that (a stall): the rest is dropped, or the
        // next frames would run it all at five steps each.
        if (fixedUpdateAccumulator >= fixedTimeStep) fixedUpdateAccumulator = std::fmod(fixedUpdateAccumulator, fixedTimeStep);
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
        const luau::object sectorObject = sectorID == INVALID_ID
            ? luau::make_object(lua, luau::lua_nil)
            : luau::make_object(lua, ScriptSector{&level, sectorID});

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

            const luau::object value = scriptInstances[i].environment[functionName];
            if (value.get_type() != luau::type::function) continue;

            defined = true;
            if (!scriptInstances[i].enabled) continue;

            // Copied: the instance can move while the handler runs.
            const luau::protected_function function = value.as<luau::protected_function>();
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
    const luau::object argument = level.GetEntity(argumentEntityID) == nullptr
        ? luau::make_object(lua, luau::lua_nil)
        : luau::make_object(lua, ScriptEntity{&level, argumentEntityID});

    return DispatchToEntityScripts(entityID, functionName, argument);
}

namespace {
    // `public function F()` compiles to `function F(__self)`, so a function is
    // public when its first parameter has that name. Read from the debug info,
    // which the exporter's bytecode keeps.
    bool IsPublicFunction(const luau::protected_function& function) {
        return luau::first_parameter(function) == LuaScriptCompiler::kSelfParameter;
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

            const luau::object value = instance.environment[functionName];
            if (value.get_type() != luau::type::function) {
                ReportScriptError(fmt::format("{}: script '{}' has no function '{}'", where, script, functionName));
                break;
            }

            const luau::protected_function function = value.as<luau::protected_function>();
            if (!IsPublicFunction(function)) {
                ReportScriptError(fmt::format("{}: '{}' in script '{}' is not a public function (declare it `public function {}()`)",
                                              where, functionName, script, functionName));
                break;
            }

            // Copied: the instance can move while the function runs. The
            // hidden __self parameter gets nil, as the script's own calls do.
            const ScriptInstance copy = instance;
            CallLifecycle(copy, function, functionName.c_str(), luau::lua_nil);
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

    const luau::object object = instance->environment[field];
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

    luau::environment& environment = instance->environment;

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
    using Callback = luau::protected_function ScriptInstance::*;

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
    using Callback = luau::protected_function ScriptInstance::*;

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
    using Callback = luau::protected_function ScriptInstance::*;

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
        else CallLifecycle(instance, instance.*callback, name, luau::lua_nil);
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

    LoadClassScripts();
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
    pendingLoadGameCalls.clear();
    classScriptEnvironments.clear();
    classRuntime = luau::table {};
    classGlobals = luau::table {};
    classScriptsLoaded = false;
    classScriptsSignature.clear();
    loadedClassNames.clear();
    lua = luau::state {};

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

// ---------------------------------------------------------------------------
// Saved games
//
// A script's state is its environment's values (public fields and other
// globals it set), its top-level locals (the upvalues its functions share)
// and its Invokes; plus the Global table every script shares. They are
// written as one graph, so a table two scripts (or Global) hold stays one
// table after loading.
//
// A saved value is plain JSON for nil, booleans, finite numbers and strings, and an
// object for the rest:
//   {"t": n}           the n-th table of the graph
//   {"n": path}        something that is there again when the save loads,
//                      found by where it lives: an engine table or function
//                      (["g", "math", "floor"]), a function in Global
//                      (["G", "Fx", "Blood"]), a script's function or local
//                      function (["e"/"u", kind, owner, instance, name])
//   {"u": kind, ...}   a vector, or a handle to an entity, component,
//                      script, sector, floor or wall, by ID
// Anything else (an anonymous function, a coroutine) can't be saved: it is
// left out with a warning, and the loaded script keeps what its own code set.
// ---------------------------------------------------------------------------

namespace {
    using json = nlohmann::json;

    json OwnerPath(const char* kind, const ScriptInstance& instance, const std::string& name) {
        return json::array({kind, static_cast<int>(instance.ownerKind), instance.ownerID, instance.instanceID, name});
    }

    // One of a script's top-level locals: the `index`-th upvalue of `function`.
    struct UpvalueSlot {
        std::string key;
        luau::reference function;
        int index = 0;
        bool copy = false; // this function's own copy of a local, see CollectUpvalues
    };

    // The script's top-level locals, reached through its functions: the
    // environment's functions in name order, then the functions their locals
    // hold (in tables too), depth first; the same code always gives the same
    // keys.
    //
    // A local that is assigned again after the functions were made is one
    // variable they share. It is listed once, by name; a second one with the
    // same name gets "#2". Of any other local Luau gives each function a copy:
    // every copy is listed, as "<function>/<name>", so loading reaches all.
    std::vector<UpvalueSlot> CollectUpvalues(lua_State* L, const ScriptInstance& instance, const luau::table& global) {
        std::vector<UpvalueSlot> slots;
        std::unordered_set<const void*> seen; // functions, tables and shared variables
        std::unordered_map<std::string, int> nameCounts;

        // The script's own: not Global, which every script shares.
        global.push(L);
        seen.insert(lua_topointer(L, -1));
        lua_pop(L, 1);

        std::function<void(const std::string&, int)> visit; // the value at the top, left there

        const auto visitTable = [&](const std::string& path, const int depth) {
            const int at = lua_gettop(L);
            if (depth > 6 || lua_getreadonly(L, at) || !seen.insert(lua_topointer(L, at)).second) return;
            luaL_checkstack(L, 6, "finding a script's locals");

            // Sorted: a table's own order can differ from run to run.
            std::vector<std::pair<std::string, luau::reference>> fields;
            lua_pushnil(L);
            while (lua_next(L, at) != 0) {
                const bool holdsFunctions = (lua_isfunction(L, -1) && !lua_iscfunction(L, -1)) || lua_istable(L, -1);
                if (holdsFunctions && lua_type(L, -2) == LUA_TSTRING) fields.emplace_back(lua_tostring(L, -2), luau::reference(L, -1));
                else if (holdsFunctions && lua_type(L, -2) == LUA_TNUMBER) fields.emplace_back(fmt::format("[{}]", lua_tonumber(L, -2)), luau::reference(L, -1));
                lua_pop(L, 1);
            }
            std::ranges::sort(fields, {}, &std::pair<std::string, luau::reference>::first);

            for (const auto& [name, value] : fields) {
                // The engine put these in the environment.
                if (depth == 0 && IsInjectedEnvName(name)) continue;
                value.push(L);
                visit(path.empty() ? name : path + "/" + name, depth + 1);
                lua_pop(L, 1);
            }
        };

        visit = [&](const std::string& path, const int depth) {
            if (lua_istable(L, -1)) return visitTable(path, depth);
            if (!lua_isfunction(L, -1) || lua_iscfunction(L, -1)) return;

            const int fn = lua_gettop(L);
            if (!seen.insert(lua_topointer(L, fn)).second) return;
            luaL_checkstack(L, 6, "finding a script's locals");

            for (int i = 1;; ++i) {
                const char* name = lua_getupvalue(L, fn, i);
                if (name == nullptr) break;

                const std::string upvalueName = *name != '\0' ? name : "?";
                const void* shared = luau::shared_upvalue(L, fn, i);
                if (shared == nullptr) {
                    slots.push_back({path + "/" + upvalueName, luau::reference(L, fn), i, true});
                    visit(path + "/" + upvalueName, depth);
                }
                else if (seen.insert(shared).second) {
                    const int count = ++nameCounts[upvalueName];
                    const std::string key = count > 1 ? upvalueName + "#" + std::to_string(count) : upvalueName;
                    slots.push_back({key, luau::reference(L, fn), i, false});
                    visit(key, depth);
                }
                lua_pop(L, 1);
            }
        };

        instance.environment.push(L);
        visitTable("", 0);
        lua_pop(L, 1);
        return slots;
    }

    // Everything a save can name instead of writing it out.
    class NamedValues {
    public:
        // Saving asks for a value's name (PathOf), loading for the value of a
        // name (Push). Push's half costs a text key and a reference per
        // function, so it is only kept for loading.
        enum class Use { SAVING, LOADING };

        // Global is saved by value, though engine tables hold it too.
        NamedValues(lua_State* L, const luau::table& global, const Use use) : L(L), use(use) {
            global.push(L);
            neverNamed = lua_topointer(L, -1);
            lua_pop(L, 1);
        }

        // Engine tables and functions, two levels into the globals.
        void AddEngineGlobals() {
            AddNamesOf(lua.globals());
            AddNamesOf(classGlobals);
        }

        // Functions anywhere in Global, by their path of string keys.
        void AddGlobalFunctions(const luau::table& global) {
            std::unordered_set<const void*> visited;
            json path = json::array({"G"});
            global.push(L);
            WalkFunctions(lua_gettop(L), path, visited, 0);
            lua_pop(L, 1);
        }

        // A script's functions and the local functions it holds, and the
        // functions in its tables (a table of actions made when the script
        // loads has them again after loading, at the same keys).
        void AddScript(const ScriptInstance& instance, const std::vector<UpvalueSlot>& upvalues) {
            std::unordered_set<const void*> visited;

            instance.environment.push(L);
            const int env = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, env) != 0) {
                if (lua_type(L, -2) == LUA_TSTRING) {
                    const std::string key = lua_tostring(L, -2);
                    if (lua_type(L, -1) == LUA_TFUNCTION) Add(OwnerPath("e", instance, key), -1);
                    else if (lua_type(L, -1) == LUA_TTABLE && !IsInjectedEnvName(key)) {
                        json path = OwnerPath("e", instance, key);
                        WalkFunctions(lua_gettop(L), path, visited, 0);
                    }
                }
                lua_pop(L, 1);
            }
            lua_pop(L, 1);

            for (const UpvalueSlot& slot : upvalues) {
                slot.function.push(L);
                lua_getupvalue(L, -1, slot.index);
                if (lua_type(L, -1) == LUA_TFUNCTION) Add(OwnerPath("u", instance, slot.key), -1);
                else if (lua_type(L, -1) == LUA_TTABLE) {
                    json path = OwnerPath("u", instance, slot.key);
                    WalkFunctions(lua_gettop(L), path, visited, 0);
                }
                lua_pop(L, 2);
            }
        }

        // The path of the value at `index`, or nullptr.
        [[nodiscard]] const json* PathOf(const int index) const {
            const auto it = pathByPointer.find(lua_topointer(L, index));
            return it == pathByPointer.end() ? nullptr : &it->second;
        }

        // Pushes the value saved as `path`; false (nothing pushed) if this
        // state has nothing there.
        bool Push(const json& path) const {
            if (path.is_null()) return false;
            const auto it = valueByPath.find(path.dump());
            if (it == valueByPath.end()) return false;
            it->second.push(L);
            return true;
        }

    private:
        lua_State* L;
        Use use;
        std::unordered_map<const void*, json> pathByPointer;
        std::unordered_map<std::string, luau::reference> valueByPath;
        const void* neverNamed = nullptr;

        void AddNamesOf(const luau::table& names) {
            names.push(L);
            const int globals = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, globals) != 0) {
                if (lua_type(L, -2) == LUA_TSTRING) {
                    const std::string key = lua_tostring(L, -2);
                    if (key != "Global" && key != "_G" && IsNamedKind(lua_type(L, -1))) {
                        Add(json::array({"g", key}), -1);

                        if (lua_type(L, -1) == LUA_TTABLE) {
                            const int table = lua_gettop(L);
                            lua_pushnil(L);
                            while (lua_next(L, table) != 0) {
                                if (lua_type(L, -2) == LUA_TSTRING && IsNamedKind(lua_type(L, -1)))
                                    Add(json::array({"g", key, std::string(lua_tostring(L, -2))}), -1);
                                lua_pop(L, 1);
                            }
                        }
                    }
                }
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }

        static bool IsNamedKind(const int type) {
            return type == LUA_TTABLE || type == LUA_TFUNCTION || type == LUA_TUSERDATA;
        }

        // The first name a value is found under is the one saves use.
        void Add(const json& path, const int index) {
            const int absolute = lua_absindex(L, index);
            if (lua_topointer(L, absolute) == neverNamed) return;
            pathByPointer.try_emplace(lua_topointer(L, absolute), path);
            if (use == Use::LOADING) valueByPath.try_emplace(path.dump(), luau::reference(L, absolute));
        }

        // The functions in a table and the tables in it, by their path of
        // string keys. Each table is walked once, under the first path.
        void WalkFunctions(const int table, json& path, std::unordered_set<const void*>& visited, const int depth) {
            if (depth > 6 || !visited.insert(lua_topointer(L, table)).second) return;
            luaL_checkstack(L, 4, "naming a table's functions");

            lua_pushnil(L);
            while (lua_next(L, table) != 0) {
                const int keyType = lua_type(L, -2);
                if (keyType == LUA_TSTRING || (keyType == LUA_TNUMBER && std::floor(lua_tonumber(L, -2)) == lua_tonumber(L, -2))) {
                    // Not lua_tostring on a number key: that would change it under lua_next.
                    if (keyType == LUA_TSTRING) path.push_back(std::string(lua_tostring(L, -2)));
                    else path.push_back(static_cast<std::int64_t>(lua_tonumber(L, -2)));
                    if (lua_type(L, -1) == LUA_TFUNCTION) Add(path, -1);
                    else if (lua_type(L, -1) == LUA_TTABLE) WalkFunctions(lua_gettop(L), path, visited, depth + 1);
                    path.erase(path.size() - 1);
                }
                lua_pop(L, 1);
            }
        }
    };

    // A handle's saved form. One into a prefab (an Entity field holding a prefab, or
    // something reached through it) also names the prefab: its IDs are the prefab's
    // own, and mean something else in the level.
    json HandleJson(const Level* level, json handle) {
        if (std::string prefab = Prefab::ScriptCopyReference(level); !prefab.empty()) handle["prefab"] = std::move(prefab);
        return handle;
    }

    // One kept from an earlier level reaches nothing, and its ID can be
    // something else's in this level.
    template <typename Handle>
    ID SavedOwner(const Handle& handle) {
        return handle.level != nullptr && handle.level->IsEntityHandleCurrent(handle.ownerID, handle.epoch) ? handle.ownerID : INVALID_ID;
    }

    // JSON has no words for infinity and NaN.
    json NumberJson(const double number) {
        if (std::isnan(number)) return "nan";
        if (std::isinf(number)) return number > 0.0 ? "inf" : "-inf";
        return number;
    }

    double NumberFrom(const json& value) {
        if (value.is_number()) return value.get<double>();
        if (value == "nan") return std::numeric_limits<double>::quiet_NaN();
        if (value == "inf") return std::numeric_limits<double>::infinity();
        if (value == "-inf") return -std::numeric_limits<double>::infinity();
        return 0.0;
    }

    // Handles to one component of an entity, saved as owner + instance.
    template <typename Handle>
    bool EncodeInstanceHandle(lua_State* L, const int index, const char* kind, json& out) {
        if (!luau::stack::check<Handle>(L, index)) return false;
        const Handle& handle = luau::stack::get<Handle>(L, index);
        out = HandleJson(handle.level, {{"u", kind}, {"id", SavedOwner(handle)}, {"inst", handle.instanceID}});
        return true;
    }

    class LuaSaveWriter {
    public:
        LuaSaveWriter(lua_State* L, const NamedValues& named) : L(L), named(named) {}

        json tables = json::array();
        std::string where; // for warnings: the script and value being saved

        // The value at `index`, or nullopt if it can't be saved.
        std::optional<json> Encode(const int index) {
            const int at = lua_absindex(L, index);

            switch (lua_type(L, at)) {
                case LUA_TNIL: return json(nullptr);
                case LUA_TBOOLEAN: return json(lua_toboolean(L, at) != 0);
                case LUA_TNUMBER: {
                    const double number = lua_tonumber(L, at);
                    if (!std::isfinite(number)) return json{{"u", "Number"}, {"v", NumberJson(number)}};
                    if (std::abs(number) <= 9007199254740992.0 && std::floor(number) == number) return json(static_cast<std::int64_t>(number));
                    return json(number);
                }
                case LUA_TVECTOR: {
                    const float* v = lua_tovector(L, at);
                    return json{{"u", "Vector3"}, {"v", {NumberJson(v[0]), NumberJson(v[1]), NumberJson(v[2])}}};
                }
                case LUA_TSTRING: {
                    size_t length = 0;
                    const char* text = lua_tolstring(L, at, &length);
                    return json(std::string(text, length));
                }
                case LUA_TTABLE: return EncodeTable(at);
                case LUA_TFUNCTION:
                case LUA_TLIGHTUSERDATA:
                    if (const json* path = named.PathOf(at)) return json{{"n", *path}};
                    Warn(lua_type(L, at) == LUA_TFUNCTION ? "a function that isn't a named function of a script, Global or the engine" : "a light userdata");
                    return std::nullopt;
                case LUA_TUSERDATA: return EncodeUserdata(at);
                default:
                    Warn(luaL_typename(L, at));
                    return std::nullopt;
            }
        }

    private:
        lua_State* L;
        const NamedValues& named;
        std::unordered_map<const void*, std::size_t> tableIds;
        std::unordered_set<std::string> warned;

        void Warn(const std::string& what) {
            const std::string message = where + ": " + what;
            if (warned.insert(message).second) spdlog::warn("Game.SaveGame: {} can't be saved; it was left out", message);
        }

        std::optional<json> EncodeTable(const int at) {
            if (const json* path = named.PathOf(at)) return json{{"n", *path}};

            const void* pointer = lua_topointer(L, at);
            if (const auto it = tableIds.find(pointer); it != tableIds.end()) return json{{"t", it->second}};

            luaL_checkstack(L, 6, "saving a table");

            const std::size_t id = tables.size();
            tableIds[pointer] = id;
            tables.push_back(nullptr);

            json pairs = json::array();
            lua_pushnil(L);
            while (lua_next(L, at) != 0) {
                std::optional<json> key = Encode(-2);
                std::optional<json> value = key ? Encode(-1) : std::nullopt;
                if (key && value) pairs.push_back(json::array({std::move(*key), std::move(*value)}));
                lua_pop(L, 1);
            }

            // A class object's metatable is its class, a global: saved by name.
            json meta;
            if (lua_getmetatable(L, at)) {
                if (const json* path = named.PathOf(-1)) meta = *path;
                else Warn("a table's metatable");
                lua_pop(L, 1);
            }

            tables[id] = {{"pairs", std::move(pairs)}};
            if (!meta.is_null()) tables[id]["meta"] = std::move(meta);
            return json{{"t", id}};
        }

        std::optional<json> EncodeUserdata(const int at) {
            if (const json* path = named.PathOf(at)) return json{{"n", *path}};

            if (luau::stack::check<Vector2>(L, at)) {
                const Vector2 v = luau::stack::get<Vector2>(L, at);
                return json{{"u", "Vector2"}, {"v", {NumberJson(v.x), NumberJson(v.y)}}};
            }
            if (luau::stack::check<Vector4>(L, at)) {
                const Vector4 v = luau::stack::get<Vector4>(L, at);
                return json{{"u", "Vector4"}, {"v", {NumberJson(v.x), NumberJson(v.y), NumberJson(v.z), NumberJson(v.w)}}};
            }
            if (luau::stack::check<ScriptEntity>(L, at)) {
                const ScriptEntity& handle = luau::stack::get<ScriptEntity>(L, at);
                return HandleJson(handle.level, {{"u", "Entity"}, {"id", SavedOwner(handle)}});
            }
            if (luau::stack::check<ScriptBehaviourRef>(L, at)) {
                const ScriptBehaviourRef& ref = luau::stack::get<ScriptBehaviourRef>(L, at);
                return HandleJson(ref.level, {{"u", "Script"}, {"id", SavedOwner(ref)}, {"inst", ref.instanceID}});
            }
            if (luau::stack::check<ScriptSector>(L, at)) {
                const ScriptSector& handle = luau::stack::get<ScriptSector>(L, at);
                return HandleJson(handle.level, {{"u", "Sector"}, {"id", handle.sectorID}});
            }
            if (luau::stack::check<ScriptSectorFloor>(L, at)) {
                const ScriptSectorFloor& floor = luau::stack::get<ScriptSectorFloor>(L, at);
                return HandleJson(floor.level, {{"u", "SectorFloor"}, {"id", floor.sectorID}, {"floor", floor.floorIndex}});
            }
            if (luau::stack::check<ScriptWall>(L, at)) {
                const ScriptWall& handle = luau::stack::get<ScriptWall>(L, at);
                return HandleJson(handle.level, {{"u", "Wall"}, {"id", handle.wallID}});
            }
            if (luau::stack::check<ScriptTransform>(L, at)) {
                const ScriptTransform& handle = luau::stack::get<ScriptTransform>(L, at);
                return HandleJson(handle.level, {{"u", "Transform"}, {"id", SavedOwner(handle)}});
            }
            if (luau::stack::check<ScriptUITransform>(L, at)) {
                const ScriptUITransform& handle = luau::stack::get<ScriptUITransform>(L, at);
                return HandleJson(handle.level, {{"u", "UITransform"}, {"id", SavedOwner(handle)}});
            }

            json out;
            if (EncodeInstanceHandle<ScriptAudioSource>(L, at, "AudioSource", out) ||
                EncodeInstanceHandle<ScriptSprite>(L, at, "Sprite", out) ||
                EncodeInstanceHandle<ScriptRigidbody>(L, at, "Rigidbody", out) ||
                EncodeInstanceHandle<ScriptModel>(L, at, "Model", out) ||
                EncodeInstanceHandle<ScriptFlipbook>(L, at, "Flipbook", out) ||
                EncodeInstanceHandle<ScriptModelAnimation>(L, at, "ModelAnimation", out) ||
                EncodeInstanceHandle<ScriptPathfinder>(L, at, "Pathfinder", out) ||
                EncodeInstanceHandle<ScriptParticleEmitter>(L, at, "ParticleEmitter", out) ||
                EncodeInstanceHandle<ScriptLight>(L, at, "Light", out) ||
                EncodeInstanceHandle<ScriptMonsterAI>(L, at, "MonsterAI", out) ||
                EncodeInstanceHandle<ScriptCollider>(L, at, "Collider", out) ||
                EncodeInstanceHandle<ScriptPlayerController>(L, at, "PlayerController", out) ||
                EncodeInstanceHandle<ScriptCamera>(L, at, "Camera", out) ||
                EncodeInstanceHandle<ScriptUISprite>(L, at, "UISprite", out) ||
                EncodeInstanceHandle<ScriptUIText>(L, at, "UIText", out) ||
                EncodeInstanceHandle<ScriptUIButton>(L, at, "UIButton", out) ||
                EncodeInstanceHandle<ScriptUIToggle>(L, at, "UIToggle", out))
                return out;

            Warn("a value of an engine type saves don't know");
            return std::nullopt;
        }
    };

    template <typename Handle>
    void PushInstanceHandle(lua_State* L, Level& level, const json& value) {
        Handle handle;
        handle.level = &level;
        handle.ownerID = value.value("id", INVALID_ID);
        handle.instanceID = value.value("inst", INVALID_COMPONENT_INSTANCE_ID);
        luau::stack::push(L, handle);
    }

    class LuaSaveReader {
    public:
        LuaSaveReader(lua_State* L, Level& level, const NamedValues& named, const luau::table& global)
            : L(L), level(level), named(named), global(global) {}

        // The table at the stack's top becomes the saved table `id`, with the
        // saved contents, instead of a new one: functions the loader can't
        // reach may hold it already. False if it or `id` is taken.
        bool Adopt(const std::size_t id) {
            if (lua_getreadonly(L, -1) || named.PathOf(-1) != nullptr) return false;
            if (adopted.contains(id) || !adoptedPointers.insert(lua_topointer(L, -1)).second) return false;
            adopted.emplace(id, luau::table(L, -1));
            return true;
        }

        // Makes every table of the graph, then fills them. The one marked as
        // Global is the live Global table: saved keys are written over it.
        void ReadTables(const json& saved) {
            if (!saved.is_array()) return;

            tables.reserve(saved.size());
            for (const json& entry : saved) {
                const auto existing = adopted.find(tables.size());
                if (entry.is_object() && entry.value("global", false)) tables.emplace_back(global);
                else if (existing == adopted.end()) tables.emplace_back(luau::table(L, luau::create));
                else {
                    existing->second.push(L);
                    lua_pushnil(L);
                    lua_setmetatable(L, -2);
                    lua_cleartable(L, -1);
                    lua_pop(L, 1);
                    tables.push_back(existing->second);
                }
            }

            for (std::size_t i = 0; i < saved.size(); ++i) {
                const json& entry = saved[i];
                if (!entry.is_object() || !entry.contains("pairs")) continue;

                tables[i].push(L);
                const int table = lua_gettop(L);

                if (const auto meta = entry.find("meta"); meta != entry.end()) {
                    if (PushObject(json{{"n", *meta}}) && lua_istable(L, -1)) lua_setmetatable(L, table);
                    else lua_settop(L, table);
                }

                for (const json& pair : entry["pairs"]) {
                    if (!pair.is_array() || pair.size() != 2) continue;
                    if (!Push(pair[0])) continue;
                    if (lua_isnil(L, -1)) {
                        lua_pop(L, 1);
                        continue;
                    }
                    if (!Push(pair[1])) {
                        lua_pop(L, 1);
                        continue;
                    }
                    lua_rawset(L, table);
                }
                lua_pop(L, 1);
            }
        }

        // Pushes the saved value; false (nothing pushed) when it can't be
        // made again (a name this state doesn't have).
        bool Push(const json& value) {
            luaL_checkstack(L, 4, "loading a saved value");

            switch (value.type()) {
                case json::value_t::null: lua_pushnil(L); return true;
                case json::value_t::boolean: lua_pushboolean(L, value.get<bool>()); return true;
                case json::value_t::number_integer: lua_pushnumber(L, static_cast<double>(value.get<std::int64_t>())); return true;
                case json::value_t::number_unsigned: lua_pushnumber(L, static_cast<double>(value.get<std::uint64_t>())); return true;
                case json::value_t::number_float: lua_pushnumber(L, value.get<double>()); return true;
                case json::value_t::string: {
                    const std::string& text = value.get_ref<const std::string&>();
                    lua_pushlstring(L, text.data(), text.size());
                    return true;
                }
                case json::value_t::object: return PushObject(value);
                default: return false;
            }
        }

    private:
        lua_State* L;
        Level& level;
        const NamedValues& named;
        luau::table global;
        std::vector<luau::table> tables;
        std::unordered_map<std::size_t, luau::table> adopted; // by saved table, see Adopt
        std::unordered_set<const void*> adoptedPointers;
        std::unordered_set<std::string> warned;

        bool PushObject(const json& value) {
            if (const auto it = value.find("t"); it != value.end()) {
                const std::size_t id = it->get<std::size_t>();
                if (id >= tables.size()) return false;
                tables[id].push(L);
                return true;
            }

            if (const auto it = value.find("n"); it != value.end()) {
                if (named.Push(*it)) return true;
                const std::string path = it->dump();
                if (warned.insert(path).second)
                    spdlog::warn("Game.LoadGame: the save names {}, which isn't there any more; it is left out", path);
                return false;
            }

            const std::string kind = value.value("u", std::string());
            const auto vector = [&](const std::size_t size) {
                const auto v = value.find("v");
                return v != value.end() && v->is_array() && v->size() == size;
            };
            const auto part = [&](const std::size_t i) { return static_cast<float>(NumberFrom(value["v"][i])); };

            if (kind == "Number") {
                lua_pushnumber(L, NumberFrom(value.value("v", json())));
                return true;
            }

            if (kind == "Vector2" && vector(2)) {
                luau::stack::push(L, Vector2{part(0), part(1)});
                return true;
            }
            if (kind == "Vector3" && vector(3)) {
                luau::stack::push(L, Vector3{part(0), part(1), part(2)});
                return true;
            }
            if (kind == "Vector4" && vector(4)) {
                luau::stack::push(L, Vector4{part(0), part(1), part(2), part(3)});
                return true;
            }

            Level* owner = &this->level;
            if (const std::string prefab = value.value("prefab", std::string()); !prefab.empty()) {
                owner = Prefab::GetScriptCopy(prefab);
                if (owner == nullptr) {
                    if (warned.insert(prefab).second)
                        spdlog::warn("Game.LoadGame: the save uses the prefab {}, which isn't there any more; it is left out", prefab);
                    return false;
                }
            }

            Level& level = *owner;
            const ID id = value.value("id", INVALID_ID);
            if (kind == "Entity") { luau::stack::push(L, ScriptEntity{&level, id}); return true; }
            if (kind == "Script") {
                ScriptBehaviourRef ref;
                ref.level = &level;
                ref.ownerID = id;
                ref.instanceID = value.value("inst", INVALID_SCRIPT_INSTANCE_ID);
                luau::stack::push(L, ref);
                return true;
            }
            if (kind == "Sector") { luau::stack::push(L, ScriptSector{&level, id}); return true; }
            if (kind == "SectorFloor") {
                ScriptSectorFloor floor;
                floor.level = &level;
                floor.sectorID = id;
                floor.floorIndex = value.value("floor", -1);
                luau::stack::push(L, floor);
                return true;
            }
            if (kind == "Wall") { luau::stack::push(L, ScriptWall{&level, id}); return true; }
            if (kind == "Transform") { luau::stack::push(L, ScriptTransform{&level, id}); return true; }
            if (kind == "UITransform") { luau::stack::push(L, ScriptUITransform{&level, id}); return true; }
            if (kind == "AudioSource") { PushInstanceHandle<ScriptAudioSource>(L, level, value); return true; }
            if (kind == "Sprite") { PushInstanceHandle<ScriptSprite>(L, level, value); return true; }
            if (kind == "Rigidbody") { PushInstanceHandle<ScriptRigidbody>(L, level, value); return true; }
            if (kind == "Model") { PushInstanceHandle<ScriptModel>(L, level, value); return true; }
            if (kind == "Flipbook") { PushInstanceHandle<ScriptFlipbook>(L, level, value); return true; }
            if (kind == "ModelAnimation") { PushInstanceHandle<ScriptModelAnimation>(L, level, value); return true; }
            if (kind == "Pathfinder") { PushInstanceHandle<ScriptPathfinder>(L, level, value); return true; }
            if (kind == "ParticleEmitter") { PushInstanceHandle<ScriptParticleEmitter>(L, level, value); return true; }
            if (kind == "Light") { PushInstanceHandle<ScriptLight>(L, level, value); return true; }
            if (kind == "MonsterAI") { PushInstanceHandle<ScriptMonsterAI>(L, level, value); return true; }
            if (kind == "Collider") { PushInstanceHandle<ScriptCollider>(L, level, value); return true; }
            if (kind == "PlayerController") { PushInstanceHandle<ScriptPlayerController>(L, level, value); return true; }
            if (kind == "Camera") { PushInstanceHandle<ScriptCamera>(L, level, value); return true; }
            if (kind == "UISprite") { PushInstanceHandle<ScriptUISprite>(L, level, value); return true; }
            if (kind == "UIText") { PushInstanceHandle<ScriptUIText>(L, level, value); return true; }
            if (kind == "UIButton") { PushInstanceHandle<ScriptUIButton>(L, level, value); return true; }
            if (kind == "UIToggle") { PushInstanceHandle<ScriptUIToggle>(L, level, value); return true; }

            return false;
        }
    };

    json ContactsJson(const std::vector<PhysicsSystem::CollisionPair>& pairs) {
        json out = json::array();
        for (const PhysicsSystem::CollisionPair& pair : pairs) out.push_back({pair.a, pair.b});
        return out;
    }

    std::vector<PhysicsSystem::CollisionPair> ContactsFrom(const json& data) {
        std::vector<PhysicsSystem::CollisionPair> pairs;
        if (!data.is_array()) return pairs;
        for (const json& pair : data)
            if (pair.is_array() && pair.size() == 2) pairs.push_back({pair[0].get<ID>(), pair[1].get<ID>()});
        return pairs;
    }

    std::string InstanceKey(const ScriptOwnerKind kind, const ID ownerID, const ScriptInstanceID instanceID) {
        return std::to_string(static_cast<int>(kind)) + ":" + std::to_string(ownerID) + ":" + std::to_string(instanceID);
    }
}

json LuaScriptSystem::CaptureSavedState(Level& level) {
    ZoneScopedN("Scripting::CaptureSavedState");
    lua_State* L = lua.lua_state();

    RegisterAddedInstances();

    // What each script adds itself, before anything is written down.
    std::vector<std::optional<luau::table>> saveData(scriptInstances.size());
    for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
        if (scriptInstances[i].destroyed || !scriptInstances[i].onSaveGameFunction.valid()) continue;
        luau::table data(L, luau::create);
        const ScriptInstance instance = scriptInstances[i];
        CallLifecycle(instance, instance.onSaveGameFunction, "OnSaveGame", data);
        saveData[i] = data;
    }

    const luau::table global = lua["Global"];

    std::vector<std::vector<UpvalueSlot>> upvalues(scriptInstances.size());
    NamedValues named(L, global, NamedValues::Use::SAVING);
    for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
        if (scriptInstances[i].destroyed) continue;
        upvalues[i] = CollectUpvalues(L, scriptInstances[i], global);
        named.AddScript(scriptInstances[i], upvalues[i]);
    }
    named.AddGlobalFunctions(global);
    named.AddEngineGlobals();

    LuaSaveWriter writer(L, named);

    writer.where = "Global";
    global.push(L);
    const std::optional<json> globalValue = writer.Encode(-1);
    lua_pop(L, 1);

    json instances = json::array();
    for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
        const ScriptInstance& instance = scriptInstances[i];
        if (instance.destroyed) continue;

        const std::string label = "script '" + instance.scriptId + "' on " + DescribeOwner(instance.ownerKind, instance.ownerID);

        json saved;
        saved["kind"] = static_cast<int>(instance.ownerKind);
        saved["owner"] = instance.ownerID;
        saved["inst"] = instance.instanceID;
        saved["script"] = instance.scriptId;
        saved["started"] = instance.started;
        saved["enabled"] = instance.enabled;

        // Public fields and other globals the script set.
        json env = json::array();
        instance.environment.push(L);
        const int envIndex = lua_gettop(L);
        lua_pushnil(L);
        while (lua_next(L, envIndex) != 0) {
            if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) != LUA_TFUNCTION) {
                const std::string key = lua_tostring(L, -2);
                if (!IsInjectedEnvName(key)) {
                    writer.where = label + ", " + key;
                    if (std::optional<json> value = writer.Encode(-1)) env.push_back(json::array({key, std::move(*value)}));
                }
            }
            lua_pop(L, 1);
        }
        if (const auto asset = scriptAssets.find(instance.scriptId); asset != scriptAssets.end())
            for (const std::string& name : asset->second.startingGlobals) {
                lua_pushlstring(L, name.data(), name.size());
                if (lua_rawget(L, envIndex) == LUA_TNIL) env.push_back(json::array({name, nullptr}));
                lua_pop(L, 1);
            }
        lua_pop(L, 1);
        saved["env"] = std::move(env);

        json locals = json::array();
        for (const UpvalueSlot& slot : upvalues[i]) {
            slot.function.push(L);
            lua_getupvalue(L, -1, slot.index);
            if (lua_type(L, -1) != LUA_TFUNCTION) {
                writer.where = label + ", local " + slot.key;
                if (std::optional<json> value = writer.Encode(-1)) locals.push_back(json::array({slot.key, std::move(*value)}));
            }
            lua_pop(L, 2);
        }
        saved["locals"] = std::move(locals);

        json invokes = json::array();
        for (const PendingInvoke& invoke : instance.invokes) {
            writer.where = label + ", an Invoke";
            invoke.function.push(L);
            const json* path = named.PathOf(-1);
            const json functionPath = path ? *path : json();
            lua_pop(L, 1);

            if (functionPath.is_null()) {
                spdlog::warn("Game.SaveGame: {}: an Invoke of a function that isn't one of the script's named functions can't be saved; it was left out", label);
                continue;
            }

            json arguments = json::array();
            bool argumentsSaved = true;
            for (const luau::object& argument : invoke.arguments) {
                argument.push(L);
                std::optional<json> value = writer.Encode(-1);
                lua_pop(L, 1);
                if (!value) {
                    argumentsSaved = false;
                    break;
                }
                arguments.push_back(std::move(*value));
            }
            if (!argumentsSaved) continue;

            invokes.push_back({{"handle", invoke.handle}, {"clock", static_cast<int>(invoke.clock)},
                               {"remaining", invoke.remaining}, {"interval", invoke.interval},
                               {"function", functionPath}, {"arguments", std::move(arguments)}});
        }
        saved["invokes"] = std::move(invokes);

        if (saveData[i]) {
            writer.where = label + ", OnSaveGame's data";
            saveData[i]->push(L);
            if (std::optional<json> value = writer.Encode(-1)) saved["saveData"] = std::move(*value);
            lua_pop(L, 1);
        }

        instances.push_back(std::move(saved));
    }

    // The Global table is marked, so loading writes into the live one.
    if (globalValue && globalValue->is_object() && globalValue->contains("t"))
        writer.tables[(*globalValue)["t"].get<std::size_t>()]["global"] = true;

    json state;
    state["tables"] = std::move(writer.tables);
    state["instances"] = std::move(instances);
    state["lastCollisions"] = ContactsJson(lastCollisions);
    state["lastTriggers"] = ContactsJson(lastTriggers);
    state["fixedUpdateAccumulator"] = fixedUpdateAccumulator;
    state["nextInvokeHandle"] = nextInvokeHandle;
    return state;
}

void LuaScriptSystem::StartFromSave(Level& level, const json& state) {
    ZoneScopedN("Scripting::StartFromSave");
    lua_State* L = lua.lua_state();

    scriptInstances.clear();
    instanceIndexById.clear();
    pendingDestroys.clear();
    pendingScriptStarts.clear();
    addedInstances.clear();
    Prefab::ClearScriptCopies();
    fixedUpdateAccumulator = state.value("fixedUpdateAccumulator", 0.0f);
    invokeTick = 0;
    LuaWrapperCache::Reset();

    // The saved Global replaces this session's: the scripts' own top levels
    // fill it again first, so its functions are there to be named.
    luau::table global = lua["Global"];
    global.push(L);
    lua_cleartable(L, -1);
    lua_pop(L, 1);

    // The saved objects name their classes.
    LoadClassScripts();

    for (ComponentScript& script : level.scripts.components)
        InstantiateScript(level, ScriptOwnerKind::Entity, script.ownerID, script);
    for (Sector& sector : level.sectors)
        for (SectorScript& script : sector.scripts)
            InstantiateScript(level, ScriptOwnerKind::Sector, sector.id, script);

    std::unordered_map<std::string, const json*> savedByKey;
    if (const auto it = state.find("instances"); it != state.end() && it->is_array())
        for (const json& saved : *it)
            savedByKey[InstanceKey(static_cast<ScriptOwnerKind>(saved.value("kind", 0)), saved.value("owner", INVALID_ID),
                                   saved.value("inst", INVALID_SCRIPT_INSTANCE_ID))] = &saved;

    std::vector<std::vector<UpvalueSlot>> upvalues(scriptInstances.size());
    NamedValues named(L, global, NamedValues::Use::LOADING);
    for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
        upvalues[i] = CollectUpvalues(L, scriptInstances[i], global);
        named.AddScript(scriptInstances[i], upvalues[i]);
    }
    named.AddGlobalFunctions(global);
    named.AddEngineGlobals();

    LuaSaveReader reader(L, level, named, global);

    // Tables in locals that are copied into each function keep being the same
    // table, whoever holds it.
    for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
        const ScriptInstance& instance = scriptInstances[i];
        const auto found = savedByKey.find(InstanceKey(instance.ownerKind, instance.ownerID, instance.instanceID));
        if (found == savedByKey.end() || found->second->value("script", std::string()) != instance.scriptId) continue;

        std::unordered_map<std::string, const UpvalueSlot*> slotByKey;
        for (const UpvalueSlot& slot : upvalues[i])
            if (slot.copy) slotByKey[slot.key] = &slot;

        for (const json& pair : found->second->value("locals", json::array())) {
            if (!pair.is_array() || pair.size() != 2 || !pair[0].is_string() || !pair[1].is_object() || !pair[1].contains("t")) continue;
            const auto slot = slotByKey.find(pair[0].get<std::string>());
            if (slot == slotByKey.end()) continue;
            slot->second->function.push(L);
            lua_getupvalue(L, -1, slot->second->index);
            if (lua_istable(L, -1)) reader.Adopt(pair[1]["t"].get<std::size_t>());
            lua_pop(L, 2);
        }
    }

    reader.ReadTables(state.value("tables", json::array()));

    std::int64_t highestHandle = state.value("nextInvokeHandle", std::int64_t{1}) - 1;

    // Which instances came back with their state (the rest start as new).
    std::vector<const json*> restored(scriptInstances.size(), nullptr);

    for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
        ScriptInstance& instance = scriptInstances[i];
        const auto found = savedByKey.find(InstanceKey(instance.ownerKind, instance.ownerID, instance.instanceID));
        if (found == savedByKey.end()) continue;
        const json& saved = *found->second;

        if (saved.value("script", std::string()) != instance.scriptId) {
            spdlog::warn("Game.LoadGame: {} runs '{}' now but ran '{}' when it was saved; it starts fresh",
                         DescribeOwner(instance.ownerKind, instance.ownerID), instance.scriptId, saved.value("script", std::string()));
            continue;
        }
        restored[i] = &saved;

        instance.environment.push(L);
        const int env = lua_gettop(L);
        for (const json& pair : saved.value("env", json::array())) {
            if (!pair.is_array() || pair.size() != 2 || !pair[0].is_string()) continue;
            const std::string& key = pair[0].get_ref<const std::string&>();
            lua_pushlstring(L, key.data(), key.size());
            if (!reader.Push(pair[1])) {
                lua_pop(L, 1);
                continue;
            }
            lua_rawset(L, env);
        }
        lua_pop(L, 1);

        std::unordered_map<std::string, const UpvalueSlot*> slotByKey;
        for (const UpvalueSlot& slot : upvalues[i]) slotByKey[slot.key] = &slot;

        for (const json& pair : saved.value("locals", json::array())) {
            if (!pair.is_array() || pair.size() != 2 || !pair[0].is_string()) continue;
            const auto slot = slotByKey.find(pair[0].get<std::string>());
            if (slot == slotByKey.end()) continue; // the script's code changed since
            slot->second->function.push(L);
            if (reader.Push(pair[1])) lua_setupvalue(L, -2, slot->second->index);
            lua_pop(L, 1);
        }

        for (const json& savedInvoke : saved.value("invokes", json::array())) {
            if (!named.Push(savedInvoke.value("function", json()))) continue;
            PendingInvoke invoke;
            invoke.function = luau::protected_function(L, -1);
            lua_pop(L, 1);

            invoke.handle = savedInvoke.value("handle", std::int64_t{0});
            invoke.clock = static_cast<InvokeClock>(savedInvoke.value("clock", 0));
            invoke.remaining = savedInvoke.value("remaining", 0.0);
            invoke.interval = savedInvoke.value("interval", -1.0);
            invoke.createdTick = 0;

            bool argumentsLoaded = true;
            for (const json& argument : savedInvoke.value("arguments", json::array())) {
                if (!reader.Push(argument)) {
                    argumentsLoaded = false;
                    break;
                }
                invoke.arguments.push_back(luau::object(L, -1));
                lua_pop(L, 1);
            }
            if (!argumentsLoaded) continue;

            highestHandle = std::max(highestHandle, invoke.handle);
            instance.invokes.push_back(std::move(invoke));
        }

        instance.started = saved.value("started", true);
    }

    nextInvokeHandle = std::max(nextInvokeHandle, highestHandle + 1);

    lastSectorOccupants.clear();
    for (const Sector& sector : level.sectors) lastSectorOccupants[sector.id] = sector.entitiesInside;

    lastEntitySectors.clear();
    for (const ScriptInstance& instance : scriptInstances)
        if (instance.ownerKind == ScriptOwnerKind::Entity)
            lastEntitySectors[instance.ownerID] = GetEntitySectorID(level, instance.ownerID);

    lastCollisions = ContactsFrom(state.value("lastCollisions", json()));
    lastTriggers = ContactsFrom(state.value("lastTriggers", json()));

    // Restored scripts carry on as they were; new ones start like any.
    for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
        ScriptInstance& instance = scriptInstances[i];
        const ScriptAttachmentData* script = ResolveAttachment(level, instance);
        const bool active = EffectiveEnabled(level, instance, script);

        if (restored[i] != nullptr && instance.started) {
            // As saved: if that differs, the next Update calls OnEnable or
            // OnDisable, as it would have.
            instance.enabled = restored[i]->value("enabled", active);
            continue;
        }
        if (!active) continue;

        instance.enabled = true;
        CallLifecycle(instance, instance.onEnableFunction, "OnEnable");
        CallLifecycle(instance, instance.startFunction, "Start");
        instance.started = true;
    }

    // OnLoadGame runs from FinishLoadGame, once the events run too.
    pendingLoadGameCalls.clear();
    for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
        if (restored[i] == nullptr || !scriptInstances[i].onLoadGameFunction.valid()) continue;

        luau::table data(L, luau::create);
        if (const auto it = restored[i]->find("saveData"); it != restored[i]->end() && reader.Push(*it)) {
            if (lua_type(L, -1) == LUA_TTABLE) data = luau::table(L, -1);
            lua_pop(L, 1);
        }

        pendingLoadGameCalls.emplace_back(scriptInstances[i].serial, data);
    }
}

void LuaScriptSystem::FinishLoadGame() {
    for (auto& [serial, data] : std::exchange(pendingLoadGameCalls, {})) {
        for (std::size_t i = 0; i < scriptInstances.size(); ++i) {
            if (scriptInstances[i].serial != serial || scriptInstances[i].destroyed) continue;

            // Copied: the instance can move while the handler runs.
            const ScriptInstance instance = scriptInstances[i];
            CallLifecycle(instance, instance.onLoadGameFunction, "OnLoadGame", data);
            break;
        }
    }
}
