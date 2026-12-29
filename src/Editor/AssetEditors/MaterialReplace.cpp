#include "Headers/Editor/AssetEditors/MaterialReplace.hpp"

#include <algorithm>
#include <memory>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "imgui.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetReferences.hpp"
#include "Headers/Editor/AssetEditors/FlipbookEditor.hpp"
#include "Headers/Editor/AssetEditors/PrefabEditor.hpp"
#include "Headers/Editor/Editor.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/AssetFileIndex.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Objects/EntityTransfer.hpp"
#include "Headers/Objects/MaterialAsset.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Project/DefaultAssets.hpp"
#include "Headers/Project/MessageTemplates.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
    using MaterialReplace::Uses;

    // Count, and with `to` also replace, in every file and what's open.
    Uses Walk(const std::string& from, const std::string* to) {
        Uses uses;
        if (from.empty() || !ProjectManager::HasProject()) return uses;

        const AssetReferences::Rename rename{from, to != nullptr ? *to : from, AssetKind::Texture};
        const AssetReferences::Names names{{from, &rename}};
        const std::vector<std::string> needles{from};

        const fs::path assets = ProjectManager::GetAssetsPath();
        const auto referenceOf = [&](const fs::path& file) { return file.lexically_relative(assets).generic_string(); };

        fs::path openFile;
        if (LevelManager::HasCurrentLevel()) {
            Level& level = MapEditorInternal::EditorLevel();
            openFile = LevelSerialization::FindLevelPath(level.name).lexically_normal();
            json now = LevelSerialization::LevelToJson(level);
            uses.openLevel = AssetReferences::Walk(now, names, false, false);
        }

        const std::shared_ptr<const AssetFileIndex::FileList> files = AssetFileIndex::Files(assets);
        for (const fs::path& file : *files) {
            const std::string extension = AssetReferences::LowerExtension(file);
            if (extension == ".lua" || extension == ".luau" || extension == ".vscript") {
                AssetReferences::FindInScript(file, referenceOf(file), needles, needles, uses.scripts);
                continue;
            }
            // Materials keep the picture, or the new one would show itself.
            if (extension == MaterialIO::kExtension || !AssetReferences::NamesAssets(extension) || (!openFile.empty() && file.lexically_normal() == openFile)) continue;

            std::string error;
            const std::string reference = referenceOf(file);
            const int count = AssetReferences::WalkFile(file, names, needles, to != nullptr, false, error);
            if (!error.empty()) {
                spdlog::error("Material: '{}' {}", reference, error);
                uses.problems.push_back(reference + ": " + error);
            }
            if (count == 0) continue;
            uses.files.push_back({file, reference, count});

            if (to != nullptr) AssetReferences::ForgetLoaded(file, reference);
        }

        for (const UILayouts::Info& info : UILayouts::List()) {
            Level* layout = UILayouts::Get(info.id);
            if (layout == nullptr) continue;
            json now = LevelSerialization::EntitiesToJson(*layout, EntityTransfer::AllEntityIDs(*layout));
            const int count = AssetReferences::Walk(now, names, false, false);
            if (count == 0) continue;
            uses.files.push_back({info.path, referenceOf(info.path), count});
            if (to == nullptr) continue;

            // One with unsaved edits stays unsaved: the user decides.
            const bool wasDirty = UILayouts::IsDirty(info.id);
            LevelManager::ReplaceTextureReference(*layout, from, *to);
            if (std::string error; !wasDirty && !UILayouts::Save(info.id, &error)) uses.problems.push_back(info.name + ": " + error);
        }

        json defaults = json::object();
        DefaultAssets::WriteToProjectSettings(defaults);
        MessageTemplates::WriteToProjectSettings(defaults);
        uses.defaults = AssetReferences::Walk(defaults, names, false, false) > 0;

        std::ranges::sort(uses.files, {}, &Uses::File::reference);
        return uses;
    }

    void ReplaceInOpenLevel(const std::string& from, const std::string& to, const int count) {
        using namespace MapEditorInternal;
        Level& level = EditorLevel();
        LevelManager::ScopedCurrentLevel scope(level);

        UndoStep step;
        step.kind = UNDO_GEOMETRY;
        step.labelKey = "editor.history.replace_texture";
        step.count = count;
        step.geometry = CaptureGeometryUndoSnapshot();
        step.withEntities = CaptureEntitiesSnapshot();

        LevelManager::ReplaceTextureReference(level, from, to);
        PushUndoStep(std::move(step));

        // The inspector's copy.
        if (const Entity* selected = level.GetEntity(selectedEntity.id)) selectedEntity = *selected;
    }

    std::string Format(const char* key, const std::initializer_list<std::string> args) {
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
}

int Uses::Total() const {
    int total = openLevel;
    for (const File& file : files) total += file.count;
    return total;
}

namespace MaterialReplace {
    Uses Find(const std::string& reference) {
        return Walk(reference, nullptr);
    }

