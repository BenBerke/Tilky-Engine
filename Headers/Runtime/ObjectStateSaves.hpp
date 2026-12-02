#ifndef TILKY_ENGINE_OBJECTSTATESAVES_HPP
#define TILKY_ENGINE_OBJECTSTATESAVES_HPP

#include "Headers/Objects/Types.hpp"

struct Level;

// Object States with "Save Permanently" ticked (walls, linedefs, floors,
// entities) live in a save file of their own: whenever one changes during
// play it is written there, and when its level starts again the saved value
// replaces the one in the level file. Keyed by level name + object, so a
// renamed level starts fresh.
//
// The file goes through SaveSystem (written once at the end of the frame,
// JSON in the editor, BSON in the exported game). Its name starts with '.',
// which Lua's Saving can't use, so scripts never see or clash with it;
// Clear Saves still deletes it.
namespace ObjectStateSaves {
    inline constexpr const char* FILE_NAME = ".objectstates";

    // Level start, before scripts: puts the saved values back and makes the
    // current ones the baseline that Sync compares with.
    void Restore(Level& level);

    // End of every frame: writes each saved object whose state changed.
    // Does nothing unless Restore ran (a level is being played).
    void Sync(const Level& level);

    // Play stopped: Sync does nothing until the next Restore.
    void Stop();

    // An entity being destroyed takes its saved state with it.
    void ForgetEntity(const Level& level, ID entityID);

    // Deletes every saved state (Lua, the Clear Saved States dispatch).
    // What objects hold now stays; only changes from here on are saved.
    void ClearAll(const Level& level);
}

#endif //TILKY_ENGINE_OBJECTSTATESAVES_HPP
