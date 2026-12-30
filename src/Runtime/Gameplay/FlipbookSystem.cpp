//
// Created by berke on 10/9/2026.
//

#include "Headers/Runtime/Gameplay/FlipbookSystem.hpp"

#include <algorithm>
#include <set>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "Headers/Objects/FlipbookAsset.hpp"

namespace {
    // A frame event (or a finish) waiting to be fired once every flipbook has advanced.
    // Fired afterwards rather than mid-loop: a handler can add components,
    // which would move the flipbook being advanced out from under the loop.
    struct PendingFlipbookEvent {
        ID entityID;
        std::string functionName;
        std::string frameName;
        std::vector<FlipbookFrameCall> calls;

        // Set: not a frame, this Flipbook finished `finishedEntryID`.
        ComponentInstanceID finishedID = INVALID_COMPONENT_INSTANCE_ID;
        std::uint32_t finishedEntryID = 0;
    };

    // (entity, function) pairs already reported as missing, so a typo is
    // logged once rather than on every loop of the animation.
    std::set<std::pair<ID, std::string>> reportedMissingEvents;

    // Never more frame steps than this in one update. Only matters for a
    // tiny frame duration after a long stall; the rest of the time is dropped.
    constexpr int MAX_FLIPBOOK_STEPS_PER_UPDATE = 256;

    void RewindFlipbook(ComponentFlipbook& flipbook) {
        flipbook.currentFrame = 0;
        flipbook.frameTime = 0.0f;
        flipbook.pingPongDirection = 1;
        flipbook.applyPending = true;
    }

    void QueueFrameEvent(std::vector<PendingFlipbookEvent>& events, const ComponentFlipbook& flipbook,
                         const FlipbookAsset& asset) {
        const FlipbookFrame& frame = asset.frames[flipbook.currentFrame];
        if (frame.eventFunction.empty() && frame.calls.empty()) return;

        events.push_back({flipbook.ownerID, frame.eventFunction, frame.name, frame.calls});
    }

    std::vector<PendingFlipbookEvent> pendingFlipbookEvents;

    FlipbookLoopMode EffectiveLoopMode(const FlipbookEntry* entry, const FlipbookAsset& asset) {
        return entry == nullptr || entry->loopMode == FLIPBOOK_LOOP_SAME_AS_FILE
                   ? asset.loopMode
                   : static_cast<FlipbookLoopMode>(entry->loopMode);
    }

    bool PlaysOnStart(const ComponentFlipbook& flipbook, const FlipbookAsset& asset) {
        if (flipbook.playOnStart == FlipbookPlayOnStart::SAME_AS_FILE) return asset.playOnStart;
        return flipbook.playOnStart == FlipbookPlayOnStart::YES;
    }

    // Shows `fileName` from its first frame, as list row `entryID` (0 = none).
    void SwitchTo(ComponentFlipbook& flipbook, const std::uint32_t entryID, const std::string& fileName) {
        flipbook.currentEntryID = entryID;
        flipbook.flipbookFileName = fileName;
        RewindFlipbook(flipbook);
    }

    void PlayFromStart(ComponentFlipbook& flipbook) {
        RewindFlipbook(flipbook);
        flipbook.playing = true;
        flipbook.eventPending = true;
    }

    // Puts a list on its starting row. Without a list, the file stays.
    void SwitchToStartEntry(ComponentFlipbook& flipbook) {
        if (const FlipbookEntry* entry = FlipbookSystem::StartEntry(flipbook)) SwitchTo(flipbook, entry->id, entry->fileName);
    }

    // Playback was told what to do: its choice wins over Play On Start.
    // Before its first update, "the current one" is the one it starts with.
    void TakeControl(ComponentFlipbook& flipbook) {
        if (!flipbook.started) SwitchToStartEntry(flipbook);
        flipbook.started = flipbook.controlled = true;
    }
}

namespace FlipbookSystem {
    bool DrivesUISprite(const Level& level, const ComponentFlipbook& flipbook) {
        return level.ui_transforms.Has(flipbook.ownerID);
    }

    ComponentUISprite* FindDrivenUISprite(Level& level, const ComponentFlipbook& flipbook) {
        if (flipbook.spriteInstanceID != INVALID_COMPONENT_INSTANCE_ID) {
            ComponentUISprite* chosen = level.ui_sprites.GetInstance(flipbook.spriteInstanceID);
            if (chosen != nullptr && chosen->ownerID == flipbook.ownerID) return chosen;
        }

        return level.ui_sprites.Get(flipbook.ownerID);
    }

