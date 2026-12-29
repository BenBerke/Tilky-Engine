//
// Created by berke on 6/2/2026.
//

#include "Headers/Runtime/Gameplay/GameFunctions.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include "Headers/Map/Gateways.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Map/WallPieces.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Runtime/CollisionMesh.hpp"
#include "Headers/Runtime/EventSystem.hpp"

namespace {
    std::optional<float> RayTriangleIntersection(
        const Vector3& origin,
        const Vector3& dir,
        const Vector3& v0,
        const Vector3& v1,
        const Vector3& v2,
        const float maxDistance
    ) {
        const Vector3 edge1 = v1 - v0;
        const Vector3 edge2 = v2 - v0;

        const Vector3 pvec = Vector3Math::Cross(dir, edge2);
        const float det = Vector3Math::Dot(pvec, edge1);

        if (std::abs(det) < Constants::Epsilon) return std::nullopt;

        const float invDet = 1.0f / det;
        const Vector3 tvec = origin - v0;
        const float u = Vector3Math::Dot(tvec, pvec) * invDet;

        if (u < 0.0f || u > 1.0f) return std::nullopt;

        const Vector3 qvec = Vector3Math::Cross(tvec, edge1);
        const float v = Vector3Math::Dot(dir, qvec) * invDet;

        if (v < 0.0f || u + v > 1.0f) return std::nullopt;

        const float t = Vector3Math::Dot(edge2, qvec) * invDet;

        if (t < 0.0f || t > maxDistance) return std::nullopt;

        return t;
    }

    std::optional<float> RaySphereIntersection(
        const Vector3& origin,
        const Vector3& dir,
        const Vector3& sphereCenter,
        const float radius,
        const float maxDistance
    ) {
        const Vector3 oc = origin - sphereCenter;
        const float b = Vector3Math::Dot(oc, dir);
        const float c = Vector3Math::Dot(oc, oc) - radius * radius;
        const float discriminant = b * b - c;

        if (discriminant < 0.0f) return std::nullopt;

        const float sqrtDiscriminant = std::sqrt(discriminant);
        float t = -b - sqrtDiscriminant;

        if (t < 0.0f) t = -b + sqrtDiscriminant;
        if (t < 0.0f || t > maxDistance) return std::nullopt;

        return t;
    }

    // An upright capsule: the side between its cap centres, then each cap.
    std::optional<float> RayCapsuleIntersection(
        const Vector3& origin,
        const Vector3& dir,
        const Vector3& lowCentre,
        const float highCentreY,
        const float radius,
        const float maxDistance
    ) {
        std::optional<float> best;

        const auto consider = [&](const std::optional<float> t) {
            if (t.has_value() && (!best.has_value() || *t < *best)) best = t;
        };

        // The side: an infinite vertical cylinder, kept between the caps.
        const float ox = origin.x - lowCentre.x;
        const float oz = origin.z - lowCentre.z;
        const float a = dir.x * dir.x + dir.z * dir.z;

        if (a > Constants::Epsilon) {
            const float b = ox * dir.x + oz * dir.z;
            const float c = ox * ox + oz * oz - radius * radius;
            const float discriminant = b * b - a * c;

            if (discriminant >= 0.0f) {
                const float sqrtDiscriminant = std::sqrt(discriminant);

                for (const float t : {(-b - sqrtDiscriminant) / a, (-b + sqrtDiscriminant) / a}) {
                    if (t < 0.0f || t > maxDistance) continue;

                    const float y = origin.y + dir.y * t;
                    if (y >= lowCentre.y && y <= highCentreY) consider(t);
                }
            }
        }

        consider(RaySphereIntersection(origin, dir, lowCentre, radius, maxDistance));
        consider(RaySphereIntersection(origin, dir, {lowCentre.x, highCentreY, lowCentre.z}, radius, maxDistance));

        return best;
    }

    std::optional<float> RayAABBIntersection(
        const Vector3& rayOrigin,
        const Vector3& rayDir,
        const Vector3& boxMin,
        const Vector3& boxMax,
        const float maxDistance
    ) {
        float tMin = 0.0f;
        float tMax = maxDistance;

        const auto checkAxis = [&](const float originAxis, const float dirAxis, const float minAxis, const float maxAxis) {
            if (std::abs(dirAxis) < Constants::Epsilon) return originAxis >= minAxis && originAxis <= maxAxis;

            float t1 = (minAxis - originAxis) / dirAxis;
            float t2 = (maxAxis - originAxis) / dirAxis;

            if (t1 > t2) std::swap(t1, t2);

            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);

            return tMin <= tMax;
        };

        if (!checkAxis(rayOrigin.x, rayDir.x, boxMin.x, boxMax.x)) return std::nullopt;
        if (!checkAxis(rayOrigin.y, rayDir.y, boxMin.y, boxMax.y)) return std::nullopt;
        if (!checkAxis(rayOrigin.z, rayDir.z, boxMin.z, boxMax.z)) return std::nullopt;
        if (tMin < 0.0f || tMin > maxDistance) return std::nullopt;

