// Part of LuaScriptSystem::RegisterComponentBindings (LuaComponentBindings.cpp):
// the gameplay component usertypes, in their own file only so each part
// compiles faster.

#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "sol/sol.hpp"

#include "Headers/Objects/LuaWrappers.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"
#include "Headers/Runtime/Gameplay/UIButtonSystem.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaRayHit.hpp"

#include <optional>
#include <tuple>

void LuaScriptSystem::RegisterGameplayComponentBindings(sol::state& lua) {
    lua.new_usertype<ScriptRigidbody>(
        "Rigidbody",

        "isValid", sol::property(&ScriptRigidbody::IsValid),

        "isGrounded", sol::property(
          &ScriptRigidbody::GetIsGrounded,
          &ScriptRigidbody::SetIsGrounded
        ),

        "isStatic", sol::property(
            &ScriptRigidbody::GetIsStatic,
            &ScriptRigidbody::SetIsStatic
        ),

        "mass", sol::property(
            &ScriptRigidbody::GetMass,
            &ScriptRigidbody::SetMass
        ),

        "gravityScale", sol::property(
            &ScriptRigidbody::GetGravityScale,
            &ScriptRigidbody::SetGravityScale
        ),

        "friction", sol::property(
            &ScriptRigidbody::GetFriction,
            &ScriptRigidbody::SetFriction
        ),

        "velocity", sol::property(
            &ScriptRigidbody::GetVelocity,
            &ScriptRigidbody::SetVelocity
        ),

        "AddVelocity", &ScriptRigidbody::AddVelocity,
        "AddImpulse", &ScriptRigidbody::AddImpulse,
        "Stop", &ScriptRigidbody::Stop
    );

    lua.new_usertype<ScriptModel>(
        "Model",

        "offset", sol::property(&ScriptModel::GetOffset, &ScriptModel::SetOffset),

        "isValid", sol::property(&ScriptModel::IsValid),

        "fileName", sol::property(
            &ScriptModel::GetFileName,
            &ScriptModel::SetFileName
        ),

        "color", sol::property(&ScriptModel::GetColor, &ScriptModel::SetColor),

        "ClearFileName", &ScriptModel::ClearFileName
    );

#define TILKY_EMITTER_FIELD(name) \
        #name, sol::property( \
            [](const ScriptParticleEmitter& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : ComponentParticleEmitter{}.name; }, \
            [](const ScriptParticleEmitter& self, const decltype(ComponentParticleEmitter::name)& value) { if (auto* c = self.GetComponent()) c->name = value; })

    lua.new_usertype<ScriptParticleEmitter>(
        "ParticleEmitter",

        "isValid", sol::property(&ScriptParticleEmitter::IsValid),
        "isPlaying", sol::property([](const ScriptParticleEmitter& self) { const auto* c = self.GetComponent(); return c != nullptr && c->clock.playing; }),

        TILKY_EMITTER_FIELD(isActive), TILKY_EMITTER_FIELD(rate), TILKY_EMITTER_FIELD(burstMin), TILKY_EMITTER_FIELD(burstMax),
        TILKY_EMITTER_FIELD(offset), TILKY_EMITTER_FIELD(direction), TILKY_EMITTER_FIELD(spread),
        TILKY_EMITTER_FIELD(speedMin), TILKY_EMITTER_FIELD(speedMax), TILKY_EMITTER_FIELD(gravity), TILKY_EMITTER_FIELD(drag),
        TILKY_EMITTER_FIELD(loop), TILKY_EMITTER_FIELD(duration),
        TILKY_EMITTER_FIELD(lifetimeMin), TILKY_EMITTER_FIELD(lifetimeMax),
        TILKY_EMITTER_FIELD(sizeMin), TILKY_EMITTER_FIELD(sizeMax), TILKY_EMITTER_FIELD(sizeEnd),
        TILKY_EMITTER_FIELD(colorStart), TILKY_EMITTER_FIELD(colorEnd), TILKY_EMITTER_FIELD(bounciness),

        "Play", [](const ScriptParticleEmitter& self) { if (auto* c = self.GetComponent()) ParticleSystem::PlayEmitter(*c); },
        "Stop", [](const ScriptParticleEmitter& self) { if (auto* c = self.GetComponent()) ParticleSystem::StopEmitter(*c); },
        "Emit", [](const ScriptParticleEmitter& self, const sol::optional<int> count, const sol::optional<Vector3> position, const sol::optional<Vector3> direction) -> int {
            const ComponentParticleEmitter* c = self.GetComponent();
            if (c == nullptr || !c->isActive) return 0;
            const Vector3 at = position.value_or(self.level->transforms.Get(c->ownerID)->LocalToWorld(c->offset));
            return ParticleSystem::Emit(*self.level, *c, at, direction.value_or(Vector3{0.0f, 0.0f, 0.0f}), count.value_or(-1));
        }
    );

