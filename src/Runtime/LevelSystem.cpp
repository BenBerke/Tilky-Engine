//
// Created by berke on 5/26/2026.
//

/// This script updates everything that will run in the level.
/// Such as renderer, physics and scripts
/// Does not run in the editor

#include "../../Headers/Runtime/LevelSystem.hpp"

#include "Headers/Engine/GameTime.hpp"
#include "Headers/Math/Vector/Vector3.hpp"

#include <tracy/Tracy.hpp>

#include <cmath>
#include <optional>
#include <string>
#include <utility>

#include "Headers/Engine/Profiler/Profiler.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptRuntime.hpp"
#include "Headers/Map/Gateways.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Math/Quaternion/Quaternion.hpp"
#include "Headers/Runtime/CollisionMesh.hpp"
#include "Headers/Runtime/PhysicsSystem.hpp"
#include "Headers/Runtime/EventSystem.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Runtime/Gameplay/PlayerControllerSystem.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"
#include "Headers/Runtime/Gameplay/PlayerCamera.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Runtime/Gameplay/FlipbookSystem.hpp"
#include "Headers/Runtime/Gameplay/ModelAnimationSystem.hpp"
#include "Headers/Runtime/Gameplay/PathfinderSystem.hpp"
#include "Headers/Runtime/Gameplay/MonsterAISystem.hpp"
#include "Headers/Runtime/Gameplay/ParticleSystem.hpp"
#include "Headers/Runtime/Gameplay/UIButtonSystem.hpp"
#include "Headers/Runtime/ObjectStateSaves.hpp"
#include "Headers/Runtime/GameSaves.hpp"
#include <nlohmann/json.hpp>
#include "Headers/Runtime/Renderer/IRenderer.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"

namespace {
    ComponentPlayerController *GetActivePlayerController(Level &level) {
        for (ComponentPlayerController &controller: level.playerControllers.components)
            if (controller.isActive) return &controller;

        return nullptr;
    }

    const ComponentCamera *GetActiveCamera(const Level &level) {
        for (const ComponentCamera &camera: level.cameras.components)
            if (camera.isActive) return &camera;

        return nullptr;
    }

    ComponentTransform *GetActiveCameraTransform(Level &level) {
        const ComponentCamera *camera = GetActiveCamera(level);

        if (camera == nullptr) return nullptr;

        return level.transforms.Get(camera->ownerID);
    }

    ComponentTransform *GetActivePlayerTransform(Level &level) {
        ComponentPlayerController *controller = GetActivePlayerController(level);

        if (controller == nullptr) return nullptr;

        return level.transforms.Get(controller->ownerID);
    }

    // The controller last reported as unusable, so a broken setup is logged
    // once rather than every frame.
    ID reportedControllerID = INVALID_ENTITY_ID;

    // The controller that ran last frame. When control leaves it, its walking
    // velocity is cleared, or the old player would keep sliding.
    ID previousControllerID = INVALID_ENTITY_ID;

    // See RequestLevelLoad.
    std::optional<std::string> requestedLevel;

    // See RequestQuit.
    bool quitRequested = false;

    LuaScriptSystem scriptingSystem;
    bool scriptingInitialized = false;

    // Entity-entity contacts PhysicsSystem found this frame, handed to the
    // scripts' OnCollision* / OnTrigger* callbacks. Kept around only to
    // reuse its allocations.
    PhysicsSystem::Contacts frameContacts;

    bool EnsureScriptingInitialized() {
        if (scriptingInitialized) return true;


        if (!scriptingSystem.Initialize()) {
            spdlog::critical("Failed to initialize script system");
            return false;
        }

        scriptingInitialized = true;
        return true;
    }

    // A body whose feet went into a gateway's opening between `from` and
    // where it is now comes out of the exit the same way: same place
    // relative to the opening, turned with it, velocity and view included.
    void PassThroughGateways(Level& level, const std::vector<Gateways::Opening>& openings,
                             ComponentTransform& transform, ComponentRigidbody& rigidbody, const Vector3& from) {
        const Gateways::Opening* crossed = nullptr;
        float moveT = 0.0f;
        if (!Gateways::FindCrossing(openings, from, transform.position, crossed, moveT)) return;

        transform.SetPosition(crossed->MapPoint(transform.position));
        transform.rotation = (Quaternion::FromAxisAngle(0.0f, 1.0f, 0.0f, -crossed->turnDegrees * Constants::DegToRad) *
                              transform.rotation).Normalized();
        rigidbody.velocity = crossed->MapDirection(rigidbody.velocity);

        if (Entity* owner = level.GetEntity(transform.ownerID)) {
            for (ComponentCamera* camera : PlayerCamera::CamerasOf(level, owner->id)) {
                camera->yaw = crossed->MapYaw(camera->yaw);

                // The height jump is the gateway's, not a step to smooth.
                camera->stepOffsetY = 0.0f;
                camera->stepOffsetSpeed = 0.0f;
            }
        }

        // Physics looks for walls around its sector, so it has to be the
        // exit's before the next run.
        transform.UpdateObjectSectorAndFloor(level.sectors);
        PhysicsSystem::MarkTeleported(transform.ownerID);
    }