        return tMin;
    }

    // For rays without requireCollider: calls `use` with the placement of every
    // model of the entity whose box `reaches` says the ray gets to. False when
    // the entity counts as its box (MapQueries::EntityRayBoxSize) instead: it has
    // a sprite, no model, or one that can't be read.
    template <typename Reaches, typename Use>
    bool ForEachModelShape(const Level& level, const ComponentTransform& transform, const Reaches& reaches, const Use& use) {
        const std::vector<ComponentInstanceID>& models = level.models.InstancesOf(transform.ownerID);
        if (models.empty()) return false;

        for (const ComponentInstanceID id : level.sprites.InstancesOf(transform.ownerID))
            if (const ComponentSprite* sprite = level.sprites.GetInstance(id); sprite != nullptr && sprite->isActive) return false;

        bool found = false;
        for (const ComponentInstanceID id : models) {
            const ComponentModel* model = level.models.GetInstance(id);
            if (model == nullptr || model->fileName.empty()) continue;

            // The box first: only a model that may be hit has to be read.
            MeshPlacement placement = CollisionMeshes::PlaceModel(transform, *model);
            if (reaches(placement)) {
                if (!CollisionMeshes::ReadShape(placement, *model, true)) continue;
                use(placement);
            }
            found = true;
        }
        return found;
    }

    // Where the ray's top-down (x, z) path crosses segment start-end, as a
    // distance along the ray, if that's within maxDistance. `dir` is the
    // normalized 3D direction, so the distance along the path is the same as
    // along the ray. Slightly generous at the ends, since this only decides
    // which walls get the exact 3D test and which sectors the ray walks into.
    std::optional<float> RaySegmentCrossing2D(const Vector3& origin, const Vector3& dir, const Vector2& start,
                                              const Vector2& end, const float maxDistance) {
        constexpr float tolerance = 1e-4f;

        const float edgeX = end.x - start.x;
        const float edgeZ = end.y - start.y;

        // Parallel in top-down view (or a straight up/down ray): the ray runs
        // along the wall's plane, which the 3D test never counts as a hit.
        const float denominator = dir.x * edgeZ - dir.z * edgeX;
        if (denominator == 0.0f) return std::nullopt;

        const float toStartX = start.x - origin.x;
        const float toStartZ = start.y - origin.z;

        const float along = (toStartX * edgeZ - toStartZ * edgeX) / denominator;
        const float onSegment = (toStartX * dir.z - toStartZ * dir.x) / denominator;

        const float slack = tolerance * (1.0f + std::abs(along));
        if (along < -slack || along > maxDistance + slack) return std::nullopt;
        if (onSegment < -tolerance || onSegment > 1.0f + tolerance) return std::nullopt;

        return along;
    }

    // Top-down distance from `point` to segment start-end.
    float PointSegmentDistance2D(const Vector2& point, const Vector2& start, const Vector2& end) {
        const float edgeX = end.x - start.x;
        const float edgeZ = end.y - start.y;
        const float lengthSquared = edgeX * edgeX + edgeZ * edgeZ;

        float t = 0.0f;
        if (lengthSquared > 0.0f)
            t = std::clamp(((point.x - start.x) * edgeX + (point.y - start.y) * edgeZ) / lengthSquared, 0.0f, 1.0f);

        const float dx = point.x - (start.x + edgeX * t);
        const float dz = point.y - (start.y + edgeZ * t);
        return std::sqrt(dx * dx + dz * dz);
    }

    // Distance along the ray to a floor or ceiling's plane, slope included,
    // if it's within maxDistance. Same parallel cutoff as RayTriangleIntersection.
    std::optional<float> RayFlatDistance(const Vector3& origin, const Vector3& dir, const SectorSurface& surface,
                                         const WallPieces::SectorBounds& bounds, const float maxDistance) {
        // A slope is linear in map X/Z, so three samples give the plane
        // height = base + slopeX * x + slopeZ * z exactly, from the same
        // function the renderer's geometry uses.
        const float base = WallPieces::GetSurfaceHeight(surface, bounds, {0.0f, 0.0f});
        const float slopeX = WallPieces::GetSurfaceHeight(surface, bounds, {1.0f, 0.0f}) - base;
        const float slopeZ = WallPieces::GetSurfaceHeight(surface, bounds, {0.0f, 1.0f}) - base;

        const float denominator = dir.y - slopeX * dir.x - slopeZ * dir.z;
        if (std::abs(denominator) < Constants::Epsilon) return std::nullopt;

        const float t = (base + slopeX * origin.x + slopeZ * origin.z - origin.y) / denominator;
        if (t < 0.0f || t > maxDistance) return std::nullopt;

        return t;
    }

    // Inclusive, either winding. A zero-area triangle contains nothing, same
    // as the ray-triangle test.
    bool PointInTriangle2D(const Vector2& p, const Triangle& triangle) {
        const Vector2& a = triangle.a;
        const Vector2& b = triangle.b;
        const Vector2& c = triangle.c;

        if ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) == 0.0f) return false;

        const auto side = [&p](const Vector2& from, const Vector2& to) {
            return (to.x - from.x) * (p.y - from.y) - (to.y - from.y) * (p.x - from.x);
        };

        const float ab = side(triangle.a, triangle.b);
        const float bc = side(triangle.b, triangle.c);
        const float ca = side(triangle.c, triangle.a);

        const bool hasNegative = ab < 0.0f || bc < 0.0f || ca < 0.0f;
        const bool hasPositive = ab > 0.0f || bc > 0.0f || ca > 0.0f;

        return !(hasNegative && hasPositive);
    }

    // Index of the sector with this ID, or -1.
    int SectorIndexOf(Level& level, const ID sectorID) {
        const Sector* sector = MapQueries::GetSectorByID(level, sectorID);
        return sector == nullptr ? -1 : static_cast<int>(sector - level.sectors.data());
    }

    // Which hit wins when two are at exactly the same distance: the one a scan
    // of the whole level would have found first. Walls come first (in level
    // order), then entities, then floors and ceilings (in sector order, floor
    // before ceiling), so walking the map in any order gives the same answer.
    struct HitOrder {
        int category = 0;
        std::size_t index = 0;
        int sub = 0;

        bool operator<(const HitOrder& other) const {
            if (category != other.category) return category < other.category;
            if (index != other.index) return index < other.index;
            return sub < other.sub;
        }
    };

    constexpr int ORDER_WALL = 0;
    constexpr int ORDER_ENTITY = 1;
    constexpr int ORDER_FLAT = 2;
    constexpr int ORDER_LINEDEF = 3;

    // A ray starting this close to a blocking linedef isn't stopped by it,
    // so a caster standing on one can still see and shoot.
    constexpr float LINEDEF_RAY_START_SLACK = 1e-4f;

    // Scratch space reused by every ray on this thread, so a ray allocates
    // nothing once these have grown.
    struct RayScratch {
        std::vector<int> sectorStack;
        std::vector<int> visitedSectors;

        // visitMark[i] == visitGeneration means sector i was reached by the
        // current ray; bumping the generation clears every mark at once.
        std::vector<unsigned> visitMark;
        unsigned visitGeneration = 0;

        // Sector the last ray started in: the first guess for the next one.
        int lastOriginSector = -1;

        void BeginWalk(const std::size_t sectorCount) {
            sectorStack.clear();
            visitedSectors.clear();

            if (visitMark.size() < sectorCount) visitMark.resize(sectorCount, 0);

            if (++visitGeneration == 0) {
                std::ranges::fill(visitMark, 0u);
                visitGeneration = 1;
            }
        }

        // True the first time sector `index` is reached by this ray.
        bool Visit(const int index) {
            if (visitMark[index] == visitGeneration) return false;
            visitMark[index] = visitGeneration;
            return true;
        }
    };

    thread_local RayScratch rayScratch;

    std::optional<RayHit> CastRay(
        Level& level,
        const Vector3 pos,
        const Vector3& dir,
        const float length,
        const ID ignoredEntity,
        const bool requireCollider,
        const bool hitEntities,
        // Linedefs with Blocks Rays on stop it (game rays only).
        const bool hitLinedefs,
        // Gateways the ray goes through: their openings are no wall to it
        // (CastRayThroughGateways carries it on from the exit).
        const std::vector<Gateways::Opening>* gateways = nullptr,
        // Walls, floors and ceilings met from behind are passed through, as
        // the renderer's backface culling doesn't draw them (editor rays).
        const bool cullBackfaces = false,
        const RayTagFilter& tags = {}
    ) {
        if (dir.IsZero()) return std::nullopt;

        const Vector3 normalizedDir = Vector3Math::Normalized(dir);
        RayScratch& scratch = rayScratch;

        std::optional<RayHit> rayHit;
        HitOrder bestOrder;
        float closestDistance = length;

        // Strictly closer wins; at exactly the same distance HitOrder decides.
        const auto beats = [&](const float distance, const HitOrder& order) {
            if (distance < closestDistance) return true;
            return distance == closestDistance && rayHit.has_value() && order < bestOrder;
        };

        const auto submit = [&](const float distance, const HitOrder& order, RayHit hit) {
            closestDistance = distance;
            bestOrder = order;

            hit.position = pos + normalizedDir * distance;
            hit.distance = distance;

            rayHit = hit;
        };

        // Slopes are measured from each sector's bounds. Only sectors the ray
        // gets near are looked up, so they're computed on demand per ray.
        WallPieces::SectorBoundsCache boundsCache;

        // The exact 3D test for a wall the ray's top-down path crosses,
        // against the pieces the renderer draws, sloped edges included.
        // Pieces come from the cache: built once, again only after the wall
        // or its sectors change.
        const auto testWall = [&](Wall& wall) {
            const std::vector<WallPieces::WallPiece>& pieces = WallPieces::CachedPieces(level, wall);

            const Gateways::Opening* opening = nullptr;
            if (gateways != nullptr)
                for (const Gateways::Opening& candidate : *gateways)
                    if (candidate.wall == &wall) opening = &candidate;

            const HitOrder order{ORDER_WALL, static_cast<std::size_t>(&wall - level.walls.data()), 0};

            const auto submitWallHit = [&](const float distance, const WallPieces::WallPiece& piece) {
                if (!beats(distance, order)) return;

                if (opening != nullptr) {
                    const Vector3 at = pos + normalizedDir * distance;
                    const Vector2 start = opening->StartPoint();
                    const Vector2 span = opening->EndPoint() - start;
                    const float spanLengthSq = span.x * span.x + span.y * span.y;
                    const float along = spanLengthSq > 0.0f ? ((at.x - start.x) * span.x + (at.z - start.y) * span.y) / spanLengthSq : -1.0f;

                    if (along >= 0.0f && along <= 1.0f && at.y >= opening->bottom && at.y <= opening->top) return;
                }

                RayHit hit;
                hit.type = RayHitType::Wall;
                hit.wall = &wall;

                // Walls are vertical: the normal is the map's, facing the ray.
                hit.normal = {wall.normal.x, 0.0f, wall.normal.y};
                if (hit.normal.x * normalizedDir.x + hit.normal.z * normalizedDir.z > 0.0f) hit.normal = hit.normal * -1.0f;

                // How far along the piece the hit is, for the piece's height there.
                const Vector2 pieceStart = piece.Start(wall);
                const Vector2 pieceEnd = piece.End(wall);
                const Vector2 pieceSpan = pieceEnd - pieceStart;
                const float pieceLengthSq = pieceSpan.x * pieceSpan.x + pieceSpan.y * pieceSpan.y;
                const Vector3 at = pos + normalizedDir * distance;
                const float t = pieceLengthSq > 0.0f
                    ? std::clamp(((at.x - pieceStart.x) * pieceSpan.x + (at.z - pieceStart.y) * pieceSpan.y) / pieceLengthSq, 0.0f, 1.0f)
                    : 0.0f;
                hit.pieceSlot = piece.slot;
                hit.pieceBottom = piece.bottomStart + (piece.bottomEnd - piece.bottomStart) * t;
                hit.pieceTop = piece.topStart + (piece.topEnd - piece.topStart) * t;

                submit(distance, order, hit);
            };

            for (const WallPieces::WallPiece& piece : pieces) {
                if (piece.slot == WallSurfaceSlot::Middle && wall.HasFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST)) continue;
                if (piece.slot != WallSurfaceSlot::Middle && wall.HasFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST)) continue;

                const Vector2 pieceStart = piece.Start(wall);
                const Vector2 pieceEnd = piece.End(wall);

                // As Rendering.vs.glsl's renderWall culls: a piece facing the
                // front sector shows only from the front, one facing the back
                // only from the back. The back is where (-dir.y, dir.x) points,
                // so a ray going that way comes from the front.
                if (cullBackfaces && piece.slot != WallSurfaceSlot::Middle && piece.facingSector != nullptr) {
                    const Vector2 span = pieceEnd - pieceStart;
                    const bool fromFront = normalizedDir.x * -span.y + normalizedDir.z * span.x > 0.0f;
                    if (fromFront != piece.frontFacing) continue;
                }

                const Vector3 bottomStart = {pieceStart.x, piece.bottomStart, pieceStart.y};
                const Vector3 bottomEnd = {pieceEnd.x, piece.bottomEnd, pieceEnd.y};
                const Vector3 topEnd = {pieceEnd.x, piece.topEnd, pieceEnd.y};
                const Vector3 topStart = {pieceStart.x, piece.topStart, pieceStart.y};

                const std::optional<float> firstHit = RayTriangleIntersection(
                    pos,
                    normalizedDir,
                    bottomStart,
                    bottomEnd,
                    topEnd,
                    closestDistance
                );

                if (firstHit.has_value()) submitWallHit(*firstHit, piece);

                const std::optional<float> secondHit = RayTriangleIntersection(
                    pos,
                    normalizedDir,
                    bottomStart,
                    topEnd,
                    topStart,
                    closestDistance
                );

                if (secondHit.has_value()) submitWallHit(*secondHit, piece);
            }
        };

        // Floors and ceilings are planes (tilted when sloped), so the ray
        // meets each one at a single point: find it once, then check whether
        // it's inside the sector, instead of a 3D ray-triangle test against
        // every triangle.
        const auto testFlat = [&](Sector& sector, const int floorIndex, const SectorSurface& surface, const RayHitType type) {
            const std::optional<float> distance =
                RayFlatDistance(pos, normalizedDir, surface, boundsCache.Get(&sector), closestDistance);
            if (!distance.has_value()) return;

            const HitOrder order{
                ORDER_FLAT,
                static_cast<std::size_t>(&sector - level.sectors.data()),
                floorIndex * 2 + (type == RayHitType::SectorCeiling ? 1 : 0)
            };

            if (!beats(*distance, order)) return;

            // Up off a floor and down off a ceiling, leaning against a slope.
            const float gradient = surface.SlopeGradient();
            Vector3 normal = {0.0f, 1.0f, 0.0f};
            switch (surface.slopeDirection) {
                case PLUS_X: normal.x = -gradient; break;
                case MINUS_X: normal.x = gradient; break;
                case PLUS_Z: normal.z = -gradient; break;
                case MINUS_Z: normal.z = gradient; break;
            }
            normal = Vector3Math::Normalized(normal);
            if (type == RayHitType::SectorCeiling) normal = normal * -1.0f;

            // A floor shows only from above, a ceiling only from below: met
            // from behind, the ray goes along its normal.
            if (cullBackfaces && Vector3Math::Dot(normalizedDir, normal) >= 0.0f) return;

            const Vector2 point = {pos.x + normalizedDir.x * *distance, pos.z + normalizedDir.z * *distance};

            for (const Triangle& triangle : sector.triangles) {
                if (!PointInTriangle2D(point, triangle)) continue;

                RayHit hit;
                hit.type = type;
                hit.sector = &sector;
                hit.sectorFloorIndex = floorIndex;
                hit.normal = normal;

                submit(*distance, order, hit);
                return;
            }
        };

        const auto testSectorFlats = [&](Sector& sector) {
            for (int floorIndex = 0; floorIndex < static_cast<int>(sector.floors.size()); ++floorIndex) {
                const SectorFloor& floor = sector.floors[floorIndex];

                testFlat(sector, floorIndex, floor.floor, RayHitType::SectorFloor);
                testFlat(sector, floorIndex, floor.ceiling, RayHitType::SectorCeiling);
            }
        };

        const auto submitEntityHit = [&](const ID entityID, const float distance, const Vector3* surfaceNormal = nullptr) {
            Entity* entity = level.GetEntity(entityID);
            if (entity == nullptr) [[unlikely]] return;

            const HitOrder order{ORDER_ENTITY, static_cast<std::size_t>(entity - level.entities.data()), 0};
            if (!beats(distance, order) || !tags.Allows(entity->tagIds)) return;

            RayHit hit;
            hit.type = RayHitType::Entity;
            hit.entity = entity;
            hit.normal = surfaceNormal != nullptr ? *surfaceNormal : normalizedDir * -1.0f;
            submit(distance, order, hit);
        };

        // ---- Walls: walk the sectors the ray passes over ----

        // Only the walls of sectors the ray's top-down path actually passes
        // over can be hit, so start in the sector holding the origin and step
        // into the next sector through each wall the path crosses. A wall
        // with no sector on the far side is the edge of the map: a ray that
        // gets past one before hitting anything could reach any sector, so
        // then (and when the origin is outside the map) every wall is tested.
        int hintSector = scratch.lastOriginSector;
        if (const ComponentTransform* caster = level.transforms.Get(ignoredEntity)) hintSector = caster->sectorIndex;

        const int originSector = MapQueries::FindSectorContainingPoint(level.sectors, {pos.x, pos.z}, hintSector);
        if (originSector >= 0) scratch.lastOriginSector = originSector;

        bool walkedAllWalls = false;

        // An origin this close to a wall also walks into the sector behind it.
        // Right on an edge, which sector holds the origin depends on rounding,
        // and the polygon test that picked originSector doesn't always agree
        // with the floor triangles. Without this, a straight up/down ray (which
        // crosses no wall) started on an edge could miss the neighbour's floor.
        // Walking into an extra sector never changes the answer, it only tests more.
        constexpr float ORIGIN_EDGE_SLACK = 0.01f;
        const Vector2 origin2D = {pos.x, pos.z};

        if (originSector >= 0) {
            scratch.BeginWalk(level.sectors.size());
            scratch.Visit(originSector);
            scratch.sectorStack.push_back(originSector);

            float leftMapAt = std::numeric_limits<float>::max();

            while (!scratch.sectorStack.empty()) {
                const int sectorIndex = scratch.sectorStack.back();
                scratch.sectorStack.pop_back();
                scratch.visitedSectors.push_back(sectorIndex);

                for (Wall* wall : level.sectors[sectorIndex].walls) {
                    if (wall == nullptr) [[unlikely]] continue;

                    const std::optional<float> crossing =
                        RaySegmentCrossing2D(pos, normalizedDir, wall->start, wall->end, closestDistance);
                    const bool nearOrigin = PointSegmentDistance2D(origin2D, wall->start, wall->end) <= ORIGIN_EDGE_SLACK;

                    if (!crossing.has_value() && !nearOrigin) continue;

                    if (crossing.has_value()) testWall(*wall);

                    const int front = SectorIndexOf(level, wall->frontSector);
                    const int back = SectorIndexOf(level, wall->backSector);
                    const int beyond = front == sectorIndex ? back : front;

                    if (beyond >= 0) {
                        if (scratch.Visit(beyond)) scratch.sectorStack.push_back(beyond);
                    }
                    else if (crossing.has_value()) leftMapAt = std::min(leftMapAt, *crossing);
                }
            }

            // Got past the edge of the map before the nearest hit. The slack
            // keeps a ray that simply hits that edge wall on the fast path.
            const float slack = 1e-3f * (1.0f + std::abs(closestDistance));
            walkedAllWalls = leftMapAt + slack >= closestDistance;
        }

        if (!walkedAllWalls) {
            for (Wall& wall : level.walls) {
                // Walls are vertical, so a ray can only hit one whose line its
                // top-down path crosses. Checked first: almost every wall fails it.
                if (!RaySegmentCrossing2D(pos, normalizedDir, wall.start, wall.end, closestDistance)) continue;
                testWall(wall);
            }
        }

        // ---- Linedefs that block rays: at every height ----

        if (hitLinedefs) {
            for (Linedef& linedef : level.linedefs) {
                if (!linedef.enabled || !linedef.blocksRays) continue;

                const std::optional<float> crossing =
                    RaySegmentCrossing2D(pos, normalizedDir, linedef.start, linedef.end, closestDistance);
                if (!crossing.has_value() || *crossing <= LINEDEF_RAY_START_SLACK) continue;

                const float distance = std::min(*crossing, closestDistance);
                const HitOrder order{ORDER_LINEDEF, static_cast<std::size_t>(&linedef - level.linedefs.data()), 0};
                if (!beats(distance, order)) continue;

                RayHit hit;
                hit.type = RayHitType::Linedef;
                hit.linedef = &linedef;

                hit.normal = {linedef.normal.x, 0.0f, linedef.normal.y};
                if (hit.normal.x * normalizedDir.x + hit.normal.z * normalizedDir.z > 0.0f) hit.normal = hit.normal * -1.0f;

                submit(distance, order, hit);
            }
        }

        // ---- Entities ----

        if (hitEntities && requireCollider) {
            // Straight through the active colliders, so entities without one
            // cost nothing. Every collider on an entity counts, each at its
            // own offset.
            const auto receivesRay = [&](const ID entityID) {
                if (tags.triggerReceivers == RayType::GENERAL) return false;

                const Entity* entity = level.GetEntity(entityID);
                return entity != nullptr && std::ranges::any_of(entity->events, [&](const Event& event) {
                    const auto* receive = std::get_if<PayloadReceiveRay>(&event.payload);
                    return receive != nullptr && receive->rayType == tags.triggerReceivers;
                });
            };

            const auto testCollider = [&](const ComponentCollider& collider) {
                if (collider.ownerID == ignoredEntity || (collider.isTrigger && !receivesRay(collider.ownerID))) return;

                const ComponentTransform* transform = level.transforms.Get(collider.ownerID);

                if (collider.type == COLLIDERTYPE_MESH) {
                    const std::optional<CollisionMeshes::RayResult> meshHit =
                        CollisionMeshes::Raycast(CollisionMeshes::Place(*transform, collider), pos, normalizedDir, closestDistance);
                    if (meshHit.has_value()) submitEntityHit(collider.ownerID, meshHit->distance, &meshHit->normal);
                    return;
                }

                const Vector3 base = collider.Base(*transform);
                std::optional<float> hitDistance;

                if (collider.type == COLLIDERTYPE_SPHERE) {
                    const float radius = collider.Radius(*transform);
                    const Vector3 center = {base.x, base.y + radius, base.z};

                    hitDistance = RaySphereIntersection(pos, normalizedDir, center, radius, closestDistance);
                }
                else if (collider.type == COLLIDERTYPE_CAPSULE) {
                    const float radius = collider.Radius(*transform);
                    const Vector3 lowCentre = {base.x, base.y + radius, base.z};
                    const float highCentreY = base.y + collider.Height(*transform) - radius;

                    hitDistance = RayCapsuleIntersection(pos, normalizedDir, lowCentre, highCentreY, radius, closestDistance);
                }
                else if (collider.type == COLLIDERTYPE_BOX) {
                    const Vector3 size = collider.WorldSize(*transform);
                    const Vector3 halfSize = size * 0.5f;
                    const Vector3 boxMin = {base.x - halfSize.x, base.y, base.z - halfSize.z};
                    const Vector3 boxMax = {base.x + halfSize.x, base.y + size.y, base.z + halfSize.z};

                    hitDistance = RayAABBIntersection(pos, normalizedDir, boxMin, boxMax, closestDistance);
                }

                if (hitDistance.has_value()) submitEntityHit(collider.ownerID, *hitDistance);
            };

            for (const ComponentCollider& collider : level.colliders.ActiveRound()) testCollider(collider);
            for (const ComponentCollider& collider : level.colliders.ActiveBoxes()) testCollider(collider);
        }
        else if (hitEntities) {
            for (const Entity& entity : level.entities) {
                // Rays pass through disabled entities.
                if (entity.id == ignoredEntity || !level.IsEntityActive(entity)) continue;

                const ComponentTransform* transform = level.transforms.Get(entity.id);
                if (transform == nullptr) [[unlikely]] continue;

                const bool testedModels = ForEachModelShape(level, *transform, [&](const MeshPlacement& placement) {
                    return RayAABBIntersection(pos, normalizedDir, placement.min, placement.max, closestDistance).has_value();
                }, [&](const MeshPlacement& placement) {
                    const std::optional<CollisionMeshes::RayResult> meshHit =
                        CollisionMeshes::Raycast(placement, pos, normalizedDir, closestDistance);
                    if (meshHit.has_value()) submitEntityHit(entity.id, meshHit->distance, &meshHit->normal);
                });
                if (testedModels) continue;

                const Vector3 boxSize = MapQueries::EntityRayBoxSize(level, *transform);
                const Vector3 halfSize = boxSize * 0.5f;

                const Vector3 boxMin = {
                    transform->position.x - halfSize.x,
                    transform->position.y,
                    transform->position.z - halfSize.z
                };

                const Vector3 boxMax = {
                    transform->position.x + halfSize.x,
                    transform->position.y + boxSize.y,
                    transform->position.z + halfSize.z
                };

                const std::optional<float> hitDistance = RayAABBIntersection(
                    pos,
                    normalizedDir,
                    boxMin,
                    boxMax,
                    closestDistance
                );

                if (hitDistance.has_value()) submitEntityHit(entity.id, *hitDistance);
            }
        }

        // ---- Floors and ceilings: only those of the sectors walked over ----

        if (walkedAllWalls) {
            for (const int sectorIndex : scratch.visitedSectors) testSectorFlats(level.sectors[sectorIndex]);
        }
        else {
            for (Sector& sector : level.sectors) testSectorFlats(sector);
        }

        return rayHit;
    }
}

