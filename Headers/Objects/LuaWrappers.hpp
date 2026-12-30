//
// Created by berke on 5/15/2026.
//

#ifndef TILKY_ENGINE_WRAPPERS_HPP
#define TILKY_ENGINE_WRAPPERS_HPP

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <tuple>
#include <vector>

#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"
#include <spdlog/spdlog.h>

#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Geometry/Geometry.hpp"
#include "Headers/TagRegistry.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/FlipbookAsset.hpp"
#include "Headers/Runtime/Renderer/ModelRig.hpp"
#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"
#include "Headers/Runtime/Gameplay/PlayerCamera.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptRuntime.hpp"
#include "Headers/Runtime/Gameplay/FlipbookSystem.hpp"
#include "Headers/Runtime/Gameplay/ModelAnimationSystem.hpp"
#include "Headers/Runtime/Gameplay/PathfinderSystem.hpp"
#include "Headers/Runtime/Gameplay/MonsterAISystem.hpp"
#include "Headers/Runtime/Gameplay/ParticleSystem.hpp"
#include "Headers/Runtime/RuntimeEditor/EditorFunctions.hpp"

// ---------------------------------------------------------
// Audio Source
// ---------------------------------------------------------

struct ScriptAudioSource {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's AudioSources this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentAudioSource* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;

        return level->audioSources.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] Vector3 GetOffset() const {
        const ComponentAudioSource* component = GetComponent();
        if (component == nullptr) return {0.0f, 0.0f, 0.0f};
        return component->offset;
    }

    void SetOffset(const Vector3& offset) const {
        ComponentAudioSource* component = GetComponent();
        if (component == nullptr) return;
        component->offset = offset;
    }

    [[nodiscard]] std::string GetName() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return {};

        return audio->name;
    }

    [[nodiscard]] std::string GetSoundFileName() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return {};

        return audio->soundFileName;
    }

    void SetSoundFileName(const std::string& fileName) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->soundFileName = fileName;
    }

    void ClearSoundFileName() const {
        SetSoundFileName("");
    }

    [[nodiscard]] float GetPitch() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return 1.0f;

        return audio->pitch;
    }

    void SetPitch(const float pitch) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->pitch = pitch;
        audio->SetSourcePitch(pitch);
    }

    [[nodiscard]] float GetGain() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return 1.0f;

        return audio->gain;
    }

    void SetGain(const float gain) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->gain = gain;
        audio->SetSourceGain(gain);
    }

    [[nodiscard]] bool GetLooping() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return false;

        return audio->looping;
    }

    void SetLooping(const bool looping) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->looping = looping;
        audio->SetSourceLooping(looping);
    }

    [[nodiscard]] bool GetPlayOnStart() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return false;

        return audio->playOnStart;
    }

    void SetPlayOnStart(const bool playOnStart) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->playOnStart = playOnStart;
    }

    [[nodiscard]] float GetReferenceDistance() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return 1.0f;

        return audio->referenceDistance;
    }

    void SetReferenceDistance(const float distance) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->referenceDistance = distance;
        audio->SetSourceReferenceDistance(distance);
    }

    [[nodiscard]] float GetMaxDistance() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return 10000.0f;

        return audio->maxDistance;
    }

    void SetMaxDistance(const float distance) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->maxDistance = distance;
        audio->SetSourceMaxDistance(distance);
    }

    [[nodiscard]] float GetRollOffFactor() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return 1.0f;

        return audio->rollOffFactor;
    }

    void SetRollOffFactor(const float factor) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->rollOffFactor = factor;
        audio->SetSourceRollOffFactor(factor);
    }

    [[nodiscard]] float GetInnerConeAngle() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return 360.0f;

        return audio->innerConeAngle;
    }

    void SetInnerConeAngle(const float angle) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->innerConeAngle = angle;
        audio->SetSourceInnerConeAngle(angle);
    }

    [[nodiscard]] float GetOuterConeAngle() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return 360.0f;

        return audio->outerConeAngle;
    }

    void SetOuterConeAngle(const float angle) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->outerConeAngle = angle;
        audio->SetSourceOuterConeAngle(angle);
    }

    [[nodiscard]] float GetOuterGain() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return 0.0f;

        return audio->outerGain;
    }

    void SetOuterGain(const float gain) const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->outerGain = gain;
        audio->SetSourceOuterGain(gain);
    }

    void PlaySound() const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->PlaySound();
    }

    void StopSound() const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->StopSound();
    }

    void PauseSound() const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->PauseSound();
    }

    void ResumeSound() const {
        ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->ResumeSound();
    }

    [[nodiscard]] bool IsPlaying() const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return false;

        return audio->IsPlaying();
    }

    void SetSourcePosition(const Vector3& position) const {
        const ComponentAudioSource* audio = GetComponent();
        if (audio == nullptr) return;

        audio->SetSourcePosition(position);
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Transform
// ---------------------------------------------------------

struct ScriptTransform {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);

    [[nodiscard]] ComponentTransform* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        // A child is brought along with a parent moved earlier this frame,
        // so what a script reads or writes is where it really is.
        if (level->anyEntityParented) level->SyncEntityToParent(ownerID);
        return level->transforms.Get(ownerID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    // Relative to the parent (Entity:SetParent); the world values without one.
    [[nodiscard]] Level::LocalTransform GetLocal() const {
        if (GetComponent() == nullptr) return {};
        return level->GetEntityLocalTransform(ownerID);
    }

    void SetLocal(const Level::LocalTransform& local) const {
        if (GetComponent() == nullptr) return;
        level->SetEntityLocalTransform(ownerID, local);
    }

    [[nodiscard]] Vector3 GetLocalPosition() const { return GetLocal().position; }
    void SetLocalPosition(const Vector3& position) const {
        if (GetComponent() == nullptr) return;
        Level::LocalTransform local = GetLocal();
        local.position = position;
        SetLocal(local);
    }

    [[nodiscard]] Vector4 GetLocalRotation() const {
        const Quaternion rotation = GetLocal().rotation;
        return {rotation.x, rotation.y, rotation.z, rotation.w};
    }
    void SetLocalRotation(const Vector4& rotation) const {
        if (GetComponent() == nullptr) return;
        Level::LocalTransform local = GetLocal();
        local.rotation = Quaternion{rotation.x, rotation.y, rotation.z, rotation.w}.Normalized();
        SetLocal(local);
    }

    [[nodiscard]] Vector3 GetLocalScale() const { return GetLocal().scale; }
    void SetLocalScale(const Vector3& scale) const {
        if (GetComponent() == nullptr) return;
        Level::LocalTransform local = GetLocal();
        local.scale = scale;
        SetLocal(local);
    }

    [[nodiscard]] Vector3 GetPosition() const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return {0.0f, 0.0f, 0.0f};
        return transform->position;
    }

    void SetPosition(const Vector3& position) const {
        ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->SetPosition(position);
    }

    void AddPosition(const Vector3& position) const {
        ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->AddPosition(position);
    }

    [[nodiscard]] Vector3 GetScale() const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return {0.0f, 0.0f, 0.0f};
        return transform->scale;
    }

    void SetScale(const Vector3& scale) const {
        ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->scale = scale;
        transform->isDirty = true;
    }

    [[nodiscard]] float GetRelativeHeight() const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return 0.0f;
        return transform->relativeHeight;
    }

    void SetRelativeHeight(const float height) const {
        ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->relativeHeight = height;
    }

    [[nodiscard]] int GetHeightMode() const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return static_cast<int>(HeightMode::FREE);
        return static_cast<int>(transform->heightMode);
    }

    // Out-of-range values are Free.
    void SetHeightMode(const int mode) const {
        ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->heightMode = mode >= static_cast<int>(HeightMode::FREE) && mode <= static_cast<int>(HeightMode::CEILING)
            ? static_cast<HeightMode>(mode)
            : HeightMode::FREE;
        transform->isDirty = true;
    }

    [[nodiscard]] int GetSectorIndex() const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return -1;
        return transform->sectorIndex;
    }

    [[nodiscard]] bool GetIsDirty() const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return false;
        return transform->isDirty;
    }

    void SetIsDirty(const bool dirty) const {
        ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->isDirty = dirty;
    }

    [[nodiscard]] Vector4 GetRotation() const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return {0.0f, 0.0f, 0.0f, 1.0f};


        return {transform->rotation.x, transform->rotation.y, transform->rotation.z, transform->rotation.w};
    }

    void SetRotation(const Vector4& rotation) const {
        ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;

        transform->rotation = Quaternion{rotation.x, rotation.y, rotation.z, rotation.w}.Normalized();

        transform->isDirty = true;
    }

    // Turns the entity so its local +Z faces point. Does nothing if point is
    // on top of the entity.
    void LookAt(const Vector3& point, const bool yawOnly) const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;

        LookDirection(point - transform->position, yawOnly);
    }

    // Turns the entity so its local +Z faces along direction. Does nothing
    // for a direction with nothing to face.
    void LookDirection(const Vector3& direction, const bool yawOnly) const {
        ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return;

        if (!QuaternionMath::LookRotation(direction, yawOnly, transform->rotation)) return;

        transform->isDirty = true;
    }

    // ---- Directions, from rotation ----
    // Right is local -X: with +Z ahead and +Y up, that is the screen's right
    // (see Matrix4::LookAt), and the way the player strafes with D.

    [[nodiscard]] Vector3 GetForward() const {
        return RotateLocal(QuaternionMath::LocalForward());
    }

    [[nodiscard]] Vector3 GetRight() const {
        return RotateLocal({-1.0f, 0.0f, 0.0f});
    }

    [[nodiscard]] Vector3 GetUp() const {
        return RotateLocal({0.0f, 1.0f, 0.0f});
    }

    // ---- Distance / direction to a point ----
    // The 2D versions ignore height (y). Directions are unit length, or zero
    // when the point is on top of this transform.

    [[nodiscard]] float DistanceTo(const Vector3& point) const {
        return Vector3Math::Length(point - GetPosition());
    }

    [[nodiscard]] float DistanceTo2D(const Vector3& point) const {
        Vector3 delta = point - GetPosition();
        delta.y = 0.0f;
        return Vector3Math::Length(delta);
    }

    [[nodiscard]] Vector3 DirectionTo(const Vector3& point) const {
        return Vector3Math::Normalized(point - GetPosition());
    }

    [[nodiscard]] Vector3 DirectionTo2D(const Vector3& point) const {
        Vector3 delta = point - GetPosition();
        delta.y = 0.0f;
        return Vector3Math::Normalized(delta);
    }

