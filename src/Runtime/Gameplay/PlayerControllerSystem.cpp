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
#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Math/Vector/Vector2Math.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Runtime/Gameplay/FlipbookSystem.hpp"
#include "Headers/Runtime/PhysicsSystem.hpp"

/// This is a built-in script for handling player movement.
/// Anything in this script can technically be achieved through a user-made Lua script.

namespace {
    double jumpPressedTimeStamp = -std::numeric_limits<double>::infinity();
    Vector2 input = {.0f, .0f};

    // How much of the way to a new value to go in dt: the same motion at any
    // frame rate.
    float EaseShare(const float speed, const float dt) {
        return 1.0f - std::exp(-std::max(speed, 0.0f) * dt);
    }

    // The view effects: what the drawn camera does on top of the aim.
    // rightSpeed is the speed to the player's right, turnRate degrees a
    // second to the right, bobShare how much of the bobs' size the walking
    // speed asks for (0..1).
    void UpdateViewEffects(ComponentPlayerController& controller, const ComponentRigidbody& rigidbody, const float rightSpeed,
                           const float turnRate, const float bobShare, const bool running, const float runShare, const float dt) {
        constexpr float TURN_FULL_RATE = 360.0f; // degrees a second where Turn Tilt is full
        constexpr float WOBBLE_EASE = 8.0f;
        constexpr float TWO_PI = 2.0f * std::numbers::pi_v<float>;

        ComponentPlayerController::ViewEffects& view = controller.viewEffects;

        // Game time stands still: hold the view where it is.
        if (dt <= 0.0f) return;

        const float tiltEase = EaseShare(controller.tiltSpeed, dt);
        const float fullFallSpeed = std::max(controller.fullFallSpeed, 1.0f);
        const float verticalShare = rigidbody.isGrounded ? 0.0f : std::clamp(rigidbody.velocity.y / fullFallSpeed, -1.0f, 1.0f);

        if (controller.strafeTilt) {
            const float share = std::clamp(rightSpeed / std::max(std::abs(controller.strafeSpeed), 1.0f), -1.0f, 1.0f);
            view.strafeRoll += (share * controller.strafeTiltAmount - view.strafeRoll) * tiltEase;
        }
        else view.strafeRoll = 0.0f;

        if (controller.turnTilt) {
            const float share = std::clamp(turnRate / TURN_FULL_RATE, -1.0f, 1.0f);
            view.turnRoll += (share * controller.turnTiltAmount - view.turnRoll) * tiltEase;
        }
        else view.turnRoll = 0.0f;

        if (controller.fallTilt) view.fallPitch += (verticalShare * controller.fallTiltAmount - view.fallPitch) * tiltEase;
        else view.fallPitch = 0.0f;

        float swayRoll = 0.0f;
        float swayPitch = 0.0f;

        if (controller.fallSway) {
            // Squared, so a jump barely wobbles and a long drop does.
            const float falling = std::min(verticalShare, 0.0f);
            view.swaySize += (falling * falling * controller.fallSwayAmount - view.swaySize) * EaseShare(WOBBLE_EASE, dt);
            // Up and down goes round 1.5 times as often: the two meet every 2.
            view.swayTime = std::fmod(view.swayTime + dt * controller.fallSwaySpeed, 2.0f);
            swayRoll = std::sin(view.swayTime * TWO_PI) * view.swaySize;
            swayPitch = std::sin(view.swayTime * 1.5f * TWO_PI) * view.swaySize * 0.5f;
        }
        else view.swaySize = 0.0f;

        // A push on a critically damped spring: down quickly, back without
        // overshooting. Solved exactly, so it's the same at any frame rate.
        if (controller.landingKick && controller.landingKickSpeed > 0.0f) {
            const float speed = controller.landingKickSpeed;
            const float share = std::min(controller.landedSpeed / fullFallSpeed, 1.0f);

            // Walking down small steps lands too, too softly to nod at.
            if (share > 0.1f) {
                // This push's lowest point is the amount times share squared.
                const float push = -controller.landingKickAmount * share * share * speed * std::numbers::e_v<float>;
                if (std::abs(push) > std::abs(view.kickVelocity)) view.kickVelocity = push;
            }

            const float decay = std::exp(-speed * dt);
            const float slope = view.kickVelocity + speed * view.kick;
            view.kickVelocity = (view.kickVelocity - speed * slope * dt) * decay;
            view.kick = (view.kick + slope * dt) * decay;
        }
        else {
            view.kick = 0.0f;
            view.kickVelocity = 0.0f;
        }

        if (controller.sideBob) {
            // One swing left and right for every two bobs, like steps.
            view.sideBobSize += (bobShare * controller.sideBobAmount - view.sideBobSize) * EaseShare(10.0f, dt);
            view.sideBobTime = std::fmod(view.sideBobTime + dt * controller.viewBobSpeed * 0.5f, 1.0f);
            view.side = std::sin(view.sideBobTime * TWO_PI) * view.sideBobSize;
        }
        else {
            view.sideBobSize = 0.0f;
            view.side = 0.0f;
        }

        if (controller.runFov) {
            const float wanted = running ? runShare * (1.0f - controller.crouchAmount) * controller.runFovAmount : 0.0f;
            view.fov += (wanted - view.fov) * EaseShare(controller.runFovSpeed, dt);
        }
        else view.fov = 0.0f;

        view.roll = view.strafeRoll + view.turnRoll + swayRoll;
        view.pitch = view.fallPitch + swayPitch + view.kick;
    }