    ComponentSprite* FindDrivenSprite(Level& level, const ComponentFlipbook& flipbook) {
        if (flipbook.spriteInstanceID != INVALID_COMPONENT_INSTANCE_ID) {
            ComponentSprite* chosen = level.sprites.GetInstance(flipbook.spriteInstanceID);
            if (chosen != nullptr && chosen->ownerID == flipbook.ownerID) return chosen;
        }

        return level.sprites.Get(flipbook.ownerID);
    }

    const FlipbookEntry* FindEntry(const ComponentFlipbook& flipbook, const std::uint32_t entryID) {
        if (entryID == 0) return nullptr;
        const auto it = std::ranges::find(flipbook.flipbooks, entryID, &FlipbookEntry::id);
        return it == flipbook.flipbooks.end() ? nullptr : &*it;
    }

    const FlipbookEntry* FindEntryByName(const ComponentFlipbook& flipbook, const std::string_view name) {
        const auto it = std::ranges::find(flipbook.flipbooks, name, &FlipbookEntry::name);
        return it == flipbook.flipbooks.end() ? nullptr : &*it;
    }

    const FlipbookEntry* FindEntryByFile(const ComponentFlipbook& flipbook, const std::string_view fileName) {
        if (fileName.empty()) return nullptr;
        const auto it = std::ranges::find(flipbook.flipbooks, fileName, &FlipbookEntry::fileName);
        return it == flipbook.flipbooks.end() ? nullptr : &*it;
    }

    const FlipbookEntry* StartEntry(const ComponentFlipbook& flipbook) {
        if (const FlipbookEntry* entry = FindEntry(flipbook, flipbook.startWith)) return entry;
        return flipbook.flipbooks.empty() ? nullptr : &flipbook.flipbooks.front();
    }

    const FlipbookEntry* CurrentEntry(const ComponentFlipbook& flipbook) {
        return FindEntry(flipbook, flipbook.currentEntryID);
    }

    std::string NameOfFile(const std::string& fileName) {
        const std::size_t slash = fileName.find_last_of("/\\");
        const std::string name = slash == std::string::npos ? fileName : fileName.substr(slash + 1);
        return name.substr(0, name.find_last_of('.'));
    }

    std::string CurrentName(const ComponentFlipbook& flipbook) {
        if (const FlipbookEntry* entry = CurrentEntry(flipbook)) return entry->name;
        return NameOfFile(flipbook.flipbookFileName);
    }

    bool PlaysOnce(const ComponentFlipbook& flipbook) {
        const FlipbookAsset* asset = FlipbookLibrary::Get(flipbook.flipbookFileName);
        return asset != nullptr && !asset->frames.empty() && EffectiveLoopMode(CurrentEntry(flipbook), *asset) == FlipbookLoopMode::Once;
    }

    bool IsBlocked(const ComponentFlipbook& flipbook, const FlipbookEntry& entry) {
        if (!flipbook.usePriority || !flipbook.playing) return false;

        const FlipbookEntry* current = CurrentEntry(flipbook);
        if (current == nullptr || current->id == entry.id) return false;

        // Only something that ends by itself holds others off: a looping walk
        // above idle would never let idle back in.
        const FlipbookAsset* asset = FlipbookLibrary::Get(current->fileName);
        if (asset == nullptr || asset->frames.empty() || EffectiveLoopMode(current, *asset) != FlipbookLoopMode::Once) return false;

        for (const FlipbookEntry& row : flipbook.flipbooks) {
            if (row.id == entry.id) return false; // above the current one
            if (row.id == current->id) return true;
        }
        return false;
    }

    bool IsFileBlocked(const ComponentFlipbook& flipbook, const std::string& fileName) {
        const FlipbookEntry* entry = FindEntryByFile(flipbook, fileName);
        return entry != nullptr && IsBlocked(flipbook, *entry);
    }

    void Start(Level& level) {
        reportedMissingEvents.clear();

        // Reload from disk, so files changed outside the editor (or missing
        // last time) are picked up.
        FlipbookLibrary::Clear();

        for (ComponentFlipbook& flipbook : level.flipbooks.components) {
            if (flipbook.controlled) continue; // a script's Start already decided
            if (!flipbook.started) SwitchToStartEntry(flipbook);
            RewindFlipbook(flipbook);
            flipbook.playing = false;
            flipbook.eventPending = false;
            flipbook.started = true;

            const FlipbookAsset* asset = FlipbookLibrary::Get(flipbook.flipbookFileName);
            if (asset == nullptr || !PlaysOnStart(flipbook, *asset)) continue;

            flipbook.playing = true;
            flipbook.eventPending = true;
        }
    }