private:
    [[nodiscard]] Vector3 RotateLocal(const Vector3& local) const {
        const ComponentTransform* transform = GetComponent();
        if (transform == nullptr) return local;
        return QuaternionMath::Rotate(transform->rotation, local);
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Sprite
// ---------------------------------------------------------

struct ScriptSprite {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Sprites this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    static constexpr int TEXTURE_SLOT_COUNT = 8;

    static constexpr int SLOT_N  = 0;
    static constexpr int SLOT_NE = 1;
    static constexpr int SLOT_E  = 2;
    static constexpr int SLOT_SE = 3;
    static constexpr int SLOT_S  = 4;
    static constexpr int SLOT_SW = 5;
    static constexpr int SLOT_W  = 6;
    static constexpr int SLOT_NW = 7;

    [[nodiscard]] ComponentSprite* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;

        return level->sprites.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] Vector3 GetOffset() const {
        const ComponentSprite* component = GetComponent();
        if (component == nullptr) return {0.0f, 0.0f, 0.0f};
        return component->offset;
    }

    void SetOffset(const Vector3& offset) const {
        ComponentSprite* component = GetComponent();
        if (component == nullptr) return;
        component->offset = offset;
    }

    [[nodiscard]] static bool IsValidSlot(const int slot) {
        return slot >= 0 && slot < TEXTURE_SLOT_COUNT;
    }

    [[nodiscard]] bool GetIsActive() const {
        const ComponentSprite* sprite = GetComponent();
        return sprite != nullptr && sprite->isActive;
    }

    void SetIsActive(const bool active) const {
        ComponentSprite* sprite = GetComponent();
        if (sprite == nullptr) return;
        sprite->isActive = active;
    }

    [[nodiscard]] static bool IsValidSideCount(const int sideCount) {
        return sideCount == SIDECOUNT_SINGLE || sideCount == SIDECOUNT_90 || sideCount == SIDECOUNT_45;
    }

    [[nodiscard]] Vector4 GetColor() const {
        const ComponentSprite* sprite = GetComponent();

        if (sprite == nullptr) return {1.0f, 1.0f, 1.0f, 1.0f};

        return sprite->color;
    }

    void SetColor(const Vector4& color) const {
        ComponentSprite* sprite = GetComponent();

        if (sprite == nullptr) return;

        sprite->color = color;
    }

    [[nodiscard]] std::string GetTextureFileName(const int slot) const {
        const ComponentSprite* sprite = GetComponent();

        if (sprite == nullptr) return {};
        if (!IsValidSlot(slot)) return {};

        return sprite->textureFileNames[slot];
    }

    void SetTextureFileName(
        const int slot,
        const std::string& fileName
    ) const {
        ComponentSprite* sprite = GetComponent();

        if (sprite == nullptr) return;
        if (!IsValidSlot(slot)) return;

        sprite->textureFileNames[slot] = fileName;
    }

    [[nodiscard]] int GetSideCount() const {
        const ComponentSprite* sprite = GetComponent();

        if (sprite == nullptr) return SIDECOUNT_SINGLE;

        return static_cast<int>(sprite->sideCount);
    }

    void SetSideCount(const int sideCount) const {
        ComponentSprite* sprite = GetComponent();

        if (sprite == nullptr) return;
        if (!IsValidSideCount(sideCount)) return;

        sprite->sideCount = static_cast<SideCount>(sideCount);
    }

    void ClearTextureFileName(const int slot) const {
        SetTextureFileName(slot, "");
    }

    void ClearAllTextureFileNames() const {
        ComponentSprite* sprite = GetComponent();

        if (sprite == nullptr) return;

        sprite->textureFileNames.fill("");
    }

    [[nodiscard]] std::string GetNorthTextureFileName() const {
        return GetTextureFileName(SLOT_N);
    }

    [[nodiscard]] std::string GetNorthEastTextureFileName() const {
        return GetTextureFileName(SLOT_NE);
    }

    [[nodiscard]] std::string GetEastTextureFileName() const {
        return GetTextureFileName(SLOT_E);
    }

    [[nodiscard]] std::string GetSouthEastTextureFileName() const {
        return GetTextureFileName(SLOT_SE);
    }

    [[nodiscard]] std::string GetSouthTextureFileName() const {
        return GetTextureFileName(SLOT_S);
    }

    [[nodiscard]] std::string GetSouthWestTextureFileName() const {
        return GetTextureFileName(SLOT_SW);
    }

    [[nodiscard]] std::string GetWestTextureFileName() const {
        return GetTextureFileName(SLOT_W);
    }

    [[nodiscard]] std::string GetNorthWestTextureFileName() const {
        return GetTextureFileName(SLOT_NW);
    }

    void SetNorthTextureFileName(const std::string& fileName) const {
        SetTextureFileName(SLOT_N, fileName);
    }

    void SetNorthEastTextureFileName(const std::string& fileName) const {
        SetTextureFileName(SLOT_NE, fileName);
    }

    void SetEastTextureFileName(const std::string& fileName) const {
        SetTextureFileName(SLOT_E, fileName);
    }

    void SetSouthEastTextureFileName(const std::string& fileName) const {
        SetTextureFileName(SLOT_SE, fileName);
    }

    void SetSouthTextureFileName(const std::string& fileName) const {
        SetTextureFileName(SLOT_S, fileName);
    }

    void SetSouthWestTextureFileName(const std::string& fileName) const {
        SetTextureFileName(SLOT_SW, fileName);
    }

    void SetWestTextureFileName(const std::string& fileName) const {
        SetTextureFileName(SLOT_W, fileName);
    }

    void SetNorthWestTextureFileName(const std::string& fileName) const {
        SetTextureFileName(SLOT_NW, fileName);
    }

    void SetIsStatic(const bool isStatic) const {
        ComponentSprite* sprite = GetComponent();
        if (sprite == nullptr) return;
        sprite->isStatic = isStatic;
    }

    [[nodiscard]] bool IsStatic() const {
        const ComponentSprite* sprite = GetComponent();
        if (sprite == nullptr) return false;
        return sprite->isStatic;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Rigidbody
// ---------------------------------------------------------

struct ScriptRigidbody {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Rigidbodys this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentRigidbody* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->rigidbodies.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] bool GetIsGrounded() const {
        const ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return false;
        return rb->isGrounded;
    }

    void SetIsGrounded(const bool isGrounded) const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;
        rb->isGrounded = isGrounded;
    }

    [[nodiscard]] Vector3 GetGroundNormal() const {
        const ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return Vector3(0.0f, 0.0f, 0.0f);
        return rb->groundNormal;
    }

    [[nodiscard]] bool GetIsStatic() const {
        const ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return false;
        return rb->isStatic;
    }

    void SetIsStatic(const bool isStatic) const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;
        rb->isStatic = isStatic;
    }

    [[nodiscard]] float GetMass() const {
        const ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return 1.0f;
        return rb->mass;
    }

    void SetMass(const float mass) const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;
        rb->mass = mass;
    }

    [[nodiscard]] float GetGravityScale() const {
        const ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return 9.8f;
        return rb->gravityScale;
    }

    void SetGravityScale(const float gravityScale) const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;
        rb->gravityScale = gravityScale;
    }

    [[nodiscard]] float GetFriction() const {
        const ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return 1.0f;
        return rb->friction;
    }

    void SetFriction(const float friction) const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;
        rb->friction = friction;
    }

    [[nodiscard]] Vector3 GetVelocity() const {
        const ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return {0.0f, 0.0f, 0.0f};
        return rb->velocity;
    }

    void SetVelocity(const Vector3& velocity) const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;
        rb->velocity = velocity;
    }

    void AddVelocity(const Vector3& velocity) const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;
        rb->AddVelocity(velocity);
    }

    // velocity += impulse / mass, so heavier bodies move less. A mass of 0
    // or less is treated as 1.
    void AddImpulse(const Vector3& impulse) const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;

        const float mass = rb->mass > 0.0f ? rb->mass : 1.0f;
        rb->AddVelocity(impulse / mass);
    }

    void Stop() const {
        ComponentRigidbody* rb = GetComponent();
        if (rb == nullptr) return;
        rb->velocity = {0.0f, 0.0f, 0.0f};
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Model
// ---------------------------------------------------------

// A Sprite's or Model's `shadow` as scripts read and write it. Any other
// text changes nothing.
inline constexpr const char* SHADOW_MODE_NAMES[] = {"none", "blob", "outline"};

inline void SetShadowModeByName(ShadowMode& mode, const std::string& name) {
    for (int i = 0; i < 3; ++i) if (name == SHADOW_MODE_NAMES[i]) mode = static_cast<ShadowMode>(i);
}

// A Model's `culling` as scripts read and write it. Any other text changes nothing.
inline constexpr const char* MODEL_CULLING_NAMES[MODEL_CULLING_COUNT] = {"backface", "frontface", "both", "none"};

struct ScriptModel {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Models this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentModel* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->models.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] Vector3 GetOffset() const {
        const ComponentModel* component = GetComponent();
        if (component == nullptr) return {0.0f, 0.0f, 0.0f};
        return component->offset;
    }

    void SetOffset(const Vector3& offset) const {
        ComponentModel* component = GetComponent();
        if (component == nullptr) return;
        component->offset = offset;
    }

    [[nodiscard]] std::string GetFileName() const {
        const ComponentModel* model = GetComponent();
        if (model == nullptr) return {};
        return model->fileName;
    }

    // The renderer reads fileName every frame, so the new model shows up on
    // the next frame (loaded on first use, shared with every other user).
    void SetFileName(const std::string& fileName) const {
        ComponentModel* model = GetComponent();
        if (model == nullptr) return;
        // Where an animation put the old model's parts means nothing to another.
        if (model->fileName != fileName) model->pose.clear();
        model->fileName = fileName;
    }

    void ClearFileName() const {
        SetFileName("");
    }

    [[nodiscard]] Vector3 GetColor() const {
        const ComponentModel* model = GetComponent();
        if (model == nullptr) return {1.0f, 1.0f, 1.0f};
        return model->color;
    }

    void SetColor(const Vector3& color) const {
        ComponentModel* model = GetComponent();
        if (model == nullptr) return;
        model->color = color;
    }

    [[nodiscard]] std::string GetCulling() const {
        const ComponentModel* model = GetComponent();
        return model == nullptr ? "" : MODEL_CULLING_NAMES[static_cast<int>(model->culling)];
    }

    void SetCulling(const std::string& name) const {
        ComponentModel* model = GetComponent();
        if (model == nullptr) return;
        for (int i = 0; i < MODEL_CULLING_COUNT; ++i) if (name == MODEL_CULLING_NAMES[i]) model->culling = static_cast<ModelCulling>(i);
    }

    [[nodiscard]] std::string GetShadow() const {
        const ComponentModel* model = GetComponent();
        return model == nullptr ? "" : SHADOW_MODE_NAMES[static_cast<int>(model->shadow)];
    }

    void SetShadow(const std::string& name) const {
        if (ComponentModel* model = GetComponent()) SetShadowModeByName(model->shadow, name);
    }

    [[nodiscard]] bool GetDrawAsViewModel() const {
        const ComponentModel* model = GetComponent();
        return model != nullptr && model->drawAsViewModel;
    }

    void SetDrawAsViewModel(const bool on) const {
        if (ComponentModel* model = GetComponent()) model->drawAsViewModel = on;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Flipbook
// ---------------------------------------------------------

struct ScriptFlipbook {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Flipbooks this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentFlipbook* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->flipbooks.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] std::string GetFlipbookFileName() const {
        const ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return {};
        return flipbook->flipbookFileName;
    }

    void SetFlipbookFileName(const std::string& fileName) const {
        ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return;
        FlipbookSystem::SetFlipbookFileName(*flipbook, fileName);
    }

    [[nodiscard]] float GetSpeed() const {
        const ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return 1.0f;
        return flipbook->speed;
    }

    void SetSpeed(const float speed) const {
        ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return;
        flipbook->speed = speed;
    }

    [[nodiscard]] bool IsPlaying() const {
        const ComponentFlipbook* flipbook = GetComponent();
        return flipbook != nullptr && flipbook->playing;
    }

    // `which` is a list row's name or 1-based number, a .fpk path, or nothing
    // for the current one. A row waits for priority unless `force`; a path
    // always plays. False when it didn't: held off, or there's no such
    // flipbook (reported with the calling script's file and line).
    bool Play(const luau::object& which, const bool restart, const bool force, const luau::this_state state) const {
        ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return false;

        const luau::type type = which.get_type();

        if (type == luau::type::none || type == luau::type::lua_nil) {
            FlipbookSystem::Play(*flipbook, {}, restart);
            return true;
        }

        if (type == luau::type::number) {
            const double number = which.as<double>();
            // Without a list, the one flipbook is number 1.
            if (flipbook->flipbooks.empty() && number == 1.0) {
                FlipbookSystem::Play(*flipbook, {}, restart);
                return true;
            }

            if (number < 1.0 || number > static_cast<double>(flipbook->flipbooks.size()) || number != std::floor(number)) {
                char text[32];
                std::snprintf(text, sizeof(text), "%g", number);
                Report(state, std::string("Flipbook:Play: there is no flipbook number ") + text + ", the list has " +
                                  std::to_string(std::max<std::size_t>(flipbook->flipbooks.size(), 1)));
                return false;
            }

            return FlipbookSystem::PlayEntry(*flipbook, flipbook->flipbooks[static_cast<std::size_t>(number) - 1], restart, force);
        }

        if (type != luau::type::string) throw luau::error("Flipbook:Play: expected a flipbook's name, number or .fpk path");

        const std::string name = which.as<std::string>();
        if (name.empty()) {
            FlipbookSystem::Play(*flipbook, {}, restart);
            return true;
        }

        if (const FlipbookEntry* entry = FlipbookSystem::FindEntryByName(*flipbook, name))
            return FlipbookSystem::PlayEntry(*flipbook, *entry, restart, force);

        if (flipbook->flipbooks.empty() && name == FlipbookSystem::NameOfFile(flipbook->flipbookFileName)) {
            FlipbookSystem::Play(*flipbook, {}, restart);
            return true;
        }

        // Not a path either: more likely a row's name with a typo.
        if (!name.ends_with(FlipbookIO::kExtension) && FlipbookLibrary::Get(name) == nullptr) {
            Report(state, "Flipbook:Play: no flipbook in the list is called '" + name + "'");
            return false;
        }

        FlipbookSystem::Play(*flipbook, name, restart);
        return true;
    }

    // Without `which`, whether anything is playing.
    [[nodiscard]] bool IsPlayingOne(const luau::object& which) const {
        const ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr || !flipbook->playing) return false;

        const luau::type type = which.get_type();
        if (type == luau::type::none || type == luau::type::lua_nil) return true;
        if (type == luau::type::number) return which.as<double>() == static_cast<double>(GetCurrentIndex().value_or(0));
        if (type != luau::type::string) throw luau::error("Flipbook:IsPlaying: expected a flipbook's name, number or .fpk path");

        const std::string name = which.as<std::string>();
        return name == FlipbookSystem::CurrentName(*flipbook) || name == flipbook->flipbookFileName;
    }

    [[nodiscard]] std::string GetCurrent() const {
        const ComponentFlipbook* flipbook = GetComponent();
        return flipbook == nullptr ? std::string{} : FlipbookSystem::CurrentName(*flipbook);
    }

    // 1-based. Nothing for a file that isn't in the list.
    [[nodiscard]] std::optional<int> GetCurrentIndex() const {
        const ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return std::nullopt;
        for (std::size_t i = 0; i < flipbook->flipbooks.size(); ++i)
            if (flipbook->flipbooks[i].id == flipbook->currentEntryID) return static_cast<int>(i) + 1;
        return std::nullopt;
    }

    void Pause() const {
        ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return;
        FlipbookSystem::Pause(*flipbook);
    }

    void Resume() const {
        ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return;
        FlipbookSystem::Resume(*flipbook);
    }

    void Stop() const {
        ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return;
        FlipbookSystem::Stop(*flipbook);
    }

    // An unknown name is reported (with the calling script's file and line)
    // and leaves the frame as it was, rather than stopping the script.
    void SetFrame(const std::string& frameName, const luau::this_state state) const {
        ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return;
        if (FlipbookSystem::SetFrame(*flipbook, frameName)) return;

        Report(state, "Flipbook:SetFrame: '" + flipbook->flipbookFileName + "' has no frame called '" + frameName + "'");
    }

    [[nodiscard]] std::string GetFrame() const {
        const ComponentFlipbook* flipbook = GetComponent();
        if (flipbook == nullptr) return {};
        return FlipbookSystem::GetFrameName(*flipbook);
    }

private:
    // A mistake in the calling script, with its file and line.
    static void Report(lua_State* L, const std::string& problem) {
        luaL_where(L, 1);
        const std::string message = lua_tostring(L, -1) + problem;
        lua_pop(L, 1);

        spdlog::error("{}", message);
        EditorFunctions::Print(message, Vector3{200.0f, 60.0f, 60.0f}, 15.0f);
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Model Animation
// ---------------------------------------------------------

struct ScriptModelAnimation {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Model Animations this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentModelAnimation* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->modelAnimations.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    // `which` is a list row's name or 1-based number, a clip's name, or
    // nothing for the current one. A row waits for priority unless `force`; a
    // clip that isn't a row always plays. False when it didn't: held off, or
    // there's no such clip (reported with the calling script's file and line).
    bool Play(const luau::object& which, const bool restart, const bool force, const luau::this_state state) const {
        ComponentModelAnimation* animation = GetComponent();
        if (animation == nullptr) return false;

        const luau::type type = which.get_type();

        if (type == luau::type::none || type == luau::type::lua_nil) {
            ModelAnimationSystem::Play(*animation, {}, restart);
            return true;
        }

        if (type == luau::type::number) {
            const double number = which.as<double>();
            // Without a list, the one clip is number 1.
            if (animation->clips.empty() && number == 1.0) {
                ModelAnimationSystem::Play(*animation, {}, restart);
                return true;
            }

            if (number < 1.0 || number > static_cast<double>(animation->clips.size()) || number != std::floor(number)) {
                char text[32];
                std::snprintf(text, sizeof(text), "%g", number);
                Report(state, std::string("ModelAnimation:Play: there is no clip number ") + text + ", the list has " +
                                  std::to_string(std::max<std::size_t>(animation->clips.size(), 1)));
                return false;
            }

            return ModelAnimationSystem::PlayEntry(*animation, animation->clips[static_cast<std::size_t>(number) - 1], restart, force);
        }

        if (type != luau::type::string) throw luau::error("ModelAnimation:Play: expected a clip's name or number");

        std::string name = which.as<std::string>();
        if (const ModelAnimationEntry* entry = ModelAnimationSystem::FindEntryByName(*animation, name))
            return ModelAnimationSystem::PlayEntry(*animation, *entry, restart, force);

        const ModelRig* rig = ModelAnimationSystem::RigOf(animation->animationFile);
        if (!name.empty() && (rig == nullptr || rig->FindClip(name) == -1)) {
            Report(state, "ModelAnimation:Play: the model has no clip called '" + name + "'");
            return false;
        }
        if (!name.empty()) name = rig->clips[rig->FindClip(name)].name; // it can go by its label

        ModelAnimationSystem::Play(*animation, name, restart);
        return true;
    }

    // Without `which`, whether anything is playing.
    [[nodiscard]] bool IsPlayingOne(const luau::object& which) const {
        const ComponentModelAnimation* animation = GetComponent();
        if (animation == nullptr || !animation->playing) return false;

        const luau::type type = which.get_type();
        if (type == luau::type::none || type == luau::type::lua_nil) return true;
        if (type == luau::type::number) return which.as<double>() == static_cast<double>(GetCurrentIndex().value_or(0));
        if (type != luau::type::string) throw luau::error("ModelAnimation:IsPlaying: expected a clip's name or number");

        const std::string name = which.as<std::string>();
        const std::string clip = ModelAnimationSystem::CurrentClip(*animation);
        if (name == ModelAnimationSystem::CurrentName(*animation) || name == clip) return true;

        // By its label, as Play takes it.
        const ModelRig* rig = ModelAnimationSystem::RigOf(animation->animationFile);
        const int index = rig != nullptr ? rig->FindClip(name) : -1;
        return index != -1 && rig->clips[index].name == clip;
    }

    // 1-based. Nothing for a clip that isn't in the list.
    [[nodiscard]] std::optional<int> GetCurrentIndex() const {
        const ComponentModelAnimation* animation = GetComponent();
        const ModelAnimationEntry* current = animation != nullptr ? ModelAnimationSystem::CurrentEntry(*animation) : nullptr;
        if (current == nullptr) return std::nullopt;
        return static_cast<int>(current - animation->clips.data()) + 1;
    }

private:
    // A mistake in the calling script, with its file and line.
    static void Report(lua_State* L, const std::string& problem) {
        luaL_where(L, 1);
        const std::string message = lua_tostring(L, -1) + problem;
        lua_pop(L, 1);

        spdlog::error("{}", message);
        EditorFunctions::Print(message, Vector3{200.0f, 60.0f, 60.0f}, 15.0f);
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Pathfinder
// ---------------------------------------------------------

// The target is handed over as an entity ID: ScriptEntity is defined further
// down, so `target` and SetTarget are bound as lambdas in
// LuaGameplayComponentBindings.cpp.
struct ScriptPathfinder {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Pathfinders this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentPathfinder* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->pathfinders.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] bool GetIsActive() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr && pathfinder->isActive;
    }

    void SetIsActive(const bool isActive) const {
        if (ComponentPathfinder* pathfinder = GetComponent()) pathfinder->isActive = isActive;
    }

    void Stop() const { SetIsActive(false); }
    void Resume() const { SetIsActive(true); }

    // "Position" or "Entity", as PathfinderInput values.
    [[nodiscard]] int GetInput() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return static_cast<int>(pathfinder != nullptr ? pathfinder->input : PathfinderInput::POSITION);
    }

    [[nodiscard]] Vector3 GetDestination() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr ? pathfinder->destination : Vector3{};
    }

    void SetDestination(const Vector3& destination) const {
        if (ComponentPathfinder* pathfinder = GetComponent()) PathfinderSystem::SetDestination(*pathfinder, destination);
    }

    // INVALID_ENTITY_ID unless following an entity that still exists.
    [[nodiscard]] ID GetTargetID() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        if (pathfinder == nullptr || pathfinder->input != PathfinderInput::ENTITY) return INVALID_ENTITY_ID;
        return level->GetEntity(pathfinder->targetEntityID) != nullptr ? pathfinder->targetEntityID : INVALID_ENTITY_ID;
    }

    // `offset` keeps the current one when not given.
    void SetTargetID(const ID targetID, const std::optional<Vector3>& offset) const {
        ComponentPathfinder* pathfinder = GetComponent();
        if (pathfinder == nullptr) return;

        if (targetID == ownerID) {
            spdlog::warn("Pathfinder.SetTarget: entity {} can't follow itself", ownerID);
            return;
        }

        PathfinderSystem::SetTarget(*level, *pathfinder, targetID, offset.value_or(pathfinder->offset));
    }

    [[nodiscard]] Vector3 GetOffset() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr ? pathfinder->offset : Vector3{};
    }

    void SetOffset(const Vector3& offset) const {
        if (ComponentPathfinder* pathfinder = GetComponent()) pathfinder->offset = offset;
    }

    [[nodiscard]] float GetSpeed() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr ? pathfinder->speed : 0.0f;
    }

    void SetSpeed(const float speed) const {
        if (ComponentPathfinder* pathfinder = GetComponent()) pathfinder->speed = std::max(speed, 0.0f);
    }

    [[nodiscard]] float GetRange() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr ? pathfinder->range : 0.0f;
    }

    void SetRange(const float range) const {
        if (ComponentPathfinder* pathfinder = GetComponent()) pathfinder->range = std::max(range, 0.0f);
    }

    [[nodiscard]] bool GetIsAirEntity() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr && pathfinder->IsAirEntity();
    }

    void SetIsAirEntity(const bool air) const {
        if (ComponentPathfinder* pathfinder = GetComponent()) pathfinder->SetFlag(ComponentPathfinder::IS_AIR_ENTITY, air);
    }

    [[nodiscard]] bool GetIsRangedEntity() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr && pathfinder->IsRangedEntity();
    }

    void SetIsRangedEntity(const bool ranged) const {
        if (ComponentPathfinder* pathfinder = GetComponent()) pathfinder->SetFlag(ComponentPathfinder::IS_RANGED_ENTITY, ranged);
    }

    [[nodiscard]] bool GetHasArrived() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr && pathfinder->arrived;
    }

    [[nodiscard]] bool GetIsMoving() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr && pathfinder->moving;
    }

    [[nodiscard]] bool GetIsStuck() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr && pathfinder->stuck;
    }

    // Seconds left holding the current direction (Doom's movecount, in time).
    [[nodiscard]] float GetHoldTimeLeft() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr ? std::max(0.0f, pathfinder->moveTimer) : 0.0f;
    }

    [[nodiscard]] Vector3 GetMoveDirection() const {
        const ComponentPathfinder* pathfinder = GetComponent();
        return pathfinder != nullptr ? PathfinderSystem::MoveDirection(*pathfinder) : Vector3{};
    }

    void Pause(const float seconds) const {
        if (ComponentPathfinder* pathfinder = GetComponent()) PathfinderSystem::Pause(*pathfinder, seconds);
    }

    void PickNewDirection() const {
        if (ComponentPathfinder* pathfinder = GetComponent()) PathfinderSystem::PickNewDirection(*pathfinder);
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Monster AI
// ---------------------------------------------------------

// Its fields are bound straight to the component in LuaGameplayComponentBindings.cpp.
struct ScriptLight {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Lights this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;
    // See ScriptMonsterAI's epoch.
    std::uint32_t epoch = LevelEpoch::current;

    [[nodiscard]] ComponentLight* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->lights.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const { return GetComponent() != nullptr; }
};

// Its plain fields are bound straight to the component in
// LuaGameplayComponentBindings.cpp, entities being handed over as IDs there too.
struct ScriptParticleEmitter {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Particle Emitters this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;
    // See ScriptMonsterAI's epoch.
    std::uint32_t epoch = LevelEpoch::current;

    [[nodiscard]] ComponentParticleEmitter* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->particleEmitters.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const { return GetComponent() != nullptr; }
};

struct ScriptMonsterAI {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Monster AIs this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentMonsterAI* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->monsterAIs.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Collider
// ---------------------------------------------------------

struct ScriptCollider {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Colliders this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentCollider* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->colliders.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] Vector3 GetOffset() const {
        const ComponentCollider* component = GetComponent();
        if (component == nullptr) return {0.0f, 0.0f, 0.0f};
        return component->offset;
    }

    void SetOffset(const Vector3& offset) const {
        ComponentCollider* component = GetComponent();
        if (component == nullptr) return;
        component->offset = offset;
    }

    [[nodiscard]] ColliderType GetType() const {
        const ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return COLLIDERTYPE_SPHERE;
        return collider->type;
    }

    void SetType(const ColliderType type) const {
        if (GetComponent() == nullptr) return;
        level->colliders.SetType(instanceID, type);
    }

    [[nodiscard]] bool GetIsActive() const {
        const ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return false;
        return collider->isActive;
    }

    void SetIsActive(const bool active) const {
        if (GetComponent() == nullptr) return;
        level->colliders.SetActive(instanceID, active);
    }

    [[nodiscard]] bool GetIsTrigger() const {
        const ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return false;
        return collider->isTrigger;
    }

    void SetIsTrigger(const bool trigger) const {
        ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return;
        collider->isTrigger = trigger;
    }

    [[nodiscard]] Vector3 GetScale() const {
        const ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return {1.0f, 1.0f, 1.0f};
        return collider->scale;
    }

    void SetScale(const Vector3& scale) const {
        ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return;
        collider->scale = scale;
    }

    [[nodiscard]] float GetStepSize() const {
        const ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return 0.0f;
        return collider->stepSize;
    }

    void SetStepSize(const float stepSize) const {
        ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return;
        collider->stepSize = stepSize;
    }

    [[nodiscard]] float GetMaxSlope() const {
        const ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return 0.0f;
        return collider->maxSlope;
    }

    void SetMaxSlope(const float maxSlope) const {
        ComponentCollider* collider = GetComponent();
        if (collider == nullptr) return;
        collider->maxSlope = std::clamp(maxSlope, 0.0f, 90.0f);
    }

    [[nodiscard]] std::string GetMeshFile() const {
        const ComponentCollider* collider = GetComponent();
        return collider != nullptr ? collider->meshFile : std::string{};
    }

    // Takes effect the next time physics runs.
    void SetMeshFile(const std::string& fileName) const {
        if (ComponentCollider* collider = GetComponent()) collider->meshFile = fileName;
    }

    [[nodiscard]] int GetSimplify() const {
        const ComponentCollider* collider = GetComponent();
        return collider != nullptr ? collider->simplify : 0;
    }

    void SetSimplify(const int percent) const {
        if (ComponentCollider* collider = GetComponent()) collider->simplify = std::clamp(percent, 0, ComponentCollider::MAX_SIMPLIFY);
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Player Controller
// ---------------------------------------------------------

struct ScriptPlayerController {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's PlayerControllers this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentPlayerController* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->playerControllers.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] bool GetIsActive() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return false;
        return pc->isActive;
    }

    void SetIsActive(const bool active) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;

        if (active) level->ActivatePlayerController(*pc);
        else pc->isActive = false;
    }

    [[nodiscard]] float GetSpeed() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 46.0f;
        return pc->speed;
    }

    void SetSpeed(const float speed) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->speed = speed;
    }

    [[nodiscard]] float GetRunningSpeed() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 90.0f;
        return pc->runningSpeed;
    }

    void SetRunningSpeed(const float speed) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->runningSpeed = speed;
    }

    [[nodiscard]] float GetJumpPower() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 100.0f;
        return pc->jumpPower;
    }

    void SetJumpPower(const float jumpPower) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->jumpPower = jumpPower;
    }

    [[nodiscard]] float GetEyeHeight() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 12.0f;
        return pc->eyeHeight;
    }

    void SetEyeHeight(const float eyeHeight) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->eyeHeight = eyeHeight;
    }

    [[nodiscard]] bool GetViewBob() const {
        const ComponentPlayerController* pc = GetComponent();
        return pc != nullptr && pc->viewBob;
    }

    void SetViewBob(const bool value) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->viewBob = value;
    }

    [[nodiscard]] float GetViewBobAmount() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 8.0f;
        return pc->viewBobAmount;
    }

    void SetViewBobAmount(const float value) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->viewBobAmount = value;
    }

    [[nodiscard]] float GetViewBobSpeed() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 1.75f;
        return pc->viewBobSpeed;
    }

    void SetViewBobSpeed(const float value) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->viewBobSpeed = value;
    }

    [[nodiscard]] float GetStrafeSpeed() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 280.0f;
        return pc->strafeSpeed;
    }

    void SetStrafeSpeed(const float speed) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->strafeSpeed = speed;
    }

    [[nodiscard]] float GetRunningStrafeSpeed() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 466.67f;
        return pc->runningStrafeSpeed;
    }

    void SetRunningStrafeSpeed(const float speed) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->runningStrafeSpeed = speed;
    }

    [[nodiscard]] bool GetCanOnlyRunForwards() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return false;
        return pc->canOnlyRunForwards;
    }

    void SetCanOnlyRunForwards(const bool value) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->canOnlyRunForwards = value;
    }

    [[nodiscard]] bool GetAlwaysRun() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return false;
        return pc->alwaysRun;
    }

    void SetAlwaysRun(const bool value) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->alwaysRun = value;
    }

    [[nodiscard]] bool GetCanJump() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return false;
        return pc->canJump;
    }

    void SetCanJump(const bool value) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->canJump = value;
    }

    [[nodiscard]] float GetFriction() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 3.445f;
        return pc->friction;
    }

    void SetFriction(const float friction) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->friction = friction;
    }

    // The removed acceleration/deceleration, kept so old scripts still run.
    [[nodiscard]] float GetRemovedRate() const { return 0.0f; }
    void SetRemovedRate(const float) const {}

    [[nodiscard]] float GetAirControl() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 0.3f;
        return pc->airControl;
    }

    void SetAirControl(const float airControl) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->airControl = airControl;
    }

    [[nodiscard]] float GetSensitivityX() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 0.5f;
        return pc->sensitivityX;
    }

    void SetSensitivityX(const float sensitivity) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->sensitivityX = sensitivity;
    }

    [[nodiscard]] float GetSensitivityY() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 0.5f;
        return pc->sensitivityY;
    }

    void SetSensitivityY(const float sensitivity) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;
        pc->sensitivityY = sensitivity;
    }

    [[nodiscard]] Vector3 GetVelocity() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return {0.0f, 0.0f, 0.0f};
        return pc->velocity;
    }

    [[nodiscard]] float GetCurrentSpeed() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 0.0f;
        return pc->currentSpeed;
    }

    // INVALID_ENTITY_ID without a camera entity that still exists.
    [[nodiscard]] ID GetCameraEntityID() const {
        const ComponentPlayerController* pc = GetComponent();
        return pc != nullptr && level->GetEntity(pc->cameraEntityID) != nullptr ? pc->cameraEntityID : INVALID_ENTITY_ID;
    }

    // Where it is now becomes its place on the player.
    void SetCameraEntityID(const ID cameraID) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr || pc->cameraEntityID == cameraID) return;

        if (cameraID != INVALID_ENTITY_ID && (!level->cameras.Has(cameraID) || level->IsEntityAncestor(cameraID, ownerID))) {
            spdlog::warn("PlayerController.cameraEntity: entity {} needs a Camera, and can't be the player or its parent", cameraID);
            return;
        }

        pc->cameraEntityID = cameraID;
        pc->cameraMeasured = false;
    }

    [[nodiscard]] std::string GetAnimation(std::uint32_t PlayerAnimations::* row) const {
        const ComponentPlayerController* pc = GetComponent();
        const ComponentFlipbook* flipbook = pc != nullptr ? level->flipbooks.Get(ownerID) : nullptr;
        const FlipbookEntry* entry = flipbook != nullptr ? FlipbookSystem::FindEntry(*flipbook, pc->animations.*row) : nullptr;
        return entry != nullptr ? entry->name : std::string{};
    }

    void SetAnimation(std::uint32_t PlayerAnimations::* row, const std::string& name, const char* property) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return;

        const ComponentFlipbook* flipbook = level->flipbooks.Get(ownerID);
        const FlipbookEntry* entry = flipbook != nullptr && !name.empty() ? FlipbookSystem::FindEntryByName(*flipbook, name) : nullptr;
        if (entry == nullptr && !name.empty()) {
            spdlog::warn("PlayerController.{}: the player's first Flipbook has no '{}' in its list", property, name);
            return;
        }
        pc->animations.*row = entry != nullptr ? entry->id : 0;
    }

    [[nodiscard]] Vector3 GetCameraOffset() const {
        const ComponentPlayerController* pc = GetComponent();
        return pc != nullptr ? pc->cameraOffset : Vector3{0.0f, 0.0f, 0.0f};
    }

    void SetCameraOffset(const Vector3& offset) const {
        ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr || pc->cameraEntityID == INVALID_ENTITY_ID) return;
        pc->cameraOffset = offset;
        pc->cameraMeasured = true;
    }

    [[nodiscard]] float GetCurrentEyeHeight() const {
        const ComponentPlayerController* pc = GetComponent();
        if (pc == nullptr) return 0.0f;
        return pc->currentEyeHeight;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Camera
// ---------------------------------------------------------

struct ScriptCamera {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's Cameras this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentCamera* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->cameras.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] bool GetIsActive() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return false;
        return camera->isActive;
    }

    void SetIsActive(const bool active) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;

        if (active) level->ActivateCamera(*camera);
        else camera->isActive = false;
    }

    [[nodiscard]] float GetYaw() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return 0.0f;
        return camera->yaw;
    }

    void SetYaw(const float yaw) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;
        camera->yaw = yaw;
    }

    [[nodiscard]] float GetPitch() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return 0.0f;
        return camera->pitch;
    }

    void SetPitch(const float pitch) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;
        camera->pitch = pitch;
    }

    [[nodiscard]] float GetFov() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return 90.0f;
        return camera->fov;
    }

    void SetFov(const float fov) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;
        camera->fov = fov;
    }

    [[nodiscard]] float GetAspectRatio() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return 1680.0f / 960.0f;
        return camera->aspectRatio;
    }

    void SetAspectRatio(const float aspectRatio) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;
        camera->aspectRatio = aspectRatio;
    }

    [[nodiscard]] float GetNearPlane() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return 0.1f;
        return camera->nearPlane;
    }

    void SetNearPlane(const float nearPlane) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;
        camera->nearPlane = nearPlane;
    }

    [[nodiscard]] float GetFarPlane() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return 10000.0f;
        return camera->farPlane;
    }

    void SetFarPlane(const float farPlane) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;
        camera->farPlane = farPlane;
    }

    [[nodiscard]] float GetViewModelFov() const {
        const ComponentCamera* camera = GetComponent();
        return camera != nullptr ? camera->viewModelFov : 60.0f;
    }

    void SetViewModelFov(const float fov) const {
        if (ComponentCamera* camera = GetComponent()) camera->viewModelFov = fov;
    }

    [[nodiscard]] int GetViewModelDrawOrder() const {
        const ComponentCamera* camera = GetComponent();
        return camera != nullptr ? camera->viewModelDrawOrder : 1;
    }

    void SetViewModelDrawOrder(const int drawOrder) const {
        if (ComponentCamera* camera = GetComponent()) camera->viewModelDrawOrder = drawOrder;
    }

    // A point on a view model (where its Transform puts it) -> the world point
    // that shows at the same place on screen, as far away. They differ because
    // view models are drawn with a field of view of their own.
    [[nodiscard]] Vector3 ViewModelToWorld(const Vector3& point) const {
        const ComponentCamera* component = GetComponent();
        const ComponentTransform* transform = component != nullptr ? level->transforms.Get(ownerID) : nullptr;
        if (transform == nullptr) return point;

        ComponentCamera camera = *component; // DrawnView fills in the view effects
        const Vector3 eye = PlayerCamera::DrawnView(*level, camera, *transform).position;

        Vector3 forward, right, up;
        GetViewBasis(camera, forward, right, up);

        const float wider = std::tan(CameraSystem::DrawnFov(camera) * 0.5f * Constants::DegToRad) /
                            std::tan(CameraSystem::ViewModelFov(camera) * 0.5f * Constants::DegToRad);
        const Vector3 delta = point - eye;
        return eye + forward * Vector3Math::Dot(delta, forward) + right * (Vector3Math::Dot(delta, right) * wider) +
               up * (Vector3Math::Dot(delta, up) * wider);
    }

    [[nodiscard]] Vector3 GetPositionOffset() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return {0.0f, 0.0f, 0.0f};
        return camera->positionOffset;
    }

    void SetPositionOffset(const Vector3& offset) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;
        camera->positionOffset = offset;
    }

    [[nodiscard]] Vector3 GetRotationOffset() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return {0.0f, 0.0f, 0.0f};
        return camera->rotationOffset;
    }

    void SetRotationOffset(const Vector3& offset) const {
        ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return;
        camera->rotationOffset = offset;
    }

    [[nodiscard]] Vector3 GetForward() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return {0.0f, 0.0f, 1.0f};
        return camera->forward;
    }

    [[nodiscard]] Vector3 GetTarget() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return {0.0f, 0.0f, 1.0f};
        return camera->target;
    }

    // Where the camera sees from: the owner's Transform, raised by the eye
    // height of an active PlayerController on the same entity, or the eye of
    // the player it is the camera entity of. Without the drawn view's stair
    // smoothing and bob.
    [[nodiscard]] Vector3 GetEyePosition() const {
        if (level == nullptr) return {0.0f, 0.0f, 0.0f};

        const ComponentCamera* camera = GetComponent();
        return camera != nullptr ? PlayerCamera::EyePosition(*level, *camera) : Vector3{0.0f, 0.0f, 0.0f};
    }

    // Who a ray from this camera ignores and is cast by: the player, for its camera entity.
    [[nodiscard]] ID GetBodyID() const {
        const ComponentCamera* camera = GetComponent();
        return camera != nullptr ? PlayerCamera::BodyOf(*level, *camera) : ownerID;
    }

    // The eye the picture is drawn from: Position Offset included.
    [[nodiscard]] Vector3 GetDrawnEyePosition() const {
        return GetEyePosition() + GetPositionOffset();
    }

    // Unit vector the camera aims along. Built from yaw/pitch
    // rather than read from `forward`, which only updates when a frame is drawn.
    [[nodiscard]] Vector3 GetViewForward() const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return {0.0f, 0.0f, 1.0f};
        return CameraSystem::GetCameraForwardEngineSpace(camera->yaw, camera->pitch);
    }

    // World point -> screen, normalized: (0, 0) top-left, (1, 1) bottom-right,
    // like UITransform anchors. Points off to the side give values outside
    // 0..1. nullopt when the point is behind the camera.
    [[nodiscard]] std::optional<Vector2> WorldToScreen(const Vector3& point) const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return std::nullopt;

        Vector3 forward, right, up;
        GetViewBasis(*camera, forward, right, up);

        const Vector3 delta = point - GetDrawnEyePosition();
        const float depth = Vector3Math::Dot(delta, forward);
        if (depth <= Constants::Epsilon) return std::nullopt;

        const float tanHalfFov = std::tan(CameraSystem::DrawnFov(*camera) * 0.5f * Constants::DegToRad);
        const float ndcX = Vector3Math::Dot(delta, right) / (depth * tanHalfFov * camera->aspectRatio);
        const float ndcY = Vector3Math::Dot(delta, up) / (depth * tanHalfFov);

        return Vector2{(ndcX + 1.0f) * 0.5f, (1.0f - ndcY) * 0.5f};
    }

    // Screen point (normalized, as WorldToScreen) -> unit direction of the
    // ray from the eye through it.
    [[nodiscard]] Vector3 ScreenToDirection(const float x, const float y) const {
        const ComponentCamera* camera = GetComponent();
        if (camera == nullptr) return {0.0f, 0.0f, 1.0f};

        Vector3 forward, right, up;
        GetViewBasis(*camera, forward, right, up);

        const float tanHalfFov = std::tan(CameraSystem::DrawnFov(*camera) * 0.5f * Constants::DegToRad);
        const float ndcX = x * 2.0f - 1.0f;
        const float ndcY = 1.0f - y * 2.0f;

        return Vector3Math::Normalized(
            forward + right * (ndcX * tanHalfFov * camera->aspectRatio) + up * (ndcY * tanHalfFov)
        );
    }

