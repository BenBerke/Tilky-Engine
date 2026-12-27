#pragma once

#include <algorithm>
#include <filesystem>
#include <future>
#include <functional>
#include <imgui.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <TextEditor.h>

#include "Headers/Editor/CodeEditor/ScriptIntellisense.hpp"
#include "Headers/Editor/CodeEditor/ScriptTypeCheck.hpp"

#include "Headers/Editor/AssetEditors/FlipbookEditor.hpp"
#include "Headers/Editor/AssetEditors/MaterialEditor.hpp"
#include "Headers/Editor/AssetEditors/ModelAnimationEditor.hpp"
#include "Headers/Editor/AssetEditors/VisualScriptEditor.hpp"
#include "Headers/Editor/AssetEditors/PrefabEditor.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptCompiler.hpp"

// What an asset is FOR, driving how it's referenced, thumbnailed, and
// which drag-and-drop payload type it uses.
// Every kind can live in any folder under Assets.
//  - Texture: referenced WITH extension, relative to Assets, e.g.
//    "Textures/brick01.png" or "ui/icon.png".
//  - Sound: referenced WITHOUT extension, relative to Assets, e.g.
//    "Sounds/ui/click", extension implied.
//  - Script: referenced WITHOUT extension, relative to Assets, e.g.
//    "Scripts/Player" or "Enemies/Grunt", extension implied.
//  - Model: referenced like a texture, relative to Assets WITH extension,
//    e.g. "Models/crate.glb". Extensions come from
//    ModelLoader::SupportedExtensions().
//  - Flipbook: a sprite animation (.fpk), referenced like a texture,
//    relative to Assets WITH extension, e.g. "Animations/walk.fpk".
//  - Font: a .ttf/.otf for UI Text, referenced like a texture, relative
//    to Assets WITH extension, e.g. "Fonts/title.ttf".
//  - Prefab: one saved entity (.prefab), referenced like a texture,
//    relative to Assets WITH extension, e.g. "Prefabs/Goblin.prefab".
//
// This is a different axis to AssetEntryType below: AssetKind is about
// what a field widget should do with the asset (drag-drop payload type,
// reference-string format); AssetEntryType is about which AssetEntry
// subclass - and therefore which browser behavior - an entry gets. A
// level file has its own AssetEntryType but is not a field-reference kind
// at all, so it simply has no AssetKind of its own (defaults to Other).

enum class AssetKind {
    Folder,
    Texture,
    Sound,
    Script,
    Model,
    Flipbook,
    ModelAnimation, // a model's clip settings (.modelanim), referenced like a Flipbook
    Font,
    Prefab,
    UILayout, // a .uilayout: opens in the UI editor; levels name it by ID, not path
    SectorPreset, // a .sectorpreset: dropped on a sector to apply it
    SoundBank, // .sf2 / .sf3 SoundFont or .op2 GENMIDI: instruments for the project's MIDI sounds
    Shader, // .glsl post shader (PostShaders.hpp): edited in the script editor
    Icon, // .svg: the exported game's window icon (Project Settings > Game Window)
    Other // shown for transparency, but not draggable/thumbnailed
};

class AssetBrowser; // forward declaration; AssetEntry only ever needs a reference to it.

// Which AssetEntry subclass an entry is. Used for sort order (directories
// first) and tile styling without unsafe downcasts - see
// AssetEntry::GetType(). Extend this alongside CreateAssetEntry() and the
// extension registry in AssetBrowser.cpp when a new extension-driven asset
// type needs its own dedicated behavior.
enum class AssetEntryType {
    Directory,
    GenericFile,
    Texture,
    Level
};

// Base of the polymorphic asset-entry hierarchy. One instance represents
// one direct child (file or folder) of the directory currently being
// browsed. Like the old AssetBrowserEntry it replaces, an entry
// deliberately holds only plain path/string data - never a live
// std::filesystem::directory_entry or other filesystem handle - so it can
// never dangle if the underlying file disappears between a scan and the
// next frame. Entries are owned exclusively via std::unique_ptr<AssetEntry>
// so a refresh can safely replace them without anything else retaining a
// raw pointer into the old set.
//
// Visual tile drawing (layout, thumbnails, tinting) deliberately stays in
// AssetBrowser rather than becoming virtual here, so the GPU-facing
// thumbnail cache (EditorTextureCache, reached only through the opaque
// ThumbnailProvider callback) is never duplicated per entry type; an entry
// only ever exposes the string a thumbnail should be looked up under, via
// GetThumbnailReference().
class AssetEntry {
public:
    virtual ~AssetEntry() = default;

    AssetEntry(const AssetEntry&) = delete;
    AssetEntry& operator=(const AssetEntry&) = delete;

    // Invoked when this entry is double-clicked (or activated with Enter).
    // Default is a no-op. DirectoryEntry navigates into itself,
    // GenericFileEntry offers itself to a matching field widget, LevelEntry
    // opens the level.
    virtual void OnDoubleClick(AssetBrowser& browser);

    // Invoked when this entry is Alt+left-clicked. Default is a no-op.
    // GenericFileEntry offers itself to whatever the host editor is
    // currently editing - see AssetBrowser::RequestAssignToEditTarget().
    virtual void OnAltLeftClick(AssetBrowser& browser);

    // Draws this entry's right-click context-menu content. The caller
    // (AssetBrowser) has already opened the popup via
    // ImGui::BeginPopupContextItem() and will call ImGui::EndPopup()
    // afterwards; this only needs to emit MenuItem()s. Default is empty.
    virtual void DrawContextMenu(AssetBrowser& browser);

    [[nodiscard]] const std::filesystem::path& GetPath() const { return absolutePath; }
    [[nodiscard]] const std::filesystem::path& GetRelativePath() const { return relativePath; }
    [[nodiscard]] const std::string& GetDisplayName() const { return displayName; }

    // A path as selections compare it: its text with one kind of separator.
    using Key = std::filesystem::path::string_type;
    [[nodiscard]] static Key KeyOf(const std::filesystem::path& path);
    [[nodiscard]] const Key& GetKey() const { return key; }
    [[nodiscard]] const std::string& GetLowerName() const { return lowerName; }

    // Read from the file the first time they're asked for (sorting by date or size).
    [[nodiscard]] std::filesystem::file_time_type GetWriteTime() const;
    [[nodiscard]] std::uintmax_t GetFileSize() const;

    [[nodiscard]] virtual AssetEntryType GetType() const = 0;

