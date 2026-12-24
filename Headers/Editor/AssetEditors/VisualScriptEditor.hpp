#ifndef TILKY_ENGINE_VISUALSCRIPTEDITOR_HPP
#define TILKY_ENGINE_VISUALSCRIPTEDITOR_HPP

#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "imgui.h"

#include "Headers/Editor/CodeEditor/ScriptTypeCheck.hpp"
#include "Headers/Editor/VS/VS.hpp"
#include "Headers/Editor/VS/VSBlocks.hpp"
#include "Headers/Editor/VS/VSCompiler.hpp"

// The Visual Script (.vscript) editor, opened by double-clicking one in the
// Asset Browser. Every open file has a window of its own that docks beside the
// others: a palette of blocks and variables, the canvas they are put together
// on, and what's wrong with them. Owned by AssetBrowser.
class VisualScriptEditor {
public:
    // Opens `absolutePath`, or focuses its window if it's already open.
    void Open(const std::filesystem::path& absolutePath, bool dockBesideLast = true);

    // Draws every open window. Call once per frame, outside any other ImGui window.
    void Draw();

    // The Asset Browser moved or renamed the file: keep editing it at its new path.
    void OnFileMoved(const std::filesystem::path& oldAbsolutePath, const std::filesystem::path& newAbsolutePath);

    [[nodiscard]] std::vector<std::filesystem::path> OpenFiles() const;

    // True once after files were opened, closed or moved.
    [[nodiscard]] bool TakeOpenFilesChanged();

private:
    // What the left mouse button is doing on the canvas.
    enum class Action { None, Pressed, Pan, Blocks, Value };

    // A part of a block's row, relative to the block, in pixels.
    struct Item {
        enum class Kind { Text, Slot, Value, AddInput };
        Kind kind = Kind::Text;
        std::string text;
        std::size_t index = 0; // Slot: the input. Value: BlockDef::values
        VS::BlockId child = VS::INVALID_ID;
        ImVec2 pos, size;
    };

    struct BodyBox {
        std::string label; // on the bar above it; the first body has none
        float labelY = 0.0f, y = 0.0f, height = 0.0f;
    };

    struct BlockBox {
        std::vector<Item> items;
        std::vector<BodyBox> bodies;
        ImVec2 size;
        float headHeight = 0.0f;
    };

    // What is under the mouse, front to back = last to first.
    struct Hit {
        enum class Kind { Block, Slot, Value, AddInput };
        Kind kind = Kind::Block;
        VS::BlockId block = VS::INVALID_ID;
        std::size_t index = 0;
        ImVec2 min, max;
    };

    // Where a statement could go.
    struct Gap {
        VS::Place place;
        ImVec2 pos;
        float width = 0.0f;
    };

    struct Document {
        int id = 0; // keeps ImGui window IDs apart
        std::filesystem::path path;
        VS::Graph graph;

        bool loadFailed = false;
        std::string saveError;
        bool open = true;
        bool focusRequested = true;
        bool dockBesideLast = false;
        bool closePromptRequested = false;
        ImGuiID dockId = 0;

        // Changes become one undo step when the user lets go: `touched` is set
        // by anything that edits the graph, CommitChange() looks at it.
        bool touched = false;
        VS::Graph committed;
        std::string committedText, savedText; // the graph as saved to a file
        std::vector<VS::Graph> undo, redo;

        VS::CompileResult compiled;
        std::vector<ScriptTypeCheck::Problem> typeProblems; // lines of compiled.source
        std::future<std::vector<ScriptTypeCheck::Problem>> typeCheck;
        bool typeCheckStale = false; // edited since the running check started
        double typeCheckDue = -1.0;

        // View
        ImVec2 pan = {0.0f, 0.0f};
        float zoom = 1.0f;
        float paletteWidth = 270.0f;
        float codeWidth = 0.0f; // 0: not resized yet
        bool showCode = false;
        VS::BlockId selected = VS::INVALID_ID;
        VS::BlockId centerOn = VS::INVALID_ID;
        std::string paletteSearch;
        ImVec2 paletteMin, paletteMax, canvasMin, canvasMax;

        // Mouse
        Action action = Action::None;
        ImVec2 pressPos;
        std::optional<Hit> pressed;
        VS::BlockId dragged = VS::INVALID_ID;
        ImVec2 grab; // from the dragged block's corner to the mouse
        VS::Input draggedValue;
        std::string draggedText;
        bool rightMoved = false;

        // Popups
        VS::BlockId slotBlock = VS::INVALID_ID;
        std::size_t slotIndex = 0;
        bool openSlotPopup = false;
        bool focusLiteral = false; // its text field was just added
        bool openParameterPopup = false; // slotIndex: Block::parameters
        std::vector<std::pair<VS::BlockId, std::size_t>> renaming; // the inputs that follow the name being typed
        bool openBlockMenu = false;
        bool openAddMenu = false;
        ImVec2 addPosition; // on the canvas
        std::string addSearch;

        // Rebuilt every frame
        std::unordered_map<VS::BlockId, BlockBox> boxes;
        std::vector<Hit> hits;
        std::vector<Gap> gaps;
    };

    void DrawDocumentWindow(Document& document);
    void DrawToolbar(Document& document);
    void DrawPalette(Document& document);
    void DrawVariables(Document& document);
    void DrawCanvas(Document& document, ImVec2 size);
    void DrawCode(Document& document, ImVec2 size);
    void DrawProblems(Document& document, float height);
    void DrawSlotPopup(Document& document);
    void DrawParameterPopup(Document& document);
    void DrawBlockMenu(Document& document);
    void DrawAddMenu(Document& document);
    void DrawClosePrompt(Document& document);

    void HandleMouse(Document& document, bool hovered, bool leftClicked);
    void HandleKeys(Document& document);
    void StartBlockDrag(Document& document, VS::BlockId id, ImVec2 grab);
    // A block clicked in the lists, or pulled out of them.
    void TakeBlock(Document& document, const std::string& paletteKey, bool pulled);
    void StartNewBlock(Document& document, const std::string& def);
    void DropBlocks(Document& document);
    void DropValue(Document& document);

    const BlockBox& Measure(Document& document, VS::BlockId id);
    float ChainHeight(Document& document, VS::BlockId first, float& width);
    void DrawBlock(Document& document, ImDrawList* drawList, VS::BlockId id, ImVec2 pos, bool inSlot, bool live);
    void DrawChain(Document& document, ImDrawList* drawList, VS::BlockId first, ImVec2 pos, bool live);

    [[nodiscard]] static const Hit* HitAt(const Document& document, ImVec2 mouse, bool slotsOnly);
    [[nodiscard]] static std::optional<VS::Place> DropPlace(const Document& document, ImVec2* linePos = nullptr, float* lineWidth = nullptr, const Hit** slot = nullptr);

    static void Recompile(Document& document);
    static void CommitChange(Document& document);
    static void Restore(Document& document, std::vector<VS::Graph>& from, std::vector<VS::Graph>& to);
    static void UpdateTypeCheck(Document& document);
    bool Save(Document& document);

    std::vector<std::unique_ptr<Document>> documents;
    Document* lastFocused = nullptr;
    int nextDocumentId = 1;
    bool openFilesChanged = false;
};

#endif //TILKY_ENGINE_VISUALSCRIPTEDITOR_HPP