    // Turns the entity toward a yaw (degrees), at most `maxTurn` degrees.
    void TurnBody(ComponentTransform& transform, const float wantedYaw, const float maxTurn) {
        const Vector3 facing = QuaternionMath::Rotate(transform.rotation, {0.0f, 0.0f, 1.0f});
        const float yaw = std::atan2(facing.x, facing.z) * Constants::RadToDeg;
        const float turn = std::clamp(std::remainder(wantedYaw - yaw, 360.0f), -maxTurn, maxTurn);
        const float radians = (yaw + turn) * Constants::DegToRad;

        Quaternion rotation;
        if (QuaternionMath::LookRotation({std::sin(radians), 0.0f, std::cos(radians)}, true, rotation)) transform.rotation = rotation;
    }

    // The row for what the player is doing. An empty one is replaced: Run by
    // Walk, Crouch Walk by Crouch, Fall by Jump, and what is left by Walk
    // while moving, then Idle.
    std::uint32_t WantedAnimation(const ComponentPlayerController& controller, const ComponentRigidbody& rigidbody) {
        const PlayerAnimations& rows = controller.animations;
        const auto firstOf = [](const std::initializer_list<std::uint32_t> choices) {
            for (const std::uint32_t row : choices) if (row != 0) return row;
            return std::uint32_t{0};
        };

        // Walking down stairs drops from step to step: not a fall yet.
        constexpr float FALL_DELAY = 0.25f;
        if (!rigidbody.isGrounded && (controller.jumpedSinceGrounded || controller.secondsSinceGrounded > FALL_DELAY))
            return rigidbody.velocity.y > 0.0f ? firstOf({rows.jump, rows.idle}) : firstOf({rows.fall, rows.jump, rows.idle});

        if (controller.crouchAmount > 0.5f)
            return controller.isMoving ? firstOf({rows.crouchWalk, rows.crouch, rows.walk, rows.idle}) : firstOf({rows.crouch, rows.idle});
        if (!controller.isMoving) return rows.idle;
        return controller.isRunning ? firstOf({rows.run, rows.walk, rows.idle}) : firstOf({rows.walk, rows.idle});
    }

    // Plays a row, or for 0 stops on the frame it's at.
    void ShowAnimation(ComponentFlipbook& flipbook, ComponentPlayerController& controller, const std::uint32_t row) {
        if (row == controller.shownAnimation) return;

        if (row == 0) {
            FlipbookSystem::Pause(flipbook);
            controller.shownAnimation = 0;
            return;
        }

        const FlipbookEntry* entry = FlipbookSystem::FindEntry(flipbook, row);
        // Held off by priority: asks again next frame.
        if (entry != nullptr && FlipbookSystem::PlayEntry(flipbook, *entry, false, false)) controller.shownAnimation = row;
    }
}

namespace PlayerControllerSystem {
    void UpdateCrouch(Level& level, ComponentPlayerController& controller, const float deltaTime) {
        if (!controller.canCrouch) controller.crouchToggled = false;
        else if (InputManager::GetKeyDown(controller.crouch)) controller.crouchToggled = !controller.crouchToggled;

        const bool wantsDown = controller.canCrouch &&
                               (controller.toggleCrouch ? controller.crouchToggled : InputManager::GetKey(controller.crouch));
        // Ticking Toggle Crouch later starts from what the key is doing now.
        if (!controller.toggleCrouch) controller.crouchToggled = wantsDown;

        const float step = controller.crouchTime > 0.0f ? deltaTime / controller.crouchTime : 1.0f;
        const float amount = std::clamp(controller.crouchAmount + (wantsDown ? step : -step), 0.0f, 1.0f);
        const float scale = 1.0f - amount * (1.0f - std::clamp(controller.crouchHeight, 0.1f, 1.0f));

        const auto applyToColliders = [&] {
            for (const ComponentInstanceID instanceID : level.colliders.InstancesOf(controller.ownerID))
                level.colliders.GetInstance(instanceID)->heightScale = controller.crouchScale;
        };

        // First as it was: a loaded game's colliders start at full height, and
        // the room to stand up is measured from the height they have.
        applyToColliders();

        // Under something low it rises as far as it can, and the rest once
        // it's out from under it.
        if (scale > controller.crouchScale && !PhysicsSystem::HasRoomForHeight(level, controller.ownerID, scale)) return;

        controller.crouchAmount = amount;
        controller.crouchScale = scale;

        applyToColliders();
    }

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