    Uses Replace(const std::string& from, const std::string& to, PrefabEditor& prefabEditor, FlipbookEditor& flipbookEditor) {
        if (from.empty() || to.empty() || from == to) return {};
        Editor::WaitForAutoSave();

        Uses uses = Walk(from, &to);
        if (uses.openLevel > 0) ReplaceInOpenLevel(from, to, uses.openLevel);

        // Open in their own windows, maybe with unsaved edits.
        const auto replace = [&](Level& level) { LevelManager::ReplaceTextureReference(level, from, to); };
        prefabEditor.EditOpenPrefabs(replace);
        ImGuiDrawFunctions::EditOpenSectorPreset(replace);
        flipbookEditor.RenameReference(from, to);

        if (uses.defaults) {
            const bool inDefaults = DefaultAssets::RenameTextureReference(from, to);
            const bool inTemplates = MessageTemplates::RenameTextureReference(from, to);
            if ((inDefaults || inTemplates) && !MapEditorInternal::SaveProjectSettings())
                uses.problems.emplace_back("ProjectSettings.json");
        }

        spdlog::info("Material: '{}' now shows as '{}' in {} places", from, to, uses.Total());
        return uses;
    }
}

void MaterialReplacePopup::Open(const std::string& material, const bool backToPicture) {
    const std::string picture = MaterialLibrary::PictureOf(material);
    if (picture.empty()) return;

    from = backToPicture ? material : picture;
    to = backToPicture ? picture : material;
    uses = MaterialReplace::Find(from);
    done = false;
    openRequested = true;
}

std::optional<fs::path> MaterialReplacePopup::Draw(PrefabEditor& prefabEditor, FlipbookEditor& flipbookEditor) {
    using Localisation::Get;
    const std::string popup = Get("material_replace.title") + "###MaterialReplace";
    if (openRequested) {
        ImGui::OpenPopup(popup.c_str());
        openRequested = false;
    }

    ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return std::nullopt;

    std::optional<fs::path> openScript;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 500.0f);

    const std::string places = std::to_string(uses.Total());
    if (done) ImGui::TextUnformatted(Format("material_replace.done", {places, to}).c_str());
    else if (uses.Empty()) ImGui::TextUnformatted(Format("material_replace.none", {from}).c_str());
    else ImGui::TextUnformatted(Format("material_replace.ask", {from, to}).c_str());

    if (!uses.Empty()) {
        ImGui::Spacing();
        const int rows = static_cast<int>(uses.files.size()) + (uses.openLevel > 0 ? 1 : 0) + (uses.defaults ? 1 : 0);
        if (ImGui::BeginTable("##Uses", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                              ImVec2(500.0f, ImGui::GetTextLineHeightWithSpacing() * (static_cast<float>(std::min(rows, 10)) + 0.5f)))) {
            ImGui::TableSetupColumn("file", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("count", ImGuiTableColumnFlags_WidthFixed);
            const auto row = [](const std::string& name, const std::string& count) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(name.c_str());
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%s", count.c_str());
            };
            if (uses.openLevel > 0) row(Format("material_replace.open_level", {MapEditorInternal::EditorLevel().name}), std::to_string(uses.openLevel));
            for (const Uses::File& file : uses.files) row(file.reference, std::to_string(file.count));
            if (uses.defaults) row(Get("material_replace.defaults"), "");
            ImGui::EndTable();
        }
    }

    if (!uses.scripts.empty()) {
        ImGui::Spacing();
        ImGui::TextUnformatted(Get("material_replace.scripts").c_str());
        const float height = ImGui::GetTextLineHeightWithSpacing() * (static_cast<float>(std::min<std::size_t>(uses.scripts.size(), 6)) + 0.5f);
        if (ImGui::BeginChild("##Scripts", ImVec2(500.0f, height))) {
            for (std::size_t i = 0; i < uses.scripts.size(); ++i) {
                const AssetReferences::ScriptLine& script = uses.scripts[i];
                ImGui::PushID(static_cast<int>(i));
                const std::string label = script.line > 0 ? script.reference + ":" + std::to_string(script.line) : script.reference;
                if (ImGui::Selectable(label.c_str())) openScript = script.path;
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }

    if (!uses.problems.empty()) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.35f, 0.30f, 1.0f));
        ImGui::TextUnformatted(Get("material_replace.problems").c_str());
        for (const std::string& problem : uses.problems) ImGui::TextUnformatted(problem.c_str());
        ImGui::PopStyleColor();
    }

    if (!uses.Empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("%s", Get(done ? "material_replace.save_level" : "material_replace.undo_note").c_str());
    }
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    if (!done && !uses.Empty()) {
        if (ImGui::Button(Format("material_replace.confirm", {places}).c_str())) {
            uses = MaterialReplace::Replace(from, to, prefabEditor, flipbookEditor);
            done = true;
        }
        ImGui::SameLine();
        if (ImGui::Button(Get("common.cancel").c_str()) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    }
    else if (ImGui::Button(Get("common.close").c_str()) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

    if (openScript) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return openScript;
}
