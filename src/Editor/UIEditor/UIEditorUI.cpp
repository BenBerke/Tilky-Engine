//
// Created by berke on 5/16/2026.
//
#include "imgui.h"
#include "imgui_internal.h"
// ASSUMPTION: this is the standard Dear ImGui "misc/cpp/imgui_stdlib.h" add-on,
// which supplies `ImGui::InputText`/`InputTextMultiline` overloads that bind
// directly to a std::string. The task description asserts the project
// "already" has such an integration - adjust the path/name below if yours
// lives somewhere else.
#include "misc/cpp/imgui_stdlib.h"

#include "src/Editor/EditorInternal.hpp"
#include "src/Editor/HierarchyRows.hpp"
#include "Headers/UISystem.hpp"
#include "Headers/Editor/Widgets/SearchCombo.hpp"
#include "Headers/Editor/Widgets/CommandPalette.hpp"
#include "Headers/Project/DefaultAssets.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Objects/Entity.hpp"
#include "Headers/Objects/EntityTransfer.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Renderer/IRenderer.hpp"
// ASSUMPTION: wherever ComponentUIText / ComponentUISprite / ComponentUITransform
// actually live in your project (e.g. Components.hpp). Adjust this path -
// it wasn't part of the files provided as reference.
#include "Headers/Objects/Components.hpp"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

/// This script is responsible for drawing the ImGUI of the UI Editor.
namespace {
    using namespace Localisation;
    using namespace MapEditorInternal;

    void HoverTooltip(const char* text) {
        if (text == nullptr || text[0] == '\0') return;

        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    ImGuiDrawFunctions::EntityInspectorState uiEntityInspectorState;
    InspectorEditTracker uiInspectorEdit;

    // ---------------------------------------------------------------------
    // The UI panel's toolbar
    // ---------------------------------------------------------------------

    // Puts the next item, `width` wide, on the same line if it still fits:
    // the toolbar wraps in a narrow panel.
    void ToolbarSameLine(const float width) {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float rowRight = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - style.WindowPadding.x;
        if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= rowRight) ImGui::SameLine();
    }

    float ButtonWidth(const std::string& label) {
        return ImGui::CalcTextSize(label.c_str(), nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    }

    ImVec2 toolbarPopupPos{};

    // A button with a Font Awesome glyph (`fallback` without the icon font).
    bool IconButton(const char* id, const char* icon, const char* fallback, const std::string& tooltip) {
        const float size = ImGui::GetFrameHeight();

        ImGui::PushID(id);
        if (editorIconFont != nullptr) ImGui::PushFont(editorIconFont, 0.0f);
        const bool pressed = ImGui::Button(editorIconFont != nullptr ? icon : fallback, ImVec2(size, size));
        if (editorIconFont != nullptr) ImGui::PopFont();
        ImGui::PopID();

        HoverTooltip(tooltip.c_str());
        return pressed;
    }

    // Opens `popup` under the toolbar button drawn last when it was `pressed`.
    void OpenToolbarPopup(const bool pressed, const char* popup) {
        if (!pressed) return;

        toolbarPopupPos = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 2.0f);
        ImGui::OpenPopup(popup);
    }

    bool BeginToolbarPopup(const char* popup) {
        ImGui::SetNextWindowPos(toolbarPopupPos, ImGuiCond_Appearing);
        return ImGui::BeginPopup(popup);
    }

    struct PreviewPreset {
        int width, height;
        const char* ratio;
    };

    constexpr PreviewPreset PREVIEW_PRESETS[] = {
        {1280, 720, "16:9"}, {1920, 1080, "16:9"}, {2560, 1440, "16:9"}, {3840, 2160, "16:9"},
        {1280, 800, "16:10"}, {1920, 1200, "16:10"},
        {2560, 1080, "21:9"}, {3440, 1440, "21:9"},
        {800, 600, "4:3"}, {1024, 768, "4:3"}, {1600, 1200, "4:3"},
    };

    // The game screen the canvas stands for.
    void DrawPreviewSizePicker() {
        const int width = static_cast<int>(uiPreviewSize.x);
        const int height = static_cast<int>(uiPreviewSize.y);
        const std::string shown = std::to_string(width) + " x " + std::to_string(height);

        OpenToolbarPopup(ImGui::Button((shown + "###UIPreviewSize").c_str()), "##UIPreviewSizePopup");
        HoverTooltip(Get("editor.ui.preview.tooltip").c_str());

        if (!BeginToolbarPopup("##UIPreviewSizePopup")) return;

        std::string_view lastRatio;
        for (const PreviewPreset& preset : PREVIEW_PRESETS) {
            if (lastRatio != preset.ratio) {
                ImGui::SeparatorText(preset.ratio);
                lastRatio = preset.ratio;
            }

            const std::string label = std::to_string(preset.width) + " x " + std::to_string(preset.height);
            if (ImGui::MenuItem(label.c_str(), nullptr, preset.width == width && preset.height == height))
                SetUIPreviewSize(preset.width, preset.height);
        }

        ImGui::SeparatorText(Get("editor.ui.preview.custom").c_str());

        // Applied when the typing ends, not at every digit.
        static int custom[2] = {};
        if (ImGui::IsWindowAppearing()) {
            custom[0] = width;
            custom[1] = height;
        }
        ImGui::SetNextItemWidth(160.0f);
        ImGui::InputInt2("##UICustomPreviewSize", custom);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            SetUIPreviewSize(custom[0], custom[1]);
            custom[0] = static_cast<int>(uiPreviewSize.x);
            custom[1] = static_cast<int>(uiPreviewSize.y);
        }

