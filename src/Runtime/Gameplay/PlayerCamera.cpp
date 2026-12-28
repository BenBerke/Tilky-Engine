#include "Headers/Runtime/Gameplay/PlayerCamera.hpp"

#include <algorithm>
#include <cmath>

#include "Headers/Map/Gateways.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Runtime/CollisionMesh.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"

namespace {
    // Turns a flat offset by a yaw, the way GetCameraForwardEngineSpace does.
    Vector3 TurnFlat(const Vector3& offset, const float yawDegrees) {
        const float yawRadians = yawDegrees * Constants::DegToRad;
        const float yawSin = std::sin(yawRadians);
        const float yawCos = std::cos(yawRadians);
        return {offset.x * yawCos + offset.z * yawSin, 0.0f, offset.z * yawCos - offset.x * yawSin};
    }

    // The body goes through a gateway when its middle does: an eye beside it
    // going through first would see the void behind the opening.
    Vector3 StopAtGateway(const Level& level, const Vector3& feet, const Vector3& move) {
        if ((move.x == 0.0f && move.z == 0.0f) || !Gateways::AnyLinked(level)) return move;

        std::vector<Gateways::Opening> openings;
        Gateways::Collect(level, openings);

        const Gateways::Opening* crossed = nullptr;
        float moveT = 0.0f;
        return Gateways::FindCrossing(openings, feet, feet + move, crossed, moveT) ? move * (moveT * 0.95f) : move;
    }

    // Kept between the 3rd person camera and what it runs into.
    constexpr float ORBIT_MARGIN = 6.0f;
    // Closer than this share of Camera Distance, the body would fill the view.
    constexpr float HIDE_BODY_SHARE = 0.2f;

    // How far along `direction` (unit length) the camera can go from `from`.
    float ClearDistance(const Level& level, const ComponentPlayerController& controller, const Vector3& from,
                        const Vector3& direction, const float length) {
        if (length <= 0.0f) return 0.0f;

        const float reach = length + ORBIT_MARGIN;
        float nearest = reach;

        // Its hit hands out pointers into the level, so it isn't const; it changes nothing.
        if (const auto hit = GameFunctions::RaycastGeometry(const_cast<Level&>(level), from, direction, reach)) nearest = hit->distance;

        for (const ComponentCollider& collider : level.colliders.ActiveBoxes()) {
            if (collider.type != COLLIDERTYPE_MESH || collider.isTrigger || collider.ownerID == controller.ownerID ||
                level.IsEntityAncestor(controller.ownerID, collider.ownerID)) continue;

            const ComponentTransform* transform = level.transforms.Get(collider.ownerID);
            if (transform == nullptr) continue;
            if (const auto hit = CollisionMeshes::Raycast(CollisionMeshes::Place(*transform, collider), from, direction, nearest))
                nearest = std::min(nearest, hit->distance);
        }

        // Rays go on through a gateway, but the camera stays on its player's side.
        std::vector<Gateways::Opening> openings;
        if (Gateways::AnyLinked(level)) Gateways::Collect(level, openings);
        const Gateways::Opening* crossed = nullptr;
        float moveT = 0.0f;
        if (!openings.empty() && Gateways::FindCrossing(openings, from, from + direction * reach, crossed, moveT))
            nearest = std::min(nearest, reach * moveT);

        return std::clamp(nearest - ORBIT_MARGIN, 0.0f, length);
    }

    struct Orbit {
        Vector3 centre;    // what the camera circles and the middle of the screen passes through
        Vector3 back;      // from there to the camera, unit length
        float clear = 0.0f; // how far back nothing is in the way
    };

    // `head` is the player's eye, which is always inside its room.
    Orbit FindOrbit(const Level& level, const ComponentPlayerController& controller, const ComponentCamera& camera, const Vector3& head) {
        const auto go = [&](const Vector3& from, const Vector3& move) {
            const float length = Vector3Math::Length(move);
            if (length < Constants::Epsilon) return from;
            const Vector3 direction = move * (1.0f / length);
            return from + direction * (controller.cameraCollision ? ClearDistance(level, controller, from, direction, length) : length);
        };

        Orbit orbit;
        orbit.centre = go(head, {0.0f, controller.cameraHeight * controller.crouchScale, 0.0f});
        // +x is the view's left.
        orbit.centre = go(orbit.centre, TurnFlat({-controller.shoulderOffset, 0.0f, 0.0f}, camera.yaw));
        orbit.back = CameraSystem::GetCameraForwardEngineSpace(camera.yaw, camera.pitch) * -1.0f;

        const float distance = std::max(controller.cameraDistance, 0.0f);
        orbit.clear = controller.cameraCollision ? ClearDistance(level, controller, orbit.centre, orbit.back, distance) : distance;
        return orbit;
    }