    // Camera Smooth Stepping, done the way Doom's P_CalcHeight does it, in
    // continuous time (Doom runs 35 tics a second):
    // - Stepping up drops the view by the step, so it starts where it was,
    //   and it rises back at 1/8 of the gap per tic, speeding up by 1/4
    //   unit per tic every tic. It is never more than half the eye height
    //   below the body, so climbing stairs fast it can't fall behind.
    // - Stepping down is not Doom's, whose player falls off the step. With the
    //   Player Controller's Stay On Steps the body is put on the lower one at
    //   once and the view glides after it, faster the further it is behind,
    //   so it sinks evenly down stairs however short and quick the steps are.
    // - Landing hard (falling faster than 8 tics of gravity), Doom squats
    //   the view: it drops at 1/8 of the landing speed, then the same
    //   acceleration as a step up brings it back. Never below half the eye
    //   height either.
    // Steps come from physics (ComponentRigidbody::steppedThisFrame), so
    // slopes, lifts, jumps, falls and teleports never smooth. Landings come
    // from ComponentRigidbody::landedSpeedThisFrame.
    constexpr float DOOM_TICS_PER_SECOND = 35.0f;
    constexpr float DOOM_VIEW_HEIGHT = 41.0f;
    constexpr float DOOM_STEP_UP_CATCH_UP = 1.0f / 8.0f;                                            // of the gap, per tic
    constexpr float DOOM_STEP_UP_ACCELERATION = 0.25f * DOOM_TICS_PER_SECOND * DOOM_TICS_PER_SECOND; // units/s^2
    constexpr float STEP_DOWN_CATCH_UP = 8.0f;             // of the gap, per second
    constexpr float STEP_DOWN_CATCH_UP_PER_GAP = 40.0f;    // more of it per second for every eye height of gap
    constexpr float STEP_DOWN_EASE_IN = 300.0f;            // how fast that speed is reached, eye heights/s^2
    constexpr float STEP_DOWN_MAX_GAP = 0.75f;             // of the eye height
    constexpr float DOOM_SQUAT_GRAVITY_TICS = 8.0f;  // momz < -GRAVITY*8 squats
    constexpr float DOOM_SQUAT_FRACTION = 1.0f / 8.0f; // deltaviewheight = momz >> 3

    void UpdateStepSmoothing(Level& level, const float deltaTime) {
        for (ComponentRigidbody& rigidbody : level.rigidbodies.components) {
            const float stepped = rigidbody.steppedThisFrame;
            rigidbody.steppedThisFrame = 0.0f;

            const float landedSpeed = rigidbody.landedSpeedThisFrame;
            rigidbody.landedSpeedThisFrame = 0.0f;

            // Doom's threshold is 8 tics of its gravity; this level's gravity
            // stands in for Doom's, so other unit scales squat alike.
            const float squatSpeed = std::abs(level.worldSettings.gravity) * DOOM_SQUAT_GRAVITY_TICS / DOOM_TICS_PER_SECOND;
            const bool squats = squatSpeed > 0.0f && landedSpeed > squatSpeed;

            if (level.rigidbodies.Get(rigidbody.ownerID) != &rigidbody) continue;

            Entity* owner = level.GetEntity(rigidbody.ownerID);
            if (owner == nullptr) continue;

            // Doom's limit is half its view height.
            float eyeHeight = DOOM_VIEW_HEIGHT;
            for (ComponentPlayerController* controller : owner->GetComponents<ComponentPlayerController>()) {
                if (!controller->isActive) continue;

                controller->landedSpeed = std::max(controller->landedSpeed, landedSpeed); // Landing Kick
                if (controller->EyeHeight() > 0.0f) eyeHeight = controller->EyeHeight();
                break;
            }
            const float maxOffset = eyeHeight * 0.5f;

            for (ComponentCamera* camera : PlayerCamera::CamerasOf(level, owner->id)) {
                if (!camera->smoothStep) {
                    camera->stepOffsetY = 0.0f;
                    camera->stepOffsetSpeed = 0.0f;
                    continue;
                }

                float& offset = camera->stepOffsetY;
                float& speed = camera->stepOffsetSpeed;
                const float wasOffset = offset;

                offset -= stepped;

                if (stepped > 0.0f && offset < 0.0f) {
                    // Doom: deltaviewheight = (VIEWHEIGHT - viewheight) >> 3.
                    speed = -offset * DOOM_STEP_UP_CATCH_UP * DOOM_TICS_PER_SECOND;
                }
                else if (stepped < 0.0f && offset > 0.0f && wasOffset <= 0.0f) {
                    speed = 0.0f; // starts falling
                }

                if (squats) {
                    // Doom: deltaviewheight = momz >> 3, replacing whatever
                    // the view was doing.
                    if (offset > 0.0f) offset = 0.0f;
                    speed = -landedSpeed * DOOM_SQUAT_FRACTION; // per tic in Doom, per second here: same ratio
                }

                offset = std::clamp(offset, -maxOffset, eyeHeight * STEP_DOWN_MAX_GAP);

                // A squat starts at offset 0 going down.
                if (offset == 0.0f && speed >= 0.0f) {
                    speed = 0.0f;
                    continue;
                }

                // A higher Smoothing Speed plays Doom's motion faster.
                const float dt = deltaTime * std::max(camera->smoothingSpeed, 0.0f);
                if (dt <= 0.0f) continue;

                if (offset < 0.0f || speed < 0.0f) {
                    offset += speed * dt + 0.5f * DOOM_STEP_UP_ACCELERATION * dt * dt;
                    speed += DOOM_STEP_UP_ACCELERATION * dt;

                    if (offset >= 0.0f) {
                        offset = 0.0f;
                        speed = 0.0f;
                    }
                    else if (offset < -maxOffset) {
                        // Doom: viewheight stops at VIEWHEIGHT/2 and starts back up.
                        offset = -maxOffset;
                        speed = std::max(speed, 0.0f);
                    }
                }
                else {
                    // Here `speed` is how fast the view sinks.
                    const float rate = STEP_DOWN_CATCH_UP + STEP_DOWN_CATCH_UP_PER_GAP * offset / eyeHeight;
                    speed = std::min(offset * rate, speed + STEP_DOWN_EASE_IN * eyeHeight * dt);

                    // Never past the body, however long the frame.
                    offset *= std::exp(-speed / offset * dt);

                    if (offset <= 0.01f) {
                        offset = 0.0f;
                        speed = 0.0f;
                    }
                }
            }
        }
    }

