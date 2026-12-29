#ifndef TILKY_ENGINE_GAMESAVES_HPP
#define TILKY_ENGINE_GAMESAVES_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

struct Level;

// Saved games: Game.SaveGame / Game.LoadGame and the Save Game / Load Game
// dispatches. A saved game is the whole running level as it is at the end
// of a frame - every entity and component (spawned ones too), walls,
// sectors and their heights, variables, the event system's doors, lifts,
// timers and waiting dispatches, and every script's state (public fields,
// top-level locals, Global, Invokes of named functions) - so loading it
// carries on from that moment. Scripts don't Start again and On Start
// events don't fire; OnLoadGame runs instead.
//
// What is left out, as Doom leaves it out: sounds playing, particles,
// stains, messages on screen and the music's place in its track.
//
// A save is one file per slot in SaveSystem's folder, `<slot>.tsave`: JSON
// in the editor (readable while testing), BSON in the exported game. Slots
// are plain names like SaveSystem's files ("slot1", "autosave").
namespace GameSaves {
    inline constexpr int FORMAT_VERSION = 1;
    inline constexpr const char* EXTENSION = ".tsave";

    // What a save says about itself, read without loading it.
    struct Info {
        std::string slot;
        std::string title;
        std::string level;   // the level's name
        std::int64_t time = 0; // when it was saved, seconds since 1970 (UTC)
        std::string date;    // that time on this computer's clock, "2026-12-10 14:05"
    };

    // Why `slot` can't name a save, or "" if it can.
    [[nodiscard]] std::string SlotProblem(const std::string& slot);

    // Queued for the end of the frame (RuntimeSession), like a level change:
    // the save holds the frame as it ended. A later request in the same
    // frame replaces an earlier one. The title is shown in save lists; empty
    // = the level's name.
    void RequestSave(const std::string& slot, const std::string& title);

    // False (nothing queued) when there is no save in `slot`. A load asked
    // for in the same frame as a save runs after it.
    bool RequestLoad(const std::string& slot);

    struct PendingSave {
        std::string slot;
        std::string title;
    };
    std::optional<PendingSave> TakeRequestedSave();
    std::optional<std::string> TakeRequestedLoad();

    // Forgets anything queued: a play session ended.
    void ClearRequests();

    [[nodiscard]] bool Exists(const std::string& slot);
    bool Delete(const std::string& slot);
    [[nodiscard]] std::optional<Info> GetInfo(const std::string& slot);
    // Every save, newest first.
    [[nodiscard]] std::vector<Info> List();

    // The running game at one moment, on its own: the game can carry on while
    // another thread turns it into a save file. The level is a plain copy,
    // which is far quicker to make than its JSON.
    struct Snapshot {
        Info info;
        std::shared_ptr<const Level> level;
        nlohmann::json state; // the rest of the file: clock, variables, systems
    };
    [[nodiscard]] Snapshot Capture(Level& level, const std::string& slot, const std::string& title);

    // A snapshot as a save file holds it. Safe on any thread.
    [[nodiscard]] nlohmann::json ToJson(Snapshot snapshot);

    // Saves a snapshot into its slot on the writer thread (SaveWriter) and
    // returns at once; a failure is logged. The functions here count it as
    // saved from now on, and the ones that need the file itself wait for it.
    void Write(Snapshot snapshot);

    // Reads a save file. False, with errorMessage set, when it is missing,
    // unreadable or from a newer format.
    bool Read(const std::string& slot, nlohmann::json& outSave, std::string* errorMessage = nullptr);

    // Component values the level file doesn't hold (velocities, timers,
    // flipbook frames, sector moves...) and each entity's UI layout: part of
    // ToJson, put back by LevelSystem when a save loads.
    [[nodiscard]] nlohmann::json CaptureLevelRuntime(const Level& level);
    void RestoreLevelRuntime(Level& level, const nlohmann::json& data);
}

#endif //TILKY_ENGINE_GAMESAVES_HPP