    // Never past what is in the way right now, however far it had eased out.
    float OrbitReach(const ComponentPlayerController& controller, const Orbit& orbit) {
        return controller.cameraReach < 0.0f ? orbit.clear : std::min(controller.cameraReach, orbit.clear);
    }

    // Where the 3rd person camera is, for a player whose eye is at `head`.
    Vector3 OrbitPosition(const Level& level, const ComponentPlayerController& controller, const ComponentCamera& camera, const Vector3& head) {
        const Orbit orbit = FindOrbit(level, controller, camera, head);
        return orbit.centre + orbit.back * OrbitReach(controller, orbit);
    }

    Vector3 HeadOf(const Level& level, const ComponentPlayerController& controller) {
        Vector3 head = level.transforms.Get(controller.ownerID)->position;
        head.y += controller.EyeHeight();
        return head;
    }

    // From the player to the camera entity, sideways: it turns with the view.
    Vector3 SideOffset(const ComponentPlayerController& controller, const ComponentCamera& camera) {
        return TurnFlat(controller.cameraOffset, camera.yaw);
    }

    // The way the drawn view looks, as a rotation: local +Z is forward, +Y up.
    Quaternion DrawnRotation(const ComponentCamera& camera) {
        float pitch = camera.pitch;
        if (camera.viewPitch != 0.0f) pitch = std::clamp(pitch + camera.viewPitch, std::min(pitch, -89.0f), std::max(pitch, 89.0f));

        return (Quaternion::FromAxisAngle(0.0f, 1.0f, 0.0f, (camera.yaw + camera.viewYaw) * Constants::DegToRad) *
                Quaternion::FromAxisAngle(1.0f, 0.0f, 0.0f, -pitch * Constants::DegToRad) *
                Quaternion::FromAxisAngle(0.0f, 0.0f, 1.0f, camera.viewRoll * Constants::DegToRad)).Normalized();
    }

    // How far the camera entity was placed from the player, in the view's
    // directions, so it's the same seen from any side.
    void MeasureOffset(ComponentPlayerController& controller, ComponentCamera& camera,
                       const ComponentTransform& player, const ComponentTransform& cameraTransform) {
        // One spawned during the game missed the level start.
        if (!camera.entityRotationApplied) {
            CameraSystem::AddEntityRotation(cameraTransform.rotation, camera.yaw, camera.pitch);
            camera.entityRotationApplied = true;
        }

        const Vector3 offset = cameraTransform.position - player.position;
        controller.cameraOffset = TurnFlat(offset, -camera.yaw);
        controller.cameraOffset.y = offset.y;
        controller.cameraMeasured = true;
    }
}

namespace PlayerCamera {
    bool UsesCameraEntity(const Level& level, const ComponentPlayerController& controller) {
        const ID cameraID = controller.cameraEntityID;
        return cameraID != INVALID_ENTITY_ID && level.cameras.Get(cameraID) != nullptr && level.transforms.Get(cameraID) != nullptr &&
               !level.IsEntityAncestor(cameraID, controller.ownerID);
    }

    const ComponentPlayerController* ControllerOf(const Level& level, const ID cameraEntityID) {
        const ComponentPlayerController* found = nullptr;

        for (const ComponentPlayerController& controller : level.playerControllers.components) {
            if (controller.cameraEntityID != cameraEntityID || !UsesCameraEntity(level, controller)) continue;
            if (controller.isActive) return &controller;
            if (found == nullptr) found = &controller;
        }

        return found;
    }

    ID BodyOf(const Level& level, const ComponentCamera& camera) {
        const ComponentPlayerController* controller = ControllerOf(level, camera.ownerID);
        return controller != nullptr ? controller->ownerID : camera.ownerID;
    }

    ComponentCamera* CameraOf(Level& level, const ComponentPlayerController& controller) {
        const bool separate = UsesCameraEntity(level, controller);

        for (ComponentCamera& camera : level.cameras.components)
            if (camera.isActive && (camera.ownerID == controller.ownerID || (separate && camera.ownerID == controller.cameraEntityID)))
                return &camera;

        return level.cameras.Get(separate ? controller.cameraEntityID : controller.ownerID);
    }