    // At level start a camera looks where its entity faces: the entity's
    // rotation is added to the camera's own yaw and pitch once. From then on
    // the camera turns on its own (mouse look, scripts). An unrotated entity
    // keeps the camera's saved yaw/pitch as they were. Cameras carried in
    // from the last level already had theirs applied (entityRotationApplied).
    void ApplyEntityRotationToCameras(Level& level) {
        for (ComponentCamera& camera : level.cameras.components) {
            if (camera.entityRotationApplied) continue;

            const ComponentTransform* transform = level.transforms.Get(camera.ownerID);
            if (transform == nullptr) continue;

            CameraSystem::AddEntityRotation(transform->rotation, camera.yaw, camera.pitch);
            camera.entityRotationApplied = true;
        }
    }
}

namespace LevelSystem {
    namespace {
        SkySettings startingSky;
    }

    void CaptureStartingSettings(const Level& level) {
        startingSky = level.sky;
        startingSky.spin = 0.0f;
        EventSystem::BeginLevelMessages(level);
    }

    const SkySettings& StartingSky() {
        return startingSky;
    }

    void RefreshScriptAssets(Level& level) {
        if (!EnsureScriptingInitialized()) return;

        scriptingSystem.RefreshScriptAssets(level);
    }

    bool EnsureScriptingInitialized() {
        if (scriptingInitialized) return true;

        if (!scriptingSystem.Initialize()) {
            spdlog::critical("Failed to initialize script system");
            return false;
        }

        scriptingInitialized = true;
        return true;
    }

    const std::vector<ScriptPublicField>* GetPublicFieldsForScript(const std::string& fileName) {
        if (!EnsureScriptingInitialized()) return nullptr;

        return scriptingSystem.GetPublicFieldsForScript(fileName);
    }

    const std::vector<std::string>* GetPublicFunctionsForScript(const std::string& fileName) {
        if (!EnsureScriptingInitialized()) return nullptr;

        return scriptingSystem.GetPublicFunctionsForScript(fileName);
    }

    bool ReconcileScriptPublicValues(ComponentScript& script) {
        if (!EnsureScriptingInitialized()) return false;

        return scriptingSystem.ReconcileScriptPublicValues(script);
    }

    bool ReconcileScriptPublicValues(ScriptAttachmentData& script, const std::string& ownerLabel) {
        if (!EnsureScriptingInitialized()) return false;

        return scriptingSystem.ReconcileScriptPublicValues(script, ownerLabel);
    }

    const std::string* GetScriptLoadError(const std::string& fileName) {
        if (!EnsureScriptingInitialized()) return nullptr;

        return scriptingSystem.GetScriptLoadError(fileName);
    }

    ComponentCamera *GetActiveCamera(Level &level) {
        for (ComponentCamera &camera: level.cameras.components)
            if (camera.isActive) return &camera;


        return nullptr;
    }

    namespace {
        // Start, or ContinueLevel with `transfer`.
        void StartLevel(Level &level, const LevelTransfer::Result* transfer);

        // Every level starts with the project's default post shaders and
        // vertex shader. Those
        // and the ones its scripts' Shader fields name compile now, so turning
        // one on later doesn't stall a frame.
        void StartPostShaders(const Level& level) {
            PostShaders::ResetForLevel();

            IRenderer* renderer = IRenderer::Current();
            if (renderer == nullptr) return;

            std::vector<std::string> shaders = PostShaders::Stack();
            if (const std::string& vertex = PostShaders::CurrentVertexShader(); !vertex.empty()) shaders.push_back(vertex);
            const auto addFields = [&](const ScriptAttachmentData& script) {
                for (const auto& [name, value] : script.publicValues)
                    ForEachScriptValue(value, [&shaders](const ScriptValue& each) {
                        if (const AssetRefValue* asset = std::get_if<AssetRefValue>(&each); asset != nullptr && PostShaders::IsShaderPath(asset->path))
                            if (std::ranges::find(shaders, asset->path) == shaders.end()) shaders.push_back(asset->path);
                    });
            };

            for (const ComponentScript& script : level.scripts.components) addFields(script);
            for (const Sector& sector : level.sectors)
                for (const SectorScript& script : sector.scripts) addFields(script);

            renderer->PreparePostShaders(shaders);
        }
    }

    namespace {
        // What dispatches need from the scripting side.
        EventSystem::Hooks MakeEventHooks() {
            return {
                .callFunction = [](Level& lvl, const ID entityID, const std::string& functionName, const ID instigatorID) {
                    scriptingSystem.DispatchEntityEvent(lvl, entityID, functionName, instigatorID);
                },
                .callLuaFunction = [](Level& lvl, const EventOwnerKind ownerKind, const ID ownerID, const std::string& script,
                                      const std::string& functionName) {
                    scriptingSystem.CallPublicFunction(lvl, ownerKind == EventOwnerKind::SECTOR, ownerID, script, functionName);
                },
                .onTeleported = [](Level& lvl, const ID entityID, const Vector3& from) {
                    scriptingSystem.DispatchTeleport(lvl, entityID, from);
                },
                .destroyEntity = [](const ID entityID) { LuaScriptRuntime::QueueEntityDestroy(entityID); },
                .spawnPrefab = [](Level& lvl, const std::string& prefab) {
                    const ID id = Prefab::Instantiate(lvl, prefab);
                    if (id != INVALID_ID)
                        for (const ID spawned : lvl.WithEntityDescendants({id})) LuaScriptRuntime::QueueEntityScriptsStart(spawned);
                    return id;
                },
                .loadLevel = [](const std::string& levelName) {
                    // Checked like Game.LoadLevel, so a wrong name says so here.
                    std::string errorMessage;
                    if (LevelSerialization::FindLevelPath(levelName, &errorMessage).empty()) {
                        spdlog::warn("Load Level dispatch: {}", errorMessage);
                        return;
                    }

                    RequestLevelLoad(levelName);
                },
                .pause = [] { PauseGame(); },
                .resume = [](const Level& lvl) { ResumeGame(lvl); },
                .quit = [] { RequestQuit(); },
                .getScriptField = [](Level& lvl, const ID entityID, const int scriptIndex, const std::string& field) {
                    return scriptingSystem.GetScriptField(lvl, entityID, scriptIndex, field);
                },
                .setScriptField = [](Level& lvl, const ID entityID, const int scriptIndex, const std::string& field,
                                     const FieldValueKind kind, const FieldValue& value) {
                    scriptingSystem.SetScriptField(lvl, entityID, scriptIndex, field, kind, value);
                },
            };
        }

