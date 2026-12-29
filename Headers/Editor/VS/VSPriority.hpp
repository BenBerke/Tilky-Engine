#ifndef TILKY_ENGINE_VSPRIORITY_HPP
#define TILKY_ENGINE_VSPRIORITY_HPP

#include "Headers/Editor/VS/VSBlocks.hpp"

// Which blocks people reach for most, so lists can start with them: showing a
// message comes before the colour of its outline. The table is in
// VSPriority.cpp. What isn't in it is in the middle, so a new binding needs
// nothing there.
namespace VS {
    // Higher comes first. A merged block (VSMerge.hpp) has that of its most used entry.
    [[nodiscard]] int PriorityOf(const BlockDef& def);
}

#endif //TILKY_ENGINE_VSPRIORITY_HPP
