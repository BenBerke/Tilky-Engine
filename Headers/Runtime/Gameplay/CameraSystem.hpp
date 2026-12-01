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

    inline void RebuildCameraMatrices(const ComponentTransform& transform, ComponentCamera& camera) {
        camera.forward = GetCameraForwardEngineSpace(camera.yaw, camera.pitch);

        const Vector3 cameraPosition = {
            transform.position.x,
            transform.position.y,
            transform.position.z
        };

        const Vector3 target = {
            cameraPosition.x + camera.forward.x,
            cameraPosition.y + camera.forward.y,
            cameraPosition.z + camera.forward.z
        };

        camera.view = Matrix4::LookAt(cameraPosition, target, {0.0f, 1.0f, 0.0f});

        // camera.projection = Matrix4::PerspectiveReverseZ(
        //     camera.fov,
        //     camera.aspectRatio,
        //     camera.nearPlane
        // );

        camera.projection = Matrix4::PerspectiveReverseZ(
            camera.fov,
            camera.aspectRatio,
            camera.nearPlane,
            camera.farPlane
        );
    }
}

#endif // TILKY_ENGINE_CAMERASYSTEM_HPP