private:
    // The drawn view's axes, the player's view effects included, so screen
    // points match the picture.
    static void GetViewBasis(const ComponentCamera& camera, Vector3& forward, Vector3& right, Vector3& up) {
        CameraSystem::DrawnBasis(camera, forward, right, up);
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// UI Transform
// ---------------------------------------------------------

struct ScriptUITransform {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);

    [[nodiscard]] ComponentUITransform* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->ui_transforms.Get(ownerID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] Vector2 GetAnchorMin() const {
        const ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return {0.5f, 0.5f};
        return transform->anchorMin;
    }

    void SetAnchorMin(const Vector2& anchor) const {
        ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->anchorMin = anchor;
    }

    [[nodiscard]] Vector2 GetAnchorMax() const {
        const ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return {0.5f, 0.5f};
        return transform->anchorMax;
    }

    void SetAnchorMax(const Vector2& anchor) const {
        ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->anchorMax = anchor;
    }

    [[nodiscard]] Vector2 GetPivot() const {
        const ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return {0.5f, 0.5f};
        return transform->pivot;
    }

    void SetPivot(const Vector2& pivot) const {
        ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->pivot = pivot;
    }

    [[nodiscard]] Vector2 GetPosition() const {
        const ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return {0.0f, 0.0f};
        return transform->position;
    }

    void SetPosition(const Vector2& position) const {
        ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->position = position;
    }

    [[nodiscard]] Vector2 GetScale() const {
        const ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return {1.0f, 1.0f};
        return transform->scale;
    }

    void SetScale(const Vector2& scale) const {
        ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->scale = scale;
    }

    [[nodiscard]] float GetRotation() const {
        const ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return 0.0f;
        return transform->rotation;
    }

    void SetRotation(const float rotation) const {
        ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return;
        transform->rotation = rotation;
    }

    [[nodiscard]] Vector2 GetResolvedPosition() const {
        const ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return {};
        return transform->resolvedPosition;
    }

    [[nodiscard]] Vector2 GetResolvedSize() const {
        const ComponentUITransform* transform = GetComponent();
        if (transform == nullptr) return {};
        return transform->resolvedSize;
    }

    [[nodiscard]] float GetOpacity() const {
        const ComponentUITransform* transform = GetComponent();
        return transform != nullptr ? transform->opacity : 1.0f;
    }

    void SetOpacity(const float opacity) const {
        if (ComponentUITransform* transform = GetComponent()) transform->opacity = opacity;
    }

    [[nodiscard]] float GetResolvedRotation() const {
        const ComponentUITransform* transform = GetComponent();
        return transform != nullptr ? transform->resolvedRotation : 0.0f;
    }

    [[nodiscard]] float GetResolvedOpacity() const {
        const ComponentUITransform* transform = GetComponent();
        return transform != nullptr ? transform->resolvedOpacity : 1.0f;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// UI Sprite
// ---------------------------------------------------------

struct ScriptUISprite {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's UISprites this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentUISprite* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->ui_sprites.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] std::string GetTextureIndex() const {
        const ComponentUISprite* sprite = GetComponent();
        if (sprite == nullptr) return "";
        return sprite->texture;
    }

    // Despite the name this is the texture's path (relative to Assets, with
    // extension), the same string the UI editor stores.
    void SetTextureIndex(const std::string& texture) const {
        ComponentUISprite* sprite = GetComponent();
        if (sprite == nullptr) return;
        sprite->texture = texture;
    }

    [[nodiscard]] bool GetIsActive() const {
        const ComponentUISprite* sprite = GetComponent();
        return sprite != nullptr && sprite->isActive;
    }

    void SetIsActive(const bool active) const {
        ComponentUISprite* sprite = GetComponent();
        if (sprite == nullptr) return;
        sprite->isActive = active;
    }

    [[nodiscard]] int GetDrawOrder() const {
        const ComponentUISprite* sprite = GetComponent();
        return sprite != nullptr ? sprite->drawOrder : 0;
    }

    void SetDrawOrder(const int drawOrder) const {
        if (ComponentUISprite* sprite = GetComponent()) sprite->drawOrder = drawOrder;
    }

    [[nodiscard]] bool GetFillWhenEmpty() const {
        const ComponentUISprite* sprite = GetComponent();
        return sprite == nullptr || sprite->fillWhenEmpty;
    }

    void SetFillWhenEmpty(const bool fill) const {
        if (ComponentUISprite* sprite = GetComponent()) sprite->fillWhenEmpty = fill;
    }

    [[nodiscard]] Vector4 GetColor() const {
        const ComponentUISprite* sprite = GetComponent();
        if (sprite == nullptr) return {1.0f, 1.0f, 1.0f, 1.0f};
        return sprite->color;
    }

    void SetColor(const Vector4& value) const {
        ComponentUISprite* sprite = GetComponent();
        if (sprite == nullptr) return;
        sprite->color = value;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// UI Button
// ---------------------------------------------------------

// Its properties are bound in LuaComponentBindings.cpp, which also puts a
// changed look on the sprite straight away (UIButtonSystem::ApplyLook).
struct ScriptUIButton {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's UIButtons this is (only the first one works).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentUIButton* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->ui_buttons.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// UI Toggle
// ---------------------------------------------------------

// Bound like ScriptUIButton.
struct ScriptUIToggle {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's UIToggles this is (only the first one works).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentUIToggle* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->ui_toggles.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// UI Text
// ---------------------------------------------------------

struct ScriptUIText {
    Level* level = nullptr;
    ID ownerID = static_cast<ID>(-1);
    // Which of the owner's UITexts this is (an entity can have several).
    ComponentInstanceID instanceID = INVALID_COMPONENT_INSTANCE_ID;

    [[nodiscard]] ComponentUIText* GetComponent() const {
        if (level == nullptr || !level->IsEntityHandleCurrent(ownerID, epoch)) return nullptr;
        return level->ui_texts.GetInstance(instanceID);
    }

    [[nodiscard]] bool IsValid() const {
        return GetComponent() != nullptr;
    }

    [[nodiscard]] std::string GetText() const {
        const ComponentUIText* text = GetComponent();
        if (text == nullptr) return {};
        return text->text;
    }

    // The words around a shown event variable (the editor's Show Variable).
    [[nodiscard]] std::string GetPrefix() const {
        const ComponentUIText* text = GetComponent();
        return text == nullptr ? std::string{} : text->prefix;
    }

    void SetPrefix(const std::string& value) const {
        if (ComponentUIText* text = GetComponent()) text->prefix = value;
    }

    [[nodiscard]] std::string GetSuffix() const {
        const ComponentUIText* text = GetComponent();
        return text == nullptr ? std::string{} : text->suffix;
    }

    void SetSuffix(const std::string& value) const {
        if (ComponentUIText* text = GetComponent()) text->suffix = value;
    }

    void SetText(const std::string& value) const {
        ComponentUIText* text = GetComponent();
        if (text == nullptr) return;
        text->text = value;
    }

    [[nodiscard]] std::string GetFont() const {
        const ComponentUIText* text = GetComponent();
        if (text == nullptr) return {};
        return text->font;
    }

    void SetFont(const std::string& value) const {
        ComponentUIText* text = GetComponent();
        if (text == nullptr) return;
        text->font = value;
    }

    [[nodiscard]] float GetFontSize() const {
        const ComponentUIText* text = GetComponent();
        if (text == nullptr) return DEFAULT_UI_FONT_SIZE;
        return text->fontSize;
    }

    void SetFontSize(const float value) const {
        ComponentUIText* text = GetComponent();
        if (text == nullptr) return;
        text->fontSize = value;
    }

    [[nodiscard]] Vector4 GetColor() const {
        const ComponentUIText* text = GetComponent();
        if (text == nullptr) return {1.0f, 1.0f, 1.0f, 1.0f};
        return text->color;
    }

    void SetColor(const Vector4& value) const {
        ComponentUIText* text = GetComponent();
        if (text == nullptr) return;
        text->color = value;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Behaviour reference (another script instance, anywhere in the level)
// ---------------------------------------------------------

// Forward declaration: ScriptBehaviourRef::GetEntity() returns a
// ScriptEntity by value and ScriptEntity::GetScript() returns a
// ScriptBehaviourRef by value, so the two are defined with only forward
// declarations of each other's methods here; the actual bodies of the
// cross-referencing methods are inline definitions placed after both structs
// are complete (see "Behaviour <-> Entity cross-reference definitions"
// below ScriptEntity's closing brace).
struct ScriptEntity;

// A safe handle to one specific script (Behaviour) instance, identified by
// its globally-unique ScriptInstanceID rather than by filename - so it stays
// unambiguous even when the target Entity has several scripts attached,
// including duplicates of the same script. Field and function access
// (ref.someField, ref:SomeMethod()) is forwarded straight into the target
// instance's own Lua environment via LuaScriptRuntime, so calling a public
// function on a referenced Behaviour needs no owner-ID or filename lookup on
// the Lua side - see the "Behaviour" usertype registration in LuaSystem.cpp
// (its dynamic_get / dynamic_set are LuaGet/LuaSet).
struct ScriptBehaviourRef {
    Level* level = nullptr;
    ID ownerID = INVALID_ENTITY_ID;
    ScriptInstanceID instanceID = INVALID_SCRIPT_INSTANCE_ID;

    [[nodiscard]] bool IsValid() const {
        return OwnerCurrent() && LuaScriptRuntime::IsInstanceValid(ownerID, instanceID);
    }

    [[nodiscard]] ScriptEntity GetEntity() const;

    // The referenced script's own enabled flag - independent of the
    // Entity's enabled flag (Entity::enabled).
    [[nodiscard]] bool GetEnabled() const {
        if (level == nullptr || !OwnerCurrent()) return false;
        return LuaScriptRuntime::GetInstanceEnabled(*level, ownerID, instanceID);
    }

    void SetEnabled(const bool value) const {
        if (level == nullptr || !OwnerCurrent()) return;
        LuaScriptRuntime::SetInstanceEnabled(*level, ownerID, instanceID, value);
    }

    // Dynamic field/function access into the target instance's environment -
    // only scripts use these.
    //
    // A type with members of its own (dynamic_get/dynamic_set) has no
    // registered ones, so "isValid"/"entity"/"enabled" are handled here by
    // name - see the "Behaviour" registration in LuaSystem.cpp.
    //
    // Declared only here (like GetEntity() above) and defined out-of-line
    // after ScriptEntity is a complete type - LuaGet constructs a
    // luau::object from a ScriptEntity returned by value, which needs
    // ScriptEntity's full definition, not just the forward declaration
    // visible at this point in the file.
    [[nodiscard]] luau::object LuaGet(const std::string& key, luau::this_state state) const;
    void LuaSet(const std::string& key, luau::object value) const;

    // False when the owner is from an earlier level and wasn't carried into this one.
    [[nodiscard]] bool OwnerCurrent() const {
        return level == nullptr || level->IsEntityHandleCurrent(ownerID, epoch);
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Entity (Entity)
// ---------------------------------------------------------

// Tilky's Entity facade. Lua never sees the raw ECS entity or its
// component storages - every field here is either a plain value or another
// safe {Level*, ID} handle, and every accessor null-checks before touching
// the level. Registered to Lua as "Entity" (see LuaEntityBindings.cpp);
// the C++ type name stays ScriptEntity to minimize churn across the engine
// side of the codebase.
struct ScriptEntity {
    Level* level = nullptr;
    ID ownerID = INVALID_ENTITY_ID;

    // The instance ID of this entity's first component in `storage`, or
    // INVALID_COMPONENT_INSTANCE_ID (an invalid handle) when it has none.
    template<typename Storage>
    [[nodiscard]] ComponentInstanceID FirstInstance(Storage Level::* storage) const {
        if (LiveLevel() == nullptr) return INVALID_COMPONENT_INSTANCE_ID;
        const auto* component = (LiveLevel()->*storage).Get(ownerID);
        return component == nullptr ? INVALID_COMPONENT_INSTANCE_ID : component->instanceID;
    }

    [[nodiscard]] Entity* GetEntity() const {
        if (level == nullptr || ownerID == INVALID_ENTITY_ID) return nullptr;
        return level->GetEntityForHandle(ownerID, epoch);
    }

    [[nodiscard]] ID GetID() const {
        return ownerID;
    }

    [[nodiscard]] bool IsValid() const {
        return GetEntity() != nullptr;
    }

    [[nodiscard]] std::string GetName() const {
        const Entity* entity = GetEntity();
        return entity == nullptr ? std::string{} : entity->name;
    }

    void SetName(const std::string& name) const {
        Entity* entity = GetEntity();
        if (entity == nullptr) return;
        entity->name = name;
    }

    // Entity-level active state. Disabling an Entity takes it out of the
    // game (scripts' Update/FixedUpdate skipped with OnDisable/OnEnable
    // fired, no drawing, physics, rays, sounds or events) without touching
    // each component's own flag - see Entity::enabled and
    // ScriptBehaviourRef::GetEnabled/SetEnabled for the per-script flag.
    [[nodiscard]] bool GetEnabled() const {
        const Entity* entity = GetEntity();
        return entity != nullptr && entity->HasFlag(Entity::EntityFlag::ENABLED);
    }

    void SetEnabled(const bool value) const {
        Entity* entity = GetEntity();
        if (entity == nullptr) return;
        LiveLevel()->SetEntityEnabled(*entity, value);
    }

    // Object State, kept in the int32 range. 0 on a destroyed Entity.
    [[nodiscard]] int GetState() const {
        const Entity* entity = GetEntity();
        return entity != nullptr ? entity->state : 0;
    }

    void SetState(const int64_t value) const {
        Entity* entity = GetEntity();
        if (entity == nullptr) return;
        entity->state = ClampObjectState(value);
    }

    // Shader Mask (0-255, clamped) and Draw Only To Mask.
    [[nodiscard]] int GetShaderMask() const {
        const Entity* entity = GetEntity();
        return entity != nullptr ? entity->shaderMask : 0;
    }

    void SetShaderMask(const int64_t value) const {
        if (Entity* entity = GetEntity()) entity->shaderMask = static_cast<uint8_t>(std::clamp<int64_t>(value, 0, 255));
    }

    [[nodiscard]] bool GetMaskOnly() const {
        const Entity* entity = GetEntity();
        return entity != nullptr && entity->HasFlag(Entity::EntityFlag::MASK_ONLY);
    }

    void SetMaskOnly(const bool value) const {
        if (Entity* entity = GetEntity()) entity->SetFlag(Entity::EntityFlag::MASK_ONLY, value);
    }

    // Queues this Entity for destruction. Safe to call from anywhere in
    // a script's lifecycle (Start/Update/FixedUpdate/etc.) - the actual
    // removal (component teardown, OnDestroy on every attached script, then
    // erasing the entity) happens once, after every script has finished
    // running this frame. See LuaScriptRuntime::QueueEntityDestroy.
    void Destroy() const {
        // Its ID can be another entity's in the level being played, when this
        // is from an earlier level or a prefab.
        if (!IsValid() || level != &LevelManager::CurrentLevel()) return;
        LuaScriptRuntime::QueueEntityDestroy(ownerID);
    }

    [[nodiscard]] bool HasTransform() const {
        return LiveLevel() != nullptr && LiveLevel()->transforms.Has(ownerID);
    }

    [[nodiscard]] bool HasSprite() const {
        return LiveLevel() != nullptr && LiveLevel()->sprites.Has(ownerID);
    }

    [[nodiscard]] bool HasAudioSource() const {
        return LiveLevel() != nullptr && LiveLevel()->audioSources.Has(ownerID);
    }

    [[nodiscard]] bool HasScript() const {
        return LiveLevel() != nullptr && LiveLevel()->scripts.HasAny(ownerID);
    }

    // True if this Entity has an attached script whose asset id
    // (ComponentScript::fileName, an Assets-relative path without extension -
    // see LuaScriptSystem's script identity notes) ends in `scriptName`.
    // Matching on the final path segment means both "Health" and
    // "Player/Health" find a script stored at "Assets/Scripts/Player/Health.lua".
    // Use GetScriptById for an unambiguous lookup when several same-named
    // scripts might be attached.
    [[nodiscard]] bool HasScriptNamed(const std::string_view scriptName) const {
        return FindScriptNamed(scriptName) != nullptr;
    }

    // The final path segment of a script id or name ("Player/Health" -> "Health").
    // Plain text, not std::filesystem: a path costs a wide-string conversion on
    // Windows, and GetScript runs this for every script on the entity.
    [[nodiscard]] static std::string_view ScriptNameSegment(const std::string_view name) {
        const std::size_t slash = name.find_last_of("/\\");
        return slash == std::string_view::npos ? name : name.substr(slash + 1);
    }

    // The owner's first script whose id ends in `scriptName`'s final segment.
    [[nodiscard]] const ComponentScript* FindScriptNamed(const std::string_view scriptName) const {
        const Level* live = LiveLevel();
        if (live == nullptr) return nullptr;

        const std::string_view wanted = ScriptNameSegment(scriptName);
        for (const ComponentScript& script : live->scripts.components)
            if (script.ownerID == ownerID && ScriptNameSegment(script.fileName) == wanted) return &script;

        return nullptr;
    }

    // Tags are defined only in Project Settings. Scripts can give an Entity
    // one of them or take it away (AddTag, RemoveTag) but never make a new
    // one, so a typo is an error instead of a tag nothing else knows.
    [[nodiscard]] bool HasTag(const std::string& tag) const {
        const Entity* entity = GetEntity();
        if (entity == nullptr) return false;

        const auto tagId = TagRegistry::Find(tag);
        if (!tagId.has_value()) return false;

        return std::ranges::find(entity->tagIds, *tagId) != entity->tagIds.end();
    }

    [[nodiscard]] int GetTagCount() const {
        const Entity* entity = GetEntity();
        return entity == nullptr ? 0 : static_cast<int>(entity->tagIds.size());
    }

    [[nodiscard]] std::string GetTag(const int luaIndex) const {
        const Entity* entity = GetEntity();
        if (entity == nullptr) throw luau::error("Invalid Entity");

        const int index = luaIndex - 1;

        if (index < 0 || index >= static_cast<int>(entity->tagIds.size()))
            throw luau::error("Entity tag index out of range");

        // A tag deleted from the project but still held here reads as "".
        return TagRegistry::GetName(entity->tagIds[index]).value_or("");
    }

    // A normal tag from Project Settings > Tags; anything else is an error.
    static TagId FindAssignableTag(const std::string& tag, const char* function) {
        const std::optional<TagId> tagId = TagRegistry::Find(tag);

        if (!tagId.has_value())
            throw luau::error(std::string(function) + ": there is no tag \"" + tag + "\" (tags are added in Project Settings > Tags)");
        if (TagRegistry::GetKind(*tagId) == TagRegistry::TagKind::EVENT)
            throw luau::error(std::string(function) + ": \"" + tag + "\" is an Event Tag, which only links events to dispatches");

        return *tagId;
    }

    // False if it already had the tag (or the Entity is gone).
    bool AddTag(const std::string& tag) const {
        const TagId tagId = FindAssignableTag(tag, "AddTag");

        Entity* entity = GetEntity();
        if (entity == nullptr || std::ranges::find(entity->tagIds, tagId) != entity->tagIds.end()) return false;

        entity->tagIds.push_back(tagId);
        return true;
    }

    // False if it didn't have the tag (or the Entity is gone).
    bool RemoveTag(const std::string& tag) const {
        const TagId tagId = FindAssignableTag(tag, "RemoveTag");

        Entity* entity = GetEntity();
        return entity != nullptr && std::erase(entity->tagIds, tagId) > 0;
    }

    [[nodiscard]] bool HasPlayerController() const {
        return LiveLevel() != nullptr && LiveLevel()->playerControllers.Has(ownerID);
    }

    [[nodiscard]] bool HasCamera() const {
        return LiveLevel() != nullptr && LiveLevel()->cameras.Has(ownerID);
    }

    [[nodiscard]] bool HasCollider() const {
        return LiveLevel() != nullptr && LiveLevel()->colliders.Has(ownerID);
    }

    [[nodiscard]] bool HasRigidbody() const {
        return LiveLevel() != nullptr && LiveLevel()->rigidbodies.Has(ownerID);
    }

    [[nodiscard]] bool HasModel() const {
        return LiveLevel() != nullptr && LiveLevel()->models.Has(ownerID);
    }

    [[nodiscard]] bool HasFlipbook() const {
        return LiveLevel() != nullptr && LiveLevel()->flipbooks.Has(ownerID);
    }

    [[nodiscard]] bool HasModelAnimation() const {
        return LiveLevel() != nullptr && LiveLevel()->modelAnimations.Has(ownerID);
    }

    [[nodiscard]] bool HasPathfinder() const {
        return LiveLevel() != nullptr && LiveLevel()->pathfinders.Has(ownerID);
    }

    [[nodiscard]] bool HasMonsterAI() const {
        return LiveLevel() != nullptr && LiveLevel()->monsterAIs.Has(ownerID);
    }
    [[nodiscard]] bool HasParticleEmitter() const {
        return LiveLevel() != nullptr && LiveLevel()->particleEmitters.Has(ownerID);
    }
    [[nodiscard]] bool HasLight() const {
        return LiveLevel() != nullptr && LiveLevel()->lights.Has(ownerID);
    }

    [[nodiscard]] bool HasUITransform() const {
        return LiveLevel() != nullptr && LiveLevel()->ui_transforms.Has(ownerID);
    }

    [[nodiscard]] bool HasUISprite() const {
        return LiveLevel() != nullptr && LiveLevel()->ui_sprites.Has(ownerID);
    }

    [[nodiscard]] bool HasUIText() const {
        return LiveLevel() != nullptr && LiveLevel()->ui_texts.Has(ownerID);
    }

    [[nodiscard]] bool HasUIButton() const {
        return LiveLevel() != nullptr && LiveLevel()->ui_buttons.Has(ownerID);
    }

    [[nodiscard]] bool HasUIToggle() const {
        return LiveLevel() != nullptr && LiveLevel()->ui_toggles.Has(ownerID);
    }

    [[nodiscard]] ScriptTransform GetTransform() const {
        return {LiveLevel(), ownerID};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptSprite GetSprite() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::sprites)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptAudioSource GetAudioSource() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::audioSources)};
    }

    // Looks up an attached script (Behaviour) by asset id, matching only the
    // final path segment - see HasScriptNamed. Returns an invalid
    // ScriptBehaviourRef (IsValid() == false) if no match is attached. When
    // several same-named scripts are attached, this returns the first one
    // found; use GetScriptById for an unambiguous lookup, or GetScripts() to
    // enumerate every instance.
    [[nodiscard]] ScriptBehaviourRef GetScript(const std::string_view scriptName) const {
        const ComponentScript* script = FindScriptNamed(scriptName);
        return {LiveLevel(), ownerID, script != nullptr ? script->instanceID : INVALID_SCRIPT_INSTANCE_ID};
    }

    // Looks up an attached script (Behaviour) by its exact, globally-unique
    // ScriptInstanceID - the unambiguous form of GetScript(name), and what a
    // serialized Behaviour-reference field resolves through.
    [[nodiscard]] ScriptBehaviourRef GetScriptById(const ScriptInstanceID instanceId) const {
        return {LiveLevel(), ownerID, instanceId};
    }

    // Every script attached to this Entity, as Behaviour references.
    [[nodiscard]] std::vector<ScriptBehaviourRef> GetScripts() const {
        std::vector<ScriptBehaviourRef> result;

        if (LiveLevel() == nullptr) return result;

        for (const ComponentScript* script : LiveLevel()->scripts.GetAll(ownerID))
            result.push_back({LiveLevel(), ownerID, script->instanceID});

        return result;
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptPlayerController GetPlayerController() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::playerControllers)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptCamera GetCamera() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::cameras)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptCollider GetCollider() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::colliders)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptRigidbody GetRigidbody() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::rigidbodies)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptModel GetModel() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::models)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptFlipbook GetFlipbook() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::flipbooks)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptModelAnimation GetModelAnimation() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::modelAnimations)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptPathfinder GetPathfinder() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::pathfinders)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptMonsterAI GetMonsterAI() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::monsterAIs)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptParticleEmitter GetParticleEmitter() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::particleEmitters)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptLight GetLight() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::lights)};
    }

    [[nodiscard]] ScriptUITransform GetUITransform() const {
        return {LiveLevel(), ownerID};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptUISprite GetUISprite() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::ui_sprites)};
    }

    // The first one; GetComponents lists them all.
    [[nodiscard]] ScriptUIText GetUIText() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::ui_texts)};
    }

    // The first one, the one that works; GetComponents lists them all.
    [[nodiscard]] ScriptUIButton GetUIButton() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::ui_buttons)};
    }

    // The first one, the one that works; GetComponents lists them all.
    [[nodiscard]] ScriptUIToggle GetUIToggle() const {
        return {LiveLevel(), ownerID, FirstInstance(&Level::ui_toggles)};
    }

    // `level`, or nullptr when this Entity is from an earlier level and
    // wasn't carried into this one.
    [[nodiscard]] Level* LiveLevel() const {
        return level != nullptr && level->IsEntityHandleCurrent(ownerID, epoch) ? level : nullptr;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// Pushing a ScriptEntity to Lua gives the one object already made for that
// entity, if a script still holds it (LuaWrapperCache.cpp). Declared here,
// next to the type, so every file that pushes an entity uses it.
template<>
struct luau::custom_push<ScriptEntity> {
    static void push(lua_State* L, const ScriptEntity& entity);
};

// ---------------------------------------------------------
// Behaviour <-> Entity cross-reference definitions
//
// ScriptBehaviourRef and ScriptEntity refer to each other by value, so this
// one method has to be defined out-of-line, here, after both types are
// complete.
// ---------------------------------------------------------

inline ScriptEntity ScriptBehaviourRef::GetEntity() const {
    // An Entity from the same level as this handle.
    ScriptEntity entity{OwnerCurrent() ? level : nullptr, ownerID};
    entity.epoch = epoch;
    return entity;
}

inline luau::object ScriptBehaviourRef::LuaGet(const std::string& key, const luau::this_state state) const {
    const luau::state_view luaView(state);

    if (key == "isValid") return luau::make_object(luaView, IsValid());
    if (key == "entity") return luau::make_object(luaView, GetEntity());
    if (key == "enabled") return luau::make_object(luaView, GetEnabled());
    if (!OwnerCurrent()) return luau::make_object(luaView, luau::lua_nil);

    return LuaScriptRuntime::GetInstanceField(ownerID, instanceID, key, state);
}

inline void ScriptBehaviourRef::LuaSet(const std::string& key, luau::object value) const {
    if (key == "enabled") {
        SetEnabled(value.as<bool>());
        return;
    }

    // isValid/entity are read-only; a stray write to them is ignored
    // rather than silently poking a same-named field into the target
    // script's environment.
    if (key == "isValid" || key == "entity") return;
    if (!OwnerCurrent()) return;

    LuaScriptRuntime::SetInstanceField(ownerID, instanceID, key, std::move(value));
}

// ---------------------------------------------------------
// Surface texture frames (walls, floors, ceilings)
// ---------------------------------------------------------
namespace LuaSurfaceTextures {
    // {{texture = "...", duration = 0.5, offset = Vector2, scale = Vector2,
    //   flipX = false, flipY = false, scrollSpeed = Vector2, color = Vector4}, ...}
    inline luau::table GetFrames(const SurfaceTexture& texture, const luau::this_state state) {
        luau::state_view lua(state);
        luau::table frames = lua.create_table(static_cast<int>(texture.frames.size()), 0);

        for (size_t i = 0; i < texture.frames.size(); ++i) {
            const TextureFrame& source = texture.frames[i];
            luau::table frame = lua.create_table(0, 8);
            frame["texture"] = source.texture;
            frame["duration"] = source.duration;
            frame["offset"] = source.textureOffset;
            frame["scale"] = source.textureScale;
            frame["flipX"] = source.flipTextureX;
            frame["flipY"] = source.flipTextureY;
            frame["scrollSpeed"] = source.offsetPerSecond;
            frame["color"] = source.color;
            frames[i + 1] = frame;
        }

        return frames;
    }

    // Each entry is a table like GetFrames gives, only `texture` required,
    // or just the texture's path. A key left out keeps what frame i of
    // `current` has (its last frame past the end, defaults with none).
    inline std::vector<TextureFrame> ReadFrames(const luau::table& table, const SurfaceTexture& current) {
        std::vector<TextureFrame> frames;
        const size_t count = table.size();

        for (size_t i = 1; i <= count; ++i) {
            TextureFrame frame;
            if (!current.frames.empty()) frame = current.frames[std::min(i - 1, current.frames.size() - 1)];
            frame.duration = SurfaceTexture::DEFAULT_FRAME_DURATION;

            const luau::object entry = table[i];

            if (entry.is<std::string>()) {
                frame.texture = entry.as<std::string>();
                frames.push_back(std::move(frame));
                continue;
            }

            if (!entry.is<luau::table>())
                throw luau::error("SetFrames expects a list of {texture = \"...\", duration = seconds, ...} tables");

            const luau::table fields = entry.as<luau::table>();
            const luau::optional<std::string> texture = fields["texture"];
            if (!texture) throw luau::error("SetFrames: frame " + std::to_string(i) + " has no texture");

            frame.texture = *texture;
            frame.duration = fields.get_or("duration", frame.duration);
            if (const luau::optional<Vector2> offset = fields["offset"]) frame.textureOffset = *offset;
            if (const luau::optional<Vector2> scale = fields["scale"]) frame.textureScale = *scale;
            if (const luau::optional<bool> flipX = fields["flipX"]) frame.flipTextureX = *flipX;
            if (const luau::optional<bool> flipY = fields["flipY"]) frame.flipTextureY = *flipY;
            if (const luau::optional<Vector2> speed = fields["scrollSpeed"]) frame.offsetPerSecond = *speed;
            if (const luau::optional<Vector4> color = fields["color"]) frame.color = *color;
            frames.push_back(std::move(frame));
        }

        return frames;
    }

    inline void AddFrame(SurfaceTexture& texture, const std::string& frameTexture, const luau::optional<float> duration) {
        texture.AddFrame(frameTexture, duration.value_or(SurfaceTexture::DEFAULT_FRAME_DURATION));
    }

    inline TextureAnimationMode ToMode(const int value) {
        const std::optional<TextureAnimationMode> mode = TextureAnimationModeFromInt(value);
        if (!mode) throw luau::error("Texture animation expects a TextureAnimation value, e.g. TextureAnimation.Loop");
        return *mode;
    }
}

// ---------------------------------------------------------
// Wall
// ---------------------------------------------------------
// A SkyProjection value from Lua (wall pieces, floors and ceilings).
inline SurfaceSkyProjection ToSkyProjection(const int value) {
    for (const SurfaceSkyProjectionInfo& info : SURFACE_SKY_PROJECTIONS)
        if (static_cast<int>(info.projection) == value) return info.projection;
    throw luau::error("Sky projection expects a SkyProjection value, e.g. SkyProjection.Cylinder");
}

struct ScriptWall {
    Level* level = nullptr;
    ID wallID = INVALID_ID;

    [[nodiscard]] Wall* GetWall() const {
        if (level == nullptr || wallID == INVALID_ID || !level->IsGeometryHandleCurrent(epoch, "wall", wallID)) return nullptr;

        const auto it = level->wallIDToIndex.find(wallID);
        if (it == level->wallIDToIndex.end()) return nullptr;

        const size_t index = static_cast<size_t>(it->second);
        if (index >= level->walls.size()) return nullptr;

        return &level->walls[index];
    }

    [[nodiscard]] ID GetID() const {
        return wallID;
    }

    [[nodiscard]] bool IsValid() const {
        return GetWall() != nullptr;
    }

    [[nodiscard]] Vector2 GetStart() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->start;
    }

    [[nodiscard]] Vector2 GetEnd() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->end;
    }

    [[nodiscard]] Vector4 GetColor() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->color;
    }

    void SetColor(const Vector4& value) const {
        Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        wall->color = value;
    }

    [[nodiscard]] WallSurface& GetSurface(const WallSurfaceSlot slot) const {
        Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->Surface(slot);
    }

    [[nodiscard]] bool IsPortal() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->IsPortal();
    }

    // Get: the frame showing right now. Set: one still frame (the
    // animation mode and scroll speed stay).
    [[nodiscard]] std::string GetTopTexture() const { return GetSurface(WallSurfaceSlot::Top).texture.Current(); }
    void SetTopTexture(const std::string& value) const { GetSurface(WallSurfaceSlot::Top).texture.Set(value); }
    void ClearTopTexture() const { SetTopTexture(""); }

    [[nodiscard]] std::string GetBottomTexture() const { return GetSurface(WallSurfaceSlot::Bottom).texture.Current(); }
    void SetBottomTexture(const std::string& value) const { GetSurface(WallSurfaceSlot::Bottom).texture.Set(value); }
    void ClearBottomTexture() const { SetBottomTexture(""); }

    [[nodiscard]] std::string GetMiddleTexture() const { return GetSurface(WallSurfaceSlot::Middle).texture.Current(); }
    void SetMiddleTexture(const std::string& value) const { GetSurface(WallSurfaceSlot::Middle).texture.Set(value); }
    void ClearMiddleTexture() const { SetMiddleTexture(""); }

    // Frames, animation and scroll of one slot; the bindings expose them
    // as Top/Bottom/Middle variants.
    [[nodiscard]] SurfaceTexture& SlotTexture(const WallSurfaceSlot slot) const { return GetSurface(slot).texture; }

    // Offset and scale live on each frame: reading gives the showing frame's,
    // writing sets every frame's.
    [[nodiscard]] Vector2 GetTopTextureOffset() const { return GetSurface(WallSurfaceSlot::Top).texture.Shown().textureOffset; }
    void SetTopTextureOffset(const Vector2& value) const { GetSurface(WallSurfaceSlot::Top).texture.ForEachFrame([&](TextureFrame& frame) { frame.textureOffset = value; }); }

    [[nodiscard]] Vector2 GetBottomTextureOffset() const { return GetSurface(WallSurfaceSlot::Bottom).texture.Shown().textureOffset; }
    void SetBottomTextureOffset(const Vector2& value) const { GetSurface(WallSurfaceSlot::Bottom).texture.ForEachFrame([&](TextureFrame& frame) { frame.textureOffset = value; }); }

    [[nodiscard]] Vector2 GetMiddleTextureOffset() const { return GetSurface(WallSurfaceSlot::Middle).texture.Shown().textureOffset; }
    void SetMiddleTextureOffset(const Vector2& value) const { GetSurface(WallSurfaceSlot::Middle).texture.ForEachFrame([&](TextureFrame& frame) { frame.textureOffset = value; }); }

    [[nodiscard]] Vector2 GetTopTextureScale() const { return GetSurface(WallSurfaceSlot::Top).texture.Shown().textureScale; }
    void SetTopTextureScale(const Vector2& value) const { GetSurface(WallSurfaceSlot::Top).texture.ForEachFrame([&](TextureFrame& frame) { frame.textureScale = value; }); }

    [[nodiscard]] Vector2 GetBottomTextureScale() const { return GetSurface(WallSurfaceSlot::Bottom).texture.Shown().textureScale; }
    void SetBottomTextureScale(const Vector2& value) const { GetSurface(WallSurfaceSlot::Bottom).texture.ForEachFrame([&](TextureFrame& frame) { frame.textureScale = value; }); }

    [[nodiscard]] Vector2 GetMiddleTextureScale() const { return GetSurface(WallSurfaceSlot::Middle).texture.Shown().textureScale; }
    void SetMiddleTextureScale(const Vector2& value) const { GetSurface(WallSurfaceSlot::Middle).texture.ForEachFrame([&](TextureFrame& frame) { frame.textureScale = value; }); }

    // Each piece's own color, multiplied with the wall's color; alpha 0 hides the piece.
    // Like offset and scale it lives on each frame: reading gives the
    // showing frame's, writing sets every frame's.
    [[nodiscard]] Vector4 GetTopColor() const { return GetSurface(WallSurfaceSlot::Top).texture.ShownColor(); }
    void SetTopColor(const Vector4& value) const { GetSurface(WallSurfaceSlot::Top).texture.SetColor(value); }

    [[nodiscard]] Vector4 GetBottomColor() const { return GetSurface(WallSurfaceSlot::Bottom).texture.ShownColor(); }
    void SetBottomColor(const Vector4& value) const { GetSurface(WallSurfaceSlot::Bottom).texture.SetColor(value); }

    [[nodiscard]] Vector4 GetMiddleColor() const { return GetSurface(WallSurfaceSlot::Middle).texture.ShownColor(); }
    void SetMiddleColor(const Vector4& value) const { GetSurface(WallSurfaceSlot::Middle).texture.SetColor(value); }

    // Each piece's Sky tick (SurfaceSky) and its SkyProjection.
    [[nodiscard]] bool GetTopSky() const { return GetSurface(WallSurfaceSlot::Top).sky.enabled; }
    void SetTopSky(const bool value) const { GetSurface(WallSurfaceSlot::Top).sky.enabled = value; }

    [[nodiscard]] bool GetBottomSky() const { return GetSurface(WallSurfaceSlot::Bottom).sky.enabled; }
    void SetBottomSky(const bool value) const { GetSurface(WallSurfaceSlot::Bottom).sky.enabled = value; }

    [[nodiscard]] bool GetMiddleSky() const { return GetSurface(WallSurfaceSlot::Middle).sky.enabled; }
    void SetMiddleSky(const bool value) const { GetSurface(WallSurfaceSlot::Middle).sky.enabled = value; }

    [[nodiscard]] int GetTopSkyProjection() const { return static_cast<int>(GetSurface(WallSurfaceSlot::Top).sky.projection); }
    void SetTopSkyProjection(const int value) const { GetSurface(WallSurfaceSlot::Top).sky.projection = ToSkyProjection(value); }

    [[nodiscard]] int GetBottomSkyProjection() const { return static_cast<int>(GetSurface(WallSurfaceSlot::Bottom).sky.projection); }
    void SetBottomSkyProjection(const int value) const { GetSurface(WallSurfaceSlot::Bottom).sky.projection = ToSkyProjection(value); }

    [[nodiscard]] int GetMiddleSkyProjection() const { return static_cast<int>(GetSurface(WallSurfaceSlot::Middle).sky.projection); }
    void SetMiddleSkyProjection(const int value) const { GetSurface(WallSurfaceSlot::Middle).sky.projection = ToSkyProjection(value); }

    [[nodiscard]] int GetTopAnchor() const { return static_cast<int>(GetSurface(WallSurfaceSlot::Top).anchor); }
    void SetTopAnchor(const int value) const { GetSurface(WallSurfaceSlot::Top).anchor = ToAnchor(value); }

    [[nodiscard]] int GetBottomAnchor() const { return static_cast<int>(GetSurface(WallSurfaceSlot::Bottom).anchor); }
    void SetBottomAnchor(const int value) const { GetSurface(WallSurfaceSlot::Bottom).anchor = ToAnchor(value); }

    [[nodiscard]] int GetMiddleAnchor() const { return static_cast<int>(GetSurface(WallSurfaceSlot::Middle).anchor); }
    void SetMiddleAnchor(const int value) const { GetSurface(WallSurfaceSlot::Middle).anchor = ToAnchor(value); }

    [[nodiscard]] bool GetMiddleHasCollision() const { return CheckedWall().HasFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION); }
    void SetMiddleHasCollision(const bool value) const { CheckedWall().SetFlag(Wall::WallFlag::MIDDLE_HAS_COLLISION, value); }

    [[nodiscard]] bool GetMiddleIgnoredByRaycast() const { return CheckedWall().HasFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST); }
    void SetMiddleIgnoredByRaycast(const bool value) const { CheckedWall().SetFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST, value); }

    [[nodiscard]] bool GetUpperLowerIgnoredByRaycast() const { return CheckedWall().HasFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST); }
    void SetUpperLowerIgnoredByRaycast(const bool value) const { CheckedWall().SetFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST, value); }

    [[nodiscard]] bool GetBlocksPathfinders() const { return CheckedWall().HasFlag(Wall::WallFlag::BLOCKS_PATHFINDERS); }
    void SetBlocksPathfinders(const bool value) const { CheckedWall().SetFlag(Wall::WallFlag::BLOCKS_PATHFINDERS, value); }

    [[nodiscard]] bool GetBlocksSound() const { return CheckedWall().HasFlag(Wall::WallFlag::BLOCKS_SOUND); }
    void SetBlocksSound(const bool value) const { CheckedWall().SetFlag(Wall::WallFlag::BLOCKS_SOUND, value); }

    // Automap: Secret is the editor's checkbox, Seen is set by the renderer
    // once the wall was on screen (set it to reveal a wall, e.g. an area map).
    [[nodiscard]] bool GetAutomapSecret() const { return CheckedWall().IsAutomapSecret(); }
    void SetAutomapSecret(const bool value) const { CheckedWall().SetAutomapBit(WALL_AUTOMAP_SECRET, value); }

    [[nodiscard]] bool GetAutomapSeen() const { return CheckedWall().IsAutomapSeen(); }
    void SetAutomapSeen(const bool value) const { CheckedWall().SetAutomapBit(WALL_AUTOMAP_SEEN, value); }

    // Object State, kept in the int32 range.
    [[nodiscard]] int GetState() const { return CheckedWall().state; }
    void SetState(const int64_t value) const { CheckedWall().state = ClampObjectState(value); }
    [[nodiscard]] int GetShaderMask() const { return CheckedWall().shaderMask; }
    void SetShaderMask(const int64_t value) const { CheckedWall().shaderMask = static_cast<uint8_t>(std::clamp<int64_t>(value, 0, 255)); }
    [[nodiscard]] bool GetMaskOnly() const { return CheckedWall().HasFlag(Wall::WallFlag::MASK_ONLY); }
    void SetMaskOnly(const bool value) const { CheckedWall().SetFlag(Wall::WallFlag::MASK_ONLY, value); }

    [[nodiscard]] Wall& CheckedWall() const {
        Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return *wall;
    }

    static WallTextureAnchor ToAnchor(const int value) {
        const std::optional<WallTextureAnchor> anchor = WallTextureAnchorFromInt(value);
        if (!anchor) throw luau::error("Wall anchor expects a WallAnchor value, e.g. WallAnchor.TopEdge");
        return *anchor;
    }

    [[nodiscard]] bool HasTag(const std::string& tag) const
    {
        const Wall* wall = GetWall();

        if (wall == nullptr) throw luau::error("Invalid Wall");

        const auto tagId = TagRegistry::Find(tag);

        if (!tagId.has_value()) return false;

        return std::ranges::find(wall->tagIds, *tagId) != wall->tagIds.end();
    }

    // Tags are assigned only from the editor (Project Settings + the
    // Sector/Wall/Entity inspectors) - scripts can query them (HasTag,
    // tagCount, GetTag) but never add/remove/rename one, so gameplay code
    // can't drift a wall's tags out of sync with what a level designer set.
    [[nodiscard]] int GetTagCount() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return static_cast<int>(wall->tagIds.size());
    }

    [[nodiscard]] std::string GetTag(const int luaIndex) const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");

        const int index = luaIndex - 1;

        if (index < 0 || index >= static_cast<int>(wall->tagIds.size()))
            throw luau::error("Wall tag index out of range");

        // A tag deleted from the project but still held here reads as "".
        return TagRegistry::GetName(wall->tagIds[index]).value_or("");
    }

    [[nodiscard]] ID GetFrontSector() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->frontSector;
    }

    [[nodiscard]] ID GetBackSector() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->backSector;
    }

    [[nodiscard]] Vector2 GetDir() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->dir;
    }

    [[nodiscard]] Vector2 GetNormal() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->normal;
    }

    [[nodiscard]] float GetLength() const {
        const Wall* wall = GetWall();
        if (wall == nullptr) throw luau::error("Invalid Wall");
        return wall->length;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Sector floor
// ---------------------------------------------------------

struct ScriptSectorFloor {
    Level* level = nullptr;
    ID sectorID = INVALID_ID;
    int floorIndex = -1;

    [[nodiscard]] Sector* GetSector() const {
        if (level == nullptr || sectorID == INVALID_ID || !level->IsGeometryHandleCurrent(epoch, "sector", sectorID)) return nullptr;

        const auto it = level->sectorIDToIndex.find(sectorID);
        if (it == level->sectorIDToIndex.end()) return nullptr;

        const size_t sectorIndex = static_cast<size_t>(it->second);
        if (sectorIndex >= level->sectors.size()) return nullptr;

        return &level->sectors[sectorIndex];
    }

    [[nodiscard]] SectorFloor& CheckedSectorFloor() const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return *floor;
    }

    [[nodiscard]] SectorFloor* GetSectorFloor() const {
        Sector* sector = GetSector();

        if (sector == nullptr ||
            floorIndex < 0 ||
            floorIndex >= static_cast<int>(sector->floors.size())) {
            return nullptr;
        }

        return &sector->floors[floorIndex];
    }

    // This floor's own tags (the sector's aren't counted: Sector:HasTag).
    [[nodiscard]] bool HasTag(const std::string& tag) const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        const auto tagId = TagRegistry::Find(tag);
        return tagId.has_value() && std::ranges::find(floor->tagIds, *tagId) != floor->tagIds.end();
    }

    [[nodiscard]] int GetTagCount() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return static_cast<int>(floor->tagIds.size());
    }

    [[nodiscard]] std::string GetTag(const int luaIndex) const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        const int index = luaIndex - 1;
        if (index < 0 || index >= static_cast<int>(floor->tagIds.size())) throw luau::error("SectorFloor tag index out of range");
        return TagRegistry::GetName(floor->tagIds[index]).value_or("");
    }

    [[nodiscard]] int GetIndex() const {
        return floorIndex + 1;
    }

    // This floor's Object State, kept in the int32 range. Not passed on to child
    // sectors: it's the floor's own, like its tags.
    [[nodiscard]] int GetState() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->state;
    }

    void SetState(const int64_t value) const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        floor->state = ClampObjectState(value);
    }

    // Shader Mask (0-255, clamped) and Draw Only To Mask, the floor's own.
    [[nodiscard]] int GetShaderMask() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->shaderMask;
    }

    void SetShaderMask(const int64_t value) const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        floor->shaderMask = static_cast<uint8_t>(std::clamp<int64_t>(value, 0, 255));
    }

    [[nodiscard]] bool GetMaskOnly() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->HasFlag(SectorFloor::SectorFloorFlag::MASK_ONLY);
    }

    void SetMaskOnly(const bool value) const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        floor->SetFlag(SectorFloor::SectorFloorFlag::MASK_ONLY, value);
    }

    [[nodiscard]] bool IsValid() const {
        return GetSectorFloor() != nullptr;
    }

    // Every setter below makes its write through here, so the change also
    // reaches the sector's children, same as an edit in the inspector
    // (Level::PropagateSectorChanges).
    template<typename Write>
    void WriteAndPropagate(Write&& write) const {
        Sector* sector = GetSector();
        if (sector == nullptr || GetSectorFloor() == nullptr) throw luau::error("Invalid SectorFloor");

        if (sector->children.empty()) {
            write();
            return;
        }

        const std::vector<SectorFloor> floorsBefore = sector->floors;
        write();
        level->PropagateSectorChanges(sectorID, floorsBefore, sector->light);
    }

    [[nodiscard]] float GetFloorHeight() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->floor.height;
    }

    void SetFloorHeight(const float value) const {
        Sector* sector = GetSector();
        SectorFloor* floor = GetSectorFloor();

        if (sector == nullptr || floor == nullptr) throw luau::error("Invalid SectorFloor");
        if (value >= floor->ceiling.height) throw luau::error("Sector floor height must be below its ceiling");
        if (floorIndex > 0 &&
            value < sector->floors[floorIndex - 1].ceiling.height) {
            throw luau::error("Sector floor interval overlaps the previous interval");
        }

        WriteAndPropagate([&] { floor->floor.height = value; });
    }

    [[nodiscard]] float GetCeilingHeight() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->ceiling.height;
    }

    void SetCeilingHeight(const float value) const {
        Sector* sector = GetSector();
        SectorFloor* floor = GetSectorFloor();

        if (sector == nullptr || floor == nullptr) throw luau::error("Invalid SectorFloor");
        if (value <= floor->floor.height) throw luau::error("Sector ceiling height must be above its floor");
        if (floorIndex + 1 < static_cast<int>(sector->floors.size()) &&
            value > sector->floors[floorIndex + 1].floor.height) {
            throw luau::error("Sector floor interval overlaps the next interval");
        }

        WriteAndPropagate([&] { floor->ceiling.height = value; });
    }

    [[nodiscard]] Vector4 GetFloorColor() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->floor.texture.ShownColor();
    }

    void SetFloorColor(const Vector4& value) const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        WriteAndPropagate([&] { floor->floor.texture.SetColor(value); });
    }

    [[nodiscard]] Vector4 GetCeilingColor() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->ceiling.texture.ShownColor();
    }

    void SetCeilingColor(const Vector4& value) const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        WriteAndPropagate([&] { floor->ceiling.texture.SetColor(value); });
    }

    // The floor's and ceiling's Sky tick (SurfaceSky) and SkyProjection.
    [[nodiscard]] bool GetFloorSky() const { return CheckedSectorFloor().floor.sky.enabled; }
    void SetFloorSky(const bool value) const {
        SectorFloor& floor = CheckedSectorFloor();
        WriteAndPropagate([&] { floor.floor.sky.enabled = value; });
    }

    [[nodiscard]] bool GetCeilingSky() const { return CheckedSectorFloor().ceiling.sky.enabled; }
    void SetCeilingSky(const bool value) const {
        SectorFloor& floor = CheckedSectorFloor();
        WriteAndPropagate([&] { floor.ceiling.sky.enabled = value; });
    }

    [[nodiscard]] int GetFloorSkyProjection() const { return static_cast<int>(CheckedSectorFloor().floor.sky.projection); }
    void SetFloorSkyProjection(const int value) const {
        const SurfaceSkyProjection projection = ToSkyProjection(value);
        SectorFloor& floor = CheckedSectorFloor();
        WriteAndPropagate([&] { floor.floor.sky.projection = projection; });
    }

    [[nodiscard]] int GetCeilingSkyProjection() const { return static_cast<int>(CheckedSectorFloor().ceiling.sky.projection); }
    void SetCeilingSkyProjection(const int value) const {
        const SurfaceSkyProjection projection = ToSkyProjection(value);
        SectorFloor& floor = CheckedSectorFloor();
        WriteAndPropagate([&] { floor.ceiling.sky.projection = projection; });
    }

    // Get: the frame showing right now. Set: one still frame (the
    // animation mode and scroll speed stay).
    [[nodiscard]] std::string GetFloorTexture() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->floor.texture.Current();
    }

    void SetFloorTexture(const std::string& value) const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        WriteAndPropagate([&] { floor->floor.texture.Set(value); });
    }

    void ClearFloorTexture() const {
        SetFloorTexture("");
    }

    [[nodiscard]] std::string GetCeilingTexture() const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return floor->ceiling.texture.Current();
    }

    void SetCeilingTexture(const std::string& value) const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        WriteAndPropagate([&] { floor->ceiling.texture.Set(value); });
    }

    void ClearCeilingTexture() const {
        SetCeilingTexture("");
    }

    // Frames, animation and scroll of the floor or ceiling; the bindings
    // expose them as Floor/Ceiling variants.
    [[nodiscard]] const SurfaceTexture& ReadTexture(const bool ceiling) const {
        const SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return ceiling ? floor->ceiling.texture : floor->floor.texture;
    }

    // Child sectors follow, same as every other SectorFloor write.
    template<typename Write>
    void WriteTexture(const bool ceiling, Write&& write) const {
        SectorFloor* floor = GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        WriteAndPropagate([&] { write(ceiling ? floor->ceiling.texture : floor->floor.texture); });
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

// ---------------------------------------------------------
// Sector
// ---------------------------------------------------------

struct ScriptSector {
    Level* level = nullptr;
    ID sectorID = INVALID_ID;

    [[nodiscard]] Sector* GetSector() const {
        if (level == nullptr || sectorID == INVALID_ID || !level->IsGeometryHandleCurrent(epoch, "sector", sectorID)) return nullptr;

        const auto it = level->sectorIDToIndex.find(sectorID);
        if (it == level->sectorIDToIndex.end()) return nullptr;

        const size_t index = static_cast<size_t>(it->second);
        if (index >= level->sectors.size()) return nullptr;

        return &level->sectors[index];
    }

    [[nodiscard]] ID GetID() const {
        return sectorID;
    }

    [[nodiscard]] bool IsValid() const {
        return GetSector() != nullptr;
    }

    // Sector::name itself - no separate Lua-side copy.
    [[nodiscard]] std::string GetName() const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return sector->name;
    }

    void SetName(const std::string& value) const {
        Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        sector->name = value;
    }

    // Shortcut for GetFloor(1).floorHeight: the first floor interval's floor,
    // which is also the one the rest of the engine treats as "the" sector
    // floor (floors[0]). Goes through ScriptSectorFloor so it shares that
    // type's validation (must stay below its ceiling / not overlap the
    // previous interval) instead of duplicating it. Sectors with several
    // floors reach the others through GetFloor(n).
    [[nodiscard]] float GetFloorHeight() const {
        return GetFloor(1).GetFloorHeight();
    }

    void SetFloorHeight(const float value) const {
        GetFloor(1).SetFloorHeight(value);
    }

    [[nodiscard]] Vector3 GetLight() const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return sector->light;
    }

    void SetLight(const Vector3 &value) const {
        Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");

        const Vector3 lightBefore = sector->light;
        sector->light = value;

        // Setting the light directly overrides a FadeLight in progress.
        sector->lightFade.active = false;

        // Passes the change on to child sectors, same as the inspector.
        level->PropagateSectorChanges(sectorID, sector->floors, lightBefore);
    }

    [[nodiscard]] int GetFloorCount() const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return static_cast<int>(sector->floors.size());
    }

    [[nodiscard]] ScriptSectorFloor GetFloor(const int luaIndex) const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");

        const int index = luaIndex - 1;

        if (index < 0 || index >= static_cast<int>(sector->floors.size())) {
            throw luau::error("Sector floor index out of range");
        }

        return {
            .level = level,
            .sectorID = sectorID,
            .floorIndex = index
        };
    }

    // Floor/ceiling movement. The moving itself is SectorFloor's
    // (SurfaceMove / UpdateMovement, ticked by Level::UpdateSectorMovement),
    // these only validate the Lua arguments and start or query it.
    [[nodiscard]] SectorFloor& GetMovableFloor(const int luaIndex) const {
        SectorFloor* floor = GetFloor(luaIndex).GetSectorFloor();
        if (floor == nullptr) throw luau::error("Invalid SectorFloor");
        return *floor;
    }

    static void CheckMoveArguments(const float speedOrSeconds, const float gap, const bool isDuration) {
        if (isDuration ? speedOrSeconds < 0.0f : speedOrSeconds <= 0.0f)
            throw luau::error(isDuration ? "Move time must not be negative" : "Move speed must be above 0");
        if (gap < 0.0f) throw luau::error("Move gap must not be negative");
    }

    // Lua passes a SectorCollision value as a plain integer.
    static SectorCollision CheckCollision(const int collision) {
        if (collision < SECTOR_FORCE_MOVE || collision > SECTOR_DONT_MOVE)
            throw luau::error("Move collision expects a SectorCollision value, e.g. SectorCollision.Stop");
        return static_cast<SectorCollision>(collision);
    }

    void MoveFloorToCeiling(const int luaIndex, const float speed, const float gap, const int collision) const {
        CheckMoveArguments(speed, gap, false);
        GetMovableFloor(luaIndex).MoveFloorToCeiling(speed, gap, CheckCollision(collision));
    }

    void MoveCeilingToFloor(const int luaIndex, const float speed, const float gap, const int collision) const {
        CheckMoveArguments(speed, gap, false);
        GetMovableFloor(luaIndex).MoveCeilingToFloor(speed, gap, CheckCollision(collision));
    }

    void MoveFloorToCeilingOverTime(const int luaIndex, const float seconds, const float gap, const int collision) const {
        CheckMoveArguments(seconds, gap, true);
        GetMovableFloor(luaIndex).MoveFloorToCeilingOverTime(seconds, gap, CheckCollision(collision));
    }

    void MoveCeilingToFloorOverTime(const int luaIndex, const float seconds, const float gap, const int collision) const {
        CheckMoveArguments(seconds, gap, true);
        GetMovableFloor(luaIndex).MoveCeilingToFloorOverTime(seconds, gap, CheckCollision(collision));
    }

    [[nodiscard]] bool IsMoving(const int luaIndex) const {
        return GetMovableFloor(luaIndex).IsMoving();
    }

    void StopMoving(const int luaIndex) const {
        (void)GetMovableFloor(luaIndex); // checks the index
        level->StopSectorMoves(sectorID, luaIndex - 1, true, true);
    }

    [[nodiscard]] int GetVertexCount() const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return static_cast<int>(sector->vertices.size());
    }

    [[nodiscard]] Vector2 GetVertex(const int luaIndex) const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");

        const int index = luaIndex - 1;

        if (index < 0 || index >= static_cast<int>(sector->vertices.size())) {
            throw luau::error("Sector vertex index out of range");
        }

        return sector->vertices[index];
    }

    [[nodiscard]] int GetWallCount() const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return static_cast<int>(sector->walls.size());
    }

    [[nodiscard]] ScriptWall GetWall(const int luaIndex) const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");

        const int index = luaIndex - 1;

        if (index < 0 || index >= static_cast<int>(sector->walls.size())) {
            throw luau::error("Sector wall index out of range");
        }

        const Wall* wall = sector->walls[index];

        if (wall == nullptr) {
            return {
                .level = level,
                .wallID = INVALID_ID
            };
        }

        return {
            .level = level,
            .wallID = wall->id
        };
    }

    [[nodiscard]] int GetEntityCount() const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return static_cast<int>(sector->entitiesInside.size());
    }

    [[nodiscard]] ScriptEntity GetEntity(const int luaIndex) const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");

        const int index = luaIndex - 1;

        if (index < 0 || index >= static_cast<int>(sector->entitiesInside.size())) {
            throw luau::error("Sector entity index out of range");
        }

        return {
            .level = level,
            .ownerID = sector->entitiesInside[index]
        };
    }

    [[nodiscard]] int GetNeighborCount() const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return static_cast<int>(sector->neighbors.size());
    }

    [[nodiscard]] ScriptSector GetNeighbor(const int luaIndex) const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");

        const int index = luaIndex - 1;

        if (index < 0 || index >= static_cast<int>(sector->neighbors.size())) {
            throw luau::error("Sector neighbor index out of range");
        }

        const Sector* neighbor = sector->neighbors[index];

        if (neighbor == nullptr) {
            return {
                .level = level,
                .sectorID = INVALID_ID
            };
        }

        return {
            .level = level,
            .sectorID = neighbor->id
        };
    }

    // Tags are assigned only from the editor (Project Settings + the
    // Sector/Wall/Entity inspectors) - scripts can query them (HasTag,
    // tagCount, GetTag) but never add/remove/rename one, so gameplay code
    // can't drift a sector's tags out of sync with what a level designer set.
    // Tags are on floors: floor `luaFloorIndex`'s (1-based), or any
    // floor's when it's left out (0).
    [[nodiscard]] bool HasTag(const std::string& tag, const int luaFloorIndex = 0) const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");

        if (luaFloorIndex != 0 && (luaFloorIndex < 1 || luaFloorIndex > static_cast<int>(sector->floors.size())))
            throw luau::error("Sector:HasTag: floor index out of range");

        const auto tagId = TagRegistry::Find(tag);
        if (!tagId.has_value()) return false;

        const auto has = [&](const std::vector<uint16_t>& tags) { return std::ranges::find(tags, *tagId) != tags.end(); };
        if (luaFloorIndex != 0) return has(sector->floors[luaFloorIndex - 1].tagIds);
        return std::ranges::any_of(sector->floors, [&](const SectorFloor& floor) { return has(floor.tagIds); });
    }

    // The floor (1-based) whose floor-to-ceiling space `position` is in, or
    // the nearest one.
    [[nodiscard]] int GetFloorIndexAt(const Vector3& position) const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return MapQueries::FindFloorAtHeight(*sector, {position.x, position.z}, position.y + 0.01f) + 1;
    }

    // Every floor's tags, without duplicates, floor 1's first.
    [[nodiscard]] static std::vector<uint16_t> AllFloorTags(const Sector& sector) {
        std::vector<uint16_t> tags;
        for (const SectorFloor& floor : sector.floors)
            for (const uint16_t tag : floor.tagIds)
                if (std::ranges::find(tags, tag) == tags.end()) tags.push_back(tag);
        return tags;
    }

    [[nodiscard]] int GetTagCount() const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return static_cast<int>(AllFloorTags(*sector).size());
    }

    [[nodiscard]] std::string GetTag(const int luaIndex) const {
        const Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");

        const std::vector<uint16_t> tags = AllFloorTags(*sector);
        const int index = luaIndex - 1;

        if (index < 0 || index >= static_cast<int>(tags.size()))
            throw luau::error("Sector tag index out of range");

        // A tag deleted from the project but still held here reads as "".
        return TagRegistry::GetName(tags[index]).value_or("");
    }

    // ---------------------------------------------------------------------
    // Everything below backs the Sector functions listed in docs/sector.md.
    // ---------------------------------------------------------------------

    [[nodiscard]] Sector& RequireSector() const {
        Sector* sector = GetSector();
        if (sector == nullptr) throw luau::error("Invalid Sector");
        return *sector;
    }

    // ---- Occupancy ------------------------------------------------------
    // Read from Sector::entitiesInside, which
    // ComponentTransform::UpdateObjectSectorAndFloor keeps current as
    // entities move. An entity is inside exactly one sector - the innermost
    // one containing its (x, z) position, height ignored - so an entity
    // standing in a child sector (a pillar, a platform) is not inside the
    // parent. Entities without a Transform are never inside any sector.

    [[nodiscard]] bool ContainsEntity(const ScriptEntity& entity) const {
        const Sector& sector = RequireSector();
        if (entity.level != level || !entity.IsValid()) return false;
        return std::ranges::find(sector.entitiesInside, entity.ownerID) != sector.entitiesInside.end();
    }

    [[nodiscard]] bool ContainsEntityWithTag(const std::string& tag) const {
        const Sector& sector = RequireSector();

        return std::ranges::any_of(sector.entitiesInside, [&](const ID id) {
            return ScriptEntity{level, id}.HasTag(tag);
        });
    }

    [[nodiscard]] std::vector<ScriptEntity> GetEntities() const {
        const Sector& sector = RequireSector();

        std::vector<ScriptEntity> result;
        result.reserve(sector.entitiesInside.size());
        for (const ID id : sector.entitiesInside) result.push_back({level, id});
        return result;
    }

    [[nodiscard]] std::vector<ScriptEntity> GetEntitiesWithTag(const std::string& tag) const {
        const Sector& sector = RequireSector();

        std::vector<ScriptEntity> result;
        for (const ID id : sector.entitiesInside) {
            const ScriptEntity entity{level, id};
            if (entity.HasTag(tag)) result.push_back(entity);
        }
        return result;
    }

    [[nodiscard]] int CountEntities() const {
        return GetEntityCount();
    }

    [[nodiscard]] int CountEntitiesWithTag(const std::string& tag) const {
        return static_cast<int>(GetEntitiesWithTag(tag).size());
    }

    [[nodiscard]] bool IsEmpty() const {
        return RequireSector().entitiesInside.empty();
    }

    // ---- Moving to a set height -----------------------------------------

    void MoveFloorTo(const int luaIndex, const float height, const float speed, const int collision) const {
        CheckMoveArguments(speed, 0.0f, false);
        GetMovableFloor(luaIndex).MoveFloorTo(height, speed, CheckCollision(collision));
    }

    void MoveCeilingTo(const int luaIndex, const float height, const float speed, const int collision) const {
        CheckMoveArguments(speed, 0.0f, false);
        GetMovableFloor(luaIndex).MoveCeilingTo(height, speed, CheckCollision(collision));
    }

    void MoveFloorToOverTime(const int luaIndex, const float height, const float seconds, const int collision) const {
        CheckMoveArguments(seconds, 0.0f, true);
        GetMovableFloor(luaIndex).MoveFloorToOverTime(height, seconds, CheckCollision(collision));
    }

    void MoveCeilingToOverTime(const int luaIndex, const float height, const float seconds, const int collision) const {
        CheckMoveArguments(seconds, 0.0f, true);
        GetMovableFloor(luaIndex).MoveCeilingToOverTime(height, seconds, CheckCollision(collision));
    }

    [[nodiscard]] bool IsFloorMoving(const int luaIndex) const {
        return GetMovableFloor(luaIndex).IsFloorMoving();
    }

    [[nodiscard]] bool IsCeilingMoving(const int luaIndex) const {
        return GetMovableFloor(luaIndex).IsCeilingMoving();
    }

    // ---- Light fading -----------------------------------------------------

    void FadeLight(const Vector3& color, const float seconds) const {
        if (seconds < 0.0f) throw luau::error("Fade time must not be negative");

        Sector& sector = RequireSector();
        sector.lightFade = {true, sector.light, color, 0.0f, seconds};
    }

    [[nodiscard]] bool IsLightFading() const {
        return RequireSector().lightFade.active;
    }

    // ---- Shape ------------------------------------------------------------
    // All in map space: Vector2 x/y are world x/z. Measured from the
    // triangles, so holes (child sectors) are not part of the area.

    [[nodiscard]] float GetArea() const {
        float area = 0.0f;
        for (const Triangle& triangle : RequireSector().triangles) area += TriangleArea(triangle);
        return area;
    }

    // Area-weighted centroid. Can fall outside the sector for L-shapes and
    // rings, like any centroid.
    [[nodiscard]] Vector2 GetCenter() const {
        const Sector& sector = RequireSector();

        float totalArea = 0.0f;
        float x = 0.0f;
        float y = 0.0f;

        for (const Triangle& triangle : sector.triangles) {
            const float area = TriangleArea(triangle);
            totalArea += area;
            x += area * (triangle.a.x + triangle.b.x + triangle.c.x) / 3.0f;
            y += area * (triangle.a.y + triangle.b.y + triangle.c.y) / 3.0f;
        }

        if (totalArea <= 0.0f) {
            // Degenerate sector: fall back to the average vertex.
            if (sector.vertices.empty()) return {0.0f, 0.0f};
            for (const Vector2& vertex : sector.vertices) { x += vertex.x; y += vertex.y; }
            const auto count = static_cast<float>(sector.vertices.size());
            return {x / count, y / count};
        }

        return {x / totalArea, y / totalArea};
    }

    [[nodiscard]] std::tuple<Vector2, Vector2> GetBounds() const {
        Vector2 minimum, maximum;
        ComputeBounds(RequireSector(), minimum, maximum);
        return {minimum, maximum};
    }

    // Uniformly distributed point inside the sector. The three randoms are
    // in [0, 1]; the Lua binding feeds them from the mathT random generator
    // so RandomSeed covers this too.
    [[nodiscard]] Vector2 PointInside(const float pick, float u, float v) const {
        const Sector& sector = RequireSector();
        if (sector.triangles.empty()) throw luau::error("Sector has no area");

        const float totalArea = GetArea();
        float remaining = pick * totalArea;
        const Triangle* chosen = &sector.triangles.back();

        for (const Triangle& triangle : sector.triangles) {
            remaining -= TriangleArea(triangle);
            if (remaining <= 0.0f) { chosen = &triangle; break; }
        }

        if (u + v > 1.0f) { u = 1.0f - u; v = 1.0f - v; }

        return {
            chosen->a.x + (chosen->b.x - chosen->a.x) * u + (chosen->c.x - chosen->a.x) * v,
            chosen->a.y + (chosen->b.y - chosen->a.y) * u + (chosen->c.y - chosen->a.y) * v
        };
    }

    // ---- Distance to the outline -------------------------------------------
    // Map space (x, z), height ignored. Measured to the outer boundary and to
    // every hole (child sector), and 0 while the entity is inside. Standing
    // in a child sector counts as outside, same as ContainsEntity.

    [[nodiscard]] float DistanceToSector(const ScriptEntity& entity) const {
        return std::sqrt(DistanceToSectorSquared(entity));
    }

    [[nodiscard]] float DistanceToSectorSquared(const ScriptEntity& entity) const {
        const ComponentTransform* transform = entity.GetTransform().GetComponent();
        if (transform == nullptr) throw luau::error("Entity has no Transform");

        const Sector& sector = RequireSector();
        const Vector2 point{transform->position.x, transform->position.z};
        if (Geometry::IsPointInPolygon(sector.vertices, sector.innerLoops, point)) return 0.0f;

        float best = LoopDistanceSquared(sector.vertices, point);
        for (const std::vector<Vector2>& hole : sector.innerLoops)
            best = std::min(best, LoopDistanceSquared(hole, point));
        return best;
    }

    // ---- Heights at a point (slopes included) ------------------------------

    [[nodiscard]] float GetFloorHeightAt(const Vector2& point, const int luaIndex) const {
        Vector2 minimum, maximum;
        ComputeBounds(RequireSector(), minimum, maximum);
        return SurfaceHeightAt(GetMovableFloor(luaIndex).floor, minimum, maximum, point);
    }

    [[nodiscard]] float GetCeilingHeightAt(const Vector2& point, const int luaIndex) const {
        Vector2 minimum, maximum;
        ComputeBounds(RequireSector(), minimum, maximum);
        return SurfaceHeightAt(GetMovableFloor(luaIndex).ceiling, minimum, maximum, point);
    }