        if (rigidbody.isGrounded) {
            controller.secondsSinceGrounded = 0.0f;
            controller.jumpedSinceGrounded = false;
            controller.jumpRising = false;
            controller.airJumpsUsed = 0;
        }
        else controller.secondsSinceGrounded += GameTime::deltaTime;

        if (hasBufferedJump) {
            // Coyote Time: just walked off an edge, which isn't an air jump yet.
            const bool justLeftGround = controller.coyoteTimeMs > 0 && !controller.jumpedSinceGrounded &&
                controller.secondsSinceGrounded * 1000.0f <= static_cast<float>(controller.coyoteTimeMs);

            bool jumps = false;

            if (rigidbody.isGrounded) {
                rigidbody.velocity.y = controller.jumpPower;
                jumps = true;
            }
            else if (justLeftGround) {
                // Never slower than something (a jump pad) already threw it.
                rigidbody.velocity.y = std::max(rigidbody.velocity.y, controller.jumpPower);
                jumps = true;
            }
            else if (controller.airJumpsUsed < controller.airJumps) {
                rigidbody.velocity.y = std::max(rigidbody.velocity.y, controller.airJumpPower);
                ++controller.airJumpsUsed;
                jumps = true;
            }

            if (jumps) {
                rigidbody.isGrounded = false;
                rigidbody.groundNormal = {};
                controller.jumpedSinceGrounded = true;
                controller.jumpRising = true;
                jumpPressedTimeStamp = -std::numeric_limits<double>::infinity();
            }
        }

        if (jumpBufferAge > jumpBufferSeconds) jumpPressedTimeStamp = -std::numeric_limits<double>::infinity();

        // Variable Jump Height: once per jump, when the key is let go.
        if (controller.jumpRising && rigidbody.velocity.y <= 0.0f) controller.jumpRising = false;
        if (controller.jumpRising && !InputManager::GetKey(controller.jump)) {
            // Faster than any jump: a jump pad threw it, which isn't cut short.
            const bool ownJump = rigidbody.velocity.y <= std::max(controller.jumpPower, controller.airJumpPower);
            if (controller.variableJumpHeight && ownJump) rigidbody.velocity.y *= std::clamp(controller.shortJumpMultiplier, 0.0f, 1.0f);
            controller.jumpRising = false;
        }

        // Always Run flips the run key: holding it walks.
        // Facing where it walks, every direction is forward.
        const bool facesMovement = controller.IsThirdPerson() && controller.bodyFacing == PlayerBodyFacing::MOVEMENT;
        const bool running = (InputManager::GetKey(controller.run) != controller.alwaysRun) &&
                             (facesMovement || !controller.canOnlyRunForwards || InputManager::GetKey(controller.forward));

        // Going down, both speeds ease into Crouch Speed.
        const auto crouched = [&controller](const float standing) {
            return standing + (controller.crouchSpeed - standing) * controller.crouchAmount;
        };

        controller.currentSpeed = crouched(running ? controller.runningSpeed : controller.speed);
        const float currentStrafeSpeed = crouched(running ? controller.runningStrafeSpeed : controller.strafeSpeed);

        float turned = 0.0f; // degrees to the right this frame

