//
// Created by berke on 4/30/2026.
//

#include "Headers/Map/MapQueries.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "Headers/Map/TextureTiling.hpp"
#include "Headers/Map/WallPieces.hpp"
#include "Headers/Math/Geometry/Geometry.hpp"
#include "Headers/Math/Matrix/Matrix4.hpp"
#include "Headers/Objects/Wall.hpp"
#include "Headers/Objects/Level.hpp"

namespace MapQueries {
    float SurfaceHeightAt(const Sector& sector, const SectorSurface& surface, const Vector2 point) {
        if (surface.slopeStrength == 0.0f) return surface.height;

        // Triangles first, vertices as the fallback - what the renderer's
        // Sector.bounds is built from.
        Vector2 minimum = {0.0f, 0.0f};
        Vector2 maximum = {0.0f, 0.0f};
        bool first = true;

        const auto include = [&](const Vector2& p) {
            if (first) { minimum = {p.x, p.y}; maximum = {p.x, p.y}; first = false; return; }
            minimum = {std::min(minimum.x, p.x), std::min(minimum.y, p.y)};
            maximum = {std::max(maximum.x, p.x), std::max(maximum.y, p.y)};
        };

        if (!sector.triangles.empty()) {
            for (const Triangle& t : sector.triangles) { include(t.a); include(t.b); include(t.c); }
        }
        else for (const Vector2& vertex : sector.vertices) include(vertex);

        if (first) return surface.height;

        const float gradient = surface.SlopeGradient();

        switch (surface.slopeDirection) {
            case PLUS_X:  return surface.height + (point.x - minimum.x) * gradient;
            case MINUS_X: return surface.height + (maximum.x - point.x) * gradient;
            case PLUS_Z:  return surface.height + (point.y - minimum.y) * gradient;
            case MINUS_Z: return surface.height + (maximum.y - point.y) * gradient;
        }

        return surface.height;
    }

    int FindFloorAtHeight(const Sector& sector, const Vector2 point, const float height) {
        int best = -1;
        float bestDistance = 0.0f;

        for (int floorIndex = 0; floorIndex < static_cast<int>(sector.floors.size()); ++floorIndex) {
            const SectorFloor& floor = sector.floors[floorIndex];

            const float floorHeight = SurfaceHeightAt(sector, floor.floor, point);
            const float ceilingHeight = SurfaceHeightAt(sector, floor.ceiling, point);

            const float distance = height < floorHeight ? floorHeight - height
                                 : height > ceilingHeight ? height - ceilingHeight
                                 : 0.0f;

            if (best < 0 || distance < bestDistance) {
                best = floorIndex;
                bestDistance = distance;
            }
        }

        return best;
    }

    // The height SnapToFloor puts the transform's feet at; none outside
    // every sector.
    static std::optional<float> SnapFloorHeight(const Level& level, const ComponentTransform& transform) {
        const Vector2 point = {transform.position.x, transform.position.z};
        const int hint = transform.sectorIndex >= 0 && transform.sectorIndex < static_cast<int>(level.sectors.size())
            ? transform.sectorIndex
            : -1;

        const int sectorIndex = FindSectorContainingPoint(level.sectors, point, hint);
        if (sectorIndex < 0) return std::nullopt;

        const Sector& sector = level.sectors[sectorIndex];

        const int floorIndex = FindFloorAtHeight(sector, point, transform.position.y);
        if (floorIndex < 0) return std::nullopt;

        return SurfaceHeightAt(sector, sector.floors[floorIndex].floor, point);
    }

    bool SnapToFloor(Level& level, ComponentTransform& transform) {
        const std::optional<float> height = SnapFloorHeight(level, transform);
        if (!height.has_value()) return false;
        const float floorHeight = *height;

        transform.SetPosition({transform.position.x, floorHeight, transform.position.z});
        transform.isDirty = true;
        transform.UpdateObjectSectorAndFloor(level.sectors);

        return true;
    }

