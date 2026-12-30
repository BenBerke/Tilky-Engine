#include "Headers/Runtime/Gameplay/ModelAnimationSystem.hpp"

#include <algorithm>
#include <set>
#include <utility>

#include <spdlog/spdlog.h>

#include "Headers/Objects/ModelAnimationAsset.hpp"
#include "Headers/Runtime/Renderer/ModelRig.hpp"

namespace {
    // A call (or a finish) waiting until every animation has advanced: a
    // handler can add components, which would move the one being advanced.
    struct PendingModelAnimationCall {
        ID entityID;
        std::string functionName;
        std::string clipName;
        std::vector<FlipbookFrameCall> calls;

        // Set: not a call, this Model Animation finished `finishedEntryID`.
        ComponentInstanceID finishedID = INVALID_COMPONENT_INSTANCE_ID;
        std::uint32_t finishedEntryID = 0;
    };

    std::vector<PendingModelAnimationCall> pendingModelAnimationCalls;

    // Already reported, so a typo is logged once rather than on every loop.
    std::set<std::pair<ID, std::string>> reportedMissingFunctions;
    std::set<std::pair<ID, std::string>> reportedMissingClips;

    // Then Play rows followed in one update, against a ring of empty clips.
    constexpr int MAX_CLIPS_PER_UPDATE = 16;

    FlipbookLoopMode EffectiveClipLoopMode(const ModelAnimationEntry* entry, const ModelClipSettings& settings) {
        return entry == nullptr || entry->loopMode == FLIPBOOK_LOOP_SAME_AS_FILE ? settings.loopMode
                                                                                 : static_cast<FlipbookLoopMode>(entry->loopMode);
    }

    void RewindClip(ComponentModelAnimation& animation) {
        animation.time = 0.0f;
        animation.direction = 1;
        animation.atStart = false;
        // Eases over from whatever the Model shows now.
        animation.blendRequested = true;
        animation.poseDirty = true;
    }

    // Shows `clip` of the current file from its start, as list row `entryID` (0 = none).
    void SwitchToClip(ComponentModelAnimation& animation, const std::uint32_t entryID, const std::string& clip) {
        animation.currentEntryID = entryID;
        animation.currentClip = clip;
        RewindClip(animation);
    }

    void SwitchToEntry(ComponentModelAnimation& animation, const ModelAnimationEntry& entry) {
        animation.animationFile = entry.animationFile;
        SwitchToClip(animation, entry.id, entry.clip);
    }

    void PlayClipFromStart(ComponentModelAnimation& animation) {
        RewindClip(animation);
        animation.playing = true;
        animation.atStart = true;
    }

    void SwitchToStartClip(ComponentModelAnimation& animation) {
        const ModelAnimationEntry* entry = ModelAnimationSystem::StartEntry(animation);
        if (entry != nullptr) SwitchToEntry(animation, *entry);
        else SwitchToClip(animation, 0, animation.clip);
        // Nothing was shown before it.
        animation.shownPose.clear();
    }

    void QueueCalls(const ComponentModelAnimation& animation, const std::string& clip, const ModelClipSettings& settings, const float length,
                    const float from, const float to) {
        std::vector<const ModelClipCall*> reached;
        for (const ModelClipCall& call : settings.calls)
            if ((!call.eventFunction.empty() || !call.calls.empty()) && ModelAnimation::Reached(call.time, length, from, to)) reached.push_back(&call);

        std::ranges::stable_sort(reached, [&](const ModelClipCall* a, const ModelClipCall* b) { return from <= to ? a->time < b->time : a->time > b->time; });
        for (const ModelClipCall* call : reached) pendingModelAnimationCalls.push_back({animation.ownerID, call->eventFunction, clip, call->calls});
    }
}

namespace ModelAnimationSystem {
    ComponentModel* FindDrivenModel(Level& level, const ComponentModelAnimation& animation) {
        if (animation.modelInstanceID != INVALID_COMPONENT_INSTANCE_ID) {
            ComponentModel* chosen = level.models.GetInstance(animation.modelInstanceID);
            if (chosen != nullptr && chosen->ownerID == animation.ownerID) return chosen;
        }
        return level.models.Get(animation.ownerID);
    }

    const ModelRig* RigOf(const std::string& animationFile) {
        const ModelAnimationAsset* asset = ModelAnimationLibrary::Get(animationFile);
        return asset != nullptr ? ModelRigs::Get(asset->model) : nullptr;
    }

    const std::string& FileOf(const ComponentModelAnimation& animation, const ModelAnimationEntry* entry) {
        return entry != nullptr ? entry->animationFile : animation.animationFile;
    }

