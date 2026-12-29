#ifndef TILKY_ENGINE_PREFABEDITOR_HPP
#define TILKY_ENGINE_PREFABEDITOR_HPP

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Objects/Level.hpp"

// The .prefab editor, opened by double-clicking a prefab in the Asset
// Browser. Each open prefab gets its own window: a list of its entities (the
// top one and everything under it) beside the normal entity inspector of the
// one selected there. Saving (Ctrl+S or the Save button) writes the file and
// updates every instance in the open level and the other open prefabs. Owned
// by AssetBrowser, like FlipbookEditor.
class PrefabEditor {
public:
    PrefabEditor();
    PrefabEditor(const PrefabEditor&) = delete;
    PrefabEditor& operator=(const PrefabEditor&) = delete;

    // Opens `absolutePath`, or focuses its window if it's already open.
    void Open(const std::filesystem::path& absolutePath);

    // Draws every open prefab's windows. Call once per frame, outside any
    // other ImGui window.
    void Draw();

    // The Asset Browser moved or renamed a .prefab: keep editing it at its new path.
    void OnFileMoved(const std::filesystem::path& oldAbsolutePath, const std::filesystem::path& newAbsolutePath);

    // The .prefab files are getting the same change: open ones follow, and
    // one without unsaved edits stays that way.
    void EditOpenPrefabs(const std::function<void(Level&)>& edit);

private:
    // Picked in the list, done once it's drawn.
    struct ListAction {
        enum class Kind { None, AddChild, AddPrefab, Move, Duplicate, Delete };
        Kind kind = Kind::None;
        ID entityID = INVALID_ID;
        ID parentID = INVALID_ID;
        std::string prefab;
    };

    struct Document {
        int id = 0; // keeps ImGui window IDs apart
        std::filesystem::path path;
        Level prefab;
        nlohmann::json saved; // the prefab as last loaded/saved, for the unsaved marker

        std::string loadError; // non-empty: the file couldn't be read, nothing to edit
        std::string saveError;

        bool open = true;
        bool focusRequested = true;
        bool closePromptRequested = false;
        bool saveRequested = false;

        ImGuiDrawFunctions::EntityInspectorState inspector;

        ID selected = INVALID_ID; // what the inspector shows; the top entity when it's gone
        ListAction listAction;

        ID renaming = INVALID_ID;
        std::string renameText;
        bool renameActive = false;

        bool cleanBeforeSync = false; // see OpenLevels
    };

    void DrawDocument(Document& document);
    void DrawToolbar(Document& document);
    static void DrawInspector(Document& document);
    static void BeginRename(Document& document, ID entityID);
    static void DrawEntityList(Document& document);
    static void DrawEntityRow(Document& document, ID entityID);
    static void RunListAction(Document& document);
    void DrawClosePrompt(Document& document);
    bool Save(Document& document);

    // For Prefab::Replace: the levels open in the editor, and what follows
    // once their instances are up to date.
    std::vector<Level*> OpenLevels();
    void OnInstancesSynced(const std::string& reference);

    [[nodiscard]] static bool IsDirty(const Document& document);
    [[nodiscard]] static std::string ReferenceOf(const Document& document);

    std::vector<std::unique_ptr<Document>> documents;
    int nextDocumentId = 1;
};

#endif //TILKY_ENGINE_PREFABEDITOR_HPP
