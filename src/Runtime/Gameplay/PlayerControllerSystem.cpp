//
// Created by berke on 4/13/2026.
//

#include "Headers/Runtime/Gameplay/PlayerControllerSystem.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include "Headers/Engine/GameTime.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Math/Vector/Vector2Math.hpp"

/// This is a built-in script for handling player movement.
/// Anything in this script can technically be achieved through a user-made Lua script.

namespace {
    double jumpPressedTimeStamp = -std::numeric_limits<double>::infinity();
    Vector2 input = {.0f, .0f};
}

namespace PlayerControllerSystem {
    void Update(
        ComponentPlayerController& controller,
        ComponentTransform& playerTransform,
        ComponentCamera* ownCamera,
        const ComponentCamera* activeCamera,
        ComponentRigidbody& rigidbody,
        const std::vector<Sector>& sectors
    ) {
        (void)sectors;

        // Reset every frame, otherwise input accumulates forever.
        input = {0.0f, 0.0f};

        if (InputManager::GetKey(controller.forward)) input.y += 1.0f;
        if (InputManager::GetKey(controller.backwards)) input.y -= 1.0f;
        if (InputManager::GetKey(controller.left)) input.x += 1.0f;
        if (InputManager::GetKey(controller.right)) input.x -= 1.0f;

        if (InputManager::GetKeyDown(controller.jump) && controller.canJump) jumpPressedTimeStamp = GameTime::timeInSeconds;

        const double jumpBufferSeconds = static_cast<double>(controller.jumpBufferMs) / 1000.0;

        const double jumpBufferAge = GameTime::timeInSeconds - jumpPressedTimeStamp;

        const bool hasBufferedJump = jumpBufferAge >= 0.0 && jumpBufferAge <= jumpBufferSeconds;

        if (hasBufferedJump && rigidbody.isGrounded) {
            rigidbody.velocity.y = controller.jumpPower;
            rigidbody.isGrounded = false;
            rigidbody.groundNormal = {};
            jumpPressedTimeStamp = -std::numeric_limits<double>::infinity();
        }

        if (jumpBufferAge > jumpBufferSeconds) jumpPressedTimeStamp = -std::numeric_limits<double>::infinity();

        // Always Run flips the run key: holding it walks.
        const bool running = (InputManager::GetKey(controller.run) != controller.alwaysRun) &&
                             (!controller.canOnlyRunForwards || InputManager::GetKey(controller.forward));

        controller.currentSpeed = running ? controller.runningSpeed : controller.speed;
        const float currentStrafeSpeed = running ? controller.runningStrafeSpeed : controller.strafeSpeed;

        // Mouse look only while the player's own camera is the one in use,
        // and the cursor is locked: a free cursor is for pointing at things.
        if (ownCamera != nullptr && ownCamera->isActive &&
            InputManager::GetCursorLockMode() == InputManager::CursorLockMode::Locked) {
            ComponentCamera& camera = *ownCamera;

            camera.yaw -= InputManager::GetMouseDelta().x * controller.sensitivityX;
            camera.pitch -= InputManager::GetMouseDelta().y * controller.sensitivityY;

            camera.pitch = std::clamp(camera.pitch, controller.minPitch, controller.maxPitch);

            camera.yaw = std::fmod(camera.yaw, 360.0f);
            if (camera.yaw < 0.0f) camera.yaw += 360.0f;

            camera.yaw = std::clamp(camera.yaw, controller.minYaw, controller.maxYaw);
        }

        const ComponentCamera* moveCamera = ownCamera != nullptr ? ownCamera : activeCamera;
        const float moveYaw = moveCamera != nullptr ? moveCamera->yaw : 0.0f;

        const float yawRadians = moveYaw * std::numbers::pi_v<float> / 180.0f;

        const float yawSin = std::sin(yawRadians);
        const float yawCos = std::cos(yawRadians);

        const Vector2 forward = {yawSin, yawCos};
        const Vector2 right = {yawCos, -yawSin};

        // Doom's movement: the keys push toward a target velocity and friction
        // eats a fixed share of the velocity, so the gap to the target shrinks
        // by the same fraction every moment. Fast at first, it brakes hardest
        // at full speed and an old direction fades as quickly as a stop.
        // Like Doom, forward and side speeds add up rather than being
        // normalised, so a diagonal is faster than either alone.
        const Vector2 currentVelocity = {rigidbody.velocity.x, rigidbody.velocity.z};
        const Vector2 targetVelocity =
            forward * (input.y * controller.currentSpeed) + right * (input.x * currentStrafeSpeed);

        const bool hasInput = input.x != 0.0f || input.y != 0.0f;
        const float control = rigidbody.isGrounded ? 1.0f : controller.airControl;
        const float dt = GameTime::deltaTime;
        const float keep = std::exp(-std::max(controller.friction, 0.0f) * std::max(control, 0.0f) * dt);

        Vector2 newVelocity = targetVelocity + (currentVelocity - targetVelocity) * keep;

        // Friction alone never quite reaches zero: like Doom's STOPSPEED
        // (1/16 unit a tic against a walk of 8.33), stop dead when slow enough.
        const float stopSpeed = std::abs(controller.speed) * (0.0625f / 8.3333f);
        if (!hasInput && rigidbody.isGrounded &&
            newVelocity.x * newVelocity.x + newVelocity.y * newVelocity.y < stopSpeed * stopSpeed)
            newVelocity = {0.0f, 0.0f};

        // Sliding down a slope too steep to stand on, the controller steers
        // but never brakes the slide: braking toward the target is stronger
        // than gravity along any slope, and the body barely slid at all.
        const Vector2 slideDirection = {rigidbody.slideNormal.x, rigidbody.slideNormal.z};
        const float slideDirectionLength = std::sqrt(slideDirection.x * slideDirection.x + slideDirection.y * slideDirection.y);

        if (slideDirectionLength > 0.0f) {
            const Vector2 downhill = slideDirection * (1.0f / slideDirectionLength);
            const float slideBefore = currentVelocity.x * downhill.x + currentVelocity.y * downhill.y;
            const float slideAfter = newVelocity.x * downhill.x + newVelocity.y * downhill.y;

            if (slideAfter < slideBefore) newVelocity = newVelocity + downhill * (slideBefore - slideAfter);
        }

        rigidbody.velocity.x = newVelocity.x;
        rigidbody.velocity.z = newVelocity.y;

        // Doom's view bob: its size grows with the square of the speed up to
        // the cap, and only with feet on the ground. Eased so leaving or
        // touching the ground doesn't snap the view.
        float bob = 0.0f;
        if (controller.viewBob) {
            const float fullSpeed = std::max(std::abs(controller.speed), 1.0f);
            const float share = (newVelocity.x * newVelocity.x + newVelocity.y * newVelocity.y) / (fullSpeed * fullSpeed);
            const float wanted = rigidbody.isGrounded ? std::min(share, 1.0f) * controller.viewBobAmount : 0.0f;
            controller.viewBobCurrent += (wanted - controller.viewBobCurrent) * std::min(dt * 10.0f, 1.0f);
            controller.viewBobTime = std::fmod(controller.viewBobTime + dt * controller.viewBobSpeed, 1.0f);
            bob = std::sin(controller.viewBobTime * 2.0f * std::numbers::pi_v<float>) * controller.viewBobCurrent;
        }
        else {
            controller.viewBobCurrent = 0.0f;
        }
        controller.viewBobOffset = bob;
        controller.currentEyeHeight = controller.eyeHeight + bob;
    }
}