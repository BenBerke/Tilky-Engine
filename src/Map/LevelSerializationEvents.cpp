// Events and dispatches in level files: every payload type to and from
// JSON. Its own file because the payload variants make it the heaviest
// code in level saving; LevelSerialization.cpp uses it through
// LevelSerializationEvents.hpp.
#include "src/Map/LevelSerializationEvents.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Engine/BuildVariant.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <unordered_set>
#include <vector>
#include <stdexcept>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include <nlohmann/json.hpp>

#include "Headers/Math/Geometry/Geometry.hpp"
#include "Headers/Objects/Loadables.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Objects/Sector.hpp"
#include "Headers/Objects/Wall.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScripting.hpp"

using json = nlohmann::json;

namespace {
    // Enum <-> name tables, so files never depend on enum values.
    template <typename Enum, size_t N>
    const char* EnumName(const std::pair<Enum, const char*> (&names)[N], const Enum value) {
        for (const auto& [enumValue, name] : names)
            if (enumValue == value) return name;
        return names[0].second;
    }

    template <typename Enum, size_t N>
    Enum EnumFromName(const std::pair<Enum, const char*> (&names)[N], const std::string& name) {
        for (const auto& [enumValue, enumName] : names)
            if (name == enumName) return enumValue;
        throw std::runtime_error("unknown value \"" + name + "\"");
    }

    constexpr std::pair<TagType, const char*> kTagTypeNames[] = {
        {TagType::INCLUDE, "include"}, {TagType::EXCLUDE, "exclude"}, {TagType::ALL, "all"}
    };

    constexpr std::pair<PayloadLineEntityCross::EntityCrossDirection, const char*> kCrossDirectionNames[] = {
        {PayloadLineEntityCross::FORWARD, "forward"},
        {PayloadLineEntityCross::BACKWARD, "backward"},
        {PayloadLineEntityCross::EITHER, "either"}
    };

    constexpr std::pair<SectorCollision, const char*> kSectorCollisionNames[] = {
        {SECTOR_FORCE_MOVE, "force_move"}, {SECTOR_STOP, "stop"}, {SECTOR_RETRACT, "retract"}, {SECTOR_DONT_MOVE, "dont_move"}
    };

    constexpr std::pair<Condition::ConditionType, const char*> kConditionTypeNames[] = {
        {Condition::NONE, "none"},
        {Condition::EQUAL, "equal"},
        {Condition::LESS_THAN, "less_than"},
        {Condition::GREATER_THAN, "greater_than"},
        {Condition::LESS_THAN_OR_EQUAL, "less_than_or_equal"},
        {Condition::GREATER_THAN_OR_EQUAL, "greater_than_or_equal"}
    };

    constexpr std::pair<PayloadDispatchChangeVariable::Operation, const char*> kVariableOperationNames[] = {
        {PayloadDispatchChangeVariable::SET, "set"},
        {PayloadDispatchChangeVariable::ADD, "add"},
        {PayloadDispatchChangeVariable::SUBTRACT, "subtract"},
        {PayloadDispatchChangeVariable::MULTIPLY, "multiply"},
        {PayloadDispatchChangeVariable::DIVIDE, "divide"}
    };

    constexpr std::pair<LineSide, const char*> kLineSideNames[] = {
        {LineSide::FRONT, "front"}, {LineSide::BACK, "back"}, {LineSide::EITHER, "either"}
    };

    constexpr std::pair<SectorSurfacePick, const char*> kSurfacePickNames[] = {
        {SectorSurfacePick::FLOOR, "floor"}, {SectorSurfacePick::CEILING, "ceiling"}, {SectorSurfacePick::BOTH, "both"}
    };

    constexpr std::pair<ToggleMode, const char*> kToggleModeNames[] = {
        {ToggleMode::ON, "on"}, {ToggleMode::OFF, "off"}, {ToggleMode::TOGGLE, "toggle"}
    };

    constexpr std::pair<TeleportTarget, const char*> kTeleportTargetNames[] = {
        {TeleportTarget::COORDINATES, "coordinates"},
        {TeleportTarget::ENTITY, "entity"},
        {TeleportTarget::SECTOR, "sector"}
    };

    constexpr std::pair<TeleportFacing, const char*> kTeleportFacingNames[] = {
        {TeleportFacing::SET, "set"},
        {TeleportFacing::KEEP, "keep"},
        {TeleportFacing::TARGET, "target"}
    };

    constexpr std::pair<KeyEventInput, const char*> kKeyEventInputNames[] = {
        {KeyEventInput::KEY, "key"},
        {KeyEventInput::MOUSE_LEFT, "mouse_left"},
        {KeyEventInput::MOUSE_RIGHT, "mouse_right"},
        {KeyEventInput::MOUSE_MIDDLE, "mouse_middle"},
        {KeyEventInput::MOUSE_BACK, "mouse_back"},
        {KeyEventInput::MOUSE_FORWARD, "mouse_forward"}
    };

    constexpr std::pair<RayType, const char*> kRayTypeNames[] = {
        {RayType::GENERAL, "general"},
        {RayType::INTERACT, "interact"},
        {RayType::LINE_OF_SIGHT, "line_of_sight"},
        {RayType::BULLET, "bullet"},
        {RayType::CUSTOM, "custom"}
    };

    constexpr std::pair<PayloadSectorMoveFinished::Reason, const char*> kMoveEndReasonNames[] = {
        {PayloadSectorMoveFinished::ANY, "any"},
        {PayloadSectorMoveFinished::REACHED, "reached"},
        {PayloadSectorMoveFinished::STOPPED, "stopped"},
        {PayloadSectorMoveFinished::RETRACTED, "retracted"}
    };

    constexpr std::pair<WallPiece, const char*> kWallPieceNames[] = {
        {WallPiece::TOP, "top"}, {WallPiece::MIDDLE, "middle"}, {WallPiece::BOTTOM, "bottom"}
    };