        ImGui::EndPopup();
    }

    void DrawCanvasViewMenu() {
        OpenToolbarPopup(ImGui::Button((Get("editor.ui.view") + "###UIView").c_str()), "##UIViewPopup");
        if (!BeginToolbarPopup("##UIViewPopup")) return;

        ImGui::Checkbox(Get("editor.ui.canvas.grid").c_str(), &showUIGrid);
        ImGui::BeginDisabled(!showUIGrid);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
        if (ImGui::InputInt(Get("editor.ui.canvas.grid_size").c_str(), &uiGridStep, 8, 32))
            uiGridStep = std::clamp(uiGridStep, MIN_UI_GRID_STEP, MAX_UI_GRID_STEP);
        ImGui::EndDisabled();
        ImGui::Checkbox(Get("editor.ui.canvas.center_lines").c_str(), &showUICenterLines);
        ImGui::Checkbox(Get("editor.ui.canvas.safe_area").c_str(), &showUISafeArea);

        ImGui::Separator();

        ImGui::Checkbox(Get("editor.ui.canvas.snap").c_str(), &uiSnapEnabled);
        HoverTooltip(FormatKeyBinds(Get("editor.ui.canvas.tooltip_snap")).c_str());

        ImGui::BeginDisabled(!uiSnapEnabled);
        ImGui::Checkbox(Get("editor.ui.canvas.snap_elements").c_str(), &uiSnapToElements);
        ImGui::EndDisabled();
        HoverTooltip(Get("editor.ui.canvas.tooltip_snap_elements").c_str());

        ImGui::Separator();

        if (ImGui::TreeNode(Get("editor.ui.canvas.controls").c_str())) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
            ImGuiDrawFunctions::SmallMetaText("%s", FormatKeyBinds(Get("editor.ui.canvas.controls_text")).c_str());
            ImGui::PopTextWrapPos();
            ImGui::TreePop();
        }

        ImGui::EndPopup();
    }

    // Align/distribute for the selection, and what it aligns to.
    void DrawArrangeMenu() {
        ImGui::BeginDisabled(selectedUIEntities.empty());
        OpenToolbarPopup(ImGui::Button((Get("editor.ui.arrange") + "###UIArrange").c_str()), "##UIArrangePopup");
        ImGui::EndDisabled();

        if (!BeginToolbarPopup("##UIArrangePopup")) return;

        if (selectedUIEntities.size() > 1)
            ImGuiDrawFunctions::SmallMetaText(Get("editor.ui.arrange.selected_count").c_str(), static_cast<int>(selectedUIEntities.size()));
        else ImGuiDrawFunctions::SmallMetaText("%s", Get("editor.ui.arrange.to_screen").c_str());

        // Buttons, not menu items, so it stays open: aligning usually takes two.
        const ImVec2 size(std::max(90.0f, ImGui::GetFontSize() * 5.5f), 0.0f);
        const auto alignButton = [&size](const char* labelKey, const UIAlignment alignment) {
            if (ImGui::Button(Get(labelKey).c_str(), size)) AlignSelectedUIEntities(alignment);
        };

        alignButton("editor.ui.arrange.left", UI_ALIGN_LEFT);
        ImGui::SameLine();
        alignButton("editor.ui.arrange.center_x", UI_ALIGN_CENTER_X);
        ImGui::SameLine();
        alignButton("editor.ui.arrange.right", UI_ALIGN_RIGHT);

        alignButton("editor.ui.arrange.top", UI_ALIGN_TOP);
        ImGui::SameLine();
        alignButton("editor.ui.arrange.center_y", UI_ALIGN_CENTER_Y);
        ImGui::SameLine();
        alignButton("editor.ui.arrange.bottom", UI_ALIGN_BOTTOM);

        ImGui::BeginDisabled(selectedUIEntities.size() < 3);
        if (ImGui::Button(Get("editor.ui.arrange.distribute_x").c_str())) DistributeSelectedUIEntities(true);
        HoverTooltip(Get("editor.ui.arrange.tooltip_distribute").c_str());
        ImGui::SameLine();
        if (ImGui::Button(Get("editor.ui.arrange.distribute_y").c_str())) DistributeSelectedUIEntities(false);
        HoverTooltip(Get("editor.ui.arrange.tooltip_distribute").c_str());
        ImGui::EndDisabled();

        if (ImGui::Button(Get("editor.ui.arrange.to_front").c_str())) MoveSelectedUIEntitiesInDrawOrder(true);
        HoverTooltip(Get("editor.ui.arrange.tooltip_draw_order").c_str());
        ImGui::SameLine();
        if (ImGui::Button(Get("editor.ui.arrange.to_back").c_str())) MoveSelectedUIEntitiesInDrawOrder(false);
        HoverTooltip(Get("editor.ui.arrange.tooltip_draw_order").c_str());

        if (ImGui::Button(Get("editor.hierarchy.group").c_str())) GroupSelectedUIEntities();
        HoverTooltip(FormatKeyBinds(Get("editor.ui.arrange.tooltip_group")).c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(!CanUngroupUIEntities());
        if (ImGui::Button(Get("editor.hierarchy.ungroup").c_str())) UngroupSelectedUIEntities();
        HoverTooltip(Get("editor.ui.arrange.tooltip_ungroup").c_str());
        ImGui::EndDisabled();

        ImGui::EndPopup();
    }

    // ---------------------------------------------------------------------
    // Creating UI entities
    // ---------------------------------------------------------------------

    // The `position` that puts the pivot of an element with `transform`'s
    // anchors on `canvasPoint`: position is measured from the anchor point
    // (see UISystem::ResolveTransform), and the pivot sits on anchor point + position.
    Vector2 PositionAtCanvasPoint(const ComponentUITransform& transform, const Vector2 canvasPoint) {
        const float width = uiPreviewSize.x;
        const float height = uiPreviewSize.y;
        const Vector2 anchorPoint = {
            (transform.anchorMin.x + transform.anchorMax.x) * 0.5f * width,
            (transform.anchorMin.y + transform.anchorMax.y) * 0.5f * height
        };
        const float scale = UISystem::PositionScale(height);
        return {(canvasPoint.x - anchorPoint.x) / scale, (canvasPoint.y - anchorPoint.y) / scale};
    }

    enum class NewUIElement { Image, Text, Button, Toggle, Empty };

    // A new UI entity centred on `canvasPoint`, with what its kind needs to
    // show up at once, selected. One undo step. `texture` and `size` are for
    // an Image made from a dropped texture. With a `parent` it goes in the
    // middle of that instead.
    void CreateUIEntityAt(const NewUIElement kind, const Vector2 canvasPoint, const std::string& texture = {},
                          const std::optional<Vector2> size = std::nullopt, const ID parent = INVALID_ID) {
        Level& level = LevelManager::CurrentLevel();

        EntitiesSnapshot before = CaptureEntitiesSnapshot();
        const ID id = level.CreateEntity(true);

        Vector2 newSize = {100.0f, 100.0f};

        if (Entity* entity = level.GetEntity(id)) {
            const auto addText = [entity](const std::string& shown) {
                if (ComponentUIText* text = entity->AddComponent<ComponentUIText>()) {
                    DefaultAssets::ApplyTo(*text);
                    text->text = shown;
                }
            };
            // A label in the middle of a button or toggle.
            const auto addLabel = [&](const std::string& shown) {
                addText(shown);
                if (ComponentUIText* text = entity->GetComponent<ComponentUIText>()) {
                    text->alignX = UITextAlignX::CENTER;
                    text->alignY = UITextAlignY::MIDDLE;
                }
            };

            switch (kind) {
                case NewUIElement::Image:
                    entity->name = texture.empty() ? "Image" : std::filesystem::path(texture).stem().string();
                    if (ComponentUISprite* sprite = entity->AddComponent<ComponentUISprite>()) sprite->texture = texture;
                    break;
                case NewUIElement::Text:
                    entity->name = "Text";
                    newSize = {200.0f, 80.0f};
                    addText("Text");
                    break;
                case NewUIElement::Button:
                    entity->name = "Button";
                    newSize = {200.0f, 80.0f};
                    // Dark enough for the white label to be read on. The
                    // button's state colours multiply it.
                    if (ComponentUISprite* sprite = entity->AddComponent<ComponentUISprite>()) sprite->color = {0.20f, 0.38f, 0.62f, 1.0f};
                    if (ComponentUIButton* button = entity->AddComponent<ComponentUIButton>()) DefaultAssets::ApplyTo(*button);
                    addLabel("Button");
                    break;
                case NewUIElement::Toggle:
                    entity->name = "Toggle";
                    newSize = {200.0f, 80.0f};
                    // Grey while off, blue while on: the toggle's colours
                    // multiply the white image's.
                    entity->AddComponent<ComponentUISprite>();
                    if (ComponentUIToggle* toggle = entity->AddComponent<ComponentUIToggle>()) {
                        DefaultAssets::ApplyTo(*toggle);
                        const auto tint = [](UIToggleLooks& looks, const Vector3& color) {
                            for (Vector4* each : {&looks.normalColor, &looks.hoverColor, &looks.pressedColor, &looks.disabledColor})
                                *each = {each->x * color.x, each->y * color.y, each->z * color.z, each->w};
                        };
                        tint(toggle->off, {0.30f, 0.31f, 0.34f});
                        tint(toggle->on, {0.20f, 0.45f, 0.75f});
                    }
                    addLabel("Toggle");
                    break;
                case NewUIElement::Empty:
                    entity->name = "UI Entity";
                    break;
            }
        }

        if (ComponentUITransform* transform = level.ui_transforms.Get(id)) {
            transform->scale = size.value_or(newSize);
            transform->position = PositionAtCanvasPoint(*transform, canvasPoint);

            if (parent != INVALID_ID && level.SetEntityParent(id, parent, false))
                UISystem::PlaceCenterAt(*transform, UISystem::ParentRectOf(level, id), UISystem::CenterOf(*level.ui_transforms.Get(parent)),
                                        UISystem::PositionScale(uiPreviewSize.y));
        }

        PushEntitiesUndo(std::move(before), "editor.history.ui_add");
        SelectUIEntity(id);
    }

    // An Image of the texture's own size, made smaller to fit the screen.
    void CreateUIImageFromTexture(const std::string& texture, const Vector2 canvasPoint) {
        std::optional<Vector2> size;

        if (const EditorTextureCache::Texture* loaded = GetEditorTexture(texture); loaded != nullptr && loaded->width > 0 && loaded->height > 0) {
            const float width = static_cast<float>(loaded->width);
            const float height = static_cast<float>(loaded->height);
            const float scale = UISystem::PositionScale(uiPreviewSize.y);
            const float fit = std::min({1.0f, uiPreviewSize.x / (width * scale), uiPreviewSize.y / (height * scale)});
            size = Vector2{width * fit, height * fit};
        }

        CreateUIEntityAt(NewUIElement::Image, canvasPoint, texture, size);
    }

    // The kinds, in the + Add menu and the canvas's right-click menu.
    // With a `parent`, picking one makes a child of it.
    void DrawCreateMenuItems(const Vector2 canvasPoint, const ID parent = INVALID_ID) {
        struct Kind {
            const char* labelKey;
            const char* tooltipKey;
            NewUIElement element;
        };
        constexpr Kind kinds[] = {
            {"editor.ui.create.image", "editor.ui.create.tooltip.image", NewUIElement::Image},
            {"editor.ui.create.text", "editor.ui.create.tooltip.text", NewUIElement::Text},
            {"editor.ui.create.button", "editor.ui.create.tooltip.button", NewUIElement::Button},
            {"editor.ui.create.toggle", "editor.ui.create.tooltip.toggle", NewUIElement::Toggle},
            {"editor.ui.create.empty", "editor.ui.create.tooltip.empty", NewUIElement::Empty},
        };

        for (const Kind& kind : kinds) {
            if (ImGui::MenuItem(Get(kind.labelKey).c_str())) CreateUIEntityAt(kind.element, canvasPoint, {}, std::nullopt, parent);
            HoverTooltip(Get(kind.tooltipKey).c_str());
        }
    }

    // The middle of what the panel shows, kept on the game screen.
    Vector2 NewElementPoint() {
        return {std::clamp(uiCanvasPan.x, 0.0f, uiPreviewSize.x), std::clamp(uiCanvasPan.y, 0.0f, uiPreviewSize.y)};
    }

    void DrawAddMenu() {
        OpenToolbarPopup(ImGui::Button((Get("editor.ui.create") + "###UIAdd").c_str()), "##UIAddPopup");
        HoverTooltip(Get("editor.ui.create.tooltip").c_str());

        if (BeginToolbarPopup("##UIAddPopup")) {
            DrawCreateMenuItems(NewElementPoint());
            ImGui::EndPopup();
        }
    }

    // Right click on the canvas: create here, and for the element clicked
    // (now selected) duplicate/delete. Opened from HandleUIEditorInput().
    void DrawUICanvasContextMenu() {
        static Vector2 menuCanvasPoint{};
        static bool menuOnElement = false;

        if (ConsumeUICanvasContextMenuRequest(&menuCanvasPoint, &menuOnElement))
            ImGui::OpenPopup("##UICanvasContextMenu");

        if (!ImGui::BeginPopup("##UICanvasContextMenu")) return;

        ImGui::SeparatorText(Get("editor.ui.context.create").c_str());
        DrawCreateMenuItems(menuCanvasPoint);

        if (menuOnElement && !selectedUIEntities.empty()) {
            ImGui::Separator();
            if (ImGui::MenuItem(Get("editor.hierarchy.cut").c_str(), ComboName(COMBO_UI_CUT).c_str())) CutSelectedUIEntities();
            if (ImGui::MenuItem(Get("editor.hierarchy.copy").c_str(), ComboName(COMBO_UI_COPY).c_str())) CopySelectedUIEntities();
        }
        else ImGui::Separator();

        // Ctrl+V puts it where it was; here it's wanted at the click.
        if (ImGui::MenuItem(Get("editor.ui.context.paste_here").c_str(), nullptr, false, CanPasteUIEntities())) PasteUIEntities(menuCanvasPoint);

        if (menuOnElement && !selectedUIEntities.empty()) {
            if (ImGui::MenuItem(Get("editor.ui.context.duplicate").c_str(), ComboName(COMBO_UI_DUPLICATE).c_str()))
                DuplicateSelectedUIEntities();

            ImGui::Separator();
            if (ImGui::MenuItem(Get("editor.hierarchy.group").c_str(), ComboName(COMBO_UI_GROUP).c_str())) GroupSelectedUIEntities();
            if (CanUngroupUIEntities() && ImGui::MenuItem(Get("editor.hierarchy.ungroup").c_str())) UngroupSelectedUIEntities();
            if (ImGui::MenuItem(Get("editor.ui.arrange.to_front").c_str())) MoveSelectedUIEntitiesInDrawOrder(true);
            if (ImGui::MenuItem(Get("editor.ui.arrange.to_back").c_str())) MoveSelectedUIEntitiesInDrawOrder(false);

            ImGui::Separator();
            if (ImGui::MenuItem(Get("editor.ui.context.frame").c_str(), KeyBindName(KEYBIND_UI_FOCUS_SELECTION).c_str()))
                FrameUISelection();
            if (ImGui::MenuItem(Get("editor.ui.context.delete").c_str(), KeyBindName(KEYBIND_UI_DELETE).c_str()))
                DeleteSelectedUIEntities();
        }

        ImGui::EndPopup();
    }

    void PlaceUIPrefab(const std::string& reference, const Vector2 canvasPoint) {
        Level& level = LevelManager::CurrentLevel();

        const Level* prefab = Prefab::Get(reference);
        if (prefab == nullptr) return;

        if (!prefab->ui_transforms.Has(Prefab::RootOf(*prefab).id)) {
            ImGuiDrawFunctions::ShowNotification(Get("editor.ui.world_prefab").c_str(), true);
            return;
        }

        EntitiesSnapshot before = CaptureEntitiesSnapshot();
        const ID id = Prefab::Instantiate(level, reference);
        if (id == INVALID_ID) return;
        PushEntitiesUndo(std::move(before), "editor.history.ui_place_prefab");

        if (ComponentUITransform* transform = level.ui_transforms.Get(id))
            transform->position = PositionAtCanvasPoint(*transform, canvasPoint);

        SelectUIEntity(id);
        MarkUnsavedChanges();
    }

    // ---------------------------------------------------------------------
    // UI layouts: what the editor edits, new layouts, Paste UI
    // ---------------------------------------------------------------------

    // New layouts go here, under Assets.
    constexpr const char* NEW_UI_LAYOUT_FOLDER = "UI Layouts";

    constexpr float LAYOUT_PICKER_WIDTH = 170.0f;

    char newLayoutName[64] = "";
    std::string newLayoutError;

    // Paste UI waits for the next frame: the panel that asks for it is drawn
    // while the layout is the current level.
    std::uint64_t pendingLayoutPaste = 0;
    // So does switching to another layout (0 = the level's own UI).
    std::optional<std::uint64_t> pendingEditedLayout;

    std::string LayoutLabel(const std::uint64_t id) {
        const UILayouts::Info* info = UILayouts::Find(id);
        return info != nullptr ? info->name : Get("editor.ui.layout.missing");
    }

    bool LevelUsesLayout(const Level& level, const std::uint64_t id) {
        return std::ranges::find(level.worldSettings.uiLayouts, id) != level.worldSettings.uiLayouts.end();
    }

    // The layout's UI copied into the level's own UI, where it is in the
    // layout: new entities, not linked to the layout. One undo step.
    void PasteLayoutIntoLevelUI(const std::uint64_t layoutID) {
        const Level* layout = UILayouts::Get(layoutID);
        if (layout == nullptr || layout->entities.empty()) return;

        Level& level = EditorLevel();
        LevelManager::ScopedCurrentLevel levelScope(level);

        EntitiesSnapshot before = CaptureEntitiesSnapshot();
        const EntityTransfer::Bundle bundle = EntityTransfer::Copy(*layout, EntityTransfer::AllEntityIDs(*layout));
        const EntityTransfer::IdMap map = EntityTransfer::InsertAsNew(level, bundle);
        PushEntitiesUndo(std::move(before), "editor.history.ui_paste_layout", static_cast<int>(bundle.entities.size()));

        SetUIEditedLayout(0);

        for (const Entity& source : bundle.entities) selectedUIEntities.push_back(map.entities.at(source.id));
        selectedUIEntityID = selectedUIEntities.empty() ? INVALID_ID : selectedUIEntities.front();

        MarkUnsavedChanges();
        ImGuiDrawFunctions::ShowNotification(Get("editor.ui.layout.pasted").c_str());
    }

    // It becomes the file name.
    bool ValidLayoutName(const std::string& name) {
        return !name.empty() && name.find_first_of("\\/:*?\"<>|") == std::string::npos && name.front() != '.' &&
               name.back() != '.';
    }

    void DrawNewLayoutPopup() {
        if (!ImGui::BeginPopup("##NewUILayout")) return;

        ImGui::TextUnformatted(Get("editor.ui.layout.new_title").c_str());
        ImGui::TextDisabled("%s", (std::string(NEW_UI_LAYOUT_FOLDER) + "/").c_str());

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(240.0f);
        const bool entered = ImGui::InputTextWithHint("##NewLayoutName", Get("editor.ui.layout.name_hint").c_str(), newLayoutName,
                                                      sizeof(newLayoutName), ImGuiInputTextFlags_EnterReturnsTrue);

        if (!newLayoutError.empty()) ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", newLayoutError.c_str());

        if (ImGui::Button(Get("editor.ui.layout.create").c_str()) || entered) {
            std::string name = newLayoutName;
            while (!name.empty() && name.front() == ' ') name.erase(name.begin());
            while (!name.empty() && name.back() == ' ') name.pop_back();

            const std::filesystem::path path = ProjectManager::GetAssetsPath() / NEW_UI_LAYOUT_FOLDER /
                                               (name + std::string(UILayouts::kExtension));
            std::error_code ec;

            if (!ValidLayoutName(name)) newLayoutError = Get("editor.ui.layout.error_name");
            else if (std::filesystem::exists(path, ec) || UILayouts::FindByName(name) != nullptr)
                newLayoutError = Get("editor.ui.layout.error_exists");
            else {
                std::uint64_t id = 0;
                std::string error;

                if (UILayouts::Create(path, &id, &error)) {
                    pendingEditedLayout = id;
                    assetBrowser.Refresh();
                    ImGui::CloseCurrentPopup();
                }
                else newLayoutError = error;
            }
        }

        ImGui::SameLine();
        if (ImGui::Button(Get("common.cancel").c_str())) ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }

    // What the canvas edits - the level's own UI or one of the project's UI
    // layouts - and a menu with what can be done with it.
    void DrawUILayoutControls() {
        Level& level = EditorLevel();

        const std::uint64_t edited = uiEditedLayout;
        std::string preview = edited == 0 ? Get("editor.ui.layout.level_ui") : LayoutLabel(edited);
        if (edited != 0 && UILayouts::IsDirty(edited)) preview += "  *";

        ImGui::SetNextItemWidth(LAYOUT_PICKER_WIDTH);
        if (SearchCombo::Begin("##UIEditedLayout", preview.c_str())) {
            if (SearchCombo::Item(Get("editor.ui.layout.level_ui").c_str(), edited == 0)) pendingEditedLayout = 0;

            const std::vector<UILayouts::Info>& layouts = UILayouts::List();
            if (!layouts.empty()) SearchCombo::Separator();

            for (const UILayouts::Info& info : layouts) {
                ImGui::PushID(static_cast<int>(info.id & 0x7FFFFFFF));

                std::string label = info.name;
                if (LevelUsesLayout(level, info.id)) label += "  " + Get("editor.ui.layout.used_marker");
                if (SearchCombo::Item(label.c_str(), info.id == edited)) pendingEditedLayout = info.id;

                ImGui::PopID();
            }

            SearchCombo::End();
        }
        HoverTooltip(Get("editor.tooltip.ui.layout.editing").c_str());

        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        OpenToolbarPopup(IconButton("UILayoutMenuButton", ICON_FA_ELLIPSIS_VERTICAL, ":", Get("editor.tooltip.ui.layout.menu")), "##UILayoutMenu");

        // Opened outside the menu, whose popup closes with the click.
        bool newLayoutRequested = false;

        if (BeginToolbarPopup("##UILayoutMenu")) {
            if (ImGui::MenuItem(Get("editor.ui.layout.new").c_str())) newLayoutRequested = true;
            HoverTooltip(Get("editor.tooltip.ui.layout.new").c_str());

            if (edited != 0) {
                ImGui::Separator();

                bool used = LevelUsesLayout(level, edited);
                if (ImGui::MenuItem(Get("editor.ui.layout.use_in_level").c_str(), nullptr, &used)) {
                    std::vector<std::uint64_t>& list = level.worldSettings.uiLayouts;
                    if (used) list.push_back(edited);
                    else std::erase(list, edited);

                    LevelManager::ScopedCurrentLevel levelScope(level);
                    MarkUnsavedChanges();
                }
                HoverTooltip(Get("editor.tooltip.ui.layout.use_in_level").c_str());

                if (ImGui::MenuItem(Get("editor.ui.layout.save").c_str())) {
                    if (std::string error; UILayouts::Save(edited, &error))
                        ImGuiDrawFunctions::ShowNotification(Get("editor.ui.layout.saved").c_str());
                    else ImGuiDrawFunctions::ShowNotification((Get("editor.ui.layout.save_failed") + " " + error).c_str(), true);
                }
                HoverTooltip(Get("editor.tooltip.ui.layout.save").c_str());

                if (ImGui::MenuItem(Get("editor.ui.layout.paste").c_str())) pendingLayoutPaste = edited;
                HoverTooltip(Get("editor.tooltip.ui.layout.paste").c_str());

                ImGui::Separator();
                ImGui::TextDisabled("%s", Get("editor.ui.layout.links_hint").c_str());
            }

            ImGui::EndPopup();
        }

        if (newLayoutRequested) {
            newLayoutName[0] = '\0';
            newLayoutError.clear();
            ImGui::OpenPopup("##NewUILayout");
        }
        DrawNewLayoutPopup();
    }

    // A strip along the top of the panel, as many rows as the panel's width
    // needs.
    void DrawUIToolbar() {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 4.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
        const bool open = ImGui::BeginChild("##UIToolbar", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                                            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        if (open) {
            const float iconWidth = ImGui::GetFrameHeight();
            const float innerSpacing = ImGui::GetStyle().ItemInnerSpacing.x;

            DrawAddMenu();

            ToolbarSameLine(LAYOUT_PICKER_WIDTH + innerSpacing + iconWidth);
            DrawUILayoutControls();

            ToolbarSameLine(ButtonWidth("0000 x 0000"));
            DrawPreviewSizePicker();

            // One group, so it wraps whole.
            const std::string zoom = std::to_string(static_cast<int>(uiCanvasZoom * 100.0f + 0.5f)) + "%";
            const std::string fitLabel = Get("editor.ui.canvas.fit");
            const float zoomWidth = ButtonWidth("000%");
            ToolbarSameLine(iconWidth * 2.0f + zoomWidth + ButtonWidth(fitLabel) + innerSpacing * 3.0f);

            ImGui::BeginGroup();
            if (ImGui::Button("-##UIZoomOut", ImVec2(iconWidth, 0.0f))) ZoomUICanvas(1.0f / 1.15f);
            ImGui::SameLine(0.0f, innerSpacing);
            if (ImGui::Button((zoom + "###UIZoomReset").c_str(), ImVec2(zoomWidth, 0.0f))) ZoomUICanvas(1.0f / uiCanvasZoom);
            HoverTooltip(Get("editor.ui.canvas.tooltip_actual_size").c_str());
            ImGui::SameLine(0.0f, innerSpacing);
            if (ImGui::Button("+##UIZoomIn", ImVec2(iconWidth, 0.0f))) ZoomUICanvas(1.15f);
            ImGui::SameLine(0.0f, innerSpacing);

            const bool fitted = uiCanvasFit;
            if (fitted) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button(fitLabel.c_str())) uiCanvasFit = true;
            if (fitted) ImGui::PopStyleColor();
            HoverTooltip(Get("editor.ui.canvas.tooltip_fit").c_str());
            ImGui::EndGroup();

            ToolbarSameLine(ButtonWidth(Get("editor.ui.view")));
            DrawCanvasViewMenu();

            ToolbarSameLine(ButtonWidth(Get("editor.ui.arrange")));
            DrawArrangeMenu();

            ToolbarSameLine(iconWidth);
            if (IconButton("UIMaximize", uiPanelMaximized ? ICON_FA_COMPRESS : ICON_FA_EXPAND, "[]",
                           FormatKeyBinds(Get(uiPanelMaximized ? "editor.ui.tooltip.restore" : "editor.ui.tooltip.maximize"))))
                uiPanelMaximized = !uiPanelMaximized;
        }

        ImGui::EndChild();
    }

    // The canvas, which Editor::Update drew into the renderer's UI target,
    // and what can be dropped on it.
    void DrawUICanvas() {
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const ImVec2 size = {std::max(std::floor(available.x), 1.0f), std::max(std::floor(available.y), 1.0f)};

        // At the size it was drawn at (last frame's), so a resize never
        // stretches it. Nothing yet on the frame the tab comes to the front.
        if (uiPanelShown && canvasRenderer != nullptr) {
            if (const IRenderer::PanelImage image = canvasRenderer->GetPanelImage(IRenderer::PanelTarget::UI); image.texture != ImTextureID{})
                ImGui::GetWindowDrawList()->AddImage(image.texture, min, ImVec2(min.x + uiPanelSize.x, min.y + uiPanelSize.y), image.uv0, image.uv1);
        }

        uiPanelOrigin = {min.x, min.y};
        uiPanelSize = {size.x, size.y};

        // Takes every button, so clicks reach the canvas instead of dragging
        // the window around.
        ImGui::InvisibleButton("##UICanvas", size,
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        uiMouseFree = ImGui::IsItemHovered() || ImGui::IsItemActive();

        if (ImGui::BeginDragDropTarget()) {
            const Vector2 point = ScreenToUICanvas(UIMousePosition());

            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Prefab)))
                PlaceUIPrefab(AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Prefab), point);

            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetBrowser::DragDropPayloadTypeFor(AssetKind::Texture)))
                CreateUIImageFromTexture(AssetBrowser::ToAssetReference(static_cast<const char*>(payload->Data), AssetKind::Texture), point);

            ImGui::EndDragDropTarget();
        }
    }
}

