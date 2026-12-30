#ifndef TILKY_ENGINE_MODELANIMATIONSYSTEM_HPP
#define TILKY_ENGINE_MODELANIMATIONSYSTEM_HPP

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "Headers/Objects/Level.hpp"

struct FlipbookFrameCall;
struct ModelRig;

/// Plays every ComponentModelAnimation: FlipbookSystem for 3D models. Moves
/// the parts of the driven Model as the clip in its model file says, by
/// writing ComponentModel::pose. Only runs during Play and Standalone.
namespace ModelAnimationSystem {
    // Calls `functionName(clipName)` on the scripts of `entityID`. Returns
    // false if none of them defines the function.
    using EventDispatcher = std::function<bool(ID entityID, const std::string& functionName, const std::string& clipName)>;

    struct Notices {
        // Playback reached a moment that calls dispatches.
        std::function<void(ID entityID, const std::vector<FlipbookFrameCall>& calls)> calls;
        // A clip that plays once got to its end. `entryID` is its list row,
        // 0 = not in the list.
        std::function<void(ID entityID, ComponentInstanceID animationID, std::uint32_t entryID)> finished;
    };

    // Shows every animation's first clip and starts the ones with Play On
    // Start. Call once the level's scripts have started: one they told to
    // play, pause or stop stays as it is.
    void Start(Level& level);

    // After scripts, before rendering. Calls and finishes fire at the end, in
    // the order they happened.
    void Update(Level& level, float deltaTime, const EventDispatcher& dispatch, const Notices& notices);

    // The Model it moves: its chosen one, or the owner's first.
    ComponentModel* FindDrivenModel(Level& level, const ComponentModelAnimation& animation);

    // The clips of the file's model, nullptr when either can't be read.
    const ModelRig* RigOf(const std::string& animationFile);

    // The .modelanim a row's clip is from, or the component's without a row.
    const std::string& FileOf(const ComponentModelAnimation& animation, const ModelAnimationEntry* entry);

    // --- The component's list, as in FlipbookSystem --------------------------

    const ModelAnimationEntry* FindEntry(const ComponentModelAnimation& animation, std::uint32_t entryID);
    const ModelAnimationEntry* FindEntryByName(const ComponentModelAnimation& animation, std::string_view name);
    // Only among the clips from the file being played.
    const ModelAnimationEntry* FindEntryByClip(const ComponentModelAnimation& animation, std::string_view clip);
    const ModelAnimationEntry* StartEntry(const ComponentModelAnimation& animation);
    const ModelAnimationEntry* CurrentEntry(const ComponentModelAnimation& animation);

    // The clip being shown, or the one it would start with. An unset one is
    // the model's first.
    std::string CurrentClip(const ComponentModelAnimation& animation);
    // The current row's name, or the clip's for one not in the list.
    std::string CurrentName(const ComponentModelAnimation& animation);

    bool IsBlocked(const ComponentModelAnimation& animation, const ModelAnimationEntry& entry);

    // False when a row with priority held it off (never with `force`).
    bool PlayEntry(ComponentModelAnimation& animation, const ModelAnimationEntry& entry, bool restart, bool force);

    // --- Playback control, shared by the Lua API -----------------------------

    // Plays `clip` of the current file (empty = the current clip). Does nothing if it is already
    // playing, unless `restart`. Ignores priority; a clip that's in the list
    // plays with its row's settings.
    void Play(ComponentModelAnimation& animation, const std::string& clip, bool restart);
    void Pause(ComponentModelAnimation& animation);
    void Resume(ComponentModelAnimation& animation);
    // Stops and goes back to the clip's start, which the Model then shows.
    void Stop(ComponentModelAnimation& animation);

    // Jumps there without running the calls in between.
    void SetTime(ComponentModelAnimation& animation, float seconds);
    // The current clip's, in seconds. 0 without one.
    float ClipLength(const ComponentModelAnimation& animation);

    // Switches the file, showing its first clip, without changing whether it plays.
    void SetAnimationFile(ComponentModelAnimation& animation, const std::string& fileName);
}

#endif //TILKY_ENGINE_MODELANIMATIONSYSTEM_HPP