    // Default Other. GenericFileEntry (and its TextureEntry/LevelEntry
    // subclasses) override this to return the AssetKind derived from
    // their extension; see the comment on AssetKind above for why this is
    // tracked separately from AssetEntryType.
    [[nodiscard]] virtual AssetKind GetAssetKind() const { return AssetKind::Other; }

    // Non-nullopt only for entries the tile grid can show a live
    // thumbnail for (TextureEntry, ModelEntry, PrefabEntry): a texture
    // name, or an EditorTextureCache::ModelPreviewName() for a model.
    [[nodiscard]] virtual std::optional<std::string> GetThumbnailReference() const { return std::nullopt; }

protected:
    AssetEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName);

    std::filesystem::path absolutePath;
    std::filesystem::path relativePath;
    std::string displayName;

private:
    Key key;
    std::string lowerName;
    mutable std::optional<std::filesystem::file_time_type> writeTime;
    mutable std::optional<std::uintmax_t> fileSize;
};

// Folder-specific behavior. Double-click navigates into it; its context
// menu fully replaces the generic file one (Open / Rename / Delete /
// Create...) rather than sharing GenericFileEntry's Rename+Delete base,
// since folders offer a genuinely different set of actions than files.
class DirectoryEntry final : public AssetEntry {
public:
    DirectoryEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName)
        : AssetEntry(std::move(absolutePath), std::move(relativePath), std::move(displayName)) {}

    void OnDoubleClick(AssetBrowser& browser) override;
    void DrawContextMenu(AssetBrowser& browser) override;
    [[nodiscard]] AssetEntryType GetType() const override { return AssetEntryType::Directory; }
};

// Shared behavior for every non-directory entry: knows its AssetKind
// (Texture / Sound / Script / Other, assigned by the extension registry in
// AssetBrowser.cpp), offers itself to a matching field widget on
// double-click, and draws the Rename/Delete items every file shares.
// TextureEntry and LevelEntry both build on this for their type-specific
// extras rather than duplicating Rename/Delete.
class GenericFileEntry : public AssetEntry {
public:
    GenericFileEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath,
                      std::string displayName, AssetKind kind)
        : AssetEntry(std::move(absolutePath), std::move(relativePath), std::move(displayName))
        , kind(kind) {}

    void OnDoubleClick(AssetBrowser& browser) override;
    void OnAltLeftClick(AssetBrowser& browser) override;
    void DrawContextMenu(AssetBrowser& browser) override;
    [[nodiscard]] AssetEntryType GetType() const override { return AssetEntryType::GenericFile; }
    [[nodiscard]] AssetKind GetAssetKind() const override { return kind; }

protected:
    // Greyed, read-only lines at the top of the context menu: file size for
    // every file, plus line count (scripts, text), length and format
    // (sounds), and mesh stats (models). Worked out the first time the menu
    // opens and kept until the browser rescans (entries are rebuilt then).
    void DrawInfoLines() const;

private:
    AssetKind kind;
    mutable std::optional<std::vector<std::string>> infoLines;
};

// Texture-kind files - .png/.jpg/.jpeg and materials (.mat), which are
// taken wherever a picture is - see the extension registry in
// AssetBrowser.cpp. Named for the asset's purpose (matching
// AssetKind::Texture) rather than "PngEntry": the existing engine already
// treats all three extensions identically as textures, and giving jpg/jpeg
// files their own near-duplicate class would just be repetition.
class TextureEntry final : public GenericFileEntry {
public:
    TextureEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName);

    void OnDoubleClick(AssetBrowser& browser) override;
    void DrawContextMenu(AssetBrowser& browser) override;
    [[nodiscard]] AssetEntryType GetType() const override { return AssetEntryType::Texture; }
    [[nodiscard]] std::optional<std::string> GetThumbnailReference() const override { return textureReference; }

private:
    // AssetBrowser::ToAssetReference(absolutePath, AssetKind::Texture),
    // precomputed once here (a real filesystem round-trip) rather than
    // every frame - this is the same one-time-canonicalization the old
    // AssetBrowserEntry::textureReference field used to provide.
    std::string textureReference;
};

// 3D model files (ModelLoader::SupportedExtensions()). The tile shows a
// picture of the model, drawn by EditorTextureCache (see ModelPreview).
class ModelEntry final : public GenericFileEntry {
public:
    ModelEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName);

    [[nodiscard]] std::optional<std::string> GetThumbnailReference() const override;

private:
    std::string modelReference; // AssetBrowser::ToAssetReference(absolutePath, AssetKind::Model)
};

// .prefab files. When the prefab's entity has a Model, its tile shows a
// picture of that model; else, with a Sprite, that sprite's north texture.
// Either is drawn as a framed card with a prefab badge (see
// AssetBrowser::DrawEntryTile) so it never looks like a plain file.
class PrefabEntry final : public GenericFileEntry {
public:
    PrefabEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName);

    // Looked up every frame through Prefab::Get's cache, so a saved prefab
    // edit shows straight away.
    [[nodiscard]] std::optional<std::string> GetThumbnailReference() const override;

private:
    std::string prefabReference; // AssetBrowser::ToAssetReference(absolutePath, AssetKind::Prefab)
};

// .sectorpreset files. When the preset holds a floor or ceiling look, its
// tile shows that surface's first frame (the floor wins), drawn as a framed
// card with a preset badge like a prefab's.
class SectorPresetEntry final : public GenericFileEntry {
public:
    SectorPresetEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName);

    // Looked up every frame through SectorPreset::Get's cache, so a saved
    // preset edit shows straight away.
    [[nodiscard]] std::optional<std::string> GetThumbnailReference() const override;

private:
    std::string presetReference; // AssetBrowser::ToAssetReference(absolutePath, AssetKind::SectorPreset)
};

// Level files - AssetBrowser::kLevelFileExtension (".bson"). Double-
// clicking one opens it through Editor::OpenLevel rather than treating it as a
// field-reference asset; see LevelEntry::OnDoubleClick in AssetBrowser.cpp.
class LevelEntry final : public GenericFileEntry {
public:
    LevelEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName)
        : GenericFileEntry(std::move(absolutePath), std::move(relativePath), std::move(displayName), AssetKind::Other) {}

    void OnDoubleClick(AssetBrowser& browser) override;
    void DrawContextMenu(AssetBrowser& browser) override;
    [[nodiscard]] AssetEntryType GetType() const override { return AssetEntryType::Level; }
};

