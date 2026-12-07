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
    // with Blocks Rays on stop it at any height.
    std::optional<RayHit> Raycast(Level &level, Vector3 pos, const Vector3 &dir, float length, ID ignoredEntity, bool requireCollider,
                                  RayType type = RayType::GENERAL);

    // True when nothing solid is between `from` and `to`: walls, floors and
    // ceilings (and linedefs with Blocks Rays on) block it, entities don't. One ray, however many entities are
    // in the way. A gateway's opening blocks it like the wall it is in:
    // the line from one point to the other doesn't go through gateways.
    bool LineOfSight(Level &level, const Vector3 &from, const Vector3 &to);

    // Raycast that only hits walls, floors and ceilings - entities and
    // linedefs are passed through. Goes through gateways like Raycast.
    std::optional<RayHit> RaycastGeometry(Level &level, Vector3 pos, const Vector3 &dir, float length);
}

#endif //TILKY_ENGINE_GAMEFUNCTIONS_HPP