// Part of LuaScriptSystem::RegisterComponentBindings (LuaComponentBindings.cpp):
// the gameplay component usertypes, in their own file only so each part
// compiles faster.

#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include "Headers/Objects/LuaWrappers.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"
#include "Headers/Runtime/Gameplay/UIButtonSystem.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaRayHit.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <tuple>

void LuaScriptSystem::RegisterGameplayComponentBindings(luau::state& lua) {
    lua.new_usertype<ScriptRigidbody>(
        "Rigidbody",

        "isValid", luau::property(&ScriptRigidbody::IsValid),

        "isGrounded", luau::property(
          &ScriptRigidbody::GetIsGrounded,
          &ScriptRigidbody::SetIsGrounded
        ),

        "isStatic", luau::property(
            &ScriptRigidbody::GetIsStatic,
            &ScriptRigidbody::SetIsStatic
        ),

        "mass", luau::property(
            &ScriptRigidbody::GetMass,
            &ScriptRigidbody::SetMass
        ),

        "gravityScale", luau::property(
            &ScriptRigidbody::GetGravityScale,
            &ScriptRigidbody::SetGravityScale
        ),

        "friction", luau::property(
            &ScriptRigidbody::GetFriction,
            &ScriptRigidbody::SetFriction
        ),

        "velocity", luau::property(
            &ScriptRigidbody::GetVelocity,
            &ScriptRigidbody::SetVelocity
        ),

        "AddVelocity", &ScriptRigidbody::AddVelocity,
        "AddImpulse", &ScriptRigidbody::AddImpulse,
        "Stop", &ScriptRigidbody::Stop
    );

    lua.new_usertype<ScriptModel>(
        "Model",

        "offset", luau::property(&ScriptModel::GetOffset, &ScriptModel::SetOffset),

        "isValid", luau::property(&ScriptModel::IsValid),

        "fileName", luau::property(
            &ScriptModel::GetFileName,
            &ScriptModel::SetFileName
        ),

        "color", luau::property(&ScriptModel::GetColor, &ScriptModel::SetColor),

        "culling", luau::property(&ScriptModel::GetCulling, &ScriptModel::SetCulling),

        "shadow", luau::property(&ScriptModel::GetShadow, &ScriptModel::SetShadow),

        "drawAsViewModel", luau::property(&ScriptModel::GetDrawAsViewModel, &ScriptModel::SetDrawAsViewModel),

        "ClearFileName", &ScriptModel::ClearFileName
    );

    // Read with a default Light's value and written with nothing once it's gone.
#define TILKY_LIGHT_FIELD(name, low, high) \
        #name, luau::property( \
            [](const ScriptLight& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : ComponentLight{}.name; }, \
            [](const ScriptLight& self, const float value) { if (auto* c = self.GetComponent()) c->name = std::clamp(value, low, high); })

    static constexpr float NO_LIMIT = std::numeric_limits<float>::max();

    lua.new_usertype<ScriptLight>(
        "Light",

        "isValid", luau::property(&ScriptLight::IsValid),
        "isActive", luau::property(
            [](const ScriptLight& self) { const auto* c = self.GetComponent(); return c != nullptr && c->isActive; },
            [](const ScriptLight& self, const bool value) { if (auto* c = self.GetComponent()) c->isActive = value; }
        ),
        "isSpot", luau::property(
            [](const ScriptLight& self) { const auto* c = self.GetComponent(); return c != nullptr && c->type == LightType::SPOT; },
            [](const ScriptLight& self, const bool value) { if (auto* c = self.GetComponent()) c->type = value ? LightType::SPOT : LightType::POINT; }
        ),
        "color", luau::property(
            [](const ScriptLight& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->color : ComponentLight{}.color; },
            [](const ScriptLight& self, const Vector3& value) { if (auto* c = self.GetComponent()) c->color = value; }
        ),
        "offset", luau::property(
            [](const ScriptLight& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->offset : ComponentLight{}.offset; },
            [](const ScriptLight& self, const Vector3& value) { if (auto* c = self.GetComponent()) c->offset = value; }
        ),
        "castShadows", luau::property(
            [](const ScriptLight& self) { const auto* c = self.GetComponent(); return c != nullptr && c->castShadows; },
            [](const ScriptLight& self, const bool value) { if (auto* c = self.GetComponent()) c->castShadows = value; }
        ),
        TILKY_LIGHT_FIELD(intensity, 0.0f, NO_LIMIT),
        TILKY_LIGHT_FIELD(range, 0.0f, NO_LIMIT),
        TILKY_LIGHT_FIELD(innerAngle, 0.0f, MAX_SPOT_ANGLE),
        TILKY_LIGHT_FIELD(outerAngle, MIN_SPOT_ANGLE, MAX_SPOT_ANGLE)
    );

