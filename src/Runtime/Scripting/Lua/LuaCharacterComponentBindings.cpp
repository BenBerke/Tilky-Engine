// Part of LuaScriptSystem::RegisterComponentBindings (LuaComponentBindings.cpp):
// the Monster AI, Collider, Player Controller and Camera usertypes, split from
// LuaGameplayComponentBindings.cpp only so each part compiles faster.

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

void LuaScriptSystem::RegisterCharacterComponentBindings(sol::state& lua) {
    lua.new_usertype<ScriptMonsterAI>(
        "MonsterAI",

        "isValid", sol::property(&ScriptMonsterAI::IsValid),

        "state", sol::property(
            [](const ScriptMonsterAI& self) { const auto* c = self.GetComponent(); return static_cast<int>(c != nullptr ? c->state : MonsterAIState::IDLE); }),
        "target", sol::property(
            [](const ScriptMonsterAI& self, const sol::this_state state) -> sol::object {
                const auto* c = self.GetComponent();
                if (c == nullptr || c->state != MonsterAIState::CHASING || self.level->GetEntity(c->targetID) == nullptr)
                    return sol::make_object(state, sol::lua_nil);
                return sol::make_object(state, ScriptEntity{self.level, c->targetID});
            }),
        "canSeeTarget", sol::property(
            [](const ScriptMonsterAI& self) {
                const auto* c = self.GetComponent();
                return c != nullptr && MonsterAISystem::CanSee(*self.level, *c, c->targetID);
            }),

#define TILKY_MONSTER_NUMBER(name) \
        #name, sol::property( \
            [](const ScriptMonsterAI& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : 0.0f; }, \
            [](const ScriptMonsterAI& self, const float value) { if (auto* c = self.GetComponent()) c->name = std::max(value, 0.0f); })
#define TILKY_MONSTER_TEXT(name) \
        #name, sol::property( \
            [](const ScriptMonsterAI& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : std::string{}; }, \
            [](const ScriptMonsterAI& self, const std::string& value) { if (auto* c = self.GetComponent()) c->name = value; })
#define TILKY_MONSTER_FLAG(name) \
        #name, sol::property( \
            [](const ScriptMonsterAI& self) { const auto* c = self.GetComponent(); return c != nullptr && c->name; }, \
            [](const ScriptMonsterAI& self, const bool value) { if (auto* c = self.GetComponent()) c->name = value; })

        TILKY_MONSTER_FLAG(isActive),
        TILKY_MONSTER_NUMBER(health),
        TILKY_MONSTER_TEXT(walkFlipbook),
        TILKY_MONSTER_TEXT(attackFlipbook),
        TILKY_MONSTER_TEXT(dieFlipbook),
        TILKY_MONSTER_NUMBER(sightFov),
        TILKY_MONSTER_NUMBER(sightRange),
        TILKY_MONSTER_NUMBER(nearRange),
        TILKY_MONSTER_NUMBER(lookInterval),
        TILKY_MONSTER_NUMBER(chaseStep),
        TILKY_MONSTER_NUMBER(reactionTime),
        TILKY_MONSTER_NUMBER(meleeRange),
        TILKY_MONSTER_NUMBER(missileMinRange),
        TILKY_MONSTER_NUMBER(missileMaxRange),
        TILKY_MONSTER_NUMBER(missileDistanceOffset),
        TILKY_MONSTER_NUMBER(missileDistanceScale),
        TILKY_MONSTER_NUMBER(missileDistanceCap),
        TILKY_MONSTER_NUMBER(attackPause),
        TILKY_MONSTER_NUMBER(painChance),
        TILKY_MONSTER_NUMBER(painPause),
        TILKY_MONSTER_NUMBER(targetLockTime),
        TILKY_MONSTER_NUMBER(activeChance),
        TILKY_MONSTER_FLAG(hasMelee),
        TILKY_MONSTER_FLAG(hasMissile),
        TILKY_MONSTER_FLAG(hearing),
        TILKY_MONSTER_FLAG(ambush),
        TILKY_MONSTER_FLAG(aggressive),
        TILKY_MONSTER_FLAG(infights),
        TILKY_MONSTER_FLAG(drivePathfinder),
        TILKY_MONSTER_FLAG(faceTargetOnAttack),