namespace MapEditorInternal {
    using namespace Localisation;

    std::uint64_t uiEditedLayout = 0;

    Level& EditorLevel() {
        return LevelManager::loadedLevels[LevelManager::currentLevelIndex];
    }

    Level* UIEditedLayout() {
        if (uiEditedLayout == 0) return nullptr;

        Level* layout = UILayouts::Get(uiEditedLayout);
        if (layout == nullptr) SetUIEditedLayout(0);
        return layout;
    }

    void SetUIEditedLayout(const std::uint64_t layoutID) {
        if (layoutID == uiEditedLayout) return;

        uiEditedLayout = layoutID;

        // The selection's IDs are the other level's.
        selectedUIEntityID = INVALID_ID;
        selectedUIEntities.clear();
        hoveredUIEntityID = INVALID_ID;
        uiInspectorEdit = {};
    }

    void OpenUILayoutInEditor(const std::uint64_t layoutID) {
        SetUIEditedLayout(layoutID);
        ShowUIPanel();
    }

    UIEditedLevelScope::UIEditedLevelScope() {
        if (Level* layout = UIEditedLayout()) scope.emplace(*layout);
    }

    void HandleUIEditorShortcuts(const bool keyboardBlockedByImgui) {
        if (keyboardBlockedByImgui) return;

        if (GetComboDown(COMBO_COMMAND_PALETTE)) CommandPalette::Open();
        if (GetKeyBindDown(KEYBIND_UI_MAXIMIZE)) uiPanelMaximized = !uiPanelMaximized;

        // The same keys as the Map's.
        if (GetKeyBindDown(KEYBIND_TOGGLE_UI_EDITOR)) FocusEditorPanel(EditorPanel::Map);
        else if (GetKeyBindDown(KEYBIND_SAVE_AND_PLAY)) SaveAndPlay();
    }