#undef TILKY_LIGHT_FIELD

#define TILKY_EMITTER_FIELD(name) \
        #name, luau::property( \
            [](const ScriptParticleEmitter& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : ComponentParticleEmitter{}.name; }, \
            [](const ScriptParticleEmitter& self, const decltype(ComponentParticleEmitter::name)& value) { if (auto* c = self.GetComponent()) c->name = value; })

    lua.new_usertype<ScriptParticleEmitter>(
        "ParticleEmitter",

        "isValid", luau::property(&ScriptParticleEmitter::IsValid),
        "isPlaying", luau::property([](const ScriptParticleEmitter& self) { const auto* c = self.GetComponent(); return c != nullptr && c->clock.playing; }),

        TILKY_EMITTER_FIELD(isActive), TILKY_EMITTER_FIELD(rate), TILKY_EMITTER_FIELD(burstMin), TILKY_EMITTER_FIELD(burstMax),
        TILKY_EMITTER_FIELD(offset), TILKY_EMITTER_FIELD(direction), TILKY_EMITTER_FIELD(spread),
        TILKY_EMITTER_FIELD(speedMin), TILKY_EMITTER_FIELD(speedMax), TILKY_EMITTER_FIELD(gravity), TILKY_EMITTER_FIELD(drag),
        TILKY_EMITTER_FIELD(loop), TILKY_EMITTER_FIELD(duration),
        TILKY_EMITTER_FIELD(lifetimeMin), TILKY_EMITTER_FIELD(lifetimeMax),
        TILKY_EMITTER_FIELD(sizeMin), TILKY_EMITTER_FIELD(sizeMax), TILKY_EMITTER_FIELD(sizeEnd),
        TILKY_EMITTER_FIELD(colorStart), TILKY_EMITTER_FIELD(colorEnd), TILKY_EMITTER_FIELD(bounciness),

        "Play", [](const ScriptParticleEmitter& self) { if (auto* c = self.GetComponent()) ParticleSystem::PlayEmitter(*c); },
        "Stop", [](const ScriptParticleEmitter& self) { if (auto* c = self.GetComponent()) ParticleSystem::StopEmitter(*c); },
        "Emit", [](const ScriptParticleEmitter& self, const luau::optional<int> count, const luau::optional<Vector3> position, const luau::optional<Vector3> direction) -> int {
            const ComponentParticleEmitter* c = self.GetComponent();
            if (c == nullptr || !c->isActive) return 0;
            const Vector3 at = position.value_or(self.level->transforms.Get(c->ownerID)->LocalToWorld(c->offset));
            return ParticleSystem::Emit(*self.level, *c, at, direction.value_or(Vector3{0.0f, 0.0f, 0.0f}), count.value_or(-1));
        }
    );

#undef TILKY_EMITTER_FIELD

    lua.new_usertype<ScriptFlipbook>(
        "Flipbook",

        "isValid", luau::property(&ScriptFlipbook::IsValid),
        "isPlaying", luau::property(&ScriptFlipbook::IsPlaying),

        "flipbookFileName", luau::property(
            &ScriptFlipbook::GetFlipbookFileName,
            &ScriptFlipbook::SetFlipbookFileName
        ),

        "speed", luau::property(&ScriptFlipbook::GetSpeed, &ScriptFlipbook::SetSpeed),

        "current", luau::property(&ScriptFlipbook::GetCurrent),
        "currentIndex", luau::property([](const ScriptFlipbook& self, const luau::this_state state) -> luau::object {
            const std::optional<int> index = self.GetCurrentIndex();
            return index ? luau::make_object(state, *index) : luau::make_object(state, luau::lua_nil);
        }),

        "Play", [](const ScriptFlipbook& self, const luau::object& which, const luau::optional<bool> restart,
                   const luau::this_state state) {
            return self.Play(which, restart.value_or(false), false, state);
        },
        "ForcePlay", [](const ScriptFlipbook& self, const luau::object& which, const luau::optional<bool> restart,
                        const luau::this_state state) {
            return self.Play(which, restart.value_or(false), true, state);
        },
        "IsPlaying", &ScriptFlipbook::IsPlayingOne,
        "Pause", &ScriptFlipbook::Pause,
        "Resume", &ScriptFlipbook::Resume,
        "Stop", &ScriptFlipbook::Stop,
        "SetFrame", &ScriptFlipbook::SetFrame,
        "GetFrame", &ScriptFlipbook::GetFrame
    );

    // The component's value, or `Default` for an entity that's gone.