    constexpr std::pair<SectorHeightMode, const char*> kHeightModeNames[] = {
        {SectorHeightMode::ABSOLUTE_HEIGHT, "absolute"},
        {SectorHeightMode::RELATIVE_OFFSET, "relative"},
        {SectorHeightMode::LOWEST_NEIGHBOR_FLOOR, "lowest_neighbor_floor"},
        {SectorHeightMode::HIGHEST_NEIGHBOR_FLOOR, "highest_neighbor_floor"},
        {SectorHeightMode::LOWEST_NEIGHBOR_CEILING, "lowest_neighbor_ceiling"},
        {SectorHeightMode::HIGHEST_NEIGHBOR_CEILING, "highest_neighbor_ceiling"},
        {SectorHeightMode::NEXT_HIGHER_NEIGHBOR_FLOOR, "next_higher_neighbor_floor"},
        {SectorHeightMode::NEXT_LOWER_NEIGHBOR_FLOOR, "next_lower_neighbor_floor"},
        {SectorHeightMode::NEXT_HIGHER_NEIGHBOR_CEILING, "next_higher_neighbor_ceiling"},
        {SectorHeightMode::NEXT_LOWER_NEIGHBOR_CEILING, "next_lower_neighbor_ceiling"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::Type, const char*> kDoorTypeNames[] = {
        {PayloadDispatchSectorDoor::OPEN_WAIT_CLOSE, "open_wait_close"},
        {PayloadDispatchSectorDoor::OPEN_STAY, "open_stay"},
        {PayloadDispatchSectorDoor::CLOSE_WAIT_OPEN, "close_wait_open"},
        {PayloadDispatchSectorDoor::CLOSE_STAY, "close_stay"},
        {PayloadDispatchSectorDoor::OPEN_CLOSE_TOGGLE, "toggle"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::OpenMode, const char*> kDoorOpenModeNames[] = {
        {PayloadDispatchSectorDoor::LOWEST_NEIGHBOR_CEILING, "lowest_neighbor_ceiling"},
        {PayloadDispatchSectorDoor::FIXED_HEIGHT, "fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::FloorOpenMode, const char*> kDoorFloorOpenModeNames[] = {
        {PayloadDispatchSectorDoor::LOWEST_NEIGHBOR_FLOOR, "lowest_neighbor_floor"},
        {PayloadDispatchSectorDoor::FIXED_FLOOR_HEIGHT, "fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorDoor::Retrigger, const char*> kDoorRetriggerNames[] = {
        {PayloadDispatchSectorDoor::RESTART, "restart"},
        {PayloadDispatchSectorDoor::TOGGLE, "toggle"},
        {PayloadDispatchSectorDoor::IGNORE_WHILE_OPEN, "ignore"}
    };

    constexpr std::pair<ToggleableComponent, const char*> kToggleableComponentNames[] = {
        {ToggleableComponent::SPRITE, "sprite"},
        {ToggleableComponent::SCRIPT, "script"},
        {ToggleableComponent::PLAYER_CONTROLLER, "player_controller"},
        {ToggleableComponent::CAMERA, "camera"},
        {ToggleableComponent::COLLIDER, "collider"},
        {ToggleableComponent::UI_SPRITE, "ui_sprite"},
        {ToggleableComponent::PATHFINDER, "pathfinder"},
        {ToggleableComponent::MONSTER_AI, "monster_ai"},
        {ToggleableComponent::PARTICLE_EMITTER, "particle_emitter"},
        {ToggleableComponent::LIGHT, "light"}
    };

    constexpr std::pair<PathfinderAction, const char*> kPathfinderActionNames[] = {
        {PathfinderAction::GO_TO_COORDINATES, "go_to_coordinates"},
        {PathfinderAction::GO_TO_SECTOR, "go_to_sector"},
        {PathfinderAction::FOLLOW_ENTITY, "follow_entity"},
        {PathfinderAction::FOLLOW_INSTIGATOR, "follow_instigator"},
        {PathfinderAction::STOP, "stop"},
        {PathfinderAction::RESUME, "resume"},
        {PathfinderAction::PAUSE, "pause"},
        {PathfinderAction::PICK_NEW_DIRECTION, "pick_new_direction"}
    };

    constexpr std::pair<MonsterAIAction, const char*> kMonsterAIActionNames[] = {
        {MonsterAIAction::WAKE_ON_PLAYER, "wake_on_player"},
        {MonsterAIAction::WAKE_ON_INSTIGATOR, "wake_on_instigator"},
        {MonsterAIAction::WAKE_ON_ENTITY, "wake_on_entity"},
        {MonsterAIAction::SLEEP, "sleep"},
        {MonsterAIAction::HURT, "hurt"}
    };

    constexpr std::pair<NoiseTarget, const char*> kNoiseTargetNames[] = {
        {NoiseTarget::PLAYER, "player"},
        {NoiseTarget::INSTIGATOR, "instigator"},
        {NoiseTarget::SELF, "self"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::Type, const char*> kLiftTypeNames[] = {
        {PayloadDispatchSectorLift::DOWN_WAIT_UP, "down_wait_up"},
        {PayloadDispatchSectorLift::PERPETUAL, "perpetual"},
        {PayloadDispatchSectorLift::UP_WAIT_DOWN, "up_wait_down"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::LowMode, const char*> kLiftLowModeNames[] = {
        {PayloadDispatchSectorLift::LOWEST_NEIGHBOR_FLOOR, "lowest_neighbor_floor"},
        {PayloadDispatchSectorLift::FIXED_LOW, "fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorLift::HighMode, const char*> kLiftHighModeNames[] = {
        {PayloadDispatchSectorLift::HIGHEST_NEIGHBOR_FLOOR, "highest_neighbor_floor"},
        {PayloadDispatchSectorLift::FIXED_HIGH, "fixed_height"}
    };

    constexpr std::pair<PayloadDispatchSectorLightEffect::Type, const char*> kLightEffectTypeNames[] = {
        {PayloadDispatchSectorLightEffect::NONE, "none"},
        {PayloadDispatchSectorLightEffect::FLICKER, "flicker"},
        {PayloadDispatchSectorLightEffect::STROBE, "strobe"},
        {PayloadDispatchSectorLightEffect::GLOW, "glow"},
        {PayloadDispatchSectorLightEffect::FIRE_FLICKER, "fire_flicker"}
    };

    constexpr std::pair<PayloadDispatchSectorLightEffect::DimMode, const char*> kLightDimModeNames[] = {
        {PayloadDispatchSectorLightEffect::COLOR, "color"},
        {PayloadDispatchSectorLightEffect::LOWEST_NEIGHBOR, "lowest_neighbor"}
    };

    constexpr std::pair<PayloadDispatchSectorSetLight::Mode, const char*> kSetLightModeNames[] = {
        {PayloadDispatchSectorSetLight::COLOR, "color"},
        {PayloadDispatchSectorSetLight::BRIGHTEST_NEIGHBOR, "brightest_neighbor"},
        {PayloadDispatchSectorSetLight::DARKEST_NEIGHBOR, "darkest_neighbor"}
    };

    constexpr std::pair<FieldComponent, const char*> kFieldComponentNames[] = {
        {FieldComponent::TRANSFORM, "transform"},
        {FieldComponent::SPRITE, "sprite"},
        {FieldComponent::AUDIO_SOURCE, "audio_source"},
        {FieldComponent::SCRIPT, "script"},
        {FieldComponent::PLAYER_CONTROLLER, "player_controller"},
        {FieldComponent::CAMERA, "camera"},
        {FieldComponent::COLLIDER, "collider"},
        {FieldComponent::RIGIDBODY, "rigidbody"},
        {FieldComponent::MODEL, "model"},
        {FieldComponent::FLIPBOOK, "flipbook"},
        {FieldComponent::MODEL_ANIMATION, "model_animation"},
        {FieldComponent::LIGHT, "light"},
        {FieldComponent::UI_TRANSFORM, "ui_transform"},
        {FieldComponent::UI_SPRITE, "ui_sprite"},
        {FieldComponent::UI_TEXT, "ui_text"},
        {FieldComponent::UI_BUTTON, "ui_button"},
        {FieldComponent::UI_TOGGLE, "ui_toggle"},
        {FieldComponent::PATHFINDER, "pathfinder"},
        {FieldComponent::MONSTER_AI, "monster_ai"},
        {FieldComponent::PARTICLE_EMITTER, "particle_emitter"},
        {FieldComponent::WALL, "wall"}
    };

    constexpr std::pair<PayloadDispatchEntitySetField::Operation, const char*> kSetFieldOperationNames[] = {
        {PayloadDispatchEntitySetField::SET, "set"},
        {PayloadDispatchEntitySetField::ADD, "add"},
        {PayloadDispatchEntitySetField::MULTIPLY, "multiply"},
        {PayloadDispatchEntitySetField::TOGGLE, "toggle"},
        {PayloadDispatchEntitySetField::SUBTRACT, "subtract"},
        {PayloadDispatchEntitySetField::DIVIDE, "divide"}
    };

    constexpr std::pair<PayloadDispatchSetUIText::Part, const char*> kUITextPartNames[] = {
        {PayloadDispatchSetUIText::TEXT, "text"},
        {PayloadDispatchSetUIText::PREFIX, "prefix"},
        {PayloadDispatchSetUIText::SUFFIX, "suffix"}
    };

    constexpr std::pair<PayloadDispatchMusic::Action, const char*> kMusicActionNames[] = {
        {PayloadDispatchMusic::PLAY, "play"},
        {PayloadDispatchMusic::STOP, "stop"},
        {PayloadDispatchMusic::PAUSE, "pause"},
        {PayloadDispatchMusic::SWITCH_TO_TRACK, "switch_to_track"},
        {PayloadDispatchMusic::SET_VOLUME, "set_volume"}
    };

    constexpr std::pair<CallTarget, const char*> kCallTargetNames[] = {
        {CallTarget::SELF, "self"},
        {CallTarget::INSTIGATOR, "instigator"},
        {CallTarget::ENTITY, "entity"},
        {CallTarget::SECTOR, "sector"},
        {CallTarget::WALL, "wall"},
        {CallTarget::LINEDEF, "linedef"},
        {CallTarget::TAGGED, "tagged"}
    };

    // Reads `key` into `out` if present; throws on a value of the wrong type.
    template <typename T>
    void ReadOptional(const json& j, const char* key, T& out) {
        if (j.contains(key)) out = j.at(key).get<T>();
    }

    template <typename Enum, size_t N>
    void ReadOptionalEnum(const json& j, const char* key, const std::pair<Enum, const char*> (&names)[N], Enum& out) {
        if (j.contains(key)) out = EnumFromName(names, j.at(key).get<std::string>());
    }

    void ReadOptionalVector3(const json& j, const char* key, Vector3& out) {
        if (!j.contains(key)) return;
        const json& v = j.at(key);
        out = {v.at(0).get<float>(), v.at(1).get<float>(), v.at(2).get<float>()};
    }

    // One side of a condition: {"variable": id} or {"number": value}.
    json ConditionFieldToJson(const Condition::InputField& field) {
        if (const float* number = std::get_if<float>(&field)) return {{"number", *number}};
        return {{"variable", std::get<EventVariableID>(field)}};
    }

    Condition::InputField ConditionFieldFromJson(const json& j) {
        if (j.contains("variable")) return j.at("variable").get<EventVariableID>();
        if (j.contains("number")) return j.at("number").get<float>();
        throw std::runtime_error("condition side has neither \"variable\" nor \"number\"");
    }

    json ConditionToJson(const Condition& condition) {
        return {
            {"type", EnumName(kConditionTypeNames, condition.type)},
            {"left", ConditionFieldToJson(condition.left)},
            {"right", ConditionFieldToJson(condition.right)}
        };
    }

    Condition ConditionFromJson(const json& j) {
        Condition condition;
        ReadOptionalEnum(j, "type", kConditionTypeNames, condition.type);
        if (j.contains("left")) condition.left = ConditionFieldFromJson(j.at("left"));
        if (j.contains("right")) condition.right = ConditionFieldFromJson(j.at("right"));
        return condition;
    }

    json TagFilterToJson(const TagFilter& filter) {
        return {{"type", EnumName(kTagTypeNames, filter.tagType)}, {"tags", filter.tags}};
    }

    void TagFilterFromJson(const json& j, TagFilter& filter) {
        ReadOptionalEnum(j, "type", kTagTypeNames, filter.tagType);
        ReadOptional(j, "tags", filter.tags);
    }

    json DirectCallToJson(const DirectCall& call) {
        json j = {{"target", EnumName(kCallTargetNames, call.target)}, {"dispatch", call.dispatch}};
        if (call.targetID != INVALID_ID) j["id"] = call.targetID;
        if (call.target == CallTarget::TAGGED) j["tag"] = call.targetTag;
        return j;
    }

    DirectCall DirectCallFromJson(const json& j) {
        DirectCall call;
        ReadOptionalEnum(j, "target", kCallTargetNames, call.target);
        ReadOptional(j, "id", call.targetID);
        ReadOptional(j, "tag", call.targetTag);
        ReadOptional(j, "dispatch", call.dispatch);
        return call;
    }

    // Per payload type: its fields (without "type").
    template <typename Payload>
    json PayloadFieldsToJson(const Payload& payload) {
        json j = json::object();

        if constexpr (requires { payload.filter; }) j["filter"] = TagFilterToJson(payload.filter);

        if constexpr (std::is_same_v<Payload, PayloadLineEntityCross>)
            j["direction"] = EnumName(kCrossDirectionNames, payload.direction);

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetColor>) {
            j["color"] = {payload.color.x, payload.color.y, payload.color.z};
            j["speed"] = payload.speed;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveFloorToCeiling> ||
                      std::is_same_v<Payload, PayloadDispatchSectorMoveCeilingToFloor>) {
            j["gap"] = payload.gap;
            j["speed"] = payload.speed;
            j["floorIndex"] = payload.floorIndex;
            j["collision"] = EnumName(kSectorCollisionNames, payload.collisionType);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorTeleportInside>) {
            j["insideFloor"] = payload.insideFloor;
        }

        if constexpr (std::is_base_of_v<TeleportSettings, Payload>) {
            j["target"] = EnumName(kTeleportTargetNames, payload.target);
            j["position"] = {payload.position.x, payload.position.y, payload.position.z};
            j["targetID"] = payload.targetID;
            j["floorIndex"] = payload.floorIndex;
            j["facing"] = EnumName(kTeleportFacingNames, payload.facing);
            j["rotation"] = {payload.rotation.x, payload.rotation.y, payload.rotation.z, payload.rotation.w};
            j["stopVelocity"] = payload.stopVelocity;
            j["sound"] = payload.sound;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityCallFunction>)
            j["functionName"] = payload.functionName;

        if constexpr (std::is_same_v<Payload, PayloadDispatchCallLuaFunction>) {
            j["script"] = payload.script;
            j["functionName"] = payload.functionName;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPathfinder>) {
            j["action"] = EnumName(kPathfinderActionNames, payload.action);
            j["position"] = {payload.position.x, payload.position.y, payload.position.z};
            j["targetID"] = payload.targetID;
            j["floorIndex"] = payload.floorIndex;
            j["offset"] = {payload.offset.x, payload.offset.y, payload.offset.z};
            j["seconds"] = payload.seconds;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMonsterAI>) {
            j["action"] = EnumName(kMonsterAIActionNames, payload.action);
            j["targetID"] = payload.targetID;
            j["damage"] = payload.damage;
        }

        if constexpr (std::is_same_v<Payload, PayloadFlipbookFinished> || std::is_same_v<Payload, PayloadModelAnimationFinished>) {
            j["componentIndex"] = payload.componentIndex;
            j["entryID"] = payload.entryID;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPlayFlipbook> || std::is_same_v<Payload, PayloadDispatchEntityPlayModelAnimation>) {
            j["componentIndex"] = payload.componentIndex;
            j["entryID"] = payload.entryID;
            j["restart"] = payload.restart;
            j["force"] = payload.force;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityStopFlipbook> || std::is_same_v<Payload, PayloadDispatchEntityStopModelAnimation>)
            j["componentIndex"] = payload.componentIndex;

        if constexpr (std::is_same_v<Payload, PayloadDispatchNoiseAlert>)
            j["target"] = EnumName(kNoiseTargetNames, payload.target);

        if constexpr (std::is_same_v<Payload, PayloadDispatchChangeVariable>) {
            j["variable"] = payload.variable;
            j["operation"] = EnumName(kVariableOperationNames, payload.operation);
            j["value"] = payload.value;
        }

        if constexpr (std::is_same_v<Payload, PayloadLineEntityCollide>)
            j["side"] = EnumName(kLineSideNames, payload.side);

        if constexpr (std::is_same_v<Payload, PayloadSectorEntityStay>) {
            j["interval"] = payload.interval;
            if (payload.levelClock) j["levelClock"] = true;
        }

        if constexpr (std::is_same_v<Payload, PayloadSectorMoveFinished>) {
            j["surface"] = EnumName(kSurfacePickNames, payload.surface);
            j["floorIndex"] = payload.floorIndex;
            j["reason"] = EnumName(kMoveEndReasonNames, payload.reason);
        }

        if constexpr (std::is_same_v<Payload, PayloadReceiveRay>) {
            j["rayType"] = EnumName(kRayTypeNames, payload.rayType);
            j["firstHitOnly"] = payload.firstHitOnly;
            j["side"] = EnumName(kLineSideNames, payload.side);
            if (payload.throughOpenings) j["throughOpenings"] = true;
        }

        if constexpr (std::is_same_v<Payload, PayloadTimer>) {
            j["interval"] = payload.interval;
            j["firstDelay"] = payload.firstDelay;
        }

        if constexpr (std::is_same_v<Payload, PayloadLuaSignal>)
            j["name"] = payload.name;

        if constexpr (std::is_same_v<Payload, PayloadKeyPress> || std::is_same_v<Payload, PayloadKeyRelease>) {
            j["input"] = EnumName(kKeyEventInputNames, payload.input);
            j["key"] = static_cast<int>(payload.key); // SDL scancode, like the Player Controller's keys
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetTexture>) {
            j["piece"] = EnumName(kWallPieceNames, payload.piece);
            j["texture"] = payload.texture;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetCollision> ||
                      std::is_same_v<Payload, PayloadDispatchLinedefSetEnabled>)
            j["mode"] = EnumName(kToggleModeNames, payload.mode);

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveToHeight>) {
            j["ceiling"] = payload.ceiling;
            j["mode"] = EnumName(kHeightModeNames, payload.mode);
            j["height"] = payload.height;
            j["speed"] = payload.speed;
            j["floorIndex"] = payload.floorIndex;
            j["collision"] = EnumName(kSectorCollisionNames, payload.collisionType);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorDoor>) {
            j["doorType"] = EnumName(kDoorTypeNames, payload.type);
            j["openMode"] = EnumName(kDoorOpenModeNames, payload.openMode);
            j["lip"] = payload.lip;
            j["openHeight"] = payload.openHeight;
            j["split"] = payload.split;
            j["floorOpenMode"] = EnumName(kDoorFloorOpenModeNames, payload.floorOpenMode);
            j["floorLip"] = payload.floorLip;
            j["floorOpenHeight"] = payload.floorOpenHeight;
            j["openSpeed"] = payload.openSpeed;
            j["closeSpeed"] = payload.closeSpeed;
            j["wait"] = payload.wait;
            j["floorIndex"] = payload.floorIndex;
            j["closeCollision"] = EnumName(kSectorCollisionNames, payload.closeCollision);
            j["retrigger"] = EnumName(kDoorRetriggerNames, payload.retrigger);
            j["openSound"] = payload.openSound;
            j["closeSound"] = payload.closeSound;
            j["soundGain"] = payload.soundGain;
            j["soundPitch"] = payload.soundPitch;
            j["locked"] = payload.locked;
            j["requiredTag"] = payload.requiredTag;
            if (payload.lockedByState) j["lockedByState"] = true;
            j["lockedSound"] = payload.lockedSound;
            j["lockedMessage"] = payload.lockedMessage;
            j["lockedMessageDuration"] = payload.lockedMessageDuration;
            j["lockedMessageColor"] = {payload.lockedMessageColor.x, payload.lockedMessageColor.y, payload.lockedMessageColor.z};
            j["lockedMessageTemplate"] = payload.lockedMessageTemplate;
            j["overrideLockedDuration"] = payload.overrideLockedDuration;
            j["overrideLockedColor"] = payload.overrideLockedColor;
            j["pathfindersCanOpen"] = payload.pathfindersCanOpen;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorStopMovement>) {
            j["surface"] = EnumName(kSurfacePickNames, payload.surface);
            j["floorIndex"] = payload.floorIndex;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetLight>) {
            j["light"] = {payload.light.x, payload.light.y, payload.light.z};
            j["speed"] = payload.speed;
            if (payload.mode != PayloadDispatchSectorSetLight::COLOR) j["lightMode"] = EnumName(kSetLightModeNames, payload.mode);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLift>) {
            j["liftType"] = EnumName(kLiftTypeNames, payload.type);
            j["lowMode"] = EnumName(kLiftLowModeNames, payload.lowMode);
            j["lowLip"] = payload.lowLip;
            j["lowHeight"] = payload.lowHeight;
            j["highMode"] = EnumName(kLiftHighModeNames, payload.highMode);
            j["highLip"] = payload.highLip;
            j["highHeight"] = payload.highHeight;
            j["speed"] = payload.speed;
            j["wait"] = payload.wait;
            j["floorIndex"] = payload.floorIndex;
            j["collision"] = EnumName(kSectorCollisionNames, payload.collision);
            j["retrigger"] = EnumName(kDoorRetriggerNames, payload.retrigger);
            j["startSound"] = payload.startSound;
            j["stopSound"] = payload.stopSound;
            j["soundGain"] = payload.soundGain;
            j["soundPitch"] = payload.soundPitch;
            j["locked"] = payload.locked;
            j["requiredTag"] = payload.requiredTag;
            j["lockedSound"] = payload.lockedSound;
            j["lockedMessage"] = payload.lockedMessage;
            j["lockedMessageDuration"] = payload.lockedMessageDuration;
            j["lockedMessageColor"] = {payload.lockedMessageColor.x, payload.lockedMessageColor.y, payload.lockedMessageColor.z};
            j["lockedMessageTemplate"] = payload.lockedMessageTemplate;
            j["overrideLockedDuration"] = payload.overrideLockedDuration;
            j["overrideLockedColor"] = payload.overrideLockedColor;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorRaiseStairs>) {
            j["stepHeight"] = payload.stepHeight;
            j["speed"] = payload.speed;
            j["floorIndex"] = payload.floorIndex;
            j["ignoreTexture"] = payload.ignoreTexture;
            j["collision"] = EnumName(kSectorCollisionNames, payload.collision);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLightEffect>) {
            j["effect"] = EnumName(kLightEffectTypeNames, payload.type);
            j["dimMode"] = EnumName(kLightDimModeNames, payload.dimMode);
            j["dimLight"] = {payload.dimLight.x, payload.dimLight.y, payload.dimLight.z};
            j["brightTime"] = payload.brightTime;
            j["dimTime"] = payload.dimTime;
            j["speed"] = payload.speed;
            j["interval"] = payload.interval;
            j["sync"] = payload.sync;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetField>) {
            j["component"] = EnumName(kFieldComponentNames, payload.component);
            j["componentIndex"] = payload.componentIndex;
            j["field"] = payload.field;
            j["operation"] = EnumName(kSetFieldOperationNames, payload.operation);
            j["channels"] = payload.channels;
            j["fromVariable"] = payload.fromVariable;
            j["variable"] = payload.variable;
            j["number"] = {payload.value.number.x, payload.value.number.y, payload.value.number.z, payload.value.number.w};
            j["flag"] = payload.value.flag;
            j["text"] = payload.value.text;
            j["overTime"] = payload.overTime;
            j["speed"] = payload.speed;
            j["revert"] = payload.revert;
            j["revertAfter"] = payload.revertAfter;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetTexture>) {
            j["surface"] = EnumName(kSurfacePickNames, payload.surface);
            j["floorIndex"] = payload.floorIndex;
            j["texture"] = payload.texture;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchChangeTag>) {
            j["remove"] = payload.remove;
            j["tag"] = payload.tag;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityChangeVelocity>) {
            j["set"] = payload.set;
            j["velocity"] = {payload.velocity.x, payload.velocity.y, payload.velocity.z};
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMoveTo>) {
            j["position"] = {payload.position.x, payload.position.y, payload.position.z};
            j["relative"] = payload.relative;
            j["useDuration"] = payload.useDuration;
            j["speed"] = payload.speed;
            j["duration"] = payload.duration;
            j["rotate"] = payload.rotate;
            j["rotation"] = {payload.rotation.x, payload.rotation.y, payload.rotation.z};
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetComponent>) {
            j["component"] = EnumName(kToggleableComponentNames, payload.component);
            j["mode"] = EnumName(kToggleModeNames, payload.mode);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetSprite>) {
            j["textures"] = payload.textures;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSpawnPrefab>) {
            j["prefab"] = payload.prefab;
            j["offset"] = {payload.offset.x, payload.offset.y, payload.offset.z};
            j["rotation"] = {payload.rotation.x, payload.rotation.y, payload.rotation.z};
            j["worldPosition"] = payload.worldPosition;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEmitParticles>) {
            j["prefab"] = payload.prefab;
            j["count"] = payload.count;
            j["offset"] = {payload.offset.x, payload.offset.y, payload.offset.z};
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchPlaySound>) {
            j["sound"] = payload.sound;
            j["gain"] = payload.gain;
            j["pitch"] = payload.pitch;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchShowMessage>) {
            j["text"] = payload.text;
            j["duration"] = payload.duration;
            j["color"] = {payload.color.x, payload.color.y, payload.color.z};
            j["messageTemplate"] = payload.messageTemplate;
            j["overrideDuration"] = payload.overrideDuration;
            j["overrideColor"] = payload.overrideColor;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchRelay> || std::is_same_v<Payload, PayloadDispatchResetEvent>)
            j["target"] = payload.target;

        if constexpr (std::is_same_v<Payload, PayloadDispatchRelay>) {
            if (payload.direct) {
                j["direct"] = true;
                j["call"] = DirectCallToJson(payload.call);
            }
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLoadLevel>) {
            j["levelName"] = payload.levelName;
            if (payload.nextLevel) j["nextLevel"] = true;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSaveGame>) {
            j["slot"] = payload.slot;
            if (!payload.title.empty()) j["title"] = payload.title;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLoadGame>) j["slot"] = payload.slot;

        if constexpr (std::is_same_v<Payload, PayloadDispatchSetUIText>) {
            j["text"] = payload.text;
            if (payload.part != PayloadDispatchSetUIText::TEXT) j["part"] = EnumName(kUITextPartNames, payload.part);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchMusic>) {
            j["action"] = EnumName(kMusicActionNames, payload.action);
            j["track"] = payload.track;
            j["volume"] = payload.volume;
        }

        return j;
    }

    template <typename Payload>
    void PayloadFieldsFromJson(const json& j, Payload& payload) {
        if constexpr (requires { payload.filter; })
            if (j.contains("filter")) TagFilterFromJson(j.at("filter"), payload.filter);

        if constexpr (std::is_same_v<Payload, PayloadLineEntityCross>)
            ReadOptionalEnum(j, "direction", kCrossDirectionNames, payload.direction);

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetColor>) {
            ReadOptionalVector3(j, "color", payload.color);
            ReadOptional(j, "speed", payload.speed);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveFloorToCeiling> ||
                      std::is_same_v<Payload, PayloadDispatchSectorMoveCeilingToFloor>) {
            ReadOptional(j, "gap", payload.gap);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "collision", kSectorCollisionNames, payload.collisionType);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorTeleportInside>) {
            ReadOptional(j, "insideFloor", payload.insideFloor);
            payload.insideFloor = std::max(-1, payload.insideFloor);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPathfinder>) {
            ReadOptionalEnum(j, "action", kPathfinderActionNames, payload.action);
            ReadOptionalVector3(j, "position", payload.position);
            ReadOptional(j, "targetID", payload.targetID);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            payload.floorIndex = std::max(0, payload.floorIndex);
            ReadOptionalVector3(j, "offset", payload.offset);
            ReadOptional(j, "seconds", payload.seconds);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMonsterAI>) {
            ReadOptionalEnum(j, "action", kMonsterAIActionNames, payload.action);
            ReadOptional(j, "targetID", payload.targetID);
            ReadOptional(j, "damage", payload.damage);
        }

        if constexpr (std::is_same_v<Payload, PayloadFlipbookFinished> || std::is_same_v<Payload, PayloadModelAnimationFinished>) {
            ReadOptional(j, "componentIndex", payload.componentIndex);
            ReadOptional(j, "entryID", payload.entryID);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityPlayFlipbook> || std::is_same_v<Payload, PayloadDispatchEntityPlayModelAnimation>) {
            ReadOptional(j, "componentIndex", payload.componentIndex);
            ReadOptional(j, "entryID", payload.entryID);
            ReadOptional(j, "restart", payload.restart);
            ReadOptional(j, "force", payload.force);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityStopFlipbook> || std::is_same_v<Payload, PayloadDispatchEntityStopModelAnimation>)
            ReadOptional(j, "componentIndex", payload.componentIndex);

        if constexpr (std::is_same_v<Payload, PayloadDispatchNoiseAlert>)
            ReadOptionalEnum(j, "target", kNoiseTargetNames, payload.target);

        if constexpr (std::is_base_of_v<TeleportSettings, Payload>) {
            // Older levels have only position and rotation: Coordinates, Set.
            ReadOptionalEnum(j, "target", kTeleportTargetNames, payload.target);
            ReadOptional(j, "targetID", payload.targetID);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            payload.floorIndex = std::max(0, payload.floorIndex);
            ReadOptionalEnum(j, "facing", kTeleportFacingNames, payload.facing);
            ReadOptional(j, "stopVelocity", payload.stopVelocity);
            ReadOptional(j, "sound", payload.sound);
            ReadOptionalVector3(j, "position", payload.position);
            if (j.contains("rotation")) {
                const json& r = j.at("rotation");
                payload.rotation = Quaternion{
                    r.at(0).get<float>(), r.at(1).get<float>(), r.at(2).get<float>(), r.at(3).get<float>()
                }.Normalized();
            }
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityCallFunction>)
            ReadOptional(j, "functionName", payload.functionName);

        if constexpr (std::is_same_v<Payload, PayloadDispatchCallLuaFunction>) {
            ReadOptional(j, "script", payload.script);
            ReadOptional(j, "functionName", payload.functionName);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchChangeVariable>) {
            ReadOptional(j, "variable", payload.variable);
            ReadOptionalEnum(j, "operation", kVariableOperationNames, payload.operation);
            ReadOptional(j, "value", payload.value);
        }

        if constexpr (std::is_same_v<Payload, PayloadLineEntityCollide>)
            ReadOptionalEnum(j, "side", kLineSideNames, payload.side);

        if constexpr (std::is_same_v<Payload, PayloadSectorEntityStay>) {
            ReadOptional(j, "interval", payload.interval);
            ReadOptional(j, "levelClock", payload.levelClock);
        }

        if constexpr (std::is_same_v<Payload, PayloadSectorMoveFinished>) {
            ReadOptionalEnum(j, "surface", kSurfacePickNames, payload.surface);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "reason", kMoveEndReasonNames, payload.reason);
        }

        if constexpr (std::is_same_v<Payload, PayloadReceiveRay>) {
            ReadOptionalEnum(j, "rayType", kRayTypeNames, payload.rayType);
            ReadOptional(j, "firstHitOnly", payload.firstHitOnly);
            ReadOptionalEnum(j, "side", kLineSideNames, payload.side);
            ReadOptional(j, "throughOpenings", payload.throughOpenings);
        }

        if constexpr (std::is_same_v<Payload, PayloadTimer>) {
            ReadOptional(j, "interval", payload.interval);
            ReadOptional(j, "firstDelay", payload.firstDelay);
        }

        if constexpr (std::is_same_v<Payload, PayloadLuaSignal>)
            ReadOptional(j, "name", payload.name);

        if constexpr (std::is_same_v<Payload, PayloadKeyPress> || std::is_same_v<Payload, PayloadKeyRelease>) {
            ReadOptionalEnum(j, "input", kKeyEventInputNames, payload.input);
            int key = static_cast<int>(payload.key);
            ReadOptional(j, "key", key);
            payload.key = key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT ? static_cast<SDL_Scancode>(key) : SDL_SCANCODE_UNKNOWN;
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetTexture>) {
            ReadOptionalEnum(j, "piece", kWallPieceNames, payload.piece);
            ReadOptional(j, "texture", payload.texture);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLineSetCollision> ||
                      std::is_same_v<Payload, PayloadDispatchLinedefSetEnabled>)
            ReadOptionalEnum(j, "mode", kToggleModeNames, payload.mode);

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorMoveToHeight>) {
            ReadOptional(j, "ceiling", payload.ceiling);
            ReadOptionalEnum(j, "mode", kHeightModeNames, payload.mode);
            ReadOptional(j, "height", payload.height);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "collision", kSectorCollisionNames, payload.collisionType);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorDoor>) {
            ReadOptionalEnum(j, "doorType", kDoorTypeNames, payload.type);
            ReadOptionalEnum(j, "openMode", kDoorOpenModeNames, payload.openMode);
            ReadOptional(j, "lip", payload.lip);
            ReadOptional(j, "openHeight", payload.openHeight);
            ReadOptional(j, "split", payload.split);
            ReadOptionalEnum(j, "floorOpenMode", kDoorFloorOpenModeNames, payload.floorOpenMode);
            ReadOptional(j, "floorLip", payload.floorLip);
            ReadOptional(j, "floorOpenHeight", payload.floorOpenHeight);
            ReadOptional(j, "openSpeed", payload.openSpeed);
            ReadOptional(j, "closeSpeed", payload.closeSpeed);
            ReadOptional(j, "wait", payload.wait);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "closeCollision", kSectorCollisionNames, payload.closeCollision);
            ReadOptionalEnum(j, "retrigger", kDoorRetriggerNames, payload.retrigger);
            ReadOptional(j, "openSound", payload.openSound);
            ReadOptional(j, "closeSound", payload.closeSound);
            ReadOptional(j, "soundGain", payload.soundGain);
            ReadOptional(j, "soundPitch", payload.soundPitch);
            ReadOptional(j, "locked", payload.locked);
            ReadOptional(j, "requiredTag", payload.requiredTag);
            ReadOptional(j, "lockedSound", payload.lockedSound);
            ReadOptional(j, "lockedMessage", payload.lockedMessage);
            ReadOptional(j, "lockedMessageDuration", payload.lockedMessageDuration);
            ReadOptionalVector3(j, "lockedMessageColor", payload.lockedMessageColor);
            ReadOptional(j, "lockedMessageTemplate", payload.lockedMessageTemplate);
            // Saved before templates: the duration and colour are its own.
            payload.overrideLockedDuration = j.value("overrideLockedDuration", true);
            payload.overrideLockedColor = j.value("overrideLockedColor", true);
            ReadOptional(j, "lockedByState", payload.lockedByState);
            ReadOptional(j, "pathfindersCanOpen", payload.pathfindersCanOpen);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorStopMovement>) {
            ReadOptionalEnum(j, "surface", kSurfacePickNames, payload.surface);
            ReadOptional(j, "floorIndex", payload.floorIndex);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetLight>) {
            ReadOptionalVector3(j, "light", payload.light);
            ReadOptional(j, "speed", payload.speed);
            ReadOptionalEnum(j, "lightMode", kSetLightModeNames, payload.mode);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLift>) {
            ReadOptionalEnum(j, "liftType", kLiftTypeNames, payload.type);
            ReadOptionalEnum(j, "lowMode", kLiftLowModeNames, payload.lowMode);
            ReadOptional(j, "lowLip", payload.lowLip);
            ReadOptional(j, "lowHeight", payload.lowHeight);
            ReadOptionalEnum(j, "highMode", kLiftHighModeNames, payload.highMode);
            ReadOptional(j, "highLip", payload.highLip);
            ReadOptional(j, "highHeight", payload.highHeight);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "wait", payload.wait);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptionalEnum(j, "collision", kSectorCollisionNames, payload.collision);
            ReadOptionalEnum(j, "retrigger", kDoorRetriggerNames, payload.retrigger);
            ReadOptional(j, "startSound", payload.startSound);
            ReadOptional(j, "stopSound", payload.stopSound);
            ReadOptional(j, "soundGain", payload.soundGain);
            ReadOptional(j, "soundPitch", payload.soundPitch);
            ReadOptional(j, "locked", payload.locked);
            ReadOptional(j, "requiredTag", payload.requiredTag);
            ReadOptional(j, "lockedSound", payload.lockedSound);
            ReadOptional(j, "lockedMessage", payload.lockedMessage);
            ReadOptional(j, "lockedMessageDuration", payload.lockedMessageDuration);
            ReadOptionalVector3(j, "lockedMessageColor", payload.lockedMessageColor);
            ReadOptional(j, "lockedMessageTemplate", payload.lockedMessageTemplate);
            // Saved before templates: the duration and colour are its own.
            payload.overrideLockedDuration = j.value("overrideLockedDuration", true);
            payload.overrideLockedColor = j.value("overrideLockedColor", true);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorRaiseStairs>) {
            ReadOptional(j, "stepHeight", payload.stepHeight);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptional(j, "ignoreTexture", payload.ignoreTexture);
            ReadOptionalEnum(j, "collision", kSectorCollisionNames, payload.collision);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorLightEffect>) {
            ReadOptionalEnum(j, "effect", kLightEffectTypeNames, payload.type);
            ReadOptionalEnum(j, "dimMode", kLightDimModeNames, payload.dimMode);
            ReadOptionalVector3(j, "dimLight", payload.dimLight);
            ReadOptional(j, "brightTime", payload.brightTime);
            ReadOptional(j, "dimTime", payload.dimTime);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "interval", payload.interval);
            ReadOptional(j, "sync", payload.sync);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetField>) {
            ReadOptionalEnum(j, "component", kFieldComponentNames, payload.component);
            ReadOptional(j, "componentIndex", payload.componentIndex);
            ReadOptional(j, "field", payload.field);
            ReadOptionalEnum(j, "operation", kSetFieldOperationNames, payload.operation);
            ReadOptional(j, "channels", payload.channels); // none in older levels: all of them
            ReadOptional(j, "fromVariable", payload.fromVariable);
            ReadOptional(j, "variable", payload.variable);
            if (j.contains("number")) {
                const json& n = j.at("number");
                payload.value.number = {n.at(0).get<float>(), n.at(1).get<float>(), n.at(2).get<float>(), n.at(3).get<float>()};
            }
            ReadOptional(j, "flag", payload.value.flag);
            ReadOptional(j, "text", payload.value.text);
            ReadOptional(j, "overTime", payload.overTime);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "revert", payload.revert);
            ReadOptional(j, "revertAfter", payload.revertAfter);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSectorSetTexture>) {
            ReadOptionalEnum(j, "surface", kSurfacePickNames, payload.surface);
            ReadOptional(j, "floorIndex", payload.floorIndex);
            ReadOptional(j, "texture", payload.texture);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchChangeTag>) {
            ReadOptional(j, "remove", payload.remove);
            ReadOptional(j, "tag", payload.tag);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityChangeVelocity>) {
            ReadOptional(j, "set", payload.set);
            ReadOptionalVector3(j, "velocity", payload.velocity);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntityMoveTo>) {
            ReadOptionalVector3(j, "position", payload.position);
            ReadOptional(j, "relative", payload.relative);
            ReadOptional(j, "useDuration", payload.useDuration);
            ReadOptional(j, "speed", payload.speed);
            ReadOptional(j, "duration", payload.duration);
            ReadOptional(j, "rotate", payload.rotate);
            ReadOptionalVector3(j, "rotation", payload.rotation);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetComponent>) {
            ReadOptionalEnum(j, "component", kToggleableComponentNames, payload.component);
            ReadOptionalEnum(j, "mode", kToggleModeNames, payload.mode);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEntitySetSprite>) {
            ReadOptional(j, "textures", payload.textures);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchEmitParticles>) {
            ReadOptional(j, "prefab", payload.prefab);
            ReadOptional(j, "count", payload.count);
            ReadOptionalVector3(j, "offset", payload.offset);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSpawnPrefab>) {
            ReadOptional(j, "prefab", payload.prefab);
            ReadOptionalVector3(j, "offset", payload.offset);
            ReadOptionalVector3(j, "rotation", payload.rotation);
            ReadOptional(j, "worldPosition", payload.worldPosition);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchPlaySound>) {
            ReadOptional(j, "sound", payload.sound);
            ReadOptional(j, "gain", payload.gain);
            ReadOptional(j, "pitch", payload.pitch);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchShowMessage>) {
            ReadOptional(j, "text", payload.text);
            ReadOptional(j, "duration", payload.duration);
            ReadOptionalVector3(j, "color", payload.color);
            ReadOptional(j, "messageTemplate", payload.messageTemplate);
            // Saved before templates: the duration and colour are its own.
            payload.overrideDuration = j.value("overrideDuration", true);
            payload.overrideColor = j.value("overrideColor", true);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchRelay> || std::is_same_v<Payload, PayloadDispatchResetEvent>)
            ReadOptional(j, "target", payload.target);

        if constexpr (std::is_same_v<Payload, PayloadDispatchRelay>) {
            ReadOptional(j, "direct", payload.direct);
            if (j.contains("call")) payload.call = DirectCallFromJson(j.at("call"));
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLoadLevel>) {
            ReadOptional(j, "levelName", payload.levelName);
            ReadOptional(j, "nextLevel", payload.nextLevel);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchSaveGame>) {
            ReadOptional(j, "slot", payload.slot);
            ReadOptional(j, "title", payload.title);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchLoadGame>) ReadOptional(j, "slot", payload.slot);

        if constexpr (std::is_same_v<Payload, PayloadDispatchSetUIText>) {
            ReadOptional(j, "text", payload.text);
            ReadOptionalEnum(j, "part", kUITextPartNames, payload.part);
        }

        if constexpr (std::is_same_v<Payload, PayloadDispatchMusic>) {
            ReadOptionalEnum(j, "action", kMusicActionNames, payload.action);
            ReadOptional(j, "track", payload.track);
            ReadOptional(j, "volume", payload.volume);
        }
    }

