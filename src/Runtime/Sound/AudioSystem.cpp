//
// Created by berke on 5/14/2026.
//

#include "Headers/Runtime/Sound/AudioSystem.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

#include "Headers/Map/Gateways.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/Types.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"

namespace {
    // Sounds through gateways. The listener is only ever in one place, so a
    // sound on the far side of a gateway plays where it would be if the
    // gateway weren't there: Gateways::SoundPath::Apply of its real position,
    // over whichever way (straight, or through a chain of gateways up to the
    // view depth) is shortest.
    struct GatewaySound {
        std::vector<Gateways::Opening> openings;
        std::vector<Gateways::SoundPath> paths; // rebuilt every Update
        Vector3 listener;
        bool hasListener = false;

        // The way each source was last heard (a path's key; 0: straight).
        std::unordered_map<std::string, uint64_t> chosen;

        // Positioned one-shot sources (PlaceOneShot): where they really are,
        // and where they were last put.
        struct OneShot {
            Vector3 position;
            Vector3 placed;
        };
        std::unordered_map<std::string, OneShot> oneShots;
    };

    GatewaySound gatewaySound;

    // A shallow cap: a hall of mirrored gateways can't make thousands.
    constexpr size_t MAX_SOUND_PATHS = 512;

    // Another way must be this much shorter to take over, so a sound about
    // as far either way doesn't jump between them every frame.
    constexpr float SWITCH_RATIO = 0.9f;

    float Distance(const Vector3& a, const Vector3& b) {
        const Vector3 d = a - b;
        return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    }

    void RebuildSoundPaths(const Level& level) {
        GatewaySound& state = gatewaySound;
        state.paths.clear();
        if (!state.hasListener || !Gateways::AnyLinked(level)) return;

        Gateways::Collect(level, state.openings);
        const int depth = std::clamp(level.rendererSettings.gatewayDepth, 0, MAX_GATEWAY_DEPTH);
        Gateways::CollectSoundPaths(state.openings, state.listener, depth, MAX_SOUND_PATHS, state.paths);
    }

    // The way the source called `name` at `world` is heard: nullptr when
    // straight, else the gateway path. Remembered for next time.
    const Gateways::SoundPath* ChoosePath(const std::string& name, const Vector3& world) {
        GatewaySound& state = gatewaySound;
        const auto previous = state.chosen.find(name);

        if (state.paths.empty()) {
            if (previous != state.chosen.end()) state.chosen.erase(previous);
            return nullptr;
        }

        // A new source has no way to keep: it takes the shortest at once.
        const bool heardBefore = previous != state.chosen.end();
        const uint64_t previousKey = heardBefore ? previous->second : 0;

        float bestDistance = Distance(world, state.listener);
        const Gateways::SoundPath* best = nullptr;

        float previousDistance = heardBefore && previousKey == 0 ? bestDistance : -1.0f;
        const Gateways::SoundPath* previousPath = nullptr;

        for (const Gateways::SoundPath& path : state.paths) {
            if (!path.Reaches(world)) continue;

            const float distance = Distance(path.Apply(world), state.listener);
            if (path.key == previousKey) {
                previousPath = &path;
                previousDistance = distance;
            }
            if (distance < bestDistance) {
                bestDistance = distance;
                best = &path;
            }
        }

        // The way it was heard last still works and isn't much longer.
        if (previousDistance >= 0.0f && bestDistance >= previousDistance * SWITCH_RATIO) best = previousPath;

        state.chosen[name] = best != nullptr ? best->key : 0;
        return best;
    }

    // One OpenAL source per component: an entity can have several.
    std::string MakeAudioSourceName(const ComponentAudioSource& audio) {
        return "entity_" + std::to_string(audio.ownerID) + "_audio_" + std::to_string(audio.instanceID);
    }

