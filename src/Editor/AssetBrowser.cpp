#include "Headers/Editor/AssetBrowser.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include <spdlog/spdlog.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"

#include "Headers/Editor/Editor.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "EditorInternal.hpp" // SaveUserSettings()
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/FlipbookAsset.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Editor/ImGuiDrawFunctions.hpp"
#include "Headers/Editor/WadImport.hpp"
#include "Headers/Editor/EditorTextureCache.hpp"
#include "Headers/Editor/GlslIntellisense.hpp"
#include "Headers/Project/AssetSets.hpp"
#include "Headers/Project/DefaultAssets.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/Renderer/ModelLoader.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"
#include "Headers/Runtime/Sound/SoundDecoders.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/TagRegistry.hpp"

namespace fs = std::filesystem;

namespace {
    const std::string& Loc(const char* key) { return Localisation::Get(key); }

    // The localised text for `key` with each "%s" replaced by the next arg.
    std::string LocFmt(const char* key, const std::initializer_list<std::string> args) {
        std::string text = Localisation::Get(key);
        std::size_t position = 0;
        for (const std::string& arg : args) {
            position = text.find("%s", position);
            if (position == std::string::npos) break;
            text.replace(position, 2, arg);
            position += arg.size();
        }
        return text;
    }

    // Breaks `text` into lines of at most `width` characters at spaces, so
    // a long doc string doesn't stretch a tooltip across the screen.
    std::string WrapText(const std::string& text, const std::size_t width = 80) {
        std::string wrapped;
        std::size_t lineLength = 0;

        for (std::size_t start = 0; start < text.size();) {
            std::size_t end = text.find(' ', start);
            if (end == std::string::npos) end = text.size();
            const std::size_t wordLength = end - start;

            if (lineLength > 0 && lineLength + 1 + wordLength > width) {
                wrapped += '\n';
                lineLength = 0;
            }
            else if (lineLength > 0) {
                wrapped += ' ';
                ++lineLength;
            }

            wrapped.append(text, start, wordLength);
            lineLength += wordLength;
            start = end + 1;
        }

        return wrapped;
    }

    // Lua highlighting plus Tilky's declaration keywords (`public`) as
    // keywords, and as known identifiers (hover tooltip + their own color)
    // its field types plus every callback, script global, script function and type
    // registered with LuaBindingMetadata.
    const TextEditor::LanguageDefinition& ScriptLanguageDefinition() {
        LevelSystem::EnsureScriptingInitialized();

        static const TextEditor::LanguageDefinition definition = [] {
            TextEditor::LanguageDefinition lua = TextEditor::LanguageDefinition::Lua();
            // Coloring comes from ScriptIntellisense (see RequestOpenScript),
            // so the regexes would only cost time to compile.
            lua.mTokenRegexStrings.clear();

            for (const std::string& keyword : LuaScriptCompiler::DeclarationKeywordNames())
                lua.mKeywords.insert(keyword);

            const auto addIdentifier = [&](const std::string& name, const std::string& declaration) {
                TextEditor::Identifier identifier;
                identifier.mDeclaration = declaration;
                lua.mIdentifiers.insert_or_assign(name, identifier);
            };

            const std::vector<std::string> fieldTypes = LuaScriptCompiler::FieldTypeNames();
            for (const std::string& type : fieldTypes) addIdentifier(type, Loc("editor.asset_browser.script.field_type"));

            for (const LuaBindingMetadata::TypeDoc& type : LuaBindingMetadata::AllTypes()) {
                std::string declaration = WrapText(type.doc.empty() ? Loc("editor.asset_browser.script.engine_type") : type.doc);
                if (std::ranges::find(fieldTypes, type.name) != fieldTypes.end()) declaration = Loc("editor.asset_browser.script.field_type") + "\n" + declaration;
                addIdentifier(type.name, declaration);
            }

            for (const LuaBindingMetadata::PropertyDoc& global : LuaBindingMetadata::AllScriptGlobals())
                addIdentifier(global.name, global.name + ": " + global.luaType + "\n" + WrapText(global.doc));

            for (const LuaBindingMetadata::MethodDoc& function : LuaBindingMetadata::AllScriptFunctions())
                addIdentifier(function.name, LuaBindingMetadata::FunctionSignature(function) + "\n" + WrapText(function.doc));

            for (const LuaBindingMetadata::CallbackDoc& callback : LuaBindingMetadata::AllCallbacks()) {
                addIdentifier(callback.name, LuaBindingMetadata::CallbackSignature(callback) + "\n" +
                    WrapText(LuaBindingMetadata::CallbackOwnerNote(callback.owner) + callback.doc));
            }

            return lua;
        }();

        return definition;
    }

    // Post shaders: TextEditor's GLSL definition is really C's (C keywords,
    // C library functions), so only its coloring rules are kept. Keywords and
    // types color as keywords; GLSL's functions and the engine's built-ins
    // as known names, with their signature and docs on hover.
    const TextEditor::LanguageDefinition& ShaderLanguageDefinition() {
        static const TextEditor::LanguageDefinition definition = [] {
            TextEditor::LanguageDefinition glsl = TextEditor::LanguageDefinition::GLSL();
            glsl.mName = "GLSL";
            glsl.mKeywords.clear();
            glsl.mIdentifiers.clear();
            glsl.mPreprocIdentifiers.clear();

            for (const GlslIntellisense::KnownName& keyword : GlslIntellisense::Keywords()) glsl.mKeywords.insert(keyword.name);

            const auto addIdentifier = [&](const GlslIntellisense::KnownName& known) {
                TextEditor::Identifier identifier;
                identifier.mDeclaration = known.detail + "\n" + WrapText(known.doc);
                glsl.mIdentifiers.insert_or_assign(known.name, identifier);
            };
            for (const GlslIntellisense::KnownName& function : GlslIntellisense::BuiltInFunctions()) addIdentifier(function);
            for (const GlslIntellisense::KnownName& name : GlslIntellisense::EngineNames()) addIdentifier(name);
            for (const GlslIntellisense::KnownName& name : GlslIntellisense::VertexEngineNames()) addIdentifier(name);

            return glsl;
        }();

        return definition;
    }

    std::string LowerCopy(std::string text) {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return text;
    }

    std::string UpperCopy(std::string text) {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) {
            return static_cast<char>(std::toupper(c));
        });
        return text;
    }

    bool IsHidden(const fs::path& path) {
        const std::string name = path.filename().string();
        return !name.empty() && name.front() == '.';
    }

    // Drag-and-drop payload type for moving an entry within this browser
    // itself (dropped onto a folder tile, the "^ Up" button, or a
    // breadcrumb segment - see AssetBrowser::DrawMoveDropTarget()). Kept
    // separate from AssetBrowser::DragDropPayloadTypeFor(), the public
    // per-AssetKind type field widgets elsewhere accept. Outside this file
    // only the Levels list reads it, through AssetBrowser::MoveEntryPayloadType().
    // A Texture/Sound/Script file is dragged
    // with its usual field-reference payload instead of this one (an entry
    // never offers both at once - see DrawEntryTile) and still moves
    // correctly, because DrawMoveDropTarget() also accepts each of those
    // payload types as a move.
    constexpr const char* kMoveEntryPayloadType = "TILKY_MOVE_ENTRY";

    // Shrinks `text` (plus an ellipsis) until it fits inside `maxWidth`.
    // Relies on the currently bound ImGui font, so only call while drawing.
    std::string TruncateToWidth(const std::string& text, const float maxWidth) {
        if (ImGui::CalcTextSize(text.c_str()).x <= maxWidth) return text;

        constexpr const char* ellipsis = "...";
        const float ellipsisWidth = ImGui::CalcTextSize(ellipsis).x;

        std::string truncated = text;
        while (!truncated.empty() &&
               ImGui::CalcTextSize(truncated.c_str()).x + ellipsisWidth > maxWidth) {
            truncated.pop_back();
        }

        return truncated.empty() ? std::string(ellipsis) : truncated + ellipsis;
    }

    // Relative-path helper shared by ToAssetReference: relative to `base`
    // if the file is actually inside it, else just the bare filename as a
    // safe fallback (never an absolute path leaking into level data). Note
    // this is independent of where the browser lets a texture/sound/script
    // physically live - a file outside its conventional folder is still
    // browsable and usable, it just falls back to a bare-filename
    // reference here instead of a folder-relative one.
    fs::path RelativeOrFallback(const fs::path& absolutePath, const fs::path& base) {
        std::error_code ec;
        const fs::path canonicalBase = fs::weakly_canonical(base, ec);
        if (ec) return absolutePath.filename();

        const fs::path canonicalPath = fs::weakly_canonical(absolutePath, ec);
        if (ec) return absolutePath.filename();

        const fs::path rel = canonicalPath.lexically_relative(canonicalBase);
        if (rel.empty() || *rel.begin() == "..")
            return absolutePath.filename();

        return rel;
    }

    void CopyIntoNameBuffer(char* buffer, const std::size_t bufferSize, const std::string& text) {
        const std::size_t copyLength = std::min(text.size(), bufferSize - 1);
        std::memcpy(buffer, text.data(), copyLength);
        buffer[copyLength] = '\0';
    }

    // --- Name validation, shared by every Create/Rename modal ---------------

    bool IsValidNewFileSystemName(const std::string& name, std::string& outError) {
        if (name.empty()) {
            outError = Loc("editor.asset_browser.error.name_empty");
            return false;
        }

        if (name == "." || name == "..") {
            outError = Loc("editor.asset_browser.error.name_dots");
            return false;
        }

        if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
            outError = Loc("editor.asset_browser.error.name_separators");
            return false;
        }

        static constexpr std::string_view kInvalidChars = "<>:\"|?*";
        for (const unsigned char c : name) {
            if (c < 0x20) {
                outError = Loc("editor.asset_browser.error.name_control_char");
                return false;
            }
            if (kInvalidChars.find(static_cast<char>(c)) != std::string_view::npos) {
                outError = LocFmt("editor.asset_browser.error.name_bad_char", {std::string(1, static_cast<char>(c))});
                return false;
            }
        }

        if (name.back() == ' ' || name.back() == '.') {
            outError = Loc("editor.asset_browser.error.name_trailing");
            return false;
        }

        static constexpr std::array<std::string_view, 22> kReservedWindowsNames = {
            "CON", "PRN", "AUX", "NUL",
            "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
            "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
        };

        const std::string stemUpper = UpperCopy(fs::path(name).stem().string());
        if (std::ranges::find(kReservedWindowsNames, stemUpper) != kReservedWindowsNames.end()) {
            outError = LocFmt("editor.asset_browser.error.name_reserved", {name});
            return false;
        }

        return true;
    }

    // --- Create Folder --------------------------------------------------

    bool TryCreateFolder(const fs::path& destinationDirectory, const std::string& name,
                          fs::path& createdPath, std::string& errorMessage) {
        if (!IsValidNewFileSystemName(name, errorMessage)) return false;

        std::error_code destEc;
        if (!fs::exists(destinationDirectory, destEc) || !fs::is_directory(destinationDirectory, destEc)) {
            errorMessage = Loc("editor.asset_browser.error.destination_missing");
            return false;
        }

        const fs::path destination = destinationDirectory / name;

        std::error_code existsEc;
        if (fs::exists(destination, existsEc)) {
            errorMessage = Loc("editor.asset_browser.error.item_exists");
            return false;
        }

        std::error_code createEc;
        if (!fs::create_directory(destination, createEc) || createEc) {
            errorMessage = createEc ? LocFmt("editor.asset_browser.error.create_folder_reason", {createEc.message()}) : Loc("editor.asset_browser.error.create_folder");
            return false;
        }

        createdPath = destination;
        return true;
    }

    // --- Rename ----------------------------------------------------------

    bool TryRenameEntry(const fs::path& targetPath, const bool targetIsDirectory, const std::string& enteredName,
                         fs::path& newPath, std::string& errorMessage) {
        // The file, or a level inside the folder, may be one being auto saved.
        Editor::WaitForAutoSave();

        if (!IsValidNewFileSystemName(enteredName, errorMessage)) return false;

        std::error_code existsEc;
        if (!fs::exists(targetPath, existsEc)) {
            errorMessage = Loc("editor.asset_browser.error.item_missing");
            return false;
        }

        // Preserve the current extension by default: only files (not
        // folders) have one, and only if the user didn't explicitly type a
        // different one of their own.
        std::string finalName = enteredName;
        if (!targetIsDirectory) {
            const fs::path enteredAsPath(enteredName);
            if (!enteredAsPath.has_extension() && targetPath.has_extension()) {
                finalName += targetPath.extension().string();
            }
        }

        if (finalName == targetPath.filename().string()) {
            newPath = targetPath; // nothing actually changed - a harmless no-op
            return true;
        }

        const fs::path destination = targetPath.parent_path() / finalName;

        // A level renamed to the name of a level in another folder would make
        // that name ambiguous - see LevelSerialization::FindLevelPath.
        if (!targetIsDirectory && destination.extension() == AssetBrowser::kLevelFileExtension) {
            for (const fs::path& existing : LevelSerialization::FindLevelFiles(destination.stem().string())) {
                std::error_code equivEc;
                if (!fs::equivalent(existing, targetPath, equivEc) || equivEc) {
                    errorMessage = Loc("editor.asset_browser.error.level_exists");
                    return false;
                }
            }
        }

        std::error_code destExistsEc;
        if (fs::exists(destination, destExistsEc)) {
            // On case-insensitive filesystems, a pure-case rename (e.g.
            // "Foo.png" -> "foo.png") makes `destination` "exist" as soon
            // as we look it up, even though it's the very file being
            // renamed. Only treat this as a real collision if it resolves
            // to a genuinely different file.
            std::error_code equivEc;
            const bool sameUnderlyingFile = fs::equivalent(destination, targetPath, equivEc) && !equivEc;
            if (!sameUnderlyingFile) {
                errorMessage = Loc("editor.asset_browser.error.item_exists");
                return false;
            }
        }

        std::error_code renameEc;
        fs::rename(targetPath, destination, renameEc);
        if (renameEc) {
            errorMessage = LocFmt("editor.asset_browser.error.rename", {renameEc.message()});
            return false;
        }

        WadAssets::OnRenamed(targetPath, destination);
        newPath = destination;
        return true;
    }

    // --- Delete ------------------------------------------------------------

    bool TryDeleteEntry(const fs::path& targetPath, const bool targetIsDirectory, std::string& errorMessage) {
        // The file, or a level inside the folder, may be one being auto saved.
        Editor::WaitForAutoSave();

        std::error_code existsEc;
        if (!fs::exists(targetPath, existsEc)) {
            errorMessage = Loc("editor.asset_browser.error.item_missing");
            return false;
        }

        std::error_code opEc;
        if (targetIsDirectory) fs::remove_all(targetPath, opEc);
        else fs::remove(targetPath, opEc);

        if (opEc) {
            errorMessage = LocFmt("editor.asset_browser.error.delete", {opEc.message()});
            return false;
        }

        WadAssets::OnDeleted(targetPath);
        return true;
    }

    // --- Move (drag-and-drop within the browser) ----------------------------

    // Moves `sourcePath` into `destinationDirectory`, keeping its filename.
    // Used exclusively for drags that start and end inside this browser -
    // see AssetBrowser::HandleDroppedMove(). ImportExternalFile() above
    // handles the separate case of an OS-level drop from outside the
    // project, and uses the same auto-uniquify convention on a name
    // collision.
    bool TryMoveEntry(const fs::path& sourcePath, const bool sourceIsDirectory,
                       const fs::path& destinationDirectory, fs::path& newPath, std::string& errorMessage) {
        // The file, or a level inside the folder, may be one being auto saved.
        Editor::WaitForAutoSave();

        std::error_code existsEc;
        if (!fs::exists(sourcePath, existsEc)) {
            errorMessage = Loc("editor.asset_browser.error.item_missing");
            return false;
        }

        std::error_code destExistsEc;
        if (!fs::exists(destinationDirectory, destExistsEc) || !fs::is_directory(destinationDirectory, destExistsEc)) {
            errorMessage = Loc("editor.asset_browser.error.destination_missing");
            return false;
        }

        // Dropped back onto the folder that already contains it - a
        // harmless no-op rather than an error, since this is exactly what
        // happens for any drag that starts and ends without actually
        // crossing onto a different folder.
        std::error_code sameParentEc;
        if (fs::equivalent(sourcePath.parent_path(), destinationDirectory, sameParentEc) && !sameParentEc) {
            newPath = sourcePath;
            return true;
        }

        if (sourceIsDirectory) {
            // A folder can never be moved into itself...
            std::error_code selfEc;
            if (fs::equivalent(sourcePath, destinationDirectory, selfEc) && !selfEc) {
                errorMessage = "Can't move a folder into itself.";
                return false;
            }

            // ...or into one of its own subfolders - fs::rename would
            // either fail with a confusing OS error or, on some platforms,
            // corrupt the tree, so this is checked explicitly up front.
            std::error_code sourceCanonEc;
            const fs::path canonicalSource = fs::weakly_canonical(sourcePath, sourceCanonEc);
            if (!sourceCanonEc) {
                std::error_code destCanonEc;
                const fs::path canonicalDestination = fs::weakly_canonical(destinationDirectory, destCanonEc);
                if (!destCanonEc) {
                    const fs::path rel = canonicalDestination.lexically_relative(canonicalSource);
                    if (!rel.empty() && *rel.begin() != "..") {
                        errorMessage = "Can't move a folder into one of its own subfolders.";
                        return false;
                    }
                }
            }
        }

        fs::path destination = destinationDirectory / sourcePath.filename();

        // Same auto-uniquify convention as ImportExternalFile: append
        // " (2)", " (3)", ... on a name collision rather than overwriting
        // or blocking the move behind a confirmation dialog.
        if (sourceIsDirectory)
            for (int suffix = 2; fs::exists(destination); ++suffix)
                destination = destinationDirectory / (sourcePath.filename().string() + " (" + std::to_string(suffix) + ")");
        else {
            const std::string stem = sourcePath.stem().string();
            const std::string ext = sourcePath.extension().string();
            for (int suffix = 2; fs::exists(destination); ++suffix)
                destination = destinationDirectory / (stem + " (" + std::to_string(suffix) + ")" + ext);
        }

        std::error_code renameEc;
        fs::rename(sourcePath, destination, renameEc);
        if (renameEc) {
            errorMessage = LocFmt("editor.asset_browser.error.move", {renameEc.message()});
            return false;
        }

        WadAssets::OnRenamed(sourcePath, destination);
        newPath = destination;
        return true;
    }

    // --- Copy --------------------------------------------------------------

    // Where a copy of `source` goes in `directory`: its own name, or " (2)",
    // " (3)", ... when that's taken. Level names must be free across the whole
    // Assets folder, not just here.
    fs::path FreeCopyPath(const fs::path& directory, const fs::path& source, const bool sourceIsDirectory) {
        fs::path destination = directory / source.filename();

        if (sourceIsDirectory) {
            for (int suffix = 2; fs::exists(destination); ++suffix)
                destination = directory / (source.filename().string() + " (" + std::to_string(suffix) + ")");

            return destination;
        }

        const std::string stem = source.stem().string();
        const std::string ext = source.extension().string();
        const bool isLevel = ext == AssetBrowser::kLevelFileExtension;

        const auto taken = [&] {
            return fs::exists(destination) || (isLevel && !LevelSerialization::FindLevelFiles(destination.stem().string()).empty());
        };

        for (int suffix = 2; taken(); ++suffix)
            destination = directory / (stem + " (" + std::to_string(suffix) + ")" + ext);

        return destination;
    }

    // Copies `sourcePath` into `destinationDirectory`. A copied UI layout gets
    // an ID of its own from UILayouts::Rescan().
    bool TryCopyEntry(const fs::path& sourcePath, const bool sourceIsDirectory,
                       const fs::path& destinationDirectory, fs::path& newPath, std::string& errorMessage) {
        // The file, or a level inside the folder, may be one being auto saved.
        Editor::WaitForAutoSave();

        std::error_code ec;
        if (!fs::exists(sourcePath, ec)) {
            errorMessage = Loc("editor.asset_browser.error.item_missing");
            return false;
        }

        if (!fs::is_directory(destinationDirectory, ec)) {
            errorMessage = Loc("editor.asset_browser.error.destination_missing");
            return false;
        }

        if (sourceIsDirectory) {
            const fs::path rel = fs::weakly_canonical(destinationDirectory, ec).lexically_relative(fs::weakly_canonical(sourcePath, ec));
            if (!rel.empty() && *rel.begin() != "..") {
                errorMessage = "Can't paste a folder into itself.";
                return false;
            }
        }

        const fs::path destination = FreeCopyPath(destinationDirectory, sourcePath, sourceIsDirectory);

        ec.clear();
        if (sourceIsDirectory) fs::copy(sourcePath, destination, fs::copy_options::recursive, ec);
        else fs::copy_file(sourcePath, destination, fs::copy_options::none, ec);

        if (ec) {
            errorMessage = LocFmt("editor.asset_browser.error.copy", {ec.message()});
            std::error_code ignored;
            fs::remove_all(destination, ignored);
            return false;
        }

        WadAssets::OnCopied(sourcePath, destination);

        // Levels in a copied folder would share their names with the originals.
        if (sourceIsDirectory) {
            std::vector<fs::path> copiedLevels;
            for (fs::recursive_directory_iterator it(destination, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_regular_file() && it->path().extension() == AssetBrowser::kLevelFileExtension)
                    copiedLevels.push_back(it->path());

            for (const fs::path& level : copiedLevels) {
                if (LevelSerialization::FindLevelFiles(level.stem().string()).size() < 2) continue;

                std::error_code renameEc;
                fs::rename(level, FreeCopyPath(level.parent_path(), level, false), renameEc);
                if (renameEc) spdlog::error("Asset browser: could not rename copied level {}: {}", level.string(), renameEc.message());
            }
        }

        newPath = destination;
        return true;
    }

    // --- Create Level ------------------------------------------------------

    // Strips a trailing, case-insensitive occurrence of the level extension
    // from `enteredName` (so typing "MyLevel" or "MyLevel.bson" both land on
    // the same file) and appends AssetBrowser::kLevelFileExtension.
    fs::path BuildLevelFileName(const std::string& enteredName) {
        std::string stem = enteredName;
        const std::string ext(AssetBrowser::kLevelFileExtension);

        if (stem.size() >= ext.size()) {
            const std::string tail = stem.substr(stem.size() - ext.size());
            if (LowerCopy(tail) == LowerCopy(ext)) stem.resize(stem.size() - ext.size());
        }

        return fs::path(stem + ext);
    }

    [[nodiscard]] bool CreateLevelAsset(
        const fs::path& destinationDirectory,
        const std::string& levelName,
        fs::path& createdLevelPath,
        std::string& errorMessage
    ) {
        (void)createdLevelPath;

        std::string validationError;
        if (!IsValidNewFileSystemName(levelName, validationError)) {
            errorMessage = validationError;
            return false;
        }

        std::error_code destEc;
        if (!fs::exists(destinationDirectory, destEc) || !fs::is_directory(destinationDirectory, destEc)) {
            errorMessage = Loc("editor.asset_browser.error.destination_missing");
            return false;
        }

        const fs::path fileName = BuildLevelFileName(levelName);
        const fs::path destination = destinationDirectory / fileName;

        // Levels are found by name anywhere under Assets, so the name must be
        // free project-wide, not just in this folder.
        std::error_code existsEc;
        if (fs::exists(destination, existsEc) || !LevelSerialization::FindLevelFiles(destination.stem().string()).empty()) {
            errorMessage = Loc("editor.asset_browser.error.level_exists");
            return false;
        }

        const fs::path newLevelPath = destination;
        Level newLevel{};
        newLevel.name = destination.stem().string();

        newLevel.nextEntityID = 1;
        newLevel.nextSectorID = 0;
        newLevel.nextWallID = 0;

        if (!LevelSerialization::SaveLevelToFile(destination,newLevel)) return false;

        createdLevelPath = destination;
        return true;
    }

    // --- Create File (extensible "New File" submenu) ------------------------

    bool CreateGenericFileAsset(
        const fs::path &destinationDirectory,
        const std::string &fileName,
        fs::path &createdFilePath,
        std::string &errorMessage
    ) {
        std::string validationError;
        if (!IsValidNewFileSystemName(fileName, validationError)) {
            errorMessage = validationError;
            return false;
        }

        std::error_code destEc;
        if (!fs::exists(destinationDirectory, destEc) ||
            !fs::is_directory(destinationDirectory, destEc)) {
            errorMessage = Loc("editor.asset_browser.error.destination_missing");
            return false;
        }

        const fs::path destination = destinationDirectory / fileName;

        std::error_code existsEc;
        if (fs::exists(destination, existsEc)) {
            errorMessage = Loc("editor.asset_browser.error.file_exists");
            return false;
        }

        std::ofstream file(destination, std::ios::binary);
        if (!file.is_open()) {
            errorMessage = Loc("editor.asset_browser.error.create_file");
            return false;
        }

        if (destination.extension() == ".lua") {
            file <<
                R"lua(-- `public` fields show up (and become editable) in the Inspector.
-- The word after `public` is the field's type - see the Tilky scripting
-- docs for the full list (number, int, bool, string, Vector2/3/4, Entity,
-- Behaviour, an engine component name like Rigidbody, enum(...), Key, ...).

public number speed = 200
public Entity target = nil

-- Called once, the first time this script becomes active.
function Start()

end

-- Called every frame.
function Update()
    -- entity is this script's own Entity - every script gets one
    -- automatically, no lookup required.
    -- entity.transform:AddPosition(Vector3(0, 0, speed * GameTime.deltaTime))

    -- Reading an Entity-reference field gives you a real Entity back,
    -- or nil if nothing is assigned in the Inspector.
    -- if target ~= nil then
    --     print(entity.name .. " is looking at " .. target.name)
    -- end
end

-- Called on a fixed timestep, independent of the frame rate - use this for
-- movement/physics-flavoured logic instead of Update().
function FixedUpdate()

end

-- Called when this script's Entity becomes active/inactive.
-- function OnEnable() end
-- function OnDisable() end

-- Called once when this script or its Entity is destroyed.
function OnDestroy()

end
)lua";
        }

        if (LowerCopy(destination.extension().string()) == PostShaders::kExtension) file << PostShaders::NewShaderTemplate();

        if (!file.good()) {
            errorMessage = Loc("editor.asset_browser.error.write_file");
            file.close();

            std::error_code removeEc;
            fs::remove(destination, removeEc);

            return false;
        }

        file.close();

        createdFilePath = destination;
        return true;
    }

    // --- Open Level ----------------------------------------------------------

    // See LevelEntry::OnDoubleClick / AssetBrowser::RequestOpenLevel for how
    // this is reached and where the asset-root containment check happens
    // (it needs AssetBrowser's rootDirectory, so it lives one level up from
    // here rather than in this free function).
    [[nodiscard]] bool OpenLevelAsset(const fs::path& levelPath, std::string& errorMessage) {
        std::error_code existsEc;
        if (!fs::exists(levelPath, existsEc) || existsEc) {
            errorMessage = LocFmt("editor.asset_browser.error.level_missing", {levelPath.string()});
            return false;
        }

        std::error_code regularEc;
        if (!fs::is_regular_file(levelPath, regularEc) || regularEc) {
            errorMessage = LocFmt("editor.asset_browser.error.level_not_file", {levelPath.string()});
            return false;
        }

        // Through the editor, not straight into LevelManager: the editor
        // has to know which level is open, or its next save writes this
        // level's contents under the previous level's name.
        Editor::OpenLevel(levelPath.stem().string());

        return true;
    }

    // --- Extension registry, backing CreateAssetEntry ------------------------

    enum class RegisteredExtensionKind { Texture, Sound, Script, Model, Flipbook, Font, Prefab, UILayout, SectorPreset, Level, SoundBank, Shader, Icon };

    // Extension -> first-class kind. Matching is case-insensitive (see
    // LowerCopy). Add an entry here (and, if it needs behavior beyond just
    // a different AssetKind tag, a case in CreateAssetEntry below) to
    // register a new extension-driven asset type; anything absent from
    // this map still comes back as a GenericFileEntry(AssetKind::Other)
    // rather than being hidden - this is what lets "unknown extensions
    // must still appear" hold in general.
    //
    // Model extensions come from ModelLoader so the browser, the importer
    // and the exporter always agree on what counts as a model.
    const std::unordered_map<std::string, RegisteredExtensionKind> kExtensionRegistry = [] {
        std::unordered_map<std::string, RegisteredExtensionKind> registry = {
            { ".png",  RegisteredExtensionKind::Texture },
            { ".jpg",  RegisteredExtensionKind::Texture },
            { ".jpeg", RegisteredExtensionKind::Texture },
            { ".wav",  RegisteredExtensionKind::Sound   },
            { ".mp3",  RegisteredExtensionKind::Sound   },
            { ".ogg",  RegisteredExtensionKind::Sound   },
            { ".flac", RegisteredExtensionKind::Sound   },
            { ".mid",  RegisteredExtensionKind::Sound   },
            { ".midi", RegisteredExtensionKind::Sound   },
            { ".sf2",  RegisteredExtensionKind::SoundBank },
            { ".sf3",  RegisteredExtensionKind::SoundBank },
            { ".op2",  RegisteredExtensionKind::SoundBank },
            { ".lua",  RegisteredExtensionKind::Script  },
            { std::string(PostShaders::kExtension), RegisteredExtensionKind::Shader },
            { ".ttf",  RegisteredExtensionKind::Font    },
            { ".otf",  RegisteredExtensionKind::Font    },
            { ".svg",  RegisteredExtensionKind::Icon    },
            { std::string(FlipbookIO::kExtension), RegisteredExtensionKind::Flipbook },
            { std::string(Prefab::kExtension), RegisteredExtensionKind::Prefab },
            { std::string(UILayouts::kExtension), RegisteredExtensionKind::UILayout },
            { std::string(SectorPreset::kExtension), RegisteredExtensionKind::SectorPreset },
            { std::string(AssetBrowser::kLevelFileExtension), RegisteredExtensionKind::Level },
        };

        for (const std::string& extension : ModelLoader::SupportedExtensions())
            registry.emplace(extension, RegisteredExtensionKind::Model);

        return registry;
    }();

    // --- Tile visuals, keyed off the entry rather than a bare AssetKind so
    // Level (which has no AssetKind of its own) still gets a distinct look.

    // Models are never rendered into a thumbnail; their tile just names the
    // file type, e.g. ".fbx".
    // Whether a Shader tile is a vertex or a post (fragment) shader: read from
    // the file (PostShaders::KindOf), remembered until its write time changes.
    // The time is looked at once a second per file at most.
    PostShaders::ShaderKind ShaderTileKind(const fs::path& path) {
        struct Cached {
            fs::file_time_type writeTime{};
            PostShaders::ShaderKind kind = PostShaders::ShaderKind::Post;
            Uint64 checkedMs = 0;
        };
        static std::unordered_map<std::string, Cached> cache;

        const std::string key = path.generic_string();
        const Uint64 now = SDL_GetTicks();
        const auto found = cache.find(key);
        if (found != cache.end() && now - found->second.checkedMs < 1000) return found->second.kind;

        std::error_code ec;
        const fs::file_time_type writeTime = fs::last_write_time(path, ec);
        if (found != cache.end() && !ec && writeTime == found->second.writeTime) {
            found->second.checkedMs = now;
            return found->second.kind;
        }

        std::ifstream file(path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const PostShaders::ShaderKind kind = PostShaders::KindOf(text);
        cache[key] = {writeTime, kind, now};
        return kind;
    }

    bool IsVertexShaderTile(const AssetEntry& entry) {
        return entry.GetAssetKind() == AssetKind::Shader && ShaderTileKind(entry.GetPath()) == PostShaders::ShaderKind::Vertex;
    }

    std::string EntryVisualTag(const AssetEntry& entry) {
        if (entry.GetType() == AssetEntryType::Level) return "lvl";

        switch (entry.GetAssetKind()) {
            case AssetKind::Sound: return LowerCopy(entry.GetPath().extension().string()).substr(1);
            case AssetKind::Script: return "lua";
            case AssetKind::Model: return LowerCopy(entry.GetPath().extension().string());
            case AssetKind::Flipbook: return "fpk";
            case AssetKind::Prefab: return "prefab";
            case AssetKind::UILayout: return "ui layout";
            case AssetKind::SectorPreset: return "preset";
            case AssetKind::Font: return LowerCopy(entry.GetPath().extension().string());
            case AssetKind::SoundBank: return LowerCopy(entry.GetPath().extension().string()).substr(1);
            case AssetKind::Shader: return IsVertexShaderTile(entry) ? "vertex" : "fragment";
            case AssetKind::Icon: return "svg";
            default: return "file";
        }
    }

    // Font Awesome glyph for a tile without a thumbnail.
    const char* EntryIcon(const AssetEntry& entry) {
        if (entry.GetType() == AssetEntryType::Level) return ICON_FA_MAP;

        switch (entry.GetAssetKind()) {
            case AssetKind::Sound: return ICON_FA_FILE_AUDIO;
            case AssetKind::Script: return ICON_FA_FILE_CODE;
            case AssetKind::Model: return ICON_FA_CUBE;
            case AssetKind::Flipbook: return ICON_FA_FILM;
            case AssetKind::Prefab: return ICON_FA_CUBES;
            case AssetKind::UILayout: return ICON_FA_LAYER_GROUP;
            case AssetKind::SectorPreset: return ICON_FA_VECTOR_SQUARE;
            case AssetKind::Font: return ICON_FA_FONT;
            case AssetKind::SoundBank: return ICON_FA_GUITAR;
            // Corners for a vertex shader, colours for a post (fragment) one.
            case AssetKind::Shader: return IsVertexShaderTile(entry) ? ICON_FA_DRAW_POLYGON : ICON_FA_PALETTE;
            case AssetKind::Icon: return ICON_FA_IMAGE;
            default: return ICON_FA_FILE;
        }
    }

    ImU32 EntryTileTint(const AssetEntry& entry) {
        if (entry.GetType() == AssetEntryType::Level) return IM_COL32(90, 60, 110, 255);

        switch (entry.GetAssetKind()) {
            case AssetKind::Sound: return IM_COL32(45, 70, 90, 255);
            case AssetKind::Script: return IM_COL32(55, 80, 55, 255);
            case AssetKind::Model: return IM_COL32(95, 70, 45, 255);
            case AssetKind::Flipbook: return IM_COL32(100, 55, 75, 255);
            case AssetKind::Prefab: return IM_COL32(45, 85, 95, 255);
            case AssetKind::UILayout: return IM_COL32(70, 90, 50, 255);
            case AssetKind::SectorPreset: return IM_COL32(95, 80, 40, 255);
            case AssetKind::Font: return IM_COL32(85, 85, 45, 255);
            case AssetKind::SoundBank: return IM_COL32(45, 60, 100, 255);
            case AssetKind::Shader: return IsVertexShaderTile(entry) ? IM_COL32(40, 80, 95, 255) : IM_COL32(90, 50, 95, 255);
            case AssetKind::Icon: return IM_COL32(95, 60, 45, 255);
            default: return IM_COL32(60, 60, 65, 255);
        }
    }
}

