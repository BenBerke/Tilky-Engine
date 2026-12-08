//
// A Doom-style blockmap: the map seen from above, cut into square cells,
// each listing the items whose boxes touch it.
//

#ifndef TILKY_ENGINE_BLOCKMAP_HPP
#define TILKY_ENGINE_BLOCKMAP_HPP

#include <cstdint>
#include <vector>

// Finding what is near a point by sector (the sector and its neighbours)
// hands back whole rooms: in a big Doom room that is a hundred walls for a
// monster touching two. A blockmap hands back what is in the cells under a
// box, so the count follows distance, not how the map was split into
// sectors.
//
// Items are plain numbers (wall indices, entity IDs). One that touches
// several cells is listed in each, and Query still hands it back once.
class Blockmap {
public:
    // Cells this wide in world units, Doom's own size: a few Doom monsters
    // across. Larger on a map so big that the grid would get past
    // MAX_CELLS_PER_SIDE, smaller on one narrower than MIN_CELLS_PER_SIDE
    // of them (a test room, or a project in smaller units).
    static constexpr float DEFAULT_CELL_SIZE = 128.0f;
    static constexpr int MAX_CELLS_PER_SIDE = 512;
    static constexpr int MIN_CELLS_PER_SIDE = 8;

    // A grid over minX..maxX, minZ..maxZ, with no items. Anything outside
    // it is filed under the nearest edge cell, so nothing is ever lost.
    void Reset(float minX, float minZ, float maxX, float maxZ);

    // Drops every item, keeping the grid (and the memory).
    void Clear();

    // Files the item under every cell the box touches.
    void Insert(std::uint32_t item, float minX, float minZ, float maxX, float maxZ);

    // Appends every item filed under a cell the box touches, once each and
    // in no particular order, to `out`.
    void Query(float minX, float minZ, float maxX, float maxZ, std::vector<std::uint32_t>& out);

    [[nodiscard]] bool IsReset() const { return !cells.empty(); }
    [[nodiscard]] float CellSize() const { return cellSize; }

private:
    struct CellRange {
        int firstColumn, lastColumn, firstRow, lastRow;
    };

    [[nodiscard]] CellRange CellsUnder(float minX, float minZ, float maxX, float maxZ) const;
    [[nodiscard]] int Column(float x) const;
    [[nodiscard]] int Row(float z) const;

    float originX = 0.0f;
    float originZ = 0.0f;
    float cellSize = DEFAULT_CELL_SIZE;
    int columns = 0;
    int rows = 0;

    std::vector<std::vector<std::uint32_t>> cells;

    // Per item: the query that last handed it back, so one listed in
    // several cells comes back once without sorting.
    std::vector<std::uint32_t> handedBack;
    std::uint32_t queryNumber = 0;
};

#endif //TILKY_ENGINE_BLOCKMAP_HPP