    // uiCanvasPan is the canvas-space point at the centre of the panel,
    // exactly like cameraPos is for WorldToScreen/ScreenToWorld.
    Vector2 UICanvasToScreen(const Vector2& canvasPos) {
        return {
            (canvasPos.x - uiCanvasPan.x) * uiCanvasZoom + uiPanelSize.x * 0.5f,
            (canvasPos.y - uiCanvasPan.y) * uiCanvasZoom + uiPanelSize.y * 0.5f
        };
    }

    Vector2 ScreenToUICanvas(const Vector2& screenPos) {
        return {
            (screenPos.x - uiPanelSize.x * 0.5f) / uiCanvasZoom + uiCanvasPan.x,
            (screenPos.y - uiPanelSize.y * 0.5f) / uiCanvasZoom + uiCanvasPan.y
        };
    }

    void ForgetLevelUISelection() {
        if (uiEditedLayout != 0) return; // a layout's entities stay what they are

        SelectUIEntity(INVALID_ID);
        hoveredUIEntityID = INVALID_ID;
        uiInspectorEdit = {};
    }

    void DrawUISelectionInspector(const std::string& windowTitle) {
        UIEditedLevelScope editedScope;
        Level& level = LevelManager::CurrentLevel();

        Entity* entity = level.GetEntity(selectedUIEntityID);
        if (entity == nullptr) {
            SelectUIEntity(INVALID_ID);
            return;
        }

        uiEntityInspectorState.windowTitle = windowTitle;
        uiEntityInspectorState.closeButton = false;
        uiEntityInspectorState.allowDeleteKey = false;

        BeginInspectorEdit(level, uiInspectorEdit, entity->id);

        // Like the Map's, Delete takes the whole selection.
        constexpr bool draggable = true;
        if (ImGuiDrawFunctions::DrawEntityEditor(*entity, uiEntityInspectorState, nullptr, draggable)) DeleteSelectedUIEntities();
        else {
            RecordInspectorEdit(level, uiInspectorEdit);
            RunPrefabActionWithUndo();
        }
    }