// ============================================================================
// Text Editor
// ============================================================================
namespace {
    // How long typing has to pause before the script is checked for errors.
    constexpr double kSyntaxCheckDelay = 0.5;
    // How often the project's files are rescanned for script/level/sound names.
    constexpr double kProjectScanInterval = 3.0;
    constexpr int kAutocompleteRows = 12;

    TextEditor::PaletteIndex PaletteIndexOf(const ScriptIntellisense::ColorRole role) {
        using R = ScriptIntellisense::ColorRole;
        using P = TextEditor::PaletteIndex;
        switch (role) {
            case R::Keyword: return P::Keyword;
            case R::Number: return P::Number;
            case R::String: return P::String;
            case R::Punctuation: return P::Punctuation;
            case R::Identifier: return P::Identifier;
            case R::KnownIdentifier: return P::KnownIdentifier;
            case R::Comment: return P::Comment;
            case R::MultiLineComment: return P::MultiLineComment;
            case R::Local: return P::Local;
            case R::Parameter: return P::Parameter;
            case R::Function: return P::Function;
            case R::Field: return P::Field;
            case R::Directive: return P::Preprocessor;
            default: return P::Default;
        }
    }

    // The short label beside a suggestion.
    const char* ItemKindLabel(const ScriptIntellisense::ItemKind kind, const bool shader) {
        using K = ScriptIntellisense::ItemKind;
        if (shader) {
            switch (kind) {
                case K::Field: return "uniform";
                case K::Global: return "built-in";
                case K::Other: return "macro";
                case K::Type: return "type";
                default: break;
            }
        }
        switch (kind) {
            case K::Keyword: return "keyword";
            case K::Local: return "local";
            case K::Parameter: return "param";
            case K::Function: return "function";
            case K::Field: return "field";
            case K::Type: return "type";
            case K::Global: return "global";
            case K::EngineFunction: return "function";
            case K::Callback: return "callback";
            case K::Property: return "property";
            case K::Method: return "method";
            case K::EnumValue: return "enum";
            case K::Tag: return "tag";
            case K::Script: return "script";
            case K::Level: return "level";
            case K::Sound: return "sound";
            case K::Directive: return "directive";
            case K::Define: return "define";
            default: return "";
        }
    }
}

bool AssetBrowser::IsPlainTextFile(const std::filesystem::path& path) {
    const std::string extension = LowerCopy(path.extension().string());
    return extension == ".txt" || extension == ".md" || extension == ".json";
}

void AssetBrowser::RequestOpenScript(const std::filesystem::path& absolutePath) {
    OpenScriptDocument(absolutePath, true);
}

void AssetBrowser::OpenScriptDocument(const std::filesystem::path& absolutePath, const bool dockBesideLast) {
    if (!IsPathWithinRoot(absolutePath)) {
        lastOperationError = LocFmt("editor.asset_browser.error.file_outside_root", {absolutePath.string()});
        return;
    }

    // Already open: bring its window (or tab) to the front.
    for (const std::unique_ptr<ScriptDocument>& open : scriptDocuments) {
        std::error_code ec;
        if (open->openScriptPath == absolutePath || fs::equivalent(open->openScriptPath, absolutePath, ec)) {
            open->focusWindow = true;
            lastOperationError.clear();
            return;
        }
    }

    const bool isLua = LowerCopy(absolutePath.extension().string()) == ".lua";
    const bool isShader = PostShaders::IsShaderPath(absolutePath.generic_string());

    if (!isLua && !isShader && !IsPlainTextFile(absolutePath)) {
        lastOperationError = Loc("editor.asset_browser.error.not_text_file");
        return;
    }

    std::ifstream file(absolutePath, std::ios::binary);
    if (!file.is_open()) {
        lastOperationError =
            LocFmt("editor.asset_browser.error.open_file", {absolutePath.string()});
        return;
    }

    const std::string contents{
        std::istreambuf_iterator<char>{file},
        std::istreambuf_iterator<char>{}
    };

    auto created = std::make_unique<ScriptDocument>();
    ScriptDocument& document = *created;
    document.scriptEditor.SetPalette(scriptPalette);

    // Scripts are colored from their ScriptIntellisense analysis (the
    // language definition only supplies the hover tooltips), plain text not
    // at all. The colorizer runs inside Render(), but points `doc` at its own
    // document anyway.
    if (isLua) {
        document.scriptEditor.SetLanguageDefinition(ScriptLanguageDefinition());
        document.scriptEditor.SetExternalColorizer([this, target = &document] {
            ScriptDocument* const previous = doc;
            doc = target;
            CurrentScriptAnalysis();
            doc = previous;
        });
    } else if (isShader) {
        document.scriptEditor.SetLanguageDefinition(ShaderLanguageDefinition());
        document.scriptEditor.SetExternalColorizer({});
    } else {
        document.scriptEditor.SetLanguageDefinition(TextEditor::LanguageDefinition());
        document.scriptEditor.SetExternalColorizer({});
    }
    document.scriptEditor.SetColorizerEnable(isLua || isShader);

    document.openFileIsLua = isLua;
    document.openFileIsShader = isShader;
    document.openScriptPath = absolutePath;
    document.windowName = "###TilkyScript:" + absolutePath.generic_string();
    document.dockBesideLast = dockBesideLast;
    document.focusWindow = dockBesideLast;

    document.scriptEditor.SetText(contents);
    document.scriptEditor.SetErrorMarkers({});

    document.syntaxScheduledVersion = document.scriptEditor.GetTextVersion();
    document.syntaxCheckDueTime = isLua || isShader ? 0.0 : -1.0; // check a script right away

    scriptDocuments.push_back(std::move(created));
    SaveOpenScriptList();
    lastOperationError.clear();
}

void AssetBrowser::SetScriptEditorPalette(const TextEditor::Palette& palette) {
    scriptPalette = palette;
    for (const std::unique_ptr<ScriptDocument>& open : scriptDocuments) open->scriptEditor.SetPalette(palette);
}

void AssetBrowser::CloseScriptDocument(ScriptDocument& document) {
    document.closeNow = true;
}

void AssetBrowser::SaveOpenScriptList() const {
    if (openScriptsFile.empty()) return;

    std::ofstream out(openScriptsFile, std::ios::trunc);
    for (const std::unique_ptr<ScriptDocument>& open : scriptDocuments) {
        if (open->closeNow) continue;
        out << open->openScriptPath.lexically_normal().lexically_relative(rootDirectory.lexically_normal()).generic_string() << '\n';
    }
    if (!out) spdlog::error("Script editor: failed to save the open scripts to {}", openScriptsFile.string());
}

void AssetBrowser::RestoreOpenScripts() {
    const fs::path file = rootDirectory.parent_path() / "OpenScripts.txt";
    if (file == openScriptsFile) return; // same project: already restored

    std::vector<std::string> relative;
    {
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) relative.push_back(line);
        }
    }

    // Set first: opening each one saves the list again. Files gone since are dropped.
    openScriptsFile = file;
    for (const std::string& line : relative) {
        const fs::path path = (rootDirectory / fs::path(line)).lexically_normal();
        std::error_code ec;
        if (fs::is_regular_file(path, ec)) OpenScriptDocument(path, false);
    }
    SaveOpenScriptList();
    lastOperationError.clear();
}

void AssetBrowser::SaveOpenScript() {
    if (doc->openScriptPath.empty()) return;

    std::ofstream file(doc->openScriptPath, std::ios::binary | std::ios::trunc);

    if (!file.is_open()) {
        lastOperationError = LocFmt("editor.asset_browser.error.save_file", {doc->openScriptPath.string()});
        return;
    }

    file << doc->scriptEditor.GetText();

    if (!file.good()) {
        lastOperationError = LocFmt("editor.asset_browser.error.write_failed", {doc->openScriptPath.string()});
        return;
    }

    doc->scriptEditorDirty = false;
    lastOperationError.clear();

    // Whatever runs this shader compiles it again.
    if (doc->openFileIsShader) PostShaders::NotifySourceSaved(ToAssetReference(doc->openScriptPath, AssetKind::Shader));
}

void AssetBrowser::DrawTextEditorWindow(ImFont* scriptEditorFont) {
    // By index: nothing drawn here opens another document, but stay safe if it ever does.
    for (std::size_t i = 0; i < scriptDocuments.size(); ++i) DrawScriptDocument(*scriptDocuments[i], scriptEditorFont);

    const std::size_t closed = std::erase_if(scriptDocuments, [this](const std::unique_ptr<ScriptDocument>& open) {
        if (!open->closeNow) return false;
        if (lastFocusedDocument == open.get()) lastFocusedDocument = nullptr;
        return true;
    });
    if (closed > 0) SaveOpenScriptList();
}

