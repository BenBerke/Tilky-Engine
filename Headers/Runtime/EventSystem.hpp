//
// Created by berke on 10/26/2026.
//

#ifndef TILKY_ENGINE_EVENTSYSTEM_HPP
#define TILKY_ENGINE_EVENTSYSTEM_HPP

#include <functional>
#include <optional>
#include <string>
#include <unordered_set>

#include <nlohmann/json_fwd.hpp>

#include "Headers/Objects/Event.hpp"
#include "Headers/Objects/RayHit.hpp"
#include "Headers/Runtime/PhysicsSystem.hpp"

struct Level;
struct FlipbookFrameCall;

namespace EventSystem {
    // What dispatches need from the scripting side, set by Start.
    struct Hooks {
        // Calls `functionName(instigator)` on every enabled script of the entity.
        std::function<void(Level& level, ID entityID, const std::string& functionName, ID instigatorID)> callFunction;
        // Call Lua Function: the public function `functionName()` in every
        // copy of `script` on the entity / sector (ownerKind ENTITY or SECTOR).
        std::function<void(Level& level, EventOwnerKind ownerKind, ID ownerID, const std::string& script,
                           const std::string& functionName)> callLuaFunction;
        // After a Teleport, Teleport Entities Inside or Teleport Entity
        // dispatch moved the entity: calls OnTeleport(from) on its scripts.
        std::function<void(Level& level, ID entityID, const Vector3& from)> onTeleported;
        // Destroys the entity at the end of the frame.
        std::function<void(ID entityID)> destroyEntity;
        // Copies the prefab into the level and starts its scripts. Returns
        // the new entity, INVALID_ID if the prefab can't be loaded.
        std::function<ID(Level& level, const std::string& prefab)> spawnPrefab;
        // Switches to the level at the end of the frame.
        std::function<void(const std::string& levelName)> loadLevel;
        // Pause / Resume / Quit dispatches, like Game.Pause and Game.Quit.
        std::function<void()> pause;
        std::function<void(const Level& level)> resume;
        std::function<void()> quit;

        // Change Component Field on a script: the entity's `scriptIndex`-th script
        // (inspector order). Get gives the public field's kind and current
        // value, nullopt when there is no such field or Change Component Field can't
        // change its type. Set writes it.
        std::function<std::optional<std::pair<FieldValueKind, FieldValue>>(
            Level& level, ID entityID, int scriptIndex, const std::string& field)> getScriptField;
        std::function<void(Level& level, ID entityID, int scriptIndex, const std::string& field,
                           FieldValueKind kind, const FieldValue& value)> setScriptField;
    };

    // The UI Button events, one per event payload.
    enum class UIButtonEvent : uint8_t { CLICK, RELEASE, HOVER_ENTER, HOVER_EXIT };

    // The text a Show Message dispatch put on screen.
    struct Message {
        uint64_t id; // unique for the session, to follow a message across frames
        std::string text;
        Vector3 color; // 0-255
        float alpha;   // 0..1, from its template's fade in/out
        MessageTemplateID messageTemplate; // resolved: an existing template
        size_t typed; // how many bytes of `text` are visible: all of it unless the typewriter effect is still typing
    };

    // Rebuild after anything that adds/removes walls, sectors, entities or
    // their events/dispatches (level load, topology rebuild, undo).
    void CreateRegistry(const Level& level);

    // Builds the registry, resets every event's triggerCount and takes the
    // level's current state (positions, sectors, enabled flags, conditions)
    // as the baseline, so nothing fires for how the level starts.
    void Start(Level& level, Hooks hooks);

    // Fires the On Start events of everything in the level. Run once the
    // scripts have started. Spawned entities' fire from Update.
    void FireOnStart(Level& level, const std::unordered_set<ID>* skipEntities = nullptr);

    // Runs the delayed dispatches that are due, advances fades, doors and
    // entity moves, then diffs this frame against the last and fires every
    // event that happened. Run after physics and the transform sector update.
    void Update(Level& level, const PhysicsSystem::Contacts& contacts);

    void Stop();

    // A saved game's share (GameSaves): trigger counts, timers, waiting
    // dispatches and flows, cooldowns, doors, lifts, light effects, Change Component Field
    // changes, Move To glides and the last frame's contacts. Restore runs
    // right after Start, on the level the save made.
    [[nodiscard]] nlohmann::json CaptureState(const Level& level);
    void RestoreState(Level& level, const nlohmann::json& state);

    // Acts on the wall/sector/entity/linedef/level the dispatch is attached
    // to (`ownerKind`, `ownerID`), now, whatever its delay. `instigatorID` is
    // the entity that caused the event (INVALID_ID if none).
    void ExecuteDispatch(Level& level, const Dispatch& dispatch, EventOwnerKind ownerKind, ID ownerID, ID instigatorID);

    // Checks the trigger limit, the tag filter against the instigator's tags,
    // the condition and the chance, then runs every dispatch listening on the
    // event's tag and its direct calls. `ownerKind` / `ownerID` is the object
    // the event is on (a call's Self).
    void TriggerEvent(Level& level, Event& event, EventOwnerKind ownerKind, ID ownerID, ID instigatorID);

    // A ray of `type` was cast by `casterID` (INVALID_ID if no entity cast
    // it). `hit` is what it stopped at, nullopt if nothing within `length`.
    // A GENERAL ray does nothing; any other fires Receive Ray on what it hit
    // and on every enabled linedef it passed, at the next Update.
    void ReportRay(Level& level, RayType type, ID casterID, const Vector3& origin, const Vector3& direction,
                   float length, const std::optional<RayHit>& hit);

