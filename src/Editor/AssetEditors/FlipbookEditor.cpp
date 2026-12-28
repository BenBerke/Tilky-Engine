//
// Created by berke on 10/9/2026.
//

#include "Headers/Editor/AssetEditors/FlipbookEditor.hpp"
#include "Headers/Editor/Widgets/SearchCombo.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdio>

#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/TagRegistry.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"

namespace fs = std::filesystem;

namespace {
    using Localisation::Get;

    // Drag-and-drop payload for reordering frames. Carries the document id so
    // a frame can't be dropped into another flipbook's list.
    constexpr const char* FLIPBOOK_FRAME_PAYLOAD = "TILKY_FLIPBOOK_FRAME";

    struct FlipbookFramePayload {
        int documentId;
        int index;
    };

    const ImVec4 FLIPBOOK_ERROR_COLOR = {0.95f, 0.35f, 0.30f, 1.0f};
    const ImVec4 FLIPBOOK_UNSAVED_COLOR = {0.95f, 0.80f, 0.35f, 1.0f};

    // Same safety cap as the game (FlipbookSystem) for a stalled frame.
    constexpr int MAX_PREVIEW_STEPS_PER_FRAME = 256;

    bool CtrlSPressed() {
        return ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false);
    }

    // The frame list's rows and the preview stage.
    constexpr float ROW_THUMB_SIZE = 36.0f;
    constexpr float PREVIEW_MIN_SIZE = 96.0f;
    constexpr float PREVIEW_MAX_SIZE = 256.0f;
    constexpr float CHECKER_CELL = 8.0f;

    const ImU32 CHECKER_DARK = IM_COL32(44, 44, 50, 255);
    const ImU32 CHECKER_LIGHT = IM_COL32(58, 58, 66, 255);
    const ImU32 PICTURE_BORDER = IM_COL32(85, 85, 95, 255);

    // The texture slots' names, as in the slot grid.
    constexpr const char* SIDE_NAMES[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    constexpr int SIDE_COUNT = 8;

    bool SideHasTexture(const FlipbookAsset& asset, const int side) {
        return std::ranges::any_of(asset.frames, [side](const FlipbookFrame& frame) { return !frame.textures[side].empty(); });
    }

    // The texture a frame is shown with in the list: the previewed side, or
    // its first filled one, starting from the front (slot 0).
    const std::string& FrameDisplayTexture(const FlipbookFrame& frame, const int side) {
        if (!frame.textures[side].empty()) return frame.textures[side];

        for (const std::string& texture : frame.textures)
            if (!texture.empty()) return texture;

        return frame.textures[0];
    }

    void DrawCheckerboard(ImDrawList* drawList, const ImVec2 min, const ImVec2 max) {
        drawList->AddRectFilled(min, max, CHECKER_DARK);

        int row = 0;
        for (float y = min.y; y < max.y; y += CHECKER_CELL, ++row) {
            int column = 0;
            for (float x = min.x; x < max.x; x += CHECKER_CELL, ++column) {
                if (((row + column) & 1) == 0) continue;

                drawList->AddRectFilled(ImVec2(x, y), ImVec2(std::min(x + CHECKER_CELL, max.x), std::min(y + CHECKER_CELL, max.y)),
                                        CHECKER_LIGHT);
            }
        }
    }

    // A texture drawn into the square at `min` with side `size`: on a
    // checkerboard, fitted to its aspect ratio, framed. "-" for no texture,
    // "?" while it loads or when the file is missing. Draw list only, so
    // it doesn't take part in layout or hovering.
    void DrawPicture(ImDrawList* drawList, const std::string& texture, const ImVec2 min, const float size) {
        const ImVec2 max(min.x + size, min.y + size);
        DrawCheckerboard(drawList, min, max);

        const ImTextureID textureID = MapEditorInternal::GetPreviewTextureID(texture);

        if (textureID != ImTextureID{}) {
            // Only the map editor's own cache knows a texture's size; the
            // runtime editor's previews are drawn square.
            float aspect = 1.0f;

            if (MapEditorInternal::previewTextureProvider == nullptr)
                if (const EditorTextureCache::Texture* cached = MapEditorInternal::GetEditorTexture(texture);
                    cached != nullptr && cached->width > 0 && cached->height > 0)
                    aspect = static_cast<float>(cached->width) / static_cast<float>(cached->height);

            const ImVec2 fitted = aspect >= 1.0f ? ImVec2(size, size / aspect) : ImVec2(size * aspect, size);
            const ImVec2 imageMin(min.x + (size - fitted.x) * 0.5f, min.y + (size - fitted.y) * 0.5f);

            drawList->AddImage(textureID, imageMin, ImVec2(imageMin.x + fitted.x, imageMin.y + fitted.y));
        }
        else {
            const char* text = texture.empty() ? "-" : "?";
            const ImVec2 textSize = ImGui::CalcTextSize(text);
            drawList->AddText(ImVec2(min.x + (size - textSize.x) * 0.5f, min.y + (size - textSize.y) * 0.5f),
                              ImGui::GetColorU32(ImGuiCol_TextDisabled), text);
        }

        drawList->AddRect(min, max, PICTURE_BORDER);
    }

    // A button showing a Font Awesome glyph, or `fallback` when the icon
    // font didn't load (the runtime editor has none).
    bool IconButton(const char* id, const char* icon, const char* fallback, const std::string& tooltip, const ImVec2 size) {
        ImGui::PushID(id);

        ImFont* iconFont = MapEditorInternal::editorIconFont;
        if (iconFont != nullptr) ImGui::PushFont(iconFont, 0.0f);
        const bool pressed = ImGui::Button(iconFont != nullptr ? icon : fallback, size);
        if (iconFont != nullptr) ImGui::PopFont();

        ImGuiDrawFunctions::Tooltip(tooltip.c_str());

        ImGui::PopID();
        return pressed;
    }

    // Two-column "label | widget" tables for the settings and frame fields.
    bool BeginPropertyTable(const char* id) {
        if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit)) return false;

        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    void PropertyRow(const std::string& label) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label.c_str());
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    // "Footstep()  -> Attack, Wall Hit": what reaching the frame does.
    std::string FrameEventText(const FlipbookFrame& frame) {
        std::string text = frame.eventFunction.empty() ? "" : frame.eventFunction + "()";

        std::string calls;
        for (const FlipbookFrameCall& call : frame.calls) {
            if (call.target != FlipbookCallTarget::SELF && call.tag == NO_TAG) continue; // none picked
            const std::string name = call.target == FlipbookCallTarget::EVENT_TAG
                                         ? TagRegistry::GetName(call.tag).value_or(Get("tags.missing"))
                                         : call.dispatch;
            if (!name.empty()) calls += (calls.empty() ? "-> " : ", ") + name;
        }

        if (!text.empty() && !calls.empty()) text += "  ";
        return text + calls;
    }

    std::string FormatSeconds(const float seconds) {
        char buffer[32];
        snprintf(buffer, sizeof(buffer), "%.3g s", seconds);
        return buffer;
    }
}