    template <typename Variant>
    json PayloadToJson(const Variant& payload) {
        return std::visit([](const auto& p) {
            json j = PayloadFieldsToJson(p);
            j["type"] = std::decay_t<decltype(p)>::saveName;
            return j;
        }, payload);
    }

    // Plain function templates instead of a fold over lambdas inside a template
    // lambda: Apple clang 17 (Xcode 16) segfaults instantiating that form.
    template <typename Payload, typename Variant>
    void TryPayloadFromJson(const json& j, const std::string& type, std::optional<Variant>& result) {
        if (result || type != Payload::saveName) return;

        Payload payload;
        PayloadFieldsFromJson(j, payload);
        result = std::move(payload);
    }

    template <typename Variant, size_t... I>
    void PayloadFromJsonEach(const json& j, const std::string& type, std::optional<Variant>& result,
                             std::index_sequence<I...>) {
        (TryPayloadFromJson<std::variant_alternative_t<I, Variant>>(j, type, result), ...);
    }

    // Throws if the type is unknown or a field is malformed.
    template <typename Variant>
    Variant PayloadFromJson(const json& j) {
        const std::string type = j.at("type").get<std::string>();
        std::optional<Variant> result;

        PayloadFromJsonEach(j, type, result, std::make_index_sequence<std::variant_size_v<Variant>>{});

        if (!result) throw std::runtime_error("unknown type \"" + type + "\"");
        return std::move(*result);
    }

}

