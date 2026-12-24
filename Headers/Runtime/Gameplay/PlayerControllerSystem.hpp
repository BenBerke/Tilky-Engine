//
// Created by berke on 4/13/2026.
//

#ifndef TILKY_ENGINE_PLAYER_H
#define TILKY_ENGINE_PLAYER_H

#include <vector>

#include "../../Objects/Components.hpp"
#include "../../Objects/Sector.hpp"

#include "Headers/Math/Vector/Vector2.hpp"

struct Level;

namespace PlayerControllerSystem {
    inline Vector2 GetPlanarPosition(const ComponentTransform& transform) {
        return {transform.position.x,transform.position.z};
    }

    inline void SetPlanarPosition(ComponentTransform& transform, const Vector2& planarPosition) {
        transform.position.x = planarPosition.x;
        transform.position.z = planarPosition.y;
    }

    inline Vector2 GetPlanarVelocity(const ComponentRigidbody& rigidbody) {
        return {rigidbody.velocity.x,rigidbody.velocity.z};
    }

    inline void SetPlanarVelocity(ComponentRigidbody& rigidbody, const Vector2& planarVelocity) {
        rigidbody.velocity.x = planarVelocity.x;
        rigidbody.velocity.z = planarVelocity.y;
    }

    // Moves the controller toward crouching or standing as its keys ask, and
    // scales the entity's colliders with it. Before Update, every frame.
    void UpdateCrouch(Level& level, ComponentPlayerController& controller, float deltaTime);

    // ownCamera is the camera on the controller's entity (may be null). The
    // mouse only turns it while it is the active camera. Movement follows
    // ownCamera's yaw, or the active camera's when the player has none.
    void Update(
        ComponentPlayerController &controller,
        ComponentTransform &playerTransform,
        ComponentCamera *ownCamera,
        const ComponentCamera *activeCamera,
        ComponentRigidbody &rigidbody,
        const std::vector<Sector> &sectors
    );
}

#endif // TILKY_ENGINE_PLAYER_H