void AssetBrowser::DrawScriptDocument(ScriptDocument& document, ImFont* scriptEditorFont) {
    doc = &document;

    std::string title = doc->openScriptPath.filename().string();

    if (doc->scriptEditorDirty) title += " *";

    // "###" (not "##") pins the window's ID to the fixed suffix alone.
    // With plain "##", ImGui still hashes the text before it into the ID -
    // so toggling the " *" dirty marker (on the very first edit, and again
    // on every save) made this look like a BRAND NEW window each time,
    // resetting it to its ImGuiCond_FirstUseEver size/position and
    // stealing focus. That's what made the editor appear to randomly
    // resize itself and lose focus while typing/saving. The suffix holds
    // the file's path, so every open file is a window of its own.
    title += doc->windowName;

    ImGui::SetNextWindowSize(ImVec2(800.0f, 600.0f),ImGuiCond_FirstUseEver);

    // A file just opened from the browser goes in as a tab beside the
    // script window used last. That one floating on its own gets a dock
    // node of its own first, where it is, holding both.
    if (doc->dockBesideLast) {
        doc->dockBesideLast = false;
        const ScriptDocument* last = lastFocusedDocument;
        if (last != nullptr && last != doc && !last->closeNow) {
            if (last->dockId != 0) {
                ImGui::SetNextWindowDockID(last->dockId, ImGuiCond_Always);
            } else if (last->windowSize.x > 0.0f) {
                const ImGuiID node = ImGui::DockBuilderAddNode(0, ImGuiDockNodeFlags_None);
                ImGui::DockBuilderSetNodePos(node, last->windowPos);
                ImGui::DockBuilderSetNodeSize(node, last->windowSize);
                ImGui::DockBuilderDockWindow(last->windowName.c_str(), node);
                ImGui::DockBuilderDockWindow(doc->windowName.c_str(), node);
                ImGui::DockBuilderFinish(node);
            }
        }
    }

    if (doc->focusWindow) {
        ImGui::SetNextWindowFocus();
        doc->focusWindow = false;
    }

    bool windowOpen = true;
    const bool windowVisible = ImGui::Begin(title.c_str(), &windowOpen, ImGuiWindowFlags_MenuBar);
    doc->dockId = ImGui::GetWindowDockID();
    doc->windowPos = ImGui::GetWindowPos();
    doc->windowSize = ImGui::GetWindowSize();

    // The close button: unsaved changes ask first (the window comes to the
    // front for that, in case it was a tab in the background).
    if (!windowOpen) {
        if (doc->scriptEditorDirty) {
            doc->confirmClose = true;
            doc->focusWindow = true;
        } else {
            CloseScriptDocument(*doc);
        }
    }

    if (!windowVisible) {
        ImGui::End();
        doc = nullptr;
        return;
    }

    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || lastFocusedDocument == nullptr) lastFocusedDocument = doc;

    bool saveRequested = false;

    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu(Loc("editor.asset_browser.script.menu.file").c_str())) {
            if (ImGui::MenuItem(Loc("editor.asset_browser.script.menu.save").c_str(), "Ctrl+S", false, doc->scriptEditorDirty)) saveRequested = true;

            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu(Loc("editor.asset_browser.script.menu.edit").c_str())) {
            if (ImGui::MenuItem(Loc("editor.asset_browser.script.menu.toggle_comment").c_str(), "Ctrl+/", false, doc->openFileIsLua || doc->openFileIsShader)) ToggleLineComment();
            if (ImGui::MenuItem(Loc("editor.asset_browser.script.menu.duplicate_line").c_str(), "Ctrl+D")) DuplicateCurrentLine();
            ImGui::Separator();
            if (ImGui::MenuItem(Loc("editor.asset_browser.script.menu.find").c_str(), "Ctrl+F")) OpenFind(false);
            if (ImGui::MenuItem(Loc("editor.asset_browser.script.menu.replace").c_str(), "Ctrl+H", false, !doc->scriptEditor.IsReadOnly())) OpenFind(true);

            ImGui::EndMenu();
        }

        DrawColorsMenu();

        ImGui::EndMenuBar();
    }

    const bool windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    ImGuiIO& io = ImGui::GetIO();

    // Keys meant for the code, not for the Find bar's fields.
    const bool codeFocused = windowFocused && !doc->findFieldActive;

    // Another window has the keyboard: this one's popups close, so they
    // can't take its Enter, Tab or Escape.
    if (!codeFocused) {
        doc->autocompleteActive = false;
        doc->autocompleteManual = false;
        doc->signatureHelpOpen = false;
    }

    // Find (Ctrl+F), Replace (Ctrl+H), next / previous match (F3 / Shift+F3).
    if (windowFocused && io.KeyCtrl && !io.KeyAlt && !io.KeyShift) {
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) OpenFind(false);
        else if (ImGui::IsKeyPressed(ImGuiKey_H, false) && !doc->scriptEditor.IsReadOnly()) OpenFind(true);
    }
    if (windowFocused && !io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_F3)) {
        UpdateFindMatches();
        FindNext(io.KeyShift);
    }

    // While the autocomplete popup is up, Tab/Enter/Up/Down/Escape are
    // reserved for accepting/navigating/dismissing the suggestion list
    // instead of their usual editor meaning (indent/newline/move cursor).
    // Disabling the editor's own keyboard handling for just this frame,
    // only when one of those keys is actually pressed, keeps every other
    // key (typed characters, Backspace, Ctrl+Z, ...) flowing through to
    // the editor as normal while the popup is open.
    bool autocompleteAccept = false;
    bool autocompleteDismiss = false;
    int autocompleteNavDelta = 0;
    bool autocompleteClickPending = false;

    // Ctrl+Space opens the suggestion list, Ctrl+Shift+Space the parameter
    // hints. The space itself must not reach the editor.
    bool manualSuggestions = false;
    bool manualHints = false;

    const bool openFileIsCode = doc->openFileIsLua || doc->openFileIsShader;

    if (openFileIsCode && codeFocused && io.KeyCtrl && !io.KeyAlt) {
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) (io.KeyShift ? manualHints : manualSuggestions) = true;
        // The space can arrive a frame apart from the key press.
        for (int i = io.InputQueueCharacters.Size - 1; i >= 0; --i)
            if (io.InputQueueCharacters[i] == ' ') io.InputQueueCharacters.erase(io.InputQueueCharacters.Data + i);
    }

    // Escape closes the suggestion list first, then the parameter hints.
    if (!doc->autocompleteActive && doc->signatureHelpOpen && codeFocused && ImGui::IsKeyPressed(ImGuiKey_Escape)) doc->signatureHelpOpen = false;
    // Then the Find bar.
    else if (!doc->autocompleteActive && doc->findOpen && codeFocused && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) CloseFind();

    if (doc->autocompleteActive) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) autocompleteDismiss = true;
        else if (ImGui::IsKeyPressed(ImGuiKey_Tab) || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
                 ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) autocompleteAccept = true;
        else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) autocompleteNavDelta = 1;
        else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) autocompleteNavDelta = -1;

        if (autocompleteAccept || autocompleteDismiss || autocompleteNavDelta != 0)
            doc->scriptEditor.SetHandleKeyboardInputs(false);

        // Keyboard navigation would otherwise scroll the code view with
        // Up/Down (ImGui's fallback scroll for a window with no navigable
        // items), so the code moves while the list selection does. Nav reads
        // only unowned keys; owning them here (read again at the start of
        // next frame's NewFrame) keeps them for the list. IsKeyPressed()
        // above uses owner Any, so it still sees them.
        const ImGuiID arrowOwner = ImGui::GetID("##AutocompleteArrows");
        ImGui::SetKeyOwner(ImGuiKey_UpArrow, arrowOwner);
        ImGui::SetKeyOwner(ImGuiKey_DownArrow, arrowOwner);
    }

    // Same idea for the mouse: a click landing inside where the popup was
    // last drawn (see DrawAutocompletePopup(), which sets
    // autocompletePopupMin/Max) must not ALSO be treated by the editor as
    // "click to move the cursor here" - TextEditor::HandleMouseInputs() has
    // no awareness of the popup at all (it's drawn on the foreground draw
    // list, not a window, precisely so it can't fight the editor for
    // keyboard focus/Z-order - see DrawAutocompletePopup()'s comment), so
    // without this it would reposition the cursor to wherever the popup
    // visually sits and then AcceptAutocomplete() would insert the
    // suggestion at that wrong location instead of the word being typed.
    // Using LAST frame's rect is a one-frame-stale approximation (the
    // popup's exact position for THIS frame isn't known until after
    // Render(), since it follows the caret) - close enough in practice,
    // since the popup barely moves between two consecutive frames.
    // The mouse wheel over the suggestion list scrolls the list. Owning the
    // wheel keeps ImGui from also scrolling the code behind it; ImGui reads
    // the owner at the start of the next frame and then drops it, so it has
    // to be taken again every frame the mouse is over the list.
    const ImGuiID wheelOwner = ImGui::GetID("##AutocompleteWheel");

    if (doc->autocompleteActive) {
        const ImVec2 mousePos = io.MousePos;
        const bool mouseInsidePopup =
            mousePos.x >= doc->autocompletePopupMin.x && mousePos.x <= doc->autocompletePopupMax.x &&
            mousePos.y >= doc->autocompletePopupMin.y && mousePos.y <= doc->autocompletePopupMax.y;

        if (mouseInsidePopup) {
            doc->scriptEditor.SetHandleMouseInputs(false);

            ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, wheelOwner);
            if (io.MouseWheel != 0.0f) {
                const int rowsPerNotch = 3;
                const int delta = static_cast<int>(std::lround(-io.MouseWheel * static_cast<float>(rowsPerNotch)));
                doc->autocompleteFirstVisible += delta != 0 ? delta : (io.MouseWheel > 0.0f ? -1 : 1);
            }

            // Also keep this frame from re-deriving the suggestion list
            // below (see the UpdateAutocomplete() call further down): the
            // swallow above is only a one-frame-stale approximation, so a
            // click can still slip through and let the editor move the
            // text cursor to wherever the popup happens to be drawn over.
            // Re-deriving from that unexpectedly-moved cursor could
            // deactivate the popup before DrawAutocompletePopup() ever
            // gets a chance to hit-test the click itself, silently
            // swallowing it instead of accepting the clicked suggestion.
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) autocompleteClickPending = true;
        }
    }

    // Auto-close bracket/quote pairs, part 1: "type over" an existing
    // matching closer instead of inserting a duplicate one right next to
    // it. Checked (and, if it applies, swallowed) BEFORE Render() sees the
    // keystroke, since fixing it up afterward would leave a real duplicate
    // character sitting in the undo history for a moment.
    // `typedChars` is a copy of this frame's raw input, taken before
    // Render() consumes and clears the real queue - part 2 (auto-inserting
    // a closer for a freshly-typed opener) reads it again after Render().
    const std::vector<ImWchar> typedChars(io.InputQueueCharacters.begin(), io.InputQueueCharacters.end());
    bool autoCloseHandled = false;

    // Bracket/quote pairing is for code only: in prose an apostrophe
    // ("don't") would get a stray closing quote.
    if (openFileIsCode && codeFocused && typedChars.size() == 1 && !doc->scriptEditor.IsReadOnly() && !doc->scriptEditor.HasSelection()) {
        static const std::unordered_set<ImWchar> kClosers = {')', ']', '}', '"', '\''};
        // GLSL has no strings: quotes there are left alone.
        const bool isQuote = typedChars[0] == '"' || typedChars[0] == '\'';

        if (kClosers.contains(typedChars[0]) && !(isQuote && doc->openFileIsShader)) {
            const TextEditor::Coordinates cursor = doc->scriptEditor.GetCursorPosition();
            const std::string line = doc->scriptEditor.GetCurrentLineText();
            const int col = std::clamp(cursor.mColumn, 0, static_cast<int>(line.size()));

            if (col < static_cast<int>(line.size()) && line[col] == static_cast<char>(typedChars[0])) {
                io.InputQueueCharacters.resize(0); // don't let Render() also insert this keystroke
                doc->scriptEditor.MoveRight(1, false, false);
                autoCloseHandled = true;
            }
        }
    }

    // Ctrl+Backspace / Ctrl+Delete: delete a whole word instead of one
    // character. The editor's own keyboard handling only fires Backspace/
    // Delete when Ctrl is NOT held, so this can't double up with it.
    // MoveLeft/MoveRight's word-boundary mode is the same logic Ctrl+Left/
    // Ctrl+Right already use to jump by word.
    bool deleteWordLeft = false;
    bool deleteWordRight = false;

    if (codeFocused && !doc->scriptEditor.IsReadOnly() && io.KeyCtrl && !io.KeyShift && !io.KeyAlt) {
        deleteWordLeft = ImGui::IsKeyPressed(ImGuiKey_Backspace);
        deleteWordRight = ImGui::IsKeyPressed(ImGuiKey_Delete);

        if (ImGui::IsKeyPressed(ImGuiKey_Slash)) { if (openFileIsCode) ToggleLineComment(); }
        else if (ImGui::IsKeyPressed(ImGuiKey_D)) DuplicateCurrentLine();
    }

    // The Find bar sits above the code.
    DrawFindBar();

    if (scriptEditorFont != nullptr) [[likely]] ImGui::PushFont(scriptEditorFont);

    const float statusBarHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    // The Problems panel sits between the code and the status bar while there are errors.
    const bool showProblems = openFileIsCode && doc->problemsPanelOpen && !doc->syntaxErrors.empty();
    const float problemsHeight = showProblems ? ProblemsPanelHeight() : 0.0f;
    const ImVec2 editorSize(ImGui::GetContentRegionAvail().x,
                            std::max(ImGui::GetTextLineHeight() * 3.0f, ImGui::GetContentRegionAvail().y - statusBarHeight - problemsHeight));

    // A Problems entry was clicked: the code takes the keyboard again.
    if (doc->focusCodeNextFrame) {
        ImGui::SetNextWindowFocus();
        doc->focusCodeNextFrame = false;
    }

    // Every match of the Find bar is highlighted, the selected one brighter.
    std::vector<TextEditor::Highlight> highlights;
    if (doc->findOpen) {
        UpdateFindMatches();
        const int current = CurrentFindMatch();
        highlights.reserve(doc->findMatches.size());
        for (int i = 0; i < static_cast<int>(doc->findMatches.size()); ++i) {
            const ScriptDocument::FindMatch& match = doc->findMatches[i];
            highlights.push_back({FindCoordinatesOf(match.begin), FindCoordinatesOf(match.end),
                                  i == current ? IM_COL32(255, 190, 60, 150) : IM_COL32(255, 190, 60, 70)});
        }
    }
    doc->scriptEditor.SetHighlights(std::move(highlights));

    doc->scriptEditor.Render("##LuaCodeEditor", editorSize, false);
    if (scriptEditorFont != nullptr) [[likely]] ImGui::PopFont();

    doc->scriptEditor.SetHandleKeyboardInputs(true);
    doc->scriptEditor.SetHandleMouseInputs(true);

    if (doc->scriptEditor.IsTextChanged()) doc->scriptEditorDirty = true;

    // Auto-close bracket/quote pairs, part 2: a freshly-typed opener gets
    // its closer inserted right after it, with the cursor left sitting
    // between the pair - unless part 1 above already fully handled this
    // exact keystroke as a type-over (relevant for quotes, which are their
    // own opener AND closer).
    if (openFileIsCode && !autoCloseHandled && codeFocused && typedChars.size() == 1 && !doc->scriptEditor.IsReadOnly()) {
        static const std::unordered_map<ImWchar, char> kOpenToClose = {
            {'(', ')'}, {'[', ']'}, {'{', '}'}, {'"', '"'}, {'\'', '\''},
        };
        const bool typedQuote = typedChars[0] == '"' || typedChars[0] == '\'';

        if (const auto it = kOpenToClose.find(typedChars[0]); it != kOpenToClose.end() && !(typedQuote && doc->openFileIsShader)) {
            const TextEditor::Coordinates cursor = doc->scriptEditor.GetCursorPosition();
            const std::string line = doc->scriptEditor.GetCurrentLineText();
            const int col = std::clamp(cursor.mColumn, 0, static_cast<int>(line.size()));
            const char nextChar = col < static_cast<int>(line.size()) ? line[col] : '\0';

            // Don't auto-close a quote immediately before an identifier
            // character - most likely an apostrophe/quote inside existing
            // text rather than the start of a new string literal.
            const bool isQuote = typedChars[0] == '"' || typedChars[0] == '\'';
            const bool nextIsWordChar = std::isalnum(static_cast<unsigned char>(nextChar)) != 0 || nextChar == '_';

            if (!(isQuote && nextIsWordChar)) {
                doc->scriptEditor.InsertText(std::string(1, it->second));
                doc->scriptEditor.MoveLeft(1, false, false);
                doc->scriptEditorDirty = true;
            }
        }
    }

    if (deleteWordLeft) {
        // Backspace() is private on TextEditor; Delete() is public and,
        // like Backspace(), just removes whatever's currently selected -
        // equivalent once MoveLeft has already made the word the selection.
        if (!doc->scriptEditor.HasSelection()) doc->scriptEditor.MoveLeft(1, true, true);
        doc->scriptEditor.Delete();
        doc->scriptEditorDirty = true;
    } else if (deleteWordRight) {
        if (!doc->scriptEditor.HasSelection()) doc->scriptEditor.MoveRight(1, true, true);
        doc->scriptEditor.Delete();
        doc->scriptEditorDirty = true;
    }

    if (autocompleteNavDelta != 0 && !doc->autocompleteItems.empty()) {
        const int count = static_cast<int>(doc->autocompleteItems.size());
        doc->autocompleteSelectedIndex = (doc->autocompleteSelectedIndex + autocompleteNavDelta + count) % count;
        doc->autocompleteScrollToSelection = true;
    }

    // Typing or moving the cursor ends an Escape dismissal.
    if (doc->scriptEditor.IsTextChanged() || doc->scriptEditor.IsCursorPositionChanged()) doc->autocompleteSuppressed = false;

    if (autocompleteDismiss) {
        doc->autocompleteActive = false;
        doc->autocompleteManual = false;
        doc->autocompleteSuppressed = true;
    } else if (autocompleteAccept && !doc->autocompleteItems.empty()) {
        AcceptAutocomplete(doc->autocompleteSelectedIndex);
    } else if (manualSuggestions) {
        doc->autocompleteSuppressed = false;
        UpdateAutocomplete(true);
        doc->autocompleteManual = doc->autocompleteActive;
    } else if (openFileIsCode && autocompleteNavDelta == 0 && !autocompleteClickPending &&
               ((!doc->autocompleteActive && !doc->autocompleteSuppressed) || doc->scriptEditor.IsTextChanged() || doc->scriptEditor.IsCursorPositionChanged())) {
        // Only re-derive suggestions from the buffer when something that
        // should actually invalidate the current list happened: the text
        // changed, the cursor moved for a reason other than interacting
        // with the popup (see autocompleteClickPending above), or the
        // popup isn't showing yet. UpdateAutocomplete() always resets
        // autocompleteSelectedIndex back to 0 and rebuilds
        // autocompleteMatches from scratch - calling it on every frame
        // that merely wasn't itself a nav keypress (which is most frames:
        // holding an arrow key between OS key-repeat pulses, the mouse
        // sitting still over a suggestion, ...) undid the selection change
        // applied two lines above almost as soon as it happened, which is
        // why arrow-key navigation looked like it did nothing.
        UpdateAutocomplete(doc->autocompleteManual);
        if (!doc->autocompleteActive) doc->autocompleteManual = false;
    }

    // Parameter hints open on a typed '(' or ',' (or Ctrl+Shift+Space) and
    // follow the cursor until it leaves the call.
    if (openFileIsCode) {
        const bool typedOpener = codeFocused && std::ranges::any_of(typedChars, [](const ImWchar c) { return c == '(' || c == ','; });
        if (manualHints || typedOpener || doc->signatureHelpOpen) {
            UpdateSignatureHelp();
            doc->signatureHelpOpen = doc->signatureHelp.has_value();
        }
    } else {
        doc->signatureHelpOpen = false;
    }

    if (doc->autocompleteActive) DrawAutocompletePopup();
    if (doc->signatureHelpOpen) DrawSignatureHelp();

    // Syntax check once typing has paused for a moment.
    if (doc->openFileIsLua || doc->openFileIsShader) {
        if (doc->scriptEditor.GetTextVersion() != doc->syntaxScheduledVersion) {
            doc->syntaxScheduledVersion = doc->scriptEditor.GetTextVersion();
            doc->syntaxCheckDueTime = ImGui::GetTime() + kSyntaxCheckDelay;
        }
        if (doc->syntaxCheckDueTime >= 0.0 && ImGui::GetTime() >= doc->syntaxCheckDueTime) {
            doc->syntaxCheckDueTime = -1.0;
            CheckScriptSyntax();
        }
        TakeTypeCheckResult();
    }

    if (windowFocused && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S)) saveRequested = true;

    if (saveRequested) SaveOpenScript();

    if (showProblems && !doc->syntaxErrors.empty()) DrawProblemsPanel(problemsHeight);
    else ImGui::Separator();

    const TextEditor::Coordinates statusCursor = doc->scriptEditor.GetCursorPosition();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled(
        Loc("editor.asset_browser.script.status").c_str(),
        statusCursor.mLine + 1,
        statusCursor.mColumn + 1,
        doc->scriptEditor.GetTotalLines(),
        Loc(doc->scriptEditorDirty ? "editor.asset_browser.script.unsaved" : "editor.asset_browser.script.saved").c_str()
    );

    if (openFileIsCode && !doc->syntaxErrors.empty()) {
        // The error count opens and closes the Problems panel.
        ImGui::SameLine();
        // Either all errors or all warnings: types are only checked without errors.
        const int count = static_cast<int>(doc->syntaxErrors.size());
        const bool warnings = doc->syntaxErrors.front().warning;
        const std::string label = std::string(warnings ? ICON_FA_TRIANGLE_EXCLAMATION " " : ICON_FA_CIRCLE_XMARK " ") +
            (count == 1 ? Loc(warnings ? "editor.script_editor.warnings_one" : "editor.script_editor.problems_one")
                        : LocFmt(warnings ? "editor.script_editor.warnings_many" : "editor.script_editor.problems_many", {std::to_string(count)})) +
            " " + (doc->problemsPanelOpen ? ICON_FA_CHEVRON_DOWN : ICON_FA_CHEVRON_UP) + "###ProblemsToggle";

        const ImVec4 color = warnings ? ImVec4(1.0f, 0.78f, 0.35f, 1.0f) : ImVec4(1.0f, 0.42f, 0.42f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        if (ImGui::Button(label.c_str())) doc->problemsPanelOpen = !doc->problemsPanelOpen;
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Loc("editor.script_editor.problems_toggle_tooltip").c_str());

        // With the panel closed, the first error stays readable here.
        if (!doc->problemsPanelOpen) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            char error[512];
            std::snprintf(error, sizeof(error), Localisation::Get("editor.script_editor.error_status").c_str(),
                          doc->syntaxErrors.front().line, doc->syntaxErrors.front().message.c_str());
            ImGui::TextColored(color, "%s", error);
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40.0f);
                ImGui::TextUnformatted(error);
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
            if (ImGui::IsItemClicked()) GoToProblem(doc->syntaxErrors.front());
        }
    }

    // Closing with unsaved changes.
    if (doc->confirmClose) {
        ImGui::OpenPopup("###UnsavedScript");
        doc->confirmClose = false;
    }
    if (ImGui::BeginPopupModal((Loc("editor.script_editor.unsaved.title") + "###UnsavedScript").c_str(), nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(LocFmt("editor.script_editor.unsaved.message", {doc->openScriptPath.filename().string()}).c_str());
        ImGui::Spacing();

        if (ImGui::Button(Loc("editor.script_editor.unsaved.save").c_str())) {
            SaveOpenScript();
            // A failed save keeps the window open (the browser shows why).
            if (!doc->scriptEditorDirty) CloseScriptDocument(*doc);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(Loc("editor.script_editor.unsaved.dont_save").c_str())) {
            CloseScriptDocument(*doc);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(Loc("editor.script_editor.unsaved.cancel").c_str()) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }

    ImGui::End();
    doc = nullptr;
}

std::span<const AssetBrowser::ScriptEditorColorInfo> AssetBrowser::ScriptEditorColors() {
    using PI = TextEditor::PaletteIndex;

    // Only the slots Lua, GLSL and plain text actually use (no breakpoints).
    static constexpr ScriptEditorColorInfo kColors[] = {
        {PI::Default, "default", "editor.script_editor.color.default"},
        {PI::Keyword, "keyword", "editor.script_editor.color.keyword"},
        {PI::Number, "number", "editor.script_editor.color.number"},
        {PI::String, "string", "editor.script_editor.color.string"},
        {PI::Punctuation, "punctuation", "editor.script_editor.color.punctuation"},
        {PI::Identifier, "identifier", "editor.script_editor.color.identifier"},
        {PI::KnownIdentifier, "knownIdentifier", "editor.script_editor.color.known_identifier"},
        {PI::Comment, "comment", "editor.script_editor.color.comment"},
        {PI::MultiLineComment, "multiLineComment", "editor.script_editor.color.multi_line_comment"},
        {PI::Preprocessor, "preprocessor", "editor.script_editor.color.preprocessor"},
        {PI::Background, "background", "editor.script_editor.color.background"},
        {PI::Cursor, "cursor", "editor.script_editor.color.cursor"},
        {PI::Selection, "selection", "editor.script_editor.color.selection"},
        {PI::LineNumber, "lineNumber", "editor.script_editor.color.line_number"},
        {PI::CurrentLineFill, "currentLineFill", "editor.script_editor.color.current_line_fill"},
        {PI::CurrentLineFillInactive, "currentLineFillInactive", "editor.script_editor.color.current_line_fill_inactive"},
        {PI::CurrentLineEdge, "currentLineEdge", "editor.script_editor.color.current_line_edge"},
        {PI::ErrorMarker, "errorMarker", "editor.script_editor.color.error_marker"},
        {PI::Local, "local", "editor.script_editor.color.local"},
        {PI::Parameter, "parameter", "editor.script_editor.color.parameter"},
        {PI::Function, "function", "editor.script_editor.color.function"},
        {PI::Field, "field", "editor.script_editor.color.field"},
    };

    return kColors;
}

void AssetBrowser::DrawColorsMenu() {
    if (!ImGui::BeginMenu(Localisation::Get("editor.script_editor.colors").c_str())) {
        if (scriptEditorColorsChanged) {
            scriptEditorColorsChanged = false;
            MapEditorInternal::SaveUserSettings();
        }
        return;
    }

    constexpr ImGuiColorEditFlags colorFlags =
            ImGuiColorEditFlags_NoInputs |
            ImGuiColorEditFlags_NoLabel |
            ImGuiColorEditFlags_PickerHueBar |
            ImGuiColorEditFlags_AlphaBar |
            ImGuiColorEditFlags_AlphaPreviewHalf;

    const TextEditor::Palette& defaults = TextEditor::GetDarkPalette();
    TextEditor::Palette palette = scriptPalette;
    bool changed = false;

    if (ImGui::BeginTable("##ScriptEditorColors", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        for (const ScriptEditorColorInfo& info : ScriptEditorColors()) {
            ImU32& color = palette[static_cast<std::size_t>(info.index)];

            ImGui::PushID(info.saveName);
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(Localisation::Get(info.labelKey).c_str());

            ImGui::TableSetColumnIndex(1);
            ImVec4 edited = ImGui::ColorConvertU32ToFloat4(color);
            if (ImGui::ColorEdit4("##Color", &edited.x, colorFlags)) {
                color = ImGui::ColorConvertFloat4ToU32(edited);
                changed = true;
            }

            ImGui::TableSetColumnIndex(2);
            ImGui::BeginDisabled(color == defaults[static_cast<std::size_t>(info.index)]);
            if (ImGui::SmallButton(Localisation::Get("editor.user_settings.default").c_str())) {
                color = defaults[static_cast<std::size_t>(info.index)];
                changed = true;
            }
            ImGui::EndDisabled();

            ImGui::PopID();
        }

        ImGui::EndTable();
    }

    ImGui::Separator();

    if (ImGui::MenuItem(Localisation::Get("editor.script_editor.colors.reset_all").c_str(), nullptr, false, palette != defaults)) {
        palette = defaults;
        changed = true;
    }

    if (changed) {
        SetScriptEditorPalette(palette); // every open window
        scriptEditorColorsChanged = true;
    }

    ImGui::EndMenu();
}

const ScriptIntellisense::Analysis& AssetBrowser::CurrentScriptAnalysis() {
    const unsigned version = doc->scriptEditor.GetTextVersion();
    if (doc->scriptAnalysisValid && version == doc->analyzedTextVersion) return doc->scriptAnalysis;

    LevelSystem::EnsureScriptingInitialized();

    doc->scriptAnalysis = ScriptIntellisense::Analyze(doc->scriptEditor.GetText(), ScriptContext());
    doc->analyzedTextVersion = version;
    doc->scriptAnalysisValid = true;

    doc->scriptLineStarts.assign(1, 0);
    for (int i = 0; i < static_cast<int>(doc->scriptAnalysis.text.size()); ++i)
        if (doc->scriptAnalysis.text[i] == '\n') doc->scriptLineStarts.push_back(i + 1);

    std::vector<TextEditor::PaletteIndex> colors(doc->scriptAnalysis.colors.size());
    std::ranges::transform(doc->scriptAnalysis.colors, colors.begin(), PaletteIndexOf);
    doc->scriptEditor.SetColors(colors);

    return doc->scriptAnalysis;
}

const ScriptIntellisense::Context& AssetBrowser::ScriptContext() {
    if (!scriptContextReady) {
        scriptContext.findScript = [this](const std::string& name) { return FindOtherScript(name); };
        scriptContext.projectNames = [this](const ScriptIntellisense::StringKind kind) { return ProjectNames(kind); };
        scriptContextReady = true;
    }
    return scriptContext;
}

const std::string& AssetBrowser::CurrentCodeText() {
    if (!doc->openFileIsShader) return CurrentScriptAnalysis().text;

    // A shader has no analysis to keep: only its text and line starts.
    const unsigned version = doc->scriptEditor.GetTextVersion();
    if (doc->shaderTextValid && version == doc->shaderTextVersion) return doc->shaderText;

    doc->shaderText = doc->scriptEditor.GetText();
    doc->shaderTextVersion = version;
    doc->shaderTextValid = true;

    doc->scriptLineStarts.assign(1, 0);
    for (int i = 0; i < static_cast<int>(doc->shaderText.size()); ++i)
        if (doc->shaderText[i] == '\n') doc->scriptLineStarts.push_back(i + 1);
    return doc->shaderText;
}

int AssetBrowser::ScriptCursorOffset() {
    const std::string& text = CurrentCodeText();
    const TextEditor::Coordinates cursor = doc->scriptEditor.GetCursorPosition();
    if (cursor.mLine < 0 || cursor.mLine >= static_cast<int>(doc->scriptLineStarts.size())) return static_cast<int>(text.size());

    const int index = std::max(0, doc->scriptEditor.GetCharacterIndexOf(cursor));
    return std::min(doc->scriptLineStarts[cursor.mLine] + index, static_cast<int>(text.size()));
}

TextEditor::Coordinates AssetBrowser::ScriptCoordinatesOf(const int offset) {
    CurrentCodeText();
    const auto it = std::ranges::upper_bound(doc->scriptLineStarts, offset);
    const int line = std::max(0, static_cast<int>(it - doc->scriptLineStarts.begin()) - 1);
    return doc->scriptEditor.CoordinatesOfCharacter(line, offset - doc->scriptLineStarts[line]);
}

void AssetBrowser::RescanProjectFiles() {
    const double now = ImGui::GetTime();
    if (projectFilesScanTime >= 0.0 && now - projectFilesScanTime < kProjectScanInterval) return;
    projectFilesScanTime = now;

    projectScriptPaths.clear();
    projectLevelNames.clear();
    projectSoundNames.clear();

    const fs::path assets = ProjectManager::GetAssetsPath();
    for (const fs::path& file : *AssetFileIndex::Files(assets)) {
        const std::string extension = LowerCopy(file.extension().string());
        if (extension == ".lua") projectScriptPaths.emplace(file.stem().string(), file);
        else if (extension == kLevelFileExtension) projectLevelNames.push_back(file.stem().string());
        else {
            const std::string reference = RelativeOrFallback(file, assets).generic_string();
            if (AssetSets::IsSoundFile(reference)) projectSoundNames.push_back(reference);
        }
    }
}

std::vector<std::string> AssetBrowser::ProjectNames(const ScriptIntellisense::StringKind kind) {
    using K = ScriptIntellisense::StringKind;
    std::vector<std::string> names;

    if (kind == K::Tag) {
        for (const auto& [name, id] : TagRegistry::GetAllOfKind(TagRegistry::TagKind::NORMAL)) names.push_back(name);
        return names;
    }

    RescanProjectFiles();
    switch (kind) {
        case K::Script:
            for (const auto& [name, path] : projectScriptPaths) names.push_back(name);
            break;
        case K::Level: names = projectLevelNames; break;
        case K::Sound: names = projectSoundNames; break;
        default: break;
    }
    return names;
}

const ScriptIntellisense::Analysis* AssetBrowser::FindOtherScript(const std::string& scriptName) {
    RescanProjectFiles();

    const auto pathIt = projectScriptPaths.find(scriptName);
    if (pathIt == projectScriptPaths.end()) return nullptr;
    const fs::path& path = pathIt->second;

    // An open script: its live text, not what was last saved.
    for (const std::unique_ptr<ScriptDocument>& open : scriptDocuments)
        if (path == open->openScriptPath && open->scriptAnalysisValid) return &open->scriptAnalysis;

    std::error_code ec;
    const fs::file_time_type writeTime = fs::last_write_time(path, ec);
    if (ec) return nullptr;

    const std::string key = path.generic_string();
    if (const auto cached = otherScripts.find(key); cached != otherScripts.end() && cached->second.writeTime == writeTime)
        return &cached->second.analysis;

    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return nullptr;
    std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};

    OtherScript& entry = otherScripts[key];
    entry.writeTime = writeTime;
    entry.analysis = ScriptIntellisense::Analyze(std::move(text));
    return &entry.analysis;
}

void AssetBrowser::UpdateAutocomplete(const bool manual) {
    if (!doc->scriptEditorOpen || doc->scriptEditor.IsReadOnly() ||
        !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        doc->autocompleteActive = false;
        return;
    }

    ScriptIntellisense::Completion completion = doc->openFileIsShader
        ? GlslIntellisense::Complete(CurrentCodeText(), ScriptCursorOffset(), manual)
        : ScriptIntellisense::Complete(CurrentScriptAnalysis(), ScriptCursorOffset(), manual, ScriptContext());

    constexpr std::size_t kMaxItems = 200;
    if (completion.items.size() > kMaxItems) completion.items.resize(kMaxItems);

    doc->autocompleteItems = std::move(completion.items);
    doc->autocompleteReplaceBegin = completion.replaceBegin;
    doc->autocompleteSelectedIndex = 0;
    doc->autocompleteFirstVisible = 0;
    doc->autocompleteActive = !doc->autocompleteItems.empty();
}

void AssetBrowser::DrawAutocompletePopup() {
    const int count = static_cast<int>(doc->autocompleteItems.size());
    const int rows = std::min(count, kAutocompleteRows);

    // Keep the selection in view after the arrow keys moved it (not after
    // the mouse wheel scrolled the list away from it).
    doc->autocompleteSelectedIndex = std::clamp(doc->autocompleteSelectedIndex, 0, count - 1);
    if (doc->autocompleteScrollToSelection) {
        if (doc->autocompleteSelectedIndex < doc->autocompleteFirstVisible) doc->autocompleteFirstVisible = doc->autocompleteSelectedIndex;
        if (doc->autocompleteSelectedIndex >= doc->autocompleteFirstVisible + rows) doc->autocompleteFirstVisible = doc->autocompleteSelectedIndex - rows + 1;
        doc->autocompleteScrollToSelection = false;
    }
    doc->autocompleteFirstVisible = std::clamp(doc->autocompleteFirstVisible, 0, std::max(0, count - rows));

    const ImGuiStyle& style = ImGui::GetStyle();
    const float itemHeight = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 padding = style.WindowPadding;

    float widest = 0.0f;
    for (int i = doc->autocompleteFirstVisible; i < doc->autocompleteFirstVisible + rows; ++i) {
        const ScriptIntellisense::CompletionItem& item = doc->autocompleteItems[i];
        widest = std::max(widest, ImGui::CalcTextSize(item.text.c_str()).x + ImGui::CalcTextSize(ItemKindLabel(item.kind, doc->openFileIsShader)).x);
    }
    const float popupWidth = std::clamp(widest + padding.x * 2.0f + 24.0f, 240.0f, 480.0f);
    const float popupHeight = itemHeight * static_cast<float>(rows) + padding.y * 2.0f;

    // Clamp against the host editor window AND the main viewport, so the
    // popup can never render below/right of the IDE window or spill off
    // the screen. Called from within the editor window's Begin()/End()
    // (see DrawTextEditorWindow()), so GetWindowPos()/GetWindowSize() here
    // still refer to that host window.
    const ImVec2 hostWindowMin = ImGui::GetWindowPos();
    const ImVec2 hostWindowSize = ImGui::GetWindowSize();
    ImGuiViewport* viewport = ImGui::GetWindowViewport();

    const ImVec2 clampMin = viewport->WorkPos;
    const ImVec2 clampMax(
        std::min(hostWindowMin.x + hostWindowSize.x, viewport->WorkPos.x + viewport->WorkSize.x),
        std::min(hostWindowMin.y + hostWindowSize.y, viewport->WorkPos.y + viewport->WorkSize.y)
    );

    // GetCursorScreenPos() already returns a point just below the caret's
    // line; flip to just above it instead when there isn't enough room
    // below, mirroring how a normal IDE's suggestion list behaves near the
    // bottom of the window.
    ImVec2 anchor = doc->scriptEditor.GetCursorScreenPos();

    if (anchor.y + popupHeight > clampMax.y && anchor.y - itemHeight - popupHeight >= clampMin.y)
        anchor.y -= itemHeight + popupHeight;

    const ImVec2 pos(
        std::clamp(anchor.x, clampMin.x, std::max(clampMin.x, clampMax.x - popupWidth)),
        std::clamp(anchor.y, clampMin.y, std::max(clampMin.y, clampMax.y - popupHeight))
    );

    doc->autocompletePopupMin = pos;
    doc->autocompletePopupMax = ImVec2(pos.x + popupWidth, pos.y + popupHeight);

    // Drawn on the foreground draw list rather than as a separate ImGui
    // window - deliberately. A real window here competes with the editor
    // for Dear ImGui's keyboard focus and Z-order the moment it's clicked
    // (ImGui::Selectable() calls FocusWindow() unconditionally), which
    // stole keyboard focus from the editor and could leave the popup
    // behind it. The foreground draw list belongs to no window and always
    // composites last. Clicks are hit-tested manually below;
    // DrawTextEditorWindow() uses autocompletePopupMin/Max to stop the
    // editor's own click-to-move-cursor handling from also firing.
    ImDrawList* drawList = ImGui::GetForegroundDrawList(viewport);

    drawList->AddRectFilled(doc->autocompletePopupMin, doc->autocompletePopupMax, ImGui::GetColorU32(ImGuiCol_PopupBg), style.PopupRounding);
    drawList->AddRect(doc->autocompletePopupMin, doc->autocompletePopupMax, ImGui::GetColorU32(ImGuiCol_Border), style.PopupRounding);

    const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 kindColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 highlightColor = ImGui::GetColorU32(ImGuiCol_HeaderHovered);
    const ImVec2 mousePos = ImGui::GetIO().MousePos;
    const bool mouseClickedThisFrame = ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    drawList->PushClipRect(doc->autocompletePopupMin, doc->autocompletePopupMax, true);

    int clickedIndex = -1;

    for (int row = 0; row < rows; ++row) {
        const int i = doc->autocompleteFirstVisible + row;
        const ImVec2 itemMin(doc->autocompletePopupMin.x, doc->autocompletePopupMin.y + padding.y + itemHeight * static_cast<float>(row));
        const ImVec2 itemMax(doc->autocompletePopupMax.x, itemMin.y + itemHeight);

        const bool hovered = mousePos.x >= itemMin.x && mousePos.x < itemMax.x &&
                              mousePos.y >= itemMin.y && mousePos.y < itemMax.y;

        // Hovering also moves the selection (as any dropdown does).
        if (hovered) {
            doc->autocompleteSelectedIndex = i;
            if (mouseClickedThisFrame) clickedIndex = i;
        }

        if (i == doc->autocompleteSelectedIndex) drawList->AddRectFilled(itemMin, itemMax, highlightColor);

        const float textY = itemMin.y + (itemHeight - ImGui::GetTextLineHeight()) * 0.5f;
        drawList->AddText(ImVec2(itemMin.x + padding.x, textY), textColor, doc->autocompleteItems[i].text.c_str());

        const char* kind = ItemKindLabel(doc->autocompleteItems[i].kind, doc->openFileIsShader);
        drawList->AddText(ImVec2(itemMax.x - padding.x - ImGui::CalcTextSize(kind).x, textY), kindColor, kind);
    }

    drawList->PopClipRect();

    // A scroll bar when not everything fits.
    if (count > rows) {
        const float trackHeight = popupHeight - padding.y * 2.0f;
        const float thumbHeight = std::max(8.0f, trackHeight * static_cast<float>(rows) / static_cast<float>(count));
        const float thumbY = doc->autocompletePopupMin.y + padding.y +
                             (trackHeight - thumbHeight) * static_cast<float>(doc->autocompleteFirstVisible) / static_cast<float>(count - rows);
        drawList->AddRectFilled(ImVec2(doc->autocompletePopupMax.x - 4.0f, thumbY), ImVec2(doc->autocompletePopupMax.x - 1.0f, thumbY + thumbHeight),
                                ImGui::GetColorU32(ImGuiCol_ScrollbarGrab), 2.0f);
    }

    // The selected suggestion's signature and docs, beside the list.
    const ScriptIntellisense::CompletionItem& selected = doc->autocompleteItems[doc->autocompleteSelectedIndex];
    if (!selected.detail.empty() || !selected.doc.empty()) {
        constexpr float docsWidth = 360.0f;
        const float wrap = docsWidth - padding.x * 2.0f;
        const ImVec2 detailSize = selected.detail.empty() ? ImVec2() : ImGui::CalcTextSize(selected.detail.c_str(), nullptr, false, wrap);
        const ImVec2 docSize = selected.doc.empty() ? ImVec2() : ImGui::CalcTextSize(selected.doc.c_str(), nullptr, false, wrap);
        const float gap = !selected.detail.empty() && !selected.doc.empty() ? style.ItemSpacing.y : 0.0f;
        const float docsHeight = detailSize.y + gap + docSize.y + padding.y * 2.0f;

        float x = doc->autocompletePopupMax.x + 4.0f;
        if (x + docsWidth > clampMax.x) x = doc->autocompletePopupMin.x - 4.0f - docsWidth;
        x = std::max(x, clampMin.x);
        const float y = std::clamp(doc->autocompletePopupMin.y, clampMin.y, std::max(clampMin.y, clampMax.y - docsHeight));

        const ImVec2 docsMin(x, y);
        const ImVec2 docsMax(x + docsWidth, y + docsHeight);
        drawList->AddRectFilled(docsMin, docsMax, ImGui::GetColorU32(ImGuiCol_PopupBg), style.PopupRounding);
        drawList->AddRect(docsMin, docsMax, ImGui::GetColorU32(ImGuiCol_Border), style.PopupRounding);

        ImVec2 textPos(docsMin.x + padding.x, docsMin.y + padding.y);
        if (!selected.detail.empty()) {
            drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), textPos, textColor, selected.detail.c_str(), nullptr, wrap);
            textPos.y += detailSize.y + gap;
        }
        if (!selected.doc.empty())
            drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), textPos, kindColor, selected.doc.c_str(), nullptr, wrap);
    }

    // Deferred until after drawing: AcceptAutocomplete() changes the text
    // and the list this loop reads.
    if (clickedIndex >= 0) AcceptAutocomplete(clickedIndex);
}

