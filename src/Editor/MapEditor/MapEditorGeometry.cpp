#include "../EditorInternal.hpp"

#include "Headers/Math/Geometry/Geometry.hpp"
#include "Headers/Math/Vector/Vector2Math.hpp" // This includes "SSECompat.hpp"
#include "Headers/Map/LevelManager.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include <spdlog/spdlog.h>

#include <imgui.h>

#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Map/MapTopology.hpp"
#include "Headers/Map/TextureTiling.hpp"
#include "Headers/Map/WallPieces.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Objects/EntityTransfer.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Project/DefaultAssets.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/TagRegistry.hpp"
#include "Headers/Objects/Entity.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Objects/UILayouts.hpp"

#include <cstdio>

namespace fs = std::filesystem;

// This is an internal file for functions related to mathematical calculations about the map,
// plus (after the editor revamp) the Sector Mode chain workflow, the internal
// Dot lifecycle, and Geometry Mode's wall picking/selection/editing.
namespace MapEditorInternal {
    double ZoomGridSize() {
        // The power of two whose on-screen spacing is closest to this many
        // pixels: 32 units at zoom 1, 16 at zoom 2, 64 at zoom 0.5...
        // Depends on editorZoom alone, never on GRID_SIZE.
        constexpr double TARGET_PIXEL_SPACING = 32.0;
        constexpr double MAX_ZOOM_GRID_SIZE = 1.0e30;

        const double zoom = std::max(static_cast<double>(editorZoom), static_cast<double>(MIN_EDITOR_ZOOM));
        const double size = std::exp2(std::round(std::log2(TARGET_PIXEL_SPACING / zoom)));
        if (!std::isfinite(size)) return MAX_ZOOM_GRID_SIZE;
        return std::clamp(size, MIN_GRID_SIZE, MAX_ZOOM_GRID_SIZE);
    }

    double SnapGridSize() {
        return gridScalesWithZoom ? ZoomGridSize() : std::max(GRID_SIZE, MIN_GRID_SIZE);
    }

    float GetActiveGridSize() {
        return static_cast<float>(SnapGridSize());
    }

    bool SamePoint(const Vector2& a, const Vector2& b) {
        return a == b;
    }

    bool WithinRadius(const Vector2& a, const Vector2& b, const float radius) {
        return Vector2Math::DistanceSquared(a, b) < radius * radius;
    }

    Vector2 EntityHalfSize(const Level& level, const ID entityID) {
        const ComponentTransform* transform = level.transforms.Get(entityID);
        if (transform == nullptr) return {entitySquareSize * 0.5f, entitySquareSize * 0.5f};

        // The map shows x across and z down, so those two scale axes.
        return {
            std::max(std::abs(transform->scale.x) * entitySquareSize, MIN_ENTITY_SQUARE_WORLD) * 0.5f,
            std::max(std::abs(transform->scale.z) * entitySquareSize, MIN_ENTITY_SQUARE_WORLD) * 0.5f
        };
    }

    // Entities are drawn as EntityHalfSize rectangles, so that rectangle is
    // what gets picked. Last drawn is on top, so it's asked first.
    Entity* EntityAt(const Vector2& mouseClick) {
        Level& level = LevelManager::CurrentLevel();

        for (auto entity = level.entities.rbegin(); entity != level.entities.rend(); ++entity) {
            // Filtered out in the Entity Mode panel: drawn dimmed, never picked.
            if (!EntityPassesFilter(*entity)) continue;

            // UI entities live in the UI Editor's screen space, not on the map.
            const ComponentTransform* transform = level.transforms.Get(entity->id);
            if (transform == nullptr) continue;

            const Vector2 half = EntityHalfSize(level, entity->id);
            if (std::abs(mouseClick.x - transform->position.x) <= half.x &&
                std::abs(mouseClick.y - transform->position.z) <= half.y) return &*entity;
        }

        return nullptr;
    }

    bool HasLineBetween(const Vector2& a, const Vector2& b) {
        Level& level = LevelManager::CurrentLevel();

        for (const Wall& wall : level.walls) {
            const bool sameDirection = SamePoint(wall.start, a) && SamePoint(wall.end, b);
            const bool oppositeDirection = SamePoint(wall.start, b) && SamePoint(wall.end, a);

            if (sameDirection || oppositeDirection) return true;
        }

        return false;
    }

    std::vector<Vector2> GetSectorVerticesWithoutClosingDuplicate() {
        std::vector<Vector2> result = sectorBeingCreated;

        if (result.size() >= 2 && SamePoint(result.front(), result.back())) result.pop_back();

        return result;
    }

    bool IsSectorClosed(const std::vector<Vector2>& vertices) {
        if (vertices.size() < 3) return false;

        if (sectorBeingCreated.size() >= 4 && SamePoint(sectorBeingCreated.front(), sectorBeingCreated.back()))
            return true;

        for (int i = 0; i < static_cast<int>(vertices.size()); ++i) {
            const Vector2& a = vertices[i];
            const Vector2& b = vertices[(i + 1) % vertices.size()];

            if (!HasLineBetween(a, b)) return false;
        }

        return true;
    }

    // Pushes `point` onto the in-progress chain, rejecting it if it
    // duplicates any vertex already in the chain. Closing-on-the-first-point
    // is intercepted earlier by TrySectorChainClick, so by the time this is
    // called we know `point` isn't a valid closing click.
    void AddSectorSelectionPoint(const Vector2& point) {
        if (sectorBeingCreated.size() >= 3 && SamePoint(point, sectorBeingCreated.front())) {
            sectorBeingCreated.push_back(point);
            return;
        }

        for (const Vector2& existingPoint : sectorBeingCreated)
            if (SamePoint(existingPoint, point))
                return;

        sectorBeingCreated.push_back(point);
    }

    Vector2 WorldToScreen(const Vector2& worldPos, const Vector2& cameraPos) {
        return {
            (worldPos.x - cameraPos.x) * editorZoom + screenWidth * 0.5f,
            (worldPos.y - cameraPos.y) * editorZoom + screenHeight * 0.5f
        };
    }

    Vector2 ScreenToWorld(const Vector2& screenPos, const Vector2& cameraPos) {
        return {
            (screenPos.x - screenWidth * 0.5f) / editorZoom + cameraPos.x,
            (screenPos.y - screenHeight * 0.5f) / editorZoom + cameraPos.y
        };
    }

    // Snaps to exactly the grid that is drawn: GRID_SIZE, or the zoom-only
    // size while "Grid Scales With Zoom" is on (see SnapGridSize).
    Vector2 SnapToGrid(const Vector2& worldPos) {
        const float gridSize = static_cast<float>(SnapGridSize());
        const Vector2 gridPos = WorldToGrid(worldPos);

        return GridToWorld({
            std::round(gridPos.x / gridSize) * gridSize,
            std::round(gridPos.y / gridSize) * gridSize
        });
    }

    Vector2 WorldToGrid(const Vector2& worldPos) {
        const EditorGridTransform& grid = LevelManager::CurrentLevel().gridTransform;
        if (grid.IsDefault()) return worldPos;

        const float radians = grid.angle * Constants::DegToRad;
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);
        const Vector2 offset = {worldPos.x - grid.origin.x, worldPos.y - grid.origin.y};