    // Shows `text` like a Show Message dispatch, in a message template
    // (LEVEL_MESSAGE_TEMPLATE: the level's). `color` is 0-255. What isn't
    // given is the template's.
    void ShowMessage(const Level& level, MessageTemplateID messageTemplate, const std::string& text,
                     const std::optional<Vector3>& color, const std::optional<float>& duration);

    // Clears the messages on screen and remembers the level's message style
    // as it starts, for ResetMessageStyle. Run when a level starts, before its
    // scripts: messages shown from then on (Start callbacks too) stay.
    void BeginLevelMessages(const Level& level);

    // Game.MessageBox.Clear: removes every message on screen.
    void ClearMessages();

    // Game.MessageBox.IsTyping: whether the typewriter effect is still typing
    // a message.
    [[nodiscard]] bool IsTypingMessage();

    // Game.MessageBox.FinishTyping: shows all of every message still typing.
    // Their durations start now.
    void FinishTypingMessages();

    // The look of the level's message template, for a script to change in
    // this level only (WorldSettings::messageStyleOverride).
    MessageStyle& ChangeMessageStyle(Level& level);

    // Game.MessageBox.Reset: the level's message style back to how
    // BeginLevelMessages found it.
    void ResetMessageStyle(Level& level);

    // Game.Signal: fires every Lua Signal event named `name`, now.
    void Signal(Level& level, const std::string& name, ID instigatorID);

    // Plays a sound once on a source of its own, like a Play Sound dispatch:
    // at `position`, or unpositioned (2D) without one. The source goes when
    // the sound ends, or with the level.
    void PlayOneShot(const std::string& sound, float gain, float pitch, const std::optional<Vector3>& position);

    // Fires the UI Button events of `kind` on the entity, with the player as
    // the instigator. The dispatches they run (relays included) count their
    // delays and cooldowns in real time, so they work while paused.
    void FireUIButtonEvent(Level& level, ID entityID, UIButtonEvent kind);

    // Fires the entity's Toggle Set True (`state`) or Toggle Set False events,
    // the same way.
    void FireUIToggleEvent(Level& level, ID entityID, bool state);

    // Fires the entity's Entity Destroyed events. Call before it is removed.
    void FireEntityDestroyed(Level& level, ID entityID);

    // Pathfinder Arrived events of `entityID`. `targetID` is the entity it
    // followed there (the instigator), INVALID_ID for a point. From
    // PathfinderSystem through LevelSystem.
    void FirePathfinderArrived(Level& level, ID entityID, ID targetID);

    // Pathfinder Blocked / Stuck / Started Moving / Stopped Moving events.
    void FirePathfinderBlocked(Level& level, ID entityID);
    void FirePathfinderStuck(Level& level, ID entityID);
    void FirePathfinderStartedMoving(Level& level, ID entityID);
    void FirePathfinderStoppedMoving(Level& level, ID entityID);

    // Flipbook Finished events of `entityID`, for its Flipbook `flipbookID`
    // and that one's list row `entryID` (0 = not in the list). From
    // FlipbookSystem through LevelSystem, like the next.
    void FireFlipbookFinished(Level& level, ID entityID, std::uint64_t flipbookID, std::uint32_t entryID);

    // The same for a Model Animation's clip.
    void FireModelAnimationFinished(Level& level, ID entityID, std::uint64_t animationID, std::uint32_t entryID);

    // Runs the dispatches a .fpk frame calls, with the entity playing it as
    // Self and the instigator.
    void RunFlipbookFrameCalls(Level& level, ID entityID, const std::vector<FlipbookFrameCall>& calls);

    // Monster AI events. `otherID` is the instigator: the target (the
    // attacker for Pain and Died), INVALID_ID if none. From MonsterAISystem through
    // LevelSystem.
    void FireMonsterTargetSpotted(Level& level, ID entityID, ID otherID);
    void FireMonsterTargetLost(Level& level, ID entityID);
    void FireMonsterMeleeReady(Level& level, ID entityID, ID otherID);
    void FireMonsterMissileReady(Level& level, ID entityID, ID otherID);
    void FireMonsterPain(Level& level, ID entityID, ID otherID);
    void FireMonsterActive(Level& level, ID entityID, ID otherID);
    void FireMonsterDied(Level& level, ID entityID, ID otherID);

    // What a Pathfinder with Opens Doors should do about a tight sector.
    enum class WalkerDoor {
        NONE, // no door it may open: try another way
        WAIT, // it's on its way open
        OPEN  // shut: ask for it (OpenDoorForWalker)
    };

    struct WalkerDoorRequest {
        ID sectorID;
        int floorIndex;
        ID walkerID;
    };

    // Doom's monsters and doors: only an opening door, one that lets them
    // (Door::pathfindersCanOpen), never a locked one without its tag. Changes nothing.
    [[nodiscard]] WalkerDoor CheckDoorForWalker(const Level& level, ID sectorID, int floorIndex, ID walkerID);

    // Opens it, running its Door dispatch with the walker as the instigator
    // (a door heading back shut just reverses). Nothing unless the check still says OPEN.
    void OpenDoorForWalker(Level& level, const WalkerDoorRequest& request);

    // The value of an engine field (EventFields.hpp) of the entity's
    // `componentIndex`-th component of that type, nullopt if there is no such
    // component or field. Changes nothing; the editor starts a Change Component Field's
    // value from it.
    [[nodiscard]] std::optional<FieldValue> ReadEntityField(Level& level, ID entityID, FieldComponent component,
                                                           int componentIndex, const std::string& field);

    // The messages to draw this frame, oldest first, every template's.
    // Styled by MessageTemplates::StyleIn.
    [[nodiscard]] std::vector<Message> CurrentMessages();
}

#endif //TILKY_ENGINE_EVENTSYSTEM_HPP