void FlipbookEditor::Open(const fs::path& absolutePath) {
    const fs::path path = absolutePath.lexically_normal();

    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != path) continue;

        document->focusRequested = true;
        return;
    }

    // Event function validation checks names against the scripting
    // registry, which is filled in when scripting initializes.
    LevelSystem::EnsureScriptingInitialized();

    auto document = std::make_unique<Document>();
    document->id = nextDocumentId++;
    document->path = path;

    FlipbookIO::Load(path, document->asset, &document->loadError);

    // Open on a direction that has something to show.
    for (int side = 0; side < SIDE_COUNT; ++side) {
        if (!SideHasTexture(document->asset, side)) continue;
        document->previewSide = side;
        break;
    }

    documents.push_back(std::move(document));
}

void FlipbookEditor::Draw() {
    for (const std::unique_ptr<Document>& document : documents) DrawDocumentWindow(*document);

    std::erase_if(documents, [](const std::unique_ptr<Document>& document) { return !document->open; });
}

void FlipbookEditor::OnFileMoved(const fs::path& oldAbsolutePath, const fs::path& newAbsolutePath) {
    const fs::path oldPath = oldAbsolutePath.lexically_normal();

    for (const std::unique_ptr<Document>& document : documents)
        if (document->path == oldPath) document->path = newAbsolutePath.lexically_normal();
}

void FlipbookEditor::RenameReference(const std::string& oldReference, const std::string& newReference) {
    for (const std::unique_ptr<Document>& document : documents)
        for (FlipbookFrame& frame : document->asset.frames) {
            for (std::string& texture : frame.textures)
                if (texture == oldReference) texture = newReference;
            if (frame.name != oldReference) continue;
            for (std::string* shown : {&document->editingFrame, &document->renamingFrame})
                if (*shown == oldReference) *shown = newReference;
            frame.name = newReference;
        }
}

std::string FlipbookEditor::ReferenceOf(const Document& document) {
    return AssetBrowser::ToAssetReference(document.path, AssetKind::Flipbook);
}