#define TILKY_MODEL_ANIMATION_GET(Type, Default, expression) \
    [](const ScriptModelAnimation& self) -> Type { const ComponentModelAnimation* c = self.GetComponent(); return c != nullptr ? Type(expression) : Type(Default); }

    lua.new_usertype<ScriptModelAnimation>(
        "ModelAnimation",

        "isValid", luau::property(&ScriptModelAnimation::IsValid),
        "isPlaying", luau::property(TILKY_MODEL_ANIMATION_GET(bool, false, c->playing)),

        "fileName", luau::property(
            TILKY_MODEL_ANIMATION_GET(std::string, "", c->animationFile),
            [](const ScriptModelAnimation& self, const std::string& fileName) {
                if (auto* c = self.GetComponent()) ModelAnimationSystem::SetAnimationFile(*c, fileName);
            }
        ),

        "speed", luau::property(
            TILKY_MODEL_ANIMATION_GET(float, 1.0f, c->speed),
            [](const ScriptModelAnimation& self, const float speed) { if (auto* c = self.GetComponent()) c->speed = speed; }
        ),

        "time", luau::property(
            TILKY_MODEL_ANIMATION_GET(float, 0.0f, c->time),
            [](const ScriptModelAnimation& self, const float seconds) { if (auto* c = self.GetComponent()) ModelAnimationSystem::SetTime(*c, seconds); }
        ),
        "length", luau::property(TILKY_MODEL_ANIMATION_GET(float, 0.0f, ModelAnimationSystem::ClipLength(*c))),

        "current", luau::property(TILKY_MODEL_ANIMATION_GET(std::string, "", ModelAnimationSystem::CurrentName(*c))),
        "clip", luau::property(TILKY_MODEL_ANIMATION_GET(std::string, "", ModelAnimationSystem::CurrentClip(*c))),
        "currentIndex", luau::property([](const ScriptModelAnimation& self, const luau::this_state state) -> luau::object {
            const std::optional<int> index = self.GetCurrentIndex();
            return index ? luau::make_object(state, *index) : luau::make_object(state, luau::lua_nil);
        }),

        "Play", [](const ScriptModelAnimation& self, const luau::object& which, const luau::optional<bool> restart,
                   const luau::this_state state) {
            return self.Play(which, restart.value_or(false), false, state);
        },
        "ForcePlay", [](const ScriptModelAnimation& self, const luau::object& which, const luau::optional<bool> restart,
                        const luau::this_state state) {
            return self.Play(which, restart.value_or(false), true, state);
        },
        "IsPlaying", &ScriptModelAnimation::IsPlayingOne,
        "Pause", [](const ScriptModelAnimation& self) { if (auto* c = self.GetComponent()) ModelAnimationSystem::Pause(*c); },
        "Resume", [](const ScriptModelAnimation& self) { if (auto* c = self.GetComponent()) ModelAnimationSystem::Resume(*c); },
        "Stop", [](const ScriptModelAnimation& self) { if (auto* c = self.GetComponent()) ModelAnimationSystem::Stop(*c); }
    );

