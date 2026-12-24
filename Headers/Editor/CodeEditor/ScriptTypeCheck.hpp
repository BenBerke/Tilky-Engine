#ifndef TILKY_ENGINE_SCRIPTTYPECHECK_HPP
#define TILKY_ENGINE_SCRIPTTYPECHECK_HPP

#include <string>
#include <vector>

#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"

// Luau's type checker for the script editor. It knows the engine's API from
// LuaBindingMetadata, so a new binding is known here as soon as it is
// documented there.
//
// How much it reports is the script's choice, Luau's own way, with a comment
// on the first line:
//     (nothing)     -- only what would go wrong whenever the line runs
//     --!strict     -- every type that doesn't fit
//     --!nocheck    -- nothing
namespace ScriptTypeCheck {
    struct Problem {
        int line = 0; // 1-based
        std::string message;
    };

    // `script` has to have compiled without errors. `classNames`: the classes
    // of every script, which any script can use by name.
    // Needs scripting initialized (the API is registered then).
    [[nodiscard]] std::vector<Problem> Check(const LuaScriptCompiler::Result& script, const std::vector<std::string>& classNames = {});

    // The engine's API as Luau type definitions (a .d.luau file).
    [[nodiscard]] std::string EngineDefinitions();
}

#endif //TILKY_ENGINE_SCRIPTTYPECHECK_HPP