void FlipbookEditor::DrawDocumentWindow(Document& document) {
    ImGui::SetNextWindowSize(ImVec2(480.0f, 720.0f), ImGuiCond_FirstUseEver);

    if (document.focusRequested) {
        ImGui::SetNextWindowFocus();
        document.focusRequested = false;
    }

    // The part after ### is the window's identity, so the title can change
    // (unsaved marker, rename) without ImGui treating it as a new window.
    const std::string title = Get("flipbook_editor.title") + ": " + document.path.filename().string() +
                              (document.dirty ? "*" : "") + "###FlipbookEditor" + std::to_string(document.id);

    bool windowOpen = true;

    if (ImGui::Begin(title.c_str(), &windowOpen)) {
        if (!document.loadError.empty()) {
            ImGui::TextColored(FLIPBOOK_ERROR_COLOR, "%s", Get("flipbook_editor.load_failed").c_str());
            ImGui::TextWrapped("%s", document.loadError.c_str());

            if (ImGui::Button(Get("common.close").c_str())) document.open = false;
        }
        else {
            // Toolbar: Save (highlighted while there's something to save),
            // the file's reference, and the unsaved marker on the right.
            if (document.dirty) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
            }

            const bool savePressed = IconButton("save", ICON_FA_FLOPPY_DISK, "S", Get("common.save") + " (Ctrl+S)",
                                                ImVec2(ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight()));

            if (document.dirty) ImGui::PopStyleColor(2);
            if (savePressed) Save(document);

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", ReferenceOf(document).c_str());

            if (document.dirty) {
                const std::string unsaved = Get("flipbook_editor.unsaved");

                ImGui::SameLine();
                const float gap = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(unsaved.c_str()).x;
                if (gap > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + gap);
                ImGui::TextColored(FLIPBOOK_UNSAVED_COLOR, "%s", unsaved.c_str());
            }

            if (!document.saveError.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, FLIPBOOK_ERROR_COLOR);
                ImGui::TextWrapped("%s", document.saveError.c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Separator();
            ImGui::Spacing();

            DrawPreview(document);
            DrawSettings(document);
            DrawFrameList(document);

            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && CtrlSPressed()) Save(document);
        }
    }

    ImGui::End();

    if (!windowOpen) {
        if (document.dirty && document.loadError.empty()) document.closePromptRequested = true;
        else document.open = false;
    }

    if (document.open && document.loadError.empty()) DrawFrameEditorWindow(document);

    DrawClosePrompt(document);
}

