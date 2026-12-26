#ifndef TILKY_ENGINE_MODELANIMATIONEDITOR_HPP
#define TILKY_ENGINE_MODELANIMATIONEDITOR_HPP

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Headers/Editor/AssetBrowser/ModelPreview.hpp"
#include "Headers/Objects/ModelAnimationAsset.hpp"

struct ImTextureData;

// The .modelanim editor, opened by double-clicking one in the Asset Browser.
// Each open file gets its own window: the model playing the chosen clip, a
// timeline with the calls that clip makes, and the clip's settings. The
// movement itself is made in Blender or the like; it isn't changed here.
// Owned by AssetBrowser.
class ModelAnimationEditor {
public:
    ModelAnimationEditor() = default;
    ~ModelAnimationEditor();

    // Opens `absolutePath`, or focuses its window if it's already open.
    void Open(const std::filesystem::path& absolutePath);

    // Draws every open file's window. Call once per frame, outside any other
    // ImGui window.
    void Draw();

    // The Asset Browser moved or renamed a .modelanim: keep editing it there.
    void OnFileMoved(const std::filesystem::path& oldAbsolutePath, const std::filesystem::path& newAbsolutePath);

    // The same for a model: open files name it too, unsaved ones included.
    void RenameModelReference(const std::string& oldReference, const std::string& newReference);

private:
    struct Document {
        int id = 0; // keeps ImGui window IDs apart
        std::filesystem::path path;
        ModelAnimationAsset asset;

        std::string loadError; // non-empty: the file couldn't be read, nothing to edit
        std::string saveError;

        bool dirty = false;
        bool open = true;
        bool focusRequested = true;
        bool closePromptRequested = false;

        // The model, read again when its file changes.
        ModelPreview::Scene scene;
        std::string loadedModel;
        std::string modelError;
        bool modelLoading = false; // in the background
        std::filesystem::file_time_type modelTime{};
        double nextModelCheck = 0.0;

        std::string clip; // shown one, empty = none
        ModelClipClock clock;
        bool playing = false;
        int selectedCall = -1; // in the clip's calls
        int draggedCall = -1;

        ModelPreview::View view;
        ImTextureData* picture = nullptr; // ImGui frees it on the graphics card
        bool pictureStale = true;
        bool pictureSmooth = false;
    };

    void DrawDocumentWindow(Document& document);
    void UpdateModel(Document& document);
    [[nodiscard]] static bool PlaysInPlace(const Document& document);
    void ShowClip(Document& document, const std::string& clip);
    void DrawModelAndClip(Document& document);
    void DrawPreview(Document& document, float length);
    void DrawTimeline(Document& document, float length);
    void DrawCall(Document& document, float length);
    void DrawClipSettings(Document& document);
    void DrawLostClips(Document& document);
    void DrawClosePrompt(Document& document);
    void UpdatePicture(Document& document);
    bool Save(Document& document);

    [[nodiscard]] static std::string ReferenceOf(const Document& document);

    std::vector<std::unique_ptr<Document>> documents;
    std::vector<ImTextureData*> closedPictures; // waiting for the graphics card
    int nextDocumentId = 1;
};

#endif //TILKY_ENGINE_MODELANIMATIONEDITOR_HPP
