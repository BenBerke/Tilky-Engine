#include "Headers/Editor/AssetBrowser/AssetReferences.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <string_view>
#include <system_error>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "Headers/Editor/AssetEditors/PrefabEditor.hpp"
#include "Headers/Editor/Editor.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Objects/FlipbookAsset.hpp"
#include "Headers/Objects/MaterialAsset.hpp"
#include "Headers/Objects/ModelAnimationAsset.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/SectorPreset.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
    using AssetReferences::Names;
    using AssetReferences::Rename;

    // Written beside the file and then moved over it, so a full disk can't
    // leave half a level.
    bool WriteWhole(const fs::path& file, const std::vector<std::uint8_t>& bytes, std::string& error) {
        fs::path temporary = file;
        temporary += ".tmp";
        std::error_code ec;
        {
            std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
            stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            stream.close();
            if (!stream) {
                fs::remove(temporary, ec);
                error = "couldn't be written";
                return false;
            }
        }
        fs::rename(temporary, file, ec);
        if (!ec) return true;
        error = ec.message();
        std::error_code ignored;
        fs::remove(temporary, ignored);
        return false;
    }

    // A script's or a level's name has no extension ("Door"), so any other
    // text could be the same: only the fields that hold them count.
    bool CanHold(const std::string_view key, const Rename& rename) {
        if (rename.kind == AssetKind::Script) return key == "fileName" || key == "script";
        if (rename.kind == AssetKind::Other) return key == "levelName"; // Load Level
        return true;
    }

    int WalkNode(json& node, const std::string_view key, const Names& names, const bool write) {
        if (node.is_string()) {
            const auto found = names.find(node.get_ref<const std::string&>());
            if (found == names.end() || !CanHold(key, *found->second)) return 0;
            if (write) node = found->second->to;
            return 1;
        }
        int count = 0;
        if (node.is_object())
            for (auto it = node.begin(); it != node.end(); ++it) count += WalkNode(it.value(), it.key(), names, write);
        else if (node.is_array())
            for (json& element : node) count += WalkNode(element, key, names, write);
        return count;
    }

    bool HoldsAny(const std::string_view text, const std::vector<std::string>& needles) {
        return std::ranges::any_of(needles, [&](const std::string& needle) { return text.find(needle) != std::string_view::npos; });
    }

    // A few texts, one of which is in anything that holds one of the names.
    // A moved folder has hundreds of names, and few folders.
    std::vector<std::string> NeedlesFor(const std::vector<std::string>& names) {
        if (names.size() <= 8) return names;
        std::set<std::string> needles;
        for (const std::string& name : names) {
            const std::size_t slash = name.rfind('/');
            needles.insert(slash == std::string::npos ? name : name.substr(0, slash + 1));
        }
        return {needles.begin(), needles.end()};
    }

    void RenameIn(Level& level, const Rename& rename) {
        LevelManager::ScopedCurrentLevel scope(level);
        switch (rename.kind) {
            case AssetKind::Texture:
                LevelManager::RenameTextureReference(rename.from, rename.to);
                break;
            case AssetKind::Sound: LevelManager::RenameSoundReference(rename.from, rename.to); break;
            case AssetKind::Script: LevelManager::RenameScriptReference(rename.from, rename.to); break;
            case AssetKind::Model: LevelManager::RenameModelReference(rename.from, rename.to); break;
            case AssetKind::ModelAnimation: LevelManager::RenameModelAnimationReference(rename.from, rename.to); break;
            case AssetKind::Flipbook: LevelManager::RenameFlipbookReference(rename.from, rename.to); break;
            case AssetKind::Font: LevelManager::RenameFontReference(rename.from, rename.to); break;
            case AssetKind::Shader: LevelManager::RenameShaderReference(rename.from, rename.to); break;
            case AssetKind::Prefab: LevelManager::RenamePrefabReference(rename.from, rename.to); break;
            case AssetKind::SectorPreset: SectorPreset::RenameReference(level, rename.from, rename.to); break;
            case AssetKind::Other: LevelManager::RenameLevelReference(rename.from, rename.to); break;
            default: break; // only project settings name these
        }
    }
}

namespace AssetReferences {
    std::string LowerExtension(const fs::path& file) {
        std::string extension = file.extension().string();
        std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return extension;
    }

    bool NamesAssets(const std::string& extension) {
        return extension == ".bson" || extension == Prefab::kExtension || extension == SectorPreset::kExtension ||
               extension == FlipbookIO::kExtension || extension == MaterialIO::kExtension || extension == ModelAnimationIO::kExtension;
    }

    int Walk(json& node, const Names& names, const bool write, const bool editorPart) {
        if (!node.is_object()) return WalkNode(node, {}, names, write);
        int count = 0;
        for (auto it = node.begin(); it != node.end(); ++it) {
            // A level's editor-only part. Its comments are the user's own words.
            if (it.key() != "metadata") count += WalkNode(it.value(), it.key(), names, write);
            else if (editorPart && it.value().is_object() && it.value().contains("backgroundImage"))
                count += WalkNode(it.value()["backgroundImage"], {}, names, write);
        }
        return count;
    }