void FlipbookEditor::DrawSettings(Document& document) {
    if (!ImGui::CollapsingHeader(Get("flipbook_editor.settings").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;

    FlipbookAsset& asset = document.asset;

    if (BeginPropertyTable("##flipbook_settings")) {
        PropertyRow(Get("flipbook_editor.fps"));
        float fps = asset.fps;
        if (ImGui::DragFloat("##fps", &fps, 0.1f, 0.0f, 0.0f, "%.2f")) {
            asset.fps = std::max(fps, 0.1f);
            document.dirty = true;
        }
        ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.flipbook_editor.fps").c_str());

        const std::string onceText = Get("flipbook_editor.loop_mode.once");
        const std::string loopText = Get("flipbook_editor.loop_mode.loop");
        const std::string pingPongText = Get("flipbook_editor.loop_mode.ping_pong");
        const char* loopModes[] = {onceText.c_str(), loopText.c_str(), pingPongText.c_str()};

        PropertyRow(Get("flipbook_editor.loop_mode"));
        int loopMode = static_cast<int>(asset.loopMode);
        if (SearchCombo::Combo("##loop_mode", &loopMode, loopModes, 3)) {
            asset.loopMode = static_cast<FlipbookLoopMode>(loopMode);
            document.dirty = true;
        }
        ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.flipbook_editor.loop_mode").c_str());

        PropertyRow(Get("flipbook_editor.play_on_start"));
        if (ImGui::Checkbox("##play_on_start", &asset.playOnStart)) document.dirty = true;
        ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.flipbook_editor.play_on_start").c_str());

        float totalLength = 0.0f;
        for (int i = 0; i < static_cast<int>(asset.frames.size()); ++i) totalLength += asset.FrameDuration(i);

        PropertyRow(Get("flipbook_editor.total_length"));
        ImGui::TextDisabled("%s", FormatSeconds(totalLength).c_str());
        ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.flipbook_editor.total_length").c_str());

        ImGui::EndTable();
    }

    ImGui::Spacing();
}

void FlipbookEditor::DrawPreview(Document& document) {
    const FlipbookAsset& asset = document.asset;
    const int frameCount = static_cast<int>(asset.frames.size());

    if (frameCount == 0) {
        document.previewPlaying = false;
        ImGui::TextDisabled("%s", Get("flipbook_editor.no_frames").c_str());
        ImGui::Spacing();
        return;
    }

    document.previewFrame = std::clamp(document.previewFrame, 0, frameCount - 1);

    // Advanced here rather than in a separate update, since this only has
    // to run while the window is visible.
    if (document.previewPlaying) {
        document.previewTime += ImGui::GetIO().DeltaTime;

        for (int steps = 0; document.previewTime >= asset.FrameDuration(document.previewFrame); ++steps) {
            if (steps >= MAX_PREVIEW_STEPS_PER_FRAME) {
                document.previewTime = 0.0f;
                break;
            }

            document.previewTime -= asset.FrameDuration(document.previewFrame);

            if (!asset.StepFrame(document.previewFrame, document.previewDirection)) {
                document.previewPlaying = false;
                document.previewTime = 0.0f;
                break;
            }
        }
    }

    FlipbookFrame& frame = document.asset.frames[document.previewFrame];
    const ImGuiStyle& style = ImGui::GetStyle();

    // Direction: a button per side, dimmed when no frame has a texture for
    // it, between arrows that turn to the next one. Changing it doesn't stop
    // playback.
    {
        const ImVec2 arrowSize(ImGui::GetFrameHeight(), ImGui::GetFrameHeight());
        constexpr float GAP = 2.0f;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(Get("flipbook_editor.direction").c_str());
        ImGui::SameLine();

        if (IconButton("turn_left", ICON_FA_CHEVRON_LEFT, "<", Get("flipbook_editor.turn_left"), arrowSize))
            document.previewSide = (document.previewSide + SIDE_COUNT - 1) % SIDE_COUNT;

        const float left = ImGui::GetItemRectMax().x + GAP;
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x - arrowSize.x - GAP;
        const float width = std::clamp((right - left - GAP * (SIDE_COUNT - 1)) / SIDE_COUNT, 24.0f, 48.0f);

        for (int side = 0; side < SIDE_COUNT; ++side) {
            ImGui::SameLine(0.0f, GAP);

            const bool shown = side == document.previewSide;
            const bool filled = SideHasTexture(asset, side);
            if (shown) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (!filled) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, style.FramePadding.y));

            const bool pressed = ImGui::Button(SIDE_NAMES[side], ImVec2(width, 0.0f));

            ImGui::PopStyleVar();
            if (!filled) ImGui::PopStyleColor();
            if (shown) ImGui::PopStyleColor();

            ImGuiDrawFunctions::Tooltip(Get(filled ? "editor.tooltip.flipbook_editor.direction"
                                                   : "editor.tooltip.flipbook_editor.direction_empty").c_str());
            if (pressed) document.previewSide = side;
        }

        ImGui::SameLine(0.0f, GAP);
        if (IconButton("turn_right", ICON_FA_CHEVRON_RIGHT, ">", Get("flipbook_editor.turn_right"), arrowSize))
            document.previewSide = (document.previewSide + 1) % SIDE_COUNT;
    }

    // The stage: the shown frame large on the left, its 8 sides on the
    // right (same widget as the Edit window), so a texture can be dropped
    // straight onto the side it belongs to. Stacked when the window is narrow.
    // DrawDirectionalTextureSlots: 3 columns of 52 px plus the table's cell padding.
    const float SLOT_GRID_WIDTH = 3.0f * (52.0f + style.CellPadding.x * 2.0f);
    const float available = ImGui::GetContentRegionAvail().x;
    const bool sideBySide = available >= PREVIEW_MIN_SIZE + style.ItemSpacing.x * 2.0f + SLOT_GRID_WIDTH;
    const float previewSize = sideBySide
                                  ? std::clamp(available - SLOT_GRID_WIDTH - style.ItemSpacing.x * 2.0f, PREVIEW_MIN_SIZE, PREVIEW_MAX_SIZE)
                                  : std::clamp(available, PREVIEW_MIN_SIZE, PREVIEW_MAX_SIZE);

    const ImVec2 previewMin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(previewSize, previewSize));
    DrawPicture(ImGui::GetWindowDrawList(), frame.textures[document.previewSide], previewMin, previewSize);

    if (sideBySide) ImGui::SameLine(0.0f, style.ItemSpacing.x * 2.0f);

    ImGui::BeginGroup();
    const std::array<std::string, 8> texturesBefore = frame.textures;
    ImGuiDrawFunctions::DrawDirectionalTextureSlots(frame.textures, SIDECOUNT_45);
    if (frame.textures != texturesBefore) document.dirty = true;
    ImGui::EndGroup();

    ImGui::Spacing();

    // Transport: first, previous, play/stop, next, last, then a scrubber.
    // Stepping or scrubbing pauses playback where it is.
    const ImVec2 buttonSize(ImGui::GetFrameHeight() * 1.3f, ImGui::GetFrameHeight());
    int shownFrame = document.previewFrame;
    bool jumped = false;

    if (IconButton("first", ICON_FA_BACKWARD_FAST, "|<", Get("flipbook_editor.first_frame"), buttonSize)) {
        shownFrame = 0;
        jumped = true;
    }

    ImGui::SameLine(0.0f, 2.0f);
    if (IconButton("previous", ICON_FA_BACKWARD_STEP, "<", Get("flipbook_editor.previous_frame"), buttonSize)) {
        shownFrame = (shownFrame - 1 + frameCount) % frameCount;
        jumped = true;
    }

    ImGui::SameLine(0.0f, 2.0f);
    if (document.previewPlaying) {
        if (IconButton("stop", ICON_FA_STOP, "[]", Get("flipbook_editor.stop"), buttonSize)) {
            document.previewPlaying = false;
            document.previewFrame = 0;
            document.previewDirection = 1;
            document.previewTime = 0.0f;
            shownFrame = 0;
        }
    }
    else if (IconButton("play", ICON_FA_PLAY, ">", Get("flipbook_editor.play"), buttonSize)) {
        // A finished Once animation plays again from the start, same as in game.
        if (asset.loopMode == FlipbookLoopMode::Once && document.previewFrame >= frameCount - 1) {
            document.previewFrame = 0;
            document.previewDirection = 1;
            shownFrame = 0;
        }

        document.previewTime = 0.0f;
        document.previewPlaying = true;
    }

    ImGui::SameLine(0.0f, 2.0f);
    if (IconButton("next", ICON_FA_FORWARD_STEP, ">", Get("flipbook_editor.next_frame"), buttonSize)) {
        shownFrame = (shownFrame + 1) % frameCount;
        jumped = true;
    }

    ImGui::SameLine(0.0f, 2.0f);
    if (IconButton("last", ICON_FA_FORWARD_FAST, ">|", Get("flipbook_editor.last_frame"), buttonSize)) {
        shownFrame = frameCount - 1;
        jumped = true;
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    int scrubFrame = shownFrame + 1;
    const std::string scrubFormat = Get("flipbook_editor.frame") + " %d / " + std::to_string(frameCount);
    if (ImGui::SliderInt("##scrub", &scrubFrame, 1, frameCount, scrubFormat.c_str(), ImGuiSliderFlags_AlwaysClamp)) {
        shownFrame = scrubFrame - 1;
        jumped = true;
    }

    if (jumped) {
        document.previewPlaying = false;
        document.previewFrame = std::clamp(shownFrame, 0, frameCount - 1);
        document.previewDirection = 1;
        document.previewTime = 0.0f;
    }

    // The shown frame's name, how long it stays and its event.
    const FlipbookFrame& shown = document.asset.frames[document.previewFrame];
    ImGui::TextUnformatted(shown.name.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", FormatSeconds(asset.FrameDuration(document.previewFrame)).c_str());

    if (const std::string eventText = FrameEventText(shown); !eventText.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(FlipbookIO::IsValidEventFunction(shown.eventFunction) ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)
                                                                                  : FLIPBOOK_ERROR_COLOR,
                           "%s", eventText.c_str());
    }

    ImGui::Spacing();
}