        return {offset.x * cosine + offset.y * sine, -offset.x * sine + offset.y * cosine};
    }

    Vector2 GridToWorld(const Vector2& gridPos) {
        const EditorGridTransform& grid = LevelManager::CurrentLevel().gridTransform;
        if (grid.IsDefault()) return gridPos;

        const float radians = grid.angle * Constants::DegToRad;
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);

        return {
            grid.origin.x + gridPos.x * cosine - gridPos.y * sine,
            grid.origin.y + gridPos.x * sine + gridPos.y * cosine
        };
    }

    bool SetGridOriginAtCursor(const Vector2& mouseWorld) {
        Level& level = LevelManager::CurrentLevel();

        // A wall corner near the cursor wins, so the grid can be lined up
        // with geometry that sits off it.
        const float radius = WALL_ENDPOINT_PICK_RADIUS_PIXELS / std::max(editorZoom, 0.0001f);
        Vector2 origin = mouseWorld;
        float bestDistanceSq = radius * radius;

        for (const Wall& wall : level.walls) {
            for (const Vector2& corner : {wall.start, wall.end}) {
                const float distanceSq = Vector2Math::DistanceSquared(corner, mouseWorld);
                if (distanceSq >= bestDistanceSq) continue;

                bestDistanceSq = distanceSq;
                origin = corner;
            }
        }

        if (level.gridTransform.origin == origin) return false;

        level.gridTransform.origin = origin;
        MarkUnsavedChanges();
        return true;
    }

    bool AlignGridToWall(const ID wallID) {
        Level& level = LevelManager::CurrentLevel();

        const auto it = level.wallIDToIndex.find(wallID);
        if (it == level.wallIDToIndex.end()) return false;

        const Wall& wall = level.walls[it->second];
        const Vector2 direction = {wall.end.x - wall.start.x, wall.end.y - wall.start.y};
        if (direction.x == 0.0f && direction.y == 0.0f) return false;

        level.gridTransform.origin = wall.start;
        level.gridTransform.angle = std::atan2(direction.y, direction.x) * Constants::RadToDeg;
        MarkUnsavedChanges();
        return true;
    }

    void ResetGridTransform() {
        Level& level = LevelManager::CurrentLevel();
        if (level.gridTransform.IsDefault()) return;

        level.gridTransform = {};
        MarkUnsavedChanges();
    }

    // Snap priority is {dots, wall starts, wall ends} (nearest within
    // radius wins); if nothing there is close enough, falls back to the
    // closest point along any wall's *interior* within radius; only
    // falls back to grid snapping if nothing at all is close by.
    // Snapping onto a wall's interior is what lets a drawn chain start
    // or end mid-wall - committing the chain is what actually splits the
    // wall there (see ApplyDrawnGeometry / MapTopology::ApplyDrawnGeometry).
    //
    // The exclusion lists exist for Geometry Mode's drags: a dragged
    // endpoint is itself a snap candidate, and the wall it belongs to is
    // itself a wall-interior candidate, so without them a drag snaps
    // straight back onto where it started and nothing ever moves.
    Vector2 ResolveSnapPointExcluding(const Vector2& mouseWorld,
                                      const std::vector<Vector2>& ignoredPoints,
                                      const std::vector<ID>& ignoredWallIDs) {
        // Ctrl is the universal "just this once, ignore the grid" override -
        // centralised here (rather than in each tool's Resolve* function)
        // so every drawing/dragging path that ends up here gets it for
        // free, staying consistent with vertex snapping and grid snapping
        // never getting a separate override of their own.
        const bool snapOverrideHeld = GetKeyBind(KEYBIND_DISABLE_SNAP);
        const bool gridSnapActive = gridSnapEnabled && !snapOverrideHeld;

        if (vertexSnapEnabled) {
            constexpr float snapRadiusPixels = 12.0f;
            const float safeZoom = std::max(editorZoom, 0.0001f);
            const float snapRadiusWorld = snapRadiusPixels / safeZoom;
            const float snapRadiusSq = snapRadiusWorld * snapRadiusWorld;

            Vector2 best{};
            float bestDistSq = std::numeric_limits<float>::max();
            bool found = false;

            const auto isIgnoredPoint = [&](const Vector2& candidate) {
                for (const Vector2& ignored : ignoredPoints)
                    if (SamePoint(ignored, candidate)) return true;

                return false;
            };

            const auto consider = [&](const Vector2& candidate) {
                if (isIgnoredPoint(candidate)) return;

                const float distSq = Vector2Math::DistanceSquared(mouseWorld, candidate);

                if (distSq <= snapRadiusSq && distSq < bestDistSq) {
                    bestDistSq = distSq;
                    best = candidate;
                    found = true;
                }
            };

            for (const Dot& dot : dots) {
                consider(dot.position);
            }

            const Level& level = LevelManager::CurrentLevel();

            // An ignored wall contributes neither its endpoints nor its
            // interior. Ignoring only the *original* positions isn't
            // enough: mid-drag a moving wall's stored coordinates are
            // already wherever the cursor last put them, so leaving the
            // wall in would let the drag snap onto itself and freeze one
            // frame in.
            const bool filteringWalls = !ignoredWallIDs.empty();

            std::vector<Wall> candidateWalls;

            if (filteringWalls) {
                candidateWalls.reserve(level.walls.size());

                for (const Wall& wall : level.walls) {
                    const bool ignored =
                        std::find(ignoredWallIDs.begin(), ignoredWallIDs.end(), wall.id) != ignoredWallIDs.end();

                    if (!ignored) candidateWalls.push_back(wall);
                }
            }

            const std::vector<Wall>& snapCandidateWalls = filteringWalls ? candidateWalls : level.walls;

            // A wall's midpoint (the tick the 2D map draws there) snaps
            // just like its corners; the nearest of all of them wins.
            for (const Wall& wall : snapCandidateWalls) {
                consider(wall.start);
                consider(wall.end);
                consider((wall.start + wall.end) * 0.5f);
            }

            if (found) return best;

            Vector2 onWall{};
            if (MapTopology::ClosestPointOnAnyWall(snapCandidateWalls, mouseWorld, snapRadiusWorld, &onWall)) {
                if (!gridSnapActive) return onWall;

                // Still on the grid while over a wall: snap, then slide the
                // grid point back onto the wall it came from - the same
                // approach Geometry Mode's Alt-click split uses. Exact on
                // axis-aligned walls; on a diagonal one it lands on the wall
                // as near the grid point as the wall allows.
                // The wall `onWall` sits on is the one nearest to it.
                const Wall* hitWall = nullptr;
                float hitDistSq = std::numeric_limits<float>::max();

                for (const Wall& wall : snapCandidateWalls) {
                    const Vector2 onThisWall = MapTopology::ClosestPointOnSegment(onWall, wall.start, wall.end);
                    const float distSq = Vector2Math::DistanceSquared(onWall, onThisWall);

                    if (distSq < hitDistSq) {
                        hitDistSq = distSq;
                        hitWall = &wall;
                    }
                }

                if (hitWall == nullptr) return onWall;

                return MapTopology::ClosestPointOnSegment(SnapToGrid(onWall), hitWall->start, hitWall->end);
            }
        }

        if (gridSnapActive) return SnapToGrid(mouseWorld);

        return mouseWorld;
    }

    Vector2 ResolveSnapPoint(const Vector2& mouseWorld) {
        return ResolveSnapPointExcluding(mouseWorld, {}, {});
    }

    bool IsPointInsidePolygon(const std::vector<Vector2>& polygon, const Vector2& point) {
        bool inside = false;

        for (int i = 0, j = static_cast<int>(polygon.size()) - 1;
             i < static_cast<int>(polygon.size());
             j = i++) {

            const Vector2& a = polygon[i];
            const Vector2& b = polygon[j];

            const bool crossesY = (a.y > point.y) != (b.y > point.y);

            if (crossesY) {
                const float intersectX =
                    (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x;

                if (point.x < intersectX) {
                    inside = !inside;
                }
            }
        }

        return inside;
    }

    namespace {
        // True if `point` (already resolved/snapped) coincides with an
        // existing Dot, an existing wall's endpoint, or an existing
        // wall's interior - i.e. it's geometry that was already part of
        // the level before this click, as opposed to a fresh point in
        // open space. Endpoint/dot matching is exact equality
        // deliberately: `point` only ever reaches here by way of
        // ResolveSnapPoint, which snaps to the exact stored coordinate of
        // whatever it matched, so comparing against that same stored
        // value is safe - this isn't the "two independently computed
        // floats" case map topology has to guard against.
        bool IsPointOnExistingGeometry(const Vector2& point) {
            for (const Dot& dot : dots) {
                if (SamePoint(dot.position, point)) return true;
            }

            const Level& level = LevelManager::CurrentLevel();

            for (const Wall& wall : level.walls) {
                if (SamePoint(wall.start, point) || SamePoint(wall.end, point)) return true;
                if (MapTopology::PointOnSegmentInterior(point, wall.start, wall.end)) return true;
            }

            return false;
        }

        void RebuildDotIDLookup() {
            dotIDToIndex.clear();

            for (int i = 0; i < static_cast<int>(dots.size()); ++i) {
                dotIDToIndex[dots[i].id] = i;
            }
        }

        // A point that's genuinely inside `sector`, holes included -
        // the centroid of its first triangle, since the triangles are
        // already the hole-aware ones. A plain vertex average would sit
        // inside the hole for a sector with something nested in it,
        // which is exactly the case this is needed for.
        Vector2 SectorInteriorPoint(const Sector& sector) {
            if (!sector.triangles.empty()) {
                const Triangle& triangle = sector.triangles.front();

                return {
                    (triangle.a.x + triangle.b.x + triangle.c.x) / 3.0f,
                    (triangle.a.y + triangle.b.y + triangle.c.y) / 3.0f
                };
            }

            Vector2 sum{0.0f, 0.0f};
            for (const Vector2& vertex : sector.vertices) {
                sum.x += vertex.x;
                sum.y += vertex.y;
            }

            const float count = std::max(1.0f, static_cast<float>(sector.vertices.size()));
            return {sum.x / count, sum.y / count};
        }

        // Finds the sector that currently lists `inner` as one of its
        // holes, if any, reporting which loop that is through
        // `outLoopIndex`. Once `inner` is deleted that loop is provably
        // stale, and DeleteSector has to drop it before re-tracing -
        // otherwise reconciliation still believes the enclosing sector
        // has a hole there and refuses to match it to its own face.
        ID FindEnclosingSectorID(const Level& level, const Sector& inner, int* outLoopIndex) {
            const Vector2 interior = SectorInteriorPoint(inner);

            for (const Sector& candidate : level.sectors) {
                if (candidate.id == inner.id) continue;

                for (int loopIndex = 0; loopIndex < static_cast<int>(candidate.innerLoops.size()); ++loopIndex) {
                    if (!Geometry::IsPointInPolygon(candidate.innerLoops[loopIndex], interior)) continue;

                    *outLoopIndex = loopIndex;
                    return candidate.id;
                }
            }

            return INVALID_ID;
        }

        // One still frame of `texture` in `color` (an empty frame holds a
        // color that isn't white on an untextured surface).
        SurfaceTexture ColoredTexture(const std::string &texture, const Vector4 &color) {
            SurfaceTexture result = SurfaceTexture::Single(texture);
            result.SetColor(color);
            return result;
        }

        PendingSectorParams BuildPendingSectorParams() {
            PendingSectorParams params;
            params.wallTopTexture = wallTopTexture;
            params.wallBottomTexture = wallBottomTexture;
            params.floors = {
                {
                    {floorHeight, ColoredTexture(floorTexture, floorColor)},
                    {ceilHeight, ColoredTexture(ceilTexture, ceilColor)}
                }
            };
            params.lightValue = lightValue;
            params.wallColor = wallColor;
            return params;
        }
    }



    void CancelSectorChain() {
        sectorBeingCreated.clear();
    }

    // Closes the in-progress chain back onto its own starting point and
    // commits it. A closed, non-self-intersecting chain of >= 3 points
    // always bounds at least itself, so unlike TrySectorChainClick's
    // other commit path there's no need to check whether it would
    // enclose anything first.
    void FinishSectorSelection() {
        if (sectorBeingCreated.size() < 3) {
            sectorBeingCreated.clear();
            return;
        }

        std::vector<Vector2> closedChain = sectorBeingCreated;
        closedChain.push_back(sectorBeingCreated.front());

        ApplyDrawnGeometry(closedChain, pendingSectorParams);

        sectorBeingCreated.clear();
    }

    // Manual Mode: only accept a click that lands on a real existing
    // corner (a Dot, or a wall's start/end) — no grid fallback.
    bool FindExistingCorner(const Vector2& mouseWorld, Vector2* outPoint) {
        constexpr float pickRadiusPixels = 12.0f;
        const float safeZoom = std::max(editorZoom, 0.0001f);
        const float pickRadiusWorld = pickRadiusPixels / safeZoom;
        const float pickRadiusSq = pickRadiusWorld * pickRadiusWorld;

        float bestDistSq = std::numeric_limits<float>::max();
        bool found = false;

        const auto consider = [&](const Vector2& candidate) {
            const float distSq = Vector2Math::DistanceSquared(mouseWorld, candidate);
            if (distSq <= pickRadiusSq && distSq < bestDistSq) {
                bestDistSq = distSq;
                *outPoint = candidate;
                found = true;
            }
        };

        for (const Dot& dot : dots) consider(dot.position);

        const Level& level = LevelManager::CurrentLevel();
        for (const Wall& wall : level.walls) {
            consider(wall.start);
            consider(wall.end);
        }

        return found;
    }

    void TryManualCornerClick(const Vector2& point) {
        Vector2 corner{};
        if (!FindExistingCorner(point, &corner)) {
            return; // not a click on a real dot/wall endpoint — ignore
        }

        for (const Vector2& existing : manualSectorDots)
            if (SamePoint(existing, corner)) return; // already picked

        manualSectorDots.push_back(corner);
    }

    void TrySectorChainClick(const Vector2& point) {
        if (manualSectorMode) {
            TryManualCornerClick(point);
            return;
        }

        if (sectorBeingCreated.empty()) {
            // Snapshot the Editor menu's current sector params now, so
            // fiddling with them mid-chain can't retroactively change the
            // sector that's about to be created.
            pendingSectorParams = BuildPendingSectorParams();

            sectorBeingCreated.push_back(point);
            return;
        }

        // Closing back on the chain's own start always commits.
        if (sectorBeingCreated.size() >= 3 && SamePoint(point, sectorBeingCreated.front())) {
            FinishSectorSelection();
            return;
        }

        // Landing on existing geometry only commits if the chain would
        // actually enclose something new yet; otherwise it's just a
        // pass-through point (e.g. touching one existing corner on the
        // way to somewhere else), so keep building the chain.
        if (IsPointOnExistingGeometry(point)) {
            std::vector<Vector2> tentative = sectorBeingCreated;
            tentative.push_back(point);

            if (MapTopology::WouldEncloseNewFace(LevelManager::CurrentLevel(), tentative)) {
                ApplyDrawnGeometry(tentative, pendingSectorParams);
                sectorBeingCreated.clear();
                return;
            }
        }

        AddSectorSelectionPoint(point);
    }

    // =========================================================================
    //  Sector Mode — drawing tools (Rectangle / Polygon / Circle / Curve)
    // =========================================================================
    //
    // All four tools funnel their finished shape through the same
    // CommitDrawnShape() -> ApplyDrawnGeometry() path the freehand chain
    // above already uses, so they get the same wall/sector-splitting,
    // undo snapshotting, and rejection reporting for free.

    namespace {
        bool NearlyEqualPoints(const Vector2& a, const Vector2& b) {
            constexpr float epsilon = 0.01f;
            return Vector2Math::DistanceSquared(a, b) < epsilon * epsilon;
        }

        // Standard orientation-based *proper* segment intersection test -
        // segments that only touch at an endpoint (as every pair of
        // adjacent polygon edges does) are deliberately not flagged.
        float SignedArea2(const Vector2& o, const Vector2& a, const Vector2& b) {
            return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
        }

        bool ProperSegmentsIntersect(const Vector2& p1, const Vector2& p2, const Vector2& p3, const Vector2& p4) {
            const float d1 = SignedArea2(p3, p4, p1);
            const float d2 = SignedArea2(p3, p4, p2);
            const float d3 = SignedArea2(p1, p2, p3);
            const float d4 = SignedArea2(p1, p2, p4);

            const bool straddles1 = (d1 > 0.0f && d2 < 0.0f) || (d1 < 0.0f && d2 > 0.0f);
            const bool straddles2 = (d3 > 0.0f && d4 < 0.0f) || (d3 < 0.0f && d4 > 0.0f);

            return straddles1 && straddles2;
        }

        // Validates and normalises `loop` in place: strips duplicate
        // consecutive points, requires >= 3 unique corners, rejects a
        // self-intersecting boundary, then re-closes the ring (repeats
        // the first point) the way ApplyDrawnGeometry expects. Leaves
        // `loop` unspecified-but-valid-to-discard on rejection.
        bool ValidateClosedLoop(std::vector<Vector2>& loop, std::string* outError) {
            if (loop.size() >= 2 && SamePoint(loop.front(), loop.back())) loop.pop_back();

            loop = DedupeConsecutivePoints(loop);

            if (loop.size() < 3) {
                *outError = Localisation::Get("editor.draw.error.min_corners");
                return false;
            }

            if (ClosedLoopSelfIntersects(loop)) {
                *outError = Localisation::Get("editor.draw.error.self_intersect");
                return false;
            }

            loop.push_back(loop.front());
            return true;
        }

        bool ValidateOpenPolyline(std::vector<Vector2>& points, std::string* outError) {
            points = DedupeConsecutivePoints(points);

            if (points.size() < 2) {
                *outError = Localisation::Get("editor.draw.error.min_points");
                return false;
            }

            return true;
        }

        // Shared commit path for every drawing tool below (freehand's
        // FinishSectorSelection/manual sector's CreateManualSector go
        // through ApplyDrawnGeometry directly instead, since they have
        // their own validation history already). Reports rejections
        // through lastGeometryError exactly like ApplyDrawnGeometry does
        // on its own, so the toast in DrawEditorUI picks up either kind.
        bool CommitClosedShape(std::vector<Vector2> loop) {
            std::string error;

            if (!ValidateClosedLoop(loop, &error)) {
                lastGeometryError = error;
                return false;
            }

            return ApplyDrawnGeometry(loop, BuildPendingSectorParams());
        }

        bool CommitOpenShape(std::vector<Vector2> points) {
            std::string error;

            if (!ValidateOpenPolyline(points, &error)) {
                lastGeometryError = error;
                return false;
            }

            return ApplyDrawnGeometry(points, BuildPendingSectorParams());
        }

        // Freehand's confirm (Enter) path: commits the in-progress chain
        // exactly as it was drawn, without adding a closing edge back to the
        // start the way FinishSectorSelection does. MapTopology only raises a
        // face where the drawn points actually enclose one, so an open chain
        // committed here just lays its walls down - splitting whatever they
        // land on or cross, same as any other drawn geometry - and stops
        // there. A chain the user already closed by hand still becomes a
        // sector, because its own points enclose the face on their own.
        //
        // Unlike CommitOpenShape this uses the chain's snapshotted
        // pendingSectorParams rather than re-reading the Editor menu, so a
        // chain commits with the properties that were showing when it was
        // started - the same rule FinishSectorSelection follows.
        bool CommitSectorChainAsDrawn() {
            std::vector<Vector2> chain = sectorBeingCreated;
            std::string error;

            if (!ValidateOpenPolyline(chain, &error)) {
                lastGeometryError = error;
                return false;
            }

            return ApplyDrawnGeometry(chain, pendingSectorParams);
        }

        void HandleRectangleClick(const Vector2& rawMouseWorld) {
            if (!rectangleHasFirstCorner) {
                rectangleFirstCorner = ResolveSnapPoint(rawMouseWorld);
                rectangleHasFirstCorner = true;
                return;
            }

            const Vector2 opposite = ResolveRectangleCorner(rawMouseWorld);

            const float width = std::fabs(opposite.x - rectangleFirstCorner.x);
            const float height = std::fabs(opposite.y - rectangleFirstCorner.y);

            if (width < MIN_DRAW_SHAPE_DIMENSION || height < MIN_DRAW_SHAPE_DIMENSION) {
                lastGeometryError = Localisation::Get("editor.draw.error.rectangle_zero_size");
                return; // stay in progress so the user can just move and click again
            }

            const Vector2 a = rectangleFirstCorner;
            const Vector2 b = {opposite.x, rectangleFirstCorner.y};
            const Vector2 c = opposite;
            const Vector2 d = {rectangleFirstCorner.x, opposite.y};

            if (CommitClosedShape({a, b, c, d})) rectangleHasFirstCorner = false;
        }

        void HandleStaircaseClick(const Vector2& rawMouseWorld) {
            if (!staircaseHasFirstCorner) {
                staircaseFirstCorner = ResolveSnapPoint(rawMouseWorld);
                staircaseHasFirstCorner = true;
                return;
            }

            const Vector2 opposite = ResolveStaircaseCorner(rawMouseWorld);
            const StaircasePlan plan = BuildStaircasePlan(staircaseFirstCorner, opposite);

            if (!plan.valid) {
                lastGeometryError = plan.error;
                return; // stay in progress, same convention as the other shape tools
            }

            if (CommitStaircasePlan(plan)) staircaseHasFirstCorner = false;
        }

        void HandlePolygonClick(const Vector2& rawMouseWorld) {
            if (!polygonHasCenter) {
                polygonCenter = ResolveSnapPoint(rawMouseWorld);
                polygonHasCenter = true;
                return;
            }

            const Vector2 handle = ResolvePolygonHandle(rawMouseWorld);
            const float radius = std::sqrt(Vector2Math::DistanceSquared(polygonCenter, handle));

            if (radius < MIN_DRAW_SHAPE_DIMENSION) {
                lastGeometryError = Localisation::Get("editor.draw.error.polygon_radius");
                return;
            }

            if (CommitClosedShape(BuildRegularPolygon(polygonCenter, handle, polygonSideCount)))
                polygonHasCenter = false;
        }

        void HandleCircleClick(const Vector2& rawMouseWorld) {
            if (!circleHasCenter) {
                circleCenter = ResolveSnapPoint(rawMouseWorld);
                circleHasCenter = true;
                return;
            }

            const Vector2 handle = ResolveCircleHandle(rawMouseWorld);
            const float radiusX = std::fabs(handle.x - circleCenter.x);
            const float radiusY = std::fabs(handle.y - circleCenter.y);

            if (radiusX < MIN_DRAW_SHAPE_DIMENSION || radiusY < MIN_DRAW_SHAPE_DIMENSION) {
                lastGeometryError = Localisation::Get("editor.draw.error.circle_radius");
                return;
            }

            if (CommitClosedShape(BuildEllipse(circleCenter, radiusX, radiusY, circleSegments)))
                circleHasCenter = false;
        }

        void HandleCurveClick(const Vector2& rawMouseWorld) {
            switch (curveStage) {
                case CURVE_STAGE_START:
                    curveStart = ResolveSnapPoint(rawMouseWorld);
                    curveStage = CURVE_STAGE_END;
                    break;

                case CURVE_STAGE_END: {
                    const Vector2 end = ResolveCurveEnd(rawMouseWorld);

                    if (Vector2Math::DistanceSquared(curveStart, end) < MIN_DRAW_SHAPE_DIMENSION * MIN_DRAW_SHAPE_DIMENSION) {
                        lastGeometryError = Localisation::Get("editor.draw.error.curve_same_point");
                        return;
                    }

                    curveEnd = end;
                    curveStage = CURVE_STAGE_CONTROL;
                    break;
                }

                case CURVE_STAGE_CONTROL: {
                    const Vector2 control = ResolveSnapPoint(rawMouseWorld);
                    const std::vector<Vector2> curvePoints = BuildQuadraticCurve(curveStart, control, curveEnd, curveSubdivisions);

                    if (CommitOpenShape(curvePoints)) curveStage = CURVE_STAGE_START;
                    break;
                }

                default: break;
            }
        }
    }

    bool IsConstrainModifierHeld() {
        return GetKeyBind(KEYBIND_CONSTRAIN_ANGLE);
    }

    Vector2 ConstrainToAngleStep(const Vector2& reference, const Vector2& target, const float stepRadians) {
        const float dx = target.x - reference.x;
        const float dy = target.y - reference.y;

        const float length = std::sqrt(dx * dx + dy * dy);
        if (length < 0.0001f) return target;

        float angle = std::atan2(dy, dx);
        angle = std::round(angle / stepRadians) * stepRadians;

        return {reference.x + std::cos(angle) * length, reference.y + std::sin(angle) * length};
    }

    std::vector<Vector2> DedupeConsecutivePoints(const std::vector<Vector2>& points) {
        std::vector<Vector2> result;
        result.reserve(points.size());

        for (const Vector2& point : points) {
            if (result.empty() || !NearlyEqualPoints(result.back(), point)) result.push_back(point);
        }

        return result;
    }

    bool ClosedLoopSelfIntersects(const std::vector<Vector2>& uniqueRingPoints) {
        const int n = static_cast<int>(uniqueRingPoints.size());
        if (n < 4) return false;

        for (int i = 0; i < n; ++i) {
            const Vector2& a1 = uniqueRingPoints[i];
            const Vector2& a2 = uniqueRingPoints[(i + 1) % n];

            for (int j = i + 1; j < n; ++j) {
                const bool adjacent = (j == (i + 1) % n) || ((j + 1) % n == i);
                if (adjacent) continue;

                const Vector2& b1 = uniqueRingPoints[j];
                const Vector2& b2 = uniqueRingPoints[(j + 1) % n];

                if (ProperSegmentsIntersect(a1, a2, b1, b2)) return true;
            }
        }

        return false;
    }

    bool SnapToPendingChainPoint(const Vector2& mouseWorld, Vector2* outPoint) {
        if (outPoint == nullptr) return false;
        if (!vertexSnapEnabled) return false; // same toggle every other vertex snap obeys
        if (manualSectorMode) return false;   // manual mode only ever picks *existing* corners
        if (sectorBeingCreated.size() < 3) return false;

        constexpr float snapRadiusPixels = 12.0f; // matches ResolveSnapPointExcluding / FindExistingCorner
        const float safeZoom = std::max(editorZoom, 0.0001f);
        const float snapRadiusWorld = snapRadiusPixels / safeZoom;

        const Vector2& start = sectorBeingCreated.front();
        if (Vector2Math::DistanceSquared(mouseWorld, start) > snapRadiusWorld * snapRadiusWorld) return false;

        *outPoint = start;
        return true;
    }

    Vector2 ResolveFreehandPoint(const Vector2& mouseWorld) {
        // A vertex of the chain in progress outranks everything else: it
        // beats grid/wall snapping because it's the more specific target,
        // and it beats the angle constraint because constraining on top of
        // it would immediately rotate the point back off the vertex it just
        // snapped to - making a loop impossible to close while Shift is held.
        Vector2 pendingPoint{};
        if (SnapToPendingChainPoint(mouseWorld, &pendingPoint)) return pendingPoint;

        Vector2 point = ResolveSnapPoint(mouseWorld);

        if (!manualSectorMode && !sectorBeingCreated.empty() && IsConstrainModifierHeld())
            point = ConstrainToAngleStep(sectorBeingCreated.back(), point, Constants::QuarterPi);

        return point;
    }

    Vector2 ResolveRectangleCorner(const Vector2& mouseWorld) {
        Vector2 corner = ResolveSnapPoint(mouseWorld);
        if (!rectangleHasFirstCorner) return corner;

        if (IsConstrainModifierHeld()) {
            const float width = corner.x - rectangleFirstCorner.x;
            const float height = corner.y - rectangleFirstCorner.y;
            const float side = std::max(std::fabs(width), std::fabs(height));

            const float signedWidth = width < 0.0f ? -side : side;
            const float signedHeight = height < 0.0f ? -side : side;

            corner = {rectangleFirstCorner.x + signedWidth, rectangleFirstCorner.y + signedHeight};
        }

        return corner;
    }

    bool StaircaseModeUsesStepLength(const StaircaseCalculationMode mode) {
        return mode == STAIRCASE_CALC_STEP_HEIGHT || mode == STAIRCASE_CALC_TARGET_HEIGHT;
    }

    // Shift here means "snap the staircase's length to a whole number of
    // steps", not the Rectangle tool's "force a square" - so this can't
    // reuse ResolveRectangleCorner despite the identical click shape.
    // Only the coordinate along the progression axis is touched; the
    // perpendicular dimension of the rectangle is left exactly where the
    // cursor put it.
    Vector2 ResolveStaircaseCorner(const Vector2& mouseWorld) {
        Vector2 corner = ResolveSnapPoint(mouseWorld);
        if (!staircaseHasFirstCorner) return corner;

        if (IsConstrainModifierHeld() && StaircaseModeUsesStepLength(staircaseCalcMode) && staircaseStepLength > 0.0f) {
            const bool horizontal = staircaseDirection == STAIRCASE_DIR_HORIZONTAL;

            const float axisStart = horizontal ? staircaseFirstCorner.x : staircaseFirstCorner.y;
            const float axisValue = horizontal ? corner.x : corner.y;

            const float delta = axisValue - axisStart;
            const float sign = delta < 0.0f ? -1.0f : 1.0f;
            const float steps = std::max(1.0f, std::round(std::fabs(delta) / staircaseStepLength));
            const float constrained = axisStart + sign * steps * staircaseStepLength;

            if (horizontal) corner.x = constrained;
            else corner.y = constrained;
        }

        return corner;
    }

    Vector2 ResolvePolygonHandle(const Vector2& mouseWorld) {
        Vector2 handle = ResolveSnapPoint(mouseWorld);
        if (!polygonHasCenter) return handle;

        if (IsConstrainModifierHeld()) {
            constexpr float rotationStep = Constants::Pi; // 15 degrees
            handle = ConstrainToAngleStep(polygonCenter, handle, rotationStep);
        }

        return handle;
    }

    Vector2 ResolveCircleHandle(const Vector2& mouseWorld) {
        Vector2 handle = ResolveSnapPoint(mouseWorld);
        if (!circleHasCenter) return handle;

        if (IsConstrainModifierHeld()) {
            const float radiusX = std::fabs(handle.x - circleCenter.x);
            const float radiusY = std::fabs(handle.y - circleCenter.y);
            const float radius = std::max(radiusX, radiusY);

            const float signX = (handle.x < circleCenter.x) ? -1.0f : 1.0f;
            const float signY = (handle.y < circleCenter.y) ? -1.0f : 1.0f;

            handle = {circleCenter.x + signX * radius, circleCenter.y + signY * radius};
        }

        return handle;
    }

    Vector2 ResolveCurveEnd(const Vector2& mouseWorld) {
        Vector2 end = ResolveSnapPoint(mouseWorld);

        if (IsConstrainModifierHeld()) end = ConstrainToAngleStep(curveStart, end, Constants::QuarterPi);

        return end;
    }

    std::vector<Vector2> BuildRegularPolygon(const Vector2& center, const Vector2& handle, int sideCount) {
        sideCount = std::max(sideCount, 3);

        const float dx = handle.x - center.x;
        const float dy = handle.y - center.y;
        const float radius = std::sqrt(dx * dx + dy * dy);
        const float startAngle = std::atan2(dy, dx);

        std::vector<Vector2> points;
        points.reserve(sideCount);

        for (int i = 0; i < sideCount; ++i) {
            const float angle = startAngle + (Constants::TwoPi * static_cast<float>(i)) / static_cast<float>(sideCount);
            points.push_back({center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)});
        }

        return points;
    }

    std::vector<Vector2> BuildEllipse(const Vector2& center, const float radiusX, const float radiusY, int segments) {
        segments = std::max(segments, 3);

        std::vector<Vector2> points;
        points.reserve(segments);

        for (int i = 0; i < segments; ++i) {
            const float angle = (Constants::TwoPi * static_cast<float>(i)) / static_cast<float>(segments);
            points.push_back({center.x + radiusX * std::cos(angle), center.y + radiusY * std::sin(angle)});
        }

        return points;
    }

    std::vector<Vector2> BuildQuadraticCurve(const Vector2& start, const Vector2& control, const Vector2& end, int subdivisions) {
        subdivisions = std::max(subdivisions, 1);

        std::vector<Vector2> points;
        points.reserve(subdivisions + 1);

        for (int i = 0; i <= subdivisions; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(subdivisions);
            const float oneMinusT = 1.0f - t;

            const float x = oneMinusT * oneMinusT * start.x + 2.0f * oneMinusT * t * control.x + t * t * end.x;
            const float y = oneMinusT * oneMinusT * start.y + 2.0f * oneMinusT * t * control.y + t * t * end.y;

            points.push_back({x, y});
        }

        return points;
    }

    StaircasePlan BuildStaircasePlan(const Vector2& firstCorner, const Vector2& secondCorner) {
        StaircasePlan plan;

        if (!std::isfinite(firstCorner.x) || !std::isfinite(firstCorner.y) ||
            !std::isfinite(secondCorner.x) || !std::isfinite(secondCorner.y)) {
            plan.error = Localisation::Get("editor.staircase.error.rectangle_invalid");
            return plan;
        }

        const float width = std::fabs(secondCorner.x - firstCorner.x);
        const float height = std::fabs(secondCorner.y - firstCorner.y);

        if (!std::isfinite(width) || !std::isfinite(height) ||
            width < MIN_DRAW_SHAPE_DIMENSION || height < MIN_DRAW_SHAPE_DIMENSION) {
            plan.error = Localisation::Get("editor.draw.error.rectangle_zero_size");
            return plan;
        }

        const bool horizontal = staircaseDirection == STAIRCASE_DIR_HORIZONTAL;
        const float relevantLength = horizontal ? width : height;

        const float startingFloorHeight = floorHeight;
        const float startingCeilHeight = ceilHeight;

        // Guards a ceil(length / stepLength) step count against landing
        // one too high purely from float error on an exact multiple.
        constexpr float kLengthEpsilon = 0.001f;

        int rawStepCount = 0;
        float lengthPerFullStep = 0.0f;
        bool mergeTinyTailStep = false;

        switch (staircaseCalcMode) {
            case STAIRCASE_CALC_STEP_HEIGHT:
            case STAIRCASE_CALC_TARGET_HEIGHT: {
                if (!std::isfinite(staircaseStepLength) || staircaseStepLength <= 0.0f) {
                    plan.error = Localisation::Get("editor.staircase.error.step_length_invalid");
                    return plan;
                }

                if (staircaseCalcMode == STAIRCASE_CALC_STEP_HEIGHT) {
                    if (!std::isfinite(staircaseStepHeight)) {
                        plan.error = Localisation::Get("editor.staircase.error.step_height_invalid");
                        return plan;
                    }
                } else if (!std::isfinite(staircaseTargetFloorHeight)) {
                    plan.error = Localisation::Get("editor.staircase.error.target_height_invalid");
                    return plan;
                }

                rawStepCount = std::max(1, static_cast<int>(std::ceil(relevantLength / staircaseStepLength - kLengthEpsilon)));
                lengthPerFullStep = staircaseStepLength;
                mergeTinyTailStep = true;
                break;
            }

            case STAIRCASE_CALC_STEP_COUNT: {
                if (staircaseStepCount < 1) {
                    plan.error = Localisation::Get("editor.staircase.error.step_count_invalid");
                    return plan;
                }
                if (!std::isfinite(staircaseStepHeight)) {
                    plan.error = Localisation::Get("editor.staircase.error.step_height_invalid");
                    return plan;
                }

                rawStepCount = staircaseStepCount;
                lengthPerFullStep = relevantLength / static_cast<float>(rawStepCount);
                mergeTinyTailStep = false;
                break;
            }

            default:
                plan.error = Localisation::Get("bug.unknown");
                return plan;
        }

        if (!std::isfinite(lengthPerFullStep) || lengthPerFullStep <= 0.0f) {
            plan.error = Localisation::Get("editor.staircase.error.calculation_invalid");
            return plan;
        }

        if (rawStepCount > MAX_STAIRCASE_STEPS) {
            char buffer[192];
            std::snprintf(
                buffer, sizeof(buffer),
                Localisation::Get("editor.staircase.error.too_many_steps").c_str(),
                rawStepCount, MAX_STAIRCASE_STEPS
            );
            plan.error = buffer;
            return plan;
        }

        // ---- Division boundaries along the progression axis ---------------
        // Each boundary is computed from the original rectangle corner and
        // the step index (never by accumulating the previous boundary), so
        // float error can't compound across steps; the final boundary is
        // always the rectangle's exact endpoint.
        const float axisStart = horizontal ? firstCorner.x : firstCorner.y;
        const float axisEnd = horizontal ? secondCorner.x : secondCorner.y;
        const float sign = axisEnd >= axisStart ? 1.0f : -1.0f;

        std::vector<float> boundaries;
        boundaries.reserve(rawStepCount + 1);

        for (int k = 0; k < rawStepCount; ++k) {
            const float clampedLength = std::min(static_cast<float>(k) * lengthPerFullStep, relevantLength);
            boundaries.push_back(axisStart + sign * clampedLength);
        }
        boundaries.push_back(axisEnd);

        // Step-length modes only: a near-exact-multiple rectangle can leave
        // an essentially-zero final sliver from float error alone - fold
        // it into the previous step rather than emit a degenerate sector.
        // Step Count mode never merges: it must produce exactly the
        // requested number of sectors.
        constexpr float kMinStepSpan = 0.05f;

        if (mergeTinyTailStep && boundaries.size() >= 3) {
            const std::size_t last = boundaries.size() - 1;
            if (std::fabs(boundaries[last] - boundaries[last - 1]) < kMinStepSpan)
                boundaries.erase(boundaries.begin() + static_cast<long>(last) - 1);
        }

        const int stepCount = static_cast<int>(boundaries.size()) - 1;

        if (stepCount < 1) {
            plan.error = Localisation::Get("editor.draw.error.rectangle_zero_size");
            return plan;
        }

        // ---- Effective height/length, now that the step count is settled --
        float effectiveStepHeight;

        if (staircaseCalcMode == STAIRCASE_CALC_TARGET_HEIGHT) {
            effectiveStepHeight = stepCount > 1
                ? (staircaseTargetFloorHeight - startingFloorHeight) / static_cast<float>(stepCount - 1)
                : 0.0f;

            if (stepCount == 1) plan.targetSingleSectorNote = true;
        } else {
            effectiveStepHeight = staircaseStepHeight;
        }

        const float effectiveStepLength = (staircaseCalcMode == STAIRCASE_CALC_STEP_COUNT)
            ? relevantLength / static_cast<float>(stepCount)
            : staircaseStepLength;

        if (!std::isfinite(effectiveStepHeight) || !std::isfinite(effectiveStepLength)) {
            plan.error = Localisation::Get("editor.staircase.error.calculation_invalid");
            return plan;
        }

        // ---- Build the steps ------------------------------------------------
        // staircaseReverseRise is a plain persistent toggle now (flipped by
        // a single LALT/RALT press in HandleEditorInput, MapEditorInput.cpp)
        // rather than a held modifier - this file only reads it.
        const bool reversed = staircaseReverseRise;

        plan.steps.reserve(stepCount);

        for (int slot = 0; slot < stepCount; ++slot) {
            const float b0 = boundaries[slot];
            const float b1 = boundaries[slot + 1];

            const int heightIndex = reversed ? (stepCount - 1 - slot) : slot;

            const float stepFloor = startingFloorHeight + static_cast<float>(heightIndex) * effectiveStepHeight;
            const float stepCeil = staircaseRaiseCeiling
                ? startingCeilHeight + static_cast<float>(heightIndex) * effectiveStepHeight
                : startingCeilHeight;

            if (!std::isfinite(b0) || !std::isfinite(b1) || !std::isfinite(stepFloor) || !std::isfinite(stepCeil)) {
                plan.error = Localisation::Get("editor.staircase.error.calculation_invalid");
                plan.steps.clear();
                return plan;
            }

            if (!staircaseRaiseCeiling && stepCeil <= stepFloor) plan.headroomWarning = true;

            StaircaseStepSpan step;
            step.index = heightIndex;
            step.floorHeight = stepFloor;
            step.ceilHeight = stepCeil;

            if (horizontal) {
                step.corners[0] = {b0, firstCorner.y};
                step.corners[1] = {b1, firstCorner.y};
                step.corners[2] = {b1, secondCorner.y};
                step.corners[3] = {b0, secondCorner.y};
            } else {
                step.corners[0] = {firstCorner.x, b0};
                step.corners[1] = {secondCorner.x, b0};
                step.corners[2] = {secondCorner.x, b1};
                step.corners[3] = {firstCorner.x, b1};
            }

            plan.steps.push_back(step);
        }

        plan.valid = true;
        plan.stepCount = stepCount;
        plan.effectiveStepHeight = effectiveStepHeight;
        plan.effectiveStepLength = effectiveStepLength;
        plan.startingFloorHeight = startingFloorHeight;
        plan.finalFloorHeight = startingFloorHeight + static_cast<float>(stepCount - 1) * effectiveStepHeight;

        return plan;
    }

    bool IsDrawingInProgress() {
        if (!sectorBeingCreated.empty() || manualSectorMode) return true;
        if (rectangleHasFirstCorner) return true;
        if (polygonHasCenter) return true;
        if (circleHasCenter) return true;
        if (curveStage != CURVE_STAGE_START) return true;
        if (staircaseHasFirstCorner) return true;

        return false;
    }

    void CancelActiveDrawing() {
        CancelSectorChain();
        ClearManualSectorSelection();

        rectangleHasFirstCorner = false;
        polygonHasCenter = false;
        circleHasCenter = false;
        curveStage = CURVE_STAGE_START;
        staircaseHasFirstCorner = false;
    }

    void SetActiveDrawTool(const DrawTool tool) {
        if (tool == currentDrawTool) return;

        CancelActiveDrawing();
        currentDrawTool = tool;
    }

    void HandleSectorDrawClick(const Vector2& rawMouseWorld) {
        switch (currentDrawTool) {
            case DRAWTOOL_FREEHAND:
                TrySectorChainClick(ResolveFreehandPoint(rawMouseWorld));
                break;

            case DRAWTOOL_RECTANGLE:
                HandleRectangleClick(rawMouseWorld);
                break;

            case DRAWTOOL_POLYGON:
                HandlePolygonClick(rawMouseWorld);
                break;

            case DRAWTOOL_CIRCLE:
                HandleCircleClick(rawMouseWorld);
                break;

            case DRAWTOOL_CURVE:
                HandleCurveClick(rawMouseWorld);
                break;

            case DRAWTOOL_STAIRCASE:
                HandleStaircaseClick(rawMouseWorld);
                break;

            default: break;
        }
    }

    void UndoLastDrawPoint() {
        switch (currentDrawTool) {
            case DRAWTOOL_FREEHAND:
                if (manualSectorMode) {
                    if (!manualSectorDots.empty()) manualSectorDots.pop_back();
                }
                else if (!sectorBeingCreated.empty()) {
                    sectorBeingCreated.pop_back();
                }
                break;

            case DRAWTOOL_RECTANGLE:
                rectangleHasFirstCorner = false;
                break;

            case DRAWTOOL_POLYGON:
                polygonHasCenter = false;
                break;

            case DRAWTOOL_CIRCLE:
                circleHasCenter = false;
                break;

            case DRAWTOOL_CURVE:
                if (curveStage == CURVE_STAGE_CONTROL) curveStage = CURVE_STAGE_END;
                else if (curveStage == CURVE_STAGE_END) curveStage = CURVE_STAGE_START;
                break;

            case DRAWTOOL_STAIRCASE:
                staircaseHasFirstCorner = false;
                break;

            default: break;
        }
    }

    void ConfirmActiveDrawing() {
        if (currentMode != MODE_SECTOR) return;

        if (currentDrawTool == DRAWTOOL_FREEHAND) {
            if (manualSectorMode) {
                if (manualSectorDots.size() >= 3) CreateManualSector();
                return;
            }

            // Enter commits whatever is currently on screen instead of only
            // ever force-closing a >= 3 point chain into a sector: two points
            // lay down a single wall, an open three-point chain lays down two,
            // and so on. Closing a loop into a sector is still done by
            // clicking back onto the chain's own start point (handled in
            // TrySectorChainClick), which is the only place that adds the
            // closing edge for you.
            //
            // Guarded on empty rather than left to CommitSectorChainAsDrawn's
            // own validation so that Enter with nothing drawn stays the silent
            // no-op it has always been, instead of raising a "need at least 2
            // points" toast at someone who hasn't started drawing yet.
            if (sectorBeingCreated.empty()) return;

            // Rejected geometry deliberately leaves the chain in place - the
            // user can back a point off with Backspace and retry, matching how
            // the Rectangle/Polygon/Circle/Curve tools hold their in-progress
            // state when a commit is refused.
            if (CommitSectorChainAsDrawn()) sectorBeingCreated.clear();

            return;
        }

        const Vector2 mouseScreen = MapMousePosition();
        const Vector2 mouseWorld = ScreenToWorld(mouseScreen, cameraPos);

        HandleSectorDrawClick(mouseWorld);
    }

    // Returns by value rather than as a const char*: Localisation::Get
    // hands back a std::string by value, so a .c_str() out of one would
    // dangle the moment this function returned.
    std::string GetActiveDrawToolName() {
        switch (currentDrawTool) {
            case DRAWTOOL_FREEHAND:
                return Localisation::Get(manualSectorMode ? "editor.draw.tool.freehand_manual" : "editor.draw.tool.freehand");
            case DRAWTOOL_RECTANGLE: return Localisation::Get("editor.draw.tool.rectangle");
            case DRAWTOOL_POLYGON:   return Localisation::Get("editor.draw.tool.polygon");
            case DRAWTOOL_CIRCLE:    return Localisation::Get("editor.draw.tool.circle");
            case DRAWTOOL_CURVE:     return Localisation::Get("editor.draw.tool.curve");
            case DRAWTOOL_STAIRCASE: return Localisation::Get("editor.draw.tool.staircase");
            default:                 return Localisation::Get("bug.unknown");
        }
    }

    // Live, tool-specific measurement/prompt line, shared by the on-canvas
    // label next to the shape and the status overlay so the two can never
    // disagree.
    //
    // Localised words are injected into compile-time literal format
    // strings via %s rather than pulling whole format strings out of the
    // translation data - a translation that dropped or reordered a %.1f
    // would otherwise be undefined behaviour at runtime. The two manual-
    // corner keys are the exception: they already exist as "%d corner(s)
    // selected" strings and are consumed the same way elsewhere in the
    // editor (see the sector-chain reminder in DrawMode).
    std::string GetActiveDrawToolMeasurementText() {
        if (currentMode != MODE_SECTOR) return "";

        const Vector2 mouseScreen = MapMousePosition();
        const Vector2 mouseWorld = ScreenToWorld(mouseScreen, cameraPos);

        char buffer[160];

        switch (currentDrawTool) {
            case DRAWTOOL_FREEHAND: {
                if (manualSectorMode) {
                    const int cornerCount = static_cast<int>(manualSectorDots.size());

                    const std::string cornerText = (cornerCount == 1)
                        ? Localisation::Get("editor.manual_sector.corner_selected")
                        : Localisation::Get("editor.manual_sector.corners_selected");

                    std::snprintf(buffer, sizeof(buffer), cornerText.c_str(), cornerCount);
                    return buffer;
                }

                if (sectorBeingCreated.empty()) return "";

                // The next edge's length is drawn as a pill on the preview
                // line itself (MapEditorFrame), so this is just the count.
                const int pointCount = static_cast<int>(sectorBeingCreated.size());
                std::snprintf(buffer, sizeof(buffer), "%d %s", pointCount,
                              Localisation::Get(pointCount == 1 ? "editor.draw.measure.point" : "editor.draw.measure.points").c_str());

                return buffer;
            }

            case DRAWTOOL_RECTANGLE: {
                if (!rectangleHasFirstCorner) return Localisation::Get("editor.draw.prompt.first_corner");

                const Vector2 opposite = ResolveRectangleCorner(mouseWorld);
                const float width = std::fabs(opposite.x - rectangleFirstCorner.x);
                const float height = std::fabs(opposite.y - rectangleFirstCorner.y);

                std::snprintf(buffer, sizeof(buffer), "%.1f x %.1f   %s: %.1f",
                              width, height,
                              Localisation::Get("editor.draw.measure.area").c_str(),
                              width * height);
                return buffer;
            }

            case DRAWTOOL_POLYGON: {
                if (!polygonHasCenter) return Localisation::Get("editor.draw.prompt.centre");

                const Vector2 handle = ResolvePolygonHandle(mouseWorld);
                const float radius = std::sqrt(Vector2Math::DistanceSquared(polygonCenter, handle));
                const int sides = std::max(polygonSideCount, 3);
                const float sideLength = 2.0f * radius * std::sin(Constants::Pi / static_cast<float>(sides));

                std::snprintf(buffer, sizeof(buffer), "%s %.1f   %s %.1f   %d %s",
                              Localisation::Get("editor.draw.measure.radius").c_str(), radius,
                              Localisation::Get("editor.draw.measure.side").c_str(), sideLength,
                              sides,
                              Localisation::Get("editor.draw.measure.sides").c_str());
                return buffer;
            }

            case DRAWTOOL_CIRCLE: {
                if (!circleHasCenter) return Localisation::Get("editor.draw.prompt.centre");

                const Vector2 handle = ResolveCircleHandle(mouseWorld);
                const float radiusX = std::fabs(handle.x - circleCenter.x);
                const float radiusY = std::fabs(handle.y - circleCenter.y);

                if (std::fabs(radiusX - radiusY) < 0.01f)
                    std::snprintf(buffer, sizeof(buffer), "%s %.1f   %d %s",
                                  Localisation::Get("editor.draw.measure.radius").c_str(), radiusX,
                                  circleSegments,
                                  Localisation::Get("editor.draw.measure.segments").c_str());
                else
                    std::snprintf(buffer, sizeof(buffer), "%.1f x %.1f   %d %s",
                                  radiusX * 2.0f, radiusY * 2.0f,
                                  circleSegments,
                                  Localisation::Get("editor.draw.measure.segments").c_str());

                return buffer;
            }

            case DRAWTOOL_CURVE: {
                if (curveStage == CURVE_STAGE_START) return Localisation::Get("editor.draw.prompt.curve_start");

                if (curveStage == CURVE_STAGE_END) {
                    const Vector2 end = ResolveCurveEnd(mouseWorld);
                    const float chord = std::sqrt(Vector2Math::DistanceSquared(curveStart, end));

                    std::snprintf(buffer, sizeof(buffer), "%s %.1f   %s",
                                  Localisation::Get("editor.draw.measure.chord").c_str(), chord,
                                  Localisation::Get("editor.draw.prompt.curve_end").c_str());
                    return buffer;
                }

                // CURVE_STAGE_CONTROL
                const Vector2 control = ResolveSnapPoint(mouseWorld);
                const std::vector<Vector2> curvePoints = BuildQuadraticCurve(curveStart, control, curveEnd, curveSubdivisions);

                float totalLength = 0.0f;
                for (std::size_t i = 0; i + 1 < curvePoints.size(); ++i)
                    totalLength += std::sqrt(Vector2Math::DistanceSquared(curvePoints[i], curvePoints[i + 1]));

                std::snprintf(buffer, sizeof(buffer), "%s %.1f   %d %s",
                              Localisation::Get("editor.draw.measure.length").c_str(), totalLength,
                              curveSubdivisions,
                              Localisation::Get("editor.draw.measure.segments").c_str());
                return buffer;
            }

            case DRAWTOOL_STAIRCASE: {
                if (!staircaseHasFirstCorner) return Localisation::Get("editor.draw.prompt.first_corner");

                const Vector2 opposite = ResolveStaircaseCorner(mouseWorld);
                const StaircasePlan plan = BuildStaircasePlan(staircaseFirstCorner, opposite);

                if (!plan.valid) return plan.error;

                std::snprintf(buffer, sizeof(buffer), "%d %s   %s: %.1f -> %.1f",
                              plan.stepCount,
                              Localisation::Get("editor.staircase.measure.steps").c_str(),
                              Localisation::Get("editor.staircase.measure.floor_range").c_str(),
                              plan.startingFloorHeight, plan.finalFloorHeight);
                return buffer;
            }

            default: return "";
        }
    }

    void ClearManualSectorSelection() {
        manualSectorDots.clear();
    }

    // Manual mode only restricts *which points* are pickable (existing
    // corners, via FindExistingCorner) - sector creation itself now goes
    // through the exact same topology system as the freehand chain, so
    // a manual sector gets real bordering walls (reusing whichever of
    // them already exist) instead of floor/ceiling geometry with nothing
    // around it.
    void CreateManualSector() {
        if (manualSectorDots.size() < 3) {
            manualSectorDots.clear();
            return;
        }

        std::vector<Vector2> closedChain = manualSectorDots;
        closedChain.push_back(manualSectorDots.front());

        ApplyDrawnGeometry(closedChain, BuildPendingSectorParams());

        manualSectorDots.clear();
    }

    namespace {
        GeometrySnapshot CaptureGeometrySnapshot(const Level& level) {
            GeometrySnapshot snapshot;
            snapshot.walls = level.walls;
            snapshot.sectors = level.sectors;
            snapshot.linedefs = level.linedefs;
            snapshot.nextWallID = level.nextWallID;
            snapshot.nextSectorID = level.nextSectorID;
            snapshot.nextLinedefID = level.nextLinedefID;
            snapshot.selectedSectorID = selectedSectorID;
            snapshot.selectedWallID = selectedWallID;
            snapshot.selectedWalls = selectedWalls;
            snapshot.selectedLinedefID = selectedLinedefID;
            snapshot.selectedLinedefs = selectedLinedefs;
            snapshot.editingSector = editingSector;
            snapshot.editingWall = editingWall;
            snapshot.editingLinedef = editingLinedef;
            return snapshot;
        }
    }

    GeometrySnapshot CaptureGeometryUndoSnapshot() {
        return CaptureGeometrySnapshot(LevelManager::CurrentLevel());
    }

    int ApplySectorPreset(Level& level, const std::vector<ID>& sectorIDs, const std::string& reference, const int floor) {
        const SectorPreset::Data* data = SectorPreset::Get(reference);
        if (data == nullptr) {
            ImGuiDrawFunctions::ShowNotification(Localisation::Get("sector_preset.missing").c_str(), true);
            return 0;
        }

        GeometrySnapshot before = CaptureGeometrySnapshot(level);
        int count = 0;

        for (const ID id : sectorIDs) {
            Sector* sector = level.GetSector(id);
            if (sector == nullptr) continue;
            if (floor != SectorPreset::kWholeSector && floor >= static_cast<int>(sector->floors.size())) continue;
            SectorPreset::Apply(*sector, floor, reference, *data);
            SectorPreset::MarkSecretWalls(level, id, *data);
            ++count;
        }

        if (count == 0) return 0;

        PushGeometryUndoSnapshot(std::move(before), "editor.history.apply_sector_preset", count);
        MarkUnsavedChanges();

        ImGuiDrawFunctions::ShowNotification((Localisation::Get("sector_preset.applied") + " " +
                                              std::filesystem::path(reference).stem().string()).c_str(), false);
        return count;
    }

    int SectorPresetDropFloor(const std::string& reference, const int floor) {
        const SectorPreset::Data* data = SectorPreset::Get(reference);
        if (data == nullptr || (data->parts & ~SectorPreset::kFloorParts) != 0) return SectorPreset::kWholeSector;
        return floor;
    }

    std::vector<ID> SectorPresetDropTargets(const ID sectorID) {
        if (std::ranges::find(selectedSectors, sectorID) != selectedSectors.end()) return selectedSectors;
        return {sectorID};
    }

    void RunSectorPresetAction(Level& level, const ID sectorID, const ImGuiDrawFunctions::MakeDoorRequest& request) {
        using Action = ImGuiDrawFunctions::MakeDoorRequest::PresetAction;
        if (request.presetAction == Action::None) return;

        if (request.presetAction == Action::Apply) {
            ApplySectorPreset(level, selectedSectors.empty() ? std::vector<ID>{sectorID} : SectorPresetDropTargets(sectorID),
                              request.presetReference, request.presetFloor);
            return;
        }

        Sector* sector = level.GetSector(sectorID);
        if (sector == nullptr) return;
        const int floor = request.presetFloor;
        if (floor != SectorPreset::kWholeSector && (floor < 0 || floor >= static_cast<int>(sector->floors.size()))) return;

        GeometrySnapshot before = CaptureGeometrySnapshot(level);
        std::string error;
        bool ok = true;
        const char* label = "editor.history.edit_sector_preset";

        switch (request.presetAction) {
            case Action::SaveAs: {
                int cleared = 0;
                ok = SectorPreset::CreateFromSector(level, *sector, floor, request.presetReference, request.presetParts, &cleared, &error);
                label = "editor.history.save_sector_preset";
                if (ok) {
                    std::string message = Localisation::Get("sector_preset.saved") + " " + request.presetReference;
                    if (cleared > 0) message += "\n" + Localisation::Get("sector_preset.references_cleared") + " " + std::to_string(cleared);
                    ImGuiDrawFunctions::ShowNotification(message.c_str(), false);
                }
                break;
            }
            case Action::RevertUnit: SectorPreset::RevertOverride(*sector, floor, request.presetUnit); break;
            case Action::ApplyUnit: ok = SectorPreset::ApplyOverride(level, *sector, floor, request.presetUnit, &error); break;
            case Action::RevertAll: SectorPreset::RevertAll(*sector, floor); break;
            case Action::ApplyAll: ok = SectorPreset::ApplyAll(level, *sector, floor, &error); break;
            case Action::Unlink:
                SectorPreset::Unlink(*sector, floor);
                label = "editor.history.unlink_sector_preset";
                break;
            default: return;
        }

        if (!ok) {
            spdlog::error("Sector preset: {}", error);
            ImGuiDrawFunctions::ShowNotification((Localisation::Get("sector_preset.failed") + " " + error).c_str(), true);
            return;
        }

        PushGeometryUndoSnapshot(std::move(before), label);
        MarkUnsavedChanges();
    }

    std::string MakeDoor(Level& level, const ID sectorID, const int floorIndex, const float lip, const float wait,
                         const ImGuiDrawFunctions::MakeDoorTextures* textures) {
        Sector* sector = level.GetSector(sectorID);
        if (sector == nullptr || floorIndex < 0 || floorIndex >= static_cast<int>(sector->floors.size())) return {};

        GeometrySnapshot before = CaptureGeometrySnapshot(level);

        const std::string tagName =
            TagRegistry::UniqueName("Door " + (sector->name.empty() ? "#" + std::to_string(sector->id) : sector->name));
        const TagId link = TagRegistry::GetOrCreate(tagName, TagRegistry::TagKind::EVENT);
        const TagId player = TagRegistry::GetOrCreate(TagRegistry::PLAYER_TAG);
        if (!SaveProjectSettings()) spdlog::error("Make Door: couldn't save the new tag to the project settings");

        PayloadReceiveRay ray;
        ray.rayType = RayType::INTERACT;
        ray.filter.tagType = TagType::INCLUDE;
        ray.filter.tags = {player};

        Event event;
        event.payload = ray;
        event.tagId = link;

        // Only the door itself (walls with a sector behind them) is used. The
        // one-sided track walls keep their texture still while the door slides.
        for (Wall* wall : sector->walls) {
            if (wall == nullptr) continue;
            if (wall->IsPortal()) wall->events.push_back(event);
            else if (wall->gatewayTarget == INVALID_ID) wall->top.anchor = WallTextureAnchor::World;
        }

        // A door starts shut.
        if (floorIndex >= 0 && floorIndex < static_cast<int>(sector->floors.size())) {
            SectorFloor& floor = sector->floors[floorIndex];
            floor.ceiling.height = floor.floor.height;
        }

        // Its look. A wall with a sector behind it is the door itself (the
        // Top piece that drops down when it shuts); a one-sided wall is the
        // track the door slides in. Gateways are left alone.
        if (textures != nullptr) {
            SectorFloor& floor = sector->floors[static_cast<size_t>(floorIndex)];
            if (!textures->ceiling.empty()) floor.ceiling.texture.Set(textures->ceiling);
            if (!textures->floor.empty()) floor.floor.texture.Set(textures->floor);

            for (Wall* wall : sector->walls) {
                if (wall == nullptr || wall->gatewayTarget != INVALID_ID) continue;
                const std::string& texture = wall->IsPortal() ? textures->door : textures->track;
                if (!texture.empty()) wall->top.texture.Set(texture);
            }
        }

        PayloadDispatchSectorDoor door;
        DefaultAssets::ApplyTo(door);
        door.lip = lip;
        door.wait = wait;
        door.floorIndex = floorIndex;

        // The walls' use: locked while the floor's Object State is 1.
        PayloadDispatchSectorDoor used = door;
        used.lockedByState = true;

        std::vector<Dispatch>& dispatches = sector->floors[static_cast<size_t>(floorIndex)].dispatches;

        Dispatch dispatch;
        dispatch.payload = used;
        dispatch.tagId = link;
        dispatch.name = Localisation::Get(GetTranslationKey(dispatch.payload));
        dispatches.push_back(dispatch);

        // Helpers, run by name (a switch's or trigger's direct call, Lua).
        // Open / Close force the door whatever the lock; pathfinders never
        // use them, or a locked door would open for a monster.
        const auto helper = [](const char* nameKey, DispatchPayload payload) {
            Dispatch d;
            d.payload = std::move(payload);
            d.useTag = false;
            d.name = Localisation::Get(nameKey);
            return d;
        };
        const auto doorOf = [&](const PayloadDispatchSectorDoor::Type type) {
            PayloadDispatchSectorDoor moved = door;
            moved.type = type;
            moved.pathfindersCanOpen = false;
            return moved;
        };
        const auto setState = [](const float value) {
            PayloadDispatchChangeVariable change;
            change.variable = OBJECT_STATE_VARIABLE;
            change.operation = PayloadDispatchChangeVariable::SET;
            change.value = value;
            return change;
        };
        // Then, the next frame, this floor's dispatch named `nameKey`.
        const auto then = [](Dispatch& d, const char* nameKey) {
            DispatchFlow flow;
            flow.call.target = CallTarget::SELF;
            flow.call.dispatch = Localisation::Get(nameKey);
            d.flows.push_back(std::move(flow));
        };

        dispatches.push_back(helper("door_helpers.open", doorOf(PayloadDispatchSectorDoor::OPEN_STAY)));
        dispatches.push_back(helper("door_helpers.close", doorOf(PayloadDispatchSectorDoor::CLOSE_STAY)));
        dispatches.push_back(helper("door_helpers.lock", setState(1.0f)));
        dispatches.push_back(helper("door_helpers.unlock", setState(0.0f)));

        Dispatch shutDown = helper("door_helpers.shut_down", doorOf(PayloadDispatchSectorDoor::CLOSE_STAY));
        then(shutDown, "door_helpers.lock");
        dispatches.push_back(std::move(shutDown));

        Dispatch unlockAndOpen = helper("door_helpers.unlock_and_open", setState(0.0f));
        then(unlockAndOpen, "door_helpers.open");
        dispatches.push_back(std::move(unlockAndOpen));

        PushGeometryUndoSnapshot(std::move(before), "editor.history.make_door");
        hasUnsavedChanges = true;

        return tagName;
    }

    std::string MakeLift(Level& level, const ID sectorID, const int floorIndex, const MakeLiftSettings& settings) {
        Sector* sector = level.GetSector(sectorID);
        if (sector == nullptr || floorIndex < 0 || floorIndex >= static_cast<int>(sector->floors.size())) return {};

        GeometrySnapshot before = CaptureGeometrySnapshot(level);

        const std::string tagName =
            TagRegistry::UniqueName("Lift " + (sector->name.empty() ? "#" + std::to_string(sector->id) : sector->name));
        const TagId link = TagRegistry::GetOrCreate(tagName, TagRegistry::TagKind::EVENT);
        const TagId player = TagRegistry::GetOrCreate(TagRegistry::PLAYER_TAG);
        if (!SaveProjectSettings()) spdlog::error("Make Lift: couldn't save the new tag to the project settings");

        const auto linked = [&](EventPayload payload) {
            Event event;
            event.payload = std::move(payload);
            event.tagId = link;
            if (settings.onceOnly) event.maxTriggers = 1;
            return event;
        };

        // Triggers.
        if (settings.useWalls) {
            PayloadReceiveRay ray;
            ray.rayType = RayType::INTERACT;
            ray.filter.tagType = TagType::INCLUDE;
            ray.filter.tags = {player};

            for (Wall* wall : sector->walls)
                if (wall != nullptr) wall->events.push_back(linked(ray));
        }

        if (settings.stepOn) {
            PayloadSectorEntityEnter enter;
            enter.filter.tagType = TagType::INCLUDE;
            enter.filter.tags = {player};
            sector->floors[static_cast<size_t>(floorIndex)].events.push_back(linked(enter));
        }

        if (settings.onStart) sector->floors[static_cast<size_t>(floorIndex)].events.push_back(linked(PayloadOnStart{}));

        // The move.
        Dispatch dispatch;
        dispatch.tagId = link;

        if (settings.UsesLiftDispatch()) {
            PayloadDispatchSectorLift lift;
            DefaultAssets::ApplyTo(lift);
            lift.type = settings.motion == MakeLiftSettings::UP_WAIT_DOWN ? PayloadDispatchSectorLift::UP_WAIT_DOWN
                      : settings.motion == MakeLiftSettings::BACK_AND_FORTH ? PayloadDispatchSectorLift::PERPETUAL
                      : PayloadDispatchSectorLift::DOWN_WAIT_UP;
            lift.lowMode = settings.lowMode;
            lift.lowLip = settings.lowLip;
            lift.lowHeight = settings.lowHeight;
            lift.highMode = settings.highMode;
            lift.highLip = settings.highLip;
            lift.highHeight = settings.highHeight;
            lift.speed = settings.speed;
            lift.wait = settings.wait;
            lift.retrigger = settings.retrigger;
            lift.floorIndex = floorIndex;
            lift.locked = settings.locked;
            lift.requiredTag = settings.requiredTag;
            dispatch.payload = lift;
        } else {
            const bool down = settings.motion == MakeLiftSettings::DOWN_STAY;
            const bool fixed = down ? settings.lowMode == PayloadDispatchSectorLift::FIXED_LOW
                                    : settings.highMode == PayloadDispatchSectorLift::FIXED_HIGH;

            PayloadDispatchSectorMoveToHeight move;
            move.ceiling = false;
            move.mode = fixed ? SectorHeightMode::ABSOLUTE_HEIGHT
                      : down ? SectorHeightMode::LOWEST_NEIGHBOR_FLOOR : SectorHeightMode::HIGHEST_NEIGHBOR_FLOOR;
            move.height = fixed ? (down ? settings.lowHeight : settings.highHeight) : (down ? settings.lowLip : settings.highLip);
            move.speed = settings.speed;
            move.floorIndex = floorIndex;
            dispatch.payload = move;
        }

        dispatch.name = Localisation::Get(GetTranslationKey(dispatch.payload));
        sector->floors[static_cast<size_t>(floorIndex)].dispatches.push_back(dispatch);

        PushGeometryUndoSnapshot(std::move(before), "editor.history.make_lift");
        hasUnsavedChanges = true;

        return tagName;
    }

    bool SetGatewayLink(Level& level, const ID wallID, ID targetID, const bool twoWay) {
        Wall* wall = MapQueries::GetWallByID(level, wallID);
        if (wall == nullptr) return false;

        if (targetID == wallID || MapQueries::GetWallByID(level, targetID) == nullptr) targetID = INVALID_ID;

        GeometrySnapshot before = CaptureGeometrySnapshot(level);
        bool changed = false;

        // The old target's link back goes with the link, or with two-way.
        if (Wall* oldTarget = MapQueries::GetWallByID(level, wall->gatewayTarget);
            oldTarget != nullptr && oldTarget->gatewayTarget == wallID && (oldTarget->id != targetID || !twoWay)) {
            oldTarget->gatewayTarget = INVALID_ID;
            changed = true;
        }

        if (wall->gatewayTarget != targetID) {
            wall->gatewayTarget = targetID;
            changed = true;
        }

        if (Wall* target = MapQueries::GetWallByID(level, targetID); target != nullptr && twoWay && target->gatewayTarget != wallID) {
            target->gatewayTarget = wallID;
            changed = true;
        }

        if (!changed) return false;

        PushGeometryUndoSnapshot(std::move(before), "editor.history.gateway");
        MarkUnsavedChanges();
        return true;
    }

    std::string MakeTeleporter(Level& level, const ID sectorID, const int floorIndex, const ID destinationID) {
        Sector* sector = level.GetSector(sectorID);
        if (sector == nullptr || floorIndex < 0 || floorIndex >= static_cast<int>(sector->floors.size()) || level.GetSector(destinationID) == nullptr || sectorID == destinationID) return {};

        GeometrySnapshot before = CaptureGeometrySnapshot(level);

        const std::string tagName =
            TagRegistry::UniqueName("Teleporter " + (sector->name.empty() ? "#" + std::to_string(sector->id) : sector->name));
        const TagId link = TagRegistry::GetOrCreate(tagName, TagRegistry::TagKind::EVENT);
        const TagId player = TagRegistry::GetOrCreate(TagRegistry::PLAYER_TAG);
        if (!SaveProjectSettings()) spdlog::error("Make Teleporter: couldn't save the new tag to the project settings");

        PayloadSectorEntityGrounded grounded;
        grounded.filter.tagType = TagType::INCLUDE;
        grounded.filter.tags = {player};

        Event event;
        event.payload = grounded;
        event.tagId = link;
        sector->floors[static_cast<size_t>(floorIndex)].events.push_back(event);

        PayloadDispatchSectorTeleportInside teleport;
        DefaultAssets::ApplyTo(teleport);
        teleport.filter.tagType = TagType::INCLUDE;
        teleport.filter.tags = {player};
        teleport.insideFloor = floorIndex;
        teleport.target = TeleportTarget::SECTOR;
        teleport.targetID = destinationID;
        teleport.floorIndex = 0;
        teleport.facing = TeleportFacing::KEEP;
        teleport.stopVelocity = true;

        Dispatch dispatch;
        dispatch.payload = teleport;
        dispatch.tagId = link;
        dispatch.name = Localisation::Get(GetTranslationKey(dispatch.payload));
        sector->floors[static_cast<size_t>(floorIndex)].dispatches.push_back(dispatch);

        PushGeometryUndoSnapshot(std::move(before), "editor.history.make_teleporter");
        hasUnsavedChanges = true;

        return tagName;
    }

    void PushGeometryUndoSnapshot(GeometrySnapshot snapshot, const char* labelKey, const int count) {
        UndoStep step;
        step.kind = UNDO_GEOMETRY;
        step.labelKey = labelKey;
        step.count = count;
        step.geometry = std::move(snapshot);

        PushUndoStep(std::move(step));
    }

    bool ApplyDrawnGeometry(const std::vector<Vector2>& drawnPoints, const PendingSectorParams& params) {
        Level& level = LevelManager::CurrentLevel();

        MapTopology::NewSectorParams topologyParams;
        topologyParams.wallTopTexture = params.wallTopTexture;
        topologyParams.wallBottomTexture = params.wallBottomTexture;
        topologyParams.floors = params.floors;
        topologyParams.lightValue = params.lightValue;
        topologyParams.wallColor = params.wallColor;
        topologyParams.inheritLowestNeighbourHeights = true;

        // Taken unconditionally, before we know whether the edit will be
        // accepted - cheap to discard if MapTopology::ApplyDrawnGeometry
        // rejects it (which leaves `level` itself completely untouched).
        GeometrySnapshot snapshot = CaptureGeometrySnapshot(level);

        const MapTopology::ApplyResult applyResult =
            MapTopology::ApplyDrawnGeometry(level, drawnPoints, topologyParams);

        if (!applyResult.success) {
            spdlog::warn("Sector geometry rejected: {}", applyResult.message);
            lastGeometryError = applyResult.message;
            return false;
        }

        PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.draw_sector");

        // A freshly drawn sector is deliberately NOT selected or opened in
        // the inspector - drawing leaves the current selection alone.

        lastGeometryError.clear();

        return true;
    }

    namespace {
        // Same base values every other new sector gets (BuildPendingSectorParams
        // reads the current wallTop/BottomTexture/floorTexture/ceilTexture/colors/
        // light globals), with just this one step's floor/ceiling heights
        // substituted in - preserves every applicable pending sector and
        // wall setting per step, as the Rectangle tool would for a single
        // sector.
        MapTopology::NewSectorParams BuildStaircaseStepTopologyParams(const float stepFloorHeight, const float stepCeilHeight) {
            const PendingSectorParams base = BuildPendingSectorParams();

            MapTopology::NewSectorParams params;
            params.wallTopTexture = base.wallTopTexture;
            params.wallBottomTexture = base.wallBottomTexture;
            params.floors = base.floors;

            if (params.floors.empty()) params.floors.resize(1);

            params.floors.front().floor.height = stepFloorHeight;
            params.floors.front().ceiling.height = stepCeilHeight;

            params.lightValue = base.lightValue;
            params.wallColor = base.wallColor;
            return params;
        }
    }

    bool CommitStaircasePlan(const StaircasePlan& plan) {
        if (!plan.valid || plan.steps.empty()) {
            lastGeometryError = plan.error.empty()
                ? Localisation::Get("editor.draw.error.rectangle_zero_size")
                : plan.error;
            return false;
        }

        Level& level = LevelManager::CurrentLevel();

        // One snapshot for the WHOLE staircase, taken before any step is
        // applied - every step below goes straight through
        // MapTopology::ApplyDrawnGeometry (bypassing the single-sector
        // ApplyDrawnGeometry above, which would push its own undo entry
        // per step) so the entire multi-sector staircase becomes exactly
        // one UNDO_GEOMETRY step.
        const GeometrySnapshot snapshot = CaptureGeometrySnapshot(level);

        std::vector<ID> affectedSectorIDs;

        for (const StaircaseStepSpan& step : plan.steps) {
            const MapTopology::NewSectorParams stepParams =
                BuildStaircaseStepTopologyParams(step.floorHeight, step.ceilHeight);

            const std::vector<Vector2> loop = {
                step.corners[0], step.corners[1], step.corners[2], step.corners[3], step.corners[0]
            };

            const MapTopology::ApplyResult result = MapTopology::ApplyDrawnGeometry(level, loop, stepParams);

            if (!result.success) {
                // Roll back every step already applied this call - a
                // partially-built staircase is worse than none, and the
                // caller expects "left exactly as it was" on rejection,
                // same contract the single-sector ApplyDrawnGeometry has.
                level.walls = snapshot.walls;
                level.sectors = snapshot.sectors;
                level.nextWallID = snapshot.nextWallID;
                level.nextSectorID = snapshot.nextSectorID;
                MapQueries::RebuildSectorRuntimeLinks(level);

                spdlog::warn("Staircase geometry rejected on step {}: {}", step.index, result.message);
                lastGeometryError = result.message;
                return false;
            }

            for (const ID sectorID : result.affectedSectorIDs)
                if (std::find(affectedSectorIDs.begin(), affectedSectorIDs.end(), sectorID) == affectedSectorIDs.end())
                    affectedSectorIDs.push_back(sectorID);
        }

        PushGeometryUndoSnapshot(snapshot, "editor.history.create_staircase", static_cast<int>(affectedSectorIDs.size()));

        // Like a single drawn sector, the new steps are not selected or
        // opened in the inspector.

        lastGeometryError.clear();

        return true;
    }

    std::vector<ID> SectorIDsInOrder(const Level& level) {
        std::vector<ID> ids;
        ids.reserve(level.sectors.size());
        for (const Sector& sector : level.sectors) ids.push_back(sector.id);
        return ids;
    }

    void RemapSectorIndices(Level& level, const std::vector<ID>& oldOrder) {
        for (ComponentTransform& transform : level.transforms.components) {
            if (transform.sectorIndex < 0 || transform.sectorIndex >= static_cast<int>(oldOrder.size())) continue;

            const auto found = level.sectorIDToIndex.find(oldOrder[transform.sectorIndex]);
            transform.sectorIndex = found != level.sectorIDToIndex.end() ? found->second : -1;
        }
    }

    void RestoreGeometrySnapshot(const GeometrySnapshot& snapshot) {
        Level& level = LevelManager::CurrentLevel();
        const std::vector<ID> oldOrder = SectorIDsInOrder(level);

        level.walls = snapshot.walls;
        level.sectors = snapshot.sectors;
        level.linedefs = snapshot.linedefs;
        level.nextWallID = snapshot.nextWallID;
        level.nextSectorID = snapshot.nextSectorID;
        level.nextLinedefID = snapshot.nextLinedefID;

        selectedSectorID = snapshot.selectedSectorID;
        selectedWallID = snapshot.selectedWallID;
        selectedWalls = snapshot.selectedWalls;
        selectedLinedefID = snapshot.selectedLinedefID;
        selectedLinedefs = snapshot.selectedLinedefs;
        editingSector = snapshot.editingSector;
        editingWall = snapshot.editingWall;
        editingLinedef = snapshot.editingLinedef;

        // A half-drawn linedef was started against the level as it was.
        drawingLinedef = false;

        // GeometrySnapshot predates the plural sector selection and never
        // captured it, so rather than leaving behind a selection that can
        // name sectors this undo just removed, collapse to the primary the
        // snapshot did capture. That primary is guaranteed to exist: it
        // came out of the same snapshot as level.sectors above.
        selectedSectors.clear();
        if (selectedSectorID != INVALID_ID) selectedSectors.push_back(selectedSectorID);

        MapQueries::RebuildSectorRuntimeLinks(level);
        RemapSectorIndices(level, oldOrder);
    }

    void AddDot(const Vector2& position) {
        Dot dot;
        dot.id = nextDotID++;
        dot.position = position;

        dots.push_back(dot);
        dotIDToIndex[dot.id] = static_cast<int>(dots.size()) - 1;

    }

    void DeleteDot(const ID dotID) {
        const auto it = dotIDToIndex.find(dotID);

        if (it == dotIDToIndex.end()) return;

        const int index = it->second;

        if (index < 0 || index >= static_cast<int>(dots.size())) return;

        dots.erase(dots.begin() + index);

        RebuildDotIDLookup();
    }

    // Deleting a sector returns its space to whatever surrounded it: for
    // an ordinary sector that's the level exterior (its walls were only
    // holding back open space, so they go with it), and for a sector
    // nested inside another it's the enclosing sector, which reclaims
    // the space and inherits anything that was nested deeper still.
    //
    // leaveVoid (Delete and Leave Hole, Ctrl+Delete) keeps the space empty
    // instead: every wall shared with another sector stays, its deleted
    // side now facing a void, and MapTopology keeps that hole from then on.
    // Walls that faced nothing on the far side (the outside, or another
    // void) still go, so the hole joins that space rather than leaving
    // walls with nothing on either side.
    void DeleteSector(const ID sectorID, const bool leaveVoid) {
        Level& level = LevelManager::CurrentLevel();

        const auto it = level.sectorIDToIndex.find(sectorID);

        if (it == level.sectorIDToIndex.end()) {
            return;
        }

        const int index = it->second;

        if (index < 0 || index >= static_cast<int>(level.sectors.size())) {
            return;
        }

        int enclosingLoopIndex = -1;
        const ID enclosingSectorID = FindEnclosingSectorID(level, level.sectors[index], &enclosingLoopIndex);

        level.sectors.erase(level.sectors.begin() + index);

        // Drop the deleted sector out of the multi-selection, and hand the
        // primary to whatever is left rather than closing the inspector on
        // a multi-select - the same rule DeleteWall follows below. The
        // editingSector guard keeps this from *opening* an inspector that
        // wasn't open: unlike walls, selecting a sector on the canvas
        // deliberately doesn't imply editing it.
        const auto selectedIt = std::find(selectedSectors.begin(), selectedSectors.end(), sectorID);
        if (selectedIt != selectedSectors.end()) selectedSectors.erase(selectedIt);

        if (selectedSectorID == sectorID) {
            selectedSectorID = selectedSectors.empty() ? INVALID_ID : selectedSectors.front();
            editingSector = editingSector && selectedSectorID != INVALID_ID;
        }

        if (enclosingSectorID != INVALID_ID && !leaveVoid) {
            for (Sector& sector : level.sectors) {
                if (sector.id != enclosingSectorID) continue;

                if (enclosingLoopIndex < static_cast<int>(sector.innerLoops.size()))
                    sector.innerLoops.erase(sector.innerLoops.begin() + enclosingLoopIndex);
                sector.RecalculateBounds();

                break;
            }
        }

        for (int i = static_cast<int>(level.walls.size()) - 1; i >= 0; --i) {
            Wall& wall = level.walls[i];

            const bool referencedInFront = wall.frontSector == sectorID;
            const bool referencedInBack = wall.backSector == sectorID;

            if (!referencedInFront && !referencedInBack) continue;

            // A wall goes only when it stops separating two different
            // things. Facing open space on its far side is the existing
            // condition; facing the enclosing sector is the same
            // situation one nesting level in, since that sector is about
            // to absorb this space. A wall whose far side is some *other*
            // sector still borders that one and has to stay.
            const ID otherSide = referencedInFront ? wall.backSector : wall.frontSector;

            if (leaveVoid) {
                // A spur inside the sector (it on both sides) has nothing
                // left to separate either.
                if (otherSide == INVALID_ID || otherSide == sectorID) {
                    level.walls.erase(level.walls.begin() + i);
                    continue;
                }

                if (referencedInFront) { wall.frontSector = INVALID_ID; wall.SetFlag(Wall::WallFlag::FRONT_VOID, true); }
                if (referencedInBack) { wall.backSector = INVALID_ID; wall.SetFlag(Wall::WallFlag::BACK_VOID, true); }
                continue;
            }

            // The far side is a hole the enclosing sector is reclaiming
            // this space around: the wall still bounds that hole.
            const bool otherSideIsVoid = referencedInFront ? wall.HasFlag(Wall::WallFlag::BACK_VOID) : wall.HasFlag(Wall::WallFlag::FRONT_VOID);

            if (otherSide == INVALID_ID && otherSideIsVoid && enclosingSectorID != INVALID_ID) {
                if (referencedInFront) wall.frontSector = INVALID_ID;
                if (referencedInBack) wall.backSector = INVALID_ID;
                continue;
            }

            if (otherSide == INVALID_ID || otherSide == enclosingSectorID) {
                level.walls.erase(level.walls.begin() + i);
                continue;
            }

            if (referencedInFront) wall.frontSector = INVALID_ID;
            if (referencedInBack) wall.backSector = INVALID_ID;
        }

        // Nested deletion changes which sectors enclose which, and that
        // can't be patched by hand - deleting one room of a two-room
        // island, for instance, leaves the enclosing sector needing a
        // hole around the *surviving* room, which no amount of editing
        // the old loop produces. Re-derive the sector layer from the
        // walls instead; sectors still enclosed the same way keep their
        // IDs and properties.
        // A hole always re-derives: that's what records it (the walls'
        // void flags) and merges it with any void it now touches.
        if ((enclosingSectorID != INVALID_ID || leaveVoid) && MapTopology::RebuildSectorsFromWalls(level)) return;

        MapQueries::RebuildSectorRuntimeLinks(level);
    }

    // Entity Mode — left click selects/positions only, never opens the inspector.
    void HandleEntityModeLeftClick(const Vector2& point) {
        Entity* entity = EntityAt(point);
        if (entity == nullptr) return;

        // editingEntity intentionally left untouched - SelectEntity only
        // moves the selection, it never opens the inspector.
        SelectEntity(entity->id);
    }

    void DeleteWall(const ID wallID) {
        Level& level = LevelManager::CurrentLevel();

        const auto it = level.wallIDToIndex.find(wallID);
        if (it == level.wallIDToIndex.end()) return;

        const int index = it->second;
        if (index < 0 || index >= static_cast<int>(level.walls.size())) return;

        level.walls.erase(level.walls.begin() + index);

        const auto selectedIt = std::find(selectedWalls.begin(), selectedWalls.end(), wallID);
        if (selectedIt != selectedWalls.end()) selectedWalls.erase(selectedIt);

        // The inspector follows the primary wall, so hand it to whatever
        // is left of the selection rather than closing on a multi-select.
        if (selectedWallID == wallID) {
            selectedWallID = selectedWalls.empty() ? INVALID_ID : selectedWalls.front();
            editingWall    = selectedWallID != INVALID_ID;
        }

        // Was a bare RebuildSectorRuntimeLinks(). Removing a wall can open
        // a sector's boundary, and no amount of relinking fixes that - the
        // sector layer has to be re-derived from the surviving walls (with
        // the relink as the fallback when it can't be).
        RebuildGeometryAfterEdit();
    }

    float DistancePointToSegmentSq(const Vector2& point, const Vector2& a, const Vector2& b) {
        const Vector2 ab = b - a;
        const Vector2 ap = point - a;

        const float abLengthSq = Vector2Math::Dot(ab, ab);

        if (abLengthSq <= 0.00001f) {
            const Vector2 diff = point - a;
            return Vector2Math::Dot(diff, diff);
        }

        float t = Vector2Math::Dot(ap, ab) / abLengthSq;
        t = std::clamp(t, 0.0f, 1.0f);

        const Vector2 closestPoint = {
            a.x + ab.x * t,
            a.y + ab.y * t
        };

        const Vector2 diff = point - closestPoint;
        return Vector2Math::Dot(diff, diff);
    }

    int GetWallAtPoint(const Vector2& worldPoint) {
        Level& level = LevelManager::CurrentLevel();

        // Shared with Geometry Mode's handles (WALL_ENDPOINT_PICK_RADIUS_PIXELS)
        // so body and endpoint picking use one consistent, zoom-independent
        // tolerance instead of two numbers that can drift apart.
        constexpr float clickRadiusPixels = WALL_PICK_RADIUS_PIXELS;
        const float safeZoom = std::max(editorZoom, 0.0001f);

        const float clickRadiusWorld = clickRadiusPixels / safeZoom;
        const float clickRadiusSq = clickRadiusWorld * clickRadiusWorld;

        int closestWallIndex = -1;
        float closestDistanceSq = clickRadiusSq;

        for (int i = 0; i < static_cast<int>(level.walls.size()); ++i) {
            const Wall& wall = level.walls[i];

            // Filtered out in the Geometry Mode panel: drawn dimmed, never picked.
            if (currentMode == MODE_GEOMETRY && !WallPassesFilter(wall)) continue;

            const float distanceSq = DistancePointToSegmentSq(
                worldPoint,
                wall.start,
                wall.end
            );

            if (distanceSq <= closestDistanceSq) {
                closestDistanceSq = distanceSq;
                closestWallIndex = i;
            }
        }

        return closestWallIndex;
    }

    // =========================================================================
    //  Geometry / Wall Edit Mode
    // =========================================================================
    //
    // Picking, selection and wall editing for MODE_GEOMETRY.
    //
    // Moving geometry edits the sectors in place rather than re-deriving
    // them. A Sector carries far more than its outline - floors, wall/
    // floor/ceiling textures, light, colours, its ID and its entity list -
    // and none of that can be recovered from the wall graph, so rebuilding
    // the sector layer after every drag would quietly reset it. Since a
    // move doesn't change *which* faces exist, only where their corners
    // are, the correct sector is the one already there with its boundary
    // points moved and its triangles regenerated.
    namespace {
        // Regenerates `sector.triangles` from its current boundary. Kept
        // defensive about degenerate input: a drag that lands one corner
        // exactly on top of its neighbour collapses an edge to nothing,
        // and feeding that to the triangulator produces garbage rather
        // than an error.
        void RetriangulateSector(Sector& sector) {
            std::vector<Vector2> outerRing = DedupeConsecutivePoints(sector.vertices);

            // DedupeConsecutivePoints only looks at adjacent entries in a
            // linear list, so a ring that closes back onto its own first
            // point needs that trailing duplicate stripped separately.
            if (outerRing.size() >= 2 && SamePoint(outerRing.front(), outerRing.back())) outerRing.pop_back();

            if (outerRing.size() < 3) {
                sector.triangles.clear();
                return;
            }

            std::vector<std::vector<Vector2>> holeRings;
            holeRings.reserve(sector.innerLoops.size());

            for (const std::vector<Vector2>& innerLoop : sector.innerLoops) {
                std::vector<Vector2> holeRing = DedupeConsecutivePoints(innerLoop);

                if (holeRing.size() >= 2 && SamePoint(holeRing.front(), holeRing.back())) holeRing.pop_back();
                if (holeRing.size() >= 3) holeRings.push_back(std::move(holeRing));
            }

            if (holeRings.empty()) {
                sector.triangles = Geometry::Triangulate(outerRing);
                return;
            }

            // Hole-aware overload, mirroring the (outer, innerLoops, ...)
            // pair Geometry::IsPointInPolygon already takes. If the
            // Geometry header spells this differently, this is the only
            // line that needs adjusting.
            sector.triangles = Geometry::Triangulate(outerRing, holeRings);
        }
    }

    ID PickWallAt(const Vector2& mouseWorld) {
        const Level& level = LevelManager::CurrentLevel();

        const int index = GetWallAtPoint(mouseWorld);
        if (index < 0 || index >= static_cast<int>(level.walls.size())) return INVALID_ID;

        return level.walls[index].id;
    }

    bool PickSelectedWallEndpointAt(const Vector2& mouseWorld, ID* outWallID, bool* outIsStart) {
        const Level& level = LevelManager::CurrentLevel();

        const float safeZoom = std::max(editorZoom, 0.0001f);
        const float pickRadiusWorld = WALL_ENDPOINT_PICK_RADIUS_PIXELS / safeZoom;

        float bestDistSq = pickRadiusWorld * pickRadiusWorld;
        bool found = false;

        for (const ID wallID : selectedWalls) {
            const auto it = level.wallIDToIndex.find(wallID);
            if (it == level.wallIDToIndex.end()) continue;

            const int index = it->second;
            if (index < 0 || index >= static_cast<int>(level.walls.size())) continue;

            const Wall& wall = level.walls[index];

            const float startDistSq = Vector2Math::DistanceSquared(mouseWorld, wall.start);

            if (startDistSq <= bestDistSq) {
                bestDistSq = startDistSq;
                if (outWallID != nullptr) *outWallID = wall.id;
                if (outIsStart != nullptr) *outIsStart = true;
                found = true;
            }

            const float endDistSq = Vector2Math::DistanceSquared(mouseWorld, wall.end);

            if (endDistSq <= bestDistSq) {
                bestDistSq = endDistSq;
                if (outWallID != nullptr) *outWallID = wall.id;
                if (outIsStart != nullptr) *outIsStart = false;
                found = true;
            }
        }

        return found;
    }

    void ClearWallSelection() {
        selectedWalls.clear();
        selectedWallID = INVALID_ID;
        editingWall = false;
    }

    void SelectWall(const ID wallID) {
        if (wallID == INVALID_ID) {
            ClearWallSelection();
            return;
        }

        selectedWalls.clear();
        selectedWalls.push_back(wallID);

        // Selecting a wall always opens the inspector - that is the whole
        // point of the mode, and it is the same panel the hierarchy opens.
        selectedWallID = wallID;
        editingWall = true;
    }

    void ToggleWallSelection(const ID wallID) {
        if (wallID == INVALID_ID) return;

        const auto it = std::find(selectedWalls.begin(), selectedWalls.end(), wallID);

        if (it != selectedWalls.end()) {
            selectedWalls.erase(it);

            if (selectedWallID == wallID) {
                selectedWallID = selectedWalls.empty() ? INVALID_ID : selectedWalls.back();
                editingWall = selectedWallID != INVALID_ID;
            }

            return;
        }

        selectedWalls.push_back(wallID);

        selectedWallID = wallID;
        editingWall = true;
    }

    void ExtendWallSelectionTo(const ID wallID) {
        if (wallID == INVALID_ID) return;

        if (selectedWallID == INVALID_ID) {
            SelectWall(wallID);
            return;
        }

        const Level& level = LevelManager::CurrentLevel();

        const ID firstID = std::min(wallID, selectedWallID);
        const ID lastID = std::max(wallID, selectedWallID);

        selectedWalls.clear();

        for (const Wall& wall : level.walls)
            if (wall.id >= firstID && wall.id <= lastID) selectedWalls.push_back(wall.id);

        selectedWallID = wallID;
        editingWall = true;
    }

    // =========================================================================
    //  Linedef Mode — picking, selection, snapping
    // =========================================================================

    void SetLinedefMode(const bool enabled) {
        if (linedefMode == enabled) return;

        linedefMode = enabled;
        drawingLinedef = false;
        hoveredWallID = INVALID_ID;
        hoveredLinedefID = INVALID_ID;

        // Only one kind is editable at a time, so the other one's selection
        // (and inspector) would be left with nothing to act on.
        if (enabled) ClearWallSelection();
        else ClearLinedefSelection();
    }

    ID PickLinedefAt(const Vector2& mouseWorld) {
        const Level& level = LevelManager::CurrentLevel();

        const float safeZoom = std::max(editorZoom, 0.0001f);
        const float clickRadiusWorld = WALL_PICK_RADIUS_PIXELS / safeZoom;

        ID closestID = INVALID_ID;
        float closestDistanceSq = clickRadiusWorld * clickRadiusWorld;

        for (const Linedef& linedef : level.linedefs) {
            const float distanceSq = DistancePointToSegmentSq(mouseWorld, linedef.start, linedef.end);

            if (distanceSq <= closestDistanceSq) {
                closestDistanceSq = distanceSq;
                closestID = linedef.id;
            }
        }

        return closestID;
    }

    bool PickSelectedLinedefEndpointAt(const Vector2& mouseWorld, ID* outLinedefID, bool* outIsStart) {
        const Level& level = LevelManager::CurrentLevel();

        const float safeZoom = std::max(editorZoom, 0.0001f);
        const float pickRadiusWorld = WALL_ENDPOINT_PICK_RADIUS_PIXELS / safeZoom;

        float bestDistSq = pickRadiusWorld * pickRadiusWorld;
        bool found = false;

        for (const ID linedefID : selectedLinedefs) {
            const Linedef* linedef = level.GetLinedef(linedefID);
            if (linedef == nullptr) continue;

            const float startDistSq = Vector2Math::DistanceSquared(mouseWorld, linedef->start);

            if (startDistSq <= bestDistSq) {
                bestDistSq = startDistSq;
                if (outLinedefID != nullptr) *outLinedefID = linedef->id;
                if (outIsStart != nullptr) *outIsStart = true;
                found = true;
            }

            const float endDistSq = Vector2Math::DistanceSquared(mouseWorld, linedef->end);

            if (endDistSq <= bestDistSq) {
                bestDistSq = endDistSq;
                if (outLinedefID != nullptr) *outLinedefID = linedef->id;
                if (outIsStart != nullptr) *outIsStart = false;
                found = true;
            }
        }

        return found;
    }

    bool PickUnselectedLinedefEndpointAt(const Vector2& mouseWorld, Vector2* outPoint) {
        const Level& level = LevelManager::CurrentLevel();

        const float safeZoom = std::max(editorZoom, 0.0001f);
        const float pickRadiusWorld = WALL_ENDPOINT_PICK_RADIUS_PIXELS / safeZoom;

        // Two end zones plus this much line between them, in pixels.
        constexpr float MIN_MIDDLE_PIXELS = 8.0f;
        const float minLengthWorld = (WALL_ENDPOINT_PICK_RADIUS_PIXELS * 2.0f + MIN_MIDDLE_PIXELS) / safeZoom;

        float bestDistSq = pickRadiusWorld * pickRadiusWorld;
        bool found = false;

        for (const Linedef& linedef : level.linedefs) {
            if (linedef.length < minLengthWorld) continue;
            if (std::ranges::find(selectedLinedefs, linedef.id) != selectedLinedefs.end()) continue;

            for (const Vector2& end : {linedef.start, linedef.end}) {
                const float distSq = Vector2Math::DistanceSquared(mouseWorld, end);
                if (distSq > bestDistSq) continue;

                bestDistSq = distSq;
                if (outPoint != nullptr) *outPoint = end;
                found = true;
            }
        }

        return found;
    }

    void ClearLinedefSelection() {
        selectedLinedefs.clear();
        selectedLinedefID = INVALID_ID;
        editingLinedef = false;
    }

    void SelectLinedef(const ID linedefID) {
        if (linedefID == INVALID_ID) {
            ClearLinedefSelection();
            return;
        }

        selectedLinedefs.clear();
        selectedLinedefs.push_back(linedefID);

        selectedLinedefID = linedefID;
        editingLinedef = true;
    }

    void ToggleLinedefSelection(const ID linedefID) {
        if (linedefID == INVALID_ID) return;

        const auto it = std::find(selectedLinedefs.begin(), selectedLinedefs.end(), linedefID);

        if (it != selectedLinedefs.end()) {
            selectedLinedefs.erase(it);

            if (selectedLinedefID == linedefID) {
                selectedLinedefID = selectedLinedefs.empty() ? INVALID_ID : selectedLinedefs.back();
                editingLinedef = selectedLinedefID != INVALID_ID;
            }

            return;
        }

        selectedLinedefs.push_back(linedefID);

        selectedLinedefID = linedefID;
        editingLinedef = true;
    }

    void ExtendLinedefSelectionTo(const ID linedefID) {
        if (linedefID == INVALID_ID) return;

        if (selectedLinedefID == INVALID_ID) {
            SelectLinedef(linedefID);
            return;
        }

        const Level& level = LevelManager::CurrentLevel();

        const ID firstID = std::min(linedefID, selectedLinedefID);
        const ID lastID = std::max(linedefID, selectedLinedefID);

        selectedLinedefs.clear();

        for (const Linedef& linedef : level.linedefs)
            if (linedef.id >= firstID && linedef.id <= lastID) selectedLinedefs.push_back(linedef.id);

        selectedLinedefID = linedefID;
        editingLinedef = true;
    }

    Vector2 ResolveLinedefSnapPoint(const Vector2& mouseWorld, const std::vector<ID>& ignoredLinedefIDs) {
        // Walls and dots are never moved by a linedef edit, so the usual
        // snap needs nothing ignored.
        const Vector2 usual = ResolveSnapPoint(mouseWorld);
        if (!vertexSnapEnabled) return usual;

        constexpr float snapRadiusPixels = 12.0f;
        const float safeZoom = std::max(editorZoom, 0.0001f);
        const float snapRadiusWorld = snapRadiusPixels / safeZoom;

        Vector2 best{};
        float bestDistSq = snapRadiusWorld * snapRadiusWorld;
        bool found = false;

        for (const Linedef& linedef : LevelManager::CurrentLevel().linedefs) {
            if (std::ranges::find(ignoredLinedefIDs, linedef.id) != ignoredLinedefIDs.end()) continue;

            for (const Vector2& candidate : {linedef.start, linedef.end}) {
                const float distSq = Vector2Math::DistanceSquared(mouseWorld, candidate);
                if (distSq > bestDistSq) continue;

                bestDistSq = distSq;
                best = candidate;
                found = true;
            }
        }

        if (!found) return usual;

        // A wall corner or dot nearer than the nearest linedef end still
        // wins; a grid point or a point along a wall doesn't.
        const auto isCorner = [&](const Vector2& point) {
            for (const Wall& wall : LevelManager::CurrentLevel().walls)
                if (SamePoint(wall.start, point) || SamePoint(wall.end, point)) return true;

            for (const Dot& dot : dots)
                if (SamePoint(dot.position, point)) return true;

            return false;
        };

        if (isCorner(usual) && Vector2Math::DistanceSquared(mouseWorld, usual) < bestDistSq) return usual;

        return best;
    }

    void MoveSharedEndpoint(const Vector2& from, const Vector2& to) {
        if (SamePoint(from, to)) return;

        Level& level = LevelManager::CurrentLevel();

        // Every wall touching that corner moves with it - that is what
        // stops a shared vertex from being torn into two coincident-then-
        // divergent points and silently breaking the sector loops built
        // on top of it.
        for (Wall& wall : level.walls) {
            const bool touchesStart = SamePoint(wall.start, from);
            const bool touchesEnd = SamePoint(wall.end, from);

            if (touchesStart) wall.start = to;
            if (touchesEnd) wall.end = to;

            // length/dir/normal are cached from start/end and nothing else
            // in a move path refreshes them.
            if (touchesStart || touchesEnd) wall.RefreshDerived();
        }

        // ...and so does every sector corner sitting on it. The sector
        // keeps its identity and all its properties; only the point moves.
        for (Sector& sector : level.sectors) {
            bool touched = false;

            for (Vector2& vertex : sector.vertices) {
                if (!SamePoint(vertex, from)) continue;

                vertex = to;
                touched = true;
            }

            for (std::vector<Vector2>& innerLoop : sector.innerLoops) {
                for (Vector2& vertex : innerLoop) {
                    if (!SamePoint(vertex, from)) continue;

                    vertex = to;
                    touched = true;
                }
            }

            if (touched) RetriangulateSector(sector);
        }
    }

    void ApplyGeometryDragOffset(const std::vector<Wall>& originalWalls,
                                 const std::vector<Sector>& originalSectors,
                                 const std::vector<Vector2>& movingPoints,
                                 const Vector2& delta) {
        ApplyGeometryPointMap(originalWalls, originalSectors, movingPoints, [&delta](const Vector2& point) -> Vector2 {
            return {point.x + delta.x, point.y + delta.y};
        });
    }

    void ApplyGeometryPointMap(const std::vector<Wall>& originalWalls,
                               const std::vector<Sector>& originalSectors,
                               const std::vector<Vector2>& movingPoints,
                               const std::function<Vector2(const Vector2&)>& offset) {
        Level& level = LevelManager::CurrentLevel();

        const auto follows = [&](const Vector2& point) {
            for (const Vector2& movingPoint : movingPoints)
                if (SamePoint(movingPoint, point)) return true;

            return false;
        };

        std::unordered_map<ID, const Wall*> originalWallByID;
        originalWallByID.reserve(originalWalls.size());

        for (const Wall& wall : originalWalls) originalWallByID[wall.id] = &wall;

        // Recomputed from the drag-start capture rather than nudged, so a
        // point that is shared by several walls lands on exactly the same
        // coordinate in all of them however many frames the drag lasts -
        // SamePoint()'s exact comparison depends on that.
        for (Wall& wall : level.walls) {
            const auto it = originalWallByID.find(wall.id);
            if (it == originalWallByID.end()) continue;

            const Wall& original = *it->second;

            wall.start = follows(original.start) ? offset(original.start) : original.start;
            wall.end = follows(original.end) ? offset(original.end) : original.end;
            wall.RefreshDerived();
        }

        std::unordered_map<ID, const Sector*> originalSectorByID;
        originalSectorByID.reserve(originalSectors.size());

        for (const Sector& sector : originalSectors) originalSectorByID[sector.id] = &sector;

        // The sector objects themselves are never replaced - only the
        // boundary points that the drag moves, plus the triangles derived
        // from them. Everything else a Sector carries (floors, textures,
        // light, colours, entitiesInside) is left exactly as it was, which
        // is the whole reason moves don't go through MapTopology.
        for (Sector& sector : level.sectors) {
            const auto it = originalSectorByID.find(sector.id);
            if (it == originalSectorByID.end()) continue;

            const Sector& original = *it->second;

            bool touched = false;

            const auto rewriteLoop = [&](std::vector<Vector2>& target, const std::vector<Vector2>& source) {
                target = source;

                for (Vector2& point : target) {
                    if (!follows(point)) continue;

                    point = offset(point);
                    touched = true;
                }
            };

            rewriteLoop(sector.vertices, original.vertices);

            sector.innerLoops.resize(original.innerLoops.size());

            for (std::size_t loopIndex = 0; loopIndex < original.innerLoops.size(); ++loopIndex)
                rewriteLoop(sector.innerLoops[loopIndex], original.innerLoops[loopIndex]);

            // Only the sectors the drag actually reaches pay for
            // triangulation, and only while they're being dragged.
            if (touched) RetriangulateSector(sector);
        }
    }

    void RebuildGeometryAfterMove() {
        // Deliberately NOT MapTopology::RebuildSectorsFromWalls: the
        // sector layer is already correct (its points moved with the walls
        // and its triangles were regenerated as they moved), and
        // re-deriving it would replace every Sector with a freshly built
        // one, losing textures, floor/ceiling heights, light and colours.
        // All that's left is to refresh the ID lookups and the
        // sector/wall/entity links that point into them.
        MapQueries::RebuildSectorRuntimeLinks(LevelManager::CurrentLevel());
    }

    void RebuildGeometryAfterEdit() {
        Level& level = LevelManager::CurrentLevel();

        // For edits that changed which faces exist, where re-deriving is
        // the only correct answer - see RebuildGeometryAfterMove() for the
        // move case, which must NOT come through here.
        //
        // RebuildSectorsFromWalls re-derives sector loops, holes and
        // triangulation from the wall graph and relinks the runtime data
        // itself on success (the same contract DeleteSector relies on for
        // its nested case); if it can't reconcile the level, the plain
        // relink at least leaves the ID lookups valid.
        if (MapTopology::RebuildSectorsFromWalls(level)) return;

        MapQueries::RebuildSectorRuntimeLinks(level);
    }

    void RebuildGeometryAfterWallDrag(const std::vector<Vector2>& movedPoints,
                                      const std::vector<ID>& draggedWallIDs) {
        Level& level = LevelManager::CurrentLevel();

        // A moved point now sitting on a corner of a wall the drag didn't
        // touch joins two pieces of geometry without any wall overlapping,
        // so PlanarizeWalls alone wouldn't notice it.
        bool joinedCorner = false;

        for (const Wall& wall : level.walls) {
            if (std::ranges::find(draggedWallIDs, wall.id) != draggedWallIDs.end()) continue;

            for (const Vector2& moved : movedPoints) {
                if (MapTopology::PointsEquivalent(moved, wall.start) || MapTopology::PointsEquivalent(moved, wall.end)) {
                    joinedCorner = true;
                    break;
                }
            }

            if (joinedCorner) break;
        }

        std::vector<Wall> walls = level.walls;
        ID nextWallID = level.nextWallID;

        const bool planarized = MapTopology::PlanarizeWalls(walls, nextWallID, draggedWallIDs);

        // Nothing landed on anything: keep the sectors exactly as the drag
        // left them, with everything a re-derive would drop (tags, ...).
        if (!joinedCorner && !planarized) {
            RebuildGeometryAfterMove();
            return;
        }

        level.walls = std::move(walls);
        level.nextWallID = nextWallID;

        RebuildGeometryAfterEdit();
    }

    void DeleteSelectedWalls() {
        if (selectedWalls.empty()) return;

        Level& level = LevelManager::CurrentLevel();

        const std::vector<ID> wallsToDelete = selectedWalls;

        // One undo entry and one topology rebuild for the whole
        // selection, rather than one of each per wall.
        PushGeometryUndoSnapshot(CaptureGeometryUndoSnapshot(), "editor.history.delete_walls", static_cast<int>(wallsToDelete.size()));

        ClearWallSelection();

        for (int i = static_cast<int>(level.walls.size()) - 1; i >= 0; --i) {
            const ID wallID = level.walls[i].id;

            if (std::find(wallsToDelete.begin(), wallsToDelete.end(), wallID) == wallsToDelete.end()) continue;

            level.walls.erase(level.walls.begin() + i);
        }

        RebuildGeometryAfterEdit();
    }

    // =========================================================================
    //  Geometry Mode panel actions
    // =========================================================================

    namespace {
        // Map units one repeat of a frame's texture covers at scale 1
        // (GetTextureTileSize() in Rendering.vs.glsl). A wall's U is
        // s * scale / tile + offset / tile. Every frame has its own texture
        // and placement, so the tools below work frame by frame.
        Vector2 SurfaceTile(const TextureFrame& frame) {
            return TextureTiling::GetTileSize(frame.texture);
        }

        // Neither half of a split may be shorter than this.
        constexpr float MIN_SPLIT_LENGTH = 0.5f;

        bool NearlySame(const Vector2& a, const Vector2& b) {
            return MapTopology::PointsEquivalent(a, b);
        }

        Wall* FindWall(Level& level, const ID wallID) {
            const auto it = level.wallIDToIndex.find(wallID);
            if (it == level.wallIDToIndex.end() || it->second < 0 || it->second >= static_cast<int>(level.walls.size())) return nullptr;

            return &level.walls[it->second];
        }

        bool IsWallSelected(const ID wallID) {
            return std::find(selectedWalls.begin(), selectedWalls.end(), wallID) != selectedWalls.end();
        }

        // An offset only matters modulo one repeat; keeps the numbers small.
        float WrapTextureOffset(const TextureFrame& frame, const float offset) {
            const float tile = SurfaceTile(frame).x;
            const float wrapped = std::fmod(offset, tile);
            return wrapped < 0.0f ? wrapped + tile : wrapped;
        }

        // +1 when U grows from start to end, -1 when Flip X reverses it.
        float USign(const TextureFrame& frame) {
            return frame.flipTextureX ? -1.0f : 1.0f;
        }

        // Calls edit(loop) on every sector outline, outer rings and holes,
        // and re-triangulates each sector whose outline changed.
        template<typename F>
        void EditSectorLoops(Level& level, F&& edit) {
            for (Sector& sector : level.sectors) {
                bool changed = edit(sector.vertices);

                for (std::vector<Vector2>& hole : sector.innerLoops) changed = edit(hole) || changed;

                if (changed) RetriangulateSector(sector);
            }
        }

        // Puts `point` between a and b wherever they are neighbours in `loop`.
        bool InsertIntoEdge(std::vector<Vector2>& loop, const Vector2& a, const Vector2& b, const Vector2& point) {
            const size_t count = loop.size();
            if (count < 2) return false;

            for (size_t i = 0; i < count; ++i) {
                const Vector2& p = loop[i];
                const Vector2& q = loop[(i + 1) % count];

                if ((NearlySame(p, a) && NearlySame(q, b)) || (NearlySame(p, b) && NearlySame(q, a))) {
                    loop.insert(loop.begin() + static_cast<std::ptrdiff_t>(i + 1), point);
                    return true;
                }
            }

            return false;
        }

        // Removes `point` from `loop`, keeping a closing duplicate if it had one.
        bool RemoveFromLoop(std::vector<Vector2>& loop, const Vector2& point) {
            const bool closed = loop.size() >= 2 && NearlySame(loop.front(), loop.back());
            const size_t before = loop.size();

            std::erase_if(loop, [&point](const Vector2& p) { return NearlySame(p, point); });

            if (closed && loop.size() >= 2 && !NearlySame(loop.front(), loop.back())) loop.push_back(loop.front());

            return loop.size() != before;
        }

        // The split itself, without undo. Returns the new half's ID, or
        // INVALID_ID if the point is too close to an end.
        ID SplitWallNoUndo(Level& level, const ID wallID, const Vector2& point) {
            Wall* wall = FindWall(level, wallID);
            if (wall == nullptr) return INVALID_ID;

            const Vector2 splitPoint = MapTopology::ClosestPointOnSegment(point, wall->start, wall->end);
            const float startDistance = std::sqrt(Vector2Math::DistanceSquared(wall->start, splitPoint));
            const float endDistance = std::sqrt(Vector2Math::DistanceSquared(splitPoint, wall->end));

            if (startDistance < MIN_SPLIT_LENGTH || endDistance < MIN_SPLIT_LENGTH) return INVALID_ID;

            const Vector2 oldStart = wall->start;
            const Vector2 oldEnd = wall->end;

            // Seen from the back, U starts at the wall's start: the second
            // half starts its U at the split point, so its offset moves on by
            // the length of the first half. Seen from the front U starts at
            // the end, so the first half's offset moves on by the second's.
            Wall second = *wall;
            second.id = level.nextWallID++;
            second.start = splitPoint;

            for (const WallSurfaceSlot slot : WALL_SURFACE_SLOTS) {
                const bool seenFromFront = WallPieces::SeenFromFront(level, *wall, slot);
                Wall& shifted = seenFromFront ? *wall : second;
                const float shift = seenFromFront ? endDistance : startDistance;

                shifted.Surface(slot).texture.ForEachFrame([&](TextureFrame& frame) {
                    frame.textureOffset.x = WrapTextureOffset(frame, frame.textureOffset.x + USign(frame) * shift * frame.textureScale.x);
                });
            }

            second.RefreshDerived();

            wall->end = splitPoint;
            wall->RefreshDerived();

            const bool wasSelected = IsWallSelected(wallID);

            // `wall` is not used after this, push_back may move it.
            level.walls.push_back(second);
            if (wasSelected) selectedWalls.push_back(second.id);

            EditSectorLoops(level, [&](std::vector<Vector2>& loop) {
                return InsertIntoEdge(loop, oldStart, oldEnd, splitPoint);
            });

            RebuildGeometryAfterMove();

            return second.id;
        }

        // How many walls start or end at `point`.
        int WallsAtPoint(const Level& level, const Vector2& point) {
            int count = 0;

            for (const Wall& wall : level.walls)
                if (NearlySame(wall.start, point) || NearlySame(wall.end, point)) ++count;

            return count;
        }

        // Joins `second` onto `first` if they qualify (see MergeSelectedWalls).
        bool TryMergeWalls(Level& level, const ID firstID, const ID secondID) {
            Wall* first = FindWall(level, firstID);
            Wall* second = FindWall(level, secondID);
            if (first == nullptr || second == nullptr || first == second) return false;

            const bool firstEndShared = NearlySame(first->end, second->start) || NearlySame(first->end, second->end);
            const bool firstStartShared = NearlySame(first->start, second->start) || NearlySame(first->start, second->end);
            if (firstEndShared == firstStartShared) return false; // no shared corner, or both (a two-wall loop)

            const Vector2 shared = firstEndShared ? first->end : first->start;
            const Vector2 firstFar = firstEndShared ? first->start : first->end;
            const bool secondStartShared = NearlySame(second->start, shared);
            const Vector2 secondFar = secondStartShared ? second->end : second->start;

            if (WallsAtPoint(level, shared) != 2) return false;

            // Straight on through the shared corner.
            const Vector2 inDirection = Vector2Math::Normalized(shared - firstFar);
            const Vector2 outDirection = Vector2Math::Normalized(secondFar - shared);
            const float cross = inDirection.x * outDirection.y - inDirection.y * outDirection.x;
            if (std::abs(cross) > 0.001f || Vector2Math::Dot(inDirection, outDirection) <= 0.0f) return false;

            // Same sector on each side, accounting for which way each runs.
            const bool sameDirection = firstEndShared == secondStartShared;
            const bool sameSides = sameDirection
                ? first->frontSector == second->frontSector && first->backSector == second->backSector
                : first->frontSector == second->backSector && first->backSector == second->frontSector;
            if (!sameSides) return false;

            const float secondLength = std::sqrt(Vector2Math::DistanceSquared(shared, secondFar));

            // U starts at the start seen from the back and at the end seen
            // from the front. When the end it starts at moves back, the
            // offset moves back by the same length to keep the texture still.
            for (const WallSurfaceSlot slot : WALL_SURFACE_SLOTS) {
                const bool seenFromFront = WallPieces::SeenFromFront(level, *first, slot);
                if (seenFromFront != firstEndShared) continue;

                first->Surface(slot).texture.ForEachFrame([&](TextureFrame& frame) {
                    frame.textureOffset.x = WrapTextureOffset(frame, frame.textureOffset.x - USign(frame) * secondLength * frame.textureScale.x);
                });
            }

            if (firstEndShared) first->end = secondFar;
            else first->start = secondFar;

            first->RefreshDerived();

            std::erase(selectedWalls, secondID);
            if (selectedWallID == secondID) selectedWallID = firstID;
            if (hoveredWallID == secondID) hoveredWallID = INVALID_ID;

            std::erase_if(level.walls, [secondID](const Wall& wall) { return wall.id == secondID; });

            EditSectorLoops(level, [&shared](std::vector<Vector2>& loop) { return RemoveFromLoop(loop, shared); });

            // The erase moved walls; the next lookup needs fresh indices.
            MapQueries::RebuildSectorRuntimeLinks(level);

            return true;
        }

        // A wall in the chain walk: d = +1 when walked start to end.
        struct ChainStep {
            ID wallID = INVALID_ID;
            float direction = 1.0f;
        };

        // Selected walls connected to the primary, walked forwards from its
        // end and backwards from its start. A fork takes the first match.
        void WalkSelectedChain(Level& level, const Wall& primary, std::vector<ChainStep>& forward, std::vector<ChainStep>& backward) {
            std::vector<ID> visited = {primary.id};

            const auto walk = [&](Vector2 point, const bool forwards, std::vector<ChainStep>& steps) {
                while (true) {
                    bool found = false;

                    for (const ID wallID : selectedWalls) {
                        if (std::find(visited.begin(), visited.end(), wallID) != visited.end()) continue;

                        const Wall* wall = FindWall(level, wallID);
                        if (wall == nullptr) continue;

                        // Forwards a wall is entered at `point`; backwards it is left there.
                        const bool startHere = NearlySame(wall->start, point);
                        const bool endHere = NearlySame(wall->end, point);
                        if (!startHere && !endHere) continue;

                        const bool runsStartToEnd = forwards ? startHere : endHere;

                        steps.push_back({wallID, runsStartToEnd ? 1.0f : -1.0f});
                        visited.push_back(wallID);
                        point = startHere ? wall->end : wall->start;
                        found = true;
                        break;
                    }

                    if (!found) return;
                }
            };

            walk(primary.end, true, forward);
            walk(primary.start, false, backward);
        }

        // Sets the frame so its U reads `entryU` where the walk enters the
        // wall and grows by `chainSign` per map unit along the walk. Returns
        // the U where the walk leaves it. Seen from the front, U is measured
        // from the wall's end (WallPieces::UDistance).
        float ContinueChain(TextureFrame& frame, const float length, const float direction, const bool seenFromFront, const float chainSign, const float entryU) {
            const float sideSign = seenFromFront ? -1.0f : 1.0f;
            const float sign = direction * chainSign * sideSign;
            frame.flipTextureX = sign < 0.0f;

            const float tile = SurfaceTile(frame).x;
            const float entryS = direction > 0.0f ? 0.0f : length;
            const float entryDistance = WallPieces::UDistance(length, entryS, seenFromFront);
            frame.textureOffset.x = WrapTextureOffset(frame, tile * entryU - sign * entryDistance * frame.textureScale.x);

            return entryU + chainSign * length * frame.textureScale.x / tile;
        }

        // The same entry U on every frame of the surface; the walk goes on
        // from where its first frame leaves the wall.
        float ContinueChain(WallSurface& surface, const float length, const float direction, const bool seenFromFront, const float chainSign, const float entryU) {
            float exitU = entryU;
            for (size_t i = 0; i < surface.texture.frames.size(); ++i) {
                const float u = ContinueChain(surface.texture.frames[i], length, direction, seenFromFront, chainSign, entryU);
                if (i == 0) exitU = u;
            }
            return exitU;
        }

        // Moves the given entities, recording one undo entry if any moved.
        template<typename F>
        int MoveSelectedEntities(const char* labelKey, F&& newPosition) {
            Level& level = LevelManager::CurrentLevel();

            EntityTransformUndo undo;
            int moved = 0;

            for (const ID entityID : selectedEntities) {
                ComponentTransform* transform = level.transforms.Get(entityID);
                if (transform == nullptr) continue;

                const Vector3 before = transform->position;
                const Vector3 after = newPosition(entityID, before);
                if (after.x == before.x && after.y == before.y && after.z == before.z) continue;

                undo.positions.emplace_back(entityID, before);
                transform->SetPosition(after);
                transform->isDirty = true;
                ++moved;
            }

            if (moved > 0) {
                PushEntityPositionsUndo(std::move(undo), labelKey, moved);
                MarkUnsavedChanges();
            }

            return moved;
        }

        // The selected entities that have a world Transform.
        std::vector<ComponentTransform*> SelectedTransforms(Level& level) {
            std::vector<ComponentTransform*> transforms;

            for (const ID entityID : selectedEntities)
                if (ComponentTransform* transform = level.transforms.Get(entityID)) transforms.push_back(transform);

            return transforms;
        }

        // A prefab file name from an entity name: no path separators or
        // characters Windows refuses.
        std::string PrefabFileStem(const std::string& entityName) {
            std::string stem;

            for (const char c : entityName) stem += std::string_view("\\/:*?\"<>|").find(c) == std::string_view::npos ? c : '_';

            while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();

            return stem.empty() ? "Entity" : stem;
        }
    }

    bool SplitWallAt(const ID wallID, const Vector2& point) {
        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        if (SplitWallNoUndo(level, wallID, point) == INVALID_ID) return false;

        PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.split_wall");
        MarkUnsavedChanges();
        return true;
    }

    int SplitSelectedWallsAtMidpoint() {
        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        int split = 0;

        // Copied: each split adds its new half to the selection.
        for (const ID wallID : std::vector<ID>(selectedWalls)) {
            const Wall* wall = FindWall(level, wallID);
            if (wall == nullptr) continue;

            const Vector2 midpoint = {(wall->start.x + wall->end.x) * 0.5f, (wall->start.y + wall->end.y) * 0.5f};
            if (SplitWallNoUndo(level, wallID, midpoint) != INVALID_ID) ++split;
        }

        if (split > 0) {
            PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.split_walls", split);
            MarkUnsavedChanges();
        }

        return split;
    }

    // =========================================================================
    //  Linedef Mode — adding, deleting, splitting
    // =========================================================================

    bool AddLinedef(const Vector2& start, const Vector2& end) {
        if (SamePoint(start, end)) return false;

        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();

        Linedef linedef(start, end);
        linedef.id = level.nextLinedefID++;

        level.linedefs.push_back(std::move(linedef));
        level.linedefIDToIndex[level.linedefs.back().id] = static_cast<int>(level.linedefs.size()) - 1;

        // Selected so it can be dragged straight away; the inspector stays
        // closed until it is right clicked, like a left-clicked wall.
        SelectLinedef(level.linedefs.back().id);
        editingLinedef = false;

        PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.draw_linedef");
        return true;
    }

    void DeleteSelectedLinedefs() {
        if (selectedLinedefs.empty()) return;

        Level& level = LevelManager::CurrentLevel();

        const std::vector<ID> linedefsToDelete = selectedLinedefs;

        PushGeometryUndoSnapshot(CaptureGeometryUndoSnapshot(), "editor.history.delete_linedefs", static_cast<int>(linedefsToDelete.size()));

        ClearLinedefSelection();

        std::erase_if(level.linedefs, [&](const Linedef& linedef) {
            return std::ranges::find(linedefsToDelete, linedef.id) != linedefsToDelete.end();
        });

        MapQueries::RebuildLinedefIDLookup(level);
    }

    namespace {
        ID SplitLinedefNoUndo(Level& level, const ID linedefID, const Vector2& point) {
            Linedef* linedef = level.GetLinedef(linedefID);
            if (linedef == nullptr) return INVALID_ID;

            const Vector2 splitPoint = MapTopology::ClosestPointOnSegment(point, linedef->start, linedef->end);
            const float startDistance = std::sqrt(Vector2Math::DistanceSquared(linedef->start, splitPoint));
            const float endDistance = std::sqrt(Vector2Math::DistanceSquared(splitPoint, linedef->end));

            if (startDistance < MIN_SPLIT_LENGTH || endDistance < MIN_SPLIT_LENGTH) return INVALID_ID;

            // The second half is a copy - name, events and all.
            Linedef second = *linedef;
            second.id = level.nextLinedefID++;
            second.start = splitPoint;
            second.RefreshDerived();

            linedef->end = splitPoint;
            linedef->RefreshDerived();

            // `linedef` is not used after this, push_back may move it.
            level.linedefs.push_back(std::move(second));
            level.linedefIDToIndex[level.linedefs.back().id] = static_cast<int>(level.linedefs.size()) - 1;

            if (std::ranges::find(selectedLinedefs, linedefID) != selectedLinedefs.end())
                selectedLinedefs.push_back(level.linedefs.back().id);

            return level.linedefs.back().id;
        }
    }

    bool SplitLinedefAt(const ID linedefID, const Vector2& point) {
        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        if (SplitLinedefNoUndo(level, linedefID, point) == INVALID_ID) return false;

        PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.split_linedef");
        return true;
    }

    int SplitSelectedLinedefsAtMidpoint() {
        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        int split = 0;

        // Copied: each split adds its new half to the selection.
        for (const ID linedefID : std::vector<ID>(selectedLinedefs)) {
            const Linedef* linedef = level.GetLinedef(linedefID);
            if (linedef == nullptr) continue;

            const Vector2 midpoint = (linedef->start + linedef->end) * 0.5f;
            if (SplitLinedefNoUndo(level, linedefID, midpoint) != INVALID_ID) ++split;
        }

        if (split > 0) PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.split_linedefs", split);

        return split;
    }

    int FlipSelectedLinedefs() {
        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        int flipped = 0;

        for (const ID linedefID : selectedLinedefs) {
            Linedef* linedef = level.GetLinedef(linedefID);
            if (linedef == nullptr) continue;

            std::swap(linedef->start, linedef->end);
            linedef->RefreshDerived();
            ++flipped;
        }

        if (flipped > 0) PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.flip_linedefs", flipped);

        return flipped;
    }

    int MergeSelectedWalls() {
        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        int merged = 0;

        // Every join can make another possible (a row of three becomes one),
        // so keep going until a pass finds nothing.
        for (bool joined = true; joined;) {
            joined = false;

            for (size_t i = 0; i < selectedWalls.size() && !joined; ++i)
                for (size_t j = 0; j < selectedWalls.size() && !joined; ++j)
                    if (i != j && TryMergeWalls(level, selectedWalls[i], selectedWalls[j])) {
                        joined = true;
                        ++merged;
                    }
        }

        if (merged > 0) {
            RebuildGeometryAfterMove();
            PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.merge_walls", merged);
            MarkUnsavedChanges();
        }

        return merged;
    }

    // =========================================================================
    //  Wall clipboard (Geometry Mode's Ctrl+C/V)
    // =========================================================================

    namespace {
        struct WallClipboard {
            bool filled = false;
            LevelID levelID = 0;

            // As they were copied, with their own IDs, in level order.
            std::vector<Wall> walls;

            // Every sector whose outline was all copied: only its
            // properties are used, never its ID or shape.
            std::vector<Sector> sectors;

            // The walls' bounding box's top-left corner (smallest x and y:
            // the map's y grows downwards).
            Vector2 topLeft = {0.0f, 0.0f};
        };
        WallClipboard wallClipboard;

        // Whether the wall is one edge of one of the sector's holes.
        bool OnInnerLoop(const Sector& sector, const Wall& wall) {
            for (const std::vector<Vector2>& loop : sector.innerLoops) {
                for (size_t i = 0; i < loop.size(); ++i) {
                    const Vector2& a = loop[i];
                    const Vector2& b = loop[(i + 1) % loop.size()];

                    if ((NearlySame(wall.start, a) && NearlySame(wall.end, b)) ||
                        (NearlySame(wall.start, b) && NearlySame(wall.end, a))) return true;
                }
            }

            return false;
        }

        // A point inside the sector (the centre of its first triangle).
        std::optional<Vector2> InsidePoint(const Sector& sector) {
            if (sector.triangles.empty()) return std::nullopt;

            const Triangle& t = sector.triangles.front();
            return Vector2{(t.a.x + t.b.x + t.c.x) / 3.0f, (t.a.y + t.b.y + t.c.y) / 3.0f};
        }

        // Marks a pasted wall through PlanarizeWalls: split pieces copy the
        // whole wall, name included, so each piece still says which copied
        // wall it came from. Taken off again straight after.
        constexpr std::string_view PASTE_MARK = "\x01paste:";

        void ReplaceSectorID(Level& level, const ID from, const ID to) {
            for (Wall& wall : level.walls) {
                if (wall.frontSector == from) wall.frontSector = to;
                if (wall.backSector == from) wall.backSector = to;
            }
        }
    }

    bool WallClipboardEmpty() {
        return !wallClipboard.filled || wallClipboard.walls.empty();
    }

    int CopySelectedWalls() {
        const Level& level = LevelManager::CurrentLevel();

        std::unordered_set<ID> selected;
        for (const ID id : selectedWalls)
            if (level.wallIDToIndex.contains(id)) selected.insert(id);

        if (selected.empty()) return 0;

        WallClipboard copied;
        copied.filled = true;
        copied.levelID = level.id;

        std::vector<ID> touchedSectors;

        for (const Wall& wall : level.walls) {
            if (!selected.contains(wall.id)) continue;

            copied.walls.push_back(wall);

            for (const ID side : {wall.frontSector, wall.backSector})
                if (side != INVALID_ID && std::ranges::find(touchedSectors, side) == touchedSectors.end()) touchedSectors.push_back(side);
        }

        Vector2 minPoint = copied.walls.front().start;
        for (const Wall& wall : copied.walls) {
            for (const Vector2& point : {wall.start, wall.end}) {
                minPoint.x = std::min(minPoint.x, point.x);
                minPoint.y = std::min(minPoint.y, point.y);
            }
        }
        copied.topLeft = minPoint;

        // A sector comes along when every wall of its outline is copied.
        // Its holes' walls don't count (a room copied without its pillar is
        // still the room), nor do loose walls with it on both sides.
        for (const ID sectorID : touchedSectors) {
            const Sector* sector = level.GetSector(sectorID);
            if (sector == nullptr) continue;

            bool closed = true;
            bool any = false;

            for (const Wall& wall : level.walls) {
                if (wall.frontSector != sectorID && wall.backSector != sectorID) continue;
                if (wall.frontSector == wall.backSector || OnInnerLoop(*sector, wall)) continue;

                any = true;
                if (!selected.contains(wall.id)) {
                    closed = false;
                    break;
                }
            }

            if (!closed || !any) continue;

            Sector& kept = copied.sectors.emplace_back(*sector);

            // Pointers into this level and shape: not wanted, and not safe to keep.
            kept.children.clear();
            kept.entitiesInside.clear();
            kept.neighbors.clear();
            kept.walls.clear();
            kept.pvs.clear();
            kept.linedefs.clear();
        }

        const int count = static_cast<int>(copied.walls.size());
        wallClipboard = std::move(copied);
        return count;
    }

    int PasteWallClipboard(const Vector2& topLeft) {
        if (WallClipboardEmpty()) return 0;

        Level& level = LevelManager::CurrentLevel();
        const WallClipboard& clipboard = wallClipboard;

        // References to anything that wasn't copied stay as they are, but
        // only in the level they were copied from: elsewhere those IDs are
        // other things, so the references are cleared.
        const bool sameLevel = clipboard.levelID == level.id;

        GeometrySnapshot before = CaptureGeometryUndoSnapshot();

        std::unordered_set<ID> oldSectorIDs;
        for (const Sector& sector : level.sectors) oldSectorIDs.insert(sector.id);

        std::unordered_set<ID> copiedSectorIDs;
        for (const Sector& sector : clipboard.sectors) copiedSectorIDs.insert(sector.id);

        const Vector2 offset = {topLeft.x - clipboard.topLeft.x, topLeft.y - clipboard.topLeft.y};

        std::vector<Wall> walls = level.walls;
        ID nextWallID = level.nextWallID;

        // Copied wall ID -> its copy's ID.
        std::unordered_map<ID, ID> wallMap;
        std::vector<ID> pastedIDs;

        for (size_t i = 0; i < clipboard.walls.size(); ++i) {
            Wall wall = clipboard.walls[i];
            wall.id = nextWallID++;
            wall.start = {wall.start.x + offset.x, wall.start.y + offset.y};
            wall.end = {wall.end.x + offset.x, wall.end.y + offset.y};
            wall.RefreshDerived();
            wall.name = std::string(PASTE_MARK) + std::to_string(i);

            wallMap[clipboard.walls[i].id] = wall.id;
            pastedIDs.push_back(wall.id);
            walls.push_back(std::move(wall));
        }

        // A gateway goes to the copy of its target, or nowhere when its
        // target wasn't copied.
        for (size_t i = walls.size() - pastedIDs.size(); i < walls.size(); ++i) {
            Wall& wall = walls[i];
            if (wall.gatewayTarget == INVALID_ID) continue;

            const auto it = wallMap.find(wall.gatewayTarget);
            wall.gatewayTarget = it != wallMap.end() ? it->second : INVALID_ID;
        }

        MapTopology::PlanarizeWalls(walls, nextWallID, pastedIDs);

        // Every wall that came from the paste (pieces too) -> the index of
        // the copied wall it came from. The marks come off here.
        std::unordered_map<ID, size_t> pieceSource;

        for (Wall& wall : walls) {
            if (!wall.name.starts_with(PASTE_MARK)) continue;

            const size_t index = std::stoul(wall.name.substr(PASTE_MARK.size()));
            pieceSource[wall.id] = index;
            wall.name = clipboard.walls[index].name;
        }

        level.walls = std::move(walls);
        level.nextWallID = nextWallID;

        if (!MapTopology::RebuildSectorsFromWalls(level)) {
            RestoreGeometrySnapshot(before);
            return 0;
        }

        // Which new sector each copied sector became: the one the pasted
        // walls have on the side the copied sector was on, by majority.
        std::map<ID, std::map<ID, int>> votes;

        for (const Wall& wall : level.walls) {
            const auto it = pieceSource.find(wall.id);
            if (it == pieceSource.end()) continue;

            const Wall& source = clipboard.walls[it->second];

            if (copiedSectorIDs.contains(source.frontSector) && wall.frontSector != INVALID_ID) ++votes[source.frontSector][wall.frontSector];
            if (copiedSectorIDs.contains(source.backSector) && wall.backSector != INVALID_ID) ++votes[source.backSector][wall.backSector];
        }

        struct Candidate { int count; ID source; ID target; };
        std::vector<Candidate> candidates;
        for (const auto& [source, targets] : votes)
            for (const auto& [target, count] : targets) candidates.push_back({count, source, target});

        std::ranges::stable_sort(candidates, [](const Candidate& a, const Candidate& b) { return a.count > b.count; });

        std::unordered_map<ID, ID> sectorMap; // copied sector ID -> pasted sector ID
        std::unordered_set<ID> claimed;

        for (const Candidate& candidate : candidates) {
            if (sectorMap.contains(candidate.source) || claimed.contains(candidate.target)) continue;

            sectorMap[candidate.source] = candidate.target;
            claimed.insert(candidate.target);
        }

        // A pasted room may have kept the ID of a sector that was already
        // there (when it covers that sector's old sample point): the rest of
        // that sector gets its ID and identity back, and the pasted room a
        // new ID. When nothing of it is left outside the paste, the room is
        // that old sector and keeps its own properties.
        for (auto it = sectorMap.begin(); it != sectorMap.end();) {
            const ID target = it->second;

            if (!oldSectorIDs.contains(target)) {
                ++it;
                continue;
            }

            const auto old = std::ranges::find(before.sectors, target, &Sector::id);

            Sector* heir = nullptr;

            if (old != before.sectors.end()) {
                for (Sector& sector : level.sectors) {
                    if (oldSectorIDs.contains(sector.id) || claimed.contains(sector.id)) continue;

                    const std::optional<Vector2> inside = InsidePoint(sector);
                    if (!inside || !Geometry::IsPointInPolygon(old->vertices, old->innerLoops, *inside)) continue;

                    if (heir == nullptr || sector.area > heir->area) heir = &sector;
                }
            }

            if (heir == nullptr) {
                claimed.erase(target);
                it = sectorMap.erase(it);
                continue;
            }

            const ID fresh = level.nextSectorID++;
            const ID heirID = heir->id;

            ReplaceSectorID(level, target, fresh);
            ReplaceSectorID(level, heirID, target);

            heir->id = target;
            heir->name = old->name;
            heir->scripts = old->scripts;
            heir->nextScriptInstanceID = old->nextScriptInstanceID;
            heir->presetLink = old->presetLink;
            heir->floors = old->floors;
            heir->parentID = old->parentID;

            for (Sector& sector : level.sectors)
                if (sector.id == target && &sector != heir) sector.id = fresh;

            claimed.erase(target);
            claimed.insert(fresh);
            it->second = fresh;
            ++it;
        }

        MapQueries::RebuildSectorRuntimeLinks(level);

        // Each pasted sector takes its copied sector's properties.
        for (const Sector& source : clipboard.sectors) {
            const auto it = sectorMap.find(source.id);
            if (it == sectorMap.end()) continue;

            Sector* target = level.GetSector(it->second);
            if (target == nullptr) continue;

            target->name = source.name;
            target->scripts = source.scripts;
            target->nextScriptInstanceID = source.nextScriptInstanceID;
            target->presetLink = source.presetLink;
            target->floors = source.floors;
            target->light = source.light;
            target->lightFade = {};

            for (SectorFloor& floor : target->floors) {
                floor.floorMove = {};
                floor.ceilingMove = {};
                floor.floorDelta = 0.0f;
                for (Event& event : floor.events) event.triggerCount = 0;
            }

            // The copy of its parent when that was copied too.
            if (const auto parent = sectorMap.find(source.parentID); parent != sectorMap.end()) target->parentID = parent->second;
            else target->parentID = sameLevel ? source.parentID : INVALID_ID;
        }

        // References between copied things follow the copies.
        EntityTransfer::ReferenceVisitor remap;

        remap.sector = [&](ID& id) {
            // A floor's owner ID carries the floor index in its top byte.
            const ID floorBits = id & ~0x00FFFFFFu;

            if (const auto it = sectorMap.find(FloorOwnerSector(id)); it != sectorMap.end()) id = floorBits | it->second;
            else if (!sameLevel) id = INVALID_ID;
        };
        remap.wall = [&](ID& id) {
            if (const auto it = wallMap.find(id); it != wallMap.end()) id = it->second;
            else if (!sameLevel) id = INVALID_ID;
        };
        if (!sameLevel) {
            remap.linedef = [](ID& id) { id = INVALID_ID; };
            remap.entity = [](ID& id) { id = INVALID_ID; };
            remap.component = [](int, ID& owner, std::uint64_t& instance) {
                owner = INVALID_ID;
                instance = 0;
            };
        }

        std::vector<ID> pastedWalls;

        for (Wall& wall : level.walls) {
            if (!pieceSource.contains(wall.id)) continue;

            for (Event& event : wall.events) event.triggerCount = 0;
            EntityTransfer::VisitEvents(wall.events, wall.dispatches, remap);
            pastedWalls.push_back(wall.id);
        }

        for (const auto& [source, target] : sectorMap) {
            Sector* sector = level.GetSector(target);
            if (sector == nullptr) continue;

            for (SectorFloor& floor : sector->floors) EntityTransfer::VisitEvents(floor.events, floor.dispatches, remap);
            for (SectorScript& script : sector->scripts) EntityTransfer::VisitScriptValues(script.publicValues, remap);
        }

        if (pastedWalls.empty()) {
            RestoreGeometrySnapshot(before);
            return 0;
        }

        // Every wall of the paste ends up selected.
        SelectWall(pastedWalls.front());
        selectedWalls = pastedWalls;

        PushGeometryUndoSnapshot(std::move(before), "editor.history.paste_walls", static_cast<int>(pastedWalls.size()));
        MarkUnsavedChanges();

        return static_cast<int>(pastedWalls.size());
    }

    // =========================================================================
    //  Rotate field (Geometry Mode panel)
    // =========================================================================

    namespace {
        struct RotateSession {
            // What the field's value belongs to: this selection, in this
            // level, with its walls where `expected` says.
            LevelID levelID = 0;
            std::vector<ID> selection; // sorted
            std::vector<std::pair<ID, std::pair<Vector2, Vector2>>> expected;
            float angle = 0.0f;

            // An edit in progress, captured at its first change: the field
            // value then (`baseAngle`) and everything as it was.
            bool live = false;
            float baseAngle = 0.0f;
            std::vector<Wall> originalWalls;
            std::vector<Sector> originalSectors;
            std::vector<Vector2> points;
            std::vector<ID> touchedWalls; // every wall with one of `points` as an end
            Vector2 centre = {0.0f, 0.0f};
            GeometrySnapshot undo;
            EntityTransformUndo carried;
            bool pushed = false;
            float applied = 0.0f; // degrees turned from the capture
        };
        RotateSession rotateSession;

        std::vector<ID> SortedSelection() {
            std::vector<ID> ids = selectedWalls;
            std::ranges::sort(ids);
            return ids;
        }

        Vector2 RotateAbout(const Vector2& point, const Vector2& centre, const float radians) {
            const float c = std::cos(radians);
            const float s = std::sin(radians);
            const float x = point.x - centre.x;
            const float y = point.y - centre.y;
            return {centre.x + x * c - y * s, centre.y + x * s + y * c};
        }

        // Where the selected walls are now, so a later look can tell whether
        // something else (undo, a drag) moved them since.
        void RememberRotatedWalls(const Level& level) {
            rotateSession.expected.clear();

            for (const ID id : rotateSession.selection) {
                const auto it = level.wallIDToIndex.find(id);
                if (it == level.wallIDToIndex.end()) continue;

                const Wall& wall = level.walls[it->second];
                rotateSession.expected.push_back({id, {wall.start, wall.end}});
            }
        }

        bool WallsAsRemembered(const Level& level) {
            if (rotateSession.expected.size() != rotateSession.selection.size()) return false;

            for (const auto& [id, ends] : rotateSession.expected) {
                const auto it = level.wallIDToIndex.find(id);
                if (it == level.wallIDToIndex.end()) return false;

                const Wall& wall = level.walls[it->second];
                if (wall.start.x != ends.first.x || wall.start.y != ends.first.y ||
                    wall.end.x != ends.second.x || wall.end.y != ends.second.y) return false;
            }

            return true;
        }

        bool CaptureRotation(Level& level) {
            RotateSession& session = rotateSession;

            session.points.clear();

            for (const ID id : session.selection) {
                const auto it = level.wallIDToIndex.find(id);
                if (it == level.wallIDToIndex.end()) continue;

                const Wall& wall = level.walls[it->second];

                for (const Vector2& point : {wall.start, wall.end})
                    if (std::ranges::none_of(session.points, [&point](const Vector2& p) { return SamePoint(p, point); }))
                        session.points.push_back(point);
            }

            if (session.points.empty()) return false;

            Vector2 min = session.points.front();
            Vector2 max = min;

            for (const Vector2& point : session.points) {
                min = {std::min(min.x, point.x), std::min(min.y, point.y)};
                max = {std::max(max.x, point.x), std::max(max.y, point.y)};
            }

            session.centre = {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f};

            session.touchedWalls.clear();
            for (const Wall& wall : level.walls) {
                const bool touched = std::ranges::any_of(session.points, [&wall](const Vector2& p) {
                    return SamePoint(p, wall.start) || SamePoint(p, wall.end);
                });

                if (touched) session.touchedWalls.push_back(wall.id);
            }

            session.originalWalls = level.walls;
            session.originalSectors = level.sectors;
            session.undo = CaptureGeometryUndoSnapshot();
            session.carried = FindDragCarriedEntities(level, session.points);
            session.pushed = false;
            session.applied = 0.0f;
            session.baseAngle = session.angle;
            session.live = true;
            return true;
        }
    }

    float GeometryRotationAngle() {
        const Level& level = LevelManager::CurrentLevel();
        RotateSession& session = rotateSession;

        if (session.live) return session.angle;

        // A new selection, another level, or walls moved some other way
        // (undo included): the field starts again from 0.
        if (session.levelID != level.id || session.selection != SortedSelection() ||
            (session.angle != 0.0f && !WallsAsRemembered(level))) {
            session = {};
            session.levelID = level.id;
            session.selection = SortedSelection();
        }

        return session.angle;
    }

    void SetGeometryRotation(const float degrees) {
        Level& level = LevelManager::CurrentLevel();
        RotateSession& session = rotateSession;

        (void)GeometryRotationAngle();

        if (!session.live && !CaptureRotation(level)) return;

        session.angle = degrees;

        const float turn = degrees - session.baseAngle;
        if (turn == session.applied) return;

        // Pushed on the first real change, so touching the field without
        // changing it leaves no undo step.
        if (!session.pushed) {
            PushGeometryUndoSnapshot(session.undo, "editor.history.rotate_walls", static_cast<int>(session.selection.size()));
            if (!session.carried.positions.empty()) undoSteps.back().carriedEntities = session.carried;
            session.pushed = true;
        }

        // The map's y grows downwards: positive degrees turn anticlockwise on screen.
        const float radians = -turn * Constants::DegToRad;
        const Vector2 centre = session.centre;

        // From the capture every time, so any number of changes in one edit
        // can't drift.
        ApplyGeometryPointMap(session.originalWalls, session.originalSectors, session.points,
                              [centre, radians](const Vector2& point) { return RotateAbout(point, centre, radians); });

        for (const auto& [entityID, start] : session.carried.positions) {
            ComponentTransform* transform = level.transforms.Get(entityID);
            if (transform == nullptr) continue;

            const Vector2 turned = RotateAbout({start.x, start.z}, centre, radians);
            transform->SetPosition({turned.x, start.y, turned.y});
            transform->isDirty = true;
        }

        session.applied = turn;
    }

    void EndGeometryRotation() {
        RotateSession& session = rotateSession;
        if (!session.live) return;

        session.live = false;

        const bool changed = session.pushed;
        const float radians = -session.applied * Constants::DegToRad;

        std::vector<Vector2> movedPoints;
        movedPoints.reserve(session.points.size());
        for (const Vector2& point : session.points) movedPoints.push_back(RotateAbout(point, session.centre, radians));

        const std::vector<ID> touchedWalls = session.touchedWalls;

        session.originalWalls.clear();
        session.originalSectors.clear();
        session.points.clear();
        session.touchedWalls.clear();
        session.undo = {};
        session.carried = {};

        if (!changed) return;

        // Like the end of a drag: corners that landed on other walls join them.
        RebuildGeometryAfterWallDrag(movedPoints, touchedWalls);
        MarkUnsavedChanges();

        RememberRotatedWalls(LevelManager::CurrentLevel());
    }

    void RotateSelectedWallsBy(const float degrees) {
        SetGeometryRotation(GeometryRotationAngle() + degrees);
        EndGeometryRotation();
    }

    int ApplyToSelectedWalls(const WallBatchValues& values) {
        if (!values.applyTopTexture && !values.applyBottomTexture && !values.applyColor) return 0;

        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        int changed = 0;

        for (const ID wallID : selectedWalls) {
            Wall* wall = FindWall(level, wallID);
            if (wall == nullptr) continue;

            if (values.applyTopTexture) wall->top.texture.Set(values.topTexture);
            if (values.applyBottomTexture) wall->bottom.texture.Set(values.bottomTexture);
            if (values.applyColor) wall->color = values.color;
            ++changed;
        }

        if (changed > 0) {
            PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.edit_walls", changed);
            MarkUnsavedChanges();
        }

        return changed;
    }

    namespace {
        // World height where the slot's texture V = 0 sits on `wall`, as the
        // renderer resolves the anchor. A wall cut by stacked floors has a
        // piece per opening; the one whose anchor is nearest `near` wins
        // (the first piece without it). Nothing when the slot shows no piece.
        std::optional<float> SlotAnchorHeight(const Level& level, const Wall& wall, const WallSurfaceSlot slot,
                                              const std::optional<float> near = std::nullopt) {
            const std::vector<WallPieces::WallPiece>& pieces = WallPieces::CachedPieces(level, wall);

            std::optional<float> best;
            for (const WallPieces::WallPiece& piece : pieces) {
                if (piece.slot != slot) continue;
                if (!near.has_value()) return piece.anchorHeight;

                if (!best.has_value() || std::fabs(piece.anchorHeight - *near) < std::fabs(*best - *near))
                    best = piece.anchorHeight;
            }

            return best;
        }

        // +1, or -1 when Flip Y reverses V.
        float VSign(const TextureFrame& frame) {
            return frame.flipTextureY ? -1.0f : 1.0f;
        }

        // AlignSelectedWallTextures with a choice of axes: X continues the
        // texture across each corner, Y lines the texture up with the
        // primary's at the same world height, whatever each wall's anchor.
        // `onlySlot` limits it to one of the three textures.
        int AlignSelectedWallChain(const bool alignX, const bool alignY, const std::optional<WallSurfaceSlot> onlySlot, const char* labelKey) {
            if (selectedWalls.empty() || (!alignX && !alignY)) return 0;

            Level& level = LevelManager::CurrentLevel();

            const ID primaryID = IsWallSelected(selectedWallID) ? selectedWallID : selectedWalls.front();
            Wall* primary = FindWall(level, primaryID);
            if (primary == nullptr) return 0;

            std::vector<ChainStep> forward;
            std::vector<ChainStep> backward;
            WalkSelectedChain(level, *primary, forward, backward);

            if (forward.empty() && backward.empty()) return 0;

            GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();

            for (const WallSurfaceSlot slot : WALL_SURFACE_SLOTS) {
                if (onlySlot.has_value() && slot != *onlySlot) continue;

                // The primary's first frame sets the line every frame follows.
                const TextureFrame& first = primary->Surface(slot).texture.FirstFrame();

                // V at world height h is sign * (anchor - h) * scale / tile +
                // offset / tile. Each frame gets the offset that gives it the
                // primary's V at its own wall's anchor, so walls anchored at
                // different heights (top edges of walls of different
                // heights) still line up. With no piece to read an anchor
                // from, the primary's offset is copied as it is.
                const std::optional<float> primaryAnchor = alignY ? SlotAnchorHeight(level, *primary, slot) : std::nullopt;
                const float firstTileY = SurfaceTile(first).y;

                const auto alignWallY = [&](const Wall& wall, WallSurface& surface) {
                    const std::optional<float> anchor = primaryAnchor.has_value()
                        ? SlotAnchorHeight(level, wall, slot, primaryAnchor)
                        : std::nullopt;

                    if (!anchor.has_value() || firstTileY <= 0.0f) {
                        surface.texture.ForEachFrame([&](TextureFrame& frame) { frame.textureOffset.y = first.textureOffset.y; });
                        return;
                    }

                    const float primaryV = VSign(first) * (*primaryAnchor - *anchor) * first.textureScale.y / firstTileY +
                                           first.textureOffset.y / firstTileY;

                    surface.texture.ForEachFrame([&](TextureFrame& frame) { frame.textureOffset.y = primaryV * SurfaceTile(frame).y; });
                };

                // The walk keeps the primary's U direction the whole way
                // round: chainSign is how U grows from its start to its end.
                const bool primaryFromFront = WallPieces::SeenFromFront(level, *primary, slot);
                const float chainSign = USign(first) * (primaryFromFront ? -1.0f : 1.0f);
                const float firstTile = SurfaceTile(first).x;
                const float startU = first.textureOffset.x / firstTile +
                    USign(first) * WallPieces::UDistance(primary->length, 0.0f, primaryFromFront) * first.textureScale.x / firstTile;
                const float endU = startU + chainSign * primary->length * first.textureScale.x / firstTile;

                float u = endU;
                for (const ChainStep& step : forward) {
                    Wall* wall = FindWall(level, step.wallID);
                    WallSurface& surface = wall->Surface(slot);

                    if (alignX) u = ContinueChain(surface, wall->length, step.direction, WallPieces::SeenFromFront(level, *wall, slot), chainSign, u);
                    if (alignY) alignWallY(*wall, surface);
                }

                // Backwards each wall is left at the known U, so its entry U
                // is that minus its own length.
                u = startU;
                for (const ChainStep& step : backward) {
                    Wall* wall = FindWall(level, step.wallID);
                    WallSurface& surface = wall->Surface(slot);
                    const TextureFrame& lead = surface.texture.FirstFrame();

                    const float entryU = u - chainSign * wall->length * lead.textureScale.x / SurfaceTile(lead).x;
                    if (alignX) ContinueChain(surface, wall->length, step.direction, WallPieces::SeenFromFront(level, *wall, slot), chainSign, entryU);
                    if (alignY) alignWallY(*wall, surface);
                    u = entryU;
                }
            }

            const int aligned = static_cast<int>(forward.size() + backward.size()) + 1;

            PushGeometryUndoSnapshot(std::move(snapshot), labelKey, aligned);
            MarkUnsavedChanges();

            return aligned;
        }

        const char* AlignLabel(const bool alignX, const bool alignY) {
            if (alignX && !alignY) return "editor.history.align_wall_textures_x";
            if (alignY && !alignX) return "editor.history.align_wall_textures_y";
            return "editor.history.align_wall_textures";
        }
    }

    int AlignSelectedWallTextures() {
        return AlignSelectedWallChain(true, true, std::nullopt, "editor.history.align_wall_textures");
    }

    int AlignSelectedWallTexturesX() {
        return AlignSelectedWallChain(true, false, std::nullopt, "editor.history.align_wall_textures_x");
    }

    int AlignSelectedWallTexturesY() {
        return AlignSelectedWallChain(false, true, std::nullopt, "editor.history.align_wall_textures_y");
    }

    std::vector<ID> ConnectedWallsWithTexture(const Level& level, const ID startWallID, const WallSurfaceSlot slot) {
        const auto startIt = level.wallIDToIndex.find(startWallID);
        if (startIt == level.wallIDToIndex.end()) return {};

        // By first frame, like every other "same texture" pick.
        const std::string& texture = level.walls[startIt->second].Surface(slot).texture.First();
        if (texture.empty()) return {};

        std::vector<ID> found = {startWallID};
        std::vector<int> frontier = {startIt->second};

        while (!frontier.empty()) {
            const Wall& wall = level.walls[frontier.back()];
            frontier.pop_back();

            for (int i = 0; i < static_cast<int>(level.walls.size()); ++i) {
                const Wall& other = level.walls[i];
                if (other.Surface(slot).texture.First() != texture) continue;
                if (std::ranges::find(found, other.id) != found.end()) continue;

                const bool touches = NearlySame(other.start, wall.start) || NearlySame(other.start, wall.end) ||
                                     NearlySame(other.end, wall.start) || NearlySame(other.end, wall.end);
                if (!touches) continue;

                found.push_back(other.id);
                frontier.push_back(i);
            }
        }

        return found;
    }

    int AutoAlignWallTextures(const ID startWallID, const WallSurfaceSlot slot, const bool alignX, const bool alignY) {
        const Level& level = LevelManager::CurrentLevel();

        const std::vector<ID> chain = ConnectedWallsWithTexture(level, startWallID, slot);
        if (chain.size() < 2) return 0;

        // The chain walk follows the selection, so the spread stands in for
        // it while the walk runs.
        const std::vector<ID> savedSelection = selectedWalls;
        const ID savedPrimary = selectedWallID;
        const bool savedEditing = editingWall;

        selectedWalls = chain;
        selectedWallID = startWallID;

        const int aligned = AlignSelectedWallChain(alignX, alignY, slot, AlignLabel(alignX, alignY));

        selectedWalls = savedSelection;
        selectedWallID = savedPrimary;
        editingWall = savedEditing;

        // The step's snapshot was taken while the spread stood in for the
        // selection; undoing it must bring back the real one.
        if (aligned > 0 && !undoSteps.empty()) {
            GeometrySnapshot& snapshot = undoSteps.back().geometry;
            snapshot.selectedWalls = savedSelection;
            snapshot.selectedWallID = savedPrimary;
            snapshot.editingWall = savedEditing;
        }

        return aligned;
    }

    int ResetSelectedWallOffsets() {
        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        int changed = 0;

        for (const ID wallID : selectedWalls) {
            Wall* wall = FindWall(level, wallID);
            if (wall == nullptr) continue;

            for (const WallSurfaceSlot slot : WALL_SURFACE_SLOTS)
                wall->Surface(slot).texture.ForEachFrame([](TextureFrame& frame) { frame.textureOffset = {0.0f, 0.0f}; });
            ++changed;
        }

        if (changed > 0) {
            PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.reset_wall_offsets", changed);
            MarkUnsavedChanges();
        }

        return changed;
    }

    int FitSelectedWallTexturesToHeight() {
        Level& level = LevelManager::CurrentLevel();

        GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
        int changed = 0;

        WallPieces::SectorBoundsCache boundsCache;
        std::vector<WallPieces::WallPiece> pieces;

        for (const ID wallID : selectedWalls) {
            Wall* wall = FindWall(level, wallID);
            if (wall == nullptr) continue;

            pieces.clear();
            WallPieces::Build(level, *wall, boundsCache, pieces);

            bool wallChanged = false;

            for (const WallSurfaceSlot slot : WALL_SURFACE_SLOTS) {
                float tallest = 0.0f;

                for (const WallPieces::WallPiece& piece : pieces) {
                    if (piece.slot != slot) continue;

                    tallest = std::max({tallest, piece.topStart - piece.bottomStart, piece.topEnd - piece.bottomEnd});
                }

                if (tallest < 0.01f) continue;

                wall->Surface(slot).texture.ForEachFrame([&](TextureFrame& frame) {
                    frame.textureScale.y = SurfaceTile(frame).y / tallest;
                    frame.textureOffset.y = 0.0f;
                });
                wallChanged = true;
            }

            if (wallChanged) ++changed;
        }

        if (changed > 0) {
            PushGeometryUndoSnapshot(std::move(snapshot), "editor.history.fit_wall_textures", changed);
            MarkUnsavedChanges();
        }

        return changed;
    }

    // =========================================================================
    //  Canvas filters
    // =========================================================================

    bool showSolidWalls = true;
    bool showPortalWalls = true;

    std::vector<int> hiddenEntityComponentTypes;
    std::vector<uint16_t> hiddenEntityTags;

    bool WallPassesFilter(const Wall& wall) {
        return wall.IsPortal() ? showPortalWalls : showSolidWalls;
    }

    bool EntityPassesFilter(const Entity& entity) {
        for (const int type : hiddenEntityComponentTypes)
            if (entity.componentsMask.test(static_cast<size_t>(type))) return false;

        for (const uint16_t tagId : hiddenEntityTags)
            if (std::ranges::find(entity.tagIds, tagId) != entity.tagIds.end()) return false;

        return true;
    }

    // =========================================================================
    //  Entity Mode placement and selection actions
    // =========================================================================

    std::string entityPaletteSelection;
    bool placeOnFloor = true;
    bool dragCarriesEntities = true;
    bool paintSelectTool = false;
    float paintSelectRadius = 12.0f;
    bool placeRandomYaw = false;
    std::string placeDefaultTag;

    float FloorHeightAt(const Vector2& point) {
        const Level& level = LevelManager::CurrentLevel();

        const int sectorIndex = MapQueries::FindSectorContainingPoint(level.sectors, point);

        return sectorIndex >= 0 && !level.sectors[sectorIndex].floors.empty()
            ? level.sectors[sectorIndex].floors.front().floor.height
            : 0.0f;
    }

    ID CreatePaletteEntity(Level& level, const Vector3& position) {
        ID id = INVALID_ID;

        if (entityPaletteSelection.empty()) id = level.CreateEntity(false);
        else {
            const Level* prefab = Prefab::Get(entityPaletteSelection);
            if (prefab == nullptr || prefab->ui_transforms.Has(Prefab::RootOf(*prefab).id)) return INVALID_ID;

            id = Prefab::Instantiate(level, entityPaletteSelection);
        }

        if (id == INVALID_ID) return INVALID_ID;

        if (ComponentTransform* transform = level.transforms.Get(id)) {
            transform->SetPosition(position);

            if (placeRandomYaw) {
                static std::mt19937 random(std::random_device{}());
                std::uniform_real_distribution<float> angle(0.0f, 2.0f * Constants::Pi);

                transform->rotation = Quaternion::FromAxisAngle(0.0f, 1.0f, 0.0f, angle(random)) * transform->rotation;
            }

            transform->isDirty = true;
            level.PlaceEntityDescendants(id);
        }

        if (Entity* entity = level.GetEntity(id); entity != nullptr && !placeDefaultTag.empty()) {
            const auto tagId = TagRegistry::Find(placeDefaultTag);

            if (tagId && TagRegistry::GetKind(*tagId) == TagRegistry::TagKind::NORMAL &&
                std::ranges::find(entity->tagIds, *tagId) == entity->tagIds.end())
                entity->tagIds.push_back(*tagId);
        }

        return id;
    }

    ID CreateModelEntity(Level& level, const std::string& modelReference) {
        if (modelReference.empty()) return INVALID_ID;

        const ID id = level.CreateEntity(false);
        Entity* entity = level.GetEntity(id);
        if (entity == nullptr) return INVALID_ID;

        // "Models/Props/crate.glb" -> "crate"
        std::string name = modelReference.substr(modelReference.find_last_of("/\\") + 1);
        if (const size_t dot = name.find_last_of('.'); dot != std::string::npos && dot > 0) name.resize(dot);
        if (!name.empty()) entity->name = name;

        level.models.Add(id).fileName = modelReference;
        entity->componentsMask.set(CMP_MODEL);

        return id;
    }

    ID PlacePaletteEntityAt(const Vector2& point) {
        Level& level = LevelManager::CurrentLevel();

        EntitiesSnapshot before = CaptureEntitiesSnapshot();

        const ID id = CreatePaletteEntity(level, {point.x, placeOnFloor ? FloorHeightAt(point) : 0.0f, point.y});
        if (id == INVALID_ID) return INVALID_ID;

        PushEntitiesUndo(std::move(before), "editor.history.place_entity");
        SelectEntity(id);
        MarkUnsavedChanges();

        return id;
    }

    int AlignSelectedEntities(const EntityAlignment alignment) {
        Level& level = LevelManager::CurrentLevel();

        const std::vector<ComponentTransform*> transforms = SelectedTransforms(level);
        if (transforms.size() < 2) return 0;

        const bool alongX = alignment == ALIGN_MIN_X || alignment == ALIGN_CENTER_X || alignment == ALIGN_MAX_X;

        float low = std::numeric_limits<float>::max();
        float high = std::numeric_limits<float>::lowest();

        for (const ComponentTransform* transform : transforms) {
            const float value = alongX ? transform->position.x : transform->position.z;
            low = std::min(low, value);
            high = std::max(high, value);
        }

        float target = (low + high) * 0.5f;
        if (alignment == ALIGN_MIN_X || alignment == ALIGN_MIN_Z) target = low;
        if (alignment == ALIGN_MAX_X || alignment == ALIGN_MAX_Z) target = high;

        return MoveSelectedEntities("editor.history.align_entities", [alongX, target](ID, Vector3 position) {
            (alongX ? position.x : position.z) = target;
            return position;
        });
    }

    int DistributeSelectedEntities(const bool alongX) {
        Level& level = LevelManager::CurrentLevel();

        std::vector<std::pair<float, ID>> order;

        for (const ID entityID : selectedEntities)
            if (const ComponentTransform* transform = level.transforms.Get(entityID))
                order.emplace_back(alongX ? transform->position.x : transform->position.z, entityID);

        if (order.size() < 3) return 0;

        std::sort(order.begin(), order.end());

        const float first = order.front().first;
        const float step = (order.back().first - first) / static_cast<float>(order.size() - 1);

        return MoveSelectedEntities("editor.history.distribute_entities", [&order, alongX, first, step](const ID entityID, Vector3 position) {
            const auto it = std::find_if(order.begin(), order.end(), [entityID](const auto& entry) { return entry.second == entityID; });
            (alongX ? position.x : position.z) = first + step * static_cast<float>(it - order.begin());
            return position;
        });
    }

    int SnapSelectedEntitiesToGrid() {
        return MoveSelectedEntities("editor.history.snap_entities", [](ID, const Vector3 position) {
            const Vector2 snapped = SnapToGrid({position.x, position.z});
            return Vector3{snapped.x, position.y, snapped.y};
        });
    }

    int ToggleEntitySnapToFloor(Level& level, const std::vector<ID>& entityIDs, const ID primaryID, bool* turnedOn) {
        if (entityIDs.empty()) return 0;

        const bool primaryListed = std::ranges::find(entityIDs, primaryID) != entityIDs.end();
        const bool turnOn = !MapQueries::FloorSnapOn(level, primaryListed ? primaryID : entityIDs.front());
        if (turnedOn != nullptr) *turnedOn = turnOn;

        UndoStep step;
        step.kind = UNDO_ENTITY_POSITIONS;
        step.labelKey = turnOn ? "editor.history.snap_to_floor" : "editor.history.snap_to_floor_off";
        step.floorSnapOff = level.floorSnapOff;

        for (const ID entityID : entityIDs) {
            if (MapQueries::FloorSnapOn(level, entityID) == turnOn) continue;

            if (turnOn) level.floorSnapOff.erase(entityID);
            else level.floorSnapOff.insert(entityID);
            ++step.count;

            ComponentTransform* transform = level.transforms.Get(entityID);
            if (transform == nullptr) continue;

            step.positions.positions.emplace_back(entityID, transform->position);
            if (MapQueries::FloorSnapApplies(level, *transform)) MapQueries::SnapToFloor(level, *transform);
        }

        const int toggled = step.count;
        if (toggled > 0) {
            PushUndoStep(std::move(step));
            MarkUnsavedChanges();
        }

        return toggled;
    }

    int PointEntitiesAt(Level& level, const std::vector<ID>& entityIDs, const Vector2& target, const bool away) {
        constexpr float YAW_EPSILON = 1e-4f;

        std::vector<ID> turnable;

        // Snapped entities always face away from their wall.
        for (const ID entityID : entityIDs)
            if (level.transforms.Get(entityID) != nullptr && !level.wallSnaps.contains(entityID)) turnable.push_back(entityID);

        UndoStep step;
        step.kind = UNDO_ENTITY_COMPONENTS;
        step.labelKey = "editor.history.point_entities";
        step.components = CaptureEntityComponents(level, turnable);

        int turned = 0;

        for (const ID entityID : turnable) {
            ComponentTransform* transform = level.transforms.Get(entityID);

            const float dx = (target.x - transform->position.x) * (away ? -1.0f : 1.0f);
            const float dz = (target.y - transform->position.z) * (away ? -1.0f : 1.0f);
            if (dx * dx + dz * dz < YAW_EPSILON) continue;

            // Local +Z is the facing. Only the heading turns, about world up,
            // so any tilt or roll is kept; facing straight up or down has
            // no heading to turn.
            const Vector3 forward = QuaternionMath::Rotate(transform->rotation, {0.0f, 0.0f, 1.0f});
            if (forward.x * forward.x + forward.z * forward.z < YAW_EPSILON) continue;

            const float turn = std::remainder(std::atan2(dx, dz) - std::atan2(forward.x, forward.z), 2.0f * Constants::Pi);
            if (std::abs(turn) < YAW_EPSILON) continue;

            transform->rotation = (Quaternion::FromAxisAngle(0.0f, 1.0f, 0.0f, turn) * transform->rotation).Normalized();
            transform->isDirty = true;
            ++turned;
        }

        if (turned > 0) {
            step.count = turned;
            PushUndoStep(std::move(step));
            MarkUnsavedChanges();

            if (const Entity* primary = level.GetEntity(selectedEntity.id)) selectedEntity = *primary;
        }

        return turned;
    }

    namespace {
        // Sectors across `sector`'s two-sided walls.
        std::vector<const Sector*> NeighbourSectors(const Level& level, const Sector& sector) {
            std::vector<const Sector*> neighbours;

            for (const Wall& wall : level.walls) {
                if (wall.frontSector == INVALID_ID || wall.backSector == INVALID_ID) continue;

                ID other = INVALID_ID;
                if (wall.frontSector == sector.id) other = wall.backSector;
                else if (wall.backSector == sector.id) other = wall.frontSector;
                if (other == INVALID_ID || other == sector.id) continue;

                const Sector* neighbour = level.GetSector(other);
                if (neighbour != nullptr && std::ranges::find(neighbours, neighbour) == neighbours.end()) neighbours.push_back(neighbour);
            }

            return neighbours;
        }

        // The heights a floor or ceiling may take, inside its interval: a
        // floor below its ceiling and above the interval under it, a ceiling
        // the other way round. Empty (low > high) when there's no room.
        std::pair<float, float> FlatHeightLimits(const Sector& sector, const int floorIndex, const bool ceiling) {
            const SectorFloor& interval = sector.floors[floorIndex];

            const float low = ceiling
                ? interval.floor.height + MIN_ROOM_HEIGHT
                : floorIndex > 0 ? sector.floors[floorIndex - 1].ceiling.height : std::numeric_limits<float>::lowest();
            const float high = ceiling
                ? floorIndex + 1 < static_cast<int>(sector.floors.size()) ? sector.floors[floorIndex + 1].floor.height : std::numeric_limits<float>::max()
                : interval.ceiling.height - MIN_ROOM_HEIGHT;

            return {low, high};
        }

        // Sets a floor or ceiling's height. Entities standing on a floor ride
        // along; their old positions are added to `riders`.
        void SetFlatHeight(Level& level, Sector& sector, const int floorIndex, const bool ceiling, const float height, EntityTransformUndo& riders) {
            constexpr float STANDING_EPSILON = 0.01f;

            const std::vector<SectorFloor> floorsBefore = sector.floors;
            SectorFloor& interval = sector.floors[floorIndex];

            if (!ceiling) {
                const int sectorIndex = static_cast<int>(&sector - level.sectors.data());
                const float delta = height - interval.floor.height;

                for (ComponentTransform& transform : level.transforms.components) {
                    const Vector2 point = {transform.position.x, transform.position.z};
                    if (MapQueries::FindSectorContainingPoint(level.sectors, point) != sectorIndex) continue;
                    if (std::abs(transform.position.y - MapQueries::SurfaceHeightAt(sector, interval.floor, point)) > STANDING_EPSILON) continue;

                    riders.positions.emplace_back(transform.ownerID, transform.position);
                    transform.SetPosition({transform.position.x, transform.position.y + delta, transform.position.z});
                    transform.isDirty = true;
                }
            }

            (ceiling ? interval.ceiling.height : interval.floor.height) = height;

            if (!sector.children.empty()) level.PropagateSectorChanges(sector.id, floorsBefore, sector.light);
        }
    }

    int MoveFlatsToNeighbourHeight(Level& level, const std::vector<FlatTarget>& targets, const bool raise, const bool extreme) {
        constexpr float HEIGHT_EPSILON = 0.001f;

        struct Move {
            FlatTarget target;
            float height = 0.0f;
        };

        // Every target is worked out before any of them moves, so selected
        // neighbours don't push each other along.
        std::vector<Move> moves;

        for (const FlatTarget& target : targets) {
            const auto duplicate = std::ranges::find_if(moves, [&target](const Move& move) {
                return move.target.sectorID == target.sectorID && move.target.floorIndex == target.floorIndex && move.target.ceiling == target.ceiling;
            });
            if (duplicate != moves.end()) continue;

            const Sector* sector = level.GetSector(target.sectorID);
            if (sector == nullptr || target.floorIndex < 0 || target.floorIndex >= static_cast<int>(sector->floors.size())) continue;

            const SectorFloor& interval = sector->floors[target.floorIndex];
            const float current = target.ceiling ? interval.ceiling.height : interval.floor.height;

            std::optional<float> best;

            for (const Sector* neighbour : NeighbourSectors(level, *sector)) {
                for (const SectorFloor& other : neighbour->floors) {
                    const float height = target.ceiling ? other.ceiling.height : other.floor.height;

                    if (raise ? height <= current + HEIGHT_EPSILON : height >= current - HEIGHT_EPSILON) continue;

                    // The next step is the closest height past this one; the
                    // extreme the furthest.
                    const bool better = !best.has_value() || (raise == extreme ? height > *best : height < *best);
                    if (better) best = height;
                }
            }

            if (!best.has_value()) continue;

            // Kept inside the interval.
            const auto [low, high] = FlatHeightLimits(*sector, target.floorIndex, target.ceiling);
            if (low > high) continue;

            const float height = std::clamp(*best, low, high);
            if (std::abs(height - current) > HEIGHT_EPSILON) moves.push_back({target, height});
        }

        if (moves.empty()) return 0;

        UndoStep step;
        step.kind = UNDO_GEOMETRY;
        step.labelKey = raise ? "editor.history.raise_to_neighbour" : "editor.history.lower_to_neighbour";
        step.count = static_cast<int>(moves.size());
        step.geometry = CaptureGeometryUndoSnapshot();

        EntityTransformUndo riders;

        for (const Move& move : moves)
            SetFlatHeight(level, *level.GetSector(move.target.sectorID), move.target.floorIndex, move.target.ceiling, move.height, riders);

        if (!riders.positions.empty()) step.carriedEntities = std::move(riders);

        PushUndoStep(std::move(step));
        MarkUnsavedChanges();

        return static_cast<int>(moves.size());
    }

    std::vector<EdgeNeighbourHeight> NeighbourEdgeHeights(const Level& level, const Sector& sector, const int floorIndex, const bool ceiling) {
        std::vector<EdgeNeighbourHeight> heights;
        if (floorIndex < 0 || floorIndex >= static_cast<int>(sector.floors.size())) return heights;

        const WallPieces::SectorBounds bounds = WallPieces::ComputeSectorBounds(sector);
        if (!bounds.valid) return heights;

        // How far off the bounding box a wall may sit and still be on its edge.
        const float tolerance = std::max(0.05f, 0.01f * std::max(bounds.maxX - bounds.minX, bounds.maxY - bounds.minY));
        const SectorSurface& own = ceiling ? sector.floors[floorIndex].ceiling : sector.floors[floorIndex].floor;

        for (const Wall& wall : level.walls) {
            if (wall.frontSector == INVALID_ID || wall.backSector == INVALID_ID) continue;

            const ID otherID = wall.frontSector == sector.id ? wall.backSector : wall.backSector == sector.id ? wall.frontSector : INVALID_ID;
            const Sector* other = otherID == INVALID_ID || otherID == sector.id ? nullptr : level.GetSector(otherID);
            if (other == nullptr || other->floors.empty()) continue;

            const auto onLine = [tolerance](const float a, const float b, const float line) {
                return std::abs(a - line) <= tolerance && std::abs(b - line) <= tolerance;
            };

            SlopeDirection edge;
            if (onLine(wall.start.x, wall.end.x, bounds.maxX)) edge = PLUS_X;
            else if (onLine(wall.start.x, wall.end.x, bounds.minX)) edge = MINUS_X;
            else if (onLine(wall.start.y, wall.end.y, bounds.maxY)) edge = PLUS_Z;
            else if (onLine(wall.start.y, wall.end.y, bounds.minY)) edge = MINUS_Z;
            else continue;

            const Vector2 middle = (wall.start + wall.end) * 0.5f;
            const float ownHeight = MapQueries::SurfaceHeightAt(sector, own, middle);

            std::optional<float> best;
            for (const SectorFloor& interval : other->floors) {
                const float height = MapQueries::SurfaceHeightAt(*other, ceiling ? interval.ceiling : interval.floor, middle);
                if (!best.has_value() || std::abs(height - ownHeight) < std::abs(*best - ownHeight)) best = height;
            }

            heights.push_back({edge, *best});
        }

        return heights;
    }

    int SlopeBetweenNeighbours(Level& level, const std::vector<FlatTarget>& targets) {
        constexpr float HEIGHT_EPSILON = 0.001f;

        GeometrySnapshot before = CaptureGeometryUndoSnapshot();
        int changed = 0;

        for (const FlatTarget& target : targets) {
            Sector* sector = level.GetSector(target.sectorID);
            if (sector == nullptr || target.floorIndex < 0 || target.floorIndex >= static_cast<int>(sector->floors.size())) continue;

            const WallPieces::SectorBounds bounds = WallPieces::ComputeSectorBounds(*sector);
            if (!bounds.valid) continue;

            // Each edge's neighbours, averaged when several walls share it.
            float sums[4] = {};
            int counts[4] = {};

            for (const EdgeNeighbourHeight& entry : NeighbourEdgeHeights(level, *sector, target.floorIndex, target.ceiling)) {
                sums[entry.edge] += entry.height;
                ++counts[entry.edge];
            }

            const auto average = [&](const SlopeDirection edge) { return sums[edge] / static_cast<float>(counts[edge]); };

            struct Axis {
                SlopeDirection rising, falling;
                float run;
            };

            const Axis axes[2] = {
                {PLUS_X, MINUS_X, bounds.maxX - bounds.minX},
                {PLUS_Z, MINUS_Z, bounds.maxY - bounds.minY},
            };

            const Axis* chosen = nullptr;
            float chosenRise = -1.0f;

            for (const Axis& axis : axes) {
                if (counts[axis.rising] == 0 || counts[axis.falling] == 0 || axis.run <= 0.0f) continue;

                const float rise = std::abs(average(axis.rising) - average(axis.falling));
                if (rise > chosenRise) {
                    chosen = &axis;
                    chosenRise = rise;
                }
            }

            if (chosen == nullptr) continue;

            // The slope's height is at the edge it starts from, the low one.
            const float atMax = average(chosen->rising);
            const float atMin = average(chosen->falling);
            const bool risesTowardMax = atMax >= atMin;

            const SlopeDirection direction = risesTowardMax ? chosen->rising : chosen->falling;
            const float base = risesTowardMax ? atMin : atMax;
            const float degrees = chosenRise <= HEIGHT_EPSILON ? 0.0f : std::atan2(chosenRise, chosen->run) * Constants::RadToDeg;

            SectorSurface& surface = target.ceiling ? sector->floors[target.floorIndex].ceiling : sector->floors[target.floorIndex].floor;
            if (surface.slopeDirection == direction && std::abs(surface.height - base) <= HEIGHT_EPSILON && std::abs(surface.slopeStrength - degrees) <= HEIGHT_EPSILON)
                continue;

            const std::vector<SectorFloor> floorsBefore = sector->floors;

            surface.slopeDirection = direction;
            surface.height = base;
            surface.slopeStrength = degrees;

            if (!sector->children.empty()) level.PropagateSectorChanges(sector->id, floorsBefore, sector->light);
            ++changed;
        }

        if (changed > 0) {
            PushGeometryUndoSnapshot(std::move(before), "editor.history.slope_between_neighbours", changed);
            MarkUnsavedChanges();
        }

        return changed;
    }

    int MatchSectorBrightness(Level& level, const std::vector<ID>& sectorIDs, const ID sourceSectorID) {
        const Sector* source = level.GetSector(sourceSectorID);
        if (source == nullptr) return 0;

        const Vector3 light = source->light;

        GeometrySnapshot before = CaptureGeometryUndoSnapshot();
        int changed = 0;

        for (const ID sectorID : sectorIDs) {
            Sector* sector = level.GetSector(sectorID);
            if (sector == nullptr || sector->id == sourceSectorID) continue;
            if (sector->light.x == light.x && sector->light.y == light.y && sector->light.z == light.z) continue;

            const Vector3 lightBefore = sector->light;
            sector->light = light;

            if (!sector->children.empty()) level.PropagateSectorChanges(sector->id, sector->floors, lightBefore);
            ++changed;
        }

        if (changed > 0) {
            PushGeometryUndoSnapshot(std::move(before), "editor.history.match_brightness", changed);
            MarkUnsavedChanges();
        }

        return changed;
    }

    // ---- Part clipboard -----------------------------------------------------

    PartClipboard partClipboard;

    void CopyPartsFromFlat(const Sector& sector, const int floorIndex, const bool ceiling) {
        if (floorIndex < 0 || floorIndex >= static_cast<int>(sector.floors.size())) return;

        const SectorFloor& interval = sector.floors[floorIndex];
        const SectorSurface& surface = ceiling ? interval.ceiling : interval.floor;

        PartClipboard copied;
        copied.hasHeight = true;
        copied.height = surface.height;
        copied.hasSlope = true;
        copied.slopeDirection = surface.slopeDirection;
        copied.slopeStrength = surface.slopeStrength;
        copied.hasLight = true;
        copied.light = sector.light;
        copied.hasTint = true;
        copied.tint = surface.texture.FirstFrame().color;
        copied.hasPlacement = !surface.texture.frames.empty();
        copied.placement = surface.texture.FirstFrame();
        copied.hasTags = true;
        copied.tagIds = interval.tagIds;

        partClipboard = std::move(copied);
    }

    void CopyPartsFromWall(const Wall& wall, std::optional<WallSurfaceSlot> slot) {
        if (!slot) {
            for (const WallSurfaceSlot candidate : WALL_SURFACE_SLOTS) {
                if (wall.Surface(candidate).texture.Empty()) continue;
                slot = candidate;
                break;
            }
        }

        const SurfaceTexture& texture = wall.Surface(slot.value_or(WallSurfaceSlot::Top)).texture;

        PartClipboard copied;
        copied.hasTint = true;
        copied.tint = wall.color;
        copied.hasPlacement = !texture.frames.empty();
        copied.placement = texture.FirstFrame();
        copied.hasTags = true;
        copied.tagIds = wall.tagIds;

        partClipboard = std::move(copied);
    }

    namespace {
        struct PastePartInfo {
            const char* historyKey;  // en.json
            const char* pastedToast; // en.json, %d = how many
            const char* missingToast;
        };

        PastePartInfo InfoOf(const PastePart part) {
            switch (part) {
                case PastePart::Height:     return {"editor.history.paste_height",     "editor.toast.height_pasted",     "editor.toast.no_height_copied"};
                case PastePart::Slope:      return {"editor.history.paste_slope",      "editor.toast.slope_pasted",      "editor.toast.no_slope_copied"};
                case PastePart::Brightness: return {"editor.history.paste_brightness", "editor.toast.brightness_pasted", "editor.toast.no_brightness_copied"};
                case PastePart::Tint:       return {"editor.history.paste_tint",       "editor.toast.tint_pasted",       "editor.toast.no_tint_copied"};
                case PastePart::Placement:  return {"editor.history.paste_placement",  "editor.toast.placement_pasted",  "editor.toast.no_placement_copied"};
                case PastePart::Offset:     return {"editor.history.paste_offset",     "editor.toast.offset_pasted",     "editor.toast.no_placement_copied"};
                case PastePart::Scale:      return {"editor.history.paste_scale",      "editor.toast.scale_pasted",      "editor.toast.no_placement_copied"};
                case PastePart::Tags:       return {"editor.history.paste_tags",       "editor.toast.tags_pasted",       "editor.toast.no_tags_copied"};
            }
            return {"", "", ""};
        }

        bool ClipboardHas(const PastePart part) {
            const PartClipboard& clipboard = partClipboard;

            switch (part) {
                case PastePart::Height:     return clipboard.hasHeight;
                case PastePart::Slope:      return clipboard.hasSlope;
                case PastePart::Brightness: return clipboard.hasLight;
                case PastePart::Tint:       return clipboard.hasTint;
                case PastePart::Placement:
                case PastePart::Offset:
                case PastePart::Scale:      return clipboard.hasPlacement;
                case PastePart::Tags:       return clipboard.hasTags;
            }
            return false;
        }

        // Every frame of `texture` takes the copied placement, or only its
        // offset or scale. True if anything changed.
        bool PastePlacementInto(SurfaceTexture& texture, const PastePart part) {
            const TextureFrame& from = partClipboard.placement;
            bool changed = false;

            texture.ForEachFrame([&](TextureFrame& frame) {
                const TextureFrame before = frame;

                if (part == PastePart::Offset) frame.textureOffset = from.textureOffset;
                else if (part == PastePart::Scale) frame.textureScale = from.textureScale;
                else frame.CopyPlacement(from);

                changed = changed || !(frame == before);
            });

            return changed;
        }

        bool SameTint(const Vector4& a, const Vector4& b) {
            return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
        }
    }

    int PastePartOnto(Level& level, const PastePart part, const std::vector<WallPartTarget>& walls, const std::vector<FlatTarget>& flats) {
        const PastePartInfo info = InfoOf(part);

        if (!ClipboardHas(part)) {
            ImGuiDrawFunctions::ShowNotification(Localisation::Get(info.missingToast).c_str(), true, 2.0f);
            return -1;
        }

        const PartClipboard& clipboard = partClipboard;

        UndoStep step;
        step.kind = UNDO_GEOMETRY;
        step.labelKey = info.historyKey;
        step.geometry = CaptureGeometryUndoSnapshot();

        EntityTransformUndo riders;
        std::vector<ID> litSectors; // brightness goes once per sector
        int changed = 0;

        for (const WallPartTarget& target : walls) {
            const auto it = level.wallIDToIndex.find(target.wallID);
            if (it == level.wallIDToIndex.end()) continue;

            Wall& wall = level.walls[it->second];
            bool wallChanged = false;

            switch (part) {
                case PastePart::Tint:
                    wallChanged = !SameTint(wall.color, clipboard.tint);
                    wall.color = clipboard.tint;
                    break;

                case PastePart::Tags:
                    wallChanged = wall.tagIds != clipboard.tagIds;
                    wall.tagIds = clipboard.tagIds;
                    break;

                case PastePart::Placement:
                case PastePart::Offset:
                case PastePart::Scale:
                    if (target.slot) wallChanged = PastePlacementInto(wall.Surface(*target.slot).texture, part);
                    else {
                        // Bitwise or: every piece takes it.
                        wallChanged = PastePlacementInto(wall.top.texture, part) | PastePlacementInto(wall.bottom.texture, part);
                        if (wall.HasMiddle()) wallChanged = PastePlacementInto(wall.middle.texture, part) || wallChanged;
                    }
                    break;

                default: // height, slope and brightness are the flats'
                    break;
            }

            changed += wallChanged;
        }

        for (const FlatTarget& target : flats) {
            Sector* sector = level.GetSector(target.sectorID);
            if (sector == nullptr || target.floorIndex < 0 || target.floorIndex >= static_cast<int>(sector->floors.size())) continue;

            SectorFloor& interval = sector->floors[target.floorIndex];
            SectorSurface& surface = target.ceiling ? interval.ceiling : interval.floor;
            const std::vector<SectorFloor> floorsBefore = sector->floors;
            const Vector3 lightBefore = sector->light;
            bool flatChanged = false;

            switch (part) {
                case PastePart::Height: {
                    const auto [low, high] = FlatHeightLimits(*sector, target.floorIndex, target.ceiling);
                    if (low > high) break;

                    const float height = std::clamp(clipboard.height, low, high);
                    if (height == surface.height) break;

                    // Sets the height and propagates to children itself.
                    SetFlatHeight(level, *sector, target.floorIndex, target.ceiling, height, riders);
                    ++changed;
                    continue;
                }

                case PastePart::Slope:
                    flatChanged = surface.slopeDirection != clipboard.slopeDirection || surface.slopeStrength != clipboard.slopeStrength;
                    surface.slopeDirection = clipboard.slopeDirection;
                    surface.slopeStrength = clipboard.slopeStrength;
                    break;

                case PastePart::Brightness: {
                    if (std::ranges::find(litSectors, sector->id) != litSectors.end()) break;
                    litSectors.push_back(sector->id);

                    const Vector3& light = clipboard.light;
                    flatChanged = sector->light.x != light.x || sector->light.y != light.y || sector->light.z != light.z;
                    sector->light = light;
                    break;
                }

                case PastePart::Tint: {
                    // On every frame, like the other per-frame values.
                    const SurfaceTexture before = surface.texture;
                    surface.texture.SetColor(clipboard.tint);
                    flatChanged = !(surface.texture == before);
                    break;
                }

                case PastePart::Placement:
                case PastePart::Offset:
                case PastePart::Scale:
                    flatChanged = PastePlacementInto(surface.texture, part);
                    break;

                case PastePart::Tags:
                    flatChanged = interval.tagIds != clipboard.tagIds;
                    interval.tagIds = clipboard.tagIds;
                    break;
            }

            if (!flatChanged) continue;

            if (!sector->children.empty()) level.PropagateSectorChanges(sector->id, floorsBefore, lightBefore);
            ++changed;
        }

        if (changed > 0) {
            step.count = changed;
            if (!riders.positions.empty()) step.carriedEntities = std::move(riders);

            PushUndoStep(std::move(step));
            MarkUnsavedChanges();
        }

        char message[128];
        std::snprintf(message, sizeof(message), Localisation::Get(info.pastedToast).c_str(), changed);
        ImGuiDrawFunctions::ShowNotification(message, changed == 0, 1.5f);

        return changed;
    }

    int DropSelectedEntitiesToFloor() {
        return MoveSelectedEntities("editor.history.drop_entities", [](ID, const Vector3 position) {
            return Vector3{position.x, FloorHeightAt({position.x, position.z}), position.z};
        });
    }

    namespace {
        // The current positions of the entities `undo` names.
        EntityTransformUndo CurrentPositions(const Level& level, const EntityTransformUndo& undo) {
            EntityTransformUndo current;

            for (const auto& [entityID, position] : undo.positions)
                if (const ComponentTransform* transform = level.transforms.Get(entityID))
                    current.positions.emplace_back(entityID, transform->position);

            return current;
        }

        // Moves the entities `undo` names back to its positions and leaves
        // their current ones in it.
        void SwapEntityPositions(Level& level, EntityTransformUndo& undo) {
            EntityTransformUndo current = CurrentPositions(level, undo);

            for (const auto& [entityID, position] : undo.positions) {
                ComponentTransform* transform = level.transforms.Get(entityID);
                if (transform == nullptr) continue;

                transform->SetPosition(position);
                transform->isDirty = true;
            }

            undo = std::move(current);
        }

        // Selected entities the restore removed are dropped, and the
        // primary's copy is refreshed.
        void RestoreEntitiesSnapshot(Level& level, const EntitiesSnapshot& snapshot) {
            level.entities = snapshot.entities;
            level.nextEntityID = snapshot.nextEntityID;

#define RESTORE_STORAGE(Type, Bit, Storage, LabelKey) level.Storage = snapshot.Storage;
            TILKY_COMPONENTS(RESTORE_STORAGE)
#undef RESTORE_STORAGE

            // Each selection only against the level its IDs are from: the
            // Map's, and the edited UI's.
            const Level* editedLayout = UIEditedLayout();
            if (&level == (editedLayout != nullptr ? editedLayout : &EditorLevel()) && level.GetEntity(selectedUIEntityID) == nullptr)
                selectedUIEntityID = INVALID_ID;

            MarkUnsavedChanges();
            if (&level != &EditorLevel()) return;

            std::erase_if(selectedEntities, [&level](const ID id) { return level.GetEntity(id) == nullptr; });

            if (const Entity* primary = level.GetEntity(selectedEntity.id)) selectedEntity = *primary;
            else if (!selectedEntities.empty()) selectedEntity = *level.GetEntity(selectedEntities.back());
            else editingEntity = false;
        }

        void SwapUndoStepIn(UndoStep& step);

        // Puts `step`'s state back and leaves the state it replaced in
        // `step`, so the same step takes it back the other way. A step made
        // in a UI layout is put back there, and the UI editor shows it.
        void SwapUndoStep(UndoStep& step) {
            Level* layout = step.uiLayout != 0 ? UILayouts::Get(step.uiLayout) : nullptr;
            if (step.uiLayout != 0 && layout == nullptr) return; // its file is gone

            // A step in the level itself only switches the UI panel to the
            // level's own UI when it is a UI step: undoing a wall must not
            // close the layout open beside the map.
            if (step.uiLayout != uiEditedLayout && (step.uiLayout != 0 || std::string_view(step.labelKey).starts_with("editor.history.ui_")))
                SetUIEditedLayout(step.uiLayout);

            LevelManager::ScopedCurrentLevel scope(layout != nullptr ? *layout : EditorLevel());
            SwapUndoStepIn(step);
        }

        void SwapUndoStepIn(UndoStep& step) {
            Level& level = LevelManager::CurrentLevel();

            if (step.wallSnaps.has_value()) std::swap(*step.wallSnaps, WallSnap::All());
            if (step.floorSnapOff.has_value()) std::swap(*step.floorSnapOff, level.floorSnapOff);
            if (step.carriedEntities.has_value()) SwapEntityPositions(level, *step.carriedEntities);
            if (step.withEntities.has_value()) {
                EntitiesSnapshot current = CaptureEntitiesSnapshot();
                RestoreEntitiesSnapshot(level, *step.withEntities);
                step.withEntities = std::move(current);
            }

            switch (step.kind) {
                case UNDO_GEOMETRY: {
                    GeometrySnapshot current = CaptureGeometryUndoSnapshot();
                    RestoreGeometrySnapshot(step.geometry);
                    step.geometry = std::move(current);
                    break;
                }
                case UNDO_ENTITY_POSITIONS: {
                    SwapEntityPositions(level, step.positions);
                    MarkUnsavedChanges();
                    break;
                }
                case UNDO_ENTITIES: {
                    EntitiesSnapshot current = CaptureEntitiesSnapshot();
                    RestoreEntitiesSnapshot(level, step.entities);
                    step.entities = std::move(current);
                    break;
                }
                case UNDO_COMMENTS: {
                    std::swap(level.comments, step.comments.comments);
                    std::swap(level.nextCommentID, step.comments.nextCommentID);
                    MarkUnsavedChanges();
                    break;
                }
                case UNDO_ENTITY_COMPONENTS: {
                    SwapEntityComponents(level, step.components);

                    // Not for a UI layout's step: the Map's selection isn't in it.
                    if (const Entity* primary = &level == &EditorLevel() ? level.GetEntity(selectedEntity.id) : nullptr; primary != nullptr)
                        selectedEntity = *primary;
                    MarkUnsavedChanges();
                    break;
                }
            }
        }

        EntityComponentsState CaptureEntityComponentsState(Level& level, const Entity& entity) {
            EntityComponentsState state;
            state.entity = entity;

#define CAPTURE_OWNED(Type, Bit, Storage, LabelKey) \
            for (const Type* component : level.Storage.GetAll(entity.id)) state.Storage.push_back(*component);
            TILKY_COMPONENTS(CAPTURE_OWNED)
#undef CAPTURE_OWNED

            return state;
        }

        // Replaces everything the owner has in `storage` with `components`,
        // keeping their instance IDs.
        template<typename Storage, typename T>
        void RestoreOwnedComponents(Storage& storage, const ID ownerID, const std::vector<T>& components) {
            storage.RemoveAll(ownerID);

            for (const T& component : components) {
                if constexpr (std::is_same_v<T, ComponentScript>) {
                    ComponentScript& script = storage.Add(ownerID, component.instanceID);
                    const ScriptInstanceID instanceID = script.instanceID;
                    script = component;
                    script.instanceID = instanceID;
                }
                else storage.InsertLoaded(component);
            }
        }
    }

    EntityComponentsSnapshot CaptureEntityComponents(Level& level, const std::vector<ID>& entityIDs) {
        EntityComponentsSnapshot snapshot;

        for (const ID entityID : entityIDs)
            if (const Entity* entity = level.GetEntity(entityID))
                snapshot.push_back(CaptureEntityComponentsState(level, *entity));

        return snapshot;
    }

    void SwapEntityComponents(Level& level, EntityComponentsSnapshot& snapshot) {
        for (EntityComponentsState& state : snapshot) {
            Entity* entity = level.GetEntity(state.entity.id);
            if (entity == nullptr) continue;

            EntityComponentsState current = CaptureEntityComponentsState(level, *entity);
            *entity = state.entity;

#define RESTORE_OWNED(Type, Bit, Storage, LabelKey) RestoreOwnedComponents(level.Storage, state.entity.id, state.Storage);
            TILKY_COMPONENTS(RESTORE_OWNED)
#undef RESTORE_OWNED

            if (ComponentTransform* transform = level.transforms.Get(state.entity.id)) transform->isDirty = true;

            state = std::move(current);
        }
    }

    void AddMissingEntityComponents(EntityComponentsSnapshot& into, EntityComponentsSnapshot from) {
        for (EntityComponentsState& state : from) {
            const bool present = std::ranges::any_of(into, [&state](const EntityComponentsState& existing) {
                return existing.entity.id == state.entity.id;
            });

            if (!present) into.push_back(std::move(state));
        }
    }

    void BeginInspectorEdit(Level& level, InspectorEditTracker& tracker, const ID entityID) {
        // A drag or typing session ends when its widget lets go, still
        // reported here from the frame before.
        if (tracker.entityID != entityID || !ImGui::IsAnyItemActive()) tracker.stepOpen = false;

        tracker.entityID = entityID;
        tracker.before = LevelSerialization::EntitiesToJson(level, {entityID});
        tracker.beforeState = CaptureEntityComponents(level, {entityID});
    }

    std::optional<EntityComponentsSnapshot> EndInspectorEdit(Level& level, InspectorEditTracker& tracker, const std::vector<ID>& others) {
        if (level.GetEntity(tracker.entityID) == nullptr) return std::nullopt;
        if (LevelSerialization::EntitiesToJson(level, {tracker.entityID}) == tracker.before) return std::nullopt;

        std::vector<ID> otherIDs;
        for (const ID id : others) if (id != tracker.entityID) otherIDs.push_back(id);

        EntityComponentsSnapshot snapshot = std::move(tracker.beforeState);
        AddMissingEntityComponents(snapshot, CaptureEntityComponents(level, otherIDs));
        tracker.beforeState.clear();

        return snapshot;
    }

    void RecordInspectorEdit(Level& level, InspectorEditTracker& tracker, const std::vector<ID>& others) {
        std::optional<EntityComponentsSnapshot> before = EndInspectorEdit(level, tracker, others);
        if (!before.has_value()) return;

        if (tracker.stepOpen && tracker.historyVersion == undoHistoryVersion &&
            !undoSteps.empty() && undoSteps.back().kind == UNDO_ENTITY_COMPONENTS) {
            UndoStep& step = undoSteps.back();
            AddMissingEntityComponents(step.components, std::move(*before));
            step.count = static_cast<int>(step.components.size());
            MarkUnsavedChanges();
        }
        else {
            UndoStep step;
            step.kind = UNDO_ENTITY_COMPONENTS;
            step.labelKey = "editor.history.edit_entities";
            step.count = static_cast<int>(before->size());
            step.components = std::move(*before);

            PushUndoStep(std::move(step));
        }

        tracker.stepOpen = true;
        tracker.historyVersion = undoHistoryVersion;
    }

    namespace {
        void BeginGeometryInspectorEdit(GeometryInspectorEditTracker& tracker, const bool isSector, const ID id) {
            if (tracker.isSector != isSector || tracker.id != id || !ImGui::IsAnyItemActive()) tracker.stepOpen = false;

            tracker.isSector = isSector;
            tracker.id = id;
        }
    }

    void BeginWallInspectorEdit(GeometryInspectorEditTracker& tracker, const Wall& wall) {
        BeginGeometryInspectorEdit(tracker, false, wall.id);
        tracker.before = LevelSerialization::WallToJson(wall);
        tracker.wallBefore = wall;
        tracker.sectorBefore.reset();
    }

    void BeginSectorInspectorEdit(GeometryInspectorEditTracker& tracker, const Sector& sector) {
        BeginGeometryInspectorEdit(tracker, true, sector.id);
        tracker.before = LevelSerialization::SectorToJson(sector);
        tracker.sectorBefore = sector;
        tracker.wallBefore.reset();
    }

    bool EndGeometryInspectorEdit(const Level& level, GeometryInspectorEditTracker& tracker,
                                  std::vector<Wall>* walls, std::vector<Sector>* sectors) {
        if (tracker.isSector) {
            const Sector* sector = level.GetSector(tracker.id);
            if (sector == nullptr || LevelSerialization::SectorToJson(*sector) == tracker.before) return false;
        }
        else {
            const auto it = std::ranges::find(level.walls, tracker.id, &Wall::id);
            if (it == level.walls.end() || LevelSerialization::WallToJson(*it) == tracker.before) return false;
        }

        *walls = level.walls;
        *sectors = level.sectors;

        if (tracker.isSector) *std::ranges::find(*sectors, tracker.id, &Sector::id) = *tracker.sectorBefore;
        else *std::ranges::find(*walls, tracker.id, &Wall::id) = *tracker.wallBefore;

        return true;
    }

    bool RecordGeometryInspectorEdit(const Level& level, GeometryInspectorEditTracker& tracker, const char* labelKey) {
        std::vector<Wall> walls;
        std::vector<Sector> sectors;
        if (!EndGeometryInspectorEdit(level, tracker, &walls, &sectors)) return false;

        // A step already open holds the state from before the whole drag.
        if (!tracker.stepOpen || tracker.historyVersion != undoHistoryVersion ||
            undoSteps.empty() || undoSteps.back().kind != UNDO_GEOMETRY) {
            GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
            snapshot.walls = std::move(walls);
            snapshot.sectors = std::move(sectors);

            PushGeometryUndoSnapshot(std::move(snapshot), labelKey);
        }

        tracker.stepOpen = true;
        tracker.historyVersion = undoHistoryVersion;
        MarkUnsavedChanges();
        return true;
    }

    void BeginLinedefInspectorEdit(LinedefInspectorEditTracker& tracker, const Linedef& linedef) {
        if (tracker.id != linedef.id || !ImGui::IsAnyItemActive()) tracker.stepOpen = false;

        tracker.id = linedef.id;
        tracker.before = linedef;
    }

    bool RecordLinedefInspectorEdit(const Level& level, LinedefInspectorEditTracker& tracker, const char* labelKey) {
        const Linedef* linedef = level.GetLinedef(tracker.id);
        if (linedef == nullptr || !tracker.before.has_value() || *linedef == *tracker.before) return false;

        // A step already open holds the state from before the whole drag.
        if (!tracker.stepOpen || tracker.historyVersion != undoHistoryVersion ||
            undoSteps.empty() || undoSteps.back().kind != UNDO_GEOMETRY) {
            GeometrySnapshot snapshot = CaptureGeometryUndoSnapshot();
            *std::ranges::find(snapshot.linedefs, tracker.id, &Linedef::id) = *tracker.before;

            PushGeometryUndoSnapshot(std::move(snapshot), labelKey);
        }

        tracker.stepOpen = true;
        tracker.historyVersion = undoHistoryVersion;
        MarkUnsavedChanges();
        return true;
    }

    EntitiesSnapshot CaptureEntitiesSnapshot() {
        const Level& level = LevelManager::CurrentLevel();

        EntitiesSnapshot snapshot;
        snapshot.entities = level.entities;
        snapshot.nextEntityID = level.nextEntityID;

#define CAPTURE_STORAGE(Type, Bit, Storage, LabelKey) snapshot.Storage = level.Storage;
        TILKY_COMPONENTS(CAPTURE_STORAGE)
#undef CAPTURE_STORAGE

        return snapshot;
    }

    // Every undoable edit lands here, so it's also where the level is marked
    // unsaved - creating a sector or wall marks nothing else.
    void PushUndoStep(UndoStep step) {
        // Made while the UI editor edits a layout: it belongs to the layout.
        step.uiLayout = UILayouts::IdOf(&LevelManager::CurrentLevel());

        undoSteps.push_back(std::move(step));
        if (undoSteps.size() > MAX_MAP_UNDO_STEPS) undoSteps.erase(undoSteps.begin());

        redoSteps.clear();
        ++undoHistoryVersion;
        MarkUnsavedChanges();
    }

    void PushEntitiesUndo(EntitiesSnapshot before, const char* labelKey, const int count,
                          std::optional<WallSnap::Snaps> wallSnapsBefore) {
        UndoStep step;
        step.kind = UNDO_ENTITIES;
        step.labelKey = labelKey;
        step.count = count;
        step.entities = std::move(before);
        step.wallSnaps = std::move(wallSnapsBefore);

        PushUndoStep(std::move(step));
    }

    bool RunPrefabActionWithUndo() {
        if (!ImGuiDrawFunctions::HasPrefabAction()) return false;

        EntitiesSnapshot before = CaptureEntitiesSnapshot();
        std::unordered_set<ID> floorSnapOffBefore = LevelManager::CurrentLevel().floorSnapOff;
        const char* labelKey = ImGuiDrawFunctions::PrefabActionLabelKey();
        ImGuiDrawFunctions::RunPrefabAction();

        UndoStep step;
        step.kind = UNDO_ENTITIES;
        step.labelKey = labelKey;
        step.count = 1;
        step.entities = std::move(before);
        // A created camera entity starts with Snap to Floor off. Undone, its
        // ID is free again, and the next entity must not get the flag with it.
        step.floorSnapOff = std::move(floorSnapOffBefore);
        PushUndoStep(std::move(step));
        return true;
    }

    void PushEntityPositionsUndo(EntityTransformUndo before, const char* labelKey, const int count) {
        UndoStep step;
        step.kind = UNDO_ENTITY_POSITIONS;
        step.labelKey = labelKey;
        step.count = count;
        step.positions = std::move(before);

        PushUndoStep(std::move(step));
    }

    CommentsSnapshot CaptureCommentsSnapshot() {
        const Level& level = LevelManager::CurrentLevel();
        return {level.comments, level.nextCommentID};
    }

    void PushCommentsUndo(CommentsSnapshot before, const char* labelKey) {
        UndoStep step;
        step.kind = UNDO_COMMENTS;
        step.labelKey = labelKey;
        step.comments = std::move(before);

        PushUndoStep(std::move(step));
    }

    void DisableWallSnapsWithUndo(const std::vector<ID>& entities) {
        int snapped = 0;
        for (const ID entityID : entities) if (WallSnap::Find(entityID) != nullptr) ++snapped;
        if (snapped == 0) return;

        // Only the snaps change; the entities stay where they are.
        UndoStep step;
        step.kind = UNDO_ENTITY_POSITIONS;
        step.labelKey = "editor.history.disable_wall_snap";
        step.count = snapped;
        step.wallSnaps = WallSnap::All();

        WallSnap::Disable(entities);
        PushUndoStep(std::move(step));
    }

    namespace {
        // Gap changes closer together than this are one undo step.
        constexpr Uint64 WALL_SNAP_GAP_MERGE_MS = 500;
        Uint64 lastWallSnapGapTicks = 0;
        std::uint64_t lastWallSnapGapVersion = 0;
    }

    void SetWallSnapGapWithUndo(Level& level, const std::vector<ID>& entities, const float gap) {
        const Uint64 now = SDL_GetTicks();
        const bool merge = now - lastWallSnapGapTicks < WALL_SNAP_GAP_MERGE_MS &&
                           lastWallSnapGapVersion == undoHistoryVersion && !undoSteps.empty();

        if (!merge) {
            UndoStep step;
            step.kind = UNDO_ENTITY_POSITIONS;
            step.labelKey = "editor.history.wall_snap_gap";
            step.count = static_cast<int>(entities.size());
            step.wallSnaps = WallSnap::All();

            for (const ID entityID : entities)
                if (const ComponentTransform* transform = level.transforms.Get(entityID))
                    step.positions.positions.emplace_back(entityID, transform->position);

            PushUndoStep(std::move(step));
        }

        WallSnap::SetGap(level, entities, gap);
        MarkUnsavedChanges();

        lastWallSnapGapTicks = now;
        lastWallSnapGapVersion = undoHistoryVersion;
    }

    void UndoLastAction() {
        if (undoSteps.empty()) return;

        UndoStep step = std::move(undoSteps.back());
        undoSteps.pop_back();

        SwapUndoStep(step);
        // A layout's own changes show as the layout being unsaved.
        if (step.uiLayout == 0) MarkUnsavedChanges();
        redoSteps.push_back(std::move(step));
        ++undoHistoryVersion;
    }

    void RedoLastAction() {
        if (redoSteps.empty()) return;

        UndoStep step = std::move(redoSteps.back());
        redoSteps.pop_back();

        SwapUndoStep(step);
        if (step.uiLayout == 0) MarkUnsavedChanges();
        undoSteps.push_back(std::move(step));
        ++undoHistoryVersion;
    }

    void JumpToUndoPosition(const std::size_t position) {
        while (undoSteps.size() > position) UndoLastAction();
        while (undoSteps.size() < position && !redoSteps.empty()) RedoLastAction();
    }

    void SelectAllInMode() {
        Level& level = LevelManager::CurrentLevel();

        if (currentMode == MODE_GEOMETRY && linedefMode) {
            ClearLinedefSelection();

            for (const Linedef& linedef : level.linedefs) {
                selectedLinedefs.push_back(linedef.id);
                selectedLinedefID = linedef.id;
            }
        }
        else if (currentMode == MODE_GEOMETRY) {
            ClearWallSelection();

            for (const Wall& wall : level.walls) {
                if (!WallPassesFilter(wall)) continue;

                selectedWalls.push_back(wall.id);
                selectedWallID = wall.id;
            }
        }
        else if (currentMode == MODE_ENTITY) {
            ClearEntitySelection();

            for (const Entity& entity : level.entities) {
                if (!EntityPassesFilter(entity) || level.transforms.Get(entity.id) == nullptr) continue;

                if (selectedEntities.empty()) SelectEntity(entity.id);
                else selectedEntities.push_back(entity.id);
            }
        }
        else if (currentMode == MODE_SECTOR) {
            ClearSectorSelection();

            for (const Sector& sector : level.sectors) {
                if (selectedSectors.empty()) SelectSector(sector.id);
                else selectedSectors.push_back(sector.id);
            }
        }
    }

    int CreatePrefabsFromSelectedEntities(std::string* errorMessage) {
        Level& level = LevelManager::CurrentLevel();

        const fs::path folder = ProjectManager::GetAssetsPath() / "Prefabs";

        std::error_code ec;
        fs::create_directories(folder, ec);
        if (ec) {
            if (errorMessage) *errorMessage = "could not create " + folder.string() + ": " + ec.message();
            return 0;
        }

        int created = 0;

        // Copied: linking an entity doesn't change the selection, but be safe.
        for (const ID entityID : std::vector<ID>(selectedEntities)) {
            const Entity* entity = level.GetEntity(entityID);
            if (entity == nullptr || level.ui_transforms.Has(entityID)) continue;

            if (!CreatePrefabFromEntity(entityID, folder, errorMessage).empty()) ++created;
        }

        return created;
    }

    fs::path CreatePrefabFromEntity(const ID entityID, const fs::path& folder, std::string* errorMessage) {
        Level& level = LevelManager::CurrentLevel();

        const Entity* entity = level.GetEntity(entityID);
        if (entity == nullptr) {
            if (errorMessage) *errorMessage = "the entity no longer exists";
            return {};
        }

        // Never overwrite: "Goblin.prefab", then "Goblin (2).prefab", ...
        const std::string stem = PrefabFileStem(entity->name);
        std::string fileName = stem + std::string(Prefab::kExtension);

        std::error_code ec;
        for (int copy = 2; fs::exists(folder / fileName, ec); ++copy)
            fileName = stem + " (" + std::to_string(copy) + ")" + std::string(Prefab::kExtension);

        const std::string reference = (folder / fileName).lexically_relative(ProjectManager::GetAssetsPath()).generic_string();

        if (!Prefab::CreateFromEntity(level, entityID, reference, errorMessage)) return {};

        MarkUnsavedChanges();
        return folder / fileName;
    }
}

namespace Editor {
    void AddWall(const Wall& wall) {
        Level& level = LevelManager::CurrentLevel();

        Wall copy = wall;

        if (copy.id == INVALID_ID) copy.id = level.nextWallID++;
        else level.nextWallID = std::max(level.nextWallID, copy.id + 1);

        level.walls.push_back(copy);

        MapQueries::RebuildSectorRuntimeLinks(level);
    }

    void AddSector(const Sector& sector) {
        Level& level = LevelManager::CurrentLevel();

        Sector copy = sector;

        if (copy.floors.empty()) {
            copy.floors.push_back({
                {0.0f, {}},
                {DEFAULT_SECTOR_CEILING_HEIGHT, {}}
            });
        }

        if (copy.id == INVALID_ID) copy.id = level.nextSectorID++;
        else level.nextSectorID = std::max(level.nextSectorID, copy.id + 1);

        level.sectors.push_back(copy);

        MapQueries::RebuildSectorRuntimeLinks(level);
    }
}