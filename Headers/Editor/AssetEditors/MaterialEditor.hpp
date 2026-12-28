#ifndef TILKY_ENGINE_MATERIALEDITOR_HPP
#define TILKY_ENGINE_MATERIALEDITOR_HPP

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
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

    // The same for a picture: open files name them too, unsaved ones included.
    void RenameTextureReference(const std::string& oldReference, const std::string& newReference);

    // The material (in Assets) whose "Use Everywhere" was pressed since the last call, or empty.
    std::string TakeUseEverywhere() { return std::exchange(useEverywhere, {}); }

private:
    // An image scaled to PREVIEW_CELLS squared, RGBA8. Empty when it can't be read.
    struct PreviewPicture {
        std::string name;
        std::filesystem::file_time_type writeTime{};
        std::vector<unsigned char> pixels;
        int width = 0; // the file's
        int height = 0;

        bool Update(const std::string& newName); // true when it changed
    };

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

        // The preview with a light over it: its pictures at the preview's
        // size, and what it was last worked out for.
        PreviewPicture picture;
        PreviewPicture normalMap;
        PreviewPicture specularMap;
        PreviewPicture glowMap;
        PreviewPicture heightMap;
        MaterialAsset litAsset;
        float lightX = 0.3f; // 0..1 across the preview, follows the mouse; a height map is seen from there too
        float lightY = 0.25f;
        float litX = -1.0f;
        float litY = -1.0f;
        std::vector<std::uint32_t> lit; // PREVIEW_CELLS squared, ImGui's colours
    };

    void DrawDocumentWindow(Document& document);
    void DrawPreview(Document& document);
    static void DrawLitPicture(Document& document, float x, float y, float width, float height);
    void DrawFields(Document& document);
    void DrawClosePrompt(Document& document);
    bool Save(Document& document);

    [[nodiscard]] static std::string ReferenceOf(const Document& document);

    std::vector<std::unique_ptr<Document>> documents;
    int nextDocumentId = 1;
    std::string useEverywhere;
};

#endif //TILKY_ENGINE_MATERIALEDITOR_HPP