    const ModelAnimationEntry* FindEntry(const ComponentModelAnimation& animation, const std::uint32_t entryID) {
        if (entryID == 0) return nullptr;
        const auto it = std::ranges::find(animation.clips, entryID, &ModelAnimationEntry::id);
        return it == animation.clips.end() ? nullptr : &*it;
    }

    const ModelAnimationEntry* FindEntryByName(const ComponentModelAnimation& animation, const std::string_view name) {
        const auto it = std::ranges::find(animation.clips, name, &ModelAnimationEntry::name);
        return it == animation.clips.end() ? nullptr : &*it;
    }

    const ModelAnimationEntry* FindEntryByClip(const ComponentModelAnimation& animation, const std::string_view clip) {
        if (clip.empty()) return nullptr;
        const auto it = std::ranges::find_if(animation.clips, [&](const ModelAnimationEntry& entry) {
            return entry.clip == clip && entry.animationFile == animation.animationFile;
        });
        return it == animation.clips.end() ? nullptr : &*it;
    }

    const ModelAnimationEntry* StartEntry(const ComponentModelAnimation& animation) {
        if (const ModelAnimationEntry* entry = FindEntry(animation, animation.startWith)) return entry;
        return animation.clips.empty() ? nullptr : &animation.clips.front();
    }

    const ModelAnimationEntry* CurrentEntry(const ComponentModelAnimation& animation) {
        return animation.started ? FindEntry(animation, animation.currentEntryID) : StartEntry(animation);
    }

    std::string CurrentClip(const ComponentModelAnimation& animation) {
        std::string clip = animation.currentClip;
        if (!animation.started) {
            const ModelAnimationEntry* entry = StartEntry(animation);
            clip = entry != nullptr ? entry->clip : animation.clip;
        }
        if (!clip.empty()) return clip;

        const ModelRig* rig = RigOf(FileOf(animation, CurrentEntry(animation)));
        return rig != nullptr && !rig->clips.empty() ? rig->clips.front().name : std::string{};
    }

    std::string CurrentName(const ComponentModelAnimation& animation) {
        if (const ModelAnimationEntry* entry = CurrentEntry(animation)) return entry->name;

        const std::string clip = CurrentClip(animation);
        const ModelRig* rig = RigOf(animation.animationFile);
        const int index = rig != nullptr ? rig->FindClip(clip) : -1;
        return index != -1 ? rig->clips[index].label : clip;
    }

    bool IsBlocked(const ComponentModelAnimation& animation, const ModelAnimationEntry& entry) {
        if (!animation.usePriority || !animation.playing) return false;

        const ModelAnimationEntry* current = CurrentEntry(animation);
        if (current == nullptr || current->id == entry.id) return false;

        // Only something that ends by itself holds others off.
        const ModelAnimationAsset* asset = ModelAnimationLibrary::Get(FileOf(animation, current));
        if (asset == nullptr || EffectiveClipLoopMode(current, asset->SettingsOf(CurrentClip(animation))) != FlipbookLoopMode::Once) return false;

        for (const ModelAnimationEntry& row : animation.clips) {
            if (row.id == entry.id) return false; // above the current one
            if (row.id == current->id) return true;
        }
        return false;
    }

    void Start(Level& level) {
        reportedMissingFunctions.clear();
        reportedMissingClips.clear();

        // Files changed outside the editor are picked up.
        ModelAnimationLibrary::Clear();
        ModelRigs::ForgetChanged();

        // Every model that isn't read yet, side by side: the first Update needs them.
        const auto readAhead = [](const std::string& model) {
            bool loading = false;
            ModelRigs::Find(model, loading);
        };
        for (const ComponentModelAnimation& animation : level.modelAnimations.components) {
            if (const ModelAnimationAsset* asset = ModelAnimationLibrary::Get(animation.animationFile)) readAhead(asset->model);
            for (const ModelAnimationEntry& entry : animation.clips)
                if (const ModelAnimationAsset* asset = ModelAnimationLibrary::Get(entry.animationFile)) readAhead(asset->model);
            if (const ComponentModel* model = FindDrivenModel(level, animation)) readAhead(model->fileName);
        }

        for (ComponentModelAnimation& animation : level.modelAnimations.components) {
            if (animation.controlled) continue; // a script's Start already decided
            if (!animation.started) SwitchToStartClip(animation);
            RewindClip(animation);
            animation.shownPose.clear();
            animation.started = true;
            animation.playing = animation.playOnStart;
            animation.atStart = animation.playOnStart;
        }
    }