    Vector2 SectorCentre(const std::vector<Sector>& sectors, const int sectorIndex) {
        const Sector& sector = sectors[sectorIndex];

        const auto TriangleCentre = [](const Triangle& t) {
            return Vector2{(t.a.x + t.b.x + t.c.x) / 3.0f, (t.a.y + t.b.y + t.c.y) / 3.0f};
        };
        const auto TriangleArea = [](const Triangle& t) {
            return std::abs((t.b.x - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (t.b.y - t.a.y)) * 0.5f;
        };

        // Area-weighted over the hole-aware triangles.
        double totalArea = 0.0, x = 0.0, z = 0.0;
        const Triangle* largest = nullptr;
        float largestArea = 0.0f;

        for (const Triangle& triangle : sector.triangles) {
            const float area = TriangleArea(triangle);
            const Vector2 centre = TriangleCentre(triangle);
            totalArea += area;
            x += area * centre.x;
            z += area * centre.y;
            if (largest == nullptr || area > largestArea) { largest = &triangle; largestArea = area; }
        }

        if (totalArea <= 0.0) {
            if (sector.vertices.empty()) return {0.0f, 0.0f};
            Vector2 sum = {0.0f, 0.0f};
            for (const Vector2& vertex : sector.vertices) sum = {sum.x + vertex.x, sum.y + vertex.y};
            const auto count = static_cast<float>(sector.vertices.size());
            return {sum.x / count, sum.y / count};
        }

        const Vector2 centroid = {static_cast<float>(x / totalArea), static_cast<float>(z / totalArea)};

        // An L, a ring or a sector with a hole can have its centroid outside
        // itself: then its largest triangle's centre, which is always inside.
        if (FindSectorContainingPoint(sectors, centroid, sectorIndex) == sectorIndex) return centroid;
        return TriangleCentre(*largest);
    }

    bool CentreInSector(Level& level, ComponentTransform& transform) {
        const Vector2 point = {transform.position.x, transform.position.z};
        const int hint = transform.sectorIndex >= 0 && transform.sectorIndex < static_cast<int>(level.sectors.size())
            ? transform.sectorIndex
            : -1;

        const int sectorIndex = FindSectorContainingPoint(level.sectors, point, hint);
        if (sectorIndex < 0) return false;

        const Sector& sector = level.sectors[sectorIndex];
        const Vector2 centre = SectorCentre(level.sectors, sectorIndex);

        // Same height above the floor it is in, so a sloped floor doesn't
        // swallow it or leave it hanging.
        float height = transform.position.y;
        const int floorIndex = FindFloorAtHeight(sector, point, transform.position.y);
        if (floorIndex >= 0) {
            const SectorSurface& floor = sector.floors[floorIndex].floor;
            height += SurfaceHeightAt(sector, floor, centre) - SurfaceHeightAt(sector, floor, point);
        }

        transform.SetPosition({centre.x, height, centre.y});
        transform.isDirty = true;
        transform.UpdateObjectSectorAndFloor(level.sectors);

        return true;
    }

    float EntityTopAboveFeet(const Level& level, const ComponentTransform& transform) {
        bool found = false;
        float top = 0.0f;

        const auto Consider = [&](const float height) {
            top = found ? std::max(top, height) : height;
            found = true;
        };

        // Sprites stand on their offset point.
        for (const ComponentSprite* sprite : level.sprites.GetAll(transform.ownerID)) {
            if (!sprite->isActive) continue;
            Consider(transform.LocalToWorld(sprite->offset).y - transform.position.y + SpriteWorldSize(*sprite, transform).y);
        }

        for (const ComponentCollider* collider : level.colliders.GetAll(transform.ownerID)) {
            if (!collider->isActive || collider->isTrigger) continue;
            Consider(collider->Base(transform).y - transform.position.y + collider->Height(transform));
        }

        return found ? top : EntityBoxSize(level, transform).y;
    }

    Vector2 SpriteWorldSize(const ComponentSprite& sprite, const ComponentTransform& transform) {
        // The first slot set, as a one-sided sprite only has slot 0.
        const std::string* texture = nullptr;
        for (const std::string& name : sprite.textureFileNames)
            if (!name.empty()) { texture = &name; break; }

        static const std::string none;
        const Vector2 tile = TextureTiling::GetTileSizeCached(texture != nullptr ? *texture : none);
        return {tile.x * std::abs(transform.scale.x), tile.y * std::abs(transform.scale.y)};
    }

    Vector3 EntityBoxSize(const Level& level, const ComponentTransform& transform) {
        bool foundSprite = false;
        Vector2 sprite = {0.0f, 0.0f};

        for (const ComponentSprite* component : level.sprites.GetAll(transform.ownerID)) {
            if (!component->isActive) continue;
            const Vector2 size = SpriteWorldSize(*component, transform);
            // Up to the sprite's top: one raised by its offset reaches higher.
            const float top = transform.LocalToWorld(component->offset).y - transform.position.y + size.y;
            sprite = {std::max(sprite.x, size.x), std::max(sprite.y, top)};
            foundSprite = true;
        }

        if (foundSprite) return {sprite.x, sprite.y, sprite.x};

        const Vector3 scale = {std::abs(transform.scale.x), std::abs(transform.scale.y), std::abs(transform.scale.z)};

        for (const ComponentModel* model : level.models.GetAll(transform.ownerID))
            if (!model->fileName.empty()) return scale * MODEL_BASE_SIZE;

        return scale * BARE_ENTITY_SIZE;
    }

    Vector3 EntityRayBoxSize(const Level& level, const ComponentTransform& transform) {
        Vector3 box = EntityBoxSize(level, transform);
        float width = 0.0f;
        bool foundSprite = false;

        for (const ComponentInstanceID id : level.sprites.InstancesOf(transform.ownerID)) {
            const ComponentSprite* sprite = level.sprites.GetInstance(id);
            if (sprite == nullptr || !sprite->isActive) continue;
            foundSprite = true;

            // The view that reaches furthest.
            bool foundTexture = false;
            for (const std::string& texture : sprite->textureFileNames) {
                if (texture.empty()) continue;
                foundTexture = true;
                width = std::max(width, TextureTiling::GetTileSizeCached(texture).x * std::abs(transform.scale.x) *
                                            TextureTiling::VisibleReachCached(texture) * 2.0f);
            }
            if (!foundTexture) width = std::max(width, SpriteWorldSize(*sprite, transform).x);
        }

        if (foundSprite) box.x = box.z = width;
        return box;
    }

    bool ApplyHeightMode(Level& level, ComponentTransform& transform) {
        if (transform.heightMode == HeightMode::FREE) return false;
        if (level.rigidbodies.Get(transform.ownerID) != nullptr) return false;

        const Vector2 point = {transform.position.x, transform.position.z};
        const int hint = transform.sectorIndex >= 0 && transform.sectorIndex < static_cast<int>(level.sectors.size())
            ? transform.sectorIndex
            : -1;

        const int sectorIndex = FindSectorContainingPoint(level.sectors, point, hint);
        if (sectorIndex < 0) return false;

        const Sector& sector = level.sectors[sectorIndex];

        const int floorIndex = FindFloorAtHeight(sector, point, transform.position.y);
        if (floorIndex < 0) return false;

        const SectorFloor& floor = sector.floors[floorIndex];

        const float height = transform.heightMode == HeightMode::FLOOR
            ? SurfaceHeightAt(sector, floor.floor, point)
            : SurfaceHeightAt(sector, floor.ceiling, point) - EntityTopAboveFeet(level, transform);

        if (std::abs(height - transform.position.y) <= 1e-4f) return false;

        transform.SetPosition({transform.position.x, height, transform.position.z});
        transform.isDirty = true;

        return true;
    }

    bool ApplyHeightModes(Level& level) {
        bool moved = false;
        for (ComponentTransform& transform : level.transforms.components)
            if (ApplyHeightMode(level, transform)) moved = true;
        return moved;
    }

    bool FloorSnapOn(const Level& level, const ID entityID) {
        return !level.floorSnapOff.contains(entityID);
    }

    bool FloorSnapApplies(const Level& level, const ComponentTransform& transform) {
        return transform.heightMode == HeightMode::FREE && FloorSnapOn(level, transform.ownerID);
    }

    bool ApplyEditorFloorSnaps(Level& level) {
        bool moved = false;

        for (ComponentTransform& transform : level.transforms.components) {
            if (!FloorSnapApplies(level, transform)) continue;

            // Only what is off its floor, so the rest aren't marked dirty
            // every frame.
            const std::optional<float> height = SnapFloorHeight(level, transform);
            if (!height.has_value() || std::abs(*height - transform.position.y) <= 1e-4f) continue;

            SnapToFloor(level, transform);
            moved = true;
        }

        return moved;
    }

    int FindSectorContainingPoint(const std::vector<Sector> &sectors, const Vector2 position, const int hintSector)
    {
        // Fast path: still in the same sector (overwhelmingly common)
        if (hintSector >= 0 && hintSector < static_cast<int>(sectors.size())) {
            if (Geometry::IsPointInSector(sectors[hintSector], position)) return hintSector;

            // Check neighbours before doing a full scan. This is also
            // what catches the hint sector having been left through a
            // hole: the sector nested inside it is one of its neighbours
            // (the wall between them puts a sector on each side), so it
            // gets tried here without any nesting-specific logic.
            for (const Sector* nb : sectors[hintSector].neighbors) {
                if (nb == nullptr) continue;
                const int ni = static_cast<int>(nb - sectors.data());
                if (Geometry::IsPointInSector(sectors[ni], position)) return ni;
            }
        }

        // Full scan fallback — only hits when entity moves far in one frame.
        // Smallest-area-wins remains a useful tie-break for malformed or
        // transiently-overlapping geometry, but well-formed nested sectors
        // no longer need it to disambiguate: the hole-aware test above
        // already excludes a parent from claiming a point that's really
        // inside one of its children.
        int bestSector = -1;
        float bestArea = std::numeric_limits<float>::max();

        for (int i = 0; i < static_cast<int>(sectors.size()); ++i) {
            if (!Geometry::IsPointInSector(sectors[i], position)) continue;
            const float area = sectors[i].boundsValid ? sectors[i].area : Geometry::PolygonAreaAbs(sectors[i].vertices);
            if (area < bestArea) {
                bestArea = area;
                bestSector = i;
            }
        }

        return bestSector;
    }

    void AssignWallsToSectors(Level& level) {
        for (Sector& sector : level.sectors) sector.walls.clear();

        RebuildSectorIDLookup(level);

        for (Wall& wall : level.walls) {
            Sector* frontSector = GetSectorByID(level, wall.frontSector);
            Sector* backSector = GetSectorByID(level, wall.backSector);

            if (frontSector != nullptr) frontSector->walls.push_back(&wall);

            if (backSector != nullptr && backSector != frontSector) backSector->walls.push_back(&wall);
        }
    }

    namespace {
        // Whether segments a-b and c-d share any point, touching included.
        bool SegmentsTouch(const Vector2& a, const Vector2& b, const Vector2& c, const Vector2& d) {
            const auto orient = [](const Vector2& p, const Vector2& q, const Vector2& r) {
                return Vector2Math::Cross(q - p, r - p);
            };

            const auto onSegment = [](const Vector2& p, const Vector2& q, const Vector2& r) {
                return std::min(p.x, q.x) <= r.x && r.x <= std::max(p.x, q.x) &&
                       std::min(p.y, q.y) <= r.y && r.y <= std::max(p.y, q.y);
            };

            const float o1 = orient(a, b, c);
            const float o2 = orient(a, b, d);
            const float o3 = orient(c, d, a);
            const float o4 = orient(c, d, b);

            if (((o1 > 0.0f && o2 < 0.0f) || (o1 < 0.0f && o2 > 0.0f)) &&
                ((o3 > 0.0f && o4 < 0.0f) || (o3 < 0.0f && o4 > 0.0f))) return true;

            return (o1 == 0.0f && onSegment(a, b, c)) || (o2 == 0.0f && onSegment(a, b, d)) ||
                   (o3 == 0.0f && onSegment(c, d, a)) || (o4 == 0.0f && onSegment(c, d, b));
        }

        bool SegmentTouchesLoop(const Vector2& a, const Vector2& b, const std::vector<Vector2>& loop) {
            for (size_t i = 0; i < loop.size(); ++i)
                if (SegmentsTouch(a, b, loop[i], loop[(i + 1) % loop.size()])) return true;

            return false;
        }

        bool LinedefTouchesSector(const Linedef& linedef, const Sector& sector) {
            if (sector.vertices.size() < 3) return false;

            if (Geometry::IsPointInPolygon(sector.vertices, sector.innerLoops, linedef.start) ||
                Geometry::IsPointInPolygon(sector.vertices, sector.innerLoops, linedef.end)) return true;

            // Both ends outside (or in holes): it only touches the area by
            // crossing or lying on one of the boundaries.
            if (SegmentTouchesLoop(linedef.start, linedef.end, sector.vertices)) return true;

            for (const std::vector<Vector2>& innerLoop : sector.innerLoops)
                if (SegmentTouchesLoop(linedef.start, linedef.end, innerLoop)) return true;

            return false;
        }
    }

    void AssignLinedefsToSectors(Level& level) {
        for (Sector& sector : level.sectors) {
            sector.linedefs.clear();

            for (Linedef& linedef : level.linedefs)
                if (LinedefTouchesSector(linedef, sector)) sector.linedefs.push_back(&linedef);
        }
    }

    void AssignNeighborsToSectors(Level& level) {
        for (Sector& sector : level.sectors) sector.neighbors.clear();

        RebuildSectorIDLookup(level);

        for (Sector& sector : level.sectors) {
            for (Wall* wall : sector.walls) {
                if (wall == nullptr) continue;

                ID neighborSectorID = INVALID_ID;

                if (wall->frontSector == sector.id) neighborSectorID = wall->backSector;
                else if (wall->backSector == sector.id) neighborSectorID = wall->frontSector;
                else continue;


                // ID is unsigned (uint32_t), so "neighborSectorID < 0" could never be
                // true - a boundary wall (no sector on the other side) was only ever
                // being filtered out downstream, by GetSectorByID() returning nullptr
                // for INVALID_ID. Comparing against the sentinel directly makes the
                // intent explicit instead of relying on that as the sole backstop.
                if (neighborSectorID == INVALID_ID || neighborSectorID == sector.id) continue;

                Sector* neighbor = GetSectorByID(level, neighborSectorID);

                if (neighbor == nullptr) continue;

                if (std::ranges::find(sector.neighbors, neighbor) == sector.neighbors.end())
                    sector.neighbors.push_back(neighbor);
            }
        }
    }

    void RebuildSectorIDLookup(Level &level) {
        level.sectorIDToIndex.clear();

        for (int i = 0; i < static_cast<int>(level.sectors.size()); ++i)
            level.sectorIDToIndex[level.sectors[i].id] = i;
    }

    void RebuildWallIDLookup(Level &level) {
        level.wallIDToIndex.clear();

        for (int i = 0; i < static_cast<int>(level.walls.size()); ++i)
            level.wallIDToIndex[level.walls[i].id] = i;
    }

    void RebuildLinedefIDLookup(Level &level) {
        level.linedefIDToIndex.clear();

        for (int i = 0; i < static_cast<int>(level.linedefs.size()); ++i)
            level.linedefIDToIndex[level.linedefs[i].id] = i;
    }

    void RebuildLevelLookups(Level &level) {
        RebuildSectorIDLookup(level);
        RebuildWallIDLookup(level);
        RebuildLinedefIDLookup(level);
    }

    Sector* GetSectorByID(Level &level, const ID sectorID) {
        const auto it = level.sectorIDToIndex.find(sectorID);

        if (it == level.sectorIDToIndex.end()) return nullptr;

        const int index = it->second;

        if (index < 0 || index >= static_cast<int>(level.sectors.size())) return nullptr;

        return &level.sectors[index];
    }

    const Sector* GetSectorByID(const Level &level, const ID sectorID) {
        const auto it = level.sectorIDToIndex.find(sectorID);

        if (it == level.sectorIDToIndex.end()) return nullptr;

        const int index = it->second;

        if (index < 0 || index >= static_cast<int>(level.sectors.size())) return nullptr;

        return &level.sectors[index];
    }

    Wall* GetWallByID(Level &level, const ID wallID) {
        const auto it = level.wallIDToIndex.find(wallID);

        if (it == level.wallIDToIndex.end()) return nullptr;

        const int index = it->second;

        if (index < 0 || index >= static_cast<int>(level.walls.size())) return nullptr;

        return &level.walls[index];
    }

    const Wall* GetWallByID(const Level &level, const ID wallID) {
        const auto it = level.wallIDToIndex.find(wallID);

        if (it == level.wallIDToIndex.end()) return nullptr;

        const int index = it->second;

        if (index < 0 || index >= static_cast<int>(level.walls.size())) return nullptr;

        return &level.walls[index];
    }

    void RebuildSectorRuntimeLinks(Level& level) {
        for (Sector& sector : level.sectors) sector.RecalculateBounds();
        RebuildLevelLookups(level);
        AssignWallsToSectors(level);
        AssignNeighborsToSectors(level);
        level.RebuildSectorChildren();
    }

    void BuildPvs(Level& level) {
        //todo TILKYTODO
    }

    namespace {
        // Floor/ceiling gaps thinner than this are closed - same threshold
        // as MIN_WALL_HEIGHT in WallPieces.
        constexpr float MIN_OPENING_HEIGHT = 0.0001f;

        // Clip-space w below this is at or behind the camera.
        constexpr float MIN_CLIP_W = 0.0001f;

        // An eye this close to a portal (map units) sees through it at any
        // angle - edge-on, its projection would shrink to a line.
        constexpr float EYE_PORTAL_DISTANCE = 0.5f;

        // A 4-point start, one point added per clip: 4 opening clips + near.
        constexpr int MAX_POLYGON_POINTS = 12;

        // Screen pixels [minX, maxX) x [minY, maxY).
        struct PixelRect {
            int minX = 0;
            int minY = 0;
            int maxX = 0;
            int maxY = 0;

            [[nodiscard]] bool Empty() const { return minX >= maxX || minY >= maxY; }

            bool operator==(const PixelRect&) const = default;
        };

        PixelRect Intersect(const PixelRect& a, const PixelRect& b) {
            return {std::max(a.minX, b.minX), std::max(a.minY, b.minY), std::min(a.maxX, b.maxX), std::min(a.maxY, b.maxY)};
        }

        PixelRect Union(const PixelRect& a, const PixelRect& b) {
            if (a.Empty()) return b;
            if (b.Empty()) return a;
            return {std::min(a.minX, b.minX), std::min(a.minY, b.minY), std::max(a.maxX, b.maxX), std::max(a.maxY, b.maxY)};
        }

        // A point on a wall: t runs 0 at the start to 1 at the end, y is height.
        struct WallPoint {
            float t = 0.0f;
            float y = 0.0f;
        };

        struct ClipPoint {
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            float w = 0.0f;
        };

        WallPoint Lerp(const WallPoint& a, const WallPoint& b, const float s) {
            return {a.t + (b.t - a.t) * s, a.y + (b.y - a.y) * s};
        }

        ClipPoint Lerp(const ClipPoint& a, const ClipPoint& b, const float s) {
            return {a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s, a.z + (b.z - a.z) * s, a.w + (b.w - a.w) * s};
        }

        // Sutherland-Hodgman against one half-plane: keeps points where
        // distance(point) >= 0. Returns the new point count.
        template <typename Point, typename Distance>
        int ClipPolygon(std::array<Point, MAX_POLYGON_POINTS>& polygon, const int count, Distance distance) {
            std::array<Point, MAX_POLYGON_POINTS> clipped = {};
            int clippedCount = 0;

            for (int i = 0; i < count; ++i) {
                const Point& a = polygon[i];
                const Point& b = polygon[(i + 1) % count];
                const float da = distance(a);
                const float db = distance(b);

                if (da >= 0.0f) clipped[clippedCount++] = a;
                if ((da >= 0.0f) != (db >= 0.0f)) clipped[clippedCount++] = Lerp(a, b, da / (da - db));
            }

            polygon = clipped;
            return clippedCount;
        }

        // A floor or ceiling along the wall - slopes are planes, so it is
        // linear in t.
        struct HeightLine {
            float start = 0.0f;
            float end = 0.0f;

            [[nodiscard]] float At(const float t) const { return start + (end - start) * t; }
        };

        // How far a see-through floor or ceiling leaves the opening open:
        // such a surface hides nothing behind it (a sky ceiling, a pillar's
        // invisible top), so it can't close the opening.
        constexpr float OPEN_HEIGHT = 100000.0f;

        // `openHeight` is where the line sits when the surface is see-through:
        // -OPEN_HEIGHT for a floor, +OPEN_HEIGHT for a ceiling.
        HeightLine SurfaceLine(const SectorSurface& surface, const WallPieces::SectorBounds& bounds, const Wall& wall, const float openHeight) {
            if (surface.texture.ShownColor().w < 1.0f) return {openHeight, openHeight};

            return {
                WallPieces::GetSurfaceHeight(surface, bounds, wall.start),
                WallPieces::GetSurfaceHeight(surface, bounds, wall.end)
            };
        }

        float SegmentDistanceSq(const Vector2& point, const Vector2& a, const Vector2& b) {
            const float abx = b.x - a.x;
            const float aby = b.y - a.y;
            const float lengthSq = abx * abx + aby * aby;

            float t = 0.0f;
            if (lengthSq > 0.0f) t = std::clamp(((point.x - a.x) * abx + (point.y - a.y) * aby) / lengthSq, 0.0f, 1.0f);

            const float dx = point.x - (a.x + abx * t);
            const float dy = point.y - (a.y + aby * t);
            return dx * dx + dy * dy;
        }

        // The eye is the point the projection sends to x = y = w = 0. Fails
        // for an orthographic projection, which has no eye point.
        bool FindEye(const Matrix4& m, float eye[3]) {
            constexpr int ROWS[3] = {0, 1, 3};
            float a[3][3];
            float c[3];

            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) a[i][j] = m.m[ROWS[i]][j];
                c[i] = -m.m[ROWS[i]][3];
            }

            const auto determinant = [](const float k[3][3]) {
                return k[0][0] * (k[1][1] * k[2][2] - k[1][2] * k[2][1]) -
                       k[0][1] * (k[1][0] * k[2][2] - k[1][2] * k[2][0]) +
                       k[0][2] * (k[1][0] * k[2][1] - k[1][1] * k[2][0]);
            };

            const float det = determinant(a);
            if (std::abs(det) < 1e-12f) return false;

            // Cramer's rule.
            for (int column = 0; column < 3; ++column) {
                float replaced[3][3];
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) replaced[i][j] = j == column ? c[i] : a[i][j];
                eye[column] = determinant(replaced) / det;
            }

