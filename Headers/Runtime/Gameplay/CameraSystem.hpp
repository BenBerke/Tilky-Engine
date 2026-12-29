//
// Created by berke on 5/24/2026.
//

#ifndef TILKY_ENGINE_CAMERASYSTEM_HPP
#define TILKY_ENGINE_CAMERASYSTEM_HPP

#include <algorithm>
#include <cmath>

#include "Headers/Math/Matrix/Matrix4.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Objects/Components.hpp"

namespace CameraSystem {
    inline Vector3 GetCameraForwardEngineSpace(const float yawDegrees, const float pitchDegrees) {
        const float yawRadians = yawDegrees * Constants::DegToRad;

        const float pitchRadians = pitchDegrees * Constants::DegToRad;

        const float yawSin = std::sin(yawRadians);
        const float yawCos = std::cos(yawRadians);

        const float pitchSin = std::sin(pitchRadians);
        const float pitchCos = std::cos(pitchRadians);

        return {yawSin * pitchCos, pitchSin, yawCos * pitchCos};
    }

    // Adds where `rotation` faces to a camera's yaw/pitch (degrees): at level
    // start a camera looks where its entity faces. Roll is ignored; facing
    // straight up or down keeps the yaw.
    inline void AddEntityRotation(const Quaternion& rotation, float& yaw, float& pitch) {
        const Vector3 facing = QuaternionMath::Rotate(rotation, QuaternionMath::LocalForward());
        const float horizontal = std::sqrt(facing.x * facing.x + facing.z * facing.z);

        if (horizontal > Constants::Epsilon) yaw += std::atan2(facing.x, facing.z) * Constants::RadToDeg;
        pitch += std::atan2(facing.y, horizontal) * Constants::RadToDeg;

        yaw = std::fmod(yaw, 360.0f);
        if (yaw < 0.0f) yaw += 360.0f;
        pitch = std::clamp(pitch, -89.0f, 89.0f);
    }

    // What the camera is drawn with: its fov plus the player's view effects.
    inline float DrawnFov(const ComponentCamera& camera) {
        if (camera.viewFov == 0.0f) return camera.fov;
        return std::clamp(camera.fov + camera.viewFov, 1.0f, 179.0f);
    }

    inline float ViewModelFov(const ComponentCamera& camera) { return std::clamp(camera.viewModelFov, 1.0f, 179.0f); }

    // The same view with the lens of its view models (ComponentModel::drawAsViewModel).
    // A far Near Plane doesn't cut them open.
    inline ComponentCamera ViewModelCamera(const ComponentCamera& camera) {
        constexpr float VIEW_MODEL_NEAR = 0.1f;

        ComponentCamera lens = camera;
        lens.fov = ViewModelFov(camera);
        lens.viewFov = 0.0f; // a run's wider view would stretch them
        lens.nearPlane = std::min(camera.nearPlane, VIEW_MODEL_NEAR);
        lens.projection = Matrix4::PerspectiveReverseZ(lens.fov, lens.aspectRatio, lens.nearPlane, lens.farPlane);
        return lens;
    }

    // The drawn view's axes, view effects included. Same as Matrix4::LookAt,
    // but right comes from the yaw alone, so it stays defined when looking
    // straight up or down.
    inline void DrawnBasis(const ComponentCamera& camera, Vector3& forward, Vector3& right, Vector3& up) {
        float pitch = camera.pitch;
        if (camera.viewPitch != 0.0f) pitch = std::clamp(pitch + camera.viewPitch, std::min(pitch, -89.0f), std::max(pitch, 89.0f));

        const float yaw = camera.yaw + camera.viewYaw;
        forward = GetCameraForwardEngineSpace(yaw, pitch);

        const float yawRadians = yaw * Constants::DegToRad;
        right = {-std::cos(yawRadians), 0.0f, std::sin(yawRadians)};
        up = Vector3Math::Cross(right, forward);

        if (camera.viewRoll != 0.0f) {
            const float rollRadians = camera.viewRoll * Constants::DegToRad;
            const float rollSin = std::sin(rollRadians);
            const float rollCos = std::cos(rollRadians);
            const Vector3 level = right;

            right = level * rollCos - up * rollSin;
            up = up * rollCos + level * rollSin;
        }
    }

    // A view matrix's own axes: a gateway's view is turned by its matrix.
    inline Vector3 ViewRight(const Matrix4& view) { return {view.m[0][0], view.m[0][1], view.m[0][2]}; }
    inline Vector3 ViewUp(const Matrix4& view) { return {view.m[1][0], view.m[1][1], view.m[1][2]}; }
    inline Vector3 ViewForward(const Matrix4& view) { return {-view.m[2][0], -view.m[2][1], -view.m[2][2]}; }

    inline void RebuildCameraMatrices(const ComponentTransform& transform, ComponentCamera& camera) {
        camera.forward = GetCameraForwardEngineSpace(camera.yaw, camera.pitch);

        const Vector3 cameraPosition = {
            transform.position.x,
            transform.position.y,
            transform.position.z
        };

        // camera.forward stays the aim; the picture gets the view effects.
        Vector3 drawnForward = camera.forward;
        Vector3 drawnUp = {0.0f, 1.0f, 0.0f};

        if (camera.viewRoll != 0.0f || camera.viewPitch != 0.0f || camera.viewYaw != 0.0f) {
            Vector3 right;
            DrawnBasis(camera, drawnForward, right, drawnUp);
        }

        camera.view = Matrix4::LookAt(cameraPosition, cameraPosition + drawnForward, drawnUp);

        // camera.projection = Matrix4::PerspectiveReverseZ(
        //     camera.fov,
        //     camera.aspectRatio,
        //     camera.nearPlane
        // );

        camera.projection = Matrix4::PerspectiveReverseZ(
            DrawnFov(camera),
            camera.aspectRatio,
            camera.nearPlane,
            camera.farPlane
        );
    }
}

#endif // TILKY_ENGINE_CAMERASYSTEM_HPP