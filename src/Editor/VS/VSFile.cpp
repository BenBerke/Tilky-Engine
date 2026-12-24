#include "Headers/Editor/VS/VSFile.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>

#include <nlohmann/json.hpp>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/Local/Local.hpp"

namespace fs = std::filesystem;

namespace VS {
bool IsVisualScript(const fs::path& path) {
    std::string extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == kExtension;
}

fs::path FindScriptFile(const fs::path& pathWithoutExtension) {
    fs::path lua = pathWithoutExtension;
    lua += ".lua";
    if (AssetFS::Exists(lua)) return lua;

    fs::path visual = pathWithoutExtension;
    visual += kExtension;
    return AssetFS::Exists(visual) ? visual : lua;
}

bool LoadFile(const fs::path& path, Graph& graph) {
    std::string text;
    if (!AssetFS::ReadFile(path, text)) return false;
    return FromJson(nlohmann::json::parse(text, nullptr, false), graph);
}

bool SaveFile(const fs::path& path, const Graph& graph) {
    std::string text;
    try { text = ToJson(graph).dump(1, '\t'); }
    catch (const nlohmann::json::exception&) { return false; } // text that isn't UTF-8

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text << '\n';
    file.flush();
    return file.good();
}

Graph NewGraph() {
    Graph graph;
    graph.CreateBlock("event.Start", {40.0f, 40.0f});
    graph.CreateBlock("event.Update", {520.0f, 40.0f});
    return graph;
}

bool ReadScriptSource(const fs::path& path, std::string& source, std::string* error) {
    const auto fail = [error](const std::string& message) {
        if (error) *error += (error->empty() ? "" : "\n") + message;
        return false;
    };

    if (!IsVisualScript(path)) return AssetFS::ReadFile(path, source) || fail(Localisation::Get("editor.vs.error.open_file"));

    Graph graph;
    if (!LoadFile(path, graph)) return fail(Localisation::Get("editor.vs.error.open_file"));

    CompileResult compiled = Compile(graph);
    source = std::move(compiled.source);
    for (const Problem& problem : compiled.problems) (void)fail(problem.message);
    return compiled.Succeeded();
}
}