void FlipbookEditor::DrawFrameList(Document& document) {
    std::vector<FlipbookFrame>& frames = document.asset.frames;

    const std::string header = Get("flipbook_editor.frames") + " (" + std::to_string(frames.size()) + ")###FlipbookFrames";
    if (!ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;

    FrameAction action;
    const ImGuiStyle& style = ImGui::GetStyle();

    if (ImGui::Button(("+ " + Get("flipbook_editor.add_frame")).c_str())) action = {FrameAction::Kind::Add};

    if (frames.empty()) ImGui::TextDisabled("%s", Get("flipbook_editor.no_frames").c_str());

    const float rowHeight = ROW_THUMB_SIZE + 6.0f;
    const float editButtonWidth = ImGui::GetFrameHeight() * 1.3f;
    const std::string editTooltip = Get("common.edit");

    for (int i = 0; i < static_cast<int>(frames.size()); ++i) {
        FlipbookFrame& frame = frames[i];

        ImGui::PushID(i);

        const ImVec2 rowMin = ImGui::GetCursorScreenPos();
        const float rowWidth = ImGui::GetContentRegionAvail().x;
        const bool renaming = document.renamingFrame == frame.name;

        // The row is one selectable: click shows the frame in the preview
        // (and pauses), drag reorders, double-click renames, right-click
        // opens the menu. The thumbnail and text are drawn over it.
        const bool selected = document.previewFrame == i;
        if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap,
                              ImVec2(0.0f, rowHeight))) {
            document.previewFrame = i;
            document.previewPlaying = false;
            document.previewDirection = 1;
            document.previewTime = 0.0f;
        }

        if (!renaming) {
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                document.renamingFrame = frame.name;
                document.renameBuffer = frame.name;
                document.renameError.clear();
            }

            ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.flipbook_editor.frame_row").c_str());
        }

        if (ImGui::BeginDragDropSource()) {
            const FlipbookFramePayload payload{document.id, i};
            ImGui::SetDragDropPayload(FLIPBOOK_FRAME_PAYLOAD, &payload, sizeof(payload));
            ImGui::TextUnformatted(frame.name.c_str());
            ImGui::EndDragDropSource();
        }

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(FLIPBOOK_FRAME_PAYLOAD)) {
                const auto* dropped = static_cast<const FlipbookFramePayload*>(payload->Data);
                if (dropped->documentId == document.id) action = {FrameAction::Kind::Move, dropped->index, i};
            }

            ImGui::EndDragDropTarget();
        }

        if (ImGui::BeginPopupContextItem("##frame_menu")) {
            if (ImGui::MenuItem(Get("flipbook_editor.rename").c_str())) {
                document.renamingFrame = frame.name;
                document.renameBuffer = frame.name;
                document.renameError.clear();
            }

            if (ImGui::MenuItem(Get("common.edit").c_str())) document.editingFrame = frame.name;
            if (ImGui::MenuItem(Get("flipbook_editor.duplicate").c_str())) action = {FrameAction::Kind::Duplicate, i};
            if (ImGui::MenuItem(Get("flipbook_editor.insert_before").c_str())) action = {FrameAction::Kind::InsertBefore, i};
            if (ImGui::MenuItem(Get("flipbook_editor.insert_after").c_str())) action = {FrameAction::Kind::InsertAfter, i};

            ImGui::Separator();

            if (ImGui::MenuItem(Get("common.delete").c_str())) action = {FrameAction::Kind::Delete, i};

            ImGui::EndPopup();
        }

        // Row contents: number, thumbnail, name over duration and event,
        // Edit button on the right.
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float lineHeight = ImGui::GetTextLineHeight();

        const std::string number = std::to_string(i + 1);
        const float numberWidth = ImGui::CalcTextSize("000").x;
        const ImVec2 numberSize = ImGui::CalcTextSize(number.c_str());
        drawList->AddText(ImVec2(rowMin.x + numberWidth - numberSize.x, rowMin.y + (rowHeight - lineHeight) * 0.5f),
                          ImGui::GetColorU32(ImGuiCol_TextDisabled), number.c_str());

        const ImVec2 thumbMin(rowMin.x + numberWidth + style.ItemSpacing.x, rowMin.y + (rowHeight - ROW_THUMB_SIZE) * 0.5f);
        DrawPicture(drawList, FrameDisplayTexture(frame, document.previewSide), thumbMin, ROW_THUMB_SIZE);

        const float textX = thumbMin.x + ROW_THUMB_SIZE + style.ItemSpacing.x;
        const float textRight = rowMin.x + rowWidth - editButtonWidth - style.ItemSpacing.x;
        const float textTop = rowMin.y + (rowHeight - lineHeight * 2.0f) * 0.5f;

        if (renaming) {
            ImGui::SetCursorScreenPos(ImVec2(textX, rowMin.y + (rowHeight - ImGui::GetFrameHeight()) * 0.5f));

            if (ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();

            ImGui::SetNextItemWidth(std::max(textRight - textX, 80.0f));
            const bool entered = ImGui::InputText("##rename", &document.renameBuffer,
                                                  ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);

            // Enter or clicking away keeps the name; Escape cancels.
            if (entered || ImGui::IsItemDeactivatedAfterEdit()) CommitRename(document);
            else if (ImGui::IsItemDeactivated()) {
                document.renamingFrame.clear();
                document.renameError.clear();
            }
        }
        else {
            drawList->PushClipRect(ImVec2(textX, rowMin.y), ImVec2(textRight, rowMin.y + rowHeight), true);

            drawList->AddText(ImVec2(textX, textTop), ImGui::GetColorU32(ImGuiCol_Text), frame.name.c_str());

            // Second line: the frame's own duration (or the fps one, dimmer)
            // and what it calls, red when the event function's name isn't valid.
            const std::string seconds = FormatSeconds(document.asset.FrameDuration(i));
            const ImU32 secondsColor = frame.duration > 0.0f ? ImGui::GetColorU32(ImGuiCol_Text, 0.75f)
                                                             : ImGui::GetColorU32(ImGuiCol_TextDisabled);
            drawList->AddText(ImVec2(textX, textTop + lineHeight), secondsColor, seconds.c_str());

            if (const std::string event = FrameEventText(frame); !event.empty()) {
                const ImU32 eventColor = FlipbookIO::IsValidEventFunction(frame.eventFunction)
                                             ? ImGui::GetColorU32(ImGuiCol_TextDisabled)
                                             : ImGui::GetColorU32(FLIPBOOK_ERROR_COLOR);
                drawList->AddText(ImVec2(textX + ImGui::CalcTextSize(seconds.c_str()).x + style.ItemSpacing.x * 2.0f,
                                         textTop + lineHeight),
                                  eventColor, event.c_str());
            }

            drawList->PopClipRect();
        }

        ImGui::SetCursorScreenPos(ImVec2(rowMin.x + rowWidth - editButtonWidth, rowMin.y + (rowHeight - ImGui::GetFrameHeight()) * 0.5f));
        if (IconButton("edit", ICON_FA_PEN_TO_SQUARE, "...", editTooltip, ImVec2(editButtonWidth, 0.0f)))
            document.editingFrame = frame.name;

        // Back under the row, so the next one starts below it.
        ImGui::SetCursorScreenPos(rowMin);
        ImGui::Dummy(ImVec2(rowWidth, rowHeight));

        if (renaming && !document.renameError.empty()) ImGui::TextColored(FLIPBOOK_ERROR_COLOR, "%s", document.renameError.c_str());

        ImGui::PopID();
    }

    ApplyFrameAction(document, action);
}

