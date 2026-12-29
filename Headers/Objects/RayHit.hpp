//
// Created by berke on 6/2/2026.
//

#ifndef TILKY_ENGINE_RAYHIT_HPP
#define TILKY_ENGINE_RAYHIT_HPP

#include <algorithm>
#include <cstdint>
#include <vector>

#include "../Math/Vector/Vector3.hpp"
#include "Types.hpp"

// What a ray is for (Lua: RayType). A typed ray fires the Receive Ray events
// of whatever it hits; a GENERAL one (every engine query, and scripts unless
// they pass a type) never fires anything.
enum class RayType : uint8_t {
    GENERAL = 0,
    INTERACT = 1,
    LINE_OF_SIGHT = 2,
    BULLET = 3,
    CUSTOM = 4,

    COUNT
};

// Which entities a ray can hit, by their tags. It passes through the others as
// if they weren't there. Walls, floors, ceilings and linedefs don't care.
struct RayTagFilter {
    // TagRegistry IDs. An entity needs every one of these (empty: any entity)...
    std::vector<TagId> required;
    // ...and none of these. A tag in both lists is ignored.
    std::vector<TagId> ignored;
    // For a ray that needs colliders, which goes through triggers: it hits
    // those of entities with a Receive Ray event for this type after all
    // (GENERAL: none). The Use ray's, so a switch needn't stick out of its wall.
    RayType triggerReceivers = RayType::GENERAL;

    [[nodiscard]] bool Allows(const std::vector<TagId>& entityTags) const {
        const auto has = [&](const TagId tag) { return std::ranges::find(entityTags, tag) != entityTags.end(); };
        return std::ranges::none_of(ignored, has) && std::ranges::all_of(required, has);
    }
};

struct Wall;
struct Linedef;
struct Entity;
enum class WallSurfaceSlot;
struct Sector;

enum class RayHitType {
    None,
    Entity,
    Wall,
    SectorFloor,
    SectorCeiling,
    // A linedef with Blocks Rays on. Only game rays stop at those (not
    // RaycastGeometry, so not particles or the editors).
    Linedef
};

struct RayHit {
    Entity* entity = nullptr;
    Wall* wall = nullptr;
    Sector* sector = nullptr;
    Linedef* linedef = nullptr;

    RayHitType type = RayHitType::None;

    Vector3 position;
    float distance = .0f;

    int sectorFloorIndex = -1;

    // Unit length, facing back along the ray. For an entity, straight back along
    // the ray, because colliders don't report a surface; a Mesh collider does.
    Vector3 normal = {0.0f, 1.0f, 0.0f};

    // A wall hit only: which piece was hit, and its height where the ray hit it.
    WallSurfaceSlot pieceSlot{};
    float pieceBottom = 0.0f;
    float pieceTop = 0.0f;

    [[nodiscard]] bool HitEntity() const { return type == RayHitType::Entity && entity != nullptr; }
    [[nodiscard]] bool HitWall() const { return type == RayHitType::Wall && wall != nullptr; }
    [[nodiscard]] bool HitSectorFloor() const { return type == RayHitType::SectorFloor && sector != nullptr; }
    [[nodiscard]] bool HitSectorCeiling() const { return type == RayHitType::SectorCeiling && sector != nullptr; }
    [[nodiscard]] bool HitLinedef() const { return type == RayHitType::Linedef && linedef != nullptr; }
};

#endif //TILKY_ENGINE_RAYHIT_HPP