    void DrawUIHierarchySection(const std::function<bool(const std::string&)>& matches, const bool filtering) {
        UIEditedLevelScope editedScope;
        Level& level = LevelManager::CurrentLevel();

        int count = 0;
        for (Entity& entity : level.entities) if (entity.HasComponent<ComponentUITransform>()) ++count;

        // Which UI the rows are from: the one open in the UI panel.
        const std::string title = Get("editor.hierarchy.ui_entities") + ": " +
                                  (uiEditedLayout == 0 ? Get("editor.ui.layout.level_ui") : LayoutLabel(uiEditedLayout));

        OpenRenamedHierarchyList(HierarchyList::UIEntities);
        const bool open = ImGui::CollapsingHeader((title + "###HierarchyUIEntities").c_str(), ImGuiTreeNodeFlags_DefaultOpen);

        // Dropped on the title: nobody's child.
        std::optional<HierarchyDrop> drop;
        const auto applyDrop = [&] {
            if (drop.has_value())
                MoveHierarchyObjects(level, HierarchyList::UIEntities, DraggedHierarchyObjects(level, HierarchyList::UIEntities, drop->dragged), drop->place);
        };
        if (const auto dropped = HierarchyDropTarget(HierarchyList::UIEntities, [&level](const ID id) {
                return level.ui_transforms.Has(id) &&
                       CanSetHierarchyParent(level, HierarchyList::UIEntities, DraggedHierarchyObjects(level, HierarchyList::UIEntities, id), INVALID_ID);
            }))
            drop = {*dropped, {}};

        DrawCountBadge(count);
        if (!open) {
            applyDrop();
            return;
        }

        ImGui::Indent();

        if (count == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            ImGui::TextWrapped("%s", Get("editor.ui.hierarchy.empty").c_str());
            ImGui::PopStyleColor();
        }

        ID entityPendingDelete = INVALID_ID;

        HierarchyAction pendingAction = HierarchyAction::None;
        ID pendingActionEntity = INVALID_ID;

        if (HierarchySelectionChanged(HierarchyList::UIEntities, selectedUIEntityID))
            UnfoldHierarchyParents(HierarchyList::UIEntities, level.entities, selectedUIEntityID);

        const std::vector<HierarchyRow> rows = BuildHierarchyRows(HierarchyList::UIEntities, level.entities, filtering, [&](const Entity& entity) {
            return level.ui_transforms.Has(entity.id);
        });
        const bool anyParent = std::ranges::any_of(rows, &HierarchyRow::hasChildren);

        const std::size_t entityCount = level.entities.size();
        for (const HierarchyRow& row : rows) {
            // Create Child, below, grows the list: the rest waits a frame.
            if (level.entities.size() != entityCount) break;
            Entity& entity = level.entities[row.index];

            const std::string label = (entity.name.empty() ? Get("editor.ui.hierarchy.unnamed") : entity.name) +
                                      "  (#" + std::to_string(entity.id) + ")";
            if (!matches(label)) continue;

            ImGui::PushID(static_cast<int>(entity.id));

            const bool hasText = entity.HasComponent<ComponentUIText>();
            const bool hasSprite = entity.HasComponent<ComponentUISprite>();

            const float rowLeft = ImGui::GetCursorScreenPos().x;
            IndentHierarchyRow(row.depth);
            DrawHierarchyFoldArrow(HierarchyList::UIEntities, entity.id, row.hasChildren, anyParent);
            DrawHierarchyTypeIcon(
                hasText && hasSprite ? ICON_FA_LAYER_GROUP : hasText ? ICON_FA_FONT : hasSprite ? ICON_FA_IMAGE : ICON_FA_SQUARE,
                hasText && hasSprite ? "[T+S]" : hasText ? "[T]" : hasSprite ? "[S]" : "[UI]",
                ImVec4(0.95f, 0.80f, 1.00f, 1.00f)
            );
            ImGui::SameLine(0.0f, 6.0f);

            if (DrawHierarchyRename(level, HierarchyList::UIEntities, entity.id)) {
                ImGui::PopID();
                continue;
            }

            const bool selected = IsUIEntitySelected(entity.id);

            // Dimmed while it, or a parent, is disabled.
            const bool dimmed = !level.IsEntityActive(entity);
            if (dimmed) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            const bool clicked = ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick);
            if (dimmed) ImGui::PopStyleColor();

            if (clicked) {
                std::vector<ID> range;
                if (GetKeyBind(KEYBIND_RANGE_SELECT) && !filtering) range = HierarchyRange(rows, level.entities, selectedUIEntityID, entity.id);

                if (!range.empty()) {
                    selectedUIEntities = std::move(range);
                    selectedUIEntityID = entity.id;
                }
                else if (GetKeyBind(KEYBIND_MULTI_SELECT) || GetKeyBind(KEYBIND_UI_ADD_TO_SELECTION)) ToggleUIEntitySelection(entity.id);
                else SelectUIEntity(entity.id);

                // Delete, Ctrl+D and the like are about what was just clicked.
                if (uiPanelShown) keyboardPanel = EditorPanel::UI;

                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    ShowUIPanel();
                    FrameUISelection();
                }
            }
            ScrollToRevealedHierarchyRow(HierarchyList::UIEntities, entity.id);
            HoverTooltip(FormatKeyBinds(Get("editor.ui.hierarchy.tooltip_entity")).c_str());