void FlipbookEditor::ApplyFrameAction(Document& document, const FrameAction& action) {
    std::vector<FlipbookFrame>& frames = document.asset.frames;
    const int frameCount = static_cast<int>(frames.size());

    const auto newFrame = [&] {
        FlipbookFrame frame;
        frame.name = document.asset.MakeUniqueFrameName();
        return frame;
    };

    switch (action.kind) {
        case FrameAction::Kind::None:
            return;

        case FrameAction::Kind::Add:
            frames.push_back(newFrame());
            break;

        case FrameAction::Kind::Duplicate: {
            if (action.index < 0 || action.index >= frameCount) return;

            FlipbookFrame copy = frames[action.index];
            copy.name = document.asset.MakeUniqueFrameName();
            frames.insert(frames.begin() + action.index + 1, std::move(copy));
            break;
        }

        case FrameAction::Kind::InsertBefore:
            if (action.index < 0 || action.index >= frameCount) return;
            frames.insert(frames.begin() + action.index, newFrame());
            break;

        case FrameAction::Kind::InsertAfter:
            if (action.index < 0 || action.index >= frameCount) return;
            frames.insert(frames.begin() + action.index + 1, newFrame());
            break;

        case FrameAction::Kind::Delete:
            if (action.index < 0 || action.index >= frameCount) return;
            if (document.editingFrame == frames[action.index].name) document.editingFrame.clear();
            if (document.renamingFrame == frames[action.index].name) document.renamingFrame.clear();
            frames.erase(frames.begin() + action.index);
            break;

        case FrameAction::Kind::Move: {
            if (action.index < 0 || action.index >= frameCount) return;
            if (action.target < 0 || action.target >= frameCount || action.target == action.index) return;

            FlipbookFrame moved = std::move(frames[action.index]);
            frames.erase(frames.begin() + action.index);
            frames.insert(frames.begin() + action.target, std::move(moved));
            break;
        }
    }

    document.dirty = true;
}

