#include "Headers/Editor/AssetEditors/MaterialEditor.hpp"

#include <algorithm>
#include <cfloat>

#include "imgui.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "Headers/Editor/AssetBrowser/EditorTextureCache.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"

namespace fs = std::filesystem;

namespace {
    using Localisation::Get;

    const ImVec4 MATERIAL_ERROR_COLOR = {0.95f, 0.35f, 0.30f, 1.0f};
    const ImVec4 MATERIAL_UNSAVED_COLOR = {0.95f, 0.80f, 0.35f, 1.0f};

    constexpr float PREVIEW_MIN = 96.0f;
    constexpr float PREVIEW_MAX = 256.0f;
    constexpr float CHECKER = 8.0f;

    void MaterialRow(const char* labelKey, const char* tooltipKey) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(Get(labelKey).c_str());
        ImGuiDrawFunctions::Tooltip(Get(tooltipKey).c_str());
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
    }
}

void MaterialEditor::Open(const fs::path& absolutePath) {
    const fs::path path = absolutePath.lexically_normal();

    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != path) continue;
        document->focusRequested = true;
        return;
    }

    auto document = std::make_unique<Document>();
    document->id = nextDocumentId++;
    document->path = path;
    MaterialIO::Load(path, document->asset, &document->loadError);
    documents.push_back(std::move(document));
}

void MaterialEditor::Draw() {
    for (const std::unique_ptr<Document>& document : documents) DrawDocumentWindow(*document);

    std::erase_if(documents, [](const std::unique_ptr<Document>& document) {
        if (document->open) return false;
        // Not saved: everything goes back to the file.
        if (document->dirty) MaterialLibrary::Invalidate(ReferenceOf(*document));
        return true;
    });
}

void MaterialEditor::OnFileMoved(const fs::path& oldAbsolutePath, const fs::path& newAbsolutePath) {
    const fs::path oldPath = oldAbsolutePath.lexically_normal();
    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != oldPath) continue;
        document->path = newAbsolutePath.lexically_normal();
        if (document->dirty) MaterialLibrary::Set(ReferenceOf(*document), document->asset);
    }
}

void MaterialEditor::RenameTextureReference(const std::string& oldReference, const std::string& newReference) {
    for (const std::unique_ptr<Document>& document : documents) {
        if (document->asset.texture != oldReference) continue;
        document->asset.texture = newReference;
        if (document->dirty) MaterialLibrary::Set(ReferenceOf(*document), document->asset);
    }
}

std::string MaterialEditor::ReferenceOf(const Document& document) {
    return AssetBrowser::ToAssetReference(document.path, AssetKind::Texture);
}

void MaterialEditor::DrawDocumentWindow(Document& document) {
    ImGui::SetNextWindowSize(ImVec2(360.0f, 460.0f), ImGuiCond_FirstUseEver);

    if (document.focusRequested) {
        ImGui::SetNextWindowFocus();
        document.focusRequested = false;
    }

    const std::string title = Get("material_editor.title") + ": " + document.path.filename().string() + (document.dirty ? "*" : "") +
                              "###MaterialEditor" + std::to_string(document.id);
    bool windowOpen = true;

    if (ImGui::Begin(title.c_str(), &windowOpen)) {
        if (!document.loadError.empty()) {
            ImGui::TextColored(MATERIAL_ERROR_COLOR, "%s", Get("material_editor.load_failed").c_str());
            ImGui::TextWrapped("%s", document.loadError.c_str());
            if (ImGui::Button(Get("common.close").c_str())) document.open = false;
        }
        else {
            // The save button stands out while there's something to save.
            const bool dirty = document.dirty;
            ImFont* iconFont = MapEditorInternal::editorIconFont;
            if (dirty) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (iconFont != nullptr) ImGui::PushFont(iconFont, 0.0f);
            const bool savePressed = ImGui::Button(iconFont != nullptr ? ICON_FA_FLOPPY_DISK "##Save" : "S##Save",
                                                   ImVec2(ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight()));
            if (iconFont != nullptr) ImGui::PopFont();
            if (dirty) ImGui::PopStyleColor();
            ImGuiDrawFunctions::Tooltip((Get("common.save") + " (Ctrl+S)").c_str());

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", ReferenceOf(document).c_str());

            if (dirty) {
                const std::string unsaved = Get("flipbook_editor.unsaved");
                ImGui::SameLine();
                const float gap = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(unsaved.c_str()).x;
                if (gap > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + gap);
                ImGui::TextColored(MATERIAL_UNSAVED_COLOR, "%s", unsaved.c_str());
            }

            if (!document.saveError.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, MATERIAL_ERROR_COLOR);
                ImGui::TextWrapped("%s", document.saveError.c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Separator();
            ImGui::Spacing();

            DrawPreview(document);
            ImGui::Spacing();
            DrawFields(document);

            if (savePressed || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl &&
                                ImGui::IsKeyPressed(ImGuiKey_S, false)))
                Save(document);
        }
    }
    ImGui::End();

    if (!windowOpen) {
        if (document.dirty && document.loadError.empty()) document.closePromptRequested = true;
        else document.open = false;
    }

    DrawClosePrompt(document);
}