    void Update(Level& level, const float deltaTime, const EventDispatcher& dispatch, const Notices& notices) {
        pendingModelAnimationCalls.clear();

        for (ComponentModelAnimation& animation : level.modelAnimations.components) {
            // Paused while its entity is disabled; carries on from the same moment.
            if (!animation.ownerEnabled) continue;

            // Spawned during play (a prefab, a copy).
            if (!animation.started) {
                SwitchToStartClip(animation);
                animation.started = true;
                if (animation.playOnStart) PlayClipFromStart(animation);
            }

            const ModelAnimationEntry* entry = CurrentEntry(animation);
            const ModelAnimationAsset* asset = ModelAnimationLibrary::Get(FileOf(animation, entry));
            const ModelRig* rig = asset != nullptr ? ModelRigs::Get(asset->model) : nullptr;
            if (rig == nullptr) continue;

            std::string clip = CurrentClip(animation);
            int clipIndex = rig->FindClip(clip);

            if (clipIndex == -1 && !clip.empty() && reportedMissingClips.emplace(animation.ownerID, clip).second)
                spdlog::warn("Model Animation on entity {}: '{}' has no clip called '{}'", animation.ownerID, asset->model, clip);

            if (animation.playing && clipIndex != -1) {
                float seconds = deltaTime;

                for (int played = 0; played < MAX_CLIPS_PER_UPDATE; ++played) {
                    const ModelClipSettings& settings = asset->SettingsOf(clip);
                    const float length = rig->clips[clipIndex].length;
                    const float speed = std::max(animation.speed * (entry != nullptr ? entry->speed : 1.0f) * settings.speed, 0.0f);

                    ModelClipClock clock{animation.time, animation.direction, animation.atStart};
                    float left = 0.0f;
                    const bool goesOn = ModelAnimation::Advance(clock, length, EffectiveClipLoopMode(entry, settings), seconds * speed,
                        [&](const float from, const float to) { QueueCalls(animation, clip, settings, length, from, to); }, left);

                    if (clock.time != animation.time) animation.poseDirty = true;
                    animation.time = clock.time;
                    animation.direction = clock.direction;
                    animation.atStart = clock.atStart;

                    // Frozen: an empty Once clip only finishes once it plays.
                    if (goesOn || speed <= 0.0f) break;

                    pendingModelAnimationCalls.push_back({
                        .entityID = animation.ownerID,
                        .finishedID = animation.instanceID,
                        .finishedEntryID = entry != nullptr ? entry->id : 0
                    });

                    // On to its Then Play row, if that clip is there.
                    const ModelAnimationEntry* next = entry != nullptr ? FindEntry(animation, entry->thenPlay) : nullptr;
                    const ModelAnimationAsset* nextAsset = next != nullptr ? ModelAnimationLibrary::Get(FileOf(animation, next)) : nullptr;
                    const ModelRig* nextRig = nextAsset != nullptr ? ModelRigs::Get(nextAsset->model) : nullptr;
                    const bool nextHasClips = nextRig != nullptr && !nextRig->clips.empty();
                    const std::string nextClip = !nextHasClips ? std::string{} : next->clip.empty() ? nextRig->clips.front().name : next->clip;
                    const int nextIndex = nextHasClips ? nextRig->FindClip(nextClip) : -1;
                    if (nextIndex == -1) {
                        animation.playing = false;
                        break;
                    }

                    SwitchToEntry(animation, *next);
                    animation.playing = true;
                    animation.atStart = true;
                    seconds = left / speed;
                    entry = next;
                    asset = nextAsset;
                    rig = nextRig;
                    clip = nextClip;
                    clipIndex = nextIndex;
                }
            }

            if (animation.blendRequested) {
                animation.blendRequested = false;
                animation.blendLength = animation.shownPose.empty() ? 0.0f : std::max(asset->SettingsOf(clip).blendTime, 0.0f);
                animation.blendElapsed = 0.0f;
                animation.blendFrom = animation.blendLength > 0.0f ? animation.shownPose : std::vector<ModelNodePose>{};
            }
            else if (animation.blendLength > 0.0f) animation.blendElapsed += deltaTime;

            ComponentModel* model = FindDrivenModel(level, animation);
            if (model == nullptr) continue;

            // Clips from another model's file go on this one bone by bone.
            const ModelRig* shown = rig;
            const ModelRetarget* retarget = nullptr;
            if (model->fileName != asset->model) {
                shown = ModelRigs::Get(model->fileName);
                retarget = shown != nullptr ? ModelRigs::Retarget(asset->model, model->fileName) : nullptr;
                if (retarget == nullptr || !retarget->fits) {
                    model->pose.clear();
                    animation.shownPose.clear();
                    continue;
                }
            }

            if (!animation.poseDirty && animation.blendLength <= 0.0f && model->pose.parts.size() == shown->partNodes.size()) continue;
            animation.poseDirty = false;

            std::vector<ModelNodePose> pose = rig->Sample(clipIndex, animation.time, asset->SettingsOf(clip).rootMotion == ModelRootMotion::InPlace);
            if (retarget != nullptr) pose = retarget->Apply(*rig, *shown, pose);
            if (animation.blendLength > 0.0f) {
                const float amount = animation.blendElapsed / animation.blendLength;
                pose = shown->Blend(animation.blendFrom, pose, amount * amount * (3.0f - 2.0f * std::min(amount, 1.0f)));
                if (amount >= 1.0f) {
                    animation.blendLength = 0.0f;
                    animation.blendFrom.clear();
                }
            }

            model->pose = shown->Place(pose);
            animation.shownPose = std::move(pose);
        }

        // Moved out: a handler can play a sound, load a level or start another clip.
        const std::vector<PendingModelAnimationCall> calls = std::move(pendingModelAnimationCalls);
        pendingModelAnimationCalls.clear();

        for (const PendingModelAnimationCall& call : calls) {
            if (call.finishedID != INVALID_COMPONENT_INSTANCE_ID) {
                if (notices.finished) notices.finished(call.entityID, call.finishedID, call.finishedEntryID);
                continue;
            }

            const bool answered = call.functionName.empty() || !dispatch || dispatch(call.entityID, call.functionName, call.clipName);
            if (!call.calls.empty() && notices.calls) notices.calls(call.entityID, call.calls);

            if (!answered && reportedMissingFunctions.emplace(call.entityID, call.functionName).second)
                spdlog::warn("Model animation clip '{}' on entity {} calls '{}', but none of the entity's scripts defines it",
                             call.clipName, call.entityID, call.functionName);
        }
    }

