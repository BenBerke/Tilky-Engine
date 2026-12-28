#ifndef TILKY_ENGINE_MATERIALREPLACE_HPP
#define TILKY_ENGINE_MATERIALREPLACE_HPP

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "Headers/Editor/AssetBrowser/AssetReferences.hpp"

class PrefabEditor;
class FlipbookEditor;

// Shows a material everywhere its picture is used, or the picture again
// everywhere the material is: levels, prefabs, sector presets, UI layouts,
// flipbooks and the default assets. Scripts are only listed.
namespace MaterialReplace {
    struct Uses {
        struct File {
            std::filesystem::path path; // absolute
            std::string reference;      // in Assets
            int count = 0;
        };
        int openLevel = 0; // in the open level as it is now, saved or not
        std::vector<File> files; // the open level's not included
        bool defaults = false;   // Project Settings > Default Assets names it
        std::vector<AssetReferences::ScriptLine> scripts;
        std::vector<std::string> problems; // files that couldn't be read or written

        [[nodiscard]] int Total() const;
        [[nodiscard]] bool Empty() const { return Total() == 0 && !defaults; }
    };

    // Everything that shows the texture called `reference`.
    Uses Find(const std::string& reference);

    // Shows `to` there instead. The open level gets an undo step and stays
    // unsaved, as does a UI layout with unsaved edits; other files are written.
    // Returns what was changed, and the script lines still to change by hand.
    Uses Replace(const std::string& from, const std::string& to, PrefabEditor& prefabEditor, FlipbookEditor& flipbookEditor);
}

// The window that lists the uses, asks, and says what was done.
class MaterialReplacePopup {
public:
    // `backToPicture`: from the material to its picture instead.
    void Open(const std::string& material, bool backToPicture);

    // Call once per frame, outside any other window. Returns the script to
    // open when one in the list was clicked.
    std::optional<std::filesystem::path> Draw(PrefabEditor& prefabEditor, FlipbookEditor& flipbookEditor);

private:
    std::string from;
    std::string to;
    MaterialReplace::Uses uses;
    bool openRequested = false;
    bool done = false;
};

#endif //TILKY_ENGINE_MATERIALREPLACE_HPP