namespace {
    // A ray can go through this many gateways, so two facing each other
    // can't send it round forever.
    constexpr int MAX_GATEWAY_HOPS = 16;

    // Moved this far out of an exit, so the exit wall itself isn't hit at 0.
    constexpr float GATEWAY_EXIT_NUDGE = 0.001f;

    // CastRay, carried on through every gateway opening it goes into from
    // the gateway's room before hitting anything. The hit's distance is
    // the whole way travelled; its position is where it really is.
    std::optional<RayHit> CastRayThroughGateways(
        Level& level,
        const Vector3 pos,
        const Vector3& dir,
        const float length,
        const ID ignoredEntity,
        const bool requireCollider,
        const bool hitEntities,
        const bool hitLinedefs,
        const bool cullBackfaces = false,
        const RayTagFilter& tags = {}
    ) {
        if (dir.IsZero() || !Gateways::AnyLinked(level))
            return CastRay(level, pos, dir, length, ignoredEntity, requireCollider, hitEntities, hitLinedefs, nullptr, cullBackfaces, tags);

        thread_local std::vector<Gateways::Opening> openings;
        Gateways::Collect(level, openings);

        if (openings.empty())
            return CastRay(level, pos, dir, length, ignoredEntity, requireCollider, hitEntities, hitLinedefs, nullptr, cullBackfaces, tags);

        Vector3 origin = pos;
        Vector3 direction = Vector3Math::Normalized(dir);
        float travelled = 0.0f;
        float remaining = length;

        for (int hop = 0; hop <= MAX_GATEWAY_HOPS && remaining > 0.0f; ++hop) {
            std::optional<RayHit> hit = CastRay(level, origin, direction, remaining, ignoredEntity, requireCollider, hitEntities, hitLinedefs, &openings,
                                               cullBackfaces, tags);

            // The nearest opening it goes into, before what it hit.
            const Gateways::Opening* crossed = nullptr;
            float crossedAt = hit.has_value() ? hit->distance : remaining;

            if (hop < MAX_GATEWAY_HOPS) {
                for (const Gateways::Opening& opening : openings) {
                    const float side = opening.SideDistance({origin.x, origin.z});
                    const float approach = -(direction.x * opening.inward.x + direction.z * opening.inward.y);

                    if (side < 0.0f || approach <= Constants::Epsilon) continue;

                    const float distance = side / approach;
                    if (distance >= crossedAt) continue;

                    const Vector3 at = origin + direction * distance;
                    const Vector2 start = opening.StartPoint();
                    const Vector2 span = opening.EndPoint() - start;
                    const float spanLengthSq = span.x * span.x + span.y * span.y;
                    if (spanLengthSq <= Constants::Epsilon) continue;

                    const float along = ((at.x - start.x) * span.x + (at.z - start.y) * span.y) / spanLengthSq;
                    if (along < 0.0f || along > 1.0f || at.y < opening.bottom || at.y > opening.top) continue;

                    crossed = &opening;
                    crossedAt = distance;
                }
            }

            if (crossed == nullptr) {
                if (hit.has_value()) hit->distance += travelled;
                return hit;
            }

            const Vector3 exitDirection = crossed->MapDirection(direction);
            origin = crossed->MapPoint(origin + direction * crossedAt) + exitDirection * GATEWAY_EXIT_NUDGE;
            direction = exitDirection;
            travelled += crossedAt + GATEWAY_EXIT_NUDGE;
            remaining -= crossedAt + GATEWAY_EXIT_NUDGE;
        }

        return std::nullopt;
    }
}