// Extensible factory: classifies `absolutePath` by extension (case-
// insensitive - see the registry in AssetBrowser.cpp) and returns the
// matching AssetEntry subclass. Unregistered extensions still come back
// as a GenericFileEntry(AssetKind::Other), so every file is representable
// - nothing is ever hidden purely because its extension is unfamiliar.
// `rootDirectory` is only used to precompute the entry's relative path
// once; `isDirectory` reuses what the caller's directory_iterator entry
// already determined instead of re-querying the filesystem.
std::unique_ptr<AssetEntry> CreateAssetEntry(
    const std::filesystem::path& absolutePath,
    const std::filesystem::path& rootDirectory,
    bool isDirectory
);

// Which single modal (if any) AssetBrowser currently has open. Only one of
// these can be active at a time - see AssetBrowser::RequestRename() and
// its siblings, which each refuse to start a new modal while another one
// is already active.
enum class AssetBrowserModalKind {
    None,
    CreateFolder,
    CreateLevel,
    CreateFile,
    Rename,
    DeleteConfirm
};

// Which button the shared name-entry modal body was closed with this
// frame, if any.
enum class AssetBrowserModalAction {
    None,
    Confirmed,
    Cancelled
};

// One file or folder of a move or a Cut. `kind` tells
// AssetBrowser::NotifyAssetReferenceRenamed() what may refer to it;
// AssetKind::Other covers folders, levels and anything nothing refers to by path.
struct AssetBrowserItem {
    std::filesystem::path path;
    AssetKind kind = AssetKind::Other;
};

// Everything needed to draw whichever single modal is currently active.
// Tagged by `kind` rather than using one member per modal type, since only
// one is ever in use at once.
struct AssetBrowserModalState {
    AssetBrowserModalKind kind = AssetBrowserModalKind::None;

    std::filesystem::path destinationDirectory; // CreateFolder / CreateLevel / CreateFile
    std::filesystem::path targetPath;           // Rename
    bool targetIsDirectory = false;             // Rename
    std::vector<std::filesystem::path> deleteTargets; // DeleteConfirm
    bool deletesFullFolder = false;             // DeleteConfirm: one of them is a folder with something in it
    std::vector<AssetBrowserItem> moveIntoFolder; // CreateFolder only: moved into the new folder
    std::string forcedExtension;                // CreateFile only: appended automatically if non-empty
    bool createUIPrefab = false;                // CreateFile of a .prefab only: start as a UI entity
    bool createVertexShader = false;            // CreateFile of a .glsl only: the vertex shader template

    // Rename only: the target's AssetKind at the moment RequestRename() was
    // called, captured before anything can change - see
    // AssetBrowser::NotifyAssetReferenceRenamed(), called from
    // DrawRenameModal()'s success branch once the rename actually happens.
    // AssetKind::Other (its default, and DirectoryEntry's fixed value) means
    // "not a reference-tracked kind" - see NotifyAssetReferenceRenamed().
    AssetKind targetAssetKind = AssetKind::Other;

    char nameBuffer[256] = "";
    std::string errorMessage;
    bool justOpened = false; // true for exactly one frame, so ImGui::OpenPopup() fires once
};

// A drag-and-drop move accepted by AssetBrowser::DrawMoveDropTarget(),
// queued for AssetBrowser::PerformPendingMove() to actually carry out once
// the entries grid has fully finished drawing for this frame. See
// AssetBrowser::HandleDroppedMove()'s comment for why performing the move
// immediately, from inside the grid's own draw pass, isn't safe.
struct AssetBrowserPendingMove {
    std::vector<AssetBrowserItem> items;
    std::filesystem::path destinationDirectory;
    std::filesystem::path selectAfter; // selected instead of the moved items, when not empty
};

// Self-contained, reusable ImGui asset browser locked to a single root
// directory (intended to be the current project's Assets folder). A
// general-purpose hierarchical filesystem browser: any file type is
// allowed in any folder under the root, at any nesting depth. Asset type
// is always derived from extension (see CreateAssetEntry / AssetEntry::
// GetType), never from which folder a file happens to sit in.
//
// Filesystem scanning is kept separate from drawing: ScanCurrentDirectory()
// only runs when the browser navigates, or after a mutating operation
// (create/rename/delete/import), or Refresh() is called explicitly - never
// on every frame - and it only ever lists the CURRENT directory's direct
// children, never the whole asset tree.
//
// There is no permanent index of any kind here (see EditorTextureCache for
// the equally index-free texture preview cache). Assets are referenced by
// name, resolved on demand.
class AssetBrowser {
public:
    using ThumbnailProvider = std::function<ImTextureID(const std::string&)>;

    // Supplied by the host editor to Draw(): applies an asset (its kind and
    // ToAssetReference() string) to whatever that editor is currently
    // editing, e.g. the Map Editor's selected walls. Returns false if
    // nothing there takes that kind. See RequestAssignToEditTarget().
    using AssignHandler = std::function<bool(AssetKind, const std::string&)>;

    // Opens a .lua script, a .glsl shader or a plain text file (see
    // IsPlainTextFile) in a script editor window of its own, docked as a tab
    // beside the script window used last, or brings its window to the front
    // if it's already open. Text files get no highlighting and none of the
    // code tools (autocomplete, comment toggling, bracket pairing).
    void RequestOpenScript(const std::filesystem::path& absolutePath);
    // Draws every open script editor window.
    void DrawTextEditorWindow(ImFont* scriptEditorFont);

    // Files the script editor opens as plain text: .txt, .md and .json.
    [[nodiscard]] static bool IsPlainTextFile(const std::filesystem::path& path);

    // One color the script editor's Colors menu lets the user change.
    // `saveName` is its key in UserSettings.bson. Add a row to
    // ScriptEditorColors() (AssetBrowser.cpp) to expose another palette slot.
    struct ScriptEditorColorInfo {
        TextEditor::Color index;
        const char* saveName;
        const char* labelKey;
    };
    [[nodiscard]] static std::span<const ScriptEditorColorInfo> ScriptEditorColors();

    // The script editor's colors, saved with the user settings. Defaults
    // to DefaultScriptEditorPalette().
    [[nodiscard]] const TextEditor::Palette& GetScriptEditorPalette() const { return scriptPalette; }
    void SetScriptEditorPalette(const TextEditor::Palette& palette);
    [[nodiscard]] static const TextEditor::Palette& DefaultScriptEditorPalette();
    // A color saved before 2026-12-22 that is still the old editor's
    // default for that slot: loading skips it, so the new default shows.
    [[nodiscard]] static bool IsOldDefaultScriptColor(std::string_view saveName, ImU32 color);