        // Mouse look only while the player's own camera is the one in use,
        // and the cursor is locked: a free cursor is for pointing at things.
        if (ownCamera != nullptr && ownCamera->isActive &&
            InputManager::GetCursorLockMode() == InputManager::CursorLockMode::Locked) {
            ComponentCamera& camera = *ownCamera;

            turned = InputManager::GetMouseDelta().x * controller.sensitivityX;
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
        Vector2 targetVelocity =
            forward * (input.y * controller.currentSpeed) + right * (input.x * currentStrafeSpeed);

        if (facesMovement) {
            targetVelocity = forward * input.y + right * input.x;
            const float length = std::sqrt(targetVelocity.x * targetVelocity.x + targetVelocity.y * targetVelocity.y);
            if (length > 0.0f) targetVelocity = targetVelocity * (controller.currentSpeed / length);
        }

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
        const float planarSpeedSquared = newVelocity.x * newVelocity.x + newVelocity.y * newVelocity.y;
        const float fullSpeed = std::max(std::abs(controller.speed), 1.0f);
        const float bobShare = rigidbody.isGrounded ? std::min(planarSpeedSquared / (fullSpeed * fullSpeed), 1.0f) : 0.0f;

        float bob = 0.0f;
        if (controller.viewBob && !controller.IsThirdPerson()) {
            controller.viewBobCurrent += (bobShare * controller.viewBobAmount - controller.viewBobCurrent) * std::min(dt * 10.0f, 1.0f);
            controller.viewBobTime = std::fmod(controller.viewBobTime + dt * controller.viewBobSpeed, 1.0f);
            bob = std::sin(controller.viewBobTime * 2.0f * std::numbers::pi_v<float>) * controller.viewBobCurrent;
        }
        else {
            controller.viewBobCurrent = 0.0f;
        }
        controller.viewBobOffset = bob;
        controller.currentEyeHeight = controller.EyeHeight() + bob;

        // `right` above is the map's +X at yaw 0, which is the player's left.
        const float rightSpeed = -(newVelocity.x * right.x + newVelocity.y * right.y);
        const float runShare = std::min(std::sqrt(planarSpeedSquared) / std::max(std::abs(controller.runningSpeed), 1.0f), 1.0f);

        UpdateViewEffects(controller, rigidbody, rightSpeed, dt > 0.0f ? turned / dt : 0.0f, bobShare,
                          running && hasInput, runShare, dt);
        controller.landedSpeed = 0.0f;

        // Friction slides the player on a little after the keys: still walking.
        constexpr float WALKING_SHARE = 0.4f;
        controller.isMoving = hasInput || planarSpeedSquared > fullSpeed * fullSpeed * WALKING_SHARE * WALKING_SHARE;
        controller.isRunning = running && controller.isMoving;

        if (facesMovement) {
            if (hasInput && (targetVelocity.x != 0.0f || targetVelocity.y != 0.0f))
                TurnBody(playerTransform, std::atan2(targetVelocity.x, targetVelocity.y) * Constants::RadToDeg,
                         controller.turnSpeed > 0.0f ? controller.turnSpeed * dt : 180.0f);
        }
        else if ((controller.IsThirdPerson() || controller.turnBodyWithView) && moveCamera != nullptr)
            TurnBody(playerTransform, moveYaw, 180.0f);
    }

    void UpdateAnimation(Level& level, ComponentPlayerController& controller, const ComponentRigidbody& rigidbody, const bool used) {
        const PlayerAnimations& rows = controller.animations;
        if (!rows.Any()) return;

        // Before its own first update it is still to put Start With on.
        ComponentFlipbook* flipbook = level.flipbooks.Get(controller.ownerID);
        if (flipbook == nullptr || !flipbook->started) return;

        const bool playsOnce = flipbook->playing && FlipbookSystem::PlaysOnce(*flipbook);

        if (!rows.Has(flipbook->currentEntryID)) {
            // Someone else's. Once it's over, the player's own comes back.
            if (playsOnce || !flipbook->playing) controller.shownAnimation = 0;
            if (playsOnce) return;
        }

        if (used)
            if (const FlipbookEntry* interact = FlipbookSystem::FindEntry(*flipbook, rows.interact);
                interact != nullptr && FlipbookSystem::PlayEntry(*flipbook, *interact, true, false)) {
                controller.shownAnimation = rows.interact;
                return;
            }

        // One that loops has no end: it goes on while the key is held.
        if (rows.interact != 0 && controller.shownAnimation == rows.interact && flipbook->currentEntryID == rows.interact &&
            (playsOnce || (flipbook->playing && InputManager::GetKey(controller.useKey)))) return;

        ShowAnimation(*flipbook, controller, WantedAnimation(controller, rigidbody));
    }

    void ReleaseAnimation(Level& level, ComponentPlayerController& controller) {
        ComponentFlipbook* flipbook = level.flipbooks.Get(controller.ownerID);
        if (flipbook != nullptr && controller.shownAnimation != 0 && flipbook->currentEntryID == controller.shownAnimation)
            ShowAnimation(*flipbook, controller, controller.animations.idle);

        controller.shownAnimation = 0;
        controller.isMoving = false;
        controller.isRunning = false;
    }
}