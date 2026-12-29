// Part of LuaScriptSystem::RegisterComponentBindings (LuaComponentBindings.cpp):
// the Monster AI, Collider, Player Controller and Camera usertypes, split from
// LuaGameplayComponentBindings.cpp only so each part compiles faster.

#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include "Headers/Objects/LuaWrappers.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"
#include "Headers/Runtime/Gameplay/UIButtonSystem.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaRayHit.hpp"

#include <optional>
#include <tuple>

void LuaScriptSystem::RegisterCharacterComponentBindings(luau::state& lua) {
    lua.new_usertype<ScriptMonsterAI>(
        "MonsterAI",

        "isValid", luau::property(&ScriptMonsterAI::IsValid),

        "state", luau::property(
            [](const ScriptMonsterAI& self) { const auto* c = self.GetComponent(); return static_cast<int>(c != nullptr ? c->state : MonsterAIState::IDLE); }),
        "target", luau::property(
            [](const ScriptMonsterAI& self, const luau::this_state state) -> luau::object {
                const auto* c = self.GetComponent();
                if (c == nullptr || c->state != MonsterAIState::CHASING || self.level->GetEntity(c->targetID) == nullptr)
                    return luau::make_object(state, luau::lua_nil);
                return luau::make_object(state, ScriptEntity{self.level, c->targetID});
            }),
        "canSeeTarget", luau::property(
            [](const ScriptMonsterAI& self) {
                const auto* c = self.GetComponent();
                return c != nullptr && MonsterAISystem::CanSee(*self.level, *c, c->targetID);
            }),

#define TILKY_MONSTER_NUMBER(name) \
        #name, luau::property( \
            [](const ScriptMonsterAI& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : 0.0f; }, \
            [](const ScriptMonsterAI& self, const float value) { if (auto* c = self.GetComponent()) c->name = std::max(value, 0.0f); })
#define TILKY_MONSTER_TEXT(name) \
        #name, luau::property( \
            [](const ScriptMonsterAI& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : std::string{}; }, \
            [](const ScriptMonsterAI& self, const std::string& value) { if (auto* c = self.GetComponent()) c->name = value; })