        void StartMonsterAI(Level& level) {
            MonsterAISystem::Start(level, [&level](const ID entityID, const MonsterAISystem::NoticeKind kind, const ID otherID) {
                scriptingSystem.DispatchMonsterNotice(level, entityID, kind, otherID);

                switch (kind) {
                    case MonsterAISystem::NoticeKind::TARGET_SPOTTED: EventSystem::FireMonsterTargetSpotted(level, entityID, otherID); break;
                    case MonsterAISystem::NoticeKind::TARGET_LOST: EventSystem::FireMonsterTargetLost(level, entityID); break;
                    case MonsterAISystem::NoticeKind::MELEE_READY: EventSystem::FireMonsterMeleeReady(level, entityID, otherID); break;
                    case MonsterAISystem::NoticeKind::MISSILE_READY: EventSystem::FireMonsterMissileReady(level, entityID, otherID); break;
                    case MonsterAISystem::NoticeKind::PAIN: EventSystem::FireMonsterPain(level, entityID, otherID); break;
                    case MonsterAISystem::NoticeKind::ACTIVE: EventSystem::FireMonsterActive(level, entityID, otherID); break;
                    case MonsterAISystem::NoticeKind::DIED: EventSystem::FireMonsterDied(level, entityID, otherID); break;
                }
            });
        }
    }

    void Start(Level &level) {
        StartLevel(level, nullptr);
    }

    void ContinueLevel(Level &level, const LevelTransfer::Result& transfer) {
        StartLevel(level, &transfer);
    }

    nlohmann::json CaptureSavedState(Level& level) {
        nlohmann::json state;
        state["scripts"] = scriptingSystem.CaptureSavedState(level);
        state["events"] = EventSystem::CaptureState(level);
        state["cursor"] = {{"lock", static_cast<int>(InputManager::GetCursorLockMode())},
                           {"visible", InputManager::IsCursorVisible()}};
        state["postShaders"] = PostShaders::CaptureState();
        state["controller"] = {{"reported", reportedControllerID}, {"previous", previousControllerID}};
        return state;
    }

    void StartFromSave(Level& level, const nlohmann::json& levelRuntime, const nlohmann::json& systems) {
        ZoneScopedN("LevelSystemStartFromSave");
        if (!EnsureScriptingInitialized()) return;

        CaptureStartingSettings(level);

        // The project's defaults compile; then the stack goes back as saved.
        StartPostShaders(level);
        if (const auto it = systems.find("postShaders"); it != systems.end()) PostShaders::RestoreState(*it);

        ObjectStateSaves::Restore(level);

        SoundManager::SetListenerGain(level.listenerSettings.masterGain);
        SoundManager::SetListenerDopplerFactor(level.listenerSettings.dopplerFactor);
        SoundManager::SetListenerSpeedOfSound(level.listenerSettings.speedOfSound);
        SoundManager::SetListenerDistanceModel(level.listenerSettings.distanceModel);

        // The saved level has the cameras and controllers that were active.
        if (const ComponentCamera *camera = GetActiveCamera(level)) level.ActivateCamera(*camera);
        if (const ComponentPlayerController *controller = GetActivePlayerController(level))
            level.ActivatePlayerController(*controller);
        reportedControllerID = INVALID_ENTITY_ID;
        previousControllerID = INVALID_ENTITY_ID;
        if (const auto it = systems.find("controller"); it != systems.end() && it->is_object()) {
            reportedControllerID = it->value("reported", INVALID_ENTITY_ID);
            previousControllerID = it->value("previous", INVALID_ENTITY_ID);
        }

        // Before scripts and monsters, whose rays can hit them.
        CollisionMeshes::ForgetChanged();
        CollisionMeshes::Resolve(level, true);

        // Children measured against their parents before anything moves.
        level.UpdateEntityParenting(false);

        for (ComponentTransform &transform: level.transforms.components)
            transform.UpdateObjectSectorAndFloor(level.sectors);

        if (GetActiveCamera(level) == nullptr) {
            spdlog::error("Game.LoadGame: the saved level has no active camera");
            return;
        }

        // These reset what they run on; the save's values go back after.
        ParticleSystem::Start();
        PathfinderSystem::Start(level);
        StartMonsterAI(level);
        FlipbookSystem::Start(level);
        ModelAnimationSystem::Start(level);
        GameSaves::RestoreLevelRuntime(level, levelRuntime);

        // The cameras' rotations were applied when the game was saved;
        // RestoreLevelRuntime gave them back their applied flag.

        {
            ZoneScopedN("Scripting System StartFromSave");
            const auto it = systems.find("scripts");
            scriptingSystem.StartFromSave(level, it != systems.end() ? *it : nlohmann::json::object());
        }

        EventSystem::Start(level, MakeEventHooks());
        if (const auto it = systems.find("events"); it != systems.end()) EventSystem::RestoreState(level, *it);

        UIButtonSystem::Start(level);

        if (const auto it = systems.find("cursor"); it != systems.end() && it->is_object()) {
            InputManager::SetCursorLockMode(static_cast<InputManager::CursorLockMode>(it->value("lock", 0)));
            InputManager::SetCursorVisible(it->value("visible", true));
        }

        scriptingSystem.FinishLoadGame();
    }