namespace {
    // ---- Raycast2D: Doom's autoaim trace (P_AimLineAttack) ----
    //
    // The ray runs over the top-down map from the origin. What it can still
    // see is a set of slopes (rise over top-down distance from the origin's
    // height): every wall, floor and ceiling it passes takes away the slopes
    // that would have hit it, and the first entity whose height range still
    // shows through is the hit.

    constexpr float SLOPE_INFINITY = 1e30f;

    // Openings lower than this (world height) are closed: a shut door keeps
    // a hairline gap (floor and ceiling can't meet), which isn't a way through.
    constexpr float CLOSED_GAP = 0.05f;

    // Distances are kept at least this far out, so a slope is never 0 / 0.
    constexpr float MIN_SLOPE_DISTANCE = 1e-4f;

    struct SlopeSpan {
        float low;
        float high;
    };

    // Sorted, disjoint slope ranges still open.
    struct SlopeWindow {
        std::vector<SlopeSpan> spans;

        // Gaps narrower than this (in slope) are closed: CLOSED_GAP at the
        // distance of the current check.
        float sliver = 1e-6f;

        void SetDistance(const float distance) { sliver = std::max(1e-6f, CLOSED_GAP / distance); }

        [[nodiscard]] bool Empty() const { return spans.empty(); }