void AssetBrowser::AcceptAutocomplete(const int index) {
    if (index < 0 || index >= static_cast<int>(doc->autocompleteItems.size())) return;

    const std::string text = doc->autocompleteItems[index].text;

    // Replace what was typed of the word (matching is case-insensitive, so
    // the typed part may not share the suggestion's casing). Guarded on a
    // non-empty range: TextEditor::Delete() with an empty selection would
    // eat the character after the cursor instead.
    const TextEditor::Coordinates cursor = doc->scriptEditor.GetCursorPosition();
    const TextEditor::Coordinates start = ScriptCoordinatesOf(doc->autocompleteReplaceBegin);
    if (start < cursor) {
        doc->scriptEditor.SetSelection(start, cursor);
        doc->scriptEditor.Delete();
    }

    doc->scriptEditor.InsertText(text);

    doc->scriptEditorDirty = true;
    doc->autocompleteActive = false;
    doc->autocompleteManual = false;
    // Stay closed until the next keystroke or cursor move: rebuilding the
    // list for the word just accepted would reopen it straight away.
    doc->autocompleteSuppressed = true;
}

void AssetBrowser::UpdateSignatureHelp() {
    if (!doc->scriptEditorOpen || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        doc->signatureHelp.reset();
        return;
    }
    doc->signatureHelp = doc->openFileIsShader
        ? GlslIntellisense::GetSignatureHelp(CurrentCodeText(), ScriptCursorOffset())
        : ScriptIntellisense::GetSignatureHelp(CurrentScriptAnalysis(), ScriptCursorOffset(), ScriptContext());
}

void AssetBrowser::DrawSignatureHelp() {
    if (!doc->signatureHelp) return;
    const ScriptIntellisense::SignatureHelp& help = *doc->signatureHelp;

    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 padding = style.WindowPadding;
    const float lineHeight = ImGui::GetTextLineHeight();
    constexpr float maxWidth = 560.0f;
    const float wrap = maxWidth - padding.x * 2.0f;

    const ImVec2 labelSize = ImGui::CalcTextSize(help.label.c_str());
    const ImVec2 docSize = help.doc.empty() ? ImVec2() : ImGui::CalcTextSize(help.doc.c_str(), nullptr, false, wrap);
    const float width = std::min(maxWidth, std::max(labelSize.x, docSize.x) + padding.x * 2.0f);
    const float height = labelSize.y + (help.doc.empty() ? 0.0f : style.ItemSpacing.y + docSize.y) + padding.y * 2.0f;

    const ImVec2 hostMin = ImGui::GetWindowPos();
    const ImVec2 hostSize = ImGui::GetWindowSize();
    ImGuiViewport* viewport = ImGui::GetWindowViewport();
    const ImVec2 clampMin(std::max(hostMin.x, viewport->WorkPos.x), std::max(hostMin.y, viewport->WorkPos.y));
    const ImVec2 clampMax(std::min(hostMin.x + hostSize.x, viewport->WorkPos.x + viewport->WorkSize.x),
                          std::min(hostMin.y + hostSize.y, viewport->WorkPos.y + viewport->WorkSize.y));

    // Above the caret's line, so it never covers the suggestion list below
    // it; below everything when there's no room above.
    const ImVec2 caret = doc->scriptEditor.GetCursorScreenPos(); // just below the caret's line
    float y = caret.y - lineHeight - height - 2.0f;
    if (y < clampMin.y) y = (doc->autocompleteActive ? std::max(caret.y, doc->autocompletePopupMax.y) : caret.y) + 2.0f;

    const ImVec2 boxMin(std::clamp(caret.x - padding.x, clampMin.x, std::max(clampMin.x, clampMax.x - width)), y);
    const ImVec2 boxMax(boxMin.x + width, boxMin.y + height);

    ImDrawList* drawList = ImGui::GetForegroundDrawList(viewport);
    drawList->AddRectFilled(boxMin, boxMax, ImGui::GetColorU32(ImGuiCol_PopupBg), style.PopupRounding);
    drawList->AddRect(boxMin, boxMax, ImGui::GetColorU32(ImGuiCol_Border), style.PopupRounding);
    drawList->PushClipRect(boxMin, boxMax, true);

    const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 dimColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 activeColor = doc->scriptEditor.GetPalette()[static_cast<std::size_t>(TextEditor::PaletteIndex::Parameter)] | IM_COL32_A_MASK;

    // The label in pieces: the active parameter in its own color, underlined.
    int activeBegin = -1, activeEnd = -1;
    if (help.activeParam >= 0 && help.activeParam < static_cast<int>(help.paramRanges.size()))
        std::tie(activeBegin, activeEnd) = help.paramRanges[help.activeParam];

    const char* label = help.label.c_str();
    ImVec2 pos(boxMin.x + padding.x, boxMin.y + padding.y);
    const auto drawPiece = [&](const int begin, const int end, const ImU32 color, const bool underline) {
        if (end <= begin) return;
        drawList->AddText(pos, color, label + begin, label + end);
        const float pieceWidth = ImGui::CalcTextSize(label + begin, label + end).x;
        if (underline) drawList->AddLine(ImVec2(pos.x, pos.y + lineHeight), ImVec2(pos.x + pieceWidth, pos.y + lineHeight), color);
        pos.x += pieceWidth;
    };

    const int labelLength = static_cast<int>(help.label.size());
    if (activeBegin < 0) {
        drawPiece(0, labelLength, textColor, false);
    } else {
        drawPiece(0, activeBegin, textColor, false);
        drawPiece(activeBegin, activeEnd, activeColor, true);
        drawPiece(activeEnd, labelLength, textColor, false);
    }

    if (!help.doc.empty()) {
        const ImVec2 docPos(boxMin.x + padding.x, boxMin.y + padding.y + labelSize.y + style.ItemSpacing.y);
        drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), docPos, dimColor, help.doc.c_str(), nullptr, wrap);
    }

    drawList->PopClipRect();
}

void AssetBrowser::CheckScriptSyntax() {
    if (doc->openFileIsShader) {
        // The engine's own header goes in front, as when it runs.
        doc->syntaxErrors.clear();
        for (const PostShaders::Diagnostic& diagnostic : PostShaders::Validate(doc->scriptEditor.GetText()))
            doc->syntaxErrors.push_back({std::max(1, diagnostic.line), diagnostic.message, diagnostic.column});
    }
    else {
        std::vector<ScriptIntellisense::SyntaxError> errors = ScriptIntellisense::CheckSyntax(CurrentScriptAnalysis());
        if (errors.empty()) {
            // The last warnings stay until the new ones are there, so the list doesn't blink.
            std::erase_if(doc->syntaxErrors, [](const ScriptIntellisense::SyntaxError& error) { return !error.warning; });
            StartTypeCheck();
        }
        else doc->syntaxErrors = std::move(errors);
        for (ScriptIntellisense::SyntaxError& error : doc->syntaxErrors)
            if (error.exportedBuild) error.message = LocFmt("editor.script_editor.exported_build_error", {error.message});
    }

    ShowProblemMarkers();
}

void AssetBrowser::StartTypeCheck() {
    if (doc->typeCheck.valid()) return; // TakeTypeCheckResult starts the next one

    std::vector<std::string> classes;
    for (const std::string& name : ProjectNames(ScriptIntellisense::StringKind::Script))
        if (const ScriptIntellisense::Analysis* script = FindOtherScript(name))
            for (const LuaScriptCompiler::ClassInfo& info : script->compiled.classes) classes.push_back(info.name);

    doc->typeCheckVersion = doc->scriptEditor.GetTextVersion();
    doc->typeCheck = std::async(std::launch::async, [script = CurrentScriptAnalysis().compiled, classes = std::move(classes)] {
        return ScriptTypeCheck::Check(script, classes);
    });
}