#define TILKY_MONSTER_FLAG(name) \
        #name, luau::property( \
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
        "Hurt", [](const ScriptMonsterAI& self, const luau::optional<ScriptEntity> attacker, const luau::optional<float> damage) {
            if (auto* c = self.GetComponent()) MonsterAISystem::Hurt(*self.level, *c, attacker ? attacker->ownerID : INVALID_ID, damage.value_or(0.0f));
        }
    );

    lua.new_usertype<ScriptCollider>(
        "Collider",

        "offset", luau::property(&ScriptCollider::GetOffset, &ScriptCollider::SetOffset),

        "isValid", luau::property(&ScriptCollider::IsValid),

        "type", luau::property(
            &ScriptCollider::GetType,
            &ScriptCollider::SetType
        ),

        "isActive", luau::property(
            &ScriptCollider::GetIsActive,
            &ScriptCollider::SetIsActive
        ),

        "isTrigger", luau::property(
            &ScriptCollider::GetIsTrigger,
            &ScriptCollider::SetIsTrigger
        ),

        "scale", luau::property(
            &ScriptCollider::GetScale,
            &ScriptCollider::SetScale
        ),

        "stepSize", luau::property(
            &ScriptCollider::GetStepSize,
            &ScriptCollider::SetStepSize
        ),

        "maxSlope", luau::property(
            &ScriptCollider::GetMaxSlope,
            &ScriptCollider::SetMaxSlope
        ),

        "meshFile", luau::property(
            &ScriptCollider::GetMeshFile,
            &ScriptCollider::SetMeshFile
        ),

        "simplify", luau::property(
            &ScriptCollider::GetSimplify,
            &ScriptCollider::SetSimplify
        )
    );

    lua.new_usertype<ScriptPlayerController>(
        "PlayerController",

        "isValid", luau::property(&ScriptPlayerController::IsValid),

        "isActive", luau::property(
            &ScriptPlayerController::GetIsActive,
            &ScriptPlayerController::SetIsActive
        ),

        "speed", luau::property(
            &ScriptPlayerController::GetSpeed,
            &ScriptPlayerController::SetSpeed
        ),

        "runningSpeed", luau::property(
            &ScriptPlayerController::GetRunningSpeed,
            &ScriptPlayerController::SetRunningSpeed
        ),

        "jumpPower", luau::property(
            &ScriptPlayerController::GetJumpPower,
            &ScriptPlayerController::SetJumpPower
        ),

        "viewBob", luau::property(
            &ScriptPlayerController::GetViewBob,
            &ScriptPlayerController::SetViewBob
        ),

        "viewBobAmount", luau::property(
            &ScriptPlayerController::GetViewBobAmount,
            &ScriptPlayerController::SetViewBobAmount
        ),

        "viewBobSpeed", luau::property(
            &ScriptPlayerController::GetViewBobSpeed,
            &ScriptPlayerController::SetViewBobSpeed
        ),

        "eyeHeight", luau::property(
            &ScriptPlayerController::GetEyeHeight,
            &ScriptPlayerController::SetEyeHeight
        ),

        "cameraEntity", luau::property(
            [](const ScriptPlayerController& self, const luau::this_state state) -> luau::object {
                const ID cameraID = self.GetCameraEntityID();
                if (cameraID == INVALID_ENTITY_ID) return luau::make_object(state, luau::lua_nil);
                return luau::make_object(state, ScriptEntity{self.level, cameraID});
            },
            [](const ScriptPlayerController& self, const luau::optional<ScriptEntity> entity) {
                self.SetCameraEntityID(entity && entity->GetEntity() != nullptr ? entity->ownerID : INVALID_ENTITY_ID);
            }
        ),
        "cameraOffset", luau::property(&ScriptPlayerController::GetCameraOffset, &ScriptPlayerController::SetCameraOffset),

        "strafeSpeed", luau::property(
            &ScriptPlayerController::GetStrafeSpeed,
            &ScriptPlayerController::SetStrafeSpeed
        ),

        "runningStrafeSpeed", luau::property(
            &ScriptPlayerController::GetRunningStrafeSpeed,
            &ScriptPlayerController::SetRunningStrafeSpeed
        ),

        "canOnlyRunForwards", luau::property(
            &ScriptPlayerController::GetCanOnlyRunForwards,
            &ScriptPlayerController::SetCanOnlyRunForwards
        ),

        "alwaysRun", luau::property(
            &ScriptPlayerController::GetAlwaysRun,
            &ScriptPlayerController::SetAlwaysRun
        ),

        "canJump", luau::property(
            &ScriptPlayerController::GetCanJump,
            &ScriptPlayerController::SetCanJump
        ),

        "friction", luau::property(
            &ScriptPlayerController::GetFriction,
            &ScriptPlayerController::SetFriction
        ),

        // Old scripts may still set these: movement is Doom's friction now,
        // so they read 0 and writes are ignored.
        "acceleration", luau::property(
            &ScriptPlayerController::GetRemovedRate,
            &ScriptPlayerController::SetRemovedRate
        ),

        "deceleration", luau::property(
            &ScriptPlayerController::GetRemovedRate,
            &ScriptPlayerController::SetRemovedRate
        ),

        "airControl", luau::property(
            &ScriptPlayerController::GetAirControl,
            &ScriptPlayerController::SetAirControl
        ),

        "sensitivityX", luau::property(
            &ScriptPlayerController::GetSensitivityX,
            &ScriptPlayerController::SetSensitivityX
        ),

        "sensitivityY", luau::property(
            &ScriptPlayerController::GetSensitivityY,
            &ScriptPlayerController::SetSensitivityY
        ),

#define TILKY_PLAYER_FIELD(type, name) \
        #name, luau::property( \
            [](const ScriptPlayerController& self) { const auto* c = self.GetComponent(); return c != nullptr ? c->name : type{}; }, \
            [](const ScriptPlayerController& self, const type value) { if (auto* c = self.GetComponent()) c->name = value; })

        TILKY_PLAYER_FIELD(int, airJumps),
        TILKY_PLAYER_FIELD(float, airJumpPower),
        TILKY_PLAYER_FIELD(bool, stayOnSteps),
        TILKY_PLAYER_FIELD(bool, variableJumpHeight),
        TILKY_PLAYER_FIELD(float, shortJumpMultiplier),
        TILKY_PLAYER_FIELD(bool, canCrouch),
        TILKY_PLAYER_FIELD(bool, toggleCrouch),
        TILKY_PLAYER_FIELD(float, crouchHeight),
        TILKY_PLAYER_FIELD(float, crouchSpeed),
        TILKY_PLAYER_FIELD(float, crouchTime),
        TILKY_PLAYER_FIELD(bool, strafeTilt),
        TILKY_PLAYER_FIELD(float, strafeTiltAmount),
        TILKY_PLAYER_FIELD(bool, turnTilt),
        TILKY_PLAYER_FIELD(float, turnTiltAmount),
        TILKY_PLAYER_FIELD(float, tiltSpeed),
        TILKY_PLAYER_FIELD(bool, sideBob),
        TILKY_PLAYER_FIELD(float, sideBobAmount),
        TILKY_PLAYER_FIELD(bool, fallTilt),
        TILKY_PLAYER_FIELD(float, fallTiltAmount),
        TILKY_PLAYER_FIELD(bool, fallSway),
        TILKY_PLAYER_FIELD(float, fallSwayAmount),
        TILKY_PLAYER_FIELD(float, fallSwaySpeed),
        TILKY_PLAYER_FIELD(bool, landingKick),
        TILKY_PLAYER_FIELD(float, landingKickAmount),
        TILKY_PLAYER_FIELD(float, landingKickSpeed),
        TILKY_PLAYER_FIELD(float, fullFallSpeed),
        TILKY_PLAYER_FIELD(bool, runFov),
        TILKY_PLAYER_FIELD(float, runFovAmount),
        TILKY_PLAYER_FIELD(float, runFovSpeed),
        TILKY_PLAYER_FIELD(float, cameraDistance),
        TILKY_PLAYER_FIELD(float, cameraHeight),
        TILKY_PLAYER_FIELD(float, shoulderOffset),
        TILKY_PLAYER_FIELD(bool, cameraCollision),
        TILKY_PLAYER_FIELD(float, turnSpeed),
        TILKY_PLAYER_FIELD(bool, turnBodyWithView),
        TILKY_PLAYER_FIELD(bool, hideOwnBody),