    std::vector<ComponentCamera*> CamerasOf(Level& level, const ID playerID) {
        std::vector<ComponentCamera*> cameras = level.cameras.GetAll(playerID);

        for (const ComponentPlayerController& controller : level.playerControllers.components) {
            if (controller.ownerID != playerID || !UsesCameraEntity(level, controller)) continue;

            for (ComponentCamera* camera : level.cameras.GetAll(controller.cameraEntityID))
                if (std::ranges::find(cameras, camera) == cameras.end()) cameras.push_back(camera);
        }

        return cameras;
    }

    const ComponentPlayerController* ViewerOf(const Level& level, const ComponentCamera& camera) {
        if (const ComponentPlayerController* placer = ControllerOf(level, camera.ownerID)) return placer;

        for (const ComponentPlayerController& controller : level.playerControllers.components)
            if (controller.isActive && controller.ownerID == camera.ownerID) return &controller;

        return nullptr;
    }

    Vector3 AimPosition(const Level& level, const ComponentCamera& camera) {
        const Vector3 eye = EyePosition(level, camera);
        const ComponentPlayerController* viewer = ViewerOf(level, camera);
        if (viewer == nullptr || !viewer->IsThirdPerson() || level.transforms.Get(viewer->ownerID) == nullptr) return eye;

        const Vector3 aim = CameraSystem::GetCameraForwardEngineSpace(camera.yaw, camera.pitch);
        return eye + aim * std::max(Vector3Math::Dot(HeadOf(level, *viewer) - eye, aim), 0.0f);
    }

    ID HiddenBodyOf(const Level& level, const ComponentCamera& camera) {
        const ComponentPlayerController* viewer = ViewerOf(level, camera);
        if (viewer == nullptr) return INVALID_ENTITY_ID;
        if (!viewer->IsThirdPerson()) return viewer->hideOwnBody ? viewer->ownerID : INVALID_ENTITY_ID;

        if (!viewer->cameraCollision || level.transforms.Get(viewer->ownerID) == nullptr) return INVALID_ENTITY_ID;
        const Orbit orbit = FindOrbit(level, *viewer, camera, HeadOf(level, *viewer));
        return OrbitReach(*viewer, orbit) < viewer->cameraDistance * HIDE_BODY_SHARE ? viewer->ownerID : INVALID_ENTITY_ID;
    }

    void UpdateReach(Level& level, const float deltaTime) {
        constexpr float EASE_OUT = 6.0f; // per second

        for (ComponentPlayerController& controller : level.playerControllers.components) {
            const ComponentCamera* camera = controller.IsThirdPerson() ? CameraOf(level, controller) : nullptr;
            if (camera == nullptr || level.transforms.Get(controller.ownerID) == nullptr) {
                controller.cameraReach = -1.0f;
                continue;
            }

            const float clear = FindOrbit(level, controller, *camera, HeadOf(level, controller)).clear;
            if (controller.cameraReach < 0.0f || clear <= controller.cameraReach) controller.cameraReach = clear;
            else controller.cameraReach += (clear - controller.cameraReach) * (1.0f - std::exp(-EASE_OUT * std::max(deltaTime, 0.0f)));
        }
    }

    Vector3 EyePosition(const Level& level, const ComponentCamera& camera) {
        if (const ComponentPlayerController* viewer = ViewerOf(level, camera);
            viewer != nullptr && viewer->IsThirdPerson() && level.transforms.Get(viewer->ownerID) != nullptr)
            return OrbitPosition(level, *viewer, camera, HeadOf(level, *viewer));

        if (const ComponentPlayerController* controller = ControllerOf(level, camera.ownerID);
            controller != nullptr && controller->cameraMeasured) {
            const Vector3 feet = level.transforms.Get(controller->ownerID)->position;

            Vector3 eye = feet + StopAtGateway(level, feet, SideOffset(*controller, camera));
            eye.y += controller->EyeHeight();
            return eye;
        }

        const ComponentTransform* transform = level.transforms.Get(camera.ownerID);
        if (transform == nullptr) return {0.0f, 0.0f, 0.0f};

        Vector3 eye = transform->position;
        for (const ComponentPlayerController& controller : level.playerControllers.components)
            if (controller.isActive && controller.ownerID == camera.ownerID) eye.y += controller.EyeHeight();

        return eye;
    }

