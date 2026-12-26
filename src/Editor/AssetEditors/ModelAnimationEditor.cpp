#include "Headers/Editor/AssetEditors/ModelAnimationEditor.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Editor/Widgets/SearchCombo.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/Renderer/ModelRig.hpp"
#include "Headers/TagRegistry.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"

namespace fs = std::filesystem;

namespace {
    using Localisation::Get;

    const ImVec4 CLIP_ERROR_COLOR = {0.95f, 0.35f, 0.30f, 1.0f};
    const ImVec4 CLIP_WARNING_COLOR = {1.0f, 0.6f, 0.1f, 1.0f};
    const ImVec4 CLIP_UNSAVED_COLOR = {0.95f, 0.80f, 0.35f, 1.0f};

    constexpr int PICTURE_PIXELS = 384;
    constexpr float STAGE_MIN = 140.0f;
    constexpr float STAGE_MAX = 420.0f;
    // Degrees the model turns per pixel dragged.
    constexpr float TURN_SPEED = 0.5f;

    void ClipText(const ImVec4& color, const std::string& text) {
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::PopStyleColor();
    }

    bool ClipIconButton(const char* id, const char* icon, const char* fallback, const std::string& tooltip, const ImVec2 size) {
        ImGui::PushID(id);
        ImFont* iconFont = MapEditorInternal::editorIconFont;
        if (iconFont != nullptr) ImGui::PushFont(iconFont, 0.0f);
        const bool pressed = ImGui::Button(iconFont != nullptr ? icon : fallback, size);
        if (iconFont != nullptr) ImGui::PopFont();
        ImGuiDrawFunctions::Tooltip(tooltip.c_str());
        ImGui::PopID();
        return pressed;
    }

    bool BeginClipTable(const char* id) {
        if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit)) return false;
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    void ClipRow(const std::string& label) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label.c_str());
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    std::string ClipSeconds(const float seconds) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f s", seconds);
        return text;
    }

    // "Footstep() -> Attack": what a marker does, for its tooltip and title.
    std::string ClipCallText(const ModelClipCall& moment) {
        std::string text = moment.eventFunction.empty() ? "" : moment.eventFunction + "()";
        for (const FlipbookFrameCall& call : moment.calls) {
            if (call.target != FlipbookCallTarget::SELF && call.tag == NO_TAG) continue;
            const std::string name = call.target == FlipbookCallTarget::EVENT_TAG
                                         ? TagRegistry::GetName(call.tag).value_or(Get("tags.missing"))
                                         : call.dispatch;
            if (!name.empty()) text += (text.empty() ? "" : ", ") + name;
        }
        return text.empty() ? Get("model_animation_editor.call_empty") : text;
    }

    // A round distance between two labels, for `pixelsPerSecond`.
    float ClipTickStep(const float pixelsPerSecond) {
        constexpr float LABEL_GAP = 48.0f;
        for (const float step : {0.05f, 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 30.0f, 60.0f, 300.0f})
            if (step * pixelsPerSecond >= LABEL_GAP) return step;
        return 1000.0f;
    }
}

ModelAnimationEditor::~ModelAnimationEditor() {
    // ImGui is usually gone by now, and freed them on the graphics card.
    for (const std::unique_ptr<Document>& document : documents) closedPictures.push_back(document->picture);
    for (ImTextureData* picture : closedPictures) {
        if (picture == nullptr) continue;
        if (ImGui::GetCurrentContext() != nullptr) ImGui::UnregisterUserTexture(picture);
        IM_DELETE(picture);
    }
}

void ModelAnimationEditor::Open(const fs::path& absolutePath) {
    const fs::path path = absolutePath.lexically_normal();

    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != path) continue;
        document->focusRequested = true;
        return;
    }

    // Event function names are checked against the scripting registry.
    LevelSystem::EnsureScriptingInitialized();

    auto document = std::make_unique<Document>();
    document->id = nextDocumentId++;
    document->path = path;
    ModelAnimationIO::Load(path, document->asset, &document->loadError);
    documents.push_back(std::move(document));
}