    namespace {
    void StartLevel(Level &level, const LevelTransfer::Result* transfer) {
        ZoneScopedN("LevelSystemStart");
        if (!EnsureScriptingInitialized()) return;

        // Before the scripts start, so their Start callbacks change and show from here.
        CaptureStartingSettings(level);

        // Before them too: a script's Start can add its own.
        StartPostShaders(level);

        // Saved Object States (Save Permanently) replace the level file's,
        // before scripts and events see them.
        ObjectStateSaves::Restore(level);

        // Also before them, so a script's Start can still change it.
        InputManager::SetCursorLockMode(level.worldSettings.lockCursorOnStart
            ? InputManager::CursorLockMode::Locked : InputManager::CursorLockMode::None);
        InputManager::SetCursorVisible(!level.worldSettings.hideCursorOnStart);

        SoundManager::SetListenerGain(level.listenerSettings.masterGain);
        SoundManager::SetListenerDopplerFactor(level.listenerSettings.dopplerFactor);
        SoundManager::SetListenerSpeedOfSound(level.listenerSettings.speedOfSound);
        SoundManager::SetListenerDistanceModel(level.listenerSettings.distanceModel);

        spdlog::info(
            "Level audio settings applied. Gain: {}, Doppler: {}, Speed of sound: {}, Distance model: {}",
            level.listenerSettings.masterGain,
            level.listenerSettings.dopplerFactor,
            level.listenerSettings.speedOfSound,
            static_cast<int>(level.listenerSettings.distanceModel)
        );

        // A level saved with several ticked keeps the first of each.
        if (const ComponentCamera *camera = GetActiveCamera(level)) level.ActivateCamera(*camera);
        if (const ComponentPlayerController *controller = GetActivePlayerController(level))
            level.ActivatePlayerController(*controller);
        reportedControllerID = INVALID_ENTITY_ID;
        previousControllerID = INVALID_ENTITY_ID;

        // for (Entity &entity: level.entities) {
        //     entity.Start(); // Currently does nothing, probably should do nothing
        //     let's leave it here in case we need it later
        // }

        // Before scripts and monsters, whose rays can hit them.
        CollisionMeshes::ForgetChanged();
        CollisionMeshes::Resolve(level, true);

        // Children measured against their parents before anything moves.
        level.UpdateEntityParenting(false);

        for (ComponentTransform &transform: level.transforms.components)
            transform.UpdateObjectSectorAndFloor(level.sectors);

        // Before the scripts' Start, so they can still set the view there.
        ApplyEntityRotationToCameras(level);
        PlayerCamera::Place(level);

        ComponentCamera *activeCamera = GetActiveCamera(level);
        if (activeCamera == nullptr && !level.cameras.components.empty()) {
            const ID cameraEntityID = level.cameras.components.front().ownerID;
            level.ActivateCamera(level.cameras.components.front());
            activeCamera = GetActiveCamera(level);

            spdlog::info(
                "No active camera was selected; using camera entity {}",
                cameraEntityID
            );
        }

        if (activeCamera == nullptr) {
            spdlog::error("Level::Start failed: the level has no camera");
            return;
        }

        if (GetActivePlayerController(level) == nullptr) spdlog::info("Level started without an active player controller");

        // Before the scripts' Start, so what they tell these there counts.
        ParticleSystem::Start();
        PathfinderSystem::Start(level);
        StartMonsterAI(level);

        // UI Toggles take their variables' values: a script's Start sees the
        // state they start in. Again below, for what those scripts changed.
        UIButtonSystem::Start(level);

        {
            ZoneScopedN("Scripting System Start");
            if (transfer != nullptr) scriptingSystem.ContinueIntoLevel(level, transfer->restartScripts);
            else scriptingSystem.Start(level);
        }

        // EventSystem::Start counts every event from 0; carried ones go on.
        std::vector<std::pair<ID, std::vector<uint32_t>>> carriedTriggerCounts;
        std::unordered_set<ID> carried;
        if (transfer != nullptr) {
            carried.insert(transfer->carried.begin(), transfer->carried.end());

            for (const ID id : transfer->carried) {
                const Entity* entity = level.GetEntity(id);
                if (entity == nullptr) continue;

                std::vector<uint32_t> counts;
                for (const Event& event : entity->events) counts.push_back(event.triggerCount);
                carriedTriggerCounts.emplace_back(id, std::move(counts));
            }
        }

        // After scripts, so a first-frame event finds their functions.
        FlipbookSystem::Start(level);
        ModelAnimationSystem::Start(level);

        // After the transforms' sectors are set, so they are the baseline.
        EventSystem::Start(level, MakeEventHooks());

        for (const auto& [id, counts] : carriedTriggerCounts) {
            Entity* entity = level.GetEntity(id);
            if (entity == nullptr) continue;

            for (size_t i = 0; i < counts.size() && i < entity->events.size(); ++i) entity->events[i].triggerCount = counts[i];
        }

        UIButtonSystem::Start(level);

        // After the scripts' start callbacks. Carried entities started in
        // an earlier level.
        EventSystem::FireOnStart(level, transfer != nullptr ? &carried : nullptr);
        // Future level start systems will run here.
    }
    }