    // The script editor's View menu, saved with the user settings.
    struct ScriptEditorOptions {
        bool matchingBrackets = true; // bracket colors + the pair under the cursor
        bool closePairs = true;       // typing ( [ { " ' adds the closer
        bool currentLine = true;      // highlight the cursor's line
        bool autoIndent = true;       // Enter keeps the indentation, Lua blocks indent one more
        bool lineFolding = true;
        bool miniMap = false;
        bool whitespace = true;       // dots for spaces, arrows for tabs
    };
    struct ScriptEditorOptionInfo {
        bool ScriptEditorOptions::* member;
        const char* saveName;
        const char* labelKey;
    };
    [[nodiscard]] static std::span<const ScriptEditorOptionInfo> ScriptEditorOptionList();
    // Width and height of one tile's picture in the asset grid, set by the
    // size slider in the panel's top row (like Unity's Project window) and
    // saved with the user settings. The slider's far left end,
    // LIST_VIEW_SIZE, shows the entries as a list, one per row; the grid
    // starts at MIN_GRID_TILE_SIZE, and values between snap to the nearer.
    static constexpr float LIST_VIEW_SIZE = 40.0f;
    static constexpr float MIN_GRID_TILE_SIZE = 56.0f;
    static constexpr float MAX_TILE_SIZE = 200.0f;
    static constexpr float DEFAULT_TILE_SIZE = 84.0f;
    [[nodiscard]] float GetTileSize() const { return tileSize; }
    void SetTileSize(float size);

    // The order of the files, saved in the user settings. Folders always come first.
    enum class SortMode { Name, Type, Date, Size };
    [[nodiscard]] SortMode GetSortMode() const { return sortMode; }
    [[nodiscard]] bool IsSortDescending() const { return sortDescending; }
    void SetSort(SortMode mode, bool descending);
    [[nodiscard]] static const char* SortModeSaveName(SortMode mode);
    [[nodiscard]] static SortMode SortModeFromSaveName(std::string_view saveName); // Name when unknown
    [[nodiscard]] bool IsListView() const { return tileSize <= LIST_VIEW_SIZE; }
    // The slider, its list and grid icons on either side; drawn right-aligned
    // on the current line by the host panel.
    void DrawTileSizeSlider();
    [[nodiscard]] static float TileSizeSliderWidth();

    [[nodiscard]] const ScriptEditorOptions& GetScriptEditorOptions() const { return scriptOptions; }
    void SetScriptEditorOptions(const ScriptEditorOptions& options);

    // Opens a .fpk in its own flipbook editor window (or focuses the one
    // already showing it). Every editor that hosts this browser draws the
    // windows with DrawFlipbookEditorWindows().
    void RequestOpenFlipbook(const std::filesystem::path& absolutePath);
    void DrawFlipbookEditorWindows(); // and the model animation and material editors'

    // The same for a .mat.
    void RequestOpenMaterial(const std::filesystem::path& absolutePath);
    // Makes one for the picture next to it and opens it. Returns its
    // reference, empty if it couldn't be written.
    std::string CreateMaterialFor(const std::string& textureReference);

    // The same for a .modelanim.
    void RequestOpenModelAnimation(const std::filesystem::path& absolutePath);
    // Makes one for the model next to it and opens it. Returns its reference,
    // empty if it couldn't be written.
    std::string CreateModelAnimationFor(const std::string& modelReference);

    // Opens a .prefab in the prefab editor (or focuses it). Drawn by
    // DrawPrefabEditorWindows(), which the Map, UI and runtime editors call.
    void RequestOpenPrefab(const std::filesystem::path& absolutePath);
    // Opens the UI editor on the .uilayout.
    void RequestOpenUILayout(const std::filesystem::path& absolutePath);
    void DrawPrefabEditorWindows();

    // The one place the expected level-file extension is spelled out, per
    // the "make it configurable in one obvious constant" requirement.
    // LevelEntry's registration, the Create Level modal, and
    // BuildLevelFileName() (AssetBrowser.cpp) all read it from here -
    // change this single line if the engine's level format ever adopts a
    // different extension.
    static constexpr std::string_view kLevelFileExtension = ".bson";

    AssetBrowser() = default;
    ~AssetBrowser() = default;

    AssetBrowser(const AssetBrowser&) = delete;
    AssetBrowser& operator=(const AssetBrowser&) = delete;

    // Locks the browser to `root` (creating it if missing) and navigates
    // back to it. Unlike the previous version, this no longer creates any
    // fixed Textures/Sounds/Scripts subfolders - assets are allowed in any
    // folder under the root, so nothing is assumed to live at a
    // predetermined path.
    void SetRootDirectory(const std::filesystem::path& root);

    // Font Awesome font for the folder/file tile icons. Without one (the
    // runtime editor) tiles keep their text labels.
    void SetIconFont(ImFont* font) { iconFont = font; }

    // Re-scans the CURRENT directory only. Safe to call any time from
    // outside the entries grid's own draw pass - e.g. from a user-facing
    // "Refresh" button after files changed on disk, or after this
    // browser's own create/rename/delete/import operations. NOT safe to
    // call synchronously from inside DrawEntries()'s loop over `entries`
    // (e.g. from DrawEntryTile()): it destroys every current AssetEntry,
    // including the one whose Draw call may still be on the stack.
    // Anything triggered from there must defer through a pending-state
    // field instead (see pendingNavigation, pendingMove) and be carried
    // out only after DrawEntries() has returned.
    void Refresh();

    // Draws the error banner (if any), breadcrumbs, search field, the
    // folder/asset grid, every modal, and handles keyboard shortcuts. Call
    // this between the host window's ImGui::Begin()/End().
    // `renderer` is only used to lazily load texture thumbnails via
    // EditorTextureCache. `assignHandler` receives Ctrl+left-clicked assets;
    // without one Alt+click does nothing.
    void Draw(const ThumbnailProvider& thumbnailProvider, const AssignHandler& assignHandler = {});

    // Pin / Unpin for the selected folder tile, or the folder being shown
    // when no folder is selected, right-aligned on the host's current line
    // (call after ImGui::SameLine()). Pinned folders get a button at the
    // right of the breadcrumbs and a star on their tile; the list is kept in
    // PinnedFolders.txt beside the Assets folder and follows the browser's
    // own renames, moves and deletes.
    // Right-aligned, leaving `rightMargin` pixels free after it.
    void DrawPinFolderButton(float rightMargin = 0.0f);

    // The folder being shown (the Assets folder until navigated; empty
    // before SetRootDirectory).
    const std::filesystem::path& ShownDirectory() const { return currentDirectory; }

