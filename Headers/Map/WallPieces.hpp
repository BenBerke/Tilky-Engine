#ifndef TILKY_ENGINE_WALLPIECES_HPP
#define TILKY_ENGINE_WALLPIECES_HPP

#include <unordered_map>
#include <vector>

#include "Headers/Objects/Sector.hpp"
#include "Headers/Objects/Wall.hpp"

struct Level;

// Splits walls into the visible pieces between floor and ceiling planes
// and decides which texture (Top/Bottom) each piece shows and where that
// texture is anchored. The renderer draws these pieces; the runtime editor
// uses them to tell which texture a click landed on.
namespace WallPieces {
    // Axis aligned bounds of a sector's triangulated area, in map XY.
    // This must match Sector.bounds in Rendering.vs.glsl exactly -
    // the shader derives slope offsets from the same rectangle, so any
    // difference here shows up as a seam between a sloped flat and the
    // wall that is supposed to close it.
    struct SectorBounds {
        float minX = 0.0f;
        float minY = 0.0f;
        float maxX = 0.0f;
        float maxY = 0.0f;
        bool valid = false;
    };

    // Walls are visited once per side, so most sectors get looked up
    // several times per rebuild. Bounds are pure triangle data, so
    // computing them once per sector is enough. Only valid while the
    // level's sectors don't move in memory.
    class SectorBoundsCache {
    public:
        const SectorBounds& Get(const Sector* sector);

    private:
        std::unordered_map<const Sector*, SectorBounds> cache;
        SectorBounds emptyBounds;
    };

    // What SectorBoundsCache stores, computed directly.
    SectorBounds ComputeSectorBounds(const Sector& sector);

    // Height of a floor or ceiling at map point `point`, slope included.
    float GetSurfaceHeight(const SectorSurface& surface, const SectorBounds& bounds, const Vector2& point);

    struct WallPiece {
        // The part of the wall the piece covers, as fractions from the wall's
        // start to its end. A wall is cut where a sloped floor or ceiling
        // crosses another one, so a piece can cover only part of it.
        float startT = 0.0f;
        float endT = 1.0f;

        [[nodiscard]] Vector2 Start(const Wall& wall) const { return wall.start + (wall.end - wall.start) * startT; }
        [[nodiscard]] Vector2 End(const Wall& wall) const { return wall.start + (wall.end - wall.start) * endT; }

        // Heights at the piece's start and end points.
        float bottomStart = 0.0f;
        float bottomEnd = 0.0f;
        float topStart = 0.0f;
        float topEnd = 0.0f;

        // True when the piece is seen from the front sector.
        bool frontFacing = true;

        // The sector the piece is seen from - the one whose open space it
        // faces, so a step under a higher floor faces the lower sector. Its
        // light is what lights the piece. Null for a wall outside every
        // sector. Points into level.sectors, so only valid until they move.
        const Sector* facingSector = nullptr;

        WallSurfaceSlot slot = WallSurfaceSlot::Top;

        // World height where the texture's V = 0 sits, already resolved
        // from the surface's anchor setting.
        float anchorHeight = 0.0f;
    };

    // Appends the visible pieces of `wall` to `pieces`.
    // Shaders/Rendering/WallBuild.cs.glsl is this function's GLSL twin, which
    // the renderer runs every frame: change both together.
    void Build(const Level& level, const Wall& wall, SectorBoundsCache& boundsCache, std::vector<WallPiece>& pieces);

    // Build()'s pieces of `wall`, kept between calls. They're rebuilt only
    // when something they come from changed: the wall's ends, sectors,
    // middle texture or anchors, or its sectors' floors (heights, slopes,
    // count) or place in memory. Checked on every call, so no edit path
    // has to report changes. For walls of `level.walls` (anything else is
    // built each time). The cache is the main thread's (the first to call);
    // other threads get pieces built each time, in a vector of their own.
    // The reference stays valid until the calling thread's next call for
    // another level or after the level's wall count changed.
    const std::vector<WallPiece>& CachedPieces(const Level& level, const Wall& wall);

    // Brings every wall's cached pieces up to date, on the thread pool.
    void RefreshPieceCache(const Level& level);

    // The texture slot showing at `height` on the wall, at map point `point`
    // (projected onto the wall). Top when no piece covers that height.
    WallSurfaceSlot SlotAtHeight(const Level& level, const Wall& wall, const Vector2& point, float height);

    // A wall texture's U starts at the end on the viewer's left, like Doom's
    // sidedefs: the wall's start seen from its back side (the side its
    // normal points to), its end seen from the front. Rendering.vs.glsl
    // picks the side from the camera; on the CPU it comes from the pieces.
    // True when the slot's texture is seen from the front: every piece
    // showing it faces the front sector. A Middle texture is seen from both
    // sides; tools treat it as seen from the back.
    bool SeenFromFront(const Level& level, const Wall& wall, WallSurfaceSlot slot);

    // The distance U is measured over at `along` map units from the wall's
    // start: `along` from the back, the rest of the wall from the front.
    [[nodiscard]] inline float UDistance(const float wallLength, const float along, const bool seenFromFront) {
        return seenFromFront ? wallLength - along : along;
    }
}

#endif //TILKY_ENGINE_WALLPIECES_HPP