    // Puts the source on its entity (plus its offset), facing the rotation's local +Z, and
    // pushes the component's settings to OpenAL - only the ones that changed
    // since the last send (see ComponentAudioSource::applied).
    void ApplySourceSettings(const Level& level, const ComponentAudioSource& audio) {
        ComponentAudioSource::AppliedSettings& applied = audio.applied;
        const bool sendAll = !applied.valid;

        const auto send = [&](const auto value, auto& last, void (*setter)(const std::string&, decltype(value))) {
            if (!sendAll && value == last) return;
            setter(audio.name, value);
            last = value;
        };

        const ComponentTransform* transform = level.transforms.Get(audio.ownerID);
        Vector3 position = transform->LocalToWorld(audio.offset);
        Vector3 direction = QuaternionMath::Rotate(transform->rotation, QuaternionMath::LocalForward());

        // Heard through a gateway: where it would be without it.
        if (const Gateways::SoundPath* path = ChoosePath(audio.name, position)) {
            position = path->Apply(position);
            direction = path->ApplyDirection(direction);
        }

        send(position, applied.position, &SoundManager::SetSourcePosition);
        send(direction, applied.direction, &SoundManager::SetSourceDirection);

        send(audio.pitch, applied.pitch, &SoundManager::SetSourcePitch);
        send(audio.gain, applied.gain, &SoundManager::SetSourceGain);
        send(audio.looping, applied.looping, &SoundManager::SetSourceLooping);
        send(audio.referenceDistance, applied.referenceDistance, &SoundManager::SetSourceReferenceDistance);
        send(audio.maxDistance, applied.maxDistance, &SoundManager::SetSourceMaxDistance);
        send(audio.rollOffFactor, applied.rollOffFactor, &SoundManager::SetSourceRollOffFactor);
        send(audio.innerConeAngle, applied.innerConeAngle, &SoundManager::SetSourceInnerConeAngle);
        send(audio.outerConeAngle, applied.outerConeAngle, &SoundManager::SetSourceOuterConeAngle);
        send(audio.outerGain, applied.outerGain, &SoundManager::SetSourceOuterGain);

        applied.valid = true;
    }

    // The listener hears from the active camera: its entity's position (at
    // eye height when that entity is the active player), facing where it
    // looks. With no active camera the listener stays where it was.
    void UpdateListener(const Level& level) {
        const ComponentCamera* camera = nullptr;

        for (const ComponentCamera& candidate : level.cameras.components) {
            if (!candidate.isActive) continue;
            camera = &candidate;
            break;
        }

        if (camera == nullptr) return;

        const ComponentTransform* transform = level.transforms.Get(camera->ownerID);
        Vector3 position = transform->position;

        const ComponentPlayerController* controller = level.playerControllers.Get(camera->ownerID);
        if (controller != nullptr && controller->isActive) position.y += controller->EyeHeight();

        const ComponentRigidbody* rigidbody = level.rigidbodies.Get(camera->ownerID);

        gatewaySound.listener = position;
        gatewaySound.hasListener = true;

        SoundManager::SetListenerPosition(position);
        SoundManager::SetListenerOrientation(CameraSystem::GetCameraForwardEngineSpace(camera->yaw, camera->pitch));
        SoundManager::SetListenerVelocity(rigidbody != nullptr ? rigidbody->velocity : Vector3{0.0f, 0.0f, 0.0f});
    }
}

namespace AudioSystem {
    void Start(Level& level) {
        gatewaySound.hasListener = false;
        UpdateListener(level);
        RebuildSoundPaths(level);

        // One with a sound source already has it: an entity a level switch
        // carried keeps playing (LevelTransfer).
        for (ComponentAudioSource& audio : level.audioSources.components)
            if (audio.name.empty()) StartSource(level, audio);

        spdlog::info("Audio system started");
    }