namespace LevelSerializationEvents {
    json EventToJson(const Event& event) {
        json j = {
            {"payload", PayloadToJson(event.payload)},
            {"tag", event.tagId},
            {"maxTriggers", event.maxTriggers},
            {"chance", event.chance}
        };

        // Only written when there is one, so events without a condition save as before.
        if (event.condition.type != Condition::NONE) j["condition"] = ConditionToJson(event.condition);
        if (!event.useTag) j["useTag"] = false;

        if (!event.calls.empty()) {
            json calls = json::array();
            for (const DirectCall& call : event.calls) calls.push_back(DirectCallToJson(call));
            j["calls"] = std::move(calls);
        }

        return j;
    }

    Event EventFromJson(const json& j) {
        Event event;
        event.payload = PayloadFromJson<EventPayload>(j.at("payload"));
        ReadOptional(j, "tag", event.tagId);
        ReadOptional(j, "maxTriggers", event.maxTriggers);
        ReadOptional(j, "chance", event.chance);
        if (j.contains("condition")) event.condition = ConditionFromJson(j.at("condition"));
        ReadOptional(j, "useTag", event.useTag);

        if (j.contains("calls"))
            for (const json& call : j.at("calls")) event.calls.push_back(DirectCallFromJson(call));

        return event;
    }