            HierarchyRowDragSource(HierarchyDragPayload(HierarchyList::UIEntities), entity.id, label, true);
            if (const auto dropped = HierarchyRowDropTarget(HierarchyList::UIEntities, rows, &row - rows.data(), rowLeft, !filtering, [&level](const ID id, const ID parent) {
                    return level.ui_transforms.Has(id) &&
                           CanHaveHierarchyParent(level, HierarchyList::UIEntities, DraggedHierarchyObjects(level, HierarchyList::UIEntities, id), parent);
                }))
                drop = dropped;

            // On a selected row it's about the whole selection.
            if (ImGui::BeginPopupContextItem()) {
                const std::vector<ID> targets = selected ? selectedUIEntities : std::vector<ID>{entity.id};
                const HierarchyAction action = DrawHierarchyEntityMenu(level, HierarchyList::UIEntities, entity, targets, [&entity] {
                    if (!ImGui::BeginMenu(Get("editor.hierarchy.create_child").c_str())) return;
                    DrawCreateMenuItems({}, entity.id);
                    ImGui::EndMenu();
                });
                if (action != HierarchyAction::None) {
                    pendingAction = action;
                    pendingActionEntity = entity.id;
                }
                ImGui::EndPopup();
            }

            ImGui::PopID();
        }

        ImGui::Unindent();

        if (pendingAction != HierarchyAction::None) {
            const bool onSelection = IsUIEntitySelected(pendingActionEntity);
            const std::vector<ID> targets = onSelection ? selectedUIEntities : std::vector<ID>{pendingActionEntity};

            if (pendingAction == HierarchyAction::ToggleEnabled) ToggleEntitiesEnabled(level, targets, pendingActionEntity);
            else if (pendingAction == HierarchyAction::Unparent)
                MoveHierarchyObjects(level, HierarchyList::UIEntities, level.TopmostEntities(targets), {});
            else if (pendingAction == HierarchyAction::Delete && !onSelection) entityPendingDelete = pendingActionEntity;
            else if (pendingAction == HierarchyAction::Paste) PasteUIEntities();
            else {
                // The rest is the canvas's, for its selection.
                if (!onSelection) SelectUIEntity(pendingActionEntity);

                switch (pendingAction) {
                    case HierarchyAction::Copy: CopySelectedUIEntities(); break;
                    case HierarchyAction::Cut: CutSelectedUIEntities(); break;
                    case HierarchyAction::Duplicate: DuplicateSelectedUIEntities(); break;
                    case HierarchyAction::Group: GroupSelectedUIEntities(); break;
                    case HierarchyAction::Ungroup: UngroupSelectedUIEntities(); break;
                    case HierarchyAction::Delete: DeleteSelectedUIEntities(); break;
                    default: break;
                }
            }
        }

        applyDrop();

        if (entityPendingDelete != INVALID_ID) {
            PushEntitiesUndo(CaptureEntitiesSnapshot(), "editor.history.ui_delete");
            if (IsUIEntitySelected(entityPendingDelete)) ToggleUIEntitySelection(entityPendingDelete);
            level.DestroyEntityAndChildren(entityPendingDelete); // children go with their parent
        }
    }

    void DrawUIPanel(const ImGuiID defaultDockID) {
        // Both change what the panel's scope below is for, so they wait for it.
        if (const std::uint64_t paste = std::exchange(pendingLayoutPaste, 0); paste != 0) PasteLayoutIntoLevelUI(paste);
        if (pendingEditedLayout.has_value()) {
            SetUIEditedLayout(*pendingEditedLayout);
            pendingEditedLayout.reset();
        }

        // From here on the edited UI layout (if any) is the current level.
        UIEditedLevelScope editedScope;

        // As the Map panel's: no scrolling (the wheel zooms), and no keyboard
        // navigation, so the arrow keys stay the canvas's.
        constexpr ImGuiWindowFlags panelFlags =
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoNavInputs;

        const auto drawContents = [](const bool shown) {
            if (shown) {
                uiPanelWindowID = ImGui::GetCurrentWindow()->ID;
                DrawUIToolbar();
                DrawUICanvas();
                DrawUICanvasContextMenu();
            }
            else uiMouseFree = false;
            uiPanelShown = shown;
        };

        std::string title = Get("editor.ui.title");
        if (uiEditedLayout != 0) title += " - " + LayoutLabel(uiEditedLayout) + (UILayouts::IsDirty(uiEditedLayout) ? " *" : "");

        // Kept for this frame: the toolbar's button changes it half way.
        const bool maximized = uiPanelMaximized;

        // Drawn while maximized too, empty, so it keeps its place in the dock space.
        ImGui::SetNextWindowDockID(defaultDockID, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(900.0f, 600.0f), ImGuiCond_FirstUseEver);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        const bool open = ImGui::Begin((title + UI_PANEL_WINDOW_NAME).c_str(), &uiPanelVisible, panelFlags | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar();
        if (!maximized) drawContents(open);
        ImGui::End();

        static bool wasMaximized = false;

        if (maximized) {
            const ImGuiViewport* viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(viewport->WorkPos);
            ImGui::SetNextWindowSize(viewport->WorkSize);
            ImGui::SetNextWindowViewport(viewport->ID);
            if (!wasMaximized) ImGui::SetNextWindowFocus(); // above the docked panels

            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            const bool shown = ImGui::Begin("###UIEditorMaximized", nullptr,
                                            panelFlags | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
            ImGui::PopStyleVar(3);
            drawContents(shown);
            ImGui::End();
        }

        wasMaximized = maximized;
    }
}