    [[nodiscard]] bool HasSelection() const;
    [[nodiscard]] std::size_t SelectedCount() const { return selection.size(); }
    // The last item clicked of the selection.
    [[nodiscard]] const std::filesystem::path& GetSelectedFile() const;

    // Type-aware consumption of the last double-clicked asset: returns
    // true (and clears the pending selection) only if it matches
    // `expectedKind`. A click on a field of the wrong kind harmlessly
    // no-ops rather than discarding the pending pick, so a matching field
    // clicked afterwards can still apply it.
    bool ConsumePendingConfirmedSelection(AssetKind expectedKind, std::filesystem::path& outAbsolutePath);

    // Imports a file or directory from OUTSIDE the project (e.g. dropped
    // from the OS file manager) into the folder currently being browsed.
    // Handles name collisions by appending " (2)", " (3)", etc. Never
    // throws; returns false (and reports why, via spdlog and the
    // in-browser error banner) on any failure. A model file brings its
    // textures and side files (.mtl, .bin, ...) along - see
    // ImportModelDependencies().
    bool ImportExternalFile(const std::filesystem::path& sourceAbsolutePath);

    // Hit-tests a SCREEN-space point (e.g. from an SDL_EVENT_DROP_FILE or
    // SDL_EVENT_DROP_POSITION, whose x/y are window-relative - equivalent
    // to ImGui screen space here since this editor never enables
    // multi-viewport ImGui) against this panel's on-screen rectangle as of
    // the last Draw() call.
    [[nodiscard]] bool IsScreenPointInside(float screenX, float screenY) const;

    // Call from the host application's SDL event loop while an OS-level
    // drag is in progress (SDL_EVENT_DROP_POSITION -> IsScreenPointInside
    // for that event's x/y; SDL_EVENT_DROP_COMPLETE, or the drag leaving
    // this panel, -> false) so Draw() can outline this panel while it is
    // the active drop target. Purely cosmetic - has no effect on whether a
    // subsequent ImportExternalFile() call succeeds.
    void SetExternalDragHovering(bool isHovering);

    // Drag-and-drop payload type for a given asset kind, so field widgets
    // can register a matching ImGui::AcceptDragDropPayload target. The
    // payload data is the absolute source path as a null-terminated UTF-8
    // string.
    static const char* DragDropPayloadTypeFor(AssetKind kind);

    // The payload of everything without a field-reference type, levels and
    // folders included. Same data: the absolute path.
    static const char* MoveEntryPayloadType();

    // Converts an absolute path into the reference string a field of the
    // given kind should store (relative-with-extension for textures;
    // relative-without-extension for sounds/scripts).
    static std::string ToAssetReference(const std::filesystem::path& absolutePath, AssetKind kind);

    // The reverse of ToAssetReference(): the file a field's reference
    // points at (scripts get their .lua back). Not checked for existence.
    static std::filesystem::path FromAssetReference(const std::string& reference, AssetKind kind);

    // Shows the folder holding `absolutePath`, selects the file and scrolls
    // its tile into view on the next Draw(). Used by asset fields when
    // clicked. Returns false if the file is missing or outside the root.
    // Not for use from inside DrawEntries() (it rescans immediately).
    bool RevealAsset(const std::filesystem::path& absolutePath);

    // --- Entry-facing operations -----------------------------------------
    // Called by AssetEntry subclasses (and by AssetBrowser's own keyboard-
    // shortcut handling) to request browser-level actions. Kept separate
    // from the private Navigate/Scan/filesystem workhorses below so entry
    // objects only ever see this intent-level API, never the internals -
    // the same reason ConsumePendingConfirmedSelection exists for field
    // widgets rather than exposing the pending-selection fields directly.
    void RequestNavigate(const std::filesystem::path& absoluteDirectory);
    void RequestRename(const std::filesystem::path& targetAbsolutePath, bool targetIsDirectory);
    // Asks before deleting everything selected.
    void RequestDeleteSelected();
    // Asks for a name, then moves everything selected into the new folder.
    void RequestFolderWithSelection();
    void RequestCreateFolder(const std::filesystem::path& destinationDirectory);
    void RequestCreateLevel(const std::filesystem::path& destinationDirectory);
    void RequestCreateFile(const std::filesystem::path& destinationDirectory, const std::string& forcedExtension);
    // The Create File modal for a .prefab, which starts as an empty world or UI entity.
    void RequestCreatePrefab(const std::filesystem::path& destinationDirectory, bool uiEntity);
    // The Create File modal for a Shader (.glsl): a post (fragment) or a vertex shader.
    void RequestCreateShader(const std::filesystem::path& destinationDirectory, bool vertexShader);
    void RequestOpenLevel(const std::filesystem::path& absolutePath);
    void RequestConsumeAsFieldReference(AssetKind kind, const std::filesystem::path& absolutePath);
    // Hands the asset to the AssignHandler passed to the current Draw().
    // Returns false without one, or if the handler didn't take it.
    bool RequestAssignToEditTarget(AssetKind kind, const std::filesystem::path& absolutePath);

    // Copy / Cut / Paste within the browser, separate from the system clipboard.
    // A copy keeps the original's references and gets the " (2)" naming of an
    // import. Cut + Paste is a move, so references follow it like a drag.
    // Copy, Cut and Duplicate take everything selected.
    void RequestCopySelected();
    void RequestCutSelected();
    void RequestDuplicateSelected();
    void RequestPaste(const std::filesystem::path& destinationDirectory);
    [[nodiscard]] bool CanPaste() const { return clipboard.has_value(); }
    // Copy, Cut, Duplicate, Rename (one item only) and Delete for the selection.
    void DrawEditMenuItems();

    // The "Create" submenu, shared by a folder's context menu and the
    // empty-space one. Add another ImGui::MenuItem() + RequestCreateFile()
    // pair here to register another quick-create file type.
    void DrawCreateMenu(const std::filesystem::path& destinationDirectory);

private:
    // One open file in the script editor, each in its own ImGui window
    // (DrawTextEditorWindow() draws them all). The member functions below
    // that work on "the open script" work on `doc`, which
    // DrawScriptDocument() points at the document it is drawing.
    struct ScriptDocument {
        TextEditor scriptEditor;
        std::filesystem::path openScriptPath;
        std::string windowName; // "###TilkyScript:<path>": the window's ID, whatever its title shows