#undef TILKY_MODEL_ANIMATION_GET

    lua.new_usertype<ScriptPathfinder>(
        "Pathfinder",

        "isValid", luau::property(&ScriptPathfinder::IsValid),
        "isActive", luau::property(&ScriptPathfinder::GetIsActive, &ScriptPathfinder::SetIsActive),
        "hasArrived", luau::property(&ScriptPathfinder::GetHasArrived),

        "input", luau::property(&ScriptPathfinder::GetInput),
        "destination", luau::property(&ScriptPathfinder::GetDestination),
        "target", luau::property(
            [](const ScriptPathfinder& self, const luau::this_state state) -> luau::object {
                const ID targetID = self.GetTargetID();
                if (targetID == INVALID_ENTITY_ID) return luau::make_object(state, luau::lua_nil);
                return luau::make_object(state, ScriptEntity{self.level, targetID});
            }
        ),
        "offset", luau::property(&ScriptPathfinder::GetOffset, &ScriptPathfinder::SetOffset),

        "speed", luau::property(&ScriptPathfinder::GetSpeed, &ScriptPathfinder::SetSpeed),
        "range", luau::property(&ScriptPathfinder::GetRange, &ScriptPathfinder::SetRange),
        "isAirEntity", luau::property(&ScriptPathfinder::GetIsAirEntity, &ScriptPathfinder::SetIsAirEntity),
        "isRangedEntity", luau::property(&ScriptPathfinder::GetIsRangedEntity, &ScriptPathfinder::SetIsRangedEntity),

        "SetDestination", &ScriptPathfinder::SetDestination,
        "SetTarget", [](const ScriptPathfinder& self, const ScriptEntity& target, const luau::optional<Vector3> offset) {
            if (target.GetEntity() == nullptr) {
                spdlog::warn("Pathfinder.SetTarget: the entity is gone");
                return;
            }
            self.SetTargetID(target.ownerID, offset ? std::optional<Vector3>(*offset) : std::nullopt);
        },
        "Stop", &ScriptPathfinder::Stop,
        "Resume", &ScriptPathfinder::Resume,
        "Pause", &ScriptPathfinder::Pause,
        "PickNewDirection", &ScriptPathfinder::PickNewDirection,

        "isMoving", luau::property(&ScriptPathfinder::GetIsMoving),
        "isStuck", luau::property(&ScriptPathfinder::GetIsStuck),
        "holdTimeLeft", luau::property(&ScriptPathfinder::GetHoldTimeLeft),
        "moveDirection", luau::property(&ScriptPathfinder::GetMoveDirection),

        "keepMovingInRange", luau::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr && c->KeepsMovingInRange(); },
            [](const ScriptPathfinder& self, const bool on) { if (auto* c = self.GetComponent()) c->SetFlag(ComponentPathfinder::KEEP_MOVING_IN_RANGE, on); }),
        "canDropOff", luau::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr && c->CanDropOff(); },
            [](const ScriptPathfinder& self, const bool on) { if (auto* c = self.GetComponent()) c->SetFlag(ComponentPathfinder::CAN_DROP_OFF, on); }),
        "opensDoors", luau::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr && c->OpensDoors(); },
            [](const ScriptPathfinder& self, const bool on) { if (auto* c = self.GetComponent()) c->SetFlag(ComponentPathfinder::OPENS_DOORS, on); }),
        "facing", luau::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr ? static_cast<int>(c->facing) : 0; },
            [](const ScriptPathfinder& self, const int value) { if (auto* c = self.GetComponent()) c->facing = static_cast<PathfinderFacing>(std::clamp(value, 0, 2)); }),
        "turning", luau::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr ? static_cast<int>(c->turning) : 0; },
            [](const ScriptPathfinder& self, const int value) { if (auto* c = self.GetComponent()) c->turning = static_cast<PathfinderTurning>(std::clamp(value, 0, 1)); }),

#define TILKY_PATHFINDER_NUMBER(name) \
        #name, luau::property( \
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : 0.0f; }, \
            [](const ScriptPathfinder& self, const float value) { if (auto* c = self.GetComponent()) c->name = std::max(value, 0.0f); })

        TILKY_PATHFINDER_NUMBER(chaseStep),
        TILKY_PATHFINDER_NUMBER(holdMinSteps),
        TILKY_PATHFINDER_NUMBER(holdMaxSteps),
        TILKY_PATHFINDER_NUMBER(deadzone),
        TILKY_PATHFINDER_NUMBER(swapChance),
        TILKY_PATHFINDER_NUMBER(floatSpeed),
        TILKY_PATHFINDER_NUMBER(floatRatio),
        TILKY_PATHFINDER_NUMBER(pushFriction),
        TILKY_PATHFINDER_NUMBER(stuckTime)
#undef TILKY_PATHFINDER_NUMBER
    );
}
