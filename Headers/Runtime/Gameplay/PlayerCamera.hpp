#ifndef TILKY_ENGINE_PLAYERCAMERA_HPP
#define TILKY_ENGINE_PLAYERCAMERA_HPP

#include <vector>

#include "Headers/Objects/Level.hpp"

// Where a player sees from. The camera is either on the player itself, or on
// an entity of its own that the Player Controller names (Camera Entity). That
// one is put in the player's eye every frame, turned the way the view looks,
// so its children (a flashlight, a gun) go with the view.
//
// Two eyes: the aim's, which shots, the use ray and the listener use, and the
// drawn one, which also has the view bob, smooth steps and view effects. A
// camera entity's Transform is the drawn one.
//
// In 3rd person both circle the player instead, see OrbitPosition in the .cpp.
namespace PlayerCamera {
    // The controller's camera entity can be used: it exists, has a Transform
    // and a Camera, and the player isn't it or under it.
    [[nodiscard]] bool UsesCameraEntity(const Level& level, const ComponentPlayerController& controller);

    // The controller that puts the camera on `cameraEntityID` in place, or
    // nullptr: then the camera is where its entity is.
    [[nodiscard]] const ComponentPlayerController* ControllerOf(const Level& level, ID cameraEntityID);

    // The player carrying this camera: its own entity unless it's a
    // controller's camera entity.
    [[nodiscard]] ID BodyOf(const Level& level, const ComponentCamera& camera);

    // The camera the controller looks and moves with: on its camera entity,
    // else on the player. The active one first. nullptr if it has none.
    [[nodiscard]] ComponentCamera* CameraOf(Level& level, const ComponentPlayerController& controller);

    // Every camera that moves with this player.
    [[nodiscard]] std::vector<ComponentCamera*> CamerasOf(Level& level, ID playerID);

    // The controller whose player sees through this camera right now: the one
    // it is the camera entity of, or the active one on its own entity.
    [[nodiscard]] const ComponentPlayerController* ViewerOf(const Level& level, const ComponentCamera& camera);

    // The aim's eye.
    [[nodiscard]] Vector3 EyePosition(const Level& level, const ComponentCamera& camera);

    // Where rays along the aim start: the eye, but in 3rd person beside the
    // player, on the line the middle of the screen shows. So nothing between
    // the camera and the player is hit.
    [[nodiscard]] Vector3 AimPosition(const Level& level, const ComponentCamera& camera);

    // The player whose Sprites and Models this camera doesn't draw: one in 1st
    // person with Hide Own Body on, or a 3rd person camera a wall pushed right
    // up against it. INVALID_ENTITY_ID = none.
    [[nodiscard]] ID HiddenBodyOf(const Level& level, const ComponentCamera& camera);

    // Eases 3rd person cameras back out after a wall pushed them in. Once a
    // frame, before Place.
    void UpdateReach(Level& level, float deltaTime);

    // Where the view is drawn from. Also fills in the camera's viewRoll,
    // viewPitch, viewYaw and viewFov.
    [[nodiscard]] ComponentTransform DrawnView(const Level& level, ComponentCamera& camera, const ComponentTransform& transform);

    // Puts every camera entity in its player's eye and its children after it.
    // The first time, takes where it was placed as its offset from the player.
    void Place(Level& level);

    // Gives the player what its animations need: a Sprite and a Flipbook,
    // each only if it has none.
    void AddBodyComponents(Level& level, ID playerID);

    // Gives the player a child entity with its Camera component (a new one if
    // it has none) at eye height, and makes it the controller's camera entity.
    // Returns the new entity, INVALID_ENTITY_ID if there is no such controller.
    ID CreateCameraEntity(Level& level, ID playerID, ComponentInstanceID controllerID, const std::string& name);
}

#endif // TILKY_ENGINE_PLAYERCAMERA_HPP
