#ifndef TILKY_ENGINE_MATERIALEDITOR_HPP
#define TILKY_ENGINE_MATERIALEDITOR_HPP

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Headers/Objects/MaterialAsset.hpp"

// The .mat editor, opened by double-clicking one in the Asset Browser. Each
// open file gets its own window. A change shows at once on everything that
// uses the material; closing without saving puts it back.
// Owned by AssetBrowser.
class MaterialEditor {
public:
    // Opens `absolutePath`, or focuses its window if it's already open.
    void Open(const std::filesystem::path& absolutePath);

    // Draws every open file's window. Call once per frame, outside any other
    // ImGui window.
    void Draw();

    // The Asset Browser moved or renamed a .mat: keep editing it there.
    void OnFileMoved(const std::filesystem::path& oldAbsolutePath, const std::filesystem::path& newAbsolutePath);

    // The same for a picture: open files name it too, unsaved ones included.
    void RenameTextureReference(const std::string& oldReference, const std::string& newReference);

private:
    struct Document {
        int id = 0; // keeps ImGui window IDs apart
        std::filesystem::path path;
        MaterialAsset asset;

        std::string loadError; // non-empty: the file couldn't be read, nothing to edit
        std::string saveError;

        bool dirty = false;
        bool open = true;
        bool focusRequested = true;
        bool closePromptRequested = false;
    };

    void DrawDocumentWindow(Document& document);
    void DrawPreview(const Document& document);
    void DrawFields(Document& document);
    void DrawClosePrompt(Document& document);
    bool Save(Document& document);

    [[nodiscard]] static std::string ReferenceOf(const Document& document);

    std::vector<std::unique_ptr<Document>> documents;
    int nextDocumentId = 1;
};

#endif //TILKY_ENGINE_MATERIALEDITOR_HPP
