#ifndef TILKY_ENGINE_VSCOMPILER_HPP
#define TILKY_ENGINE_VSCOMPILER_HPP

#include <string>
#include <vector>

#include "Headers/Editor/VS/VS.hpp"

namespace VS {
    struct Problem {
        BlockId block = INVALID_ID; // INVALID_ID: a variable's problem
        int slot = -1;              // -1: the whole block
        std::string message;        // localised
    };

    struct CompileResult {
        // A Tilky script, for LuaScriptCompiler like one written by hand.
        std::string source;
        // The block each line came from (lineBlocks[0] = line 1), or
        // INVALID_ID: finds the block a script error's line is about.
        std::vector<BlockId> lineBlocks;
        std::vector<Problem> problems;

        [[nodiscard]] bool Succeeded() const { return problems.empty(); }
    };

    // Blocks that aren't under an event are left out: the user is still
    // putting them together. Needs scripting initialized, see AllBlockDefs().
    [[nodiscard]] CompileResult Compile(const Graph& graph);
}

#endif //TILKY_ENGINE_VSCOMPILER_HPP
