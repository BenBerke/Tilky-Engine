#pragma once

#include <vector>

#include "Headers/Objects/Sector.hpp"
#include "Headers/Objects/Wall.hpp"

struct Level;
struct Matrix4;
struct ComponentTransform;
struct ComponentSprite;

namespace MapQueries {
    int FindSectorContainingPoint(
        const std::vector<Sector>& sectors,
        Vector2 position,
        int hintSector = -1
    );

    // Height of one of `sector`'s floors or ceilings at `point`, slope
    // included. Slopes run from an edge of the sector's bounding rectangle,
    // as in the renderer and PhysicsSystem.
    [[nodiscard]] float SurfaceHeightAt(const Sector& sector, const SectorSurface& surface, Vector2 point);

    // The floor of `sector` whose floor-to-ceiling span at `point` is nearest
    // `height` (0 away when inside it). -1 when the sector has no floors.
    [[nodiscard]] int FindFloorAtHeight(const Sector& sector, Vector2 point, float height);

    // Puts the transform's feet on the floor it is in (FindFloorAtHeight) of
    // the sector under it. False, leaving it alone, outside every sector.
    bool SnapToFloor(Level& level, ComponentTransform& transform);

    // A point at the middle of sectors[sectorIndex] (map X and Z): the
    // area-weighted centroid of its triangles (holes left out), or, when that
    // falls outside it (an L, a ring), the centre of its largest triangle.
    [[nodiscard]] Vector2 SectorCentre(const std::vector<Sector>& sectors, int sectorIndex);

    // Moves the transform to SectorCentre of the sector under it, keeping its
    // height above the floor it is in. False, leaving it alone, outside
    // every sector.
    bool CentreInSector(Level& level, ComponentTransform& transform);

    // Height of the entity's visible top above its feet: the highest active
    // sprite (SpriteWorldSize tall) or solid collider. EntityBoxSize's height
    // when it has neither.
    [[nodiscard]] float EntityTopAboveFeet(const Level& level, const ComponentTransform& transform);

    // An entity with no sprite or model is a box this many units on each
    // side at Transform scale 1.
    inline constexpr float BARE_ENTITY_SIZE = 64.0f;

    // World width (x) and height (y) of a sprite's picture as the renderer
    // draws it: its first texture's pixel size over the project's texels per
    // unit (TextureTiling), times the Transform's |scale.x| and |scale.y|.
    // The renderer sizes each view and frame by its own picture; this uses
    // the first one set.
    [[nodiscard]] Vector2 SpriteWorldSize(const ComponentSprite& sprite, const ComponentTransform& transform);

    // The box an entity takes up when its colliders don't count (rays
    // without requireCollider, the automap): its widest active sprite
    // (SpriteWorldSize, as deep as it is wide, as tall as the highest
    // sprite's top including its offset), else its model
    // (MODEL_BASE_SIZE times the scale; rays use the mesh's own shape
    // instead when it can be read), else BARE_ENTITY_SIZE times the scale. x and z
    // are the full width and depth, y the height above the feet.
    [[nodiscard]] Vector3 EntityBoxSize(const Level& level, const ComponentTransform& transform);

    // EntityBoxSize as rays meet it: as wide and deep as what shows of its
    // sprites, without the transparent sides of their pictures.
    [[nodiscard]] Vector3 EntityRayBoxSize(const Level& level, const ComponentTransform& transform);

    // Puts the transform at the height its heightMode asks for: feet on the
    // floor, or visible top against the ceiling, of the floor span nearest
    // its feet in the sector under it. Does nothing for Free, with a
    // Rigidbody, or outside every sector. Marks it dirty when it moved.
    // True when it moved.
    bool ApplyHeightMode(Level& level, ComponentTransform& transform);

    // ApplyHeightMode for every transform. True when any moved.
    bool ApplyHeightModes(Level& level);

    // Editor only: whether the entity's Snap to Floor toggle is on
    // (Level::floorSnapOff), and whether it is held there - on, and its
    // Height Mode Free (any other Height Mode wins over the toggle).
    [[nodiscard]] bool FloorSnapOn(const Level& level, ID entityID);
    [[nodiscard]] bool FloorSnapApplies(const Level& level, const ComponentTransform& transform);

    // Editor only, once a frame after anything that moves entities: puts
    // every entity FloorSnapApplies to on its floor (as SnapToFloor). True
    // when any moved.
    bool ApplyEditorFloorSnaps(Level& level);