    void Update(Level& level, const float deltaTime, const EventDispatcher& dispatch, const Notices& notices) {
        pendingFlipbookEvents.clear();

        for (ComponentFlipbook& flipbook : level.flipbooks.components) {
            // Paused while its entity is disabled; carries on from the same frame.
            if (!flipbook.ownerEnabled) continue;

            // Spawned during play (a prefab, a copy): Start With and Play On
            // Start apply now, as they did for the level's own flipbooks when
            // the level started.
            const bool startsNow = !flipbook.started;
            if (startsNow) SwitchToStartEntry(flipbook);

            const FlipbookAsset* asset = FlipbookLibrary::Get(flipbook.flipbookFileName);
            if (asset == nullptr || asset->frames.empty()) continue;

            if (startsNow) {
                flipbook.started = true;
                if (PlaysOnStart(flipbook, *asset)) PlayFromStart(flipbook);
            }

            const FlipbookEntry* entry = CurrentEntry(flipbook);
            const int frameCount = static_cast<int>(asset->frames.size());

            // The file can change under a running flipbook (switched from Lua,
            // or saved shorter in the editor).
            if (flipbook.currentFrame < 0 || flipbook.currentFrame >= frameCount) RewindFlipbook(flipbook);

            if (flipbook.eventPending) {
                flipbook.eventPending = false;
                QueueFrameEvent(pendingFlipbookEvents, flipbook, *asset);
            }

            if (const float speed = flipbook.speed * (entry != nullptr ? entry->speed : 1.0f); flipbook.playing && speed > 0.0f) {
                flipbook.frameTime += deltaTime * speed;

                for (int steps = 0; flipbook.frameTime >= asset->FrameDuration(flipbook.currentFrame); ++steps) {
                    if (steps >= MAX_FLIPBOOK_STEPS_PER_UPDATE) {
                        flipbook.frameTime = 0.0f;
                        break;
                    }

                    flipbook.frameTime -= asset->FrameDuration(flipbook.currentFrame);

                    if (!asset->StepFrame(flipbook.currentFrame, flipbook.pingPongDirection, EffectiveLoopMode(entry, *asset))) {
                        pendingFlipbookEvents.push_back({
                            .entityID = flipbook.ownerID,
                            .finishedID = flipbook.instanceID,
                            .finishedEntryID = entry != nullptr ? entry->id : 0
                        });

                        // Finished: on to its Then Play row, if that can be shown.
                        const FlipbookEntry* next = entry != nullptr ? FindEntry(flipbook, entry->thenPlay) : nullptr;
                        const FlipbookAsset* nextAsset = next != nullptr ? FlipbookLibrary::Get(next->fileName) : nullptr;

                        if (nextAsset == nullptr || nextAsset->frames.empty()) {
                            flipbook.playing = false;
                            flipbook.frameTime = 0.0f;
                            break;
                        }

                        const float left = flipbook.frameTime;
                        SwitchTo(flipbook, next->id, next->fileName);
                        flipbook.frameTime = left;
                        entry = next;
                        asset = nextAsset;
                    }

                    flipbook.applyPending = true;

                    // Every frame passed fires, not just the one landed on,
                    // so a frame skipped by a slow update still gets its event.
                    QueueFrameEvent(pendingFlipbookEvents, flipbook, *asset);
                }
            }

            if (flipbook.applyPending) {
                const FlipbookFrame& frame = asset->frames[flipbook.currentFrame];

                // A UI Sprite has one picture: the frame's first (N) slot.
                if (DrivesUISprite(level, flipbook)) {
                    if (ComponentUISprite* uiSprite = FindDrivenUISprite(level, flipbook)) uiSprite->texture = frame.textures[0];
                }
                else if (ComponentSprite* sprite = FindDrivenSprite(level, flipbook)) {
                    sprite->textureFileNames = frame.textures;
                }

                flipbook.applyPending = false;
            }
        }

        for (const PendingFlipbookEvent& event : pendingFlipbookEvents) {
            if (event.finishedID != INVALID_COMPONENT_INSTANCE_ID) {
                if (notices.finished) notices.finished(event.entityID, event.finishedID, event.finishedEntryID);
                continue;
            }

            const bool answered = event.functionName.empty() || !dispatch ||
                                  dispatch(event.entityID, event.functionName, event.frameName);

            if (!event.calls.empty() && notices.frameCalls) notices.frameCalls(event.entityID, event.calls);

            if (!answered && reportedMissingEvents.emplace(event.entityID, event.functionName).second)
                spdlog::warn(
                    "Flipbook frame '{}' on entity {} calls '{}', but none of the entity's scripts defines it",
                    event.frameName,
                    event.entityID,
                    event.functionName
                );
        }
    }