#undef TILKY_PLAYER_FIELD

        "view", luau::property(
            [](const ScriptPlayerController& self) { const auto* c = self.GetComponent(); return c != nullptr ? static_cast<int>(c->view) : 0; },
            [](const ScriptPlayerController& self, const int value) {
                if (auto* c = self.GetComponent()) c->view = value == 1 ? PlayerView::THIRD_PERSON : PlayerView::FIRST_PERSON;
            }),
        "bodyFacing", luau::property(
            [](const ScriptPlayerController& self) { const auto* c = self.GetComponent(); return c != nullptr ? static_cast<int>(c->bodyFacing) : 0; },
            [](const ScriptPlayerController& self, const int value) {
                if (auto* c = self.GetComponent()) c->bodyFacing = value == 1 ? PlayerBodyFacing::MOVEMENT : PlayerBodyFacing::CAMERA;
            }),

// By the name of a row of the player's first Flipbook, "" = none.
#define TILKY_PLAYER_ANIMATION(name, field) \
        name, luau::property( \
            [](const ScriptPlayerController& self) { return self.GetAnimation(&PlayerAnimations::field); }, \
            [](const ScriptPlayerController& self, const std::string& row) { self.SetAnimation(&PlayerAnimations::field, row, name); })

        TILKY_PLAYER_ANIMATION("idleAnimation", idle),
        TILKY_PLAYER_ANIMATION("walkAnimation", walk),
        TILKY_PLAYER_ANIMATION("runAnimation", run),
        TILKY_PLAYER_ANIMATION("crouchAnimation", crouch),
        TILKY_PLAYER_ANIMATION("crouchWalkAnimation", crouchWalk),
        TILKY_PLAYER_ANIMATION("jumpAnimation", jump),
        TILKY_PLAYER_ANIMATION("fallAnimation", fall),
        TILKY_PLAYER_ANIMATION("interactAnimation", interact),