void AssetBrowser::TakeTypeCheckResult() {
    if (!doc->typeCheck.valid() || doc->typeCheck.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const std::vector<ScriptTypeCheck::Problem> problems = doc->typeCheck.get();

    // Typed on since: what it says is about an older text.
    if (doc->typeCheckVersion != doc->scriptEditor.GetTextVersion()) {
        if (doc->syntaxCheckDueTime < 0.0) CheckScriptSyntax();
        return;
    }
    if (std::ranges::any_of(doc->syntaxErrors, [](const ScriptIntellisense::SyntaxError& error) { return !error.warning; })) return;

    doc->syntaxErrors.clear();
    for (const ScriptTypeCheck::Problem& problem : problems)
        doc->syntaxErrors.push_back({.line = problem.line, .message = problem.message, .warning = true});
    ShowProblemMarkers();
}

void AssetBrowser::ShowProblemMarkers() {
    // Keep every marker on a line the editor has.
    for (ScriptIntellisense::SyntaxError& error : doc->syntaxErrors) error.line = std::clamp(error.line, 1, std::max(1, doc->scriptEditor.GetTotalLines()));

    // Several errors on one line share its marker.
    TextEditor::ErrorMarkers markers;
    for (const ScriptIntellisense::SyntaxError& error : doc->syntaxErrors) {
        if (error.warning) continue;
        auto [it, inserted] = markers.emplace(error.line, error.message);
        if (!inserted) it->second += "\n" + error.message;
    }
    doc->scriptEditor.SetErrorMarkers(markers);
}

namespace {
    // "Ln 12, Col 5" or "Ln 12".
    std::string ProblemLocation(const ScriptIntellisense::SyntaxError& error) {
        return error.column > 0
            ? LocFmt("editor.script_editor.problem_location", {std::to_string(error.line), std::to_string(error.column)})
            : LocFmt("editor.script_editor.problem_line", {std::to_string(error.line)});
    }

    constexpr float kProblemLocationPad = 16.0f;

    const char* ProblemIcon(const ScriptIntellisense::SyntaxError& error) {
        return error.warning ? ICON_FA_TRIANGLE_EXCLAMATION " " : ICON_FA_CIRCLE_XMARK " ";
    }

    ImVec4 ProblemColor(const ScriptIntellisense::SyntaxError& error) {
        return error.warning ? ImVec4(1.0f, 0.78f, 0.35f, 1.0f) : ImVec4(1.0f, 0.42f, 0.42f, 1.0f);
    }
}

float AssetBrowser::ProblemsPanelHeight() const {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = ImGui::GetContentRegionAvail().x;

    // The widest location, then each message wrapped in what's left.
    float locationWidth = 0.0f;
    for (const ScriptIntellisense::SyntaxError& error : doc->syntaxErrors)
        locationWidth = std::max(locationWidth, ImGui::CalcTextSize((std::string(ICON_FA_CIRCLE_XMARK " ") + ProblemLocation(error)).c_str()).x);
    const float messageWidth = std::max(80.0f, width - locationWidth - kProblemLocationPad - style.CellPadding.x * 4.0f - style.WindowPadding.x * 2.0f - style.ScrollbarSize);

    float content = style.WindowPadding.y * 2.0f;
    for (const ScriptIntellisense::SyntaxError& error : doc->syntaxErrors)
        content += ImGui::CalcTextSize(error.message.c_str(), nullptr, false, messageWidth).y + style.CellPadding.y * 2.0f;

    // At most about a third of the window; the rest scrolls.
    const float most = std::max(ImGui::GetTextLineHeightWithSpacing() * 3.0f, ImGui::GetContentRegionAvail().y * 0.35f);
    return std::min(content, most) + style.ItemSpacing.y;
}

void AssetBrowser::DrawProblemsPanel(const float height) {
    const ImGuiStyle& style = ImGui::GetStyle();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    const bool visible = ImGui::BeginChild("##ScriptProblems", ImVec2(0.0f, height - style.ItemSpacing.y), ImGuiChildFlags_Borders);
    ImGui::PopStyleColor();

    if (visible && ImGui::BeginTable("##ScriptProblemsTable", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        float locationWidth = 0.0f;
        for (const ScriptIntellisense::SyntaxError& error : doc->syntaxErrors)
            locationWidth = std::max(locationWidth, ImGui::CalcTextSize((std::string(ICON_FA_CIRCLE_XMARK " ") + ProblemLocation(error)).c_str()).x);

        ImGui::TableSetupColumn("##Where", ImGuiTableColumnFlags_WidthFixed, locationWidth + kProblemLocationPad);
        ImGui::TableSetupColumn("##What", ImGuiTableColumnFlags_WidthStretch);

        const ScriptIntellisense::SyntaxError* clicked = nullptr;

        for (int i = 0; i < static_cast<int>(doc->syntaxErrors.size()); ++i) {
            const ScriptIntellisense::SyntaxError& error = doc->syntaxErrors[i];
            ImGui::PushID(i);
            ImGui::TableNextRow();

            // The message first, wrapped in its column, so the row's height is known.
            ImGui::TableSetColumnIndex(1);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(error.message.c_str());
            ImGui::PopTextWrapPos();
            const float rowHeight = std::max(ImGui::GetTextLineHeight(), ImGui::GetItemRectSize().y);

            // The whole row is one button: it goes to the error.
            ImGui::TableSetColumnIndex(0);
            const std::string location = ProblemIcon(error) + ProblemLocation(error);
            ImGui::PushStyleColor(ImGuiCol_Text, ProblemColor(error));
            if (ImGui::Selectable(location.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                                  ImVec2(0.0f, rowHeight)))
                clicked = &error;
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Loc("editor.script_editor.problem_go_tooltip").c_str());

            ImGui::PopID();
        }

        ImGui::EndTable();
        if (clicked != nullptr) GoToProblem(*clicked);
    }

    ImGui::EndChild();
}

void AssetBrowser::GoToProblem(const ScriptIntellisense::SyntaxError& error) {
    const int line = std::clamp(error.line - 1, 0, std::max(0, doc->scriptEditor.GetTotalLines() - 1));
    // glslang counts characters; the editor's columns count tabs as their width.
    const TextEditor::Coordinates where = error.column > 0 ? doc->scriptEditor.CoordinatesOfCharacter(line, error.column - 1)
                                                           : TextEditor::Coordinates(line, 0);
    doc->scriptEditor.SetSelection(where, where);
    doc->scriptEditor.SetCursorPosition(where);
    doc->focusCodeNextFrame = true;
}

void AssetBrowser::ToggleLineComment() {
    if (doc->scriptEditor.IsReadOnly()) return;

    // Lua's "--" or GLSL's "//".
    const std::string_view marker = doc->openFileIsShader ? "//" : "--";

    const bool hadSelection = doc->scriptEditor.HasSelection();
    const TextEditor::Coordinates rangeStart = hadSelection ? doc->scriptEditor.GetSelectionStart() : doc->scriptEditor.GetCursorPosition();
    const TextEditor::Coordinates rangeEnd = hadSelection ? doc->scriptEditor.GetSelectionEnd() : doc->scriptEditor.GetCursorPosition();

    const int firstLine = rangeStart.mLine;
    int lastLine = rangeEnd.mLine;

    // A selection ending exactly at column 0 of a line doesn't really
    // "include" that line - matches the usual Ctrl+/ behavior in other
    // editors for a selection that ends right at a line start.
    if (hadSelection && rangeEnd.mColumn == 0 && lastLine > firstLine) --lastLine;

    // Uncomment only if EVERY non-blank line in range is already commented;
    // otherwise comment every line (including already-commented ones,
    // which just end up double-commented - consistent with most editors).
    bool allCommented = true;

    for (int lineIndex = firstLine; lineIndex <= lastLine; ++lineIndex) {
        doc->scriptEditor.SetCursorPosition({lineIndex, 0});
        const std::string text = doc->scriptEditor.GetCurrentLineText();
        const std::size_t firstNonSpace = text.find_first_not_of(" \t");

        if (firstNonSpace != std::string::npos && text.compare(firstNonSpace, 2, marker) != 0) {
            allCommented = false;
            break;
        }
    }

    for (int lineIndex = firstLine; lineIndex <= lastLine; ++lineIndex) {
        doc->scriptEditor.SetCursorPosition({lineIndex, 0});

        const std::string line = doc->scriptEditor.GetCurrentLineText();
        if (line.empty()) continue;

        if (allCommented) {
            const std::size_t dashPos = line.find(marker);
            if (dashPos == std::string::npos) continue;

            std::size_t removeLen = 2;
            if (dashPos + 2 < line.size() && line[dashPos + 2] == ' ') removeLen = 3;

            doc->scriptEditor.SetSelection({lineIndex, static_cast<int>(dashPos)}, {lineIndex, static_cast<int>(dashPos + removeLen)});
            doc->scriptEditor.Delete();
        } else {
            std::size_t firstNonSpace = line.find_first_not_of(" \t");
            if (firstNonSpace == std::string::npos) firstNonSpace = 0;

            doc->scriptEditor.SetCursorPosition({lineIndex, static_cast<int>(firstNonSpace)});
            doc->scriptEditor.InsertText(std::string(marker) + " ");
        }
    }

    doc->scriptEditor.SetCursorPosition({firstLine, 0});
    doc->scriptEditorDirty = true;
}

void AssetBrowser::DuplicateCurrentLine() {
    if (doc->scriptEditor.IsReadOnly()) return;

    const TextEditor::Coordinates original = doc->scriptEditor.GetCursorPosition();
    const std::string line = doc->scriptEditor.GetCurrentLineText();

    doc->scriptEditor.SetCursorPosition({original.mLine, 0});
    doc->scriptEditor.MoveEnd(false);
    doc->scriptEditor.InsertText("\n" + line);
    doc->scriptEditor.SetCursorPosition({original.mLine + 1, original.mColumn});

    doc->scriptEditorDirty = true;
}

// ============================================================================
// Find / Replace
// ============================================================================

namespace {
    bool IsFindWordChar(const char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
    }

    std::string FoldCase(std::string text) {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }
}

void AssetBrowser::OpenFind(const bool showReplace) {
    doc->findOpen = true;
    doc->findShowReplace = showReplace && !doc->scriptEditor.IsReadOnly();
    doc->findFocusQuery = true;
    doc->autocompleteActive = false;
    doc->autocompleteManual = false;
    doc->signatureHelpOpen = false;

    // A selection on one line becomes what to find.
    TextEditor& editor = doc->scriptEditor;
    if (editor.HasSelection() && editor.GetSelectionStart().mLine == editor.GetSelectionEnd().mLine) {
        std::string selected = editor.GetSelectedText();
        if (!selected.empty() && selected != findQuery) {
            findQuery = std::move(selected);
            ++findSearchVersion;
        }
    }
}

void AssetBrowser::CloseFind() {
    doc->findOpen = false;
    doc->findFieldActive = false;
    doc->replaceFieldActive = false;
    doc->scriptEditor.SetHighlights({});
    doc->focusCodeNextFrame = true;
}

void AssetBrowser::UpdateFindMatches() {
    const unsigned version = doc->scriptEditor.GetTextVersion();
    if (doc->findMatchesValid && doc->findTextVersion == version && doc->findSearchVersion == findSearchVersion) return;

    doc->findMatchesValid = true;
    doc->findTextVersion = version;
    doc->findSearchVersion = findSearchVersion;
    doc->findText = doc->scriptEditor.GetText();
    doc->findMatches.clear();

    doc->findLineStarts.assign(1, 0);
    for (int i = 0; i < static_cast<int>(doc->findText.size()); ++i)
        if (doc->findText[i] == '\n') doc->findLineStarts.push_back(i + 1);

    if (findQuery.empty()) return;

    const std::string haystack = findMatchCase ? doc->findText : FoldCase(doc->findText);
    const std::string needle = findMatchCase ? findQuery : FoldCase(findQuery);
    const std::size_t length = needle.size();

    // Matches don't overlap: "aa" in "aaa" is found once.
    for (std::size_t at = haystack.find(needle); at != std::string::npos;) {
        const bool wordStart = at == 0 || !IsFindWordChar(haystack[at - 1]);
        const bool wordEnd = at + length >= haystack.size() || !IsFindWordChar(haystack[at + length]);
        if (!findWholeWord || (wordStart && wordEnd)) {
            doc->findMatches.push_back({static_cast<int>(at), static_cast<int>(at + length)});
            at = haystack.find(needle, at + length);
        } else {
            at = haystack.find(needle, at + 1);
        }
    }
}

TextEditor::Coordinates AssetBrowser::FindCoordinatesOf(const int offset) const {
    const std::vector<int>& starts = doc->findLineStarts;
    const auto it = std::ranges::upper_bound(starts, offset);
    const int line = std::max(0, static_cast<int>(it - starts.begin()) - 1);
    return doc->scriptEditor.CoordinatesOfCharacter(line, offset - starts[line]);
}

int AssetBrowser::CurrentFindMatch() const {
    const TextEditor& editor = doc->scriptEditor;
    if (!editor.HasSelection() || doc->findMatches.empty()) return -1;

    const auto offsetOf = [&](const TextEditor::Coordinates& where) {
        const int line = std::clamp(where.mLine, 0, static_cast<int>(doc->findLineStarts.size()) - 1);
        return doc->findLineStarts[line] + editor.GetCharacterIndexOf(where);
    };
    const int begin = offsetOf(editor.GetSelectionStart());
    const int end = offsetOf(editor.GetSelectionEnd());

    const auto it = std::ranges::lower_bound(doc->findMatches, begin, {}, &ScriptDocument::FindMatch::begin);
    if (it != doc->findMatches.end() && it->begin == begin && it->end == end)
        return static_cast<int>(it - doc->findMatches.begin());
    return -1;
}

void AssetBrowser::SelectFindMatch(const int index) {
    if (index < 0 || index >= static_cast<int>(doc->findMatches.size())) return;
    const ScriptDocument::FindMatch& match = doc->findMatches[index];
    const TextEditor::Coordinates start = FindCoordinatesOf(match.begin);
    const TextEditor::Coordinates end = FindCoordinatesOf(match.end);
    doc->scriptEditor.SetSelection(start, end);
    doc->scriptEditor.SetCursorPosition(end); // scrolls it into view
}

void AssetBrowser::FindNext(const bool backwards, const bool includeCurrent) {
    UpdateFindMatches();
    const std::vector<ScriptDocument::FindMatch>& matches = doc->findMatches;
    if (matches.empty()) return;

    const TextEditor& editor = doc->scriptEditor;
    const auto offsetOf = [&](const TextEditor::Coordinates& where) {
        const int line = std::clamp(where.mLine, 0, static_cast<int>(doc->findLineStarts.size()) - 1);
        return doc->findLineStarts[line] + editor.GetCharacterIndexOf(where);
    };
    const bool hasSelection = editor.HasSelection();
    const int selectionStart = offsetOf(hasSelection ? editor.GetSelectionStart() : editor.GetCursorPosition());
    const int selectionEnd = offsetOf(hasSelection ? editor.GetSelectionEnd() : editor.GetCursorPosition());

    const int count = static_cast<int>(matches.size());
    int index;
    if (backwards) {
        // The last match starting before the selection.
        const auto it = std::ranges::lower_bound(matches, selectionStart, {}, &ScriptDocument::FindMatch::begin);
        index = it == matches.begin() ? count - 1 : static_cast<int>(it - matches.begin()) - 1;
    } else {
        // The first match from the selection's end (or start), wrapping to the top.
        const int from = includeCurrent ? selectionStart : selectionEnd;
        const auto it = std::ranges::lower_bound(matches, from, {}, &ScriptDocument::FindMatch::begin);
        index = it == matches.end() ? 0 : static_cast<int>(it - matches.begin());
    }
    SelectFindMatch(index);
}

void AssetBrowser::ReplaceCurrentMatch() {
    if (doc->scriptEditor.IsReadOnly()) return;
    UpdateFindMatches();

    // Nothing selected yet: the first press only goes to the next match.
    const int current = CurrentFindMatch();
    if (current < 0) {
        FindNext(false);
        return;
    }

    const ScriptDocument::FindMatch match = doc->findMatches[current];
    doc->scriptEditor.ReplaceRange(FindCoordinatesOf(match.begin), FindCoordinatesOf(match.end), findReplacement);
    doc->scriptEditorDirty = true;

    // The cursor sits after the new text: on to the next match from there.
    FindNext(false);
}

void AssetBrowser::ReplaceAllMatches() {
    if (doc->scriptEditor.IsReadOnly()) return;
    UpdateFindMatches();
    if (doc->findMatches.empty()) return;

    // One replacement from the first match to the last, so a single Undo takes it all back.
    const int first = doc->findMatches.front().begin;
    const int last = doc->findMatches.back().end;
    std::string replaced;
    int at = first;
    for (const ScriptDocument::FindMatch& match : doc->findMatches) {
        replaced.append(doc->findText, at, match.begin - at);
        replaced += findReplacement;
        at = match.end;
    }

    doc->scriptEditor.ReplaceRange(FindCoordinatesOf(first), FindCoordinatesOf(last), replaced);
    doc->scriptEditorDirty = true;
}

void AssetBrowser::DrawFindBar() {
    if (!doc->findOpen) return;

    // Escape in a field closes the bar. Taken before the field sees it,
    // which would otherwise put back the text it had when clicked.
    if (doc->findFieldActive && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::ClearActiveID();
        CloseFind();
        return;
    }

    UpdateFindMatches();
    const bool readOnly = doc->scriptEditor.IsReadOnly();
    bool fieldActive = false;

    // While a field has the keyboard, Down / Up go to the next / previous
    // match and Enter in the Replace field replaces. These keys are read
    // here, then locked for the rest of the frame so neither the field, ImGui's
    // keyboard navigation nor the code sees them: Enter would make the field
    // let go of the keyboard, and navigation then hands the next Enter to the
    // code as a new line.
    int arrowStep = 0;
    bool enterPressed = false;
    if (doc->findFieldActive) {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) arrowStep = 1;
        else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) arrowStep = -1;
        enterPressed = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        const ImGuiID keyOwner = ImGui::GetID("##FindBarKeys");
        for (const ImGuiKey key : {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Enter, ImGuiKey_KeypadEnter})
            ImGui::SetKeyOwner(key, keyOwner, ImGuiInputFlags_LockThisFrame);
    }
    if (arrowStep != 0) FindNext(arrowStep < 0);
    if (enterPressed && doc->replaceFieldActive && !readOnly) ReplaceCurrentMatch();

    // History callbacks make a field claim Up / Down, so keyboard navigation
    // doesn't move away from it on them; the keys themselves are handled above.
    const ImGuiInputTextCallback keepArrows = [](ImGuiInputTextCallbackData*) { return 0; };

    ImGui::PushID("##FindBar");

    // Shows or hides the Replace row.
    ImGui::BeginDisabled(readOnly);
    if (ImGui::ArrowButton("##ToggleReplace", doc->findShowReplace ? ImGuiDir_Down : ImGuiDir_Right))
        doc->findShowReplace = !doc->findShowReplace;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", Loc("editor.script_editor.find.toggle_replace").c_str());
    ImGui::SameLine();

    const float fieldX = ImGui::GetCursorPosX();
    const float fieldWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.4f, 140.0f, 360.0f);

    // What to find. Typing selects the first match from where the selection is.
    char queryBuffer[512];
    std::snprintf(queryBuffer, sizeof(queryBuffer), "%s", findQuery.c_str());
    if (doc->findFocusQuery) {
        ImGui::SetKeyboardFocusHere();
        doc->findFocusQuery = false;
    }
    ImGui::SetNextItemWidth(fieldWidth);
    ImGui::InputTextWithHint("##Find", Loc("editor.script_editor.find.hint").c_str(), queryBuffer, sizeof(queryBuffer),
                             ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CallbackHistory, keepArrows);
    fieldActive |= ImGui::IsItemActive();
    if (findQuery != queryBuffer) {
        findQuery = queryBuffer;
        ++findSearchVersion;
        FindNext(false, true);
    }

    // Match Case and Whole Word.
    const auto toggle = [this](const char* label, const char* tooltipKey, bool& value) {
        ImGui::SameLine();
        if (value) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        const bool pressed = ImGui::Button(label);
        if (value) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Loc(tooltipKey).c_str());
        if (pressed) {
            value = !value;
            ++findSearchVersion;
        }
    };
    toggle("Aa", "editor.script_editor.find.match_case", findMatchCase);
    toggle("W##WholeWord", "editor.script_editor.find.whole_word", findWholeWord);
    UpdateFindMatches();

    // Where we are: "3 of 12", or that there's nothing.
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    const int matchCount = static_cast<int>(doc->findMatches.size());
    const int current = CurrentFindMatch();
    if (findQuery.empty()) {
        ImGui::TextDisabled(" ");
    } else if (matchCount == 0) {
        ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.42f, 1.0f), "%s", Loc("editor.script_editor.find.no_results").c_str());
    } else if (current >= 0) {
        ImGui::TextDisabled("%s", LocFmt("editor.script_editor.find.count", {std::to_string(current + 1), std::to_string(matchCount)}).c_str());
    } else {
        ImGui::TextDisabled("%s", LocFmt("editor.script_editor.find.matches", {std::to_string(matchCount)}).c_str());
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(matchCount == 0);
    if (ImGui::ArrowButton("##Previous", ImGuiDir_Up)) FindNext(true);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", Loc("editor.script_editor.find.previous").c_str());
    ImGui::SameLine();
    if (ImGui::ArrowButton("##Next", ImGuiDir_Down)) FindNext(false);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", Loc("editor.script_editor.find.next").c_str());
    ImGui::EndDisabled();

    ImGui::SameLine();
    bool closeRequested = ImGui::Button(ICON_FA_XMARK "##CloseFind");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Loc("editor.script_editor.find.close").c_str());

    // What to put in its place.
    bool replaceActive = false;
    if (doc->findShowReplace && !readOnly) {
        ImGui::SetCursorPosX(fieldX);
        char replaceBuffer[512];
        std::snprintf(replaceBuffer, sizeof(replaceBuffer), "%s", findReplacement.c_str());
        ImGui::SetNextItemWidth(fieldWidth);
        ImGui::InputTextWithHint("##Replace", Loc("editor.script_editor.find.replace_hint").c_str(), replaceBuffer,
                                 sizeof(replaceBuffer), ImGuiInputTextFlags_CallbackHistory, keepArrows);
        replaceActive = ImGui::IsItemActive();
        fieldActive |= replaceActive;
        findReplacement = replaceBuffer;

        ImGui::SameLine();
        ImGui::BeginDisabled(matchCount == 0);
        if (ImGui::Button(Loc("editor.script_editor.find.replace").c_str())) ReplaceCurrentMatch();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", Loc("editor.script_editor.find.replace_tooltip").c_str());
        ImGui::SameLine();
        if (ImGui::Button(Loc("editor.script_editor.find.replace_all").c_str())) ReplaceAllMatches();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", Loc("editor.script_editor.find.replace_all_tooltip").c_str());
        ImGui::EndDisabled();
    }

    ImGui::PopID();
    doc->findFieldActive = fieldActive;
    doc->replaceFieldActive = replaceActive;

    if (closeRequested) CloseFind();
}

// ============================================================================
// Sound preview
// ============================================================================

namespace {
    // OpenAL only runs while the game plays, so editor previews go through
    // SDL's own audio. One preview at a time: starting another replaces it.
    SDL_AudioStream* previewStream = nullptr;

    void PlaySoundPreview(const std::filesystem::path& path) {
        if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            spdlog::error("Sound preview: SDL audio failed to start: {}", SDL_GetError());
            return;
        }

        const std::u8string utf8Path = path.u8string();

        SDL_AudioSpec spec;
        Uint8* data = nullptr;
        Uint32 length = 0;

        if (!SDL_LoadWAV(reinterpret_cast<const char*>(utf8Path.c_str()), &spec, &data, &length)) {
            spdlog::error("Sound preview: SDL_LoadWAV failed for {}: {}", path.string(), SDL_GetError());
            return;
        }

        if (previewStream != nullptr) SDL_DestroyAudioStream(previewStream);

        previewStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);

        if (previewStream == nullptr) {
            spdlog::error("Sound preview: no playback device: {}", SDL_GetError());
            SDL_free(data);
            return;
        }

        SDL_PutAudioStreamData(previewStream, data, static_cast<int>(length));
        SDL_FlushAudioStream(previewStream);
        SDL_free(data);

        SDL_ResumeAudioStreamDevice(previewStream); // device streams start paused
    }
}

// ============================================================================
// AssetEntry hierarchy
// ============================================================================

void AssetEntry::OnDoubleClick(AssetBrowser&) {
    // Default: no-op. Concrete entry types override this for anything that
    // should happen on double-click / Enter.
}

void AssetEntry::OnCtrlLeftClick(AssetBrowser&) {
    // Default: no-op.
}

void AssetEntry::DrawContextMenu(AssetBrowser&) {
    // Default: no extra context-menu content.
}

void DirectoryEntry::OnDoubleClick(AssetBrowser& browser) {
    browser.RequestNavigate(GetPath());
}

void DirectoryEntry::DrawContextMenu(AssetBrowser& browser) {
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.open").c_str())) browser.RequestNavigate(GetPath());
    ImGui::Separator();
    browser.DrawClipboardMenuItems(*this);
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.paste_into_folder").c_str(), nullptr, false, browser.CanPaste())) browser.RequestPaste(GetPath());
    ImGui::Separator();
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.rename").c_str())) browser.RequestRename(GetPath(), true);
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.delete").c_str())) browser.RequestDelete(GetPath(), true);

    ImGui::Separator();

    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.create_folder").c_str())) browser.RequestCreateFolder(GetPath());
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.create_level").c_str())) browser.RequestCreateLevel(GetPath());
    if (ImGui::BeginMenu(Loc("editor.asset_browser.menu.create_file").c_str())) {
        browser.DrawCreateFileSubmenuItems(GetPath());
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(Loc("editor.asset_browser.menu.prefabs").c_str())) {
        browser.DrawCreatePrefabSubmenuItems(GetPath());
        ImGui::EndMenu();
    }
}

void GenericFileEntry::OnDoubleClick(AssetBrowser& browser) {
    if (kind == AssetKind::Script || kind == AssetKind::Shader) {
        browser.RequestOpenScript(GetPath());
        return;
    }
    if (kind == AssetKind::Flipbook) {
        browser.RequestOpenFlipbook(GetPath());
        return;
    }
    if (kind == AssetKind::Prefab) {
        browser.RequestOpenPrefab(GetPath());
        return;
    }
    if (kind == AssetKind::UILayout) {
        browser.RequestOpenUILayout(GetPath());
        return;
    }
    if (kind == AssetKind::SectorPreset) {
        ImGuiDrawFunctions::OpenSectorPresetEditor(AssetBrowser::ToAssetReference(GetPath(), kind));
        return;
    }
    if (kind == AssetKind::Other && AssetBrowser::IsPlainTextFile(GetPath())) {
        browser.RequestOpenScript(GetPath());
        return;
    }
    if (kind == AssetKind::Sound) PlaySoundPreview(GetPath());

    if (kind != AssetKind::Other) browser.RequestConsumeAsFieldReference(kind, GetPath());

}

void GenericFileEntry::OnCtrlLeftClick(AssetBrowser& browser) {
    // The host decides which kinds its edit target takes.
    if (kind != AssetKind::Other) browser.RequestAssignToEditTarget(kind, GetPath());
}

void GenericFileEntry::DrawRenameAndDeleteMenuItems(AssetBrowser& browser) const {
    browser.DrawClipboardMenuItems(*this);
    ImGui::Separator();
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.rename").c_str())) browser.RequestRename(GetPath(), false);
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.delete").c_str())) browser.RequestDelete(GetPath(), false);
}

namespace {
    std::string FormatFileSize(const std::uintmax_t bytes) {
        if (bytes < 1024) return LocFmt("editor.asset_browser.info.size_bytes", {std::to_string(bytes)});

        static constexpr const char* unitKeys[] = {
            "editor.asset_browser.info.size_kb",
            "editor.asset_browser.info.size_mb",
            "editor.asset_browser.info.size_gb",
        };

        double value = static_cast<double>(bytes) / 1024.0;
        std::size_t unit = 0;
        while (value >= 1024.0 && unit + 1 < std::size(unitKeys)) {
            value /= 1024.0;
            ++unit;
        }

        char number[32];
        std::snprintf(number, sizeof(number), "%.1f", value);
        return LocFmt(unitKeys[unit], {number});
    }

    std::string CountLines(const fs::path& path) {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) return {};

        std::size_t newlines = 0;
        bool anyText = false;
        char lastChar = '\n';
        char buffer[64 * 1024];
        while (file.read(buffer, sizeof(buffer)) || file.gcount() > 0) {
            const std::streamsize read = file.gcount();
            anyText = true;
            newlines += static_cast<std::size_t>(std::count(buffer, buffer + read, '\n'));
            lastChar = buffer[read - 1];
        }

        // Same count as the script editor: a last line without a newline still counts.
        const std::size_t lines = !anyText ? 0 : newlines + (lastChar != '\n' ? 1 : 0);
        return LocFmt("editor.asset_browser.info.lines", {std::to_string(lines)});
    }

    void AddSoundInfo(const fs::path& path, std::vector<std::string>& lines) {
        SoundDecoders::Info info;
        std::string error;
        if (!SoundDecoders::ReadInfo(path, info, error) || info.sampleRate <= 0) {
            lines.push_back(Loc("editor.asset_browser.info.sound_unreadable"));
            return;
        }

        char seconds[32];
        std::snprintf(seconds, sizeof(seconds), "%.2f", static_cast<double>(info.frames) / info.sampleRate);
        lines.push_back(LocFmt("editor.asset_browser.info.length", {seconds}));

        const std::string channels =
            info.channels == 1 ? Loc("editor.asset_browser.info.mono")
            : info.channels == 2 ? Loc("editor.asset_browser.info.stereo")
            : LocFmt("editor.asset_browser.info.channels", {std::to_string(info.channels)});
        lines.push_back(LocFmt("editor.asset_browser.info.sound_format", {std::to_string(info.sampleRate), channels}));
    }

    void AddModelInfo(const fs::path& path, std::vector<std::string>& lines) {
        std::string error;
        const std::optional<ModelLoader::ModelData> model =
            ModelLoader::Load(AssetBrowser::ToAssetReference(path, AssetKind::Model), error);
        if (!model.has_value()) {
            lines.push_back(Loc("editor.asset_browser.info.model_unreadable"));
            return;
        }

        std::size_t vertices = 0;
        std::size_t triangles = 0;
        for (const ModelLoader::ModelMesh& mesh : model->meshes) {
            vertices += mesh.vertices.size();
            triangles += mesh.indices.size() / 3;
        }

        lines.push_back(LocFmt("editor.asset_browser.info.model_geometry", {std::to_string(vertices), std::to_string(triangles)}));
        lines.push_back(LocFmt("editor.asset_browser.info.model_parts",
                               {std::to_string(model->meshes.size()), std::to_string(model->materials.size()), std::to_string(model->textures.size())}));
    }
}

void GenericFileEntry::DrawInfoLines() const {
    if (!infoLines.has_value()) {
        std::vector<std::string> lines;

        std::error_code sizeEc;
        const std::uintmax_t bytes = fs::file_size(GetPath(), sizeEc);
        if (!sizeEc) lines.push_back(FormatFileSize(bytes));

        if (kind == AssetKind::Script || kind == AssetKind::Shader || AssetBrowser::IsPlainTextFile(GetPath())) {
            if (std::string count = CountLines(GetPath()); !count.empty()) lines.push_back(std::move(count));
        }
        else if (kind == AssetKind::Sound) AddSoundInfo(GetPath(), lines);
        else if (kind == AssetKind::Model) AddModelInfo(GetPath(), lines);

        infoLines = std::move(lines);
    }

    for (const std::string& line : *infoLines) ImGui::TextDisabled("%s", line.c_str());
}

void GenericFileEntry::DrawContextMenu(AssetBrowser& browser) {
    DrawInfoLines();
    ImGui::Separator();

    if (kind == AssetKind::Script || kind == AssetKind::Shader || AssetBrowser::IsPlainTextFile(GetPath())) {
        if (ImGui::MenuItem(Loc("editor.asset_browser.menu.open_text_editor").c_str())) browser.RequestOpenScript(GetPath());
        ImGui::Separator();
    }
    if (kind == AssetKind::UILayout) {
        if (ImGui::MenuItem(Loc("editor.asset_browser.menu.open_ui_editor").c_str())) browser.RequestOpenUILayout(GetPath());
        ImGui::Separator();
    }
    DrawRenameAndDeleteMenuItems(browser);
}

TextureEntry::TextureEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName)
    : GenericFileEntry(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Texture)
    , textureReference(AssetBrowser::ToAssetReference(absolutePath, AssetKind::Texture)) {}

void TextureEntry::DrawContextMenu(AssetBrowser& browser) {
    // Size in pixels, greyed: information, not an action. The cache may
    // still be loading it (or it failed to decode), hence the fallback.
    if (const EditorTextureCache::Texture* texture = EditorTextureCache::Get(textureReference))
        ImGui::TextDisabled(Loc("editor.asset_browser.menu.texture_size").c_str(), texture->width, texture->height);
    else
        ImGui::TextDisabled("%s", Loc("editor.asset_browser.menu.texture_size_unknown").c_str());
    DrawInfoLines();
    ImGui::Separator();

    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.copy_texture_reference").c_str())) {
        ImGui::SetClipboardText(textureReference.c_str());
    }
    ImGui::Separator();
    DrawRenameAndDeleteMenuItems(browser);
}

PrefabEntry::PrefabEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName)
    : GenericFileEntry(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Prefab)
    , prefabReference(AssetBrowser::ToAssetReference(absolutePath, AssetKind::Prefab)) {}

ModelEntry::ModelEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName)
    : GenericFileEntry(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Model)
    , modelReference(AssetBrowser::ToAssetReference(absolutePath, AssetKind::Model)) {}

std::optional<std::string> ModelEntry::GetThumbnailReference() const {
    if (modelReference.empty()) return std::nullopt;
    return EditorTextureCache::ModelPreviewName(modelReference);
}

std::optional<std::string> PrefabEntry::GetThumbnailReference() const {
    const Level* prefab = Prefab::Get(prefabReference);
    if (prefab == nullptr || prefab->entities.empty()) return std::nullopt;

    const ID root = Prefab::RootOf(*prefab).id;

    // A Model wins over a Sprite: the first one with a file.
    for (const ComponentInstanceID instanceID : prefab->models.InstancesOf(root))
        if (const ComponentModel* model = prefab->models.GetInstance(instanceID); model != nullptr && !model->fileName.empty())
            return EditorTextureCache::ModelPreviewName(model->fileName);

    // Else the prefab entity's first Sprite, north slot (slot 0).
    const ComponentSprite* sprite = prefab->sprites.Get(root);
    if (sprite == nullptr || sprite->textureFileNames[0].empty()) return std::nullopt;

    return sprite->textureFileNames[0];
}

SectorPresetEntry::SectorPresetEntry(std::filesystem::path absolutePath, std::filesystem::path relativePath, std::string displayName)
    : GenericFileEntry(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::SectorPreset)
    , presetReference(AssetBrowser::ToAssetReference(absolutePath, AssetKind::SectorPreset)) {}