    void Play(ComponentModelAnimation& animation, const std::string& clip, const bool restart) {
        // Before its first update, "the current one" is the one it starts with.
        if (!animation.started) {
            SwitchToStartClip(animation);
            animation.started = true;
        }
        animation.controlled = true; // a script's choice wins over Play On Start

        if (!clip.empty() && clip != CurrentClip(animation)) {
            const ModelAnimationEntry* entry = FindEntryByClip(animation, clip);
            SwitchToClip(animation, entry != nullptr ? entry->id : 0, clip);
            PlayClipFromStart(animation);
            return;
        }

        if (restart) {
            PlayClipFromStart(animation);
            return;
        }

        if (animation.playing) return;

        // A Once clip that already finished plays again from the start.
        if (const ModelAnimationAsset* asset = ModelAnimationLibrary::Get(FileOf(animation, CurrentEntry(animation)));
            asset != nullptr && EffectiveClipLoopMode(CurrentEntry(animation), asset->SettingsOf(CurrentClip(animation))) == FlipbookLoopMode::Once &&
            animation.time >= ClipLength(animation)) {
            PlayClipFromStart(animation);
            return;
        }

        if (animation.time <= 0.0f) animation.atStart = true;
        animation.playing = true;
    }

    bool PlayEntry(ComponentModelAnimation& animation, const ModelAnimationEntry& entry, const bool restart, const bool force) {
        if (!force && IsBlocked(animation, entry)) return false;

        // Two rows can share a clip, so the row decides.
        if (!animation.started || animation.currentEntryID != entry.id || animation.currentClip != entry.clip) {
            if (!animation.started) animation.shownPose.clear();
            animation.started = animation.controlled = true;
            SwitchToEntry(animation, entry);
            PlayClipFromStart(animation);
            return true;
        }

        Play(animation, {}, restart);
        return true;
    }

    void Pause(ComponentModelAnimation& animation) {
        if (!animation.started) SwitchToStartClip(animation);
        animation.started = animation.controlled = true;
        animation.playing = false;
    }

    void Resume(ComponentModelAnimation& animation) {
        if (!animation.started) SwitchToStartClip(animation);
        animation.started = animation.controlled = true;
        animation.playing = true;
    }

    void Stop(ComponentModelAnimation& animation) {
        if (!animation.started) SwitchToStartClip(animation);
        animation.started = animation.controlled = true;
        animation.playing = false;
        RewindClip(animation);
    }

    void SetTime(ComponentModelAnimation& animation, const float seconds) {
        if (!animation.started) SwitchToStartClip(animation);
        animation.started = animation.controlled = true;
        animation.time = std::clamp(seconds, 0.0f, ClipLength(animation));
        animation.atStart = false;
        animation.poseDirty = true;
    }

    float ClipLength(const ComponentModelAnimation& animation) {
        const ModelRig* rig = RigOf(FileOf(animation, CurrentEntry(animation)));
        const int index = rig != nullptr ? rig->FindClip(CurrentClip(animation)) : -1;
        return index != -1 ? rig->clips[index].length : 0.0f;
    }

    void SetAnimationFile(ComponentModelAnimation& animation, const std::string& fileName) {
        if (fileName == animation.animationFile) return;

        animation.animationFile = fileName;
        animation.started = true;
        SwitchToClip(animation, 0, {});
        animation.shownPose.clear();
    }
}