    void RebuildSectorIDLookup(Level& level);
    void RebuildWallIDLookup(Level& level);
    void RebuildLinedefIDLookup(Level& level);
    void RebuildLevelLookups(Level& level);

    Sector* GetSectorByID(Level& level, ID sectorID);
    const Sector* GetSectorByID(const Level& level, ID sectorID);

    Wall* GetWallByID(Level& level, ID wallID);
    const Wall* GetWallByID(const Level& level, ID wallID);

    void AssignWallsToSectors(Level& level);
    void AssignNeighborsToSectors(Level& level);

    // Fills every sector's `linedefs` with the linedefs that touch its floor
    // area: an end inside it, or the line crossing or lying on its edge.
    // Holes (nested sectors) are not part of the area.
    void AssignLinedefsToSectors(Level& level);
    void RebuildSectorRuntimeLinks(Level& level);

    void BuildPvs(Level& level);

    // Every sector the camera can see into from `cameraSectorIndex` (an index
    // into level.sectors, as ComponentTransform::sectorIndex stores), its own
    // sector included. Floods out through portal walls, shrinking a screen
    // rectangle at each one, so the result is conservative: a listed sector
    // can still be hidden, but a visible one is never left out. Openings use
    // the current floor and ceiling heights, so a closed door hides what is
    // behind it. A floor or ceiling whose color alpha is below 1 is
    // see-through and never closes an opening.
    //
    // viewProjection maps a world point to clip space as
    // viewProjection * (x, y, z, 1), i.e. projection * view. screenWidth and
    // screenHeight are the viewport in pixels; rectangles are kept in whole
    // pixels.
    //
    // `out` is cleared, then filled in level.sectors order. With an invalid
    // sector index or screen size nothing can be culled, so every sector is
    // listed. Needs RebuildSectorRuntimeLinks (sector.walls).
    void GetVisibleSectors(
        const Level& level,
        int cameraSectorIndex,
        const Matrix4& viewProjection,
        float screenWidth,
        float screenHeight,
        std::vector<const Sector*>& out
    );

    // Each sector's openings: the two-sided walls it shares with a neighbour.
    // Built from the walls' sector IDs, not Sector::walls, whose pointers go
    // stale while the editor edits walls.
    struct SectorPortals {
        struct Portal {
            int wall = -1;   // index in level.walls
            int sector = -1; // index of the sector on the other side
        };
        // Sector i's are portals[first[i]] up to portals[first[i + 1]].
        std::vector<int> first;
        std::vector<Portal> portals;
    };
    void BuildSectorPortals(const Level& level, SectorPortals& out);

    // One floor layer of one sector, both by index.
    struct FloorLayerRef {
        int sector = -1;
        int floor = -1;

        bool operator==(const FloorLayerRef&) const = default;
    };

    struct ReachCone {
        Vector3 direction;      // unit length
        float halfAngle = 0.0f; // radians
    };

    // Every floor layer light from `position` can get to: floods out from the
    // layer it is in, through open parts of portal walls nearer than `range`
    // and, with a cone, touching it. A closed door stops it. Which way light
    // travels in a sector isn't looked at (no shadows), so it is conservative.
    //
    // `tested` gets every sector looked at, the blocked ones too: nothing
    // outside it can change the answer, so those are the ones to watch.
    // Both lists are cleared first and stay empty outside every sector.
    void GetFloorsInReach(
        const Level& level,
        const SectorPortals& portals,
        int startSector,
        const Vector3& position,
        float range,
        const ReachCone* cone,
        std::vector<FloorLayerRef>& reached,
        std::vector<int>& tested
    );

    inline std::array<Vector3, 4> CalculateWallQuad3D(
        const Wall& wall,
        const float bottomHeight,
        const float topHeight
    ) {
        return std::array {
            Vector3 {wall.start.x, bottomHeight, wall.start.y},
            Vector3 {wall.end.x, bottomHeight,wall.end.y},
            Vector3 {wall.end.x, topHeight,wall.end.y},
            Vector3 {wall.start.x, topHeight,wall.start.y}
        };
    }

    inline bool PushWallQuad3D(Wall& wall, const float bottomHeight, const float topHeight, const float minWallHeight) {
        if (topHeight <= bottomHeight + minWallHeight) return false;
        if (wall.quad3DCount >= static_cast<int>(wall.quads3D.size())) return false;

        wall.quads3D[wall.quad3DCount++] = CalculateWallQuad3D(wall, bottomHeight, topHeight);
        wall.RebuildQuadAabbs();

        return true;
    }
}