void MaterialEditor::DrawPreview(const Document& document) {
    const float size = std::clamp(ImGui::GetContentRegionAvail().x, PREVIEW_MIN, PREVIEW_MAX);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - size) * 0.5f));

    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + size, min.y + size);
    ImGui::Dummy(ImVec2(size, size));

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(min, max, true);
    drawList->AddRectFilled(min, max, IM_COL32(48, 48, 54, 255));
    int row = 0;
    for (float y = min.y; y < max.y; y += CHECKER, ++row)
        for (float x = min.x + static_cast<float>(row % 2) * CHECKER; x < max.x; x += CHECKER * 2.0f)
            drawList->AddRectFilled(ImVec2(x, y), ImVec2(x + CHECKER, y + CHECKER), IM_COL32(62, 62, 70, 255));
    drawList->PopClipRect();

    const EditorTextureCache::Texture* picture =
        document.asset.texture.empty() ? nullptr : MapEditorInternal::GetEditorTexture(document.asset.texture);

    if (picture != nullptr && picture->width > 0 && picture->height > 0) {
        const float scale = size / static_cast<float>(std::max(picture->width, picture->height));
        const ImVec2 fitted(static_cast<float>(picture->width) * scale, static_cast<float>(picture->height) * scale);
        const ImVec2 at(min.x + (size - fitted.x) * 0.5f, min.y + (size - fitted.y) * 0.5f);
        const Vector3& color = document.asset.color;
        drawList->AddImage(picture->imguiID, at, ImVec2(at.x + fitted.x, at.y + fitted.y), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                           ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, 1.0f)));
    }
    else {
        const std::string text = Get(document.asset.texture.empty() ? "material_editor.no_texture" : "material_editor.texture_missing");
        const ImVec2 textSize = ImGui::CalcTextSize(text.c_str(), nullptr, false, size - 16.0f);
        drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(min.x + (size - textSize.x) * 0.5f, min.y + (size - textSize.y) * 0.5f),
                          ImGui::GetColorU32(ImGuiCol_TextDisabled), text.c_str(), nullptr, size - 16.0f);
    }
    drawList->AddRect(min, max, ImGui::GetColorU32(ImGuiCol_Border));
}

void MaterialEditor::DrawFields(Document& document) {
    if (!ImGui::BeginTable("MaterialFields", 2, ImGuiTableFlags_SizingFixedFit)) return;
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);

    bool changed = false;

    MaterialRow("material_editor.texture", "material_editor.tooltip.texture");
    if (std::string texture = document.asset.texture; MapEditorInternal::DrawTextureThumbnailField(texture, 64.0f, nullptr, {})) {
        // Another material dropped here gives its picture.
        document.asset.texture = MaterialLibrary::PictureOf(texture);
        changed = true;
    }

    MaterialRow("material_editor.color", "material_editor.tooltip.color");
    float color[3] = {document.asset.color.x, document.asset.color.y, document.asset.color.z};
    if (ImGui::ColorEdit3("##Color", color)) {
        document.asset.color = {std::clamp(color[0], 0.0f, 1.0f), std::clamp(color[1], 0.0f, 1.0f), std::clamp(color[2], 0.0f, 1.0f)};
        changed = true;
    }

    ImGui::EndTable();

    if (!changed) return;
    document.dirty = true;
    MaterialLibrary::Set(ReferenceOf(document), document.asset);
}

void MaterialEditor::DrawClosePrompt(Document& document) {
    const std::string popupId = Get("material_editor.close_title") + "##MaterialClose" + std::to_string(document.id);

    if (document.closePromptRequested) {
        ImGui::OpenPopup(popupId.c_str());
        document.closePromptRequested = false;
    }
    if (!ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    ImGui::TextUnformatted(Get("material_editor.close_prompt").c_str());
    ImGui::TextDisabled("%s", ReferenceOf(document).c_str());
    ImGui::Spacing();

    if (ImGui::Button(Get("common.save").c_str())) {
        // A failed save keeps the window open so the error can be read.
        if (Save(document)) document.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(Get("flipbook_editor.discard").c_str())) {
        document.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(Get("common.cancel").c_str())) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

bool MaterialEditor::Save(Document& document) {
    if (std::string error; !MaterialIO::Save(document.path, document.asset, &error)) {
        document.saveError = error;
        return false;
    }

    document.saveError.clear();
    document.dirty = false;
    MaterialLibrary::Invalidate(ReferenceOf(document));
    return true;
}