    int WalkFile(const fs::path& file, const Names& names, const std::vector<std::string>& needles, const bool write, const bool editorPart, std::string& error) {
        std::vector<std::uint8_t> bytes;
        if (!AssetFS::ReadFile(file, bytes)) {
            error = "couldn't be read";
            return 0;
        }
        // Most files name none of them, and reading them properly is slow.
        if (!HoldsAny({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, needles)) return 0;

        json data = json::from_bson(bytes, true, false);
        if (data.is_discarded()) {
            error = "couldn't be read";
            return 0;
        }
        const int count = Walk(data, names, write, editorPart);
        if (count > 0 && write && !WriteWhole(file, json::to_bson(data), error)) return 0;
        return count;
    }

    void ForgetLoaded(const fs::path& file, const std::string& reference) {
        const std::string extension = LowerExtension(file);
        if (extension == Prefab::kExtension) Prefab::Invalidate(reference);
        else if (extension == SectorPreset::kExtension) SectorPreset::Invalidate(reference);
        else if (extension == FlipbookIO::kExtension) FlipbookLibrary::Invalidate(reference);
        else if (extension == MaterialIO::kExtension) MaterialLibrary::Invalidate(reference);
        else if (extension == ModelAnimationIO::kExtension) ModelAnimationLibrary::Invalidate(reference);
    }

    void FindInScript(const fs::path& file, const std::string& reference, const std::vector<std::string>& names,
                      const std::vector<std::string>& needles, std::vector<ScriptLine>& found) {
        std::string source;
        if (!AssetFS::ReadFile(file, source) || !HoldsAny(source, needles)) return;
        if (LowerExtension(file) == ".vscript") {
            if (HoldsAny(source, names)) found.push_back({file, reference, 0});
            return;
        }
        int line = 1;
        for (std::size_t start = 0; start < source.size(); ++line) {
            const std::size_t end = std::min(source.find('\n', start), source.size());
            const std::string_view text(source.data() + start, end - start);
            const std::size_t code = text.find_first_not_of(" \t");
            if (code != std::string_view::npos && !text.substr(code).starts_with("--") && HoldsAny(text, needles) && HoldsAny(text, names))
                found.push_back({file, reference, line});
            start = end + 1;
        }
    }

    Report RenameInProject(const std::vector<Rename>& renames, PrefabEditor& prefabEditor) {
        Report report;
        if (renames.empty() || !ProjectManager::HasProject()) return report;
        Editor::WaitForAutoSave();

        Names names;
        std::vector<std::string> all;
        std::vector<std::string> inScripts;
        for (const Rename& rename : renames) {
            names.emplace(rename.from, &rename);
            all.push_back(rename.from);
            // Without an extension it could be any word in the code.
            if (rename.kind == AssetKind::Other) for (const char* quote : {"\"", "'"}) inScripts.push_back(quote + rename.from + quote);
            else if (rename.kind != AssetKind::Script) inScripts.push_back(rename.from);
        }
        const std::vector<std::string> needles = NeedlesFor(all);
        const std::vector<std::string> scriptNeedles = NeedlesFor(inScripts);

        const fs::path assets = ProjectManager::GetAssetsPath();
        const auto referenceOf = [&](const fs::path& file) { return file.lexically_relative(assets).generic_string(); };
        const auto rewrite = [&](const fs::path& file) {
            std::string error;
            const int count = WalkFile(file, names, needles, true, true, error);
            const std::string reference = referenceOf(file);
            if (!error.empty()) {
                spdlog::error("Asset rename: '{}' {}", reference, error);
                report.problems.push_back(reference + ": " + error);
            }
            if (count > 0) ForgetLoaded(file, reference);
            return count;
        };
        const auto renameAll = [&](Level& level) { for (const Rename& rename : renames) RenameIn(level, rename); };

        // What's open, saved or not.
        if (LevelManager::HasCurrentLevel()) {
            Level& level = MapEditorInternal::EditorLevel();
            renameAll(level);
            // The inspector's copy.
            using MapEditorInternal::selectedEntity;
            if (const Entity* selected = level.GetEntity(selectedEntity.id)) selectedEntity = *selected;
        }
        prefabEditor.EditOpenPrefabs(renameAll);
        ImGuiDrawFunctions::EditOpenSectorPreset(renameAll);

        // A layout may be what moved.
        UILayouts::Rescan();
        for (const UILayouts::Info& info : std::vector<UILayouts::Info>(UILayouts::List())) {
            Level* layout = UILayouts::Get(info.id);
            if (layout == nullptr) continue;
            const bool wasDirty = UILayouts::IsDirty(info.id);
            renameAll(*layout);
            std::string error;
            if (wasDirty) rewrite(info.path);
            else if (UILayouts::IsDirty(info.id) && !UILayouts::Save(info.id, &error)) report.problems.push_back(info.name + ": " + error);
        }

        int files = 0;
        const std::shared_ptr<const AssetFileIndex::FileList> list = AssetFileIndex::Files(assets);
        for (const fs::path& file : *list) {
            const std::string extension = LowerExtension(file);
            if (extension == ".lua" || extension == ".luau" || extension == ".vscript") FindInScript(file, referenceOf(file), inScripts, scriptNeedles, report.scripts);
            else if (NamesAssets(extension) && rewrite(file) > 0) ++files;
        }
        spdlog::info("Asset rename: {} moved or renamed, {} files updated", renames.size(), files);
        return report;
    }
}