            return true;
        }

        struct VisibilityView {
            const Matrix4& viewProjection;
            float screenWidth;
            float screenHeight;
            bool hasEye;
            float eye[3];
        };

        // The part of `wall` open between floor layer `here` of one sector and
        // `there` of the other: above both floors and below both ceilings.
        // Returns its point count and height span, 0 when it is closed. What
        // the camera sees through and what lights shine through are both this.
        int OpeningPolygon(
            const Wall& wall,
            const SectorFloor& here,
            const WallPieces::SectorBounds& hereBounds,
            const SectorFloor& there,
            const WallPieces::SectorBounds& thereBounds,
            std::array<WallPoint, MAX_POLYGON_POINTS>& opening,
            float& openingLow,
            float& openingHigh
        ) {
            const HeightLine floors[2] = {
                SurfaceLine(here.floor, hereBounds, wall, -OPEN_HEIGHT),
                SurfaceLine(there.floor, thereBounds, wall, -OPEN_HEIGHT)
            };
            const HeightLine ceilings[2] = {
                SurfaceLine(here.ceiling, hereBounds, wall, OPEN_HEIGHT),
                SurfaceLine(there.ceiling, thereBounds, wall, OPEN_HEIGHT)
            };

            const float low = std::min({floors[0].start, floors[0].end, floors[1].start, floors[1].end});
            const float high = std::max({ceilings[0].start, ceilings[0].end, ceilings[1].start, ceilings[1].end});
            if (high - low <= MIN_OPENING_HEIGHT) return 0;

            // Every line is linear along the wall, so this is a convex polygon.
            opening[0] = {0.0f, low};
            opening[1] = {1.0f, low};
            opening[2] = {1.0f, high};
            opening[3] = {0.0f, high};
            int count = 4;

            for (const HeightLine& line : floors)
                count = ClipPolygon(opening, count, [&](const WallPoint& p) { return p.y - line.At(p.t); });
            for (const HeightLine& line : ceilings)
                count = ClipPolygon(opening, count, [&](const WallPoint& p) { return line.At(p.t) - p.y; });

            if (count < 3) return 0;

            float area = 0.0f;
            openingLow = opening[0].y;
            openingHigh = opening[0].y;

            for (int i = 0; i < count; ++i) {
                const WallPoint& a = opening[i];
                const WallPoint& b = opening[(i + 1) % count];
                area += a.t * b.y - b.t * a.y;
                openingLow = std::min(openingLow, a.y);
                openingHigh = std::max(openingHigh, a.y);
            }

            return std::abs(area) * 0.5f <= MIN_OPENING_HEIGHT ? 0 : count;
        }

        // The pixels of `rect` that see through `wall` from `sector` into
        // `other`: the part where both sectors are open, projected to the
        // screen. Empty when the opening is closed or out of view.
        PixelRect PortalRect(
            const Wall& wall,
            const Sector& sector,
            const WallPieces::SectorBounds& sectorBounds,
            const Sector& other,
            const WallPieces::SectorBounds& otherBounds,
            const VisibilityView& view,
            const PixelRect& rect
        ) {
            const Matrix4& m = view.viewProjection;

            bool any = false;
            float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;

            for (const SectorFloor& here : sector.floors) {
                for (const SectorFloor& there : other.floors) {
                    std::array<WallPoint, MAX_POLYGON_POINTS> opening = {};
                    float openingLow = 0.0f;
                    float openingHigh = 0.0f;
                    int count = OpeningPolygon(wall, here, sectorBounds, there, otherBounds, opening, openingLow, openingHigh);
                    if (count == 0) continue;

                    if (view.hasEye &&
                        SegmentDistanceSq({view.eye[0], view.eye[2]}, wall.start, wall.end) <= EYE_PORTAL_DISTANCE * EYE_PORTAL_DISTANCE &&
                        view.eye[1] >= openingLow - EYE_PORTAL_DISTANCE &&
                        view.eye[1] <= openingHigh + EYE_PORTAL_DISTANCE) return rect;

                    std::array<ClipPoint, MAX_POLYGON_POINTS> projected = {};
                    for (int i = 0; i < count; ++i) {
                        const float x = wall.start.x + (wall.end.x - wall.start.x) * opening[i].t;
                        const float y = opening[i].y;
                        const float z = wall.start.y + (wall.end.y - wall.start.y) * opening[i].t;

                        projected[i] = {
                            m.m[0][0] * x + m.m[0][1] * y + m.m[0][2] * z + m.m[0][3],
                            m.m[1][0] * x + m.m[1][1] * y + m.m[1][2] * z + m.m[1][3],
                            m.m[2][0] * x + m.m[2][1] * y + m.m[2][2] * z + m.m[2][3],
                            m.m[3][0] * x + m.m[3][1] * y + m.m[3][2] * z + m.m[3][3]
                        };
                    }

                    count = ClipPolygon(projected, count, [](const ClipPoint& p) { return p.w - MIN_CLIP_W; });

                    for (int i = 0; i < count; ++i) {
                        const float px = (projected[i].x / projected[i].w + 1.0f) * 0.5f * view.screenWidth;
                        const float py = (1.0f - projected[i].y / projected[i].w) * 0.5f * view.screenHeight;

                        if (!any) {
                            minX = maxX = px;
                            minY = maxY = py;
                            any = true;
                            continue;
                        }

                        minX = std::min(minX, px);
                        maxX = std::max(maxX, px);
                        minY = std::min(minY, py);
                        maxY = std::max(maxY, py);
                    }
                }
            }

            if (!any) return {};

            // Clamped before the int cast: points near the eye project far
            // off screen. One pixel of padding keeps the rounding conservative.
            const auto toPixel = [](const float value, const float limit) {
                return static_cast<int>(std::clamp(value, -2.0f, limit + 2.0f));
            };

            const PixelRect projectedRect = {
                toPixel(std::floor(minX), view.screenWidth) - 1,
                toPixel(std::floor(minY), view.screenHeight) - 1,
                toPixel(std::ceil(maxX), view.screenWidth) + 1,
                toPixel(std::ceil(maxY), view.screenHeight) + 1
            };

            return Intersect(projectedRect, rect);
        }

        // Kept between calls, so a per-frame call doesn't allocate.
        struct VisibilityScratch {
            std::vector<PixelRect> seen;
            std::vector<uint8_t> reached;
            std::vector<WallPieces::SectorBounds> bounds;
            std::vector<uint8_t> boundsReady;
            std::vector<uint8_t> queued;
            std::vector<int> queue;
        };

        thread_local VisibilityScratch visibilityScratch;
    }

    // ========================================================================
    // What a light reaches
    // ========================================================================

    void BuildSectorPortals(const Level& level, SectorPortals& out) {
        const size_t sectorCount = level.sectors.size();

        out.portals.clear();
        out.first.assign(sectorCount + 1, 0);

        // Its own lookup: Level::sectorIDToIndex can lag behind an edit.
        std::unordered_map<ID, int> indexOf;
        indexOf.reserve(sectorCount);
        for (int i = 0; i < static_cast<int>(sectorCount); ++i) indexOf[level.sectors[i].id] = i;

        const auto forEachPortal = [&](const auto& visit) {
            for (int wallIndex = 0; wallIndex < static_cast<int>(level.walls.size()); ++wallIndex) {
                const Wall& wall = level.walls[wallIndex];
                if (!wall.IsPortal()) continue;

                const auto front = indexOf.find(wall.frontSector);
                const auto back = indexOf.find(wall.backSector);
                if (front == indexOf.end() || back == indexOf.end() || front == back) continue;

                visit(wallIndex, front->second, back->second);
            }
        };

        forEachPortal([&](int, const int front, const int back) {
            ++out.first[front + 1];
            ++out.first[back + 1];
        });
        for (size_t i = 0; i < sectorCount; ++i) out.first[i + 1] += out.first[i];

        out.portals.resize(static_cast<size_t>(out.first[sectorCount]));
        std::vector<int> next(out.first.begin(), out.first.end() - 1);

        forEachPortal([&](const int wallIndex, const int front, const int back) {
            out.portals[next[front]++] = {wallIndex, back};
            out.portals[next[back]++] = {wallIndex, front};
        });
    }

    // Whether a cone from `apex` touches the part of `wall` between two heights
    // that is within `range`. Looks at the balls round a grid of patches of it,
    // so it can say yes when just outside but never no when touching.
    static bool ConeTouches(const ReachCone& cone, const Wall& wall, const float low, const float high, const Vector3& apex, const float range) {
        const Vector2 along = {wall.end.x - wall.start.x, wall.end.y - wall.start.y};
        const float length = std::sqrt(along.x * along.x + along.y * along.y);
        if (length <= 0.0f) return false;

        const float centre = ((apex.x - wall.start.x) * along.x + (apex.z - wall.start.y) * along.y) / length;
        const float from = std::clamp(centre - range, 0.0f, length);
        const float to = std::clamp(centre + range, 0.0f, length);
        const float bottom = std::max(low, apex.y - range);
        const float top = std::min(high, apex.y + range);
        if (top < bottom) return false;

        // Patches no bigger than about half the distance to the wall.
        constexpr int MAX_PATCHES = 16;
        const float patch = std::max(std::sqrt(SegmentDistanceSq({apex.x, apex.z}, wall.start, wall.end)) * 0.5f, 4.0f);
        const int columns = std::clamp(static_cast<int>(std::ceil((to - from) / patch)), 1, MAX_PATCHES);
        const int rows = std::clamp(static_cast<int>(std::ceil((top - bottom) / patch)), 1, MAX_PATCHES);
        const float width = (to - from) / static_cast<float>(columns);
        const float height = (top - bottom) / static_cast<float>(rows);
        const float radius = std::sqrt(width * width + height * height) * 0.5f;

        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                const float t = (from + width * (static_cast<float>(column) + 0.5f)) / length;
                const Vector3 toPatch = {
                    wall.start.x + along.x * t - apex.x,
                    bottom + height * (static_cast<float>(row) + 0.5f) - apex.y,
                    wall.start.y + along.y * t - apex.z
                };
                const float distance = std::sqrt(toPatch.x * toPatch.x + toPatch.y * toPatch.y + toPatch.z * toPatch.z);
                if (distance <= radius) return true;

                const float facing = (toPatch.x * cone.direction.x + toPatch.y * cone.direction.y + toPatch.z * cone.direction.z) / distance;
                const float angle = std::acos(std::clamp(facing, -1.0f, 1.0f));
                if (angle - std::asin(radius / distance) <= cone.halfAngle) return true;
            }
        }

        return false;
    }

    void GetFloorsInReach(
        const Level& level,
        const SectorPortals& portals,
        const int startSector,
        const Vector3& position,
        const float range,
        const ReachCone* cone,
        std::vector<FloorLayerRef>& reached,
        std::vector<int>& tested
    ) {
        reached.clear();
        tested.clear();

        const int sectorCount = static_cast<int>(level.sectors.size());
        if (startSector < 0 || startSector >= sectorCount || portals.first.size() != level.sectors.size() + 1) return;

        const Vector2 point = {position.x, position.z};
        const int startFloor = FindFloorAtHeight(level.sectors[startSector], point, position.y);
        if (startFloor < 0) return;

        struct Scratch {
            std::unordered_map<int, WallPieces::SectorBounds> bounds; // of the tested sectors
            std::unordered_set<std::uint64_t> seen;                   // floor layers in `reached`
        };
        thread_local Scratch scratch;
        scratch.bounds.clear();
        scratch.seen.clear();

        // Also notes the sector as tested.
        const auto boundsOf = [&](const int index) -> const WallPieces::SectorBounds& {
            const auto [it, added] = scratch.bounds.try_emplace(index);
            if (added) {
                it->second = WallPieces::ComputeSectorBounds(level.sectors[index]);
                tested.push_back(index);
            }
            return it->second;
        };

        const auto reach = [&](const int sector, const int floor) {
            const std::uint64_t key = static_cast<std::uint64_t>(static_cast<std::uint32_t>(sector)) << 32 | static_cast<std::uint32_t>(floor);
            if (scratch.seen.insert(key).second) reached.push_back({sector, floor});
        };

        const auto isReached = [&](const int sector, const int floor) {
            return scratch.seen.contains(static_cast<std::uint64_t>(static_cast<std::uint32_t>(sector)) << 32 | static_cast<std::uint32_t>(floor));
        };

        reach(startSector, startFloor);

        // `reached` is the queue too: it only grows.
        for (size_t next = 0; next < reached.size(); ++next) {
            const auto [index, floorIndex] = reached[next];
            const Sector& sector = level.sectors[index];
            const WallPieces::SectorBounds bounds = boundsOf(index); // a copy: testing others can move it

            const SectorFloor& here = sector.floors[floorIndex];

            // Straight through a see-through ceiling and floor of one sector.
            for (int other = 0; other < static_cast<int>(sector.floors.size()); ++other) {
                if (other == floorIndex) continue;
                const SectorFloor& there = sector.floors[other];
                const bool above = there.floor.height >= here.ceiling.height;
                const SectorSurface& lower = above ? here.ceiling : there.ceiling;
                const SectorSurface& upper = above ? there.floor : here.floor;
                if (lower.texture.ShownColor().w < 1.0f && upper.texture.ShownColor().w < 1.0f) reach(index, other);
            }

            for (int i = portals.first[index]; i < portals.first[index + 1]; ++i) {
                const SectorPortals::Portal& portal = portals.portals[i];
                const Wall& wall = level.walls[portal.wall];

                const float flatDistanceSq = SegmentDistanceSq(point, wall.start, wall.end);
                if (flatDistanceSq >= range * range) continue;

                const Sector& neighbour = level.sectors[portal.sector];
                const WallPieces::SectorBounds& neighbourBounds = boundsOf(portal.sector);

                for (int other = 0; other < static_cast<int>(neighbour.floors.size()); ++other) {
                    if (isReached(portal.sector, other)) continue;

                    std::array<WallPoint, MAX_POLYGON_POINTS> opening = {};
                    float low = 0.0f;
                    float high = 0.0f;
                    if (OpeningPolygon(wall, here, bounds, neighbour.floors[other], neighbourBounds, opening, low, high) == 0) continue;

                    const float rise = std::max({low - position.y, position.y - high, 0.0f});
                    if (flatDistanceSq + rise * rise >= range * range) continue;

                    if (cone != nullptr && !ConeTouches(*cone, wall, low, high, position, range)) continue;

                    reach(portal.sector, other);
                }
            }
        }
    }

    void GetVisibleSectors(
        const Level& level,
        const int cameraSectorIndex,
        const Matrix4& viewProjection,
        const float screenWidth,
        const float screenHeight,
        std::vector<const Sector*>& out
    ) {
        out.clear();

        const int sectorCount = static_cast<int>(level.sectors.size());

        if (cameraSectorIndex < 0 || cameraSectorIndex >= sectorCount || !(screenWidth >= 1.0f) || !(screenHeight >= 1.0f)) {
            for (const Sector& sector : level.sectors) out.push_back(&sector);
            return;
        }

        VisibilityScratch& scratch = visibilityScratch;
        scratch.seen.assign(sectorCount, {});
        scratch.reached.assign(sectorCount, 0);
        scratch.bounds.resize(sectorCount);
        scratch.boundsReady.assign(sectorCount, 0);
        scratch.queued.assign(sectorCount, 0);
        scratch.queue.clear();

        const auto boundsOf = [&](const int index) -> const WallPieces::SectorBounds& {
            if (!scratch.boundsReady[index]) {
                scratch.bounds[index] = WallPieces::ComputeSectorBounds(level.sectors[index]);
                scratch.boundsReady[index] = 1;
            }
            return scratch.bounds[index];
        };

        VisibilityView view{viewProjection, screenWidth, screenHeight, false, {}};
        view.hasEye = FindEye(viewProjection, view.eye);

        const PixelRect screen = {
            0,
            0,
            static_cast<int>(std::ceil(screenWidth)),
            static_cast<int>(std::ceil(screenHeight))
        };

        scratch.reached[cameraSectorIndex] = 1;
        scratch.seen[cameraSectorIndex] = screen;
        scratch.queued[cameraSectorIndex] = 1;
        scratch.queue.push_back(cameraSectorIndex);

        // Breadth first, and a sector is queued at most once at a time: a
        // view reaching it while it waits just grows its rectangle, so it is
        // flooded once with everything that sees into it. One reached again
        // after its flood goes back in the queue only if its rectangle grew -
        // then with the whole grown rectangle, so whatever the new view shows
        // is covered. Rectangles only grow in whole pixels, so this ends.
        for (size_t next = 0; next < scratch.queue.size(); ++next) {
            const int index = scratch.queue[next];
            scratch.queued[index] = 0;

            const PixelRect rect = scratch.seen[index];
            const Sector& sector = level.sectors[index];

            for (const Wall* wall : sector.walls) {
                if (wall == nullptr || !wall->IsPortal()) continue;

                const ID otherID = wall->frontSector == sector.id ? wall->backSector : wall->frontSector;
                const Sector* other = GetSectorByID(level, otherID);
                if (other == nullptr || other == &sector) continue;

                const int otherIndex = static_cast<int>(other - level.sectors.data());

                const PixelRect through = PortalRect(*wall, sector, boundsOf(index), *other, boundsOf(otherIndex), view, rect);
                if (through.Empty()) continue;

                if (scratch.reached[otherIndex]) {
                    const PixelRect grown = Union(scratch.seen[otherIndex], through);
                    if (grown == scratch.seen[otherIndex]) continue;
                    scratch.seen[otherIndex] = grown;
                }
                else {
                    scratch.reached[otherIndex] = 1;
                    scratch.seen[otherIndex] = through;
                }

                if (!scratch.queued[otherIndex]) {
                    scratch.queued[otherIndex] = 1;
                    scratch.queue.push_back(otherIndex);
                }
            }
        }

        for (int index = 0; index < sectorCount; ++index)
            if (scratch.reached[index]) out.push_back(&level.sectors[index]);
    }
}