void ModelAnimationEditor::Draw() {
    // A closed window's picture goes once the graphics card let go of it.
    std::erase_if(closedPictures, [](ImTextureData* picture) {
        if (picture->Status != ImTextureStatus_Destroyed) return false;
        ImGui::UnregisterUserTexture(picture);
        IM_DELETE(picture);
        return true;
    });

    for (const std::unique_ptr<Document>& document : documents) DrawDocumentWindow(*document);

    std::erase_if(documents, [this](const std::unique_ptr<Document>& document) {
        if (document->open) return false;
        if (document->picture != nullptr) {
            document->picture->WantDestroyNextFrame = true;
            closedPictures.push_back(document->picture);
        }
        return true;
    });
}

void ModelAnimationEditor::OnFileMoved(const fs::path& oldAbsolutePath, const fs::path& newAbsolutePath) {
    const fs::path oldPath = oldAbsolutePath.lexically_normal();
    for (const std::unique_ptr<Document>& document : documents)
        if (document->path == oldPath) document->path = newAbsolutePath.lexically_normal();
}

void ModelAnimationEditor::RenameModelReference(const std::string& oldReference, const std::string& newReference) {
    for (const std::unique_ptr<Document>& document : documents)
        if (document->asset.model == oldReference) document->asset.model = newReference;
}

std::string ModelAnimationEditor::ReferenceOf(const Document& document) {
    return AssetBrowser::ToAssetReference(document.path, AssetKind::ModelAnimation);
}

void ModelAnimationEditor::UpdateModel(Document& document) {
    const bool changed = document.asset.model != document.loadedModel;
    if (changed || ImGui::GetTime() >= document.nextModelCheck) {
        document.nextModelCheck = ImGui::GetTime() + 1.0;

        std::error_code error;
        const fs::file_time_type time = document.asset.model.empty()
                                            ? fs::file_time_type{}
                                            : fs::last_write_time(ProjectManager::GetAssetsPath() / document.asset.model, error);
        if (changed || time != document.modelTime) {
            // The inspector's list of clips is out of date too.
            if (!changed) ModelRigs::Invalidate(document.asset.model);

            document.loadedModel = document.asset.model;
            document.modelTime = time;
            document.modelError.clear();
            document.scene = {};
            document.modelLoading = true;
        }
    }
    if (!document.modelLoading) return;

    if (!document.asset.model.empty()) {
        const std::optional<bool> loaded = document.scene.TryLoad(document.asset.model, document.modelError);
        if (!loaded.has_value()) return;
        if (!*loaded && document.modelError.empty()) document.modelError = Get("model_animation_editor.model_failed");
    }
    document.modelLoading = false;

    const ModelRig& rig = document.scene.Rig();
    ShowClip(document, rig.FindClip(document.clip) != -1 ? document.clip : rig.clips.empty() ? std::string{} : rig.clips.front().name);
}

bool ModelAnimationEditor::PlaysInPlace(const Document& document) {
    return document.asset.SettingsOf(document.clip).rootMotion == ModelRootMotion::InPlace;
}

void ModelAnimationEditor::ShowClip(Document& document, const std::string& clip) {
    document.clip = clip;
    document.clock = {};
    document.clock.atStart = true;
    document.selectedCall = document.draggedCall = -1;
    document.pictureStale = true;
    document.scene.Frame(document.scene.Rig().FindClip(clip), PlaysInPlace(document), document.view);
}