        void Subtract(const float low, const float high) {
            if (!(low < high)) return;

            std::vector<SlopeSpan> kept;
            kept.reserve(spans.size() + 1);

            for (const SlopeSpan& span : spans) {
                if (high <= span.low || low >= span.high) {
                    kept.push_back(span);
                    continue;
                }
                if (low - span.low > sliver) kept.push_back({span.low, low});
                if (span.high - high > sliver) kept.push_back({high, span.high});
            }

            spans = std::move(kept);
        }

        void Intersect(const float low, const float high) {
            Subtract(-SLOPE_INFINITY, low);
            Subtract(high, SLOPE_INFINITY);
        }

        // The widest part of [low, high] still open, if any.
        [[nodiscard]] std::optional<SlopeSpan> WidestOverlap(const float low, const float high) const {
            std::optional<SlopeSpan> best;
            for (const SlopeSpan& span : spans) {
                const float from = std::max(low, span.low);
                const float to = std::min(high, span.high);
                if (to < from) continue;
                if (!best.has_value() || to - from > best->high - best->low) best = SlopeSpan{from, to};
            }
            return best;
        }
    };

    struct Trace2DEvent {
        enum Kind { WALL = 0, ENTITY = 1, LINEDEF = 2, MESH_FLAT = 3 };

        float distance = 0.0f; // along this leg
        Kind kind = WALL;
        std::size_t index = 0; // into level.walls / level.linedefs
        ID entityID = INVALID_ENTITY_ID;
        float bottom = 0.0f;   // entity: world height range
        float top = 0.0f;
        CollisionMeshes::SlicePiece slice; // MESH_FLAT: a Mesh collider's floor or ceiling

        bool operator<(const Trace2DEvent& other) const {
            if (distance != other.distance) return distance < other.distance;
            if (kind != other.kind) return kind < other.kind;
            return index < other.index;
        }
    };

