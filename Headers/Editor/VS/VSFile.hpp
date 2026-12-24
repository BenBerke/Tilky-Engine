#ifndef TILKY_ENGINE_VSFILE_HPP
#define TILKY_ENGINE_VSFILE_HPP

#include <filesystem>
#include <string>
#include <string_view>

#include "Headers/Editor/VS/VS.hpp"
#include "Headers/Editor/VS/VSCompiler.hpp"

// A Visual Script on disk: a graph as JSON. To everything that uses scripts it
// is one, named like a .lua by its path from Assets without the extension
// ("Scripts/Door"). The Luau made from it is never written to the project; an
// exported game gets its bytecode, as it does for a .lua.
namespace VS {
    inline constexpr std::string_view kExtension = ".vscript";

    [[nodiscard]] bool IsVisualScript(const std::filesystem::path& path);

    // Where a script is: `pathWithoutExtension` + ".lua", or + ".vscript" if
    // only that exists. A .lua beside a Visual Script of the same name wins.
    [[nodiscard]] std::filesystem::path FindScriptFile(const std::filesystem::path& pathWithoutExtension);

    [[nodiscard]] bool LoadFile(const std::filesystem::path& path, Graph& graph);
    [[nodiscard]] bool SaveFile(const std::filesystem::path& path, const Graph& graph);

    // A new file's graph: Start and Update, with nothing in them.
    [[nodiscard]] Graph NewGraph();

    // The Tilky script in a .lua or .vscript, for LuaScriptCompiler. False with
    // `error` set (one problem a line) if it can't be read or its blocks don't
    // compile. A .vscript needs scripting initialized.
    [[nodiscard]] bool ReadScriptSource(const std::filesystem::path& path, std::string& source, std::string* error = nullptr);
}

#endif //TILKY_ENGINE_VSFILE_HPP
