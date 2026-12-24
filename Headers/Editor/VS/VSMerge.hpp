#ifndef TILKY_ENGINE_VSMERGE_HPP
#define TILKY_ENGINE_VSMERGE_HPP

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

#include "Headers/Editor/VS/VSBlocks.hpp"

// Makes one block with a dropdown out of engine blocks that do the same thing
// to something else: a sprite's eight textures, Play / Pause / Stop, a wall's
// top, bottom and middle colour.
//
// Found by name, by the word lists in VSMerge.cpp, so new bindings that follow
// them are merged too. Blocks only go together when they take the same number
// of values in the same way; the types may differ (ChoiceDef::types, gives).
namespace VS {
    // What a block that went into another one is now.
    struct MergedInto {
        std::string key;
        std::size_t slot = 0; // of the dropdown
        std::string choice;
    };

    // `merged`: by the old block's key, which graphs may have been saved with.
    [[nodiscard]] std::vector<BlockDef> MergeAlike(std::vector<BlockDef> defs, std::unordered_map<std::string, MergedInto>& merged);
}

#endif //TILKY_ENGINE_VSMERGE_HPP
