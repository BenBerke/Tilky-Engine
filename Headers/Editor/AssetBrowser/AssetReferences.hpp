#ifndef TILKY_ENGINE_ASSETREFERENCES_HPP
#define TILKY_ENGINE_ASSETREFERENCES_HPP

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

class PrefabEditor;
enum class AssetKind; // AssetBrowser.hpp

// Finds and changes the names of assets in everything a project saves.
namespace AssetReferences {
    struct Rename {
        std::string from;
        std::string to;
        AssetKind kind{}; // Other: a level, by its name
    };

    // Old names to look up, all at once.
    using Names = std::unordered_map<std::string, const Rename*>;

    struct ScriptLine {
        std::filesystem::path path; // absolute
        std::string reference;      // in Assets
        int line = 0;               // 0 for a visual script
    };

    // Every text in `node` that is exactly one of the names; with `write` it
    // becomes the new one. `editorPart`: the canvas picture of a level too.
    int Walk(nlohmann::json& node, const Names& names, bool write, bool editorPart);

    // The same for a whole file (all of the project's own kinds are BSON).
    // `needles`: only a file holding one of these bytes is read properly.
    int WalkFile(const std::filesystem::path& file, const Names& names, const std::vector<std::string>& needles,
                 bool write, bool editorPart, std::string& error);

    // Whether a file with this lower case extension can name assets by path.
    // Not UI layouts: those are kept loaded by UILayouts.
    bool NamesAssets(const std::string& lowerExtension);
    std::string LowerExtension(const std::filesystem::path& file);

    // The loaded copy of a changed file is dropped, so it's read again.
    void ForgetLoaded(const std::filesystem::path& file, const std::string& reference);

    // Lines of code, not comments, that hold one of the needles and one of `names`.
    void FindInScript(const std::filesystem::path& file, const std::string& reference, const std::vector<std::string>& names,
                      const std::vector<std::string>& needles, std::vector<ScriptLine>& found);

    struct Report {
        std::vector<ScriptLine> scripts;   // still name the old path
        std::vector<std::string> problems; // files that couldn't be read or written
    };

    // Files were moved or renamed: everything in the project that names them
    // follows. Unsaved edits, in the open level, a UI layout or a prefab
    // window, stay unsaved, but the file on disk gets the new names too.
    Report RenameInProject(const std::vector<Rename>& renames, PrefabEditor& prefabEditor);
}

#endif //TILKY_ENGINE_ASSETREFERENCES_HPP