    // Distance along a top-down unit ray into a circle, 0 when it starts inside.
    std::optional<float> RayCircleEntry2D(const Vector2& origin, const Vector2& dir, const Vector2& centre, const float radius,
                                          const float maxDistance) {
        const float ox = origin.x - centre.x;
        const float oz = origin.y - centre.y;
        const float b = ox * dir.x + oz * dir.y;
        const float c = ox * ox + oz * oz - radius * radius;
        const float discriminant = b * b - c;
        if (discriminant < 0.0f) return std::nullopt;

        const float root = std::sqrt(discriminant);
        const float exit = -b + root;
        if (exit < 0.0f) return std::nullopt;

        const float entry = std::max(-b - root, 0.0f);
        if (entry > maxDistance) return std::nullopt;
        return entry;
    }

    // Distance along a top-down unit ray into a rectangle, 0 when it starts inside.
    std::optional<float> RayRectEntry2D(const Vector2& origin, const Vector2& dir, const Vector2& min, const Vector2& max,
                                        const float maxDistance) {
        float tMin = 0.0f;
        float tMax = maxDistance;

        const auto axis = [&](const float o, const float d, const float lo, const float hi) {
            if (std::abs(d) < Constants::Epsilon) return o >= lo && o <= hi;
            float t1 = (lo - o) / d;
            float t2 = (hi - o) / d;
            if (t1 > t2) std::swap(t1, t2);
            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);
            return tMin <= tMax;
        };