void ModelAnimationEditor::DrawDocumentWindow(Document& document) {
    ImGui::SetNextWindowSize(ImVec2(480.0f, 780.0f), ImGuiCond_FirstUseEver);

    if (document.focusRequested) {
        ImGui::SetNextWindowFocus();
        document.focusRequested = false;
    }

    const std::string title = Get("model_animation_editor.title") + ": " + document.path.filename().string() +
                              (document.dirty ? "*" : "") + "###ModelAnimationEditor" + std::to_string(document.id);
    bool windowOpen = true;

    if (ImGui::Begin(title.c_str(), &windowOpen)) {
        if (!document.loadError.empty()) {
            ImGui::TextColored(CLIP_ERROR_COLOR, "%s", Get("model_animation_editor.load_failed").c_str());
            ImGui::TextWrapped("%s", document.loadError.c_str());
            if (ImGui::Button(Get("common.close").c_str())) document.open = false;
        }
        else {
            // The save button stands out while there's something to save.
            const bool dirty = document.dirty;
            if (dirty) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            const bool savePressed = ClipIconButton("save", ICON_FA_FLOPPY_DISK, "S", Get("common.save") + " (Ctrl+S)",
                                                    ImVec2(ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight()));
            if (dirty) ImGui::PopStyleColor();
            if (savePressed) Save(document);

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", ReferenceOf(document).c_str());

            if (document.dirty) {
                const std::string unsaved = Get("flipbook_editor.unsaved");
                ImGui::SameLine();
                const float gap = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(unsaved.c_str()).x;
                if (gap > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + gap);
                ImGui::TextColored(CLIP_UNSAVED_COLOR, "%s", unsaved.c_str());
            }

            if (!document.saveError.empty()) ClipText(CLIP_ERROR_COLOR, document.saveError);

            ImGui::Separator();
            ImGui::Spacing();

            UpdateModel(document);
            DrawModelAndClip(document);

            const ModelRig& rig = document.scene.Rig();
            if (const int clip = rig.FindClip(document.clip); clip != -1) {
                const float length = rig.clips[clip].length;
                DrawPreview(document, length);
                DrawTimeline(document, length);
                DrawCall(document, length);
                DrawClipSettings(document);
            }

            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl &&
                ImGui::IsKeyPressed(ImGuiKey_S, false))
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

void ModelAnimationEditor::DrawModelAndClip(Document& document) {
    std::string model = document.asset.model;
    if (MapEditorInternal::DrawAssetField(Get("model_animation_editor.model").c_str(), model, AssetKind::Model)) {
        document.asset.model = model;
        document.dirty = true;
        UpdateModel(document);
    }
    ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.model").c_str());

    const ModelRig& rig = document.scene.Rig();
    if (document.asset.model.empty()) {
        ImGui::TextDisabled("%s", Get("model_animation_editor.no_model").c_str());
        return;
    }
    if (document.modelLoading) {
        ImGui::TextDisabled("%s", Get("component.model_animation.loading").c_str());
        return;
    }
    if (!document.modelError.empty()) {
        ClipText(CLIP_ERROR_COLOR, document.modelError);
        return;
    }

    DrawLostClips(document);

    if (rig.clips.empty()) {
        ClipText(CLIP_WARNING_COLOR, Get("component.model_animation.no_clips"));
        return;
    }

    // The movement alone, so the preview is a stick figure.
    if (rig.skeletonOnly) ImGui::TextDisabled("%s", Get("model_animation_editor.skeleton_only").c_str());

    const int shown = rig.FindClip(document.clip);
    if (SearchCombo::Begin(ImGuiDrawFunctions::LabelRow(Get("component.model_animation.clip")).c_str(),
                           (shown != -1 ? rig.clips[shown].label : document.clip).c_str())) {
        for (const ModelRig::Clip& clip : rig.clips)
            if (SearchCombo::Item((clip.label + "  (" + ClipSeconds(clip.length) + ")##" + clip.name).c_str(), clip.name == document.clip))
                ShowClip(document, clip.name);
        SearchCombo::End();
    }
    ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.clip").c_str());
}

// Settings of clips the model no longer has (renamed in Blender, say): give
// them to the shown clip, or remove them.
void ModelAnimationEditor::DrawLostClips(Document& document) {
    const ModelRig& rig = document.scene.Rig();
    int remove = -1;

    for (size_t i = 0; i < document.asset.clips.size(); ++i) {
        ModelClipSettings& settings = document.asset.clips[i];
        if (rig.FindClip(settings.clip) != -1) continue;

        ImGui::PushID(static_cast<int>(i));
        ClipText(CLIP_WARNING_COLOR, Get("model_animation_editor.lost_clip") + " '" + settings.clip + "'");

        if (!document.clip.empty()) {
            if (ImGui::SmallButton((Get("model_animation_editor.lost_clip_use") + " '" + document.clip + "'").c_str())) {
                ModelClipSettings moved = settings;
                moved.clip = document.clip;
                document.asset.Edit(document.clip) = std::move(moved); // may move the list: `settings` is gone
                remove = static_cast<int>(i);
            }
            ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.lost_clip_use").c_str());
            ImGui::SameLine();
        }
        if (ImGui::SmallButton(Get("common.delete").c_str())) remove = static_cast<int>(i);
        ImGui::PopID();
        if (remove != -1) break;
    }

    if (remove != -1) {
        document.asset.clips.erase(document.asset.clips.begin() + remove);
        document.selectedCall = -1;
        document.dirty = true;
    }
}

void ModelAnimationEditor::UpdatePicture(Document& document) {
    // Soft edges cost 4 times as much, so not while it moves.
    const bool moving = document.playing || ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (!document.pictureStale && (document.pictureSmooth || moving)) return;

    const ModelRig& rig = document.scene.Rig();
    std::vector<unsigned char> pixels;
    std::string error;
    if (!document.scene.Draw(document.view, rig.Place(rig.Sample(rig.FindClip(document.clip), document.clock.time, PlaysInPlace(document))), !moving,
                             PICTURE_PIXELS, pixels, error))
        pixels.assign(static_cast<size_t>(PICTURE_PIXELS) * PICTURE_PIXELS * 4, 0);

    if (document.picture == nullptr) {
        document.picture = IM_NEW(ImTextureData)();
        document.picture->Create(ImTextureFormat_RGBA32, PICTURE_PIXELS, PICTURE_PIXELS);
        ImGui::RegisterUserTexture(document.picture);
    }
    std::memcpy(document.picture->GetPixels(), pixels.data(), pixels.size());
    ImTextureDataQueueUpload(document.picture, 0, 0, PICTURE_PIXELS, PICTURE_PIXELS);

    document.pictureStale = false;
    document.pictureSmooth = !moving;
}

void ModelAnimationEditor::DrawPreview(Document& document, const float length) {
    const ModelClipSettings& settings = document.asset.SettingsOf(document.clip);

    if (document.playing) {
        float leftover = 0.0f;
        document.playing = ModelAnimation::Advance(document.clock, length, settings.loopMode,
                                                   ImGui::GetIO().DeltaTime * std::max(settings.speed, 0.0f), [](float, float) {}, leftover);
        document.pictureStale = true;
    }

    // Room is left for the timeline and the settings under it.
    const float width = ImGui::GetContentRegionAvail().x;
    const float side = std::clamp(std::min(width, ImGui::GetWindowHeight() * 0.42f), STAGE_MIN, STAGE_MAX);
    const ImVec2 stage = ImGui::GetCursorScreenPos();

    ImGui::InvisibleButton("##stage", ImVec2(std::max(width, 1.0f), side));
    ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.preview").c_str());
    if (ImGui::IsItemActive()) {
        const ImVec2 moved = ImGui::GetIO().MouseDelta;
        if (moved.x != 0.0f || moved.y != 0.0f) {
            document.view.yaw = std::remainder(document.view.yaw - moved.x * TURN_SPEED, 360.0f);
            document.view.pitch = std::clamp(document.view.pitch + moved.y * TURN_SPEED, -89.0f, 89.0f);
            document.pictureStale = true;
        }
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        document.view.yaw = ModelPreview::View{}.yaw;
        document.view.pitch = ModelPreview::View{}.pitch;
        document.pictureStale = true;
    }

    UpdatePicture(document);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 stageEnd(stage.x + width, stage.y + side);
    drawList->AddRectFilled(stage, stageEnd, IM_COL32(44, 44, 50, 255));
    const float left = stage.x + (width - side) * 0.5f;
    drawList->PushClipRect(stage, stageEnd, true);
    drawList->AddImage(document.picture->GetTexRef(), ImVec2(left, stage.y), ImVec2(left + side, stage.y + side));
    drawList->PopClipRect();
    drawList->AddRect(stage, stageEnd, IM_COL32(85, 85, 95, 255));

    // Play / pause, back to the start, and where it is.
    const ImVec2 buttonSize(ImGui::GetFrameHeight() * 1.3f, ImGui::GetFrameHeight());
    if (ClipIconButton("first", ICON_FA_BACKWARD_FAST, "|<", Get("model_animation_editor.to_start"), buttonSize)) {
        document.clock = {};
        document.clock.atStart = true;
        document.pictureStale = true;
    }
    ImGui::SameLine(0.0f, 2.0f);
    if (document.playing) {
        if (ClipIconButton("pause", ICON_FA_PAUSE, "||", Get("model_animation_editor.pause"), buttonSize)) document.playing = false;
    }
    else if (ClipIconButton("play", ICON_FA_PLAY, ">", Get("flipbook_editor.play"), buttonSize)) {
        // A finished Once clip plays again from the start, as in game.
        if (settings.loopMode == FlipbookLoopMode::Once && document.clock.time >= length) document.clock = {};
        document.playing = length > 0.0f;
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s / %s", ClipSeconds(document.clock.time).c_str(), ClipSeconds(length).c_str());
}

void ModelAnimationEditor::DrawTimeline(Document& document, const float length) {
    const float textHeight = ImGui::GetTextLineHeight();
    const float markerSize = std::round(textHeight * 0.45f);
    const float padding = markerSize + 4.0f; // so the ends can be grabbed
    const float rulerHeight = textHeight + 8.0f;
    const float height = rulerHeight + markerSize * 2.0f + 14.0f;

    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 size(std::max(ImGui::GetContentRegionAvail().x, 60.0f), height);
    const ImVec2 max(min.x + size.x, min.y + size.y);
    const float track = size.x - padding * 2.0f;
    const float markerY = min.y + rulerHeight + (height - rulerHeight) * 0.5f;

    const auto xOf = [&](const float time) { return min.x + padding + (length > 0.0f ? std::clamp(time / length, 0.0f, 1.0f) : 0.0f) * track; };
    const auto timeAt = [&](const float x) { return std::clamp((x - min.x - padding) / track, 0.0f, 1.0f) * length; };

    ImGui::InvisibleButton("##timeline", size);
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    // The marker under the cursor; the selected one first when they overlap.
    int hovered = -1;
    const std::vector<ModelClipCall>& calls = document.asset.SettingsOf(document.clip).calls;
    if (ImGui::IsItemHovered() && mouse.y >= min.y + rulerHeight)
        for (int i = 0; i < static_cast<int>(calls.size()); ++i)
            if (std::abs(mouse.x - xOf(calls[i].time)) <= markerSize + 1.0f && (hovered == -1 || i == document.selectedCall)) hovered = i;

    if (ImGui::IsItemActivated()) {
        document.draggedCall = hovered;
        if (hovered != -1) document.selectedCall = hovered;
    }

    if (ImGui::IsItemActive()) {
        // A marker takes the playhead along, to see the pose it's put on. A
        // plain click on one doesn't move it.
        const bool dragging = ImGui::IsMouseDragging(ImGuiMouseButton_Left);
        const bool onMarker = document.draggedCall >= 0 && document.draggedCall < static_cast<int>(calls.size());
        const float time = onMarker && !dragging ? calls[document.draggedCall].time : timeAt(mouse.x);

        if (onMarker && dragging && calls[document.draggedCall].time != time) {
            document.asset.Edit(document.clip).calls[document.draggedCall].time = time;
            document.dirty = true;
        }

        document.playing = false;
        if (document.clock.time != time) document.pictureStale = true;
        document.clock = {std::min(time, length), 1, time <= 0.0f};
    }
    else document.draggedCall = -1;

    if (hovered != -1 && !ImGui::IsItemActive())
        ImGui::SetTooltip("%s  %s", ClipSeconds(calls[hovered].time).c_str(), ClipCallText(calls[hovered]).c_str());
    else if (!ImGui::IsItemActive()) ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.timeline").c_str());

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImU32 lineColor = ImGui::GetColorU32(ImGuiCol_Border);
    const ImU32 dimText = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    drawList->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);
    drawList->PushClipRect(min, max, true);

    if (length > 0.0f) {
        const float step = ClipTickStep(track / length);
        for (int i = 0; static_cast<float>(i) * step <= length + 0.0001f; ++i) {
            const float x = xOf(static_cast<float>(i) * step);
            char label[16];
            std::snprintf(label, sizeof(label), "%g", static_cast<double>(static_cast<float>(i) * step));
            drawList->AddLine(ImVec2(x, min.y), ImVec2(x, min.y + rulerHeight), lineColor);
            // The one at the end goes on the line's other side, to fit.
            const float width = ImGui::CalcTextSize(label).x;
            drawList->AddText(ImVec2(x + 3.0f + width <= max.x - 2.0f ? x + 3.0f : x - 3.0f - width, min.y + 2.0f), dimText, label);
        }
    }
    drawList->AddLine(ImVec2(min.x, min.y + rulerHeight), ImVec2(max.x, min.y + rulerHeight), lineColor);
    drawList->AddLine(ImVec2(xOf(0.0f), markerY), ImVec2(xOf(length), markerY), lineColor);

    const float playhead = std::round(xOf(document.clock.time));
    const ImU32 playheadColor = ImGui::GetColorU32(ImGuiCol_CheckMark);
    drawList->AddLine(ImVec2(playhead, min.y), ImVec2(playhead, max.y), playheadColor, 2.0f);
    drawList->AddTriangleFilled(ImVec2(playhead - 6.0f, min.y), ImVec2(playhead + 6.0f, min.y), ImVec2(playhead, min.y + 9.0f), playheadColor);

    for (int i = 0; i < static_cast<int>(calls.size()); ++i) {
        const ImVec2 at(std::round(xOf(calls[i].time)), std::round(markerY));
        const ImVec2 top(at.x, at.y - markerSize), right(at.x + markerSize, at.y), bottom(at.x, at.y + markerSize), left(at.x - markerSize, at.y);
        const bool selected = i == document.selectedCall;
        drawList->AddQuadFilled(top, right, bottom, left, selected || i == hovered ? IM_COL32(255, 205, 90, 255) : IM_COL32(225, 150, 50, 255));
        drawList->AddQuad(top, right, bottom, left, selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(30, 30, 30, 255), selected ? 2.0f : 1.0f);
    }
    drawList->PopClipRect();

    if (ImGui::Button(("+ " + Get("model_animation_editor.add_call")).c_str(), ImVec2(-FLT_MIN, 0.0f))) {
        std::vector<ModelClipCall>& edited = document.asset.Edit(document.clip).calls;
        edited.push_back({.time = document.clock.time});
        document.selectedCall = static_cast<int>(edited.size()) - 1;
        document.playing = false;
        document.dirty = true;
    }
    ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.add_call").c_str());
}

void ModelAnimationEditor::DrawCall(Document& document, const float length) {
    const std::vector<ModelClipCall>& calls = document.asset.SettingsOf(document.clip).calls;
    if (document.selectedCall < 0 || document.selectedCall >= static_cast<int>(calls.size())) return;

    ImGui::Spacing();
    ImGui::SeparatorText((Get("model_animation_editor.call") + ": " + ClipCallText(calls[document.selectedCall])).c_str());

    // Its clip has settings of its own already, so this changes nothing.
    std::vector<ModelClipCall>& edited = document.asset.Edit(document.clip).calls;
    ModelClipCall& call = edited[document.selectedCall];
    ImGui::PushID(document.selectedCall);

    if (BeginClipTable("##call")) {
        ClipRow(Get("model_animation_editor.time"));
        if (ImGui::DragFloat("##time", &call.time, 0.005f, 0.0f, length, "%.3f", ImGuiSliderFlags_AlwaysClamp)) {
            document.playing = false;
            document.clock = {call.time, 1, call.time <= 0.0f};
            document.pictureStale = document.dirty = true;
        }
        ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.time").c_str());

        ClipRow(Get("flipbook_editor.event"));
        if (ImGui::InputText("##event", &call.eventFunction)) document.dirty = true;
        ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.event").c_str());
        ImGui::EndTable();
    }

    if (std::string reason; !FlipbookIO::IsValidEventFunction(call.eventFunction, &reason)) ClipText(CLIP_ERROR_COLOR, reason);
    if (call.time > length) ClipText(CLIP_WARNING_COLOR, Get("model_animation_editor.call_past_end"));

    if (ImGuiDrawFunctions::DrawFlipbookFrameCalls(call.calls, ReferenceOf(document))) document.dirty = true;

    const bool deleteKey = ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false);
    ImGui::PushStyleColor(ImGuiCol_Text, CLIP_ERROR_COLOR);
    const bool removed = ImGui::Button((Get("model_animation_editor.remove_call") + "##remove").c_str());
    ImGui::PopStyleColor();
    ImGui::PopID();

    if (removed || deleteKey) {
        edited.erase(edited.begin() + document.selectedCall);
        document.selectedCall = -1;
        document.dirty = true;
    }
}

void ModelAnimationEditor::DrawClipSettings(Document& document) {
    ImGui::Spacing();
    const int shownClip = document.scene.Rig().FindClip(document.clip);
    ImGui::SeparatorText((Get("model_animation_editor.settings") + ": " + (shownClip != -1 ? document.scene.Rig().clips[shownClip].label : document.clip)).c_str());
    if (!BeginClipTable("##clip_settings")) return;

    // Written into the file only once something is changed.
    ModelClipSettings settings = document.asset.SettingsOf(document.clip);
    bool changed = false;

    static constexpr const char* LOOP_KEYS[] = {"flipbook_editor.loop_mode.once", "flipbook_editor.loop_mode.loop", "flipbook_editor.loop_mode.ping_pong"};
    ClipRow(Get("component.flipbook.loop"));
    if (SearchCombo::Begin("##loop", Get(LOOP_KEYS[static_cast<int>(settings.loopMode)]).c_str())) {
        for (int mode = 0; mode < 3; ++mode)
            if (SearchCombo::Item(Get(LOOP_KEYS[mode]).c_str(), mode == static_cast<int>(settings.loopMode))) {
                settings.loopMode = static_cast<FlipbookLoopMode>(mode);
                document.clock.direction = 1;
                changed = true;
            }
        SearchCombo::End();
    }
    ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.loop").c_str());

    ClipRow(Get("component.flipbook.speed"));
    changed |= ImGui::DragFloat("##speed", &settings.speed, 0.01f, 0.0f, 100.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.speed").c_str());

    ClipRow(Get("model_animation_editor.blend_time"));
    changed |= ImGui::DragFloat("##blend", &settings.blendTime, 0.005f, 0.0f, 10.0f, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
    ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.model_animation_editor.blend_time").c_str());

    // Greyed out for a clip that doesn't go anywhere.
    const ModelRig& rig = document.scene.Rig();
    bool rootMotionChanged = false;
    if (rig.HasBones() || rig.skeletonOnly) {
        static constexpr const char* ROOT_MOTION_KEYS[] = {"model_animation_editor.root_motion.in_place", "model_animation_editor.root_motion.as_authored"};
        const int clip = rig.FindClip(document.clip);
        const bool travels = clip != -1 && rig.clips[clip].travelNode != -1;

        ClipRow(Get("model_animation_editor.root_motion"));
        ImGui::BeginDisabled(!travels);
        if (SearchCombo::Begin("##root_motion", Get(ROOT_MOTION_KEYS[static_cast<int>(settings.rootMotion)]).c_str())) {
            for (int mode = 0; mode < 2; ++mode)
                if (SearchCombo::Item(Get(ROOT_MOTION_KEYS[mode]).c_str(), mode == static_cast<int>(settings.rootMotion))) {
                    settings.rootMotion = static_cast<ModelRootMotion>(mode);
                    changed = rootMotionChanged = true;
                }
            SearchCombo::End();
        }
        ImGui::EndDisabled();
        ImGuiDrawFunctions::TooltipEvenDisabled(Get(travels ? "editor.tooltip.model_animation_editor.root_motion" : "editor.tooltip.model_animation_editor.root_motion_none").c_str());
    }
    ImGui::EndTable();

    if (changed) {
        settings.clip = document.clip;
        document.asset.Edit(document.clip) = std::move(settings);
        document.dirty = true;
    }

    if (rootMotionChanged) {
        document.scene.Frame(rig.FindClip(document.clip), PlaysInPlace(document), document.view);
        document.pictureStale = true;
    }
}

void ModelAnimationEditor::DrawClosePrompt(Document& document) {
    const std::string popupId = Get("model_animation_editor.close_title") + "##ModelAnimationClose" + std::to_string(document.id);

    if (document.closePromptRequested) {
        ImGui::OpenPopup(popupId.c_str());
        document.closePromptRequested = false;
    }
    if (!ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    ImGui::TextUnformatted(Get("model_animation_editor.close_prompt").c_str());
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

bool ModelAnimationEditor::Save(Document& document) {
    for (const ModelClipSettings& clip : document.asset.clips)
        for (const ModelClipCall& call : clip.calls) {
            if (FlipbookIO::IsValidEventFunction(call.eventFunction)) continue;
            document.saveError = Get("flipbook_editor.invalid_events") + " (" + clip.clip + ", " + ClipSeconds(call.time) + ")";
            return false;
        }

    if (std::string error; !ModelAnimationIO::Save(document.path, document.asset, &error)) {
        document.saveError = error;
        return false;
    }

    document.saveError.clear();
    document.dirty = false;
    ModelAnimationLibrary::Invalidate(ReferenceOf(document));
    return true;
}