        bool scriptEditorOpen = true;
        bool scriptEditorDirty = false;
        // False while a plain text file is open: switches off highlighting and
        // the Lua-only editor tools.
        bool openFileIsLua = true;
        bool openFileIsShader = false; // a .glsl: checked with PostShaders::Validate

        // Docking: a document opened from the browser docks as a tab beside
        // the script window used last (see DrawScriptDocument()).
        bool dockBesideLast = false;
        bool focusWindow = false;   // bring this window (or its tab) to the front next frame
        ImGuiID dockId = 0;         // the dock node it was in last frame (0 = floating)
        ImVec2 windowPos{}, windowSize{};
        // The window's close button was pressed with unsaved changes: ask first.
        bool confirmClose = false;
        bool closeNow = false;

        // The open file's text: the Lua analysis's, or a shader's own copy
        // (GlslIntellisense works on the text alone). See CurrentCodeText().
        std::string shaderText;
        std::size_t shaderTextVersion = 0;
        bool shaderTextValid = false;
        ScriptIntellisense::Analysis scriptAnalysis;
        std::vector<int> scriptLineStarts;
        std::size_t analyzedTextVersion = 0;

        // The text version and cursor at the end of the last frame: what
        // changed during this one.
        std::size_t seenTextVersion = 0;
        TextEditor::DocPos seenCursor;

        // The known name under the resting mouse (see DrawCodeHover()).
        TextEditor::DocPos hoverWordStart;
        double hoverSince = 0.0;
        bool hoverWordValid = false;
        bool scriptAnalysisValid = false;

        std::vector<ScriptIntellisense::CompletionItem> autocompleteItems;
        int autocompleteReplaceBegin = 0; // byte offset accepting replaces from, up to the cursor
        int autocompleteSelectedIndex = 0;
        int autocompleteFirstVisible = 0;
        bool autocompleteScrollToSelection = false; // set by the arrow keys
        bool autocompleteNavigated = false;         // the arrow keys moved the selection since the list was built
        bool autocompleteActive = false;
        bool autocompleteManual = false;
        // Set by Escape and by accepting a suggestion: keeps the popup closed until the text or cursor
        // changes, so the next Enter/Tab reaches the editor instead.
        bool autocompleteSuppressed = false;

        // Screen rect the popup last drew itself into (see DrawAutocompletePopup()).
        // Cached because DrawTextEditorWindow() needs to know whether THIS
        // frame's mouse click lands inside it BEFORE calling scriptEditor.
        // Render() - the popup itself is only (re)drawn AFTER Render(), since
        // its position depends on the caret's THIS-frame screen position, so
        // last frame's rect is the best information available at that point;
        // in practice it barely moves between two consecutive frames of typing.
        ImVec2 autocompletePopupMin{};
        ImVec2 autocompletePopupMax{};

        // Parameter hints: open on '(' or ',' and with Ctrl+Shift+Space, close
        // when the cursor leaves the call's parentheses or on Escape.
        std::optional<ScriptIntellisense::SignatureHelp> signatureHelp;
        bool signatureHelpOpen = false;

        bool problemsPanelOpen = true;
        std::vector<ScriptIntellisense::SyntaxError> syntaxErrors;
        double syntaxCheckDueTime = -1.0;
        std::size_t syntaxScheduledVersion = 0;
        // The type checker on its own thread (big scripts take half a second),
        // and the text version it is looking at.
        std::future<std::vector<ScriptTypeCheck::Problem>> typeCheck;
        std::size_t typeCheckVersion = 0;

    };

    std::vector<std::unique_ptr<ScriptDocument>> scriptDocuments;
    ScriptDocument* doc = nullptr;              // the document being drawn
    ScriptDocument* lastFocusedDocument = nullptr; // where newly opened files dock
    // Every document's colors (the Colors menu) and View options, saved with the user settings.
    TextEditor::Palette scriptPalette = DefaultScriptEditorPalette();
    ScriptEditorOptions scriptOptions;
    bool scriptEditorOptionsChanged = false;
    float tileSize = DEFAULT_TILE_SIZE;
    float lastGridTileSize = DEFAULT_TILE_SIZE; // the grid icon goes back to it from the list
    void ApplyScriptEditorOptions(ScriptDocument& document) const;
    void DrawViewMenu();

    void DrawScriptDocument(ScriptDocument& document, ImFont* scriptEditorFont);
    void OpenScriptDocument(const std::filesystem::path& absolutePath, bool dockBesideLast);
    void SaveOpenScript();
    void CloseScriptDocument(ScriptDocument& document);

    // The open scripts, kept in OpenScripts.txt beside the Assets folder so
    // they open again with the project.
    void SaveOpenScriptList() const;
    void RestoreOpenScripts();
    std::filesystem::path openScriptsFile;

    FlipbookEditor flipbookEditor;
    ModelAnimationEditor modelAnimationEditor;
    MaterialEditor materialEditor;
    VisualScriptEditor visualScriptEditor; // drawn with the script windows
    PrefabEditor prefabEditor;

    // The script editor's language smarts (see ScriptIntellisense.hpp):
    // coloring, autocomplete, parameter hints and syntax-error markers, all
    // from one analysis of the open script, redone whenever its text changes.
    const ScriptIntellisense::Analysis& CurrentScriptAnalysis();
    [[nodiscard]] const ScriptIntellisense::Context& ScriptContext();
    // The open file's text: the Lua analysis's, or a shader's own copy
    // (GlslIntellisense works on the text alone). Keeps scriptLineStarts.
    const std::string& CurrentCodeText();
    // The cursor as a byte offset into CurrentCodeText(), and back.
    int ScriptCursorOffset();
    TextEditor::DocPos ScriptCoordinatesOf(int offset);
    // Colors the document's glyphs from its analysis (the editor's color overlay).
    void ApplyScriptColors(ScriptDocument& document);
    // Where popups below the caret start: its line's bottom left, in screen space.
    [[nodiscard]] ImVec2 CaretScreenPosBelow() const;
    // Docs of the known name the mouse rests on, as a tooltip.
    void DrawCodeHover(bool codeHovered);
    // Lua: moves a just-typed end/else/elseif/until back to its block's indentation.
    void DedentTypedLuaCloser();