        if (!axis(origin.x, dir.x, min.x, max.x)) return std::nullopt;
        if (!axis(origin.y, dir.y, min.y, max.y)) return std::nullopt;
        return tMin;
    }

    std::optional<RayHit> Trace2D(Level& level, const Vector3& pos, const Vector3& dir, const float length, const ID ignoredEntity,
                                  const bool requireCollider, const RayTagFilter& tags) {
        Vector2 direction = {dir.x, dir.z};
        const float directionLength = std::sqrt(direction.x * direction.x + direction.y * direction.y);
        if (directionLength < Constants::Epsilon || !(length > 0.0f)) return std::nullopt;
        direction = {direction.x / directionLength, direction.y / directionLength};

        thread_local std::vector<Gateways::Opening> openings;
        openings.clear();
        if (Gateways::AnyLinked(level)) Gateways::Collect(level, openings);

        thread_local std::vector<Trace2DEvent> events;
        WallPieces::SectorBoundsCache boundsCache;

        SlopeWindow window;
        window.spans.push_back({-SLOPE_INFINITY, SLOPE_INFINITY});

        // This leg of the trace: where it starts, how far the whole trace had
        // come by then, and the origin's height as seen from this side of the
        // gateways passed so far (a gateway can lead to a higher floor).
        Vector2 legOrigin = {pos.x, pos.z};
        float travelled = 0.0f;
        float eyeY = pos.y;

        const auto slopeAt = [&](const float height, const float totalDistance) {
            return (height - eyeY) / std::max(totalDistance, MIN_SLOPE_DISTANCE);
        };

        const auto pointAt = [&](const float legDistance) {
            return Vector2{legOrigin.x + direction.x * legDistance, legOrigin.y + direction.y * legDistance};
        };

        const auto makeHit = [&](const RayHitType type, const float legDistance, const float height) {
            RayHit hit;
            hit.type = type;
            const Vector2 at = pointAt(legDistance);
            hit.position = {at.x, height, at.y};
            hit.distance = travelled + legDistance;
            return hit;
        };

        const auto wallNormal = [&](const Vector2& normal) {
            Vector3 n = {normal.x, 0.0f, normal.y};
            if (n.x * direction.x + n.z * direction.y > 0.0f) n = n * -1.0f;
            return n;
        };

        // The floors and ceilings of `sectorIndex` between legFrom and legTo:
        // the solid below each floor and above each ceiling takes away the
        // slopes that meet it there. Heights vary linearly along the ray
        // (slopes too), so each bound's slope is extreme at one end.
        int lastSector = -1;
        std::optional<RayHit> flatHit;

        const auto passSector = [&](const float legFrom, const float legTo) {
            if (legTo - legFrom < MIN_SLOPE_DISTANCE) return;

            const Vector2 middle = pointAt((legFrom + legTo) * 0.5f);
            const int sectorIndex = MapQueries::FindSectorContainingPoint(level.sectors, middle, lastSector);

            // Off the map: nothing to see through.
            if (sectorIndex < 0) {
                window.spans.clear();
                return;
            }
            lastSector = sectorIndex;

            Sector& sector = level.sectors[sectorIndex];
            if (sector.floors.empty()) return;

            const WallPieces::SectorBounds& bounds = boundsCache.Get(&sector);
            const Vector2 from = pointAt(legFrom);
            const Vector2 to = pointAt(legTo);
            const float dFrom = travelled + legFrom;
            const float dTo = travelled + legTo;

            // Layers bottom to top, by their floors at the middle.
            thread_local std::vector<int> order;
            order.clear();
            for (int i = 0; i < static_cast<int>(sector.floors.size()); ++i) order.push_back(i);
            std::ranges::sort(order, [&](const int a, const int b) {
                return WallPieces::GetSurfaceHeight(sector.floors[a].floor, bounds, middle) <
                       WallPieces::GetSurfaceHeight(sector.floors[b].floor, bounds, middle);
            });

            const auto slopes = [&](const SectorSurface& surface) {
                return std::pair{
                    slopeAt(WallPieces::GetSurfaceHeight(surface, bounds, from), dFrom),
                    slopeAt(WallPieces::GetSurfaceHeight(surface, bounds, to), dTo)
                };
            };

            const auto block = [&](const float low, const float high, const RayHitType type, const int floorIndex,
                                   const SectorSurface& surface) {
                if (window.Empty()) return;
                window.SetDistance(std::max(dTo, MIN_SLOPE_DISTANCE));
                window.Subtract(low, high);
                if (!window.Empty()) return;

                RayHit hit = makeHit(type, legTo, WallPieces::GetSurfaceHeight(surface, bounds, to));
                hit.sector = &sector;
                hit.sectorFloorIndex = floorIndex;
                hit.normal = type == RayHitType::SectorFloor ? Vector3{0.0f, 1.0f, 0.0f} : Vector3{0.0f, -1.0f, 0.0f};
                flatHit = hit;
            };

            // Below the lowest floor.
            {
                const int i = order.front();
                const auto [a, b] = slopes(sector.floors[i].floor);
                block(-SLOPE_INFINITY, std::max(a, b), RayHitType::SectorFloor, i, sector.floors[i].floor);
            }

            // Between one layer's ceiling and the next one's floor.
            for (std::size_t k = 0; k + 1 < order.size(); ++k) {
                const int below = order[k];
                const int above = order[k + 1];
                const auto [ca, cb] = slopes(sector.floors[below].ceiling);
                const auto [fa, fb] = slopes(sector.floors[above].floor);
                // Which side it is met from decides what it counts as.
                const bool overhead = WallPieces::GetSurfaceHeight(sector.floors[below].ceiling, bounds, middle) > eyeY;
                block(std::min(ca, cb), std::max(fa, fb),
                      overhead ? RayHitType::SectorCeiling : RayHitType::SectorFloor,
                      overhead ? below : above,
                      overhead ? sector.floors[below].ceiling : sector.floors[above].floor);
            }

            // Above the highest ceiling.
            {
                const int i = order.back();
                const auto [a, b] = slopes(sector.floors[i].ceiling);
                block(std::min(a, b), SLOPE_INFINITY, RayHitType::SectorCeiling, i, sector.floors[i].ceiling);
            }
        };

        float remaining = length;

        for (int hop = 0; hop <= MAX_GATEWAY_HOPS && remaining > 0.0f; ++hop) {
            const Vector3 legOrigin3 = {legOrigin.x, eyeY, legOrigin.y};
            const Vector3 legDir3 = {direction.x, 0.0f, direction.y};
            // After a gateway, the exit wall itself is right behind the start.
            const float minDistance = hop == 0 ? 0.0f : MIN_SLOPE_DISTANCE;

            events.clear();

            for (std::size_t i = 0; i < level.walls.size(); ++i) {
                const Wall& wall = level.walls[i];
                const std::optional<float> crossing = RaySegmentCrossing2D(legOrigin3, legDir3, wall.start, wall.end, remaining);
                if (!crossing.has_value() || *crossing < minDistance) continue;
                events.push_back({std::max(*crossing, 0.0f), Trace2DEvent::WALL, i});
            }

            for (std::size_t i = 0; i < level.linedefs.size(); ++i) {
                const Linedef& linedef = level.linedefs[i];
                if (!linedef.enabled || !linedef.blocksRays) continue;
                const std::optional<float> crossing =
                    RaySegmentCrossing2D(legOrigin3, legDir3, linedef.start, linedef.end, remaining);
                if (!crossing.has_value() || *crossing <= LINEDEF_RAY_START_SLACK) continue;
                events.push_back({*crossing, Trace2DEvent::LINEDEF, i});
            }

            const auto addEntity = [&](const ID entityID, const std::optional<float> entry, const float bottom, const float top) {
                if (!entry.has_value()) return;
                Entity* entity = level.GetEntity(entityID);
                if (entity == nullptr) [[unlikely]] return;
                if (!tags.Allows(entity->tagIds)) return;
                Trace2DEvent event{*entry, Trace2DEvent::ENTITY, static_cast<std::size_t>(entity - level.entities.data())};
                event.entityID = entityID;
                event.bottom = bottom;
                event.top = top;
                events.push_back(event);
            };

            // Its walls are hit like any entity; its floors and ceilings only
            // hide what's behind them, as a sector's do.
            const auto addMesh = [&](const ID ownerID, const MeshPlacement& placement) {
                thread_local std::vector<CollisionMeshes::SlicePiece> slices;
                CollisionMeshes::Slice(placement, legOrigin3, legDir3, remaining, slices);

                for (const CollisionMeshes::SlicePiece& slice : slices) {
                    const float run = slice.toDistance - slice.fromDistance;
                    const float rise = std::abs(slice.toHeight - slice.fromHeight);
                    // Crossed right at the edge of a floor: the triangle beside
                    // it has the rest.
                    if (run < Constants::LargeEpsilon && rise < Constants::LargeEpsilon) continue;

                    const std::size_t before = events.size();
                    addEntity(ownerID, slice.fromDistance, std::min(slice.fromHeight, slice.toHeight),
                              std::max(slice.fromHeight, slice.toHeight));
                    if (events.size() == before || rise >= run) continue;

                    events.back().kind = Trace2DEvent::MESH_FLAT;
                    events.back().slice = slice;
                }
            };

            if (requireCollider) {
                const auto addCollider = [&](const ComponentCollider& collider) {
                    if (collider.isTrigger || collider.ownerID == ignoredEntity) return;
                    const ComponentTransform* transform = level.transforms.Get(collider.ownerID);
                    if (transform == nullptr) [[unlikely]] return;

                    if (collider.type == COLLIDERTYPE_MESH) {
                        addMesh(collider.ownerID, CollisionMeshes::Place(*transform, collider));
                        return;
                    }

                    const Vector3 base = collider.Base(*transform);

                    if (collider.type == COLLIDERTYPE_SPHERE || collider.type == COLLIDERTYPE_CAPSULE) {
                        const float radius = collider.Radius(*transform);
                        addEntity(collider.ownerID, RayCircleEntry2D(legOrigin, direction, {base.x, base.z}, radius, remaining),
                                  base.y, base.y + collider.Height(*transform));
                    }
                    else if (collider.type == COLLIDERTYPE_BOX) {
                        const Vector3 size = collider.WorldSize(*transform);
                        addEntity(collider.ownerID,
                                  RayRectEntry2D(legOrigin, direction, {base.x - size.x * 0.5f, base.z - size.z * 0.5f},
                                                 {base.x + size.x * 0.5f, base.z + size.z * 0.5f}, remaining),
                                  base.y, base.y + size.y);
                    }
                };

                for (const ComponentCollider& collider : level.colliders.ActiveRound()) addCollider(collider);
                for (const ComponentCollider& collider : level.colliders.ActiveBoxes()) addCollider(collider);
            }
            else {
                for (const Entity& entity : level.entities) {
                    if (entity.id == ignoredEntity || !level.IsEntityActive(entity)) continue;
                    const ComponentTransform* transform = level.transforms.Get(entity.id);
                    if (transform == nullptr) [[unlikely]] continue;

                    const bool addedModels = ForEachModelShape(level, *transform, [&](const MeshPlacement& placement) {
                        return RayRectEntry2D(legOrigin, direction, {placement.min.x, placement.min.z}, {placement.max.x, placement.max.z}, remaining)
                            .has_value();
                    }, [&](const MeshPlacement& placement) { addMesh(entity.id, placement); });
                    if (addedModels) continue;

                    const Vector3 boxSize = MapQueries::EntityRayBoxSize(level, *transform);
                    const Vector3 half = boxSize * 0.5f;
                    addEntity(entity.id,
                              RayRectEntry2D(legOrigin, direction, {transform->position.x - half.x, transform->position.z - half.z},
                                             {transform->position.x + half.x, transform->position.z + half.z}, remaining),
                              transform->position.y, transform->position.y + boxSize.y);
                }
            }

            std::sort(events.begin(), events.end());

            float passedTo = 0.0f;
            const Gateways::Opening* crossedGateway = nullptr;
            float crossedAt = 0.0f;

            for (const Trace2DEvent& event : events) {
                passSector(passedTo, event.distance);
                passedTo = std::max(passedTo, event.distance);
                if (flatHit.has_value()) return flatHit;
                if (window.Empty()) return std::nullopt;

                const float total = travelled + event.distance;

                if (event.kind == Trace2DEvent::ENTITY) {
                    const std::optional<SlopeSpan> seen = window.WidestOverlap(slopeAt(event.bottom, total), slopeAt(event.top, total));
                    if (!seen.has_value()) continue;

                    // Aimed at the middle of the part that shows, as Doom does.
                    const float aim = (seen->low + seen->high) * 0.5f;
                    RayHit hit = makeHit(RayHitType::Entity, event.distance, eyeY + aim * std::max(total, MIN_SLOPE_DISTANCE));
                    hit.entity = level.GetEntity(event.entityID);
                    hit.normal = {-direction.x, 0.0f, -direction.y};
                    return hit;
                }

                if (event.kind == Trace2DEvent::MESH_FLAT) {
                    const float fromSlope = slopeAt(event.slice.fromHeight, total);
                    const float toSlope = slopeAt(event.slice.toHeight, travelled + event.slice.toDistance);
                    window.SetDistance(std::max(total, MIN_SLOPE_DISTANCE));
                    window.Subtract(std::min(fromSlope, toSlope), std::max(fromSlope, toSlope));
                    if (!window.Empty()) continue;

                    RayHit hit = makeHit(RayHitType::Entity, event.distance, event.slice.fromHeight);
                    hit.entity = level.GetEntity(event.entityID);
                    hit.normal = {-direction.x, 0.0f, -direction.y};
                    return hit;
                }

                if (event.kind == Trace2DEvent::LINEDEF) {
                    Linedef& linedef = level.linedefs[event.index];
                    RayHit hit = makeHit(RayHitType::Linedef, event.distance, eyeY);
                    hit.linedef = &linedef;
                    hit.normal = wallNormal(linedef.normal);
                    return hit;
                }

                // A wall: a gateway opening it is entered through narrows the
                // view to the opening and the trace carries on past its exit;
                // otherwise its solid pieces here are taken away.
                Wall& wall = level.walls[event.index];
                const Vector2 at = pointAt(event.distance);

                const Gateways::Opening* gateway = nullptr;
                for (const Gateways::Opening& opening : openings) {
                    if (opening.wall != &wall) continue;
                    if (direction.x * opening.inward.x + direction.y * opening.inward.y >= -Constants::Epsilon) continue;

                    const Vector2 start = opening.StartPoint();
                    const Vector2 span = opening.EndPoint() - start;
                    const float spanLengthSq = span.x * span.x + span.y * span.y;
                    if (spanLengthSq <= Constants::Epsilon) continue;
                    const float along = ((at.x - start.x) * span.x + (at.y - start.y) * span.y) / spanLengthSq;
                    if (along < 0.0f || along > 1.0f) continue;

                    gateway = &opening;
                    break;
                }

                const std::vector<WallPieces::WallPiece>& pieces = WallPieces::CachedPieces(level, wall);
                const Vector2 wallSpan = wall.end - wall.start;
                const float wallLengthSq = wallSpan.x * wallSpan.x + wallSpan.y * wallSpan.y;
                const float wallT = wallLengthSq > 0.0f
                    ? std::clamp(((at.x - wall.start.x) * wallSpan.x + (at.y - wall.start.y) * wallSpan.y) / wallLengthSq, 0.0f, 1.0f)
                    : 0.0f;

                // The wall's pieces at the crossing: slot, bottom, top.
                struct PieceHere { WallSurfaceSlot slot; float bottom; float top; };
                thread_local std::vector<PieceHere> here;
                here.clear();

                for (const WallPieces::WallPiece& piece : pieces) {
                    if (piece.slot == WallSurfaceSlot::Middle && wall.HasFlag(Wall::WallFlag::MIDDLE_IGNORED_BY_RAYCAST)) continue;
                    if (piece.slot != WallSurfaceSlot::Middle && wall.HasFlag(Wall::WallFlag::UPPER_LOWER_IGNORED_BY_RAYCAST)) continue;

                    constexpr float T_SLACK = 1e-5f;
                    if (wallT < piece.startT - T_SLACK || wallT > piece.endT + T_SLACK) continue;

                    const float pieceSpan = piece.endT - piece.startT;
                    const float t = pieceSpan > 0.0f ? std::clamp((wallT - piece.startT) / pieceSpan, 0.0f, 1.0f) : 0.0f;
                    here.push_back({
                        piece.slot,
                        piece.bottomStart + (piece.bottomEnd - piece.bottomStart) * t,
                        piece.topStart + (piece.topEnd - piece.topStart) * t
                    });
                }

                window.SetDistance(std::max(total, MIN_SLOPE_DISTANCE));
                if (gateway != nullptr) window.Intersect(slopeAt(gateway->bottom, total), slopeAt(gateway->top, total));
                else for (const PieceHere& piece : here) window.Subtract(slopeAt(piece.bottom, total), slopeAt(piece.top, total));

                if (window.Empty()) {
                    // Reported at the origin's height, on the piece nearest it.
                    RayHit hit = makeHit(RayHitType::Wall, event.distance, eyeY);
                    hit.wall = &wall;
                    hit.normal = wallNormal(wall.normal);

                    float nearest = std::numeric_limits<float>::max();
                    for (const PieceHere& piece : here) {
                        const float away = eyeY < piece.bottom ? piece.bottom - eyeY : eyeY > piece.top ? eyeY - piece.top : 0.0f;
                        if (away >= nearest) continue;
                        nearest = away;
                        hit.pieceSlot = piece.slot;
                        hit.pieceBottom = piece.bottom;
                        hit.pieceTop = piece.top;
                    }
                    return hit;
                }

                if (gateway != nullptr) {
                    crossedGateway = gateway;
                    crossedAt = event.distance;
                    break;
                }
            }

            if (crossedGateway == nullptr) {
                passSector(passedTo, remaining);
                return flatHit;
            }

            // On through the exit, same slopes, the distance carried on.
            const Vector2 at = pointAt(crossedAt);
            const Vector3 exitPoint = crossedGateway->MapPoint({at.x, eyeY, at.y});
            const Vector3 exitDirection = crossedGateway->MapDirection({direction.x, 0.0f, direction.y});

            eyeY = exitPoint.y;
            direction = Vector2{exitDirection.x, exitDirection.z};
            const float turnedLength = std::sqrt(direction.x * direction.x + direction.y * direction.y);
            if (turnedLength < Constants::Epsilon) return std::nullopt;
            direction = {direction.x / turnedLength, direction.y / turnedLength};

            legOrigin = {exitPoint.x + direction.x * GATEWAY_EXIT_NUDGE, exitPoint.z + direction.y * GATEWAY_EXIT_NUDGE};
            travelled += crossedAt + GATEWAY_EXIT_NUDGE;
            remaining -= crossedAt + GATEWAY_EXIT_NUDGE;
            lastSector = -1;
        }

        return std::nullopt;
    }
}