    void Update(Level &level) {
        // for (Entity &entity: level.entities) {
        //     entity.Update(); // currently does nothing. Probably should do nothing
        // }

        GameTime::AdvanceGameClock();

        // Picks up enabled flags written directly (the runtime editor's
        // checkbox, prefab sync) before any system reads ownerEnabled.
        {
            ProfileZone("entities");
            level.SyncEntityEnabledStates();
        }

        {
            // Before scripts, so their Update sees this frame's hover and press.
            ZoneScopedN("UI Buttons");
            ProfileZone("ui_buttons");
            UIButtonSystem::Update(level, [&level](const ID entityID, const EventSystem::UIButtonEvent kind) {
                scriptingSystem.DispatchUIButtonCallback(level, entityID, kind);
            });
        }

        {
            ZoneScopedN("Scripts");
            ProfileZone("scripts");
            scriptingSystem.Update(level);
        }

        {
            // After scripts, so a move started this frame already moves.
            ZoneScopedN("Sector Movement");
            ProfileZone("map_movement");
            level.UpdateSectorMovement(GameTime::deltaTime);
        }

        {
            // Scaled, so the frames and scrolls hold while timeScale is 0.
            ZoneScopedN("Surface Animations");
            ProfileZone("animations");
            level.UpdateSurfaceAnimations(GameTime::deltaTime);
        }

        {
            // After scripts, so a Play() from this frame's Update shows this frame.
            ZoneScopedN("Flipbooks");
            ProfileZone("animations");
            FlipbookSystem::Update(level, GameTime::deltaTime,
                [&level](const ID entityID, const std::string& functionName, const std::string& frameName) {
                    return scriptingSystem.DispatchEntityEvent(level, entityID, functionName, frameName);
                },
                {
                    .frameCalls = [&level](const ID entityID, const std::vector<FlipbookFrameCall>& calls) {
                        EventSystem::RunFlipbookFrameCalls(level, entityID, calls);
                    },
                    .finished = [&level](const ID entityID, const ComponentInstanceID flipbookID, const std::uint32_t entryID) {
                        EventSystem::FireFlipbookFinished(level, entityID, flipbookID, entryID);
                    },
                });
        }

        {
            ZoneScopedN("Model Animations");
            ProfileZone("animations");
            ModelAnimationSystem::Update(level, GameTime::deltaTime,
                [&level](const ID entityID, const std::string& functionName, const std::string& clipName) {
                    return scriptingSystem.DispatchEntityEvent(level, entityID, functionName, clipName);
                },
                {
                    .calls = [&level](const ID entityID, const std::vector<FlipbookFrameCall>& calls) {
                        EventSystem::RunFlipbookFrameCalls(level, entityID, calls);
                    },
                    .finished = [&level](const ID entityID, const ComponentInstanceID animationID, const std::uint32_t entryID) {
                        EventSystem::FireModelAnimationFinished(level, entityID, animationID, entryID);
                    },
                });
        }

        {
            // After scripts, so a Wake or Hurt from this frame counts, and
            // before the Pathfinders it steers.
            ZoneScopedN("Monster AI");
            ProfileZone("monsters");

            MonsterAISystem::Update(level, GameTime::deltaTime);
        }

        {
            // After scripts, so a destination set this frame is used, and
            // before physics, which moves the Rigidbodies it steers.
            ZoneScopedN("Pathfinders");
            ProfileZone("pathfinders");

            PathfinderSystem::Update(level, GameTime::deltaTime, [&level](const ID entityID, const PathfinderSystem::NoticeKind kind, const ID targetID) {
                scriptingSystem.DispatchPathfinderNotice(level, entityID, kind);

                switch (kind) {
                    case PathfinderSystem::NoticeKind::ARRIVED: EventSystem::FirePathfinderArrived(level, entityID, targetID); break;
                    case PathfinderSystem::NoticeKind::BLOCKED: EventSystem::FirePathfinderBlocked(level, entityID); break;
                    case PathfinderSystem::NoticeKind::STUCK: EventSystem::FirePathfinderStuck(level, entityID); break;
                    case PathfinderSystem::NoticeKind::STARTED_MOVING: EventSystem::FirePathfinderStartedMoving(level, entityID); break;
                    case PathfinderSystem::NoticeKind::STOPPED_MOVING: EventSystem::FirePathfinderStoppedMoving(level, entityID); break;
                }
            });
        }

        {
            // After scripts, events and sector moves: stains follow this frame's
            // doors, and what was emitted this frame already moves.
            ZoneScopedN("Particles");
            ProfileZone("particles");
            ParticleSystem::Update(level, GameTime::deltaTime);
        }

        // Only here, so the sky spins while the game runs and never in the editor.
        level.sky.spin = std::fmod(level.sky.spin + level.sky.rotationSpeed * GameTime::deltaTime, 360.0f);

        // Looked up every frame, so ticking another controller switches to it.
        ComponentPlayerController *activeController = GetActivePlayerController(level);
        const ID activeControllerID = activeController != nullptr ? activeController->ownerID : INVALID_ENTITY_ID;

        if (activeControllerID != previousControllerID) {
            if (ComponentRigidbody *released = level.rigidbodies.Get(previousControllerID)) {
                released->velocity.x = 0.0f;
                released->velocity.z = 0.0f;
            }

            // A view effect frozen half way would show when control returns.
            for (ComponentPlayerController& controller : level.playerControllers.components)
                if (controller.ownerID == previousControllerID) {
                    controller.viewEffects = {};
                    PlayerControllerSystem::ReleaseAnimation(level, controller);
                }

            previousControllerID = activeControllerID;
        }

        // A disabled player takes no input; its velocity is kept for when it's back.
        if (activeController != nullptr && activeController->ownerEnabled) {
            ProfileZone("player");
            const ID ownerID = activeController->ownerID;

            ComponentTransform *playerTransform = level.transforms.Get(ownerID);
            ComponentRigidbody *playerRigidbody = level.rigidbodies.Get(ownerID);
            const ComponentCamera *activeCamera = GetActiveCamera(level);
            // The player's own camera, on it or on its camera entity.
            ComponentCamera *ownCamera = PlayerCamera::CameraOf(level, *activeController);

            if (playerRigidbody == nullptr || (ownCamera == nullptr && activeCamera == nullptr)) [[unlikely]] {
                if (reportedControllerID != ownerID) {
                    spdlog::error(
                        "Player controller entity {} skipped: it needs a rigidbody and a camera (its own or an active one)",
                        ownerID
                    );
                    reportedControllerID = ownerID;
                }
            }
            else {
                PlayerControllerSystem::UpdateCrouch(level, *activeController, GameTime::deltaTime);

                PlayerControllerSystem::Update(
                    *activeController,
                    *playerTransform,
                    ownCamera,
                    activeCamera,
                    *playerRigidbody,
                    level.sectors
                );

                const bool used = activeController->useKey != SDL_SCANCODE_UNKNOWN && InputManager::GetKeyDown(activeController->useKey);
                PlayerControllerSystem::UpdateAnimation(level, *activeController, *playerRigidbody, used);

                // Use: a typed ray from the eye along the view. Entities need
                // a collider to be hit.
                const ComponentCamera* viewCamera = ownCamera != nullptr && ownCamera->isActive ? ownCamera : activeCamera;
                if (viewCamera != nullptr && used) {
                    const Vector3 head = playerTransform->position + Vector3{0.0f, activeController->EyeHeight(), 0.0f};
                    const Vector3 aim = CameraSystem::GetCameraForwardEngineSpace(viewCamera->yaw, viewCamera->pitch);
                    Vector3 eye = head;

                    // A camera behind the player: the reach starts at the
                    // player, on the line the middle of the screen shows.
                    if (viewCamera == ownCamera && (ownCamera->ownerID != ownerID || activeController->IsThirdPerson())) {
                        eye = PlayerCamera::EyePosition(level, *ownCamera);
                        eye += aim * std::max(Vector3Math::Dot(head - eye, aim), 0.0f);
                    }

                    RayTagFilter filter;
                    filter.triggerReceivers = activeController->useRayType;
                    GameFunctions::Raycast(level, eye, aim, activeController->useReach, ownerID, true, activeController->useRayType, filter);
                }
            }
        }

        {
            //todo TILKY_TODO
            // sort entities where sphere colliders are in the beggining of the vector to optimize for branch prediction
            ZoneScopedN("Physics");
            ProfileZone("physics");
            // More steps only on frames where something moves fast for
            // its size; one is enough otherwise.
            const int substeps = PhysicsSystem::SubstepCount(level, GameTime::deltaTime, level.worldSettings.maxPhysicsSubsteps);
            const float subDeltaTime = GameTime::deltaTime / static_cast<float>(substeps);

            frameContacts.Clear();

            // Gateways move whatever went into them once physics has had its
            // say about where it ended up.
            thread_local std::vector<Gateways::Opening> gatewayOpenings;
            thread_local std::vector<Vector3> stepStarts;
            if (Gateways::AnyLinked(level)) Gateways::Collect(level, gatewayOpenings);
            else gatewayOpenings.clear();

            for (int i = 0; i < substeps; i++) {
                if (!gatewayOpenings.empty()) {
                    stepStarts.resize(level.rigidbodies.components.size());
                    for (size_t index = 0; index < level.rigidbodies.components.size(); ++index)
                        stepStarts[index] = level.transforms.Get(level.rigidbodies.components[index].ownerID)->position;
                }

                for (ComponentRigidbody &r: level.rigidbodies.components) {
                    // A disabled entity's body is frozen, its velocity kept.
                    if (!r.ownerEnabled) continue;

                    // Only an entity's first rigidbody simulates; the others are inert.
                    if (level.rigidbodies.Get(r.ownerID) != &r) continue;

                    ComponentTransform *transform = level.transforms.Get(r.ownerID);

                    // Only a collider can ground a body, so one without
                    // a collider falls through everything.
                    if (transform->sectorIndex != -1) [[unlikely]]
                        if (!r.isGrounded)
                            r.ApplyGravity(level.worldSettings.gravity, subDeltaTime);

                    // Apply Rb's base friction
                    r.ApplyFriction(0, subDeltaTime);
                    r.ApplyAirResistance(0, subDeltaTime);

                    if (!r.velocity.IsZero()) transform->AddPosition(r.velocity * subDeltaTime);
                }
                {
                    ProfileZone("collision");
                    PhysicsSystem::Run(level, frameContacts, subDeltaTime);
                }

                if (!gatewayOpenings.empty()) {
                    for (size_t index = 0; index < level.rigidbodies.components.size(); ++index) {
                        ComponentRigidbody& r = level.rigidbodies.components[index];
                        if (!r.ownerEnabled || level.rigidbodies.Get(r.ownerID) != &r) continue;

                        PassThroughGateways(level, gatewayOpenings, *level.transforms.Get(r.ownerID), r, stepStarts[index]);
                    }
                }
            }

            PathfinderSystem::AfterPhysics(level);

        } // Zone Physics

        {
            ZoneScopedN("Transform setup");
            ProfileZone("entities");

            // Children follow their parents: after scripts, the Pathfinder
            // and physics have moved them this frame, and before Height
            // Mode, which then puts a Floor/Ceiling child back on its floor
            // or ceiling (it follows only sideways).
            level.UpdateEntityParenting(false);

            for (ComponentTransform &transform: level.transforms.components) {
                Entity *owner = level.GetEntity(transform.ownerID);

                if (!owner) [[unlikely]] {
                    spdlog::error("Transform owner {} does not exist", transform.ownerID);
                    continue;
                }

                // Height Mode: every frame, moved or not, so it rides lifts
                // and doors. After scripts, the Pathfinder and physics, so
                // nothing later this frame sees it off its floor/ceiling.
                if (level.IsEntityActive(*owner)) MapQueries::ApplyHeightMode(level, transform);

                if (!transform.isDirty) continue;

                // Every moved entity updates its sector, not only physics
                // bodies: a script moving a plain entity has to show up in
                // Sector:ContainsEntity and OnEntityEnter too.
                [[maybe_unused]] const int oldSectorIndex = transform.sectorIndex;
                transform.UpdateObjectSectorAndFloor(level.sectors);

                // Step-down snap disabled to match Doom: a body walking off
                // onto a lower sector falls with gravity instead of being
                // teleported down onto the floor.
#if 0
                const int newSectorIndex = transform.sectorIndex;

                // Step-down below is for physics bodies only, and needs a
                // sector on both sides (-1 means outside the map).
                if (level.rigidbodies.Get(transform.ownerID) == nullptr) continue;
                if (oldSectorIndex < 0 || newSectorIndex < 0) continue;

                // UpdateObjectSectorAndFloor() shouldn't change the transform position
                // Doing this is technically slower but it is cleaner
                if (oldSectorIndex != newSectorIndex) {
                    // Measured from the base collider's bottom: the collider
                    // is what stands on the floor.
                    const ComponentCollider* collider = PhysicsSystem::FindBaseCollider(level, transform.ownerID);

                    if (collider == nullptr) continue;

                    const Vector3 colliderBottom = collider->Base(transform);

                    // Sampled under the collider: a sloped floor's height is
                    // only its height at the sector's edge.
                    const Vector2 point = {colliderBottom.x, colliderBottom.z};

                    const Sector& oldSector = level.sectors[oldSectorIndex];
                    const Sector& newSector = level.sectors[newSectorIndex];

                    const float oldHeight =
                        MapQueries::SurfaceHeightAt(oldSector, oldSector.floors[0].floor, point);

                    const float newHeight =
                        MapQueries::SurfaceHeightAt(newSector, newSector.floors[0].floor, point);

                    // Upward stepping and camera smoothing are already detected
                    // from the physical Y change in the renderer.
                    if (newHeight >= oldHeight) continue;

                    const float distanceToStep = colliderBottom.y - newHeight;

                    const bool canStepDown = collider->stepSize > 0.0f &&
                        distanceToStep > Constants::Epsilon &&
                        distanceToStep <= collider->stepSize + Constants::Epsilon;

                    if (!canStepDown) continue;

                    transform.AddPosition({
                        0.0f,
                        -distanceToStep,
                        0.0f
                    });

                    transform.relativeHeight = 0.0f;

                    if (ComponentRigidbody* rigidbody = level.rigidbodies.Get(transform.ownerID))
                        rigidbody->steppedThisFrame -= distanceToStep;
                }
#endif
            }
        }

        {
            // After every step of the frame, physics' and the step-down above.
            ZoneScopedN("Step Smoothing");
            ProfileZone("player");
            UpdateStepSmoothing(level, GameTime::deltaTime);
            PlayerCamera::UpdateReach(level, GameTime::deltaTime);

            // After it, so the camera entity and what is on it are where this
            // frame is drawn from, and before events see where things are.
            PlayerCamera::Place(level);
        }

        {
            // After every position and sector change of the frame.
            ZoneScopedN("Sector Occupancy Events");
            ProfileZone("scripts");
            scriptingSystem.DispatchSectorOccupancyEvents(level);
            scriptingSystem.DispatchSectorChangeEvents(level);
        }

        {
            ZoneScopedN("Contact Events");
            ProfileZone("scripts");
            scriptingSystem.DispatchContactEvents(level, frameContacts);
        }

        {
            // After every position and sector change, and before destroys
            // are flushed so a DESTROY dispatch is applied this frame.
            ZoneScopedN("Map Events");
            ProfileZone("events");
            EventSystem::Update(level, frameContacts);

            // Those can teleport the player or change its view.
            PlayerCamera::Place(level);
        }

        ProfileZone("entities");

        for (ComponentTransform &transform: level.transforms.components) transform.isDirty = false;

        // Runs last, after every system above has finished reading this
        // frame's entities/components - see FlushPendingDestroys's
        // declaration comment for why Entity:Destroy() is deferred this
        // far rather than applied inside scriptingSystem.Update() itself.
        scriptingSystem.FlushPendingDestroys(level);
    }