    // Other scripts, for GetScript("Name") members, and the project's names
    // for string arguments (tags, scripts, levels, sounds). Rescanned at most
    // every few seconds.
    struct OtherScript {
        std::filesystem::file_time_type writeTime;
        ScriptIntellisense::Analysis analysis;
    };
    const ScriptIntellisense::Analysis* FindOtherScript(const std::string& scriptName);
    std::vector<std::string> ProjectNames(ScriptIntellisense::StringKind kind);
    void RescanProjectFiles();
    std::unordered_map<std::string, std::filesystem::path> projectScriptPaths; // by file name without extension
    std::vector<std::string> projectLevelNames;
    std::vector<std::string> projectSoundNames;
    double projectFilesScanTime = -1.0;
    std::unordered_map<std::string, OtherScript> otherScripts; // by path
    ScriptIntellisense::Context scriptContext;
    bool scriptContextReady = false;

    // Autocomplete - see DrawTextEditorWindow(). `manual` is Ctrl+Space,
    // which keeps the list up even with fewer than two characters typed.
    void UpdateAutocomplete(bool manual);
    void DrawAutocompletePopup();
    void AcceptAutocomplete(int index);
    // What's typed of the word the suggestions are for.
    std::string TypedAutocompleteWord();
    // Enter after a keyword typed in full makes a new line (see DrawScriptDocument()).
    bool EnterEndsTypedKeyword();

    void UpdateSignatureHelp();
    void DrawSignatureHelp();

    // Syntax errors, checked once typing pauses (see kSyntaxCheckDelay).
    // Listed in the Problems panel under the code (DrawProblemsPanel), which
    // the status bar's error count opens and closes.
    void CheckScriptSyntax();
    void StartTypeCheck();
    void TakeTypeCheckResult();
    // Clamps the problems to the text and marks the errors' lines.
    void ShowProblemMarkers();
    void DrawProblemsPanel(float height);
    [[nodiscard]] float ProblemsPanelHeight() const;
    void GoToProblem(const ScriptIntellisense::SyntaxError& error);

    // Ctrl+D (the editor's own Ctrl+D is turned off for it).
    void DuplicateCurrentLine();

    // The menu bar's Colors menu. A change is saved to the user settings
    // once the menu closes.
    void DrawColorsMenu();
    bool scriptEditorColorsChanged = false;

    void NavigateTo(const std::filesystem::path& absoluteDirectory);
    void NavigateToParent();
    [[nodiscard]] bool IsPathWithinRoot(const std::filesystem::path& absolutePath) const;
    [[nodiscard]] std::string DisplayRelative(const std::filesystem::path& absolutePath) const;
    [[nodiscard]] AssetEntry* FindEntry(const std::filesystem::path& absolutePath);

    // --- Selection -------------------------------------------------------
    // Only ever holds items that are listed: RebuildShownEntries() drops the
    // rest, so Delete can't reach a file that a search or filter hides.
    [[nodiscard]] bool IsSelected(const std::filesystem::path& absolutePath) const;
    void ClearSelection();
    void SelectOnly(const std::filesystem::path& absolutePath);
    void SelectPaths(const std::vector<std::filesystem::path>& absolutePaths);
    void AddToSelection(const std::filesystem::path& absolutePath);
    void ToggleSelected(const std::filesystem::path& absolutePath);
    // Everything listed between the last plainly clicked item and this one.
    void SelectRangeTo(const AssetEntry& entry, bool keepOthers);
    [[nodiscard]] std::vector<AssetEntry*> SelectedEntries(); // in the order listed
    // The selection without anything inside a folder that is selected too.
    [[nodiscard]] std::vector<AssetBrowserItem> SelectedItems();
    void UpdateBoxSelect(const std::vector<ImVec4>& tileRects);

    // --- What is listed --------------------------------------------------
    // The folder's entries (or, while searching, also those of every folder
    // below it) after the type filter, sorted. Rebuilt when something set
    // shownStale; pointers into `entries` and `searchEntries`.
    const std::vector<AssetEntry*>& ShownEntries();
    void RebuildShownEntries();
    void AddSubfolderMatches(const std::string& searchLower);
    [[nodiscard]] bool IsSearching() const { return searchBuffer[0] != '\0'; }
    // Whether a file at this path can be in the list at all, search and filter aside.
    [[nodiscard]] bool IsInShownFolders(const std::filesystem::path& absolutePath) const;
    void Reveal(const std::filesystem::path& absolutePath);

    void ScanCurrentDirectory();

    // Copies what an imported model needs next to its imported copy: files
    // below the source model's folder keep their relative path, anything
    // else lands beside the model, which is where ModelLoader looks last.
    // Existing files are never overwritten. Missing dependencies are
    // reported through lastOperationError.
    void ImportModelDependencies(const std::filesystem::path& sourceModel, const std::filesystem::path& importedModel);

    void DrawBreadcrumbs();
    void DrawSearchBar();
    void DrawEntries(const ThumbnailProvider& thumbnailProvider);
    void DrawEntryContextMenu(AssetEntry& entry, const std::string& assetPath);
    void DrawAlwaysLoadedMenuItem(const std::vector<std::string>& assetPaths);
    void DrawSortAndFilter();
    void DrawEntryTile(AssetEntry& entry, float tileSize, const ThumbnailProvider& thumbnailProvider);
    // List view: the entry's small picture or icon and its name in one row.
    void DrawEntryRowContents(const AssetEntry& entry, ImVec2 rowMin, ImVec2 rowMax, ImTextureID texture,
                              const std::string& assetPath, bool isDropHighlighted);

    // Shared by DrawEntryTile() (folder tiles) and DrawBreadcrumbs() (the
    // "^ Up" button and each breadcrumb segment): call right after this
    // element is drawn. Accepts a drag currently hovering over it as a
    // request to move whatever's being dragged into `destinationDirectory`,
    // queuing the move via HandleDroppedMove() rather than performing it
    // here - see pendingMove for why. Returns true whenever a compatible
    // drag is hovering - even before release - so the caller can draw a
    // highlight.
    bool DrawMoveDropTarget(const std::filesystem::path& destinationDirectory);

    // Queues a drop accepted by DrawMoveDropTarget() into pendingMove
    // instead of performing the move immediately. This runs from inside
    // DrawEntries()'s loop over `entries` for a folder-tile drop - a move
    // can delete and recreate every AssetEntry via Refresh(), including
    // the very folder entry whose DrawEntryTile() call is still executing
    // higher up the call stack, so doing it here would free that entry
    // (and invalidate `entries` itself) out from under code still using
    // it. PerformPendingMove() does the actual move once Draw() has
    // returned from DrawEntries() entirely. `kind` is whichever payload
    // type DrawMoveDropTarget() actually matched (AssetKind::Other for a
    // folder or a non-reference-tracked file) - see
    // NotifyAssetReferenceRenamed().
    void HandleDroppedMove(AssetKind kind, const ImGuiPayload& payload, const std::filesystem::path& destinationDirectory);