    json FlowToJson(const DispatchFlow& flow) {
        json j = {{"call", DirectCallToJson(flow.call)}};
        if (flow.wait > 0.0f) j["wait"] = flow.wait;

        j["condition"] = std::visit([]<typename Kind>(const Kind& kind) {
            json c = json::object();
            if constexpr (std::is_same_v<Kind, FlowVariable>) {
                // The comparison's own "type" is saved as "comparison".
                c = ConditionToJson(kind.condition);
                c["comparison"] = std::move(c["type"]);
            }
            else if constexpr (std::is_same_v<Kind, FlowChance>) c["chance"] = kind.chance;
            else if constexpr (std::is_same_v<Kind, FlowHasTag>) {
                c["instigator"] = kind.instigator;
                c["has"] = kind.has;
                c["tag"] = kind.tag;
            }

            c["type"] = Kind::saveName;
            return c;
        }, flow.condition);

        return j;
    }

    // Throws on an unknown condition type or a malformed field.
    DispatchFlow FlowFromJson(const json& j) {
        DispatchFlow flow;
        flow.call = DirectCallFromJson(j.at("call"));
        ReadOptional(j, "wait", flow.wait);
        flow.wait = std::max(0.0f, flow.wait);

        if (j.contains("condition")) {
            const json& c = j.at("condition");
            const std::string type = c.at("type").get<std::string>();

            if (type == FlowAlways::saveName) flow.condition = FlowAlways{};
            else if (type == FlowVariable::saveName) {
                json comparison = c;
                comparison.erase("type");
                if (c.contains("comparison")) comparison["type"] = c.at("comparison");
                flow.condition = FlowVariable{ConditionFromJson(comparison)};
            }
            else if (type == FlowChance::saveName) {
                FlowChance chance;
                ReadOptional(c, "chance", chance.chance);
                flow.condition = chance;
            }
            else if (type == FlowHasTag::saveName) {
                FlowHasTag hasTag;
                ReadOptional(c, "instigator", hasTag.instigator);
                ReadOptional(c, "has", hasTag.has);
                ReadOptional(c, "tag", hasTag.tag);
                flow.condition = hasTag;
            }
            else throw std::runtime_error("unknown flow condition \"" + type + "\"");
        }

        return flow;
    }

