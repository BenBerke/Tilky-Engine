//
// Created by berke on 6/2/2026.
//

#ifndef TILKY_ENGINE_GAMEFUNCTIONS_HPP
#define TILKY_ENGINE_GAMEFUNCTIONS_HPP

#include "../../Objects/Level.hpp"
#include "../../Objects/RayHit.hpp"

namespace GameFunctions {
    // `ignoredEntity` is also who cast it. A ray of any `type` but GENERAL
    // fires the Receive Ray events of what it hits (EventSystem::ReportRay).
    // It goes through gateways (Headers/Map/Gateways.hpp): the hit's
    // distance is the whole way, its position where it really is. Linedefs
    // with Blocks Rays on stop it at any height. Entities `tags` doesn't
    // allow are passed through.
    std::optional<RayHit> Raycast(Level &level, Vector3 pos, const Vector3 &dir, float length, ID ignoredEntity, bool requireCollider,
                                  RayType type = RayType::GENERAL, const RayTagFilter &tags = {});

    // Doom's autoaim trace (P_AimLineAttack): Raycast over the top-down map,
    // the y of `pos` the eye height and the y of `dir` ignored. It keeps the
    // range of up/down slopes still visible through every opening, floor and
    // ceiling it passes, and hits the first entity whose height shows within
    // it, wherever it is up or down. `length` and the hit's distance are
    // top-down. An entity hit's position is the middle of the part that
    // shows; a wall or linedef hit is at the origin's height; a floor or
    // ceiling hit is where it closed the last of the view. Same gateways,
    // linedefs, ray events and tags as Raycast.
    std::optional<RayHit> Raycast2D(Level &level, Vector3 pos, const Vector3 &dir, float length, ID ignoredEntity, bool requireCollider,
                                    RayType type = RayType::GENERAL, const RayTagFilter &tags = {});

    // True when nothing solid is between `from` and `to`: walls, floors and
    // ceilings (and linedefs with Blocks Rays on) block it, entities don't. One ray, however many entities are
    // in the way. A gateway's opening blocks it like the wall it is in:
    // the line from one point to the other doesn't go through gateways.
    bool LineOfSight(Level &level, const Vector3 &from, const Vector3 &to);

    // Raycast that only hits walls, floors and ceilings - entities and
    // linedefs are passed through. Goes through gateways like Raycast.
    std::optional<RayHit> RaycastGeometry(Level &level, Vector3 pos, const Vector3 &dir, float length);

    // RaycastGeometry for the editor's view. With `cullBackfaces`, walls,
    // floors and ceilings the ray meets from behind (the ones backface
    // culling doesn't draw) are passed through; middle textures and walls
    // outside every sector are hit from both sides, as they're drawn.
    std::optional<RayHit> EditorRaycastGeometry(Level &level, Vector3 pos, const Vector3 &dir, float length, bool cullBackfaces);
}

#endif //TILKY_ENGINE_GAMEFUNCTIONS_HPP