    // Inside an open drag-drop target: accepts an entity dropped there as a
    // pending prefab into `destinationDirectory`.
    void AcceptEntityPrefabDrop(const std::filesystem::path& destinationDirectory);
    void PerformPendingPrefab();

    // Performs a move queued by HandleDroppedMove(), if any is pending.
    // Called once per frame from Draw(), after DrawEntries() has fully
    // returned - see HandleDroppedMove()'s comment for why the move can't
    // happen any earlier than that.
    void PerformPendingMove();

    // Performs a Paste or Duplicate, after DrawEntries() for the same reason.
    void PerformPendingCopy();

    // Called after a Texture/Sound/Script entry is successfully moved
    // (PerformPendingMove()) or renamed (DrawRenameModal()) to whichever
    // absolute path it's now at. Textures, sounds, and scripts are all
    // referenced elsewhere (wall/sector/sprite textures; sound and script
    // components) by the exact string ToAssetReference() computes for
    // their kind - moving or renaming the underlying file without telling
    // whoever holds that string leaves it pointing at a name nothing
    // resolves to anymore, which is why "moving a sprite's texture breaks
    // it" in the first place. This looks up the old and new reference
    // strings and asks LevelManager to rewrite any match in the currently
    // loaded level. A no-op for AssetKind::Other (folders, Levels, and
    // anything else with no tracked reference) or when the computed
    // reference string doesn't actually change.
    //
    // Requires LevelManager to expose RenameTextureReference(),
    // RenameSoundReference(), and RenameScriptReference() (each taking the
    // old and new reference strings and rewriting every matching field in
    // the current level) - these do not exist yet as of this writing.
    void NotifyAssetReferenceRenamed(
        AssetKind kind, const std::filesystem::path& oldAbsolutePath, const std::filesystem::path& newAbsolutePath
    );

    void DrawEmptySpaceContextMenu();
    void HandleKeyboardShortcuts();

    // Shared "type a name, see an error, Create/Cancel" chrome for the
    // Create Folder / Create Level / Create File modals; each caller still
    // owns its own validation and filesystem work.
    AssetBrowserModalAction DrawNameEntryModalBody(const std::string& description);
    void DrawCreateFolderModal();
    void DrawCreateLevelModal();
    void DrawCreateFileModal();
    void DrawRenameModal();
    void DrawDeleteConfirmModal();

    std::filesystem::path rootDirectory;
    std::filesystem::path currentDirectory;

    std::optional<std::filesystem::path> pendingNavigation;

    // Set by HandleDroppedMove() when a drag-and-drop move is accepted
    // this frame; consumed by PerformPendingMove(), called from Draw()
    // only after DrawEntries() has returned. See HandleDroppedMove()'s
    // comment for why this can't be performed immediately.
    std::optional<AssetBrowserPendingMove> pendingMove;

    struct Clipboard {
        std::vector<AssetBrowserItem> items;
        std::unordered_set<AssetEntry::Key> cutKeys; // empty for a Copy
        bool cut = false;
    };
    std::optional<Clipboard> clipboard;
    [[nodiscard]] bool IsCut(const AssetEntry& entry) const { return clipboard.has_value() && clipboard->cutKeys.contains(entry.GetKey()); }

    struct CopyItem {
        std::filesystem::path source;
        std::filesystem::path destinationDirectory;
    };
    using PendingCopy = std::vector<CopyItem>;
    std::optional<PendingCopy> pendingCopy;
    std::string pendingModelAnimation; // the model to make a .modelanim for
    std::string pendingMaterial;       // the picture to make a .mat for

    // An entity dragged from a hierarchy or the canvas and dropped on the
    // browser: saved as a prefab into `destinationDirectory` by
    // PerformPendingPrefab(), after DrawEntries() for the same reason as
    // pendingMove.
    struct PendingEntityPrefab {
        ID entityID;
        std::filesystem::path destinationDirectory;
    };
    std::optional<PendingEntityPrefab> pendingEntityPrefab;

    // A search result to show in its own folder, after DrawEntries() too.
    std::optional<std::filesystem::path> pendingReveal;

    std::vector<std::unique_ptr<AssetEntry>> entries;
    std::vector<std::unique_ptr<AssetEntry>> searchEntries; // matches in the folders below
    std::vector<AssetEntry*> shownEntries;
    std::string shownSearch; // the search text shownEntries was built for
    bool shownStale = true;
    bool searchTruncated = false;

    SortMode sortMode = SortMode::Name;
    bool sortDescending = false;
    int typeFilter = 0; // index into kTypeFilters (AssetBrowser.cpp), 0 = everything

    bool scanFailed = false;

    char searchBuffer[128] = "";

    std::unordered_set<AssetEntry::Key> selection;
    std::filesystem::path selectedFile; // the last one clicked: what Enter and F2 act on
    AssetEntry::Key rangeAnchor;        // where a Shift+click range starts

    // Dragging a box over the tiles, from a press on empty space.
    bool boxSelecting = false;
    bool boxMoved = false;
    ImVec2 boxStart{}; // from the top left of the scrolled content
    std::unordered_set<AssetEntry::Key> boxKept; // what was selected before (Ctrl+drag)
    // Set by RevealAsset(): DrawEntryTile() scrolls the selected tile into view once.
    bool scrollToSelected = false;

    ImFont* iconFont = nullptr;

    std::optional<std::filesystem::path> pendingConfirmedPath;
    AssetKind pendingConfirmedKind = AssetKind::Other;

    // Only non-null while Draw() runs - the host's handler for that frame.
    const AssignHandler* activeAssignHandler = nullptr;

    // Last known on-screen rectangle of the host ImGui window, captured at
    // the top of Draw(). Used to scope OS-level file drops (and the
    // hover-highlight below) to this panel instead of a drop that landed
    // somewhere else entirely.
    float lastWindowScreenMinX = 0.0f;
    float lastWindowScreenMinY = 0.0f;
    float lastWindowScreenMaxX = 0.0f;
    float lastWindowScreenMaxY = 0.0f;
    bool externalDragHovering = false;

    // Non-modal operation failures (OS-file-drop imports, level-open
    // failures reached via double-click rather than a modal) surfaced as a
    // dismissible banner at the top of Draw(). Modal-specific failures
    // (rename/delete/create) live in activeModal.errorMessage instead,
    // inside the modal itself, per the per-workflow "show a useful error
    // message inside the modal" requirement.
    std::string lastOperationError;

    AssetBrowserModalState activeModal;
};