#undef TILKY_EMITTER_FIELD

    lua.new_usertype<ScriptFlipbook>(
        "Flipbook",

        "isValid", sol::property(&ScriptFlipbook::IsValid),
        "isPlaying", sol::property(&ScriptFlipbook::IsPlaying),

        "flipbookFileName", sol::property(
            &ScriptFlipbook::GetFlipbookFileName,
            &ScriptFlipbook::SetFlipbookFileName
        ),

        "speed", sol::property(&ScriptFlipbook::GetSpeed, &ScriptFlipbook::SetSpeed),

        "Play", [](const ScriptFlipbook& self, const sol::optional<std::string>& fileName,
                   const sol::optional<bool> restart) {
            self.Play(fileName.value_or(""), restart.value_or(false));
        },
        "Pause", &ScriptFlipbook::Pause,
        "Resume", &ScriptFlipbook::Resume,
        "Stop", &ScriptFlipbook::Stop,
        "SetFrame", &ScriptFlipbook::SetFrame,
        "GetFrame", &ScriptFlipbook::GetFrame
    );

    lua.new_usertype<ScriptPathfinder>(
        "Pathfinder",

        "isValid", sol::property(&ScriptPathfinder::IsValid),
        "isActive", sol::property(&ScriptPathfinder::GetIsActive, &ScriptPathfinder::SetIsActive),
        "hasArrived", sol::property(&ScriptPathfinder::GetHasArrived),

        "input", sol::property(&ScriptPathfinder::GetInput),
        "destination", sol::property(&ScriptPathfinder::GetDestination),
        "target", sol::property(
            [](const ScriptPathfinder& self, const sol::this_state state) -> sol::object {
                const ID targetID = self.GetTargetID();
                if (targetID == INVALID_ENTITY_ID) return sol::make_object(state, sol::lua_nil);
                return sol::make_object(state, ScriptEntity{self.level, targetID});
            }
        ),
        "offset", sol::property(&ScriptPathfinder::GetOffset, &ScriptPathfinder::SetOffset),

        "speed", sol::property(&ScriptPathfinder::GetSpeed, &ScriptPathfinder::SetSpeed),
        "range", sol::property(&ScriptPathfinder::GetRange, &ScriptPathfinder::SetRange),
        "isAirEntity", sol::property(&ScriptPathfinder::GetIsAirEntity, &ScriptPathfinder::SetIsAirEntity),
        "isRangedEntity", sol::property(&ScriptPathfinder::GetIsRangedEntity, &ScriptPathfinder::SetIsRangedEntity),

        "SetDestination", &ScriptPathfinder::SetDestination,
        "SetTarget", [](const ScriptPathfinder& self, const ScriptEntity& target, const sol::optional<Vector3> offset) {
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

        "isMoving", sol::property(&ScriptPathfinder::GetIsMoving),
        "isStuck", sol::property(&ScriptPathfinder::GetIsStuck),
        "holdTimeLeft", sol::property(&ScriptPathfinder::GetHoldTimeLeft),
        "moveDirection", sol::property(&ScriptPathfinder::GetMoveDirection),

        "keepMovingInRange", sol::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr && c->KeepsMovingInRange(); },
            [](const ScriptPathfinder& self, const bool on) { if (auto* c = self.GetComponent()) c->SetFlag(ComponentPathfinder::KEEP_MOVING_IN_RANGE, on); }),
        "canDropOff", sol::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr && c->CanDropOff(); },
            [](const ScriptPathfinder& self, const bool on) { if (auto* c = self.GetComponent()) c->SetFlag(ComponentPathfinder::CAN_DROP_OFF, on); }),
        "opensDoors", sol::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr && c->OpensDoors(); },
            [](const ScriptPathfinder& self, const bool on) { if (auto* c = self.GetComponent()) c->SetFlag(ComponentPathfinder::OPENS_DOORS, on); }),
        "facing", sol::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr ? static_cast<int>(c->facing) : 0; },
            [](const ScriptPathfinder& self, const int value) { if (auto* c = self.GetComponent()) c->facing = static_cast<PathfinderFacing>(std::clamp(value, 0, 2)); }),
        "turning", sol::property(
            [](const ScriptPathfinder& self) { const auto* c = self.GetComponent(); return c != nullptr ? static_cast<int>(c->turning) : 0; },
            [](const ScriptPathfinder& self, const int value) { if (auto* c = self.GetComponent()) c->turning = static_cast<PathfinderTurning>(std::clamp(value, 0, 1)); }),

#define TILKY_PATHFINDER_NUMBER(name) \
        #name, sol::property( \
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