    ComponentTransform DrawnView(const Level& level, ComponentCamera& camera, const ComponentTransform& transform) {
        ComponentTransform view = transform;

        camera.viewRoll = camera.rotationOffset.z;
        camera.viewPitch = camera.rotationOffset.x;
        camera.viewYaw = camera.rotationOffset.y;
        camera.viewFov = 0.0f;

        // Who puts the camera in place: the player it's the camera entity of,
        // or the active controller on its own entity.
        const ComponentPlayerController* placer = ControllerOf(level, camera.ownerID);
        if (placer != nullptr && !placer->cameraMeasured) placer = nullptr;
        const bool separate = placer != nullptr;

        if (!separate)
            for (const ComponentPlayerController& controller : level.playerControllers.components)
                if (controller.isActive && controller.ownerID == camera.ownerID) {
                    placer = &controller;
                    break;
                }

        const ComponentTransform& body = separate ? *level.transforms.Get(placer->ownerID) : transform;
        const Vector3 feet = body.position;

        float eyeHeight = 0.0f;
        float restingEyeHeight = 0.0f; // without the bob; 0 = no player
        Vector3 move = {0.0f, 0.0f, 0.0f};

        if (placer != nullptr) {
            restingEyeHeight = placer->EyeHeight();
            eyeHeight = restingEyeHeight;
            if (separate && !placer->IsThirdPerson()) move = SideOffset(*placer, camera);

            // Someone else has control: this one's effects are stale.
            if (placer->isActive && placer->IsThirdPerson()) camera.viewFov = placer->viewEffects.fov;
            else if (placer->isActive) {
                if (placer->viewBob) eyeHeight += placer->viewBobOffset;

                camera.viewRoll += placer->viewEffects.roll;
                camera.viewPitch += placer->viewEffects.pitch;
                camera.viewFov = placer->viewEffects.fov;

                // Side Bob, positive to the right.
                if (const float side = placer->viewEffects.side; side != 0.0f) {
                    const float yawRadians = camera.yaw * Constants::DegToRad;
                    move += Vector3{-std::cos(yawRadians) * side, 0.0f, std::sin(yawRadians) * side};
                }
            }
        }

        // Smooth Stepping: how far the view still trails the body after a
        // step, worked out each frame by LevelSystem::UpdateStepSmoothing.
        const float stepOffset = camera.smoothStep ? camera.stepOffsetY : 0.0f;

        view.position = feet;
        view.position.y = feet.y + stepOffset + eyeHeight;

        const Vector3 allowed = StopAtGateway(level, feet, move);
        view.position.x += allowed.x;
        view.position.z += allowed.z;

        // Doom's P_CalcHeight: the view stays 4 units under the ceiling, so a
        // crusher or a closing door squeezing the player doesn't show the
        // room above. 4 is for Doom's 41 eye; other eye heights scale it.
        // Only a player's eye: a free camera keeps the height it was given.
        if (restingEyeHeight > 0.0f) {
            constexpr float DOOM_VIEW_HEIGHT = 41.0f;
            constexpr float DOOM_CEILING_MARGIN = 4.0f;

            const Sector* sector = body.sectorIndex >= 0 && body.sectorIndex < static_cast<int>(level.sectors.size())
                ? &level.sectors[body.sectorIndex] : nullptr;

            if (sector != nullptr && sector->id == body.sectorId) {
                const Vector2 point = {feet.x, feet.z};
                const int floorIndex = MapQueries::FindFloorAtHeight(*sector, point, feet.y);

                const float ceiling = floorIndex >= 0 && floorIndex < static_cast<int>(sector->floors.size())
                    ? MapQueries::SurfaceHeightAt(*sector, sector->floors[floorIndex].ceiling, point)
                    : 0.0f;

                // Feet above the ceiling (noclip flying over the map) aren't
                // in this room at all: leave the view alone.
                if (floorIndex >= 0 && floorIndex < static_cast<int>(sector->floors.size()) && feet.y < ceiling) {
                    const float margin = DOOM_CEILING_MARGIN * restingEyeHeight / DOOM_VIEW_HEIGHT;
                    view.position.y = std::min(view.position.y, ceiling - margin);
                }
            }
        }

        if (placer != nullptr && placer->IsThirdPerson()) view.position = OrbitPosition(level, *placer, camera, view.position);

        view.position += camera.positionOffset;
        if (separate) view.rotation = DrawnRotation(camera);

        return view;
    }