std::optional<std::string> SectorPresetEntry::GetThumbnailReference() const {
    const SectorPreset::Data* preset = SectorPreset::Get(presetReference);
    if (preset == nullptr || preset->sector.floors.empty()) return std::nullopt;

    // The floor's first frame wins over the ceiling's.
    const SectorFloor& look = preset->sector.floors.front();
    if (preset->parts & SECTOR_PRESET_FLOOR)
        if (const std::string& texture = look.floor.texture.FirstFrame().texture; !texture.empty()) return texture;
    if (preset->parts & SECTOR_PRESET_CEILING)
        if (const std::string& texture = look.ceiling.texture.FirstFrame().texture; !texture.empty()) return texture;
    return std::nullopt;
}

void LevelEntry::OnDoubleClick(AssetBrowser& browser) {
    browser.RequestOpenLevel(GetPath());
}

void LevelEntry::DrawContextMenu(AssetBrowser& browser) {
    DrawInfoLines();
    ImGui::Separator();

    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.open_level").c_str())) browser.RequestOpenLevel(GetPath());
    ImGui::Separator();
    DrawRenameAndDeleteMenuItems(browser);
}

std::unique_ptr<AssetEntry> CreateAssetEntry(
    const std::filesystem::path& absolutePath,
    const std::filesystem::path& rootDirectory,
    const bool isDirectory
) {
    fs::path relativePath = absolutePath.lexically_relative(rootDirectory);
    std::string displayName = absolutePath.filename().string();

    if (isDirectory)
        return std::make_unique<DirectoryEntry>(absolutePath, std::move(relativePath), std::move(displayName));


    const std::string extension = LowerCopy(absolutePath.extension().string());
    const auto it = kExtensionRegistry.find(extension);

    if (it == kExtensionRegistry.end())
        return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Other);

    switch (it->second) {
        case RegisteredExtensionKind::Texture:
            return std::make_unique<TextureEntry>(absolutePath, std::move(relativePath), std::move(displayName));
        case RegisteredExtensionKind::Sound:
            return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Sound);
        case RegisteredExtensionKind::Script:
            return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Script);
        case RegisteredExtensionKind::Model:
            return std::make_unique<ModelEntry>(absolutePath, std::move(relativePath), std::move(displayName));
        case RegisteredExtensionKind::Flipbook:
            return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Flipbook);
        case RegisteredExtensionKind::Font:
            return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Font);
        case RegisteredExtensionKind::Prefab:
            return std::make_unique<PrefabEntry>(absolutePath, std::move(relativePath), std::move(displayName));
        case RegisteredExtensionKind::UILayout:
            return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::UILayout);
        case RegisteredExtensionKind::SectorPreset:
            return std::make_unique<SectorPresetEntry>(absolutePath, std::move(relativePath), std::move(displayName));
        case RegisteredExtensionKind::Level:
            return std::make_unique<LevelEntry>(absolutePath, std::move(relativePath), std::move(displayName));
        case RegisteredExtensionKind::SoundBank:
            return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::SoundBank);
        case RegisteredExtensionKind::Shader:
            return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Shader);
        case RegisteredExtensionKind::Icon:
            return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Icon);
    }

    return std::make_unique<GenericFileEntry>(absolutePath, std::move(relativePath), std::move(displayName), AssetKind::Other);
}

// ============================================================================
// AssetBrowser
// ============================================================================

const char* AssetBrowser::DragDropPayloadTypeFor(const AssetKind kind) {
    switch (kind) {
        case AssetKind::Texture: return "TILKY_ASSET_TEXTURE";
        case AssetKind::Sound:   return "TILKY_ASSET_SOUND";
        case AssetKind::Script:  return "TILKY_ASSET_SCRIPT";
        case AssetKind::Model:   return "TILKY_ASSET_MODEL";
        case AssetKind::Flipbook: return "TILKY_ASSET_FLIPBOOK";
        case AssetKind::Font:    return "TILKY_ASSET_FONT";
        case AssetKind::Prefab:  return "TILKY_ASSET_PREFAB";
        case AssetKind::SectorPreset: return "TILKY_ASSET_SECTOR_PRESET";
        case AssetKind::SoundBank: return "TILKY_ASSET_SOUND_BANK";
        case AssetKind::Shader:  return "TILKY_ASSET_SHADER";
        case AssetKind::Icon:    return "TILKY_ASSET_ICON";
        default:                 return "TILKY_ASSET_OTHER";
    }
}

const char* AssetBrowser::MoveEntryPayloadType() {
    return kMoveEntryPayloadType;
}

std::string AssetBrowser::ToAssetReference(const std::filesystem::path& absolutePath, const AssetKind kind) {
    switch (kind) {
        case AssetKind::Texture:return RelativeOrFallback(absolutePath,ProjectManager::GetAssetsPath()).generic_string();

        case AssetKind::Model: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        case AssetKind::Flipbook: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        case AssetKind::Font: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        case AssetKind::Prefab: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        case AssetKind::SectorPreset: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        case AssetKind::SoundBank: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        case AssetKind::Icon: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        // With its extension, as Lua and Shader fields name it.
        case AssetKind::Shader: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        // Sounds keep their extension: "open.wav" and "open.mp3" are two sounds.
        case AssetKind::Sound: return RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath()).generic_string();

        case AssetKind::Script: {
            fs::path rel = RelativeOrFallback(absolutePath, ProjectManager::GetAssetsPath());
            rel.replace_extension();
            return rel.generic_string();
        }

        default: return absolutePath.filename().string();
    }
}

std::filesystem::path AssetBrowser::FromAssetReference(const std::string& reference, const AssetKind kind) {
    fs::path path = ProjectManager::GetAssetsPath() / fs::path(reference).lexically_normal();
    if (kind == AssetKind::Script && !path.has_extension()) path += ".lua";
    return path;
}

bool AssetBrowser::RevealAsset(const std::filesystem::path& absolutePath) {
    if (rootDirectory.empty()) return false;

    std::error_code ec;
    if (!fs::is_regular_file(absolutePath, ec)) return false;

    const fs::path folder = absolutePath.parent_path();
    if (!IsPathWithinRoot(folder)) return false;

    if (folder != currentDirectory) NavigateTo(folder);
    if (currentDirectory != folder) return false;

    // A leftover search would hide the file being revealed.
    searchBuffer[0] = '\0';
    selectedFile = absolutePath;
    scrollToSelected = true;
    return true;
}

void AssetBrowser::SetRootDirectory(const std::filesystem::path& root) {
    if (!fs::exists(root)) {
        try {
            fs::create_directories(root);
            spdlog::warn("Asset browser: created missing asset root folder: {}", root.string());
        }
        catch (const fs::filesystem_error& e) {
            spdlog::error("Asset browser: failed to create asset root folder {}: {}", root.string(), e.what());
        }
    }

    rootDirectory = root;
    currentDirectory = root;
    selectedFile.clear();
    pendingConfirmedPath.reset();
    searchBuffer[0] = '\0';
    lastOperationError.clear();
    externalDragHovering = false;
    activeModal = AssetBrowserModalState{};

    ScanCurrentDirectory();

    // The scripts that were open when this project was last closed.
    RestoreOpenScripts();
}

void AssetBrowser::Refresh() {
    // The layout and level scans below each list Assets; one walk serves
    // them all (three, each a full walk, right after a move or add).
    const AssetFileIndex::ScopedReuse oneWalk;

    ScanCurrentDirectory();

    // A UI layout may have been made, moved, renamed or deleted.
    UILayouts::Rescan();

    // A level too: the project's level list and order follow.
    MapEditorInternal::UpdateLevels();
}

bool AssetBrowser::IsPathWithinRoot(const std::filesystem::path& absolutePath) const {
    std::error_code ec;

    const fs::path canonicalRoot = fs::weakly_canonical(rootDirectory, ec);
    if (ec) return false;

    const fs::path canonicalCandidate = fs::weakly_canonical(absolutePath, ec);
    if (ec) return false;

    const fs::path rel = canonicalCandidate.lexically_relative(canonicalRoot);
    if (rel.empty()) return false;
    if (rel == ".") return true;

    return *rel.begin() != "..";
}

std::string AssetBrowser::DisplayRelative(const std::filesystem::path& absolutePath) const {
    const fs::path relative = absolutePath.lexically_relative(rootDirectory);

    if (relative.empty() || relative == ".")
        return rootDirectory.filename().empty() ? std::string("Assets") : rootDirectory.filename().string();

    return relative.generic_string();
}

AssetEntry* AssetBrowser::FindEntry(const std::filesystem::path& absolutePath) const {
    for (const std::unique_ptr<AssetEntry>& entry : entries) if (entry->GetPath() == absolutePath) return entry.get();
    return nullptr;
}

void AssetBrowser::ClearSelectionUnder(const std::filesystem::path& removedPath) {
    if (selectedFile.empty()) return;

    if (selectedFile == removedPath) {
        selectedFile.clear();
        return;
    }

    // Also clear if the selection was somewhere inside a recursively
    // deleted folder.
    const fs::path rel = selectedFile.lexically_relative(removedPath);
    if (!rel.empty() && *rel.begin() != "..") {
        selectedFile.clear();
    }
}

void AssetBrowser::NavigateTo(const std::filesystem::path& absoluteDirectory) {
    if (!IsPathWithinRoot(absoluteDirectory)) return;
    if (!fs::exists(absoluteDirectory) || !fs::is_directory(absoluteDirectory)) return;

    currentDirectory = absoluteDirectory;
    searchBuffer[0] = '\0';
    ScanCurrentDirectory();
}

void AssetBrowser::NavigateToParent() {
    if (currentDirectory == rootDirectory) return; // never step above the allowed root

    NavigateTo(currentDirectory.parent_path());
}

void AssetBrowser::ScanCurrentDirectory() {
    entries.clear();
    scanFailed = false;

    if (currentDirectory.empty()) {
        scanFailed = true;
        return;
    }

    std::error_code ec;
    if (!fs::exists(currentDirectory, ec) || !fs::is_directory(currentDirectory, ec)) {
        // The directory we were showing has disappeared out from under us
        // (deleted externally, or deleted through this browser while a
        // stale reference to it was still current). Fall back to the asset
        // root instead of getting stuck showing a dead directory.
        spdlog::warn("Asset browser: current directory disappeared, returning to root: {}", currentDirectory.string());
        currentDirectory = rootDirectory;
        selectedFile.clear();

        std::error_code rootEc;
        if (!fs::exists(currentDirectory, rootEc) || !fs::is_directory(currentDirectory, rootEc)) {
            scanFailed = true;
            return;
        }
    }

    try {
        for (const auto& dirEntry : fs::directory_iterator(currentDirectory)) {
            try {
                const fs::path absolutePath = dirEntry.path();
                if (IsHidden(absolutePath)) continue;

                const bool isDirectory = dirEntry.is_directory();
                if (!isDirectory && !dirEntry.is_regular_file()) continue; // skip devices, broken symlinks, etc.

                entries.push_back(CreateAssetEntry(absolutePath, rootDirectory, isDirectory));
            }
            catch (const fs::filesystem_error& e) {
                // One bad entry (broken symlink, permission issue, etc.)
                // must not take the whole listing down with it.
                spdlog::warn("Asset browser: skipping inaccessible entry: {}", e.what());
            }
        }
    }
    catch (const fs::filesystem_error& e) {
        spdlog::warn("Asset browser: failed to read directory {}: {}", currentDirectory.string(), e.what());
        entries.clear();
        scanFailed = true;
        return;
    }

    std::ranges::sort(entries, [](const std::unique_ptr<AssetEntry>& a, const std::unique_ptr<AssetEntry>& b) {
        const bool aDir = a->GetType() == AssetEntryType::Directory;
        const bool bDir = b->GetType() == AssetEntryType::Directory;
        if (aDir != bDir) return aDir; // directories before files
        return LowerCopy(a->GetDisplayName()) < LowerCopy(b->GetDisplayName());
    });
}

bool AssetBrowser::ImportExternalFile(const std::filesystem::path& sourceAbsolutePath) {
    if (currentDirectory.empty()) return false;

    std::error_code existsEc;
    if (!fs::exists(sourceAbsolutePath, existsEc) || existsEc) {
        lastOperationError = LocFmt("editor.asset_browser.error.dropped_missing", {sourceAbsolutePath.string()});
        spdlog::warn("Asset browser: {}", lastOperationError);
        return false;
    }

    // A WAD isn't copied in: its walls and flats are extracted (after a
    // notice about whose they are) - see WadImport.
    if (WadImport::IsWadFile(sourceAbsolutePath)) {
        lastOperationError = WadImport::Begin(this, sourceAbsolutePath, rootDirectory, currentDirectory);
        if (!lastOperationError.empty()) spdlog::warn("Asset browser: {}", lastOperationError);
        return lastOperationError.empty();
    }

    std::error_code isDirEc;
    const bool sourceIsDirectory = fs::is_directory(sourceAbsolutePath, isDirEc);

    // Auto-uniquify on a name collision (matches the existing "(2)", "(3)",
    // ... convention rather than prompting to overwrite, since importing
    // happens from an asynchronous OS drop callback with no good place to
    // block for a confirmation dialog).
    const fs::path destination = FreeCopyPath(currentDirectory, sourceAbsolutePath, sourceIsDirectory);

    std::error_code copyEc;
    if (sourceIsDirectory) {
        // Directory drop: copy the whole subtree, preserving its internal
        // structure, rather than leaving this unimplemented - a plain
        // recursive fs::copy is enough to do this safely.
        fs::copy(sourceAbsolutePath, destination, fs::copy_options::recursive, copyEc);
    }
    else fs::copy_file(sourceAbsolutePath, destination, fs::copy_options::none, copyEc);


    if (copyEc) {
        lastOperationError = LocFmt("editor.asset_browser.error.import", {sourceAbsolutePath.filename().string(), copyEc.message()});
        spdlog::error("Asset browser: {}", lastOperationError);
        return false;
    }

    spdlog::info("Asset browser: imported {} -> {}", sourceAbsolutePath.string(), destination.string());
    lastOperationError.clear();

    if (!sourceIsDirectory && ModelLoader::IsModelFile(sourceAbsolutePath))
        ImportModelDependencies(sourceAbsolutePath, destination);

    selectedFile = destination;
    Refresh();
    return true;
}

void AssetBrowser::ImportModelDependencies(const std::filesystem::path& sourceModel, const std::filesystem::path& importedModel) {
    std::vector<ModelLoader::ModelDependency> dependencies;
    std::string errorMessage;

    // Resolved against the source folder only: the model is not inside the
    // project yet, so the project's Assets folder says nothing about it.
    if (!ModelLoader::CollectDependencies(sourceModel, {}, dependencies, errorMessage)) {
        lastOperationError = LocFmt("editor.asset_browser.error.model_unreadable", {importedModel.filename().string(), errorMessage});
        spdlog::error("Asset browser: {}", lastOperationError);
        return;
    }

    const fs::path sourceDirectory = sourceModel.parent_path().lexically_normal();
    const fs::path importDirectory = importedModel.parent_path();

    std::vector<std::string> missing;
    int copied = 0;

    for (const ModelLoader::ModelDependency& dependency : dependencies) {
        if (dependency.status == ModelLoader::DependencyStatus::Embedded) continue;

        if (dependency.status == ModelLoader::DependencyStatus::Missing) {
            missing.push_back(dependency.reference);
            continue;
        }

        const fs::path relative = dependency.resolvedPath.lexically_relative(sourceDirectory);
        const bool insideSource = !relative.empty() && *relative.begin() != "..";
        const fs::path target = importDirectory / (insideSource ? relative : dependency.resolvedPath.filename());

        std::error_code ec;
        if (fs::exists(target, ec)) {
            spdlog::info("Asset browser: model dependency already present, kept: {}", target.string());
            continue;
        }

        fs::create_directories(target.parent_path(), ec);
        fs::copy_file(dependency.resolvedPath, target, fs::copy_options::none, ec);

        if (ec) {
            missing.push_back(dependency.reference + " (copy failed: " + ec.message() + ")");
            continue;
        }

        ++copied;
        spdlog::info("Asset browser: imported model dependency {} -> {}", dependency.resolvedPath.string(), target.string());
    }

    if (missing.empty()) return;

    std::string list;
    for (const std::string& name : missing) list += (list.empty() ? "" : ", ") + name;

    lastOperationError = LocFmt("editor.asset_browser.error.model_dependencies_missing",
                                {importedModel.filename().string(), std::to_string(copied), list});
    spdlog::warn("Asset browser: {}", lastOperationError);
}

bool AssetBrowser::IsScreenPointInside(const float screenX, const float screenY) const {
    return screenX >= lastWindowScreenMinX && screenX <= lastWindowScreenMaxX &&
           screenY >= lastWindowScreenMinY && screenY <= lastWindowScreenMaxY;
}

void AssetBrowser::SetExternalDragHovering(const bool isHovering) {
    externalDragHovering = isHovering;
}

namespace {
    // Pinned folders, relative to the Assets folder, shared by every browser
    // (map and UI editor) and reloaded whenever the project changes.
    struct PinnedFolders {
        fs::path file;
        std::vector<std::string> relative;
    };

    PinnedFolders& Pins(const fs::path& root) {
        static PinnedFolders pins;
        const fs::path file = root.parent_path() / "PinnedFolders.txt";
        if (pins.file != file) {
            pins.file = file;
            pins.relative.clear();
            std::ifstream in(file);
            for (std::string line; std::getline(in, line);)
                if (!line.empty()) pins.relative.push_back(line);
        }
        return pins;
    }

    std::string PinKey(const fs::path& root, const fs::path& folder) {
        return folder.lexically_normal().lexically_relative(root.lexically_normal()).generic_string();
    }

    bool IsPinned(const fs::path& root, const fs::path& folder) {
        const std::vector<std::string>& list = Pins(root).relative;
        return std::ranges::find(list, PinKey(root, folder)) != list.end();
    }

    void SavePins(const PinnedFolders& pins) {
        std::ofstream out(pins.file, std::ios::trunc);
        for (const std::string& line : pins.relative) out << line << '\n';
        if (!out) spdlog::error("Asset browser: failed to save pinned folders to {}", pins.file.string());
    }

    void SetPinned(const fs::path& root, const std::string& key, const bool pinned) {
        PinnedFolders& pins = Pins(root);
        std::erase(pins.relative, key);
        if (pinned) pins.relative.push_back(key);
        SavePins(pins);
    }

    // True when `key` is `folderKey` itself or a folder somewhere inside it.
    bool KeyIsUnder(const std::string& key, const std::string& folderKey) {
        return key == folderKey || (key.size() > folderKey.size() && key.starts_with(folderKey) && key[folderKey.size()] == '/');
    }

    // A folder was renamed or moved: pins on it (or inside it) follow.
    void RenamePinned(const fs::path& root, const fs::path& oldPath, const fs::path& newPath) {
        PinnedFolders& pins = Pins(root);
        const std::string oldKey = PinKey(root, oldPath);
        const std::string newKey = PinKey(root, newPath);
        bool changed = false;
        for (std::string& key : pins.relative) {
            if (!KeyIsUnder(key, oldKey)) continue;
            key = newKey + key.substr(oldKey.size());
            changed = true;
        }
        if (changed) SavePins(pins);
    }

    // A folder was deleted: drop pins on it and on anything inside it.
    void RemovePinnedUnder(const fs::path& root, const fs::path& deletedPath) {
        PinnedFolders& pins = Pins(root);
        const std::string deletedKey = PinKey(root, deletedPath);
        if (std::erase_if(pins.relative, [&](const std::string& key) { return KeyIsUnder(key, deletedKey); }) > 0)
            SavePins(pins);
    }
}

void AssetBrowser::DrawPinFolderButton() {
    if (rootDirectory.empty()) return;

    // A selected (highlighted) folder tile is pinned instead of the folder being shown.
    std::error_code ec;
    const fs::path target = !selectedFile.empty() && fs::is_directory(selectedFile, ec) ? selectedFile : currentDirectory;

    const bool pinned = IsPinned(rootDirectory, target);
    const std::string label = Localisation::Get(pinned ? "editor.asset_browser.unpin_folder" : "editor.asset_browser.pin_folder");
    const float width = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;

    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > width) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - width);

    if (ImGui::Button((label + "##PinFolder").c_str())) SetPinned(rootDirectory, PinKey(rootDirectory, target), !pinned);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Localisation::Get("editor.tooltip.asset_browser_pin").c_str());
}

void AssetBrowser::DrawBreadcrumbs() {
    const bool atRoot = (currentDirectory == rootDirectory);

    ImGui::BeginDisabled(atRoot);
    bool upPressed;

    if (iconFont != nullptr) {
        // Icon and word as one button: the arrow from the icon font, the
        // rest in the normal font, laid out by hand inside the frame.
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        const float iconSize = ImGui::GetFontSize() * 0.75f;
        const std::string& upLabel = Loc("editor.asset_browser.up");
        const ImVec2 textSize = ImGui::CalcTextSize(upLabel.c_str());
        const ImVec2 padding = ImGui::GetStyle().FramePadding;
        const float gap = 5.0f;

        upPressed = ImGui::Button("##Up", ImVec2(padding.x * 2.0f + iconSize + gap + textSize.x, ImGui::GetFrameHeight()));

        const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddText(iconFont, iconSize,
                          ImVec2(cursor.x + padding.x, cursor.y + (ImGui::GetFrameHeight() - iconSize) * 0.5f),
                          textColor, ICON_FA_ARROW_UP);
        drawList->AddText(ImVec2(cursor.x + padding.x + iconSize + gap, cursor.y + padding.y), textColor, upLabel.c_str());
    }
    else upPressed = ImGui::Button(("^ " + Loc("editor.asset_browser.up") + "##Up").c_str());

    if (upPressed)
        NavigateToParent();
    ImGui::EndDisabled();

    // Dropping a dragged entry onto "^ Up" moves it to the parent folder,
    // matching a normal file explorer's breadcrumb trail. Skipped entirely
    // while disabled (atRoot): there's no parent to move to in that state.
    if (!atRoot && DrawMoveDropTarget(currentDirectory.parent_path())) {
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                             IM_COL32(120, 220, 120, 255), 3.0f, 0, 2.0f);
    }

    ImGui::SameLine(0.0f, 10.0f);

    const std::string rootLabel = rootDirectory.filename().empty() ? std::string("Assets") : rootDirectory.filename().string();

    if (ImGui::SmallButton(rootLabel.c_str())) NavigateTo(rootDirectory);

    if (DrawMoveDropTarget(rootDirectory)) {
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                             IM_COL32(120, 220, 120, 255), 3.0f, 0, 2.0f);
    }

    const fs::path relative = currentDirectory.lexically_relative(rootDirectory);

    if (relative != ".") {
        fs::path accumulated = rootDirectory;
        int segmentIndex = 0;

        for (const auto& part : relative) {
            accumulated /= part;

            ImGui::PushID(segmentIndex++);
            ImGui::SameLine(0.0f, 2.0f);
            ImGui::TextUnformatted("/");
            ImGui::SameLine(0.0f, 2.0f);

            if (ImGui::SmallButton(part.string().c_str())) NavigateTo(accumulated);

            // Every breadcrumb segment is a valid "move here" target too,
            // exactly like the root button above.
            if (DrawMoveDropTarget(accumulated)) {
                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                     IM_COL32(120, 220, 120, 255), 3.0f, 0, 2.0f);
            }

            ImGui::PopID();
        }
    }

    // Pinned folders: one button each, right-aligned on this line. Folders
    // removed outside the browser are skipped but stay pinned.
    std::vector<std::pair<std::string, fs::path>> pinned;
    for (const std::string& key : Pins(rootDirectory).relative) {
        const fs::path folder = rootDirectory / fs::path(key);
        std::error_code ec;
        if (fs::is_directory(folder, ec)) pinned.emplace_back(key, folder);
    }
    if (pinned.empty()) return;

    const float spacing = 4.0f;
    float totalWidth = -spacing;
    for (const auto& [key, folder] : pinned)
        totalWidth += ImGui::CalcTextSize(folder.filename().string().c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f + spacing;

    ImGui::SameLine(0.0f, 10.0f);
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > totalWidth) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - totalWidth);

    std::optional<std::string> unpin;
    for (size_t i = 0; i < pinned.size(); ++i) {
        const auto& [key, folder] = pinned[i];
        if (i > 0) ImGui::SameLine(0.0f, spacing);

        ImGui::PushID(("Pinned/" + key).c_str());
        if (ImGui::SmallButton(folder.filename().string().c_str())) NavigateTo(folder);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", key.c_str());

        if (DrawMoveDropTarget(folder)) {
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                 IM_COL32(120, 220, 120, 255), 3.0f, 0, 2.0f);
        }

        if (ImGui::BeginPopupContextItem("PinnedFolderContext")) {
            if (ImGui::MenuItem(Localisation::Get("editor.asset_browser.unpin").c_str())) unpin = key;
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }

    if (unpin.has_value()) SetPinned(rootDirectory, *unpin, false);
}

void AssetBrowser::DrawSearchBar() {
    const float clearSize = ImGui::GetFrameHeight();

    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - clearSize - 4.0f);
    ImGui::InputTextWithHint("##AssetBrowserSearch", Loc("editor.asset_browser.search_hint").c_str(), searchBuffer, sizeof(searchBuffer));

    ImGui::SameLine(0.0f, 4.0f);

    bool clearPressed;

    if (iconFont != nullptr) {
        ImGui::PushFont(iconFont, ImGui::GetFontSize() * 0.75f);
        clearPressed = ImGui::Button(ICON_FA_XMARK "##ClearSearch", ImVec2(clearSize, clearSize));
        ImGui::PopFont();
    }
    else clearPressed = ImGui::Button("x##ClearSearch", ImVec2(clearSize, clearSize));

    if (clearPressed) searchBuffer[0] = '\0';
}

bool AssetBrowser::DrawMoveDropTarget(const std::filesystem::path& destinationDirectory) {
    if (!ImGui::BeginDragDropTarget()) return false;

    // Only one of these ever actually matches the drag in progress this
    // frame - see kMoveEntryPayloadType's comment for why an entry never
    // offers more than one payload type at once - so probing all of them
    // here is how a drop target stays agnostic to which one a given
    // dragged entry happened to be offering.
    static constexpr std::array<AssetKind, 9> kFieldReferenceKinds = {
        AssetKind::Texture, AssetKind::Sound, AssetKind::Script, AssetKind::Model, AssetKind::Flipbook, AssetKind::Font,
        AssetKind::SoundBank, AssetKind::Shader, AssetKind::Icon
    };

    for (const AssetKind kind : kFieldReferenceKinds) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloadTypeFor(kind))) {
            HandleDroppedMove(kind, *payload, destinationDirectory);
        }
    }

    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kMoveEntryPayloadType)) {
        HandleDroppedMove(AssetKind::Other, *payload, destinationDirectory);
    }

    AcceptEntityPrefabDrop(destinationDirectory);

    ImGui::EndDragDropTarget();
    return true;
}