namespace GameFunctions {
    std::optional<RayHit> Raycast(
        Level& level,
        const Vector3 pos,
        const Vector3& dir,
        const float length,
        const ID ignoredEntity,
        const bool requireCollider,
        const RayType type,
        const RayTagFilter& tags
    ) {
        std::optional<RayHit> hit = CastRayThroughGateways(level, pos, dir, length, ignoredEntity, requireCollider, true, true, false, tags);

        // The ignored entity is the one casting it.
        EventSystem::ReportRay(level, type, ignoredEntity, pos, dir, length, hit);
        return hit;
    }

    std::optional<RayHit> Raycast2D(
        Level& level,
        const Vector3 pos,
        const Vector3& dir,
        const float length,
        const ID ignoredEntity,
        const bool requireCollider,
        const RayType type,
        const RayTagFilter& tags
    ) {
        std::optional<RayHit> hit = Trace2D(level, pos, dir, length, ignoredEntity, requireCollider, tags);

        const Vector3 flat = {dir.x, 0.0f, dir.z};
        EventSystem::ReportRay(level, type, ignoredEntity, pos, flat, length, hit);
        return hit;
    }

    std::optional<RayHit> RaycastGeometry(Level& level, const Vector3 pos, const Vector3& dir, const float length) {
        return CastRayThroughGateways(level, pos, dir, length, INVALID_ENTITY_ID, false, false, false);
    }

    std::optional<RayHit> EditorRaycastGeometry(Level& level, const Vector3 pos, const Vector3& dir, const float length,
                                                const bool cullBackfaces) {
        return CastRayThroughGateways(level, pos, dir, length, INVALID_ENTITY_ID, false, false, false, cullBackfaces);
    }

    bool LineOfSight(Level& level, const Vector3& from, const Vector3& to) {
        const Vector3 delta = to - from;
        const float distance = Vector3Math::Length(delta);

        if (distance < Constants::Epsilon) return true;

        return !CastRay(level, from, delta, distance, INVALID_ENTITY_ID, false, false, true).has_value();
    }
}