#undef TILKY_MONSTER_NUMBER
#undef TILKY_MONSTER_TEXT
#undef TILKY_MONSTER_FLAG

        "Wake", [](const ScriptMonsterAI& self, const ScriptEntity& target) {
            if (auto* c = self.GetComponent()) MonsterAISystem::Wake(*self.level, *c, target.ownerID);
        },
        "Sleep", [](const ScriptMonsterAI& self) {
            if (auto* c = self.GetComponent()) MonsterAISystem::Sleep(*self.level, *c);
        },
        "Hurt", [](const ScriptMonsterAI& self, const sol::optional<ScriptEntity> attacker, const sol::optional<float> damage) {
            if (auto* c = self.GetComponent()) MonsterAISystem::Hurt(*self.level, *c, attacker ? attacker->ownerID : INVALID_ID, damage.value_or(0.0f));
        }
    );

    lua.new_usertype<ScriptCollider>(
        "Collider",

        "offset", sol::property(&ScriptCollider::GetOffset, &ScriptCollider::SetOffset),

        "isValid", sol::property(&ScriptCollider::IsValid),

        "type", sol::property(
            &ScriptCollider::GetType,
            &ScriptCollider::SetType
        ),

        "isActive", sol::property(
            &ScriptCollider::GetIsActive,
            &ScriptCollider::SetIsActive
        ),

        "isTrigger", sol::property(
            &ScriptCollider::GetIsTrigger,
            &ScriptCollider::SetIsTrigger
        ),

        "scale", sol::property(
            &ScriptCollider::GetScale,
            &ScriptCollider::SetScale
        ),

        "stepSize", sol::property(
            &ScriptCollider::GetStepSize,
            &ScriptCollider::SetStepSize
        ),

        "maxSlope", sol::property(
            &ScriptCollider::GetMaxSlope,
            &ScriptCollider::SetMaxSlope
        )
    );

    lua.new_usertype<ScriptPlayerController>(
        "PlayerController",

        "isValid", sol::property(&ScriptPlayerController::IsValid),

        "isActive", sol::property(
            &ScriptPlayerController::GetIsActive,
            &ScriptPlayerController::SetIsActive
        ),

        "speed", sol::property(
            &ScriptPlayerController::GetSpeed,
            &ScriptPlayerController::SetSpeed
        ),

        "runningSpeed", sol::property(
            &ScriptPlayerController::GetRunningSpeed,
            &ScriptPlayerController::SetRunningSpeed
        ),

        "jumpPower", sol::property(
            &ScriptPlayerController::GetJumpPower,
            &ScriptPlayerController::SetJumpPower
        ),

        "viewBob", sol::property(
            &ScriptPlayerController::GetViewBob,
            &ScriptPlayerController::SetViewBob
        ),

        "viewBobAmount", sol::property(
            &ScriptPlayerController::GetViewBobAmount,
            &ScriptPlayerController::SetViewBobAmount
        ),

        "viewBobSpeed", sol::property(
            &ScriptPlayerController::GetViewBobSpeed,
            &ScriptPlayerController::SetViewBobSpeed
        ),

        "eyeHeight", sol::property(
            &ScriptPlayerController::GetEyeHeight,
            &ScriptPlayerController::SetEyeHeight
        ),

        "strafeSpeed", sol::property(
            &ScriptPlayerController::GetStrafeSpeed,
            &ScriptPlayerController::SetStrafeSpeed
        ),

        "runningStrafeSpeed", sol::property(
            &ScriptPlayerController::GetRunningStrafeSpeed,
            &ScriptPlayerController::SetRunningStrafeSpeed
        ),

        "canOnlyRunForwards", sol::property(
            &ScriptPlayerController::GetCanOnlyRunForwards,
            &ScriptPlayerController::SetCanOnlyRunForwards
        ),

        "alwaysRun", sol::property(
            &ScriptPlayerController::GetAlwaysRun,
            &ScriptPlayerController::SetAlwaysRun
        ),

        "canJump", sol::property(
            &ScriptPlayerController::GetCanJump,
            &ScriptPlayerController::SetCanJump
        ),

        "friction", sol::property(
            &ScriptPlayerController::GetFriction,
            &ScriptPlayerController::SetFriction
        ),

        // Old scripts may still set these: movement is Doom's friction now,
        // so they read 0 and writes are ignored.
        "acceleration", sol::property(
            &ScriptPlayerController::GetRemovedRate,
            &ScriptPlayerController::SetRemovedRate
        ),

        "deceleration", sol::property(
            &ScriptPlayerController::GetRemovedRate,
            &ScriptPlayerController::SetRemovedRate
        ),

        "airControl", sol::property(
            &ScriptPlayerController::GetAirControl,
            &ScriptPlayerController::SetAirControl
        ),

        "sensitivityX", sol::property(
            &ScriptPlayerController::GetSensitivityX,
            &ScriptPlayerController::SetSensitivityX
        ),

        "sensitivityY", sol::property(
            &ScriptPlayerController::GetSensitivityY,
            &ScriptPlayerController::SetSensitivityY
        ),

        "velocity", sol::property(&ScriptPlayerController::GetVelocity),
        "currentSpeed", sol::property(&ScriptPlayerController::GetCurrentSpeed),
        "currentEyeHeight", sol::property(&ScriptPlayerController::GetCurrentEyeHeight)
    );

    lua.new_usertype<ScriptCamera>(
        "Camera",

        "isValid", sol::property(&ScriptCamera::IsValid),

        "isActive", sol::property(
            &ScriptCamera::GetIsActive,
            &ScriptCamera::SetIsActive
        ),

        "yaw", sol::property(
            &ScriptCamera::GetYaw,
            &ScriptCamera::SetYaw
        ),

        "pitch", sol::property(
            &ScriptCamera::GetPitch,
            &ScriptCamera::SetPitch
        ),

        "fov", sol::property(
            &ScriptCamera::GetFov,
            &ScriptCamera::SetFov
        ),

        "aspectRatio", sol::property(
            &ScriptCamera::GetAspectRatio,
            &ScriptCamera::SetAspectRatio
        ),

        "nearPlane", sol::property(
            &ScriptCamera::GetNearPlane,
            &ScriptCamera::SetNearPlane
        ),

        "farPlane", sol::property(
            &ScriptCamera::GetFarPlane,
            &ScriptCamera::SetFarPlane
        ),

        "forward", sol::property(&ScriptCamera::GetForward),
        "target", sol::property(&ScriptCamera::GetTarget),

        "Raycast", [](sol::this_state state, const ScriptCamera& self, const sol::optional<float> length,
                      const sol::optional<bool> requireCollider, const sol::optional<int> rayType) -> sol::object {
            const ComponentCamera* camera = self.GetComponent();
            if (camera == nullptr) return sol::make_object(state, sol::lua_nil);

            return LuaRayHit::ToLua(state, *self.level, GameFunctions::Raycast(
                *self.level,
                self.GetEyePosition(),
                self.GetViewForward(),
                length.value_or(camera->farPlane),
                self.ownerID,
                requireCollider.value_or(false),
                LuaRayHit::ToRayType(rayType, "Camera:Raycast")
            ));
        },

        "GetEyePosition", &ScriptCamera::GetEyePosition,

        "WorldToScreen", [](sol::this_state state, const ScriptCamera& self, const Vector3& point) -> sol::object {
            const std::optional<Vector2> screen = self.WorldToScreen(point);
            if (!screen.has_value()) return sol::make_object(state, sol::lua_nil);
            return sol::make_object(state, *screen);
        },

        "ScreenToRay", [](const ScriptCamera& self, const float x, const float y) {
            return std::make_tuple(self.GetEyePosition(), self.ScreenToDirection(x, y));
        }
    );
}