    json DispatchToJson(const Dispatch& dispatch) {
        json j = {{"payload", PayloadToJson(dispatch.payload)}, {"tag", dispatch.tagId}};

        // Only written when there is one, so dispatches without a delay save as before.
        if (dispatch.delay > 0.0f) j["delay"] = dispatch.delay;
        if (dispatch.cooldown > 0.0f) j["cooldown"] = dispatch.cooldown;
        if (dispatch.cooldownTriggers != 1) j["cooldownTriggers"] = dispatch.cooldownTriggers;
        if (!dispatch.name.empty()) j["name"] = dispatch.name;
        if (!dispatch.useTag) j["useTag"] = false;

        if (!dispatch.flows.empty()) {
            json flows = json::array();
            for (const DispatchFlow& flow : dispatch.flows) flows.push_back(FlowToJson(flow));
            j["flows"] = std::move(flows);
        }

        return j;
    }

    Dispatch DispatchFromJson(const json& j) {
        Dispatch dispatch;
        dispatch.payload = PayloadFromJson<DispatchPayload>(j.at("payload"));
        ReadOptional(j, "tag", dispatch.tagId);
        ReadOptional(j, "delay", dispatch.delay);
        ReadOptional(j, "cooldown", dispatch.cooldown);
        ReadOptional(j, "cooldownTriggers", dispatch.cooldownTriggers);
        ReadOptional(j, "name", dispatch.name);
        ReadOptional(j, "useTag", dispatch.useTag);
        dispatch.cooldownTriggers = std::max(1, dispatch.cooldownTriggers);

        if (j.contains("flows")) {
            const json& flows = j.at("flows");
            for (size_t i = 0; i < flows.size(); ++i) {
                try {
                    dispatch.flows.push_back(FlowFromJson(flows[i]));
                } catch (const std::exception& exception) {
                    spdlog::warn("Dispatch '{}': skipped flow {}: {}", dispatch.name, i, exception.what());
                }
            }
        }

        return dispatch;
    }

    // Only written when there is something to write, so objects without
    // events save exactly as before.
    void SaveEventsAndDispatches(json& objectJson, const std::vector<Event>& events, const std::vector<Dispatch>& dispatches) {
        if (!events.empty()) {
            json eventArray = json::array();
            for (const Event& event : events) eventArray.push_back(EventToJson(event));
            objectJson["events"] = std::move(eventArray);
        }

        if (!dispatches.empty()) {
            json dispatchArray = json::array();
            for (const Dispatch& dispatch : dispatches) dispatchArray.push_back(DispatchToJson(dispatch));
            objectJson["dispatches"] = std::move(dispatchArray);
        }
    }

}