    void Play(ComponentFlipbook& flipbook, const std::string& fileName, const bool restart) {
        // Before its first update, "the current one" is the one it starts with.
        if (!flipbook.started && fileName.empty()) SwitchToStartEntry(flipbook);

        flipbook.started = flipbook.controlled = true;
        if (!fileName.empty() && fileName != flipbook.flipbookFileName) {
            const FlipbookEntry* entry = FindEntryByFile(flipbook, fileName);
            SwitchTo(flipbook, entry != nullptr ? entry->id : 0, fileName);
            PlayFromStart(flipbook);
            return;
        }

        if (restart) {
            PlayFromStart(flipbook);
            return;
        }

        if (flipbook.playing) return;

        // A Once flipbook that already finished plays again from the start.
        if (const FlipbookAsset* asset = FlipbookLibrary::Get(flipbook.flipbookFileName);
            asset != nullptr && EffectiveLoopMode(CurrentEntry(flipbook), *asset) == FlipbookLoopMode::Once &&
            flipbook.currentFrame >= static_cast<int>(asset->frames.size()) - 1)
            RewindFlipbook(flipbook);

        // From a full stop the first frame is being reached for the first
        // time, so it fires. Resuming mid-animation doesn't re-fire.
        if (flipbook.currentFrame == 0 && flipbook.frameTime == 0.0f) flipbook.eventPending = true;

        flipbook.playing = true;
    }

    bool PlayEntry(ComponentFlipbook& flipbook, const FlipbookEntry& entry, const bool restart, const bool force) {
        if (!force && IsBlocked(flipbook, entry)) return false;

        // Two rows can share a file, so the row decides, not the file.
        if (!flipbook.started || flipbook.currentEntryID != entry.id || flipbook.flipbookFileName != entry.fileName) {
            flipbook.started = flipbook.controlled = true;
            SwitchTo(flipbook, entry.id, entry.fileName);
            PlayFromStart(flipbook);
            return true;
        }

        Play(flipbook, {}, restart);
        return true;
    }

    void Pause(ComponentFlipbook& flipbook) {
        TakeControl(flipbook);
        flipbook.playing = false;
    }

    void Resume(ComponentFlipbook& flipbook) {
        TakeControl(flipbook);
        flipbook.playing = true;
    }

    void Stop(ComponentFlipbook& flipbook) {
        TakeControl(flipbook);
        flipbook.playing = false;
        flipbook.eventPending = false;
        RewindFlipbook(flipbook);
    }

    void SetFlipbookFileName(ComponentFlipbook& flipbook, const std::string& fileName) {
        if (fileName == flipbook.flipbookFileName) return;

        flipbook.started = true;
        const FlipbookEntry* entry = FindEntryByFile(flipbook, fileName);
        SwitchTo(flipbook, entry != nullptr ? entry->id : 0, fileName);
        flipbook.eventPending = false;
    }

    bool SetFrame(ComponentFlipbook& flipbook, const std::string& frameName) {
        if (!flipbook.started) SwitchToStartEntry(flipbook);

        const FlipbookAsset* asset = FlipbookLibrary::Get(flipbook.flipbookFileName);
        if (asset == nullptr) return false;

        const int index = asset->FindFrame(frameName);
        if (index == -1) return false;
        TakeControl(flipbook);

        flipbook.currentFrame = index;
        flipbook.frameTime = 0.0f;
        flipbook.applyPending = true;
        flipbook.eventPending = false;
        return true;
    }

    std::string GetFrameName(const ComponentFlipbook& flipbook) {
        const FlipbookAsset* asset = FlipbookLibrary::Get(flipbook.flipbookFileName);
        if (asset == nullptr || asset->frames.empty()) return {};

        const int index = std::clamp(flipbook.currentFrame, 0, static_cast<int>(asset->frames.size()) - 1);
        return asset->frames[index].name;
    }
}