    void Shutdown(Level &level) {
        EventSystem::Stop();
        scriptingSystem.Shutdown();
        // The runtime editor draws what's left, and it isn't running to clear it.
        ParticleSystem::Stop();
        scriptingInitialized = false;
        reportedControllerID = INVALID_ENTITY_ID;
        previousControllerID = INVALID_ENTITY_ID;
        requestedLevel.reset();
        quitRequested = false;
    }

    void StopLevel(Level &level, const std::unordered_set<ID>& keepEntities) {
        EventSystem::Stop();
        scriptingSystem.StopExcept(level, keepEntities);
        // After OnDestroy, which can still emit. Here and not only in the next
        // level's start, which returns early for a level with no camera.
        ParticleSystem::Stop();
        reportedControllerID = INVALID_ENTITY_ID;
        previousControllerID = INVALID_ENTITY_ID;
    }

    void RequestLevelLoad(const std::string &levelName) {
        requestedLevel = levelName;
    }

    std::optional<std::string> TakeRequestedLevel() {
        return std::exchange(requestedLevel, std::nullopt);
    }

    void RequestQuit() {
        quitRequested = true;
    }

    bool QuitRequested() {
        return quitRequested;
    }

    void PauseGame() {
        GameTime::SetTimeScale(0.0f);
        InputManager::SetCursorLockMode(InputManager::CursorLockMode::None);
        InputManager::SetCursorVisible(true);
    }

    void ResumeGame(const Level& level) {
        GameTime::SetTimeScale(1.0f);
        InputManager::SetCursorLockMode(level.worldSettings.lockCursorOnStart
            ? InputManager::CursorLockMode::Locked : InputManager::CursorLockMode::None);
        InputManager::SetCursorVisible(!level.worldSettings.hideCursorOnStart);
    }
}