    void StartSource(Level& level, ComponentAudioSource& audio) {
        if (audio.ownerID == static_cast<ID>(-1)) {
            spdlog::error("Audio source has no valid owner");
            return;
        }

        audio.name = MakeAudioSourceName(audio);

        if (!SoundManager::CreateSource(audio.name)) {
            spdlog::error("Failed to create audio source: {}", audio.name);
            return;
        }

        audio.applied.valid = false;

        ApplySourceSettings(level, audio);

        if (audio.playOnStart && !audio.soundFileName.empty()) {
            SoundManager::PlaySoundOnSourceIfNotPlaying(audio.name, audio.soundFileName);

            // On a disabled entity it starts paused, and plays once it's enabled.
            if (!audio.ownerEnabled) {
                SoundManager::PauseSource(audio.name);
                audio.pausedByOwner = true;
            }
        }
    }

    void DestroySource(ComponentAudioSource& audio) {
        if (audio.name.empty()) return;

        gatewaySound.chosen.erase(audio.name);
        SoundManager::DestroySource(audio.name);
        audio.name.clear();
    }

    void Update(Level& level) {
        UpdateListener(level);
        RebuildSoundPaths(level);

        for (ComponentAudioSource& audio : level.audioSources.components) {
            if (audio.ownerID == static_cast<ID>(-1)) {
                spdlog::error("Audio source has no valid owner");
                continue;
            }

            // A component added without StartSource() (an entity copy, for
            // example) gets its OpenAL source here.
            if (audio.name.empty()) {
                audio.name = MakeAudioSourceName(audio);
                if (!SoundManager::CreateSource(audio.name)) continue;
                audio.applied.valid = false;
            }

            // A disabled entity's sounds pause, and pick up where they were
            // once it's enabled again.
            if (!audio.ownerEnabled) {
                if (!audio.pausedByOwner) {
                    SoundManager::PauseSource(audio.name);
                    audio.pausedByOwner = true;
                }
                continue;
            }

            if (audio.pausedByOwner) {
                SoundManager::ResumeSource(audio.name);
                audio.pausedByOwner = false;
            }

            ApplySourceSettings(level, audio);

            if (audio.looping && !audio.isHeld && !audio.soundFileName.empty()) SoundManager::PlaySoundOnSourceIfNotPlaying(audio.name, audio.soundFileName);
        }

        // One-shots move with the listener too: through a gateway now, or
        // not any more.
        for (auto& [name, oneShot] : gatewaySound.oneShots) {
            const Gateways::SoundPath* path = ChoosePath(name, oneShot.position);
            const Vector3 placed = path != nullptr ? path->Apply(oneShot.position) : oneShot.position;
            if (placed == oneShot.placed) continue;

            SoundManager::SetSourcePosition(name, placed);
            oneShot.placed = placed;
        }
    }

    void Shutdown(Level& level) {
        for (ComponentAudioSource& audio : level.audioSources.components) DestroySource(audio);

        gatewaySound.paths.clear();
        gatewaySound.openings.clear();
        gatewaySound.chosen.clear();
        gatewaySound.hasListener = false;
    }

    void PlaceOneShot(const std::string& sourceName, const Vector3& position) {
        const Gateways::SoundPath* path = ChoosePath(sourceName, position);
        const Vector3 placed = path != nullptr ? path->Apply(position) : position;

        gatewaySound.oneShots[sourceName] = {position, placed};
        SoundManager::SetSourcePosition(sourceName, placed);
    }

    void ForgetOneShot(const std::string& sourceName) {
        gatewaySound.oneShots.erase(sourceName);
        gatewaySound.chosen.erase(sourceName);
    }

    void ApplyListenerSettings(const Level& level) {
        const ListenerSettings& settings = level.listenerSettings;

        SoundManager::SetListenerGain(settings.masterGain);
        SoundManager::SetListenerDopplerFactor(settings.dopplerFactor);
        SoundManager::SetListenerSpeedOfSound(settings.speedOfSound);
        SoundManager::SetListenerDistanceModel(settings.distanceModel);
    }
}