void AssetBrowser::AcceptEntityPrefabDrop(const std::filesystem::path& destinationDirectory) {
    const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(MapEditorInternal::ENTITY_REF_PAYLOAD);
    if (payload == nullptr) return;

    MapEditorInternal::LevelObjectDragPayload dragged;
    std::memcpy(&dragged, payload->Data, sizeof(dragged));

    // A canvas drag has been moving the entity along; dropping it here
    // shouldn't move it.
    if (dragged.fromCanvas) MapEditorInternal::RevertCanvasEntityDrag();

    pendingEntityPrefab = PendingEntityPrefab{dragged.id, destinationDirectory};
}

void AssetBrowser::PerformPendingPrefab() {
    if (!pendingEntityPrefab.has_value()) return;

    const PendingEntityPrefab pending = *pendingEntityPrefab;
    pendingEntityPrefab.reset();

    std::string error;
    const fs::path created = MapEditorInternal::CreatePrefabFromEntity(pending.entityID, pending.destinationDirectory, &error);

    if (created.empty()) {
        lastOperationError = LocFmt("editor.asset_browser.error.create_prefab", {error});
        spdlog::error("Asset browser: {}", lastOperationError);
        return;
    }

    lastOperationError.clear();
    selectedFile = created;
    Refresh();
    MapEditorInternal::RescanEntityPalette();
}

void AssetBrowser::HandleDroppedMove(const AssetKind kind, const ImGuiPayload& payload, const std::filesystem::path& destinationDirectory) {
    // Deliberately just records the request - see this function's header
    // comment for why calling TryMoveEntry()/Refresh() here (synchronously,
    // from inside DrawEntries()'s loop over `entries` for a folder-tile
    // drop) is not safe. `destinationDirectory` is copied into the struct
    // by value here, while it's still guaranteed valid, before anything
    // has a chance to invalidate it.
    pendingMove = AssetBrowserPendingMove{
        fs::path(static_cast<const char*>(payload.Data)),
        destinationDirectory,
        kind
    };
}

void AssetBrowser::PerformPendingMove() {
    if (!pendingMove.has_value()) return;

    const AssetBrowserPendingMove move = *pendingMove;
    pendingMove.reset();

    std::error_code isDirEc;
    const bool sourceIsDirectory = fs::is_directory(move.source, isDirEc);

    fs::path newPath;
    std::string error;
    if (TryMoveEntry(move.source, sourceIsDirectory, move.destinationDirectory, newPath, error)) {
        if (selectedFile == move.source) selectedFile = newPath;
        if (pendingConfirmedPath.has_value() && *pendingConfirmedPath == move.source) pendingConfirmedPath = newPath;

        if (newPath != move.source) NotifyAssetReferenceRenamed(move.kind, move.source, newPath);
        if (sourceIsDirectory) RenamePinned(rootDirectory, move.source, newPath);

        lastOperationError.clear();
        Refresh();
    }
    else {
        lastOperationError = error;
        spdlog::warn("Asset browser: {}", error);
    }
}

void AssetBrowser::PerformPendingCopy() {
    if (!pendingCopy.has_value()) return;

    const PendingCopy copy = *pendingCopy;
    pendingCopy.reset();

    std::error_code isDirEc;
    const bool sourceIsDirectory = fs::is_directory(copy.source, isDirEc);

    fs::path newPath;
    std::string error;
    if (!TryCopyEntry(copy.source, sourceIsDirectory, copy.destinationDirectory, newPath, error)) {
        lastOperationError = error;
        spdlog::warn("Asset browser: {}", error);
        return;
    }

    lastOperationError.clear();

    // A model's textures and side files, for a copy in another folder.
    if (!sourceIsDirectory && ModelLoader::IsModelFile(copy.source))
        ImportModelDependencies(copy.source, newPath);

    if (copy.destinationDirectory == currentDirectory) selectedFile = newPath;

    Refresh();
    MapEditorInternal::RescanEntityPalette();
}

void AssetBrowser::RequestCopy(const AssetEntry& entry) {
    clipboard = Clipboard{entry.GetPath(), entry.GetAssetKind(), false};
}

void AssetBrowser::RequestCut(const AssetEntry& entry) {
    clipboard = Clipboard{entry.GetPath(), entry.GetAssetKind(), true};
}

void AssetBrowser::RequestDuplicate(const std::filesystem::path& absolutePath) {
    pendingCopy = PendingCopy{absolutePath, absolutePath.parent_path()};
}

void AssetBrowser::RequestPaste(const std::filesystem::path& destinationDirectory) {
    if (!clipboard.has_value()) return;

    if (clipboard->cut) {
        pendingMove = AssetBrowserPendingMove{clipboard->source, destinationDirectory, clipboard->kind};
        clipboard.reset();
    }
    else pendingCopy = PendingCopy{clipboard->source, destinationDirectory};
}

void AssetBrowser::DrawClipboardMenuItems(const AssetEntry& entry) {
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.copy").c_str(), "Ctrl+C")) RequestCopy(entry);
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.cut").c_str(), "Ctrl+X")) RequestCut(entry);
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.duplicate").c_str(), "Ctrl+D")) RequestDuplicate(entry.GetPath());
}

// See this function's declaration in AssetBrowser.hpp for the full
// rationale. LevelManager::RenameTextureReference() /
// RenameSoundReference() / RenameScriptReference() do not exist yet - this
// will not compile until they're added there.
void AssetBrowser::NotifyAssetReferenceRenamed(
    const AssetKind kind, const std::filesystem::path& oldAbsolutePath, const std::filesystem::path& newAbsolutePath
) {
    if (kind == AssetKind::Other) return; // folders / Levels / non-tracked files: nothing references these by name

    const std::string oldReference = ToAssetReference(oldAbsolutePath, kind);
    const std::string newReference = ToAssetReference(newAbsolutePath, kind);
    if (oldReference == newReference) return;

    switch (kind) {
        case AssetKind::Texture:
            LevelManager::RenameTextureReference(oldReference, newReference);
            // Flipbook frames name textures too: the files on disk and any
            // flipbook open in the editor (which may have unsaved changes).
            FlipbookIO::RenameTextureReferenceInProject(oldReference, newReference);
            flipbookEditor.RenameTextureReference(oldReference, newReference);
            if (DefaultAssets::RenameTextureReference(oldReference, newReference) && !MapEditorInternal::SaveProjectSettings())
                spdlog::error("Couldn't save the renamed default texture to the project settings");
            if (PostShaders::RenameTextureReference(oldReference, newReference) && !MapEditorInternal::SaveProjectSettings())
                spdlog::error("Couldn't save the renamed post shader texture to the project settings");
            break;
        case AssetKind::Flipbook:
            LevelManager::RenameFlipbookReference(oldReference, newReference);
            FlipbookLibrary::Invalidate(oldReference);
            flipbookEditor.OnFileMoved(oldAbsolutePath, newAbsolutePath);
            break;
        case AssetKind::Sound:
            LevelManager::RenameSoundReference(oldReference, newReference);
            if (DefaultAssets::RenameSoundReference(oldReference, newReference) && !MapEditorInternal::SaveProjectSettings())
                spdlog::error("Couldn't save the renamed default sound to the project settings");
            break;
        case AssetKind::Script:  LevelManager::RenameScriptReference(oldReference, newReference); break;
        case AssetKind::Model:   LevelManager::RenameModelReference(oldReference, newReference); break;
        case AssetKind::Font:
            LevelManager::RenameFontReference(oldReference, newReference);
            if (DefaultAssets::RenameFontReference(oldReference, newReference) && !MapEditorInternal::SaveProjectSettings())
                spdlog::error("Couldn't save the renamed default font to the project settings");
            break;
        case AssetKind::Prefab:
            LevelManager::RenamePrefabReference(oldReference, newReference);
            Prefab::Invalidate(oldReference);
            prefabEditor.OnFileMoved(oldAbsolutePath, newAbsolutePath);
            break;
        case AssetKind::SoundBank: {
            ProjectManager::MidiSettings midi = ProjectManager::GetMidiSettings();
            bool renamed = false;
            if (midi.soundFont == oldReference) { midi.soundFont = newReference; renamed = true; }
            if (midi.oplBank == oldReference) { midi.oplBank = newReference; renamed = true; }
            if (renamed && !ProjectManager::SetMidiSettings(midi))
                spdlog::error("Couldn't save the renamed MIDI instrument bank to project.tilky");
            break;
        }
        case AssetKind::Shader:
            LevelManager::RenameShaderReference(oldReference, newReference);
            if (PostShaders::RenameReference(oldReference, newReference) && !MapEditorInternal::SaveProjectSettings())
                spdlog::error("Couldn't save the renamed default post shader to the project settings");
            break;
        case AssetKind::Icon: {
            ProjectManager::GameWindowSettings gameWindow = ProjectManager::GetGameWindowSettings();
            if (gameWindow.icon == oldReference) {
                gameWindow.icon = newReference;
                if (!ProjectManager::SetGameWindowSettings(gameWindow))
                    spdlog::error("Couldn't save the renamed game window icon to project.tilky");
            }
            break;
        }
        case AssetKind::SectorPreset:
            if (LevelManager::HasCurrentLevel())
                SectorPreset::RenameReference(LevelManager::CurrentLevel(), oldReference, newReference);
            else SectorPreset::Invalidate(oldReference);
            ImGuiDrawFunctions::SectorPresetFileMoved(oldReference, newReference);
            break;
        default: break; // AssetKind::Other already handled above; AssetKind::Folder does not exist as a GetAssetKind() value
    }
}


void AssetBrowser::DrawEntryTile(AssetEntry& entry, const float tileSize, const ThumbnailProvider& thumbnailProvider) {
    const bool isDirectory = entry.GetType() == AssetEntryType::Directory;
    const bool isSelected = !selectedFile.empty() && selectedFile == entry.GetPath();
    const float labelHeight = ImGui::GetTextLineHeight() + 6.0f;

    ImGui::BeginGroup();

    const ImVec2 topLeft = ImGui::GetCursorScreenPos();

    const bool clicked = ImGui::Selectable(
        "##EntryTile",
        isSelected,
        ImGuiSelectableFlags_AllowDoubleClick,
        ImVec2(tileSize, tileSize + labelHeight)
    );

    if (isSelected && scrollToSelected) {
        ImGui::SetScrollHereY(0.5f);
        scrollToSelected = false;
    }

    if (clicked) {
        selectedFile = entry.GetPath();
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) entry.OnDoubleClick(*this);
        else if (ImGui::GetIO().KeyCtrl) entry.OnCtrlLeftClick(*this);
    }

    if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        selectedFile = entry.GetPath(); // right-click selects the target before its context menu opens

    // Drag source: every entry can be picked up and dropped onto a folder
    // tile / breadcrumb / the "^ Up" button elsewhere in this browser to
    // move it there, like a normal file explorer - see
    // DrawMoveDropTarget(). A file with a field-reference AssetKind
    // (Texture/Sound/Script) keeps offering exactly the payload type it
    // always has instead of the move type, so existing field widgets
    // elsewhere are unaffected; DrawMoveDropTarget() already knows to
    // accept that same payload as a move too, so nothing is lost.
    // SourceNoHoldToOpenOthers: by default ImGui opens any collapsed tree node
    // or CollapsingHeader the cursor rests on for ~0.7s while a payload is
    // live. Dragging a texture across an inspector would then expand sections
    // under the cursor and shove the target field out from under it. Nothing
    // in this editor wants that behavior, so opt out for every payload we make.
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
        selectedFile = entry.GetPath(); // dragging an item selects it too

        const std::string payloadPath = entry.GetPath().string();

        if (!isDirectory && entry.GetAssetKind() != AssetKind::Other) {
            ImGui::SetDragDropPayload(
                DragDropPayloadTypeFor(entry.GetAssetKind()),
                payloadPath.c_str(),
                payloadPath.size() + 1
            );
        }
        else {
            ImGui::SetDragDropPayload(
                kMoveEntryPayloadType,
                payloadPath.c_str(),
                payloadPath.size() + 1
            );
        }

        ImGui::TextUnformatted(entry.GetDisplayName().c_str());
        ImGui::EndDragDropSource();
    }

    // Drop target: only folders accept items dropped onto them, checked
    // here (right after the drag source, before BeginPopupContextItem)
    // while this tile is still guaranteed to be the last-submitted item.
    // A folder being dragged is never a target for its own drag - ImGui's
    // BeginDragDropTarget() already excludes the payload's own source item.
    const bool isDropHighlighted = isDirectory && DrawMoveDropTarget(entry.GetPath());

    // The entry's path in Assets, for Always Loaded (empty outside Assets).
    std::string assetPath;
    {
        const fs::path relative = entry.GetPath().lexically_normal().lexically_relative(ProjectManager::GetAssetsPath().lexically_normal());
        if (!relative.empty() && *relative.begin() != ".." && relative != ".") assetPath = relative.generic_string();
    }

    if (ImGui::BeginPopupContextItem()) {
        entry.DrawContextMenu(*this);

        if (!assetPath.empty()) {
            ImGui::Separator();
            const bool listed = AssetSets::IsListedAlwaysLoaded(assetPath);
            const bool covered = !listed && AssetSets::IsAlwaysLoaded(assetPath);

            if (covered) ImGui::BeginDisabled();
            if (ImGui::MenuItem(Localisation::Get("asset_browser.always_loaded").c_str(), nullptr, listed || covered)) {
                AssetSets::SetAlwaysLoaded(assetPath, !listed);
                if (!MapEditorInternal::SaveProjectSettings()) spdlog::error("Couldn't save Always Loaded to the project settings");
            }
            if (covered) ImGui::EndDisabled();

            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", Localisation::Get(covered ? "asset_browser.tooltip.always_loaded_by_folder"
                                                                  : "asset_browser.tooltip.always_loaded").c_str());
        }

        ImGui::EndPopup();
    }

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 boxMax = {topLeft.x + tileSize, topLeft.y + tileSize};

    ImTextureID texture{};

    if (!isDirectory && thumbnailProvider)
        if (const std::optional<std::string> reference = entry.GetThumbnailReference()) texture = thumbnailProvider(*reference);

    // A big icon centred in the tile, `caption` under it (if any).
    const auto drawTileIcon = [&](const char* icon, const ImU32 color, const char* caption) {
        ImGui::PushFont(iconFont, tileSize * 0.42f);
        const ImVec2 iconSize = ImGui::CalcTextSize(icon);
        ImGui::PopFont();

        const ImVec2 captionSize = caption != nullptr ? ImGui::CalcTextSize(caption) : ImVec2(0.0f, 0.0f);
        const float gap = caption != nullptr ? 2.0f : 0.0f;
        const float top = topLeft.y + (tileSize - iconSize.y - gap - captionSize.y) * 0.5f;

        drawList->AddText(iconFont, tileSize * 0.42f, ImVec2(topLeft.x + (tileSize - iconSize.x) * 0.5f, top), color, icon);

        if (caption != nullptr)
            drawList->AddText(
                ImVec2(topLeft.x + (tileSize - captionSize.x) * 0.5f, top + iconSize.y + gap),
                IM_COL32(220, 220, 220, 255),
                caption
            );
    };

    if (texture != ImTextureID{} && (entry.GetAssetKind() == AssetKind::Prefab || entry.GetAssetKind() == AssetKind::SectorPreset)) {
        // A prefab's sprite (or a sector preset's floor/ceiling): a card in
        // the asset's colour, the picture inset on a checkerboard, a coloured
        // frame and a badge in the corner, so it can't be mistaken for the
        // .png it uses.
        const bool isPreset = entry.GetAssetKind() == AssetKind::SectorPreset;
        const ImU32 accent = isPreset ? IM_COL32(220, 175, 85, 255) : IM_COL32(90, 190, 210, 255);
        const ImU32 checkerDark = isPreset ? IM_COL32(58, 48, 28, 255) : IM_COL32(30, 52, 58, 255);
        const ImU32 checkerLight = isPreset ? IM_COL32(74, 62, 38, 255) : IM_COL32(40, 66, 74, 255);
        const float inset = std::max(4.0f, tileSize * 0.1f);
        const ImVec2 imageMin = {topLeft.x + inset, topLeft.y + inset};
        const ImVec2 imageMax = {boxMax.x - inset, boxMax.y - inset};

        drawList->AddRectFilled(topLeft, boxMax, EntryTileTint(entry), 6.0f);

        const float cell = std::max(4.0f, (imageMax.x - imageMin.x) / 8.0f);
        drawList->PushClipRect(imageMin, imageMax, true);
        for (float y = imageMin.y; y < imageMax.y; y += cell)
            for (float x = imageMin.x; x < imageMax.x; x += cell) {
                const bool dark = (static_cast<int>((x - imageMin.x) / cell) + static_cast<int>((y - imageMin.y) / cell)) % 2 == 0;
                drawList->AddRectFilled({x, y}, {x + cell, y + cell}, dark ? checkerDark : checkerLight);
            }
        drawList->PopClipRect();

        drawList->AddImage(texture, imageMin, imageMax);
        drawList->AddRect(topLeft, boxMax, accent, 6.0f, 0, 2.0f);

        // Badge: a filled corner tab with the asset's glyph (or a letter without the icon font).
        const float badgeSize = std::max(14.0f, tileSize * 0.3f);
        const ImVec2 badgeMin = {boxMax.x - badgeSize, boxMax.y - badgeSize};
        drawList->AddRectFilled(badgeMin, boxMax, accent, 6.0f, ImDrawFlags_RoundCornersTopLeft | ImDrawFlags_RoundCornersBottomRight);

        const char* badgeGlyph = iconFont != nullptr ? (isPreset ? ICON_FA_VECTOR_SQUARE : ICON_FA_CUBES) : (isPreset ? "S" : "P");
        ImFont* badgeFont = iconFont != nullptr ? iconFont : ImGui::GetFont();
        const float badgeFontSize = badgeSize * 0.6f;
        ImGui::PushFont(badgeFont, badgeFontSize);
        const ImVec2 glyphSize = ImGui::CalcTextSize(badgeGlyph);
        ImGui::PopFont();
        drawList->AddText(
            badgeFont,
            badgeFontSize,
            {badgeMin.x + (badgeSize - glyphSize.x) * 0.5f, badgeMin.y + (badgeSize - glyphSize.y) * 0.5f},
            IM_COL32(20, 30, 34, 255),
            badgeGlyph
        );
    }
    else if (texture != ImTextureID{} && entry.GetAssetKind() == AssetKind::Model) {
        // The model's picture has a transparent background: on the model tile colour.
        drawList->AddRectFilled(topLeft, boxMax, EntryTileTint(entry), 4.0f);
        drawList->AddImage(texture, topLeft, boxMax);
    }
    else if (texture != ImTextureID{}) drawList->AddImage(texture, topLeft, boxMax);
    else if (isDirectory) {
        if (iconFont != nullptr) drawTileIcon(ICON_FA_FOLDER, IM_COL32(232, 188, 84, 255), nullptr);
        else {
            drawList->AddRectFilled(topLeft, boxMax, IM_COL32(90, 78, 45, 255), 4.0f);
            drawList->AddRect(topLeft, boxMax, IM_COL32(150, 130, 80, 255), 4.0f);

            constexpr const char* folderLabel = "[dir]";
            const ImVec2 folderLabelSize = ImGui::CalcTextSize(folderLabel);
            drawList->AddText(
                ImVec2(topLeft.x + (tileSize - folderLabelSize.x) * 0.5f, topLeft.y + (tileSize - folderLabelSize.y) * 0.5f),
                IM_COL32(230, 220, 190, 255),
                folderLabel
            );
        }
    }
    else {
        drawList->AddRectFilled(topLeft, boxMax, EntryTileTint(entry), 4.0f);
        drawList->AddRect(topLeft, boxMax, IM_COL32(150, 150, 150, 120), 4.0f);

        const std::string tag = EntryVisualTag(entry);

        if (iconFont != nullptr) drawTileIcon(EntryIcon(entry), IM_COL32(235, 235, 235, 255), tag.c_str());
        else {
            const ImVec2 tagSize = ImGui::CalcTextSize(tag.c_str());
            drawList->AddText(
                {topLeft.x + (tileSize - tagSize.x) * 0.5f, topLeft.y + (tileSize - tagSize.y) * 0.5f},
                IM_COL32(220, 220, 220, 255),
                tag.c_str()
            );
        }
    }

    // Faded until the Paste that moves it.
    if (clipboard.has_value() && clipboard->cut && clipboard->source == entry.GetPath())
        drawList->AddRectFilled(topLeft, boxMax, IM_COL32(0, 0, 0, 130), 4.0f);

    if (isSelected)
        drawList->AddRect(topLeft, boxMax, ImGui::GetColorU32(ImGuiCol_CheckMark), 4.0f, 0, 2.5f);

    if (isDropHighlighted)
        drawList->AddRect(topLeft, boxMax, IM_COL32(120, 220, 120, 255), 4.0f, 0, 3.0f);

    // Always Loaded: a pin in the top-left corner (dimmer when a folder above sets it).
    if (!assetPath.empty() && AssetSets::IsAlwaysLoaded(assetPath)) {
        const bool listed = AssetSets::IsListedAlwaysLoaded(assetPath);
        const float badgeSize = std::max(12.0f, tileSize * 0.22f);
        const ImVec2 badgeMax = {topLeft.x + badgeSize, topLeft.y + badgeSize};
        drawList->AddRectFilled(topLeft, badgeMax, listed ? IM_COL32(230, 160, 40, 235) : IM_COL32(150, 110, 50, 190), 4.0f,
                                ImDrawFlags_RoundCornersTopLeft | ImDrawFlags_RoundCornersBottomRight);

        const char* glyph = iconFont != nullptr ? ICON_FA_THUMBTACK : "A";
        ImFont* font = iconFont != nullptr ? iconFont : ImGui::GetFont();
        const float fontSize = badgeSize * 0.62f;
        ImGui::PushFont(font, fontSize);
        const ImVec2 glyphSize = ImGui::CalcTextSize(glyph);
        ImGui::PopFont();
        drawList->AddText(font, fontSize, {topLeft.x + (badgeSize - glyphSize.x) * 0.5f, topLeft.y + (badgeSize - glyphSize.y) * 0.5f},
                          IM_COL32(255, 255, 255, 255), glyph);
    }

    // Pinned folder: a small star in the bottom-right corner.
    if (iconFont != nullptr && entry.GetType() == AssetEntryType::Directory && IsPinned(rootDirectory, entry.GetPath())) {
        const float starSize = std::max(11.0f, tileSize * 0.18f);
        drawList->AddText(iconFont, starSize, {boxMax.x - starSize - 4.0f, boxMax.y - starSize - 4.0f},
                          IM_COL32(255, 210, 60, 255), ICON_FA_STAR);
    }

    const std::string name = TruncateToWidth(entry.GetDisplayName(), tileSize);
    const ImVec2 nameSize = ImGui::CalcTextSize(name.c_str());

    drawList->AddText(
        {topLeft.x + (tileSize - nameSize.x) * 0.5f, topLeft.y + tileSize + 4.0f},
        ImGui::GetColorU32(ImGuiCol_Text),
        name.c_str()
    );

    ImGui::EndGroup();
}

void AssetBrowser::DrawEmptySpaceContextMenu() {
    // ImGuiPopupFlags_NoOpenOverItems is what keeps this from firing when
    // the right-click actually landed on a tile (which opens its own
    // BeginPopupContextItem instead).
    if (ImGui::BeginPopupContextWindow("AssetBrowserEmptySpaceContext",
                                        ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        if (ImGui::MenuItem(Loc("editor.asset_browser.menu.create_folder").c_str())) RequestCreateFolder(currentDirectory);
        if (ImGui::MenuItem(Loc("editor.asset_browser.menu.create_level").c_str())) RequestCreateLevel(currentDirectory);
        if (ImGui::BeginMenu(Loc("editor.asset_browser.menu.create_file").c_str())) {
            DrawCreateFileSubmenuItems(currentDirectory);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(Loc("editor.asset_browser.menu.prefabs").c_str())) {
            DrawCreatePrefabSubmenuItems(currentDirectory);
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem(Loc("editor.asset_browser.menu.paste").c_str(), "Ctrl+V", false, CanPaste())) RequestPaste(currentDirectory);
        if (ImGui::MenuItem(Loc("editor.asset_browser.refresh").c_str())) Refresh();
        ImGui::EndPopup();
    }
}

void AssetBrowser::DrawEntries(const ThumbnailProvider& thumbnailProvider) {
    if (scanFailed) {
        ImGui::TextDisabled("%s", Loc("editor.asset_browser.folder_unreadable").c_str());
        DrawEmptySpaceContextMenu();
        return;
    }

    const std::string searchLower = LowerCopy(searchBuffer);
    const bool filtering = !searchLower.empty();

    constexpr float tileSize = 84.0f;

    const ImVec2 gridOrigin = ImGui::GetCursorScreenPos();
    const float rightEdge = gridOrigin.x + ImGui::GetContentRegionAvail().x;

    bool anyVisible = false;
    bool isFirstInRow = true;

    for (const std::unique_ptr<AssetEntry>& entry : entries) {
        if (filtering && LowerCopy(entry->GetDisplayName()).find(searchLower) == std::string::npos) continue;

        anyVisible = true;

        if (!isFirstInRow) ImGui::SameLine();

        ImGui::PushID(entry->GetPath().string().c_str());
        DrawEntryTile(*entry, tileSize, thumbnailProvider);
        ImGui::PopID();

        const float lastTileRight = ImGui::GetItemRectMax().x;
        const float nextTileRight = lastTileRight + ImGui::GetStyle().ItemSpacing.x + tileSize;

        isFirstInRow = (nextTileRight > rightEdge);
    }

    if (entries.empty()) ImGui::TextDisabled("%s", Loc("editor.asset_browser.folder_empty").c_str());
    else if (!anyVisible) ImGui::TextDisabled("%s", Loc("editor.asset_browser.no_search_match").c_str());

    // Clicking truly empty space (not any tile, not a popup) clears the
    // selection.
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered())
        selectedFile.clear();

    DrawEmptySpaceContextMenu();
}

