#pragma once

#include <string>
#include <vector>
#include <Headers/Objects/Sector.hpp>

#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Objects/Wall.hpp"

struct Level;

// Wall-graph-first sector topology.
//
// This module owns turning a hand-drawn polyline into real map geometry:
// it inserts the drawn points into the level's existing wall graph
// (splitting/reusing walls as needed), retraces every enclosed face in
// the *entire* resulting graph, and reconciles those faces against the
// sectors that existed before the call so unrelated/unchanged sectors
// keep their stable IDs and properties. See MapTopology.cpp for the
// staged writeup (it mirrors the design doc this module was built from).
//
// This module has no dependency on the editor - it only knows about
// Level/Wall/Sector. MapEditorInternal::ApplyDrawnGeometry (declared in
// EditorInternal.hpp) is the thin editor-facing wrapper that adapts
// MapEditorInternal::PendingSectorParams to NewSectorParams below and
// handles undo/selection as an editor concern.
namespace MapTopology {
    // World-space epsilon used for every "same point" / "on this
    // segment" / "collinear" test in this module. Deliberately well
    // below a single grid unit so it never welds two vertices the user
    // actually meant to keep apart, while still comfortably absorbing
    // the float error that intersection math introduces.
    inline constexpr float kEpsilon = 0.015f;

    bool PointsEquivalent(const Vector2& a, const Vector2& b, float epsilon = kEpsilon);

    // Strict interior containment - false when `p` is at/near `a` or `b`.
    // Use PointsEquivalent against the endpoints for that case instead.
    bool PointOnSegmentInterior(const Vector2& p, const Vector2& a, const Vector2& b, float epsilon = kEpsilon);

    Vector2 ClosestPointOnSegment(const Vector2& p, const Vector2& a, const Vector2& b);

    // Scans every wall for the closest point that lies within
    // `maxDistance` of `point`, restricted to each wall's *interior*
    // (an existing endpoint is intentionally not a candidate here - the
    // editor already snaps to endpoints on its own, with priority over
    // this). Used to let a click near the side of a wall snap onto it,
    // so committing the chain later splits that wall there. Returns
    // false and leaves `outPoint` untouched if nothing is in range.
    bool ClosestPointOnAnyWall(
        const std::vector<Wall>& walls,
        const Vector2& point,
        float maxDistance,
        Vector2* outPoint
    );

    // Cosmetic template for a brand new sector. Mirrors
    // MapEditorInternal::PendingSectorParams field-for-field without
    // this module depending on the editor.
    struct NewSectorParams {
        std::string wallTopTexture;
        std::string wallBottomTexture;

        std::vector<SectorFloor> floors = {
            {
                {0.0f, {1.0f, 1.0f, 1.0f, 1.0f}, {}},
                {DEFAULT_SECTOR_CEILING_HEIGHT, {1.0f, 1.0f, 1.0f, 1.0f}, {}}
            }
        };

        Vector3 lightValue = {255.0f, 255.0f, 255.0f};
        Vector4 wallColor = {1.0f, 1.0f, 1.0f, 1.0f};

        // A brand-new sector that touches existing sectors takes the
        // bottom floor + ceiling heights of the neighbour whose bottom
        // floor is lowest, instead of the heights in `floors`. Only used
        // when `floors` has exactly one floor; with no existing neighbour
        // `floors` is used as given.
        bool inheritLowestNeighbourHeights = false;
    };

    struct ApplyResult {
        bool success = false;

        // True if the resulting graph encloses at least one more sector
        // than `level` had before the call (i.e. the edit actually
        // carved out new space, rather than just adding/splitting walls
        // that don't enclose anything new yet).
        bool createdNewFace = false;

        // Every sector ID present in the result that did not exist in
        // `level` before the call - freshly-created sectors, plus any
        // split-off siblings of a sector that got subdivided. Empty on
        // failure. The editor uses this to decide what to select.
        std::vector<ID> affectedSectorIDs;

        // Human-readable outcome (success or rejection reason), safe to
        // log or surface directly in a UI toast.
        std::string message;
    };

    // Inserts `drawnPoints` into `level`'s wall graph and rebuilds every
    // sector from the resulting topology.
    //
    // `drawnPoints` is always an *open* polyline: consecutive pairs only,
    // with no implicit closing edge from the last point back to the
    // first. Repeat the first point at the end if you want to close a
    // loop back on itself - see MapEditorInternal::FinishSectorSelection
    // for the canonical example.
    //
    // Atomic: on rejection (fewer than two distinct points, a
    // self-intersecting input chain, etc.) `level` is left completely
    // untouched and `success` is false. On success, level.walls,
    // level.sectors, level.nextWallID and level.nextSectorID are fully
    // replaced with the rebuilt topology and
    // MapQueries::RebuildSectorRuntimeLinks(level) has already been
    // called - the caller only still owns any undo snapshot and
    // selection follow-up beyond `affectedSectorIDs`.
    ApplyResult ApplyDrawnGeometry(Level& level, const std::vector<Vector2>& drawnPoints, const NewSectorParams& params);

    // Re-derives every sector purely from `level.walls` as they
    // currently stand, without inserting any new geometry. Runs the
    // exact same trace/nesting/reconcile/rebuild stages
    // ApplyDrawnGeometry does, so sectors that are still enclosed the
    // same way keep their IDs and properties, sectors whose bounding
    // walls have gone disappear, and any hole relationships are
    // recomputed from scratch.
    //
    // Intended for callers that edit `level.walls` directly (deleting a
    // sector's bounding walls, for instance) and need the sector layer
    // brought back in sync afterwards - hand-patching a parent's
    // innerLoops is not reliable once several sectors can share one
    // hole. Returns false only if the pass itself failed, in which case
    // `level` is untouched.
    bool RebuildSectorsFromWalls(Level& level);

    // Turns an arbitrary wall list back into a planar graph after walls
    // were moved directly (a Geometry Mode drag): welds endpoints within
    // kEpsilon of each other onto one exact point, splits a wall wherever
    // another wall's endpoint lands inside it or two walls cross, then
    // drops zero-length walls and all but the first of any walls that
    // ended up spanning the same two points. Split halves copy every
    // property of the wall they came from. Returns whether anything
    // changed; follow a true with RebuildSectorsFromWalls.
    //
    // With `focusWallIDs`, only problems involving one of those walls are
    // fixed - the rest of the level is left as it is, overlaps and all -
    // and where a focus wall lands exactly on another wall, the other one
    // is kept. Empty means every wall.
    bool PlanarizeWalls(std::vector<Wall>& walls, ID& nextWallID, const std::vector<ID>& focusWallIDs = {});

    // Runs the exact same algorithm as ApplyDrawnGeometry without ever
    // touching `level`, returning whether it would enclose at least one
    // new sector. Used by the editor's click handler to decide, before
    // committing, whether ending the in-progress chain on existing
    // geometry actually closes something yet or whether the chain should
    // just keep growing.
    bool WouldEncloseNewFace(const Level& level, const std::vector<Vector2>& drawnPoints);
}