private:
    static float TriangleArea(const Triangle& t) {
        return std::abs((t.b.x - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (t.b.y - t.a.y)) * 0.5f;
    }

    // Squared distance from `point` to the nearest edge of a closed loop.
    // Infinity for an empty loop.
    static float LoopDistanceSquared(const std::vector<Vector2>& loop, const Vector2& point) {
        float best = std::numeric_limits<float>::infinity();
        if (loop.empty()) return best;

        Vector2 prev = loop.back();
        for (const Vector2& cur : loop) {
            const float ex = cur.x - prev.x;
            const float ey = cur.y - prev.y;
            const float lengthSquared = ex * ex + ey * ey;

            float t = 0.0f;
            if (lengthSquared > 0.0f)
                t = std::clamp(((point.x - prev.x) * ex + (point.y - prev.y) * ey) / lengthSquared, 0.0f, 1.0f);

            const float dx = point.x - (prev.x + ex * t);
            const float dy = point.y - (prev.y + ey * t);
            best = std::min(best, dx * dx + dy * dy);

            prev = cur;
        }

        return best;
    }

    // Slopes are measured from an edge of this rectangle. Must match
    // ComputeSectorBounds() in PhysicsSystem.cpp and Sector.bounds in
    // Rendering_vs.glsl (triangles first, vertices as the fallback), or the
    // height reported here won't be the height on screen.
    static void ComputeBounds(const Sector& sector, Vector2& minimum, Vector2& maximum) {
        minimum = {0.0f, 0.0f};
        maximum = {0.0f, 0.0f};

        bool first = true;
        auto include = [&](const Vector2& p) {
            if (first) { minimum = {p.x, p.y}; maximum = {p.x, p.y}; first = false; return; }
            minimum = {std::min(minimum.x, p.x), std::min(minimum.y, p.y)};
            maximum = {std::max(maximum.x, p.x), std::max(maximum.y, p.y)};
        };

        if (!sector.triangles.empty()) {
            for (const Triangle& t : sector.triangles) { include(t.a); include(t.b); include(t.c); }
        }
        else for (const Vector2& vertex : sector.vertices) include(vertex);
    }

    // Mirrors GetSurfaceHeight()/GetSlopeOffset() in PhysicsSystem.cpp.
    static float SurfaceHeightAt(const SectorSurface& surface, const Vector2& minimum,
                                 const Vector2& maximum, const Vector2& point) {
        if (surface.slopeStrength == 0.0f) return surface.height;

        const float gradient = surface.SlopeGradient();

        switch (surface.slopeDirection) {
            case PLUS_X:  return surface.height + (point.x - minimum.x) * gradient;
            case MINUS_X: return surface.height + (maximum.x - point.x) * gradient;
            case PLUS_Z:  return surface.height + (point.y - minimum.y) * gradient;
            case MINUS_Z: return surface.height + (maximum.y - point.y) * gradient;
        }

        return surface.height;
    }

public:
    // The LevelEpoch this handle was made at: one kept from an earlier
    // level doesn't reach what has the same ID in this one (see Level::GetEntityForHandle).
    std::uint32_t epoch = LevelEpoch::current;
};

#endif // TILKY_ENGINE_WRAPPERS_HPP