AssetBrowserModalAction AssetBrowser::DrawNameEntryModalBody(const std::string& description) {
    ImGui::TextWrapped("%s", description.c_str());
    ImGui::Spacing();

    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();

    ImGui::SetNextItemWidth(280.0f);
    const bool enterPressed = ImGui::InputText(
        "##AssetBrowserModalName", activeModal.nameBuffer, sizeof(activeModal.nameBuffer),
        ImGuiInputTextFlags_EnterReturnsTrue
    );

    if (!activeModal.errorMessage.empty())
        ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.35f, 1.0f), "%s", activeModal.errorMessage.c_str());

    ImGui::Spacing();

    AssetBrowserModalAction action = AssetBrowserModalAction::None;
    if (ImGui::Button(Loc("editor.asset_browser.modal.create").c_str()) || enterPressed) action = AssetBrowserModalAction::Confirmed;
    ImGui::SameLine();
    if (ImGui::Button(Loc("editor.asset_browser.modal.cancel").c_str())) action = AssetBrowserModalAction::Cancelled;

    return action;
}

void AssetBrowser::DrawCreateFolderModal() {
    const std::string popupId = Loc("editor.asset_browser.modal.create_folder_title") + "##AssetBrowserModal";
    const char* kPopupId = popupId.c_str();

    if (activeModal.kind == AssetBrowserModalKind::CreateFolder && activeModal.justOpened) {
        ImGui::OpenPopup(kPopupId);
        activeModal.justOpened = false;
    }

    if (!ImGui::BeginPopupModal(kPopupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    if (activeModal.kind == AssetBrowserModalKind::CreateFolder) {
        const std::string description = LocFmt("editor.asset_browser.modal.new_folder_in", {DisplayRelative(activeModal.destinationDirectory)});
        const AssetBrowserModalAction action = DrawNameEntryModalBody(description);

        if (action == AssetBrowserModalAction::Confirmed) {
            fs::path createdPath;
            std::string error;
            if (TryCreateFolder(activeModal.destinationDirectory, activeModal.nameBuffer, createdPath, error)) {
                const bool wasVisible = createdPath.parent_path() == currentDirectory;
                activeModal.kind = AssetBrowserModalKind::None;
                ImGui::CloseCurrentPopup();
                Refresh();
                if (wasVisible) selectedFile = createdPath;
            }
            else activeModal.errorMessage = error;
        }
        else if (action == AssetBrowserModalAction::Cancelled) {
            activeModal.kind = AssetBrowserModalKind::None;
            ImGui::CloseCurrentPopup();
        }
    }

    ImGui::EndPopup();
}

void AssetBrowser::DrawCreateLevelModal() {
    const std::string popupId = Loc("editor.asset_browser.modal.create_level_title") + "##AssetBrowserModal";
    const char* kPopupId = popupId.c_str();

    if (activeModal.kind == AssetBrowserModalKind::CreateLevel && activeModal.justOpened) {
        ImGui::OpenPopup(kPopupId);
        activeModal.justOpened = false;
    }

    if (!ImGui::BeginPopupModal(kPopupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    if (activeModal.kind == AssetBrowserModalKind::CreateLevel) {
        const std::string description = LocFmt("editor.asset_browser.modal.new_level_in", {DisplayRelative(activeModal.destinationDirectory), std::string(kLevelFileExtension)});
        const AssetBrowserModalAction action = DrawNameEntryModalBody(description);

        if (action == AssetBrowserModalAction::Confirmed) {
            fs::path createdLevelPath;
            std::string error;
            if (CreateLevelAsset(activeModal.destinationDirectory, activeModal.nameBuffer, createdLevelPath, error)) {
                const bool wasVisible = createdLevelPath.parent_path() == currentDirectory;
                activeModal.kind = AssetBrowserModalKind::None;
                ImGui::CloseCurrentPopup();
                Refresh();
                if (wasVisible) selectedFile = createdLevelPath;
            }
            else {
                activeModal.errorMessage = error;
            }
        }
        else if (action == AssetBrowserModalAction::Cancelled) {
            activeModal.kind = AssetBrowserModalKind::None;
            ImGui::CloseCurrentPopup();
        }
    }

    ImGui::EndPopup();
}

void AssetBrowser::DrawCreateFileModal() {
    const std::string popupId = Loc("editor.asset_browser.modal.create_file_title") + "##AssetBrowserModal";
    const char* kPopupId = popupId.c_str();

    if (activeModal.kind == AssetBrowserModalKind::CreateFile && activeModal.justOpened) {
        ImGui::OpenPopup(kPopupId);
        activeModal.justOpened = false;
    }

    if (!ImGui::BeginPopupModal(kPopupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    if (activeModal.kind == AssetBrowserModalKind::CreateFile) {
        const std::string description = activeModal.forcedExtension.empty()
            ? LocFmt("editor.asset_browser.modal.new_file_in", {DisplayRelative(activeModal.destinationDirectory)})
            : LocFmt("editor.asset_browser.modal.new_typed_file_in", {activeModal.forcedExtension, DisplayRelative(activeModal.destinationDirectory)});

        const AssetBrowserModalAction action = DrawNameEntryModalBody(description);

        if (action == AssetBrowserModalAction::Confirmed) {
            std::string enteredName = activeModal.nameBuffer;

            if (!activeModal.forcedExtension.empty() && !fs::path(enteredName).has_extension())
                enteredName += activeModal.forcedExtension;

            fs::path createdFilePath;
            std::string error;
            const bool created = CreateGenericFileAsset(activeModal.destinationDirectory, enteredName, createdFilePath, error);

            // A .fpk has to be a valid (empty) flipbook from the start, or
            // nothing can open it.
            if (created && LowerCopy(createdFilePath.extension().string()) == FlipbookIO::kExtension) {
                if (FlipbookIO::Save(createdFilePath, FlipbookAsset{}, &error)) RequestOpenFlipbook(createdFilePath);
                else spdlog::error("Asset browser: {}", error);
            }

            // Same for a .prefab: it starts as an entity named after the file.
            if (created && LowerCopy(createdFilePath.extension().string()) == Prefab::kExtension) {
                const Level prefab = Prefab::MakeEmpty(createdFilePath.stem().string(), activeModal.createUIPrefab);
                if (LevelSerialization::SavePrefabToFile(createdFilePath, prefab, &error)) RequestOpenPrefab(createdFilePath);
                else spdlog::error("Asset browser: {}", error);
            }

            // A .uilayout needs its layout ID from the start; it opens in the UI editor.
            if (created && LowerCopy(createdFilePath.extension().string()) == UILayouts::kExtension) {
                std::uint64_t layoutID = 0;
                if (UILayouts::Create(createdFilePath, &layoutID, &error)) MapEditorInternal::OpenUILayoutInEditor(layoutID);
                else spdlog::error("Asset browser: {}", error);
            }

            // A vertex shader starts from its own template (CreateGenericFileAsset
            // wrote the post shader's).
            if (created && activeModal.createVertexShader && PostShaders::IsShaderPath(createdFilePath.generic_string())) {
                std::ofstream shaderFile(createdFilePath, std::ios::binary | std::ios::trunc);
                shaderFile << PostShaders::NewShaderTemplate(PostShaders::ShaderKind::Vertex);
                if (!shaderFile.good()) spdlog::error("Asset browser: couldn't write {}", createdFilePath.string());
            }

            // A new text file opens straight away, ready to type into.
            if (created && IsPlainTextFile(createdFilePath)) RequestOpenScript(createdFilePath);

            if (created) {
                const bool wasVisible = createdFilePath.parent_path() == currentDirectory;
                activeModal.kind = AssetBrowserModalKind::None;
                ImGui::CloseCurrentPopup();
                Refresh();
                if (wasVisible) selectedFile = createdFilePath;
            }
            else activeModal.errorMessage = error;
        }
        else if (action == AssetBrowserModalAction::Cancelled) {
            activeModal.kind = AssetBrowserModalKind::None;
            ImGui::CloseCurrentPopup();
        }
    }

    ImGui::EndPopup();
}

void AssetBrowser::DrawRenameModal() {
    const std::string popupId = Loc("editor.asset_browser.modal.rename_title") + "##AssetBrowserModal";
    const char* kPopupId = popupId.c_str();

    if (activeModal.kind == AssetBrowserModalKind::Rename && activeModal.justOpened) {
        ImGui::OpenPopup(kPopupId);
        activeModal.justOpened = false;
    }

    if (!ImGui::BeginPopupModal(kPopupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    if (activeModal.kind == AssetBrowserModalKind::Rename) {
        ImGui::TextUnformatted(LocFmt("editor.asset_browser.modal.renaming", {activeModal.targetPath.filename().string()}).c_str());
        ImGui::Spacing();

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();

        ImGui::SetNextItemWidth(280.0f);
        const bool enterPressed = ImGui::InputText(
            "##RenameNewName", activeModal.nameBuffer, sizeof(activeModal.nameBuffer),
            ImGuiInputTextFlags_EnterReturnsTrue
        );

        if (!activeModal.errorMessage.empty())
            ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.35f, 1.0f), "%s", activeModal.errorMessage.c_str());

        ImGui::Spacing();
        const bool renamePressed = ImGui::Button(Loc("editor.asset_browser.modal.rename").c_str()) || enterPressed;
        ImGui::SameLine();
        const bool cancelPressed = ImGui::Button(Loc("editor.asset_browser.modal.cancel").c_str());

        if (renamePressed) {
            fs::path newPath;
            std::string error;
            if (TryRenameEntry(activeModal.targetPath, activeModal.targetIsDirectory, activeModal.nameBuffer, newPath, error)) {
                const fs::path oldPath = activeModal.targetPath;
                const AssetKind renamedKind = activeModal.targetAssetKind;

                activeModal.kind = AssetBrowserModalKind::None;
                ImGui::CloseCurrentPopup();

                // Update any cached paths this browser owns before refreshing.
                if (selectedFile == oldPath) selectedFile = newPath;
                if (pendingConfirmedPath.has_value() && *pendingConfirmedPath == oldPath) pendingConfirmedPath = newPath;

                if (newPath != oldPath) NotifyAssetReferenceRenamed(renamedKind, oldPath, newPath);
                if (activeModal.targetIsDirectory) RenamePinned(rootDirectory, oldPath, newPath);

                if (!activeModal.targetIsDirectory && oldPath.extension() == kLevelFileExtension)
                    Editor::LevelFileRenamed(oldPath.stem().string(), newPath.stem().string());

                Refresh();
            }
            else activeModal.errorMessage = error;
        }
        else if (cancelPressed) {
            activeModal.kind = AssetBrowserModalKind::None;
            ImGui::CloseCurrentPopup();
        }
    }

    ImGui::EndPopup();
}

void AssetBrowser::DrawDeleteConfirmModal() {
    const std::string popupId = Loc("editor.asset_browser.modal.delete_title") + "##AssetBrowserModal";
    const char* kPopupId = popupId.c_str();

    if (activeModal.kind == AssetBrowserModalKind::DeleteConfirm && activeModal.justOpened) {
        ImGui::OpenPopup(kPopupId);
        activeModal.justOpened = false;
    }

    if (!ImGui::BeginPopupModal(kPopupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    if (activeModal.kind == AssetBrowserModalKind::DeleteConfirm) {
        const std::string relative = DisplayRelative(activeModal.targetPath);

        ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.3f, 1.0f), Loc("editor.asset_browser.modal.cannot_undo").c_str());
        ImGui::TextWrapped("%s", LocFmt("editor.asset_browser.modal.delete_question", {relative}).c_str());

        std::error_code emptyEc;
        if (activeModal.targetIsDirectory && !fs::is_empty(activeModal.targetPath, emptyEc) && !emptyEc)
            ImGui::TextWrapped("%s", Loc("editor.asset_browser.modal.folder_not_empty").c_str());

        if (!activeModal.errorMessage.empty())
            ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.35f, 1.0f), "%s", activeModal.errorMessage.c_str());

        ImGui::Spacing();
        const bool deletePressed = ImGui::Button(Loc("editor.asset_browser.modal.delete").c_str());
        ImGui::SameLine();
        const bool cancelPressed = ImGui::Button(Loc("editor.asset_browser.modal.cancel").c_str());

        if (deletePressed) {
            std::string error;
            if (TryDeleteEntry(activeModal.targetPath, activeModal.targetIsDirectory, error)) {
                const fs::path deletedPath = activeModal.targetPath;

                activeModal.kind = AssetBrowserModalKind::None;
                ImGui::CloseCurrentPopup();

                ClearSelectionUnder(deletedPath);
                if (activeModal.targetIsDirectory) RemovePinnedUnder(rootDirectory, deletedPath);
                if (pendingConfirmedPath.has_value()) {
                    const fs::path pendingRel = pendingConfirmedPath->lexically_relative(deletedPath);
                    if (*pendingConfirmedPath == deletedPath || (!pendingRel.empty() && *pendingRel.begin() != ".."))
                        pendingConfirmedPath.reset();
                }

                Refresh();
            }
            else activeModal.errorMessage = error;
        }
        else if (cancelPressed) {
            activeModal.kind = AssetBrowserModalKind::None;
            ImGui::CloseCurrentPopup();
        }
    }

    ImGui::EndPopup();
}

void AssetBrowser::HandleKeyboardShortcuts() {
    // The panel or its scrolling tile area (a child window).
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
    if (ImGui::GetIO().WantTextInput) return;
    if (activeModal.kind != AssetBrowserModalKind::None) return;

    MapEditorInternal::AssetBrowserHasKeyboard();

    if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
        NavigateToParent();
        return;
    }

    const bool ctrl = ImGui::GetIO().KeyCtrl;

    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_R)) {
        Refresh();
        return;
    }

    // No repeat: holding the keys makes one copy.
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
        RequestPaste(currentDirectory);
        return;
    }

    if (selectedFile.empty()) return;

    AssetEntry* selectedEntry = FindEntry(selectedFile);
    if (selectedEntry == nullptr) return; // stale selection (e.g. deleted externally) - nothing to act on

    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) RequestCopy(*selectedEntry);
    else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_X, false)) RequestCut(*selectedEntry);
    else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) RequestDuplicate(selectedEntry->GetPath());
    else if (ImGui::IsKeyPressed(ImGuiKey_F2))
        RequestRename(selectedEntry->GetPath(), selectedEntry->GetType() == AssetEntryType::Directory);
    else if (ImGui::IsKeyPressed(ImGuiKey_Delete))
        RequestDelete(selectedEntry->GetPath(), selectedEntry->GetType() == AssetEntryType::Directory);
    else if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))
        selectedEntry->OnDoubleClick(*this);
}

void AssetBrowser::Draw(const ThumbnailProvider& thumbnailProvider, const AssignHandler& assignHandler) {
    if (rootDirectory.empty()) return; // SetRootDirectory() hasn't been called yet

    activeAssignHandler = &assignHandler;

    const ImVec2 windowPos = ImGui::GetWindowPos();
    const ImVec2 windowSize = ImGui::GetWindowSize();
    lastWindowScreenMinX = windowPos.x;
    lastWindowScreenMinY = windowPos.y;
    lastWindowScreenMaxX = windowPos.x + windowSize.x;
    lastWindowScreenMaxY = windowPos.y + windowSize.y;

    const Vector2 externalDragPosition = InputManager::GetExternalDragPosition();

    SetExternalDragHovering(
        InputManager::IsExternalDragActive() &&
        IsScreenPointInside(externalDragPosition.x, externalDragPosition.y)
    );

    for (const InputManager::DroppedFile &droppedFile: InputManager::GetDroppedFiles()) {
        if (!IsScreenPointInside(droppedFile.position.x, droppedFile.position.y)) continue;
        ImportExternalFile(droppedFile.path);
    }

    if (!lastOperationError.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.35f, 0.35f, 1.0f));
        ImGui::TextWrapped("%s", lastOperationError.c_str());
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::SmallButton((Loc("editor.asset_browser.dismiss") + "##AssetBrowserError").c_str())) lastOperationError.clear();
        ImGui::Spacing();
    }

    DrawBreadcrumbs();
    ImGui::Spacing();
    DrawSearchBar();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    // Only the tiles scroll: the panel's top row, breadcrumbs, pinned
    // folders and search bar above stay in place.
    if (ImGui::BeginChild("##AssetBrowserEntries", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None))
        DrawEntries(thumbnailProvider);
    ImGui::EndChild();

    // An entity dropped anywhere else in the panel becomes a prefab in the
    // folder being shown. Folder tiles and breadcrumbs are smaller targets,
    // so ImGui lets them win when the drop is over one.
    if (const ImGuiWindow* window = ImGui::GetCurrentWindow();
        ImGui::BeginDragDropTargetCustom(window->InnerRect, window->ID)) {
        AcceptEntityPrefabDrop(currentDirectory);
        ImGui::EndDragDropTarget();
    }

    // Only safe once DrawEntries() has fully returned - see
    // HandleDroppedMove()'s comment for why.
    PerformPendingMove();
    PerformPendingCopy();
    PerformPendingPrefab();

    DrawCreateFolderModal();
    DrawCreateLevelModal();
    DrawCreateFileModal();
    DrawRenameModal();
    DrawDeleteConfirmModal();

    if (const std::optional<fs::path> extracted = WadImport::DrawModal(this)) {
        Refresh();
        pendingNavigation = *extracted;
    }

    HandleKeyboardShortcuts();

    if (externalDragHovering) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRect(
            ImVec2(lastWindowScreenMinX, lastWindowScreenMinY),
            ImVec2(lastWindowScreenMaxX, lastWindowScreenMaxY),
            IM_COL32(90, 170, 250, 255), 0.0f, 0, 3.0f
        );
    }

    if (pendingNavigation.has_value()) {
        const fs::path destination = *pendingNavigation;
        pendingNavigation.reset();
        NavigateTo(destination);
    }

    activeAssignHandler = nullptr;
}

bool AssetBrowser::HasSelection() const {
    return !selectedFile.empty();
}

const std::filesystem::path& AssetBrowser::GetSelectedFile() const {
    return selectedFile;
}

bool AssetBrowser::ConsumePendingConfirmedSelection(const AssetKind expectedKind, std::filesystem::path& outAbsolutePath) {
    if (!pendingConfirmedPath.has_value()) return false;
    if (pendingConfirmedKind != expectedKind) return false; // wrong kind - leave it queued for a matching field

    outAbsolutePath = *pendingConfirmedPath;
    pendingConfirmedPath.reset();
    return true;
}

void AssetBrowser::RequestNavigate(const std::filesystem::path& absoluteDirectory) {
    pendingNavigation = absoluteDirectory;
}

void AssetBrowser::RequestRename(const std::filesystem::path& targetAbsolutePath, const bool targetIsDirectory) {
    if (activeModal.kind != AssetBrowserModalKind::None) return;
    if (targetAbsolutePath == rootDirectory) return; // never rename the asset root

    activeModal = AssetBrowserModalState{};
    activeModal.kind = AssetBrowserModalKind::Rename;
    activeModal.targetPath = targetAbsolutePath;
    activeModal.targetIsDirectory = targetIsDirectory;

    // Captured now, while the entry is still guaranteed to be in `entries`
    // - see NotifyAssetReferenceRenamed(), called once the rename actually
    // succeeds in DrawRenameModal(). A directory (or a stale/missing
    // entry, which shouldn't normally happen here) falls back to
    // AssetKind::Other, meaning "nothing to propagate".
    const AssetEntry* targetEntry = FindEntry(targetAbsolutePath);
    activeModal.targetAssetKind = targetEntry != nullptr ? targetEntry->GetAssetKind() : AssetKind::Other;

    CopyIntoNameBuffer(activeModal.nameBuffer, sizeof(activeModal.nameBuffer), targetAbsolutePath.filename().string());

    activeModal.justOpened = true;
}

void AssetBrowser::RequestDelete(const std::filesystem::path& targetAbsolutePath, const bool targetIsDirectory) {
    if (activeModal.kind != AssetBrowserModalKind::None) return;
    if (targetAbsolutePath == rootDirectory) return; // never delete the asset root

    activeModal = AssetBrowserModalState{};
    activeModal.kind = AssetBrowserModalKind::DeleteConfirm;
    activeModal.targetPath = targetAbsolutePath;
    activeModal.targetIsDirectory = targetIsDirectory;
    activeModal.justOpened = true;
}

void AssetBrowser::RequestCreateFolder(const std::filesystem::path& destinationDirectory) {
    if (activeModal.kind != AssetBrowserModalKind::None) return;

    activeModal = AssetBrowserModalState{};
    activeModal.kind = AssetBrowserModalKind::CreateFolder;
    activeModal.destinationDirectory = destinationDirectory;
    activeModal.justOpened = true;
}

void AssetBrowser::RequestCreateLevel(const std::filesystem::path& destinationDirectory) {
    if (activeModal.kind != AssetBrowserModalKind::None) return;

    activeModal = AssetBrowserModalState{};
    activeModal.kind = AssetBrowserModalKind::CreateLevel;
    activeModal.destinationDirectory = destinationDirectory;
    activeModal.justOpened = true;
}

void AssetBrowser::RequestCreateFile(const std::filesystem::path& destinationDirectory, const std::string& forcedExtension) {
    if (activeModal.kind != AssetBrowserModalKind::None) return;

    activeModal = AssetBrowserModalState{};
    activeModal.kind = AssetBrowserModalKind::CreateFile;
    activeModal.destinationDirectory = destinationDirectory;
    activeModal.forcedExtension = forcedExtension;
    activeModal.justOpened = true;
}

void AssetBrowser::RequestOpenFlipbook(const std::filesystem::path& absolutePath) {
    if (!IsPathWithinRoot(absolutePath)) {
        lastOperationError = LocFmt("editor.asset_browser.error.flipbook_outside_root", {absolutePath.string()});
        return;
    }

    flipbookEditor.Open(absolutePath);
}

void AssetBrowser::DrawFlipbookEditorWindows() {
    flipbookEditor.Draw();
}

void AssetBrowser::RequestOpenPrefab(const std::filesystem::path& absolutePath) {
    if (!IsPathWithinRoot(absolutePath)) {
        lastOperationError = LocFmt("editor.asset_browser.error.prefab_outside_root", {absolutePath.string()});
        return;
    }

    prefabEditor.Open(absolutePath);
}

void AssetBrowser::DrawPrefabEditorWindows() {
    prefabEditor.Draw();
}

void AssetBrowser::RequestOpenLevel(const std::filesystem::path& absolutePath) {
    if (!IsPathWithinRoot(absolutePath)) {
        lastOperationError = LocFmt("editor.asset_browser.error.level_outside_root", {absolutePath.string()});
        spdlog::warn("Asset browser: {}", lastOperationError);
        return;
    }

    std::string errorMessage;
    if (!OpenLevelAsset(absolutePath, errorMessage)) {
        lastOperationError = errorMessage;
        spdlog::error("Asset browser: {}", lastOperationError);
        return;
    }

    lastOperationError.clear();
}

void AssetBrowser::RequestConsumeAsFieldReference(const AssetKind kind, const std::filesystem::path& absolutePath) {
    pendingConfirmedPath = absolutePath;
    pendingConfirmedKind = kind;
}

bool AssetBrowser::RequestAssignToEditTarget(const AssetKind kind, const std::filesystem::path& absolutePath) {
    if (activeAssignHandler == nullptr || !*activeAssignHandler) return false;
    return (*activeAssignHandler)(kind, ToAssetReference(absolutePath, kind));
}

void AssetBrowser::DrawCreateFileSubmenuItems(const std::filesystem::path &destinationDirectory) {
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.new_script").c_str())) RequestCreateFile(destinationDirectory, ".lua");
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.new_flipbook").c_str())) RequestCreateFile(destinationDirectory, std::string(FlipbookIO::kExtension));
    if (ImGui::BeginMenu(Loc("editor.asset_browser.menu.new_shader").c_str())) {
        if (ImGui::MenuItem(Loc("editor.asset_browser.menu.new_vertex_shader").c_str())) RequestCreateShader(destinationDirectory, true);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Loc("editor.asset_browser.tooltip.new_vertex_shader").c_str());
        if (ImGui::MenuItem(Loc("editor.asset_browser.menu.new_fragment_shader").c_str())) RequestCreateShader(destinationDirectory, false);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Loc("editor.asset_browser.tooltip.new_fragment_shader").c_str());
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.new_ui_layout").c_str())) RequestCreateFile(destinationDirectory, std::string(UILayouts::kExtension));
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.new_text").c_str())) RequestCreateFile(destinationDirectory, ".txt");
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.new_custom").c_str())) RequestCreateFile(destinationDirectory, "");
}

void AssetBrowser::DrawCreatePrefabSubmenuItems(const std::filesystem::path& destinationDirectory) {
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.empty_prefab").c_str())) RequestCreatePrefab(destinationDirectory, false);
    if (ImGui::MenuItem(Loc("editor.asset_browser.menu.empty_ui_prefab").c_str())) RequestCreatePrefab(destinationDirectory, true);
}

void AssetBrowser::RequestOpenUILayout(const std::filesystem::path& absolutePath) {
    std::uint64_t layoutID = 0;
    std::string error;

    if (!LevelSerialization::ReadUILayoutID(absolutePath, layoutID, &error)) {
        lastOperationError = error;
        spdlog::warn("Asset browser: {}", error);
        return;
    }

    // Found by ID, so the file has to be in the list.
    if (UILayouts::Find(layoutID) == nullptr) UILayouts::Rescan();
    MapEditorInternal::OpenUILayoutInEditor(layoutID);
}

void AssetBrowser::RequestCreateShader(const std::filesystem::path& destinationDirectory, const bool vertexShader) {
    RequestCreateFile(destinationDirectory, std::string(PostShaders::kExtension));
    if (activeModal.kind == AssetBrowserModalKind::CreateFile) activeModal.createVertexShader = vertexShader;
}

void AssetBrowser::RequestCreatePrefab(const std::filesystem::path& destinationDirectory, const bool uiEntity) {
    RequestCreateFile(destinationDirectory, std::string(Prefab::kExtension));
    if (activeModal.kind == AssetBrowserModalKind::CreateFile) activeModal.createUIPrefab = uiEntity;
}