void FlipbookEditor::CommitRename(Document& document) {
    const int index = document.asset.FindFrame(document.renamingFrame);

    if (index == -1) {
        document.renamingFrame.clear();
        return;
    }

    const std::string& newName = document.renameBuffer;

    if (newName.empty()) {
        document.renameError = Get("flipbook_editor.name_empty");
        return;
    }

    if (newName != document.renamingFrame && document.asset.FindFrame(newName) != -1) {
        document.renameError = Get("flipbook_editor.name_taken");
        return;
    }

    if (newName != document.renamingFrame) {
        if (document.editingFrame == document.renamingFrame) document.editingFrame = newName;

        document.asset.frames[index].name = newName;
        document.dirty = true;
    }

    document.renamingFrame.clear();
    document.renameError.clear();
}

void FlipbookEditor::DrawFrameEditorWindow(Document& document) {
    if (document.editingFrame.empty()) return;

    const int index = document.asset.FindFrame(document.editingFrame);

    if (index == -1) {
        document.editingFrame.clear();
        return;
    }

    FlipbookFrame& frame = document.asset.frames[index];

    ImGui::SetNextWindowSize(ImVec2(340.0f, 560.0f), ImGuiCond_FirstUseEver);

    const std::string title = Get("flipbook_editor.frame") + ": " + frame.name + " (" + document.path.filename().string() +
                              ")###FlipbookFrame" + std::to_string(document.id);

    bool windowOpen = true;

    if (ImGui::Begin(title.c_str(), &windowOpen)) {
        // Header: thumbnail, name and position in the flipbook.
        constexpr float HEADER_THUMB_SIZE = 48.0f;
        const ImVec2 thumbMin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(HEADER_THUMB_SIZE, HEADER_THUMB_SIZE));
        DrawPicture(ImGui::GetWindowDrawList(), FrameDisplayTexture(frame, document.previewSide), thumbMin, HEADER_THUMB_SIZE);

        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::Dummy(ImVec2(0.0f, (HEADER_THUMB_SIZE - ImGui::GetTextLineHeightWithSpacing() * 2.0f) * 0.5f));
        ImGui::TextUnformatted(frame.name.c_str());
        ImGui::TextDisabled("%s %d / %d", Get("flipbook_editor.frame").c_str(), index + 1,
                            static_cast<int>(document.asset.frames.size()));
        ImGui::EndGroup();

        ImGui::Spacing();

        if (BeginPropertyTable("##frame_fields")) {
            PropertyRow(Get("flipbook_editor.duration"));
            float duration = frame.duration;
            if (ImGui::DragFloat("##duration", &duration, 0.005f, 0.0f, 0.0f, "%.3f")) {
                frame.duration = std::max(duration, 0.0f);
                document.dirty = true;
            }
            ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.flipbook_editor.duration").c_str());

            PropertyRow(Get("flipbook_editor.event"));
            if (ImGui::InputText("##event", &frame.eventFunction)) document.dirty = true;
            ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.flipbook_editor.event").c_str());

            ImGui::EndTable();
        }

        if (std::string reason; !FlipbookIO::IsValidEventFunction(frame.eventFunction, &reason)) {
            ImGui::PushStyleColor(ImGuiCol_Text, FLIPBOOK_ERROR_COLOR);
            ImGui::TextWrapped("%s", reason.c_str());
            ImGui::PopStyleColor();
        }

        ImGui::Spacing();
        ImGui::SeparatorText(Get("flipbook_editor.calls").c_str());
        if (ImGuiDrawFunctions::DrawFlipbookFrameCalls(frame.calls, ReferenceOf(document))) document.dirty = true;

        ImGui::Spacing();
        ImGui::SeparatorText(Get("flipbook_editor.textures").c_str());

        // Always all 8 slots: a flipbook takes its side count from whichever
        // sprite plays it, so it can't know which ones will be used.
        const std::array<std::string, 8> texturesBefore = frame.textures;
        ImGuiDrawFunctions::DrawDirectionalTextureSlots(frame.textures, SIDECOUNT_45);
        if (frame.textures != texturesBefore) document.dirty = true;

        ImGui::Spacing();

        if (ImGui::Button(Get("flipbook_editor.clear_textures").c_str())) {
            frame.textures.fill("");
            document.dirty = true;
        }

        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && CtrlSPressed()) Save(document);
    }

    ImGui::End();

    if (!windowOpen) document.editingFrame.clear();
}

void FlipbookEditor::DrawClosePrompt(Document& document) {
    const std::string popupId = Get("flipbook_editor.close_title") + "##FlipbookClose" + std::to_string(document.id);

    if (document.closePromptRequested) {
        ImGui::OpenPopup(popupId.c_str());
        document.closePromptRequested = false;
    }

    if (!ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    ImGui::TextUnformatted(Get("flipbook_editor.close_prompt").c_str());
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

bool FlipbookEditor::Save(Document& document) {
    for (const FlipbookFrame& frame : document.asset.frames) {
        if (FlipbookIO::IsValidEventFunction(frame.eventFunction)) continue;

        document.saveError = Get("flipbook_editor.invalid_events");
        return false;
    }

    if (std::string error; !FlipbookIO::Save(document.path, document.asset, &error)) {
        document.saveError = error;
        return false;
    }

    document.saveError.clear();
    document.dirty = false;

    // Anything already using this file (the Flipbook inspector) reads the new version.
    FlipbookLibrary::Invalidate(ReferenceOf(document));

    return true;
}
