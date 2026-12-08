//
// A Doom-style blockmap, see Blockmap.hpp.
//

#include "Headers/Runtime/Blockmap.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

void Blockmap::Reset(float minX, float minZ, float maxX, float maxZ) {
    if (!std::isfinite(minX) || !std::isfinite(minZ) || !std::isfinite(maxX) || !std::isfinite(maxZ) || maxX < minX || maxZ < minZ) {
        minX = minZ = 0.0f;
        maxX = maxZ = DEFAULT_CELL_SIZE;
    }

    const float extent = std::max(maxX - minX, maxZ - minZ);

    cellSize = DEFAULT_CELL_SIZE;
    cellSize = std::max(cellSize, extent / static_cast<float>(MAX_CELLS_PER_SIDE));
    if (extent < cellSize * static_cast<float>(MIN_CELLS_PER_SIDE))
        cellSize = std::max(extent / static_cast<float>(MIN_CELLS_PER_SIDE), 1.0e-3f);

    originX = minX;
    originZ = minZ;
    columns = std::clamp(static_cast<int>((maxX - minX) / cellSize) + 1, 1, MAX_CELLS_PER_SIDE);
    rows = std::clamp(static_cast<int>((maxZ - minZ) / cellSize) + 1, 1, MAX_CELLS_PER_SIDE);

    cells.assign(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows), {});
}

void Blockmap::Clear() {
    for (std::vector<std::uint32_t>& cell : cells) cell.clear();
}

int Blockmap::Column(const float x) const {
    const float cell = (x - originX) / cellSize;

    // NaN fails both tests and lands in the first column.
    if (!(cell >= 0.0f)) return 0;
    if (cell >= static_cast<float>(columns - 1)) return columns - 1;
    return static_cast<int>(cell);
}

int Blockmap::Row(const float z) const {
    const float cell = (z - originZ) / cellSize;

    if (!(cell >= 0.0f)) return 0;
    if (cell >= static_cast<float>(rows - 1)) return rows - 1;
    return static_cast<int>(cell);
}

Blockmap::CellRange Blockmap::CellsUnder(const float minX, const float minZ, const float maxX, const float maxZ) const {
    CellRange range{Column(minX), Column(maxX), Row(minZ), Row(maxZ)};

    // A box given back to front (or with NaN in it) still covers its cells.
    if (range.lastColumn < range.firstColumn) std::swap(range.firstColumn, range.lastColumn);
    if (range.lastRow < range.firstRow) std::swap(range.firstRow, range.lastRow);

    return range;
}

void Blockmap::Insert(const std::uint32_t item, const float minX, const float minZ, const float maxX, const float maxZ) {
    if (cells.empty()) return;

    if (item >= handedBack.size()) handedBack.resize(static_cast<std::size_t>(item) + 1, 0);

    const CellRange range = CellsUnder(minX, minZ, maxX, maxZ);

    for (int row = range.firstRow; row <= range.lastRow; ++row)
        for (int column = range.firstColumn; column <= range.lastColumn; ++column)
            cells[static_cast<std::size_t>(row) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(column)].push_back(item);
}

void Blockmap::Query(const float minX, const float minZ, const float maxX, const float maxZ, std::vector<std::uint32_t>& out) {
    if (cells.empty()) return;

    // Wrapped around: an old number could still be in the table.
    if (++queryNumber == 0) {
        std::ranges::fill(handedBack, 0);
        queryNumber = 1;
    }

    const CellRange range = CellsUnder(minX, minZ, maxX, maxZ);

    for (int row = range.firstRow; row <= range.lastRow; ++row) {
        for (int column = range.firstColumn; column <= range.lastColumn; ++column) {
            const std::vector<std::uint32_t>& cell =
                cells[static_cast<std::size_t>(row) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(column)];

            for (const std::uint32_t item : cell) {
                if (handedBack[item] == queryNumber) continue;

                handedBack[item] = queryNumber;
                out.push_back(item);
            }
        }
    }
}
