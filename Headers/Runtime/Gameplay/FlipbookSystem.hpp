//
// Created by berke on 10/9/2026.
//

#ifndef TILKY_ENGINE_FLIPBOOKSYSTEM_HPP
#define TILKY_ENGINE_FLIPBOOKSYSTEM_HPP

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "Headers/Objects/Level.hpp"

struct FlipbookFrameCall;

/// Plays every ComponentFlipbook: advances frames and copies the current
/// frame's textures into the driven sprite - a Sprite on a world entity, or
/// a UI Sprite (slot 0 only) on a UI entity. Only runs during Play and
/// Standalone (LevelSystem), never in the editors, so the sprite textures it
/// overwrites are never saved - Play works on a copy of the level.
namespace FlipbookSystem {
    // Calls `functionName(frameName)` on the scripts of `entityID`. Returns
    // false if none of them defines the function.
    using EventDispatcher = std::function<bool(ID entityID, const std::string& functionName, const std::string& frameName)>;

    // The event system's side.
    struct Notices {
        // Playback reached a frame that calls dispatches.
        std::function<void(ID entityID, const std::vector<FlipbookFrameCall>& calls)> frameCalls;
        // A flipbook that plays once got to its end. `entryID` is its list
        // row, 0 = a file that isn't in the list.
        std::function<void(ID entityID, ComponentInstanceID flipbookID, std::uint32_t entryID)> finished;
    };

    // Resets every flipbook, shows its first frame and starts the ones whose
    // file has playOnStart. Call once the level's scripts have started: one
    // they told to play, pause or stop stays as it is.
    void Start(Level& level);

    // After scripts, before rendering. Once every flipbook has been advanced,
    // fires frame events through `dispatch` and `notices`, in the order they
    // happened.
    void Update(Level& level, float deltaTime, const EventDispatcher& dispatch, const Notices& notices);

    // True if the flipbook's owner is a UI entity (it has a UITransform), so
    // it drives a UI Sprite instead of a Sprite.
    bool DrivesUISprite(const Level& level, const ComponentFlipbook& flipbook);

    // The sprite `flipbook` drives: its chosen one, or the owner's first.
    // Only one of these applies, depending on DrivesUISprite.
    ComponentSprite* FindDrivenSprite(Level& level, const ComponentFlipbook& flipbook);
    ComponentUISprite* FindDrivenUISprite(Level& level, const ComponentFlipbook& flipbook);

    // --- The component's list ----------------------------------------------

    // nullptr when there's none.
    const FlipbookEntry* FindEntry(const ComponentFlipbook& flipbook, std::uint32_t entryID);
    const FlipbookEntry* FindEntryByName(const ComponentFlipbook& flipbook, std::string_view name);
    const FlipbookEntry* FindEntryByFile(const ComponentFlipbook& flipbook, std::string_view fileName);
    const FlipbookEntry* StartEntry(const ComponentFlipbook& flipbook);
    const FlipbookEntry* CurrentEntry(const ComponentFlipbook& flipbook);

    // The file name without folder and extension: what a flipbook is called
    // when it has no row name.
    std::string NameOfFile(const std::string& fileName);

    // The current row's name, or the current file's for one not in the list.
    std::string CurrentName(const ComponentFlipbook& flipbook);

    // Whether what it's on ends by itself: its row's Loop, or the file's.
    bool PlaysOnce(const ComponentFlipbook& flipbook);

    // Whether the current row holds off `entry`: Use Priority is on, the
    // current row plays once and isn't done, and `entry` is below it.
    bool IsBlocked(const ComponentFlipbook& flipbook, const FlipbookEntry& entry);

    // The same for a file: its row's answer, or false when it has none.
    bool IsFileBlocked(const ComponentFlipbook& flipbook, const std::string& fileName);

    // Plays a row. Does nothing if it's already playing, unless `restart`.
    // False when a row with priority held it off (never with `force`); the
    // request is dropped, not kept for later.
    bool PlayEntry(ComponentFlipbook& flipbook, const FlipbookEntry& entry, bool restart, bool force);

    // --- Playback control, shared by the Lua API ---------------------------

    // Plays `fileName` (empty = the current file). Does nothing if that file
    // is already playing, unless `restart`. A different file starts from its
    // first frame; the current one resumes where it is (a finished Once
    // flipbook starts over). Ignores priority; a file that's in the list
    // plays with its row's settings.
    void Play(ComponentFlipbook& flipbook, const std::string& fileName, bool restart);
    void Pause(ComponentFlipbook& flipbook);
    void Resume(ComponentFlipbook& flipbook);

    // Stops and rewinds to the first frame, which the sprite then shows.
    void Stop(ComponentFlipbook& flipbook);

    // Switches the file without changing whether it plays. Rewinds to the
    // first frame.
    void SetFlipbookFileName(ComponentFlipbook& flipbook, const std::string& fileName);

    // Jumps to the frame called `frameName` without firing its event. False
    // (and nothing changes) if there's no such frame.
    bool SetFrame(ComponentFlipbook& flipbook, const std::string& frameName);

    // Name of the frame being shown, or empty if there's no loaded flipbook.
    std::string GetFrameName(const ComponentFlipbook& flipbook);
}

#endif //TILKY_ENGINE_FLIPBOOKSYSTEM_HPP