#undef TILKY_PLAYER_ANIMATION

        "isCrouching", luau::property([](const ScriptPlayerController& self) {
            const auto* c = self.GetComponent();
            return c != nullptr && c->crouchAmount > 0.0f;
        }),

        "velocity", luau::property(&ScriptPlayerController::GetVelocity),
        "currentSpeed", luau::property(&ScriptPlayerController::GetCurrentSpeed),
        "currentEyeHeight", luau::property(&ScriptPlayerController::GetCurrentEyeHeight)
    );

    lua.new_usertype<ScriptCamera>(
        "Camera",

        "isValid", luau::property(&ScriptCamera::IsValid),

        "isActive", luau::property(
            &ScriptCamera::GetIsActive,
            &ScriptCamera::SetIsActive
        ),

        "yaw", luau::property(
            &ScriptCamera::GetYaw,
            &ScriptCamera::SetYaw
        ),

        "pitch", luau::property(
            &ScriptCamera::GetPitch,
            &ScriptCamera::SetPitch
        ),

        "fov", luau::property(
            &ScriptCamera::GetFov,
            &ScriptCamera::SetFov
        ),

        "aspectRatio", luau::property(
            &ScriptCamera::GetAspectRatio,
            &ScriptCamera::SetAspectRatio
        ),

        "nearPlane", luau::property(
            &ScriptCamera::GetNearPlane,
            &ScriptCamera::SetNearPlane
        ),

        "farPlane", luau::property(
            &ScriptCamera::GetFarPlane,
            &ScriptCamera::SetFarPlane
        ),

        "viewModelFov", luau::property(
            &ScriptCamera::GetViewModelFov,
            &ScriptCamera::SetViewModelFov
        ),

        "viewModelDrawOrder", luau::property(
            &ScriptCamera::GetViewModelDrawOrder,
            &ScriptCamera::SetViewModelDrawOrder
        ),

        "positionOffset", luau::property(
            &ScriptCamera::GetPositionOffset,
            &ScriptCamera::SetPositionOffset
        ),

        "rotationOffset", luau::property(
            &ScriptCamera::GetRotationOffset,
            &ScriptCamera::SetRotationOffset
        ),

        "forward", luau::property(&ScriptCamera::GetForward),
        "target", luau::property(&ScriptCamera::GetTarget),

        "Raycast", [](luau::this_state state, const ScriptCamera& self, const luau::optional<float> length,
                      const luau::optional<bool> requireCollider, const luau::optional<int> rayType,
                      const LuaRayHit::TagNames& requiredTags, const LuaRayHit::TagNames& ignoredTags) -> luau::object {
            const ComponentCamera* camera = self.GetComponent();
            if (camera == nullptr) return luau::make_object(state, luau::lua_nil);

            return LuaRayHit::ToLua(state, *self.level, GameFunctions::Raycast(
                *self.level,
                PlayerCamera::AimPosition(*self.level, *camera),
                self.GetViewForward(),
                length.value_or(camera->farPlane),
                self.GetBodyID(),
                requireCollider.value_or(false),
                LuaRayHit::ToRayType(rayType, "Camera:Raycast"),
                LuaRayHit::ToTagFilter(requiredTags, ignoredTags)
            ));
        },

        "GetEyePosition", &ScriptCamera::GetEyePosition,

        "ViewModelToWorld", &ScriptCamera::ViewModelToWorld,

        "WorldToScreen", [](luau::this_state state, const ScriptCamera& self, const Vector3& point) -> luau::object {
            const std::optional<Vector2> screen = self.WorldToScreen(point);
            if (!screen.has_value()) return luau::make_object(state, luau::lua_nil);
            return luau::make_object(state, *screen);
        },

        "ScreenToRay", [](const ScriptCamera& self, const float x, const float y) {
            return std::make_tuple(self.GetDrawnEyePosition(), self.ScreenToDirection(x, y));
        }
    );
}