    void Place(Level& level) {
        for (ComponentPlayerController& controller : level.playerControllers.components) {
            // Two players naming one camera: only one of them has it.
            if (controller.cameraEntityID == INVALID_ENTITY_ID || !UsesCameraEntity(level, controller) ||
                ControllerOf(level, controller.cameraEntityID) != &controller) continue;

            const ID cameraID = controller.cameraEntityID;
            ComponentTransform& transform = *level.transforms.Get(cameraID);
            const ComponentTransform& player = *level.transforms.Get(controller.ownerID);

            // Of several cameras on it, the one in use turns it.
            ComponentCamera* camera = level.cameras.Get(cameraID);
            for (ComponentCamera* candidate : level.cameras.GetAll(cameraID))
                if (candidate->isActive) camera = candidate;

            if (!controller.cameraMeasured) MeasureOffset(controller, *camera, player, transform);

            const ComponentTransform view = DrawnView(level, *camera, transform);
            transform.SetPosition(view.position);
            transform.rotation = view.rotation;

            // Its link to its parent takes the new place as it is, or the
            // next parenting update would move it once more.
            level.SetEntityLocalTransform(cameraID, level.GetEntityLocalTransform(cameraID));
            transform.UpdateObjectSectorAndFloor(level.sectors);

            for (const ID childID : level.GetEntityDescendants(cameraID)) {
                level.SyncEntityToParent(childID);

                ComponentTransform* child = level.transforms.Get(childID);
                if (child == nullptr) continue;

                if (level.IsEntityActive(childID)) MapQueries::ApplyHeightMode(level, *child);
                child->UpdateObjectSectorAndFloor(level.sectors);
            }
        }
    }

    void AddBodyComponents(Level& level, const ID playerID) {
        if (level.GetEntity(playerID) == nullptr) return;
        if (!level.sprites.Has(playerID)) level.GetEntity(playerID)->AddComponent<ComponentSprite>();
        if (!level.flipbooks.Has(playerID)) level.GetEntity(playerID)->AddComponent<ComponentFlipbook>();
    }

    ID CreateCameraEntity(Level& level, const ID playerID, const ComponentInstanceID controllerID, const std::string& name) {
        const ComponentPlayerController* controller = level.playerControllers.GetInstance(controllerID);
        const ComponentTransform* player = level.transforms.Get(playerID);
        if (controller == nullptr || controller->ownerID != playerID || player == nullptr) return INVALID_ENTITY_ID;

        const Vector3 eye = player->position + Vector3{0.0f, controller->eyeHeight, 0.0f};
        const Quaternion rotation = player->rotation;
        const bool activePlayer = controller->isActive;

        const ID cameraID = level.CreateEntity(false);
        level.GetEntity(cameraID)->name = name;
        level.transforms.Get(cameraID)->SetPosition(eye);
        level.transforms.Get(cameraID)->rotation = rotation;
        level.SetEntityParent(cameraID, playerID, true);

        // Its height is the eye: the editor's Snap to Floor would drop it to the feet.
        level.floorSnapOff.insert(cameraID);

        // By value: adding one can move the others.
        std::vector<ComponentCamera> cameras;
        for (const ComponentCamera* camera : level.cameras.GetAll(playerID)) cameras.push_back(*camera);

        for (const ComponentCamera& source : cameras) {
            ComponentCamera& moved = *level.GetEntity(cameraID)->AddComponent<ComponentCamera>();
            const ComponentInstanceID instanceID = moved.instanceID;
            const bool ownerEnabled = moved.ownerEnabled;

            moved = source;
            moved.ownerID = cameraID;
            moved.instanceID = instanceID;
            moved.ownerEnabled = ownerEnabled;
        }

        if (cameras.empty()) {
            ComponentCamera& added = *level.GetEntity(cameraID)->AddComponent<ComponentCamera>();
            added.isActive = false;
            // An active player added in the editor takes over, camera and all.
            if (activePlayer) level.ActivateCamera(added);
        }
        else level.GetEntity(playerID)->RemoveComponent<ComponentCamera>();

        ComponentPlayerController& owner = *level.playerControllers.GetInstance(controllerID);
        owner.cameraEntityID = cameraID;
        owner.cameraMeasured = false;
        return cameraID;
    }
}
