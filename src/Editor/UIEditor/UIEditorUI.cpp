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
#include "Headers/Editor/CommandPalette.hpp"
#include "Headers/Project/DefaultAssets.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"
#include "Headers/Editor/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Objects/Entity.hpp"
#include "Headers/Objects/EntityTransfer.hpp"
#include "Headers/Objects/Prefab.hpp"
#include "Headers/Objects/UILayouts.hpp"
#include "Headers/Project/ProjectManager.hpp"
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
#include <unordered_map>
#include <utility>
#include <vector>

/// This script is responsible for drawing the ImGUI of the UI Editor.
namespace {
    using namespace Localisation;
    using namespace MapEditorInternal;

    void Spacing(const int count = 1) {
        for (int i = 0; i < count; ++i) ImGui::Spacing();
    }

    // ---------------------------------------------------------------------
    // Style helpers - for panels OUTSIDE the entity/component editor only
    // (Hierarchy, Canvas View, Actions, Asset Browser). See the file
    // comment above for why the entity/component editor uses
    // ImGuiDrawFunctions:: instead of these.
    // ---------------------------------------------------------------------

    void SectionHeader(const char* label) {
        // A short accent bar in front of the label, in the theme's accent colour.
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float height = ImGui::GetTextLineHeight();

        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(start.x, start.y + 1.0f),
            ImVec2(start.x + 3.0f, start.y + height - 1.0f),
            ImGui::GetColorU32(ImGuiCol_CheckMark),
            1.5f
        );

        ImGui::Indent(10.0f);
        ImGui::TextUnformatted(label);
        ImGui::Unindent(10.0f);
    }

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

    bool FullWidthButton(const char* label) {
        return ImGui::Button(label, ImVec2(ImGui::GetContentRegionAvail().x, 0.0f));
    }

    // Local "dirty" flag, scoped to the UI Editor. MapEditorUI.cpp's own
    // hasUnsavedChanges is anonymous-namespace-local to that file (and it is
    // reference material we must not touch), so there is no shared/global
    // dirty-state symbol this file can reach.
    bool uiHasUnsavedChanges = false;

    // Centres the canvas pan on the actual current screen once, the first
    // time the UI Editor is opened - screenWidth/screenHeight aren't known
    // at static init time. After that, pan is fully user-controlled (drag
    // to pan, "Center" button to reset).
    bool uiCanvasCentered = false;

    // Hierarchy search filter (mirrors hierarchySearchBuf in MapEditorUI.cpp).
    char uiHierarchySearchBuf[64] = "";

    // ---------------------------------------------------------------------
    // UI component identity - the small, fixed set (Transform always
    // present, Text/Sprite optional) that plays the role your
    // TILKY_NORMAL_COMPONENTS X-macro / CMP_* enum plays for the general
    // ECS. Not building an X-macro/generic-dispatch system for 3 fixed
    // types - that would be inventing infrastructure you didn't ask for.
    // ---------------------------------------------------------------------

    // Script and Flipbook are the odd ones out: they aren't UI-only
    // components, so their foldouts show the Map Editor's own component
    // fields (ImGuiDrawFunctions::DrawComponentFields). On a UI entity a
    // Flipbook animates a UI Sprite.
    enum class UIComponentType { Transform, Text, Sprite, Button, Script, Flipbook };

    const char* UIComponentDisplayNameKey(const UIComponentType type) {
        switch (type) {
            case UIComponentType::Transform: return "editor.ui.transform.title";
            case UIComponentType::Text: return "editor.ui.text.title";
            case UIComponentType::Sprite: return "editor.ui.sprite.title";
            case UIComponentType::Button: return "editor.ui.button.title";
            case UIComponentType::Script: return "component.script";
            case UIComponentType::Flipbook: return "component.flipbook";
        }
        return "";
    }

    bool UIEntityHasComponent(Entity& entity, const UIComponentType type) {
        switch (type) {
            case UIComponentType::Transform: return entity.HasComponent<ComponentUITransform>();
            case UIComponentType::Text: return entity.HasComponent<ComponentUIText>();
            case UIComponentType::Sprite: return entity.HasComponent<ComponentUISprite>();
            case UIComponentType::Button: return entity.HasComponent<ComponentUIButton>();
            case UIComponentType::Script: return !entity.GetScripts().empty();
            case UIComponentType::Flipbook: return entity.HasComponent<ComponentFlipbook>();
        }
        return false;
    }

    // Mirrors ImGuiDrawFunctions::EntityInspectorState, plus the
    // add-component combo's own transient state.
    struct UIEntityInspectorState {
        bool addingComponent = false;
        int componentToAdd = 0;

        // Same as ImGuiDrawFunctions::EntityInspectorState's: for the prefab editor.
        std::string windowTitle;
        bool allowDelete = true;
        std::function<void()> drawExtras;
    };

    UIEntityInspectorState uiEntityInspectorState;

    InspectorEditTracker uiInspectorEdit;

    void ResetUIInspectorState() {
        uiEntityInspectorState = {};
    }

    // Detects a selection change (from ANY source - hierarchy click, canvas
    // click in UIEditorInput.cpp, entity creation, deletion) so the
    // component-editor state resets when switching entities, without every
    // call site that can change selectedUIEntityID needing to know about
    // this file's inspector state.
    ID lastKnownSelectedUIEntityID = INVALID_ID;

    // ---------------------------------------------------------------------
    // Anchor / pivot presets
    // ---------------------------------------------------------------------

    enum class UIAnchorPreset {
        TopLeft, TopCenter, TopRight,
        MiddleLeft, Center, MiddleRight,
        BottomLeft, BottomCenter, BottomRight,
        HorizontalStretch, VerticalStretch, FullStretch
    };

    Vector2 UIAnchorPresetMin(const UIAnchorPreset preset) {
        switch (preset) {
            case UIAnchorPreset::TopLeft: return {0.0f, 0.0f};
            case UIAnchorPreset::TopCenter: return {0.5f, 0.0f};
            case UIAnchorPreset::TopRight: return {1.0f, 0.0f};
            case UIAnchorPreset::MiddleLeft: return {0.0f, 0.5f};
            case UIAnchorPreset::Center: return {0.5f, 0.5f};
            case UIAnchorPreset::MiddleRight: return {1.0f, 0.5f};
            case UIAnchorPreset::BottomLeft: return {0.0f, 1.0f};
            case UIAnchorPreset::BottomCenter: return {0.5f, 1.0f};
            case UIAnchorPreset::BottomRight: return {1.0f, 1.0f};
            case UIAnchorPreset::HorizontalStretch: return {0.0f, 0.5f};
            case UIAnchorPreset::VerticalStretch: return {0.5f, 0.0f};
            case UIAnchorPreset::FullStretch: return {0.0f, 0.0f};
        }
        return {0.5f, 0.5f};
    }

    Vector2 UIAnchorPresetMax(const UIAnchorPreset preset) {
        switch (preset) {
            case UIAnchorPreset::TopLeft: return {0.0f, 0.0f};
            case UIAnchorPreset::TopCenter: return {0.5f, 0.0f};
            case UIAnchorPreset::TopRight: return {1.0f, 0.0f};
            case UIAnchorPreset::MiddleLeft: return {0.0f, 0.5f};
            case UIAnchorPreset::Center: return {0.5f, 0.5f};
            case UIAnchorPreset::MiddleRight: return {1.0f, 0.5f};
            case UIAnchorPreset::BottomLeft: return {0.0f, 1.0f};
            case UIAnchorPreset::BottomCenter: return {0.5f, 1.0f};
            case UIAnchorPreset::BottomRight: return {1.0f, 1.0f};
            case UIAnchorPreset::HorizontalStretch: return {1.0f, 0.5f};
            case UIAnchorPreset::VerticalStretch: return {0.5f, 1.0f};
            case UIAnchorPreset::FullStretch: return {1.0f, 1.0f};
        }
        return {0.5f, 0.5f};
    }

    const char* UIAnchorPresetLabelKey(const UIAnchorPreset preset) {
        switch (preset) {
            case UIAnchorPreset::TopLeft: return "editor.ui.anchor.top_left";
            case UIAnchorPreset::TopCenter: return "editor.ui.anchor.top_center";
            case UIAnchorPreset::TopRight: return "editor.ui.anchor.top_right";
            case UIAnchorPreset::MiddleLeft: return "editor.ui.anchor.middle_left";
            case UIAnchorPreset::Center: return "editor.ui.anchor.center";
            case UIAnchorPreset::MiddleRight: return "editor.ui.anchor.middle_right";
            case UIAnchorPreset::BottomLeft: return "editor.ui.anchor.bottom_left";
            case UIAnchorPreset::BottomCenter: return "editor.ui.anchor.bottom_center";
            case UIAnchorPreset::BottomRight: return "editor.ui.anchor.bottom_right";
            case UIAnchorPreset::HorizontalStretch: return "editor.ui.anchor.horizontal_stretch";
            case UIAnchorPreset::VerticalStretch: return "editor.ui.anchor.vertical_stretch";
            case UIAnchorPreset::FullStretch: return "editor.ui.anchor.full_stretch";
        }
        return "editor.ui.anchor.center";
    }

    void ApplyAnchorPreset(ComponentUITransform& transform, const UIAnchorPreset preset) {
        // Every preset above already satisfies min <= max on both axes, so
        // no extra clamping is required here.
        transform.anchorMin = UIAnchorPresetMin(preset);
        transform.anchorMax = UIAnchorPresetMax(preset);
    }

    void DrawAnchorPresetIcon(ImDrawList* drawList, const ImVec2 center, const float size,
                               const Vector2 min, const Vector2 max) {
        const ImVec2 boxMin(center.x - size * 0.5f, center.y - size * 0.5f);
        const ImVec2 boxMax(center.x + size * 0.5f, center.y + size * 0.5f);
        drawList->AddRect(boxMin, boxMax, IM_COL32(130, 130, 138, 255));

        const ImVec2 markMin(boxMin.x + min.x * size, boxMin.y + min.y * size);
        const ImVec2 markMax(boxMin.x + max.x * size, boxMin.y + max.y * size);

        if (min.x == max.x && min.y == max.y) {
            drawList->AddCircleFilled(markMin, 3.0f, IM_COL32(95, 175, 255, 255));
        } else {
            drawList->AddRectFilled(markMin, markMax, IM_COL32(95, 175, 255, 110));
            drawList->AddRect(markMin, markMax, IM_COL32(95, 175, 255, 255));
        }
    }

    bool AnchorPresetIconButton(const UIAnchorPreset preset) {
        constexpr float buttonSize = 34.0f;

        ImGui::PushID(static_cast<int>(preset));
        const bool clicked = ImGui::Button("##UIAnchorPresetBtn", ImVec2(buttonSize, buttonSize));
        const ImVec2 rectMin = ImGui::GetItemRectMin();
        const ImVec2 rectMax = ImGui::GetItemRectMax();

        DrawAnchorPresetIcon(
            ImGui::GetWindowDrawList(),
            ImVec2((rectMin.x + rectMax.x) * 0.5f, (rectMin.y + rectMax.y) * 0.5f),
            buttonSize - 10.0f,
            UIAnchorPresetMin(preset),
            UIAnchorPresetMax(preset)
        );

        // Component-editor context now, so Tooltip (ImGuiDrawFunctions::),
        // not this file's own HoverTooltip.
        ImGuiDrawFunctions::Tooltip(Get(UIAnchorPresetLabelKey(preset)).c_str());
        ImGui::PopID();
        return clicked;
    }

    void DrawAnchorPresetPopup(ComponentUITransform& transform, bool& changed) {
        const std::string label = Get("editor.ui.transform.anchor_presets") + "##AnchorPresetButton";

        if (ImGui::Button(label.c_str())) ImGui::OpenPopup("##UIAnchorPresetPopup");

        if (ImGui::BeginPopup("##UIAnchorPresetPopup")) {
            ImGuiDrawFunctions::SmallMetaText("%s", Get("editor.ui.transform.anchor_presets_hint").c_str());
            Spacing();

            constexpr UIAnchorPreset grid[3][3] = {
                {UIAnchorPreset::TopLeft, UIAnchorPreset::TopCenter, UIAnchorPreset::TopRight},
                {UIAnchorPreset::MiddleLeft, UIAnchorPreset::Center, UIAnchorPreset::MiddleRight},
                {UIAnchorPreset::BottomLeft, UIAnchorPreset::BottomCenter, UIAnchorPreset::BottomRight},
            };

            for (const auto& row : grid) {
                for (int col = 0; col < 3; ++col) {
                    if (col > 0) ImGui::SameLine();
                    if (AnchorPresetIconButton(row[col])) {
                        ApplyAnchorPreset(transform, row[col]);
                        changed = true;
                        ImGui::CloseCurrentPopup();
                    }
                }
            }

            Spacing(2);
            ImGui::Separator();
            Spacing();

            if (AnchorPresetIconButton(UIAnchorPreset::HorizontalStretch)) {
                ApplyAnchorPreset(transform, UIAnchorPreset::HorizontalStretch);
                changed = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (AnchorPresetIconButton(UIAnchorPreset::VerticalStretch)) {
                ApplyAnchorPreset(transform, UIAnchorPreset::VerticalStretch);
                changed = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (AnchorPresetIconButton(UIAnchorPreset::FullStretch)) {
                ApplyAnchorPreset(transform, UIAnchorPreset::FullStretch);
                changed = true;
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    void DrawPivotPresetPopup(ComponentUITransform& transform, bool& changed) {
        const std::string label = Get("editor.ui.transform.pivot_presets") + "##PivotPresetButton";

        if (ImGui::Button(label.c_str())) ImGui::OpenPopup("##UIPivotPresetPopup");

        if (ImGui::BeginPopup("##UIPivotPresetPopup")) {
            // `const`, not `constexpr` - we don't have Vector2's exact
            // definition and don't want to assume it's a literal type.
            const Vector2 grid[3][3] = {
                {{0.0f, 0.0f}, {0.5f, 0.0f}, {1.0f, 0.0f}},
                {{0.0f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}},
                {{0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 1.0f}},
            };

            for (int row = 0; row < 3; ++row) {
                for (int col = 0; col < 3; ++col) {
                    if (col > 0) ImGui::SameLine();
                    ImGui::PushID(row * 3 + col);
                    const bool clicked = ImGui::Button("##UIPivotPresetBtn", ImVec2(28.0f, 28.0f));
                    const ImVec2 rectMin = ImGui::GetItemRectMin();
                    const ImVec2 rectMax = ImGui::GetItemRectMax();
                    DrawAnchorPresetIcon(
                        ImGui::GetWindowDrawList(),
                        ImVec2((rectMin.x + rectMax.x) * 0.5f, (rectMin.y + rectMax.y) * 0.5f),
                        20.0f, grid[row][col], grid[row][col]
                    );
                    ImGui::PopID();

                    if (clicked) {
                        transform.pivot = grid[row][col];
                        changed = true;
                        ImGui::CloseCurrentPopup();
                    }
                }
            }

            ImGui::EndPopup();
        }
    }

    // Small interactive pivot diagram: a square representing the element's
    // own bounds, with a draggable dot for the pivot point (0..1 each axis).
    void DrawPivotDiagram(ComponentUITransform& transform, bool& changed) {
        constexpr float size = 64.0f;

        ImGui::InvisibleButton("##UIPivotDiagram", ImVec2(size, size));
        const ImVec2 boxMin = ImGui::GetItemRectMin();
        const ImVec2 boxMax = ImGui::GetItemRectMax();

        if (ImGui::IsItemActive()) {
            const ImVec2 mouse = ImGui::GetMousePos();
            const float px = std::clamp((mouse.x - boxMin.x) / size, 0.0f, 1.0f);
            const float py = std::clamp((mouse.y - boxMin.y) / size, 0.0f, 1.0f);

            if (px != transform.pivot.x || py != transform.pivot.y) {
                transform.pivot = {px, py};
                changed = true;
            }
        }

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(boxMin, boxMax, IM_COL32(34, 34, 40, 255));
        drawList->AddRect(boxMin, boxMax, IM_COL32(110, 110, 120, 255));
        drawList->AddLine(ImVec2(boxMin.x + size * 0.5f, boxMin.y), ImVec2(boxMin.x + size * 0.5f, boxMax.y),
                           IM_COL32(68, 68, 76, 255));
        drawList->AddLine(ImVec2(boxMin.x, boxMin.y + size * 0.5f), ImVec2(boxMax.x, boxMin.y + size * 0.5f),
                           IM_COL32(68, 68, 76, 255));

        const ImVec2 dot(boxMin.x + transform.pivot.x * size, boxMin.y + transform.pivot.y * size);
        drawList->AddCircleFilled(dot, 5.0f, IM_COL32(90, 220, 255, 255));
        drawList->AddCircle(dot, 5.0f, IM_COL32(20, 20, 20, 255), 0, 1.5f);

        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGuiDrawFunctions::SmallMetaText("%s", Get("editor.ui.transform.pivot_diagram_hint").c_str());
        ImGui::Text("%.3f, %.3f", transform.pivot.x, transform.pivot.y);
        ImGui::EndGroup();
    }

    // ---------------------------------------------------------------------
    // Component field editors - drawn inside each component's foldout, so
    // they use ImGuiDrawFunctions::BeginSection/EndSection per logical field
    // group (matching how the real DrawComponentFields breaks
    // Transform into separate "Position"/"Rotation"/"Scale" sections rather
    // than one big block), FieldWidth() before fields, and Tooltip() for
    // hints - not this file's own SectionHeader/HoverTooltip, which are for
    // the non-entity panels only (see the file comment at the top).
    // ---------------------------------------------------------------------

    void DrawUITransformInspector(ComponentUITransform& transform) {
        bool changed = false;
        constexpr float fieldWidth = 170.0f;

        ImGuiDrawFunctions::BeginSection("Anchors");

        {
            ImGuiDrawFunctions::PrefabField prefabField("anchorMin");
            ImGuiDrawFunctions::FieldWidth(fieldWidth);
            if (ImGui::DragFloat2(Get("editor.ui.transform.anchor_min").c_str(), &transform.anchorMin.x, 0.001f, 0.0f, 1.0f, "%.3f"))
                changed = true;
            ImGuiDrawFunctions::Tooltip(Get("editor.ui.transform.tooltip_anchor_min").c_str());
        }

        {
            ImGuiDrawFunctions::PrefabField prefabField("anchorMax");
            ImGuiDrawFunctions::FieldWidth(fieldWidth);
            if (ImGui::DragFloat2(Get("editor.ui.transform.anchor_max").c_str(), &transform.anchorMax.x, 0.001f, 0.0f, 1.0f, "%.3f"))
                changed = true;
            ImGuiDrawFunctions::Tooltip(Get("editor.ui.transform.tooltip_anchor_max").c_str());
        }

        // Clamp to [0,1] and enforce min <= max per axis, per spec.
        transform.anchorMin.x = std::clamp(transform.anchorMin.x, 0.0f, 1.0f);
        transform.anchorMin.y = std::clamp(transform.anchorMin.y, 0.0f, 1.0f);
        transform.anchorMax.x = std::clamp(transform.anchorMax.x, 0.0f, 1.0f);
        transform.anchorMax.y = std::clamp(transform.anchorMax.y, 0.0f, 1.0f);
        if (transform.anchorMax.x < transform.anchorMin.x) transform.anchorMax.x = transform.anchorMin.x;
        if (transform.anchorMax.y < transform.anchorMin.y) transform.anchorMax.y = transform.anchorMin.y;

        DrawAnchorPresetPopup(transform, changed);
        ImGui::SameLine();
        if (ImGui::Button((Get("editor.ui.transform.reset") + "##ResetUIAnchors").c_str())) {
            transform.anchorMin = {0.5f, 0.5f};
            transform.anchorMax = {0.5f, 0.5f};
            changed = true;
        }

        ImGuiDrawFunctions::EndSection();

        ImGuiDrawFunctions::BeginSection("Pivot");

        {
            ImGuiDrawFunctions::PrefabField prefabField("pivot");
            ImGuiDrawFunctions::FieldWidth(fieldWidth);
            if (ImGui::DragFloat2(Get("editor.ui.transform.pivot_xy").c_str(), &transform.pivot.x,
                                   0.001f, 0.0f, 1.0f, "%.3f"))
                changed = true;
        }
        transform.pivot.x = std::clamp(transform.pivot.x, 0.0f, 1.0f);
        transform.pivot.y = std::clamp(transform.pivot.y, 0.0f, 1.0f);

        DrawPivotPresetPopup(transform, changed);
        ImGui::SameLine();
        if (ImGui::Button((Get("editor.ui.transform.reset") + "##ResetUIPivot").c_str())) {
            transform.pivot = {0.5f, 0.5f};
            changed = true;
        }

        Spacing();
        DrawPivotDiagram(transform, changed);

        ImGuiDrawFunctions::EndSection();

        ImGuiDrawFunctions::BeginSection("Position");
        ImGuiDrawFunctions::FieldWidth(fieldWidth);
        if (ImGui::DragFloat2(Get("editor.ui.transform.position").c_str(), &transform.position.x,
                               1.0f, 0.0f, 0.0f, "%.1f"))
            changed = true;
        ImGuiDrawFunctions::Tooltip(Get("editor.ui.transform.tooltip_position").c_str());
        ImGui::SameLine();
        if (ImGui::Button((Get("editor.ui.transform.reset") + "##ResetUIPos").c_str())) {
            transform.position = {0.0f, 0.0f};
            changed = true;
        }
        ImGuiDrawFunctions::EndSection();

        ImGuiDrawFunctions::BeginSection("Scale");
        // Deliberately unbounded (v_min = v_max = 0.0f means "no limit" in
        // ImGui) - negative scale must stay possible, per spec.
        {
            ImGuiDrawFunctions::PrefabField prefabField("scale");
            ImGuiDrawFunctions::FieldWidth(fieldWidth);
            if (ImGui::DragFloat2(Get("editor.ui.transform.scale").c_str(), &transform.scale.x, 0.01f, 0.0f, 0.0f, "%.3f"))
                changed = true;
            ImGuiDrawFunctions::Tooltip(Get("editor.ui.transform.tooltip_scale").c_str());
        }
        ImGui::SameLine();
        if (ImGui::Button((Get("editor.ui.transform.reset") + "##ResetUIScale").c_str())) {
            transform.scale = {1.0f, 1.0f};
            changed = true;
        }
        ImGuiDrawFunctions::EndSection();

        ImGuiDrawFunctions::BeginSection("Rotation");
        // Unbounded for the same reason - rotation must be free to go past +-90.
        ImGuiDrawFunctions::FieldWidth(fieldWidth * 0.6f);
        if (ImGui::DragFloat(Get("editor.ui.transform.rotation").c_str(), &transform.rotation,
                              1.0f, 0.0f, 0.0f, "%.2f deg"))
            changed = true;
        ImGuiDrawFunctions::Tooltip(Get("editor.ui.transform.tooltip_rotation").c_str());
        ImGui::SameLine();
        if (ImGui::Button((Get("editor.ui.transform.reset") + "##ResetUIRot").c_str())) {
            transform.rotation = 0.0f;
            changed = true;
        }
        ImGuiDrawFunctions::EndSection();

        Spacing();
        if (FullWidthButton(Get("editor.ui.transform.reset_all").c_str())) {
            const ID owner = transform.ownerID; // preserve ownership across a full reset
            transform = ComponentUITransform{};
            transform.ownerID = owner;
            changed = true;
        }

        ImGuiDrawFunctions::BeginSection("Resolved Layout");
        ImGui::BeginDisabled();
        ImGui::Text("%s: %.3f, %.3f", Get("editor.ui.transform.resolved_position").c_str(),
                    transform.resolvedPosition.x, transform.resolvedPosition.y);
        ImGui::Text("%s: %.3f, %.3f", Get("editor.ui.transform.resolved_size").c_str(),
                    transform.resolvedSize.x, transform.resolvedSize.y);
        ImGui::EndDisabled();
        ImGuiDrawFunctions::Tooltip(Get("editor.ui.transform.tooltip_resolved").c_str());
        ImGuiDrawFunctions::EndSection();

        if (changed) uiHasUnsavedChanges = true;
    }

    // Characters, not bytes: a UTF-8 continuation byte doesn't start one.
    int CountCharacters(const std::string& text) {
        return static_cast<int>(std::ranges::count_if(text, [](const char c) {
            return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
        }));
    }

    void DrawUITextInspector(ComponentUIText& text) {
        ImGuiDrawFunctions::BeginSection("Text");

        ImGuiDrawFunctions::SmallMetaText("%s: %d", Get("editor.ui.text.char_count").c_str(),
                                           CountCharacters(text.text));

        bool changed = false;
        {
            ImGuiDrawFunctions::PrefabField prefabField("text");
            const ImVec2 editorMin = ImGui::GetCursorScreenPos();
            changed = ImGui::InputTextMultiline(
                "##UITextEditor",
                &text.text,
                ImVec2(-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 6.0f),
                ImGuiInputTextFlags_AllowTabInput
            );

            if (text.text.empty() && !ImGui::IsItemActive()) {
                ImGui::GetWindowDrawList()->AddText(
                    ImVec2(editorMin.x + 6.0f, editorMin.y + 4.0f),
                    IM_COL32(140, 140, 148, 255),
                    Get("editor.ui.text.hint").c_str()
                );
            }
        }

        Spacing();
        if (ImGui::SmallButton(Get("editor.ui.text.clear").c_str())) {
            text.text.clear();
            changed = true;
        }

        ImGuiDrawFunctions::EndSection();

        // Instead of the text above: prefix + a variable's value + suffix.
        ImGuiDrawFunctions::BeginSection(Get("editor.ui.text.variable_section").c_str());
        {
            ImGuiDrawFunctions::PrefabField prefabField("variable");
            ImGui::TextUnformatted(Get("editor.ui.text.variable").c_str());
            ImGui::SameLine();
            if (ImGuiDrawFunctions::DrawEventVariablePicker("##Variable", text.variable, -FLT_MIN)) changed = true;
            HoverTooltip(Get("editor.ui.text.tooltip.variable").c_str());
        }

        ImGui::BeginDisabled(text.variable == 0);
        {
            ImGuiDrawFunctions::PrefabField prefabField("prefix");
            ImGui::TextUnformatted(Get("editor.ui.text.prefix").c_str());
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputText("##Prefix", &text.prefix)) changed = true;
            HoverTooltip(Get("editor.ui.text.tooltip.prefix").c_str());
        }
        {
            ImGuiDrawFunctions::PrefabField prefabField("suffix");
            ImGui::TextUnformatted(Get("editor.ui.text.suffix").c_str());
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputText("##Suffix", &text.suffix)) changed = true;
            HoverTooltip(Get("editor.ui.text.tooltip.suffix").c_str());
        }
        ImGui::EndDisabled();

        if (text.variable != 0)
            ImGuiDrawFunctions::SmallMetaText("%s %s", Get("editor.ui.text.shows").c_str(),
                                               LevelManager::CurrentLevel().ShownUIText(text).c_str());
        ImGuiDrawFunctions::EndSection();

        ImGuiDrawFunctions::BeginSection("Font");

        // Drop a .ttf/.otf from the Asset Browser. Empty = the engine's default font.
        {
            ImGuiDrawFunctions::PrefabField prefabField("font");
            if (DrawAssetField(Get("editor.ui.text.font").c_str(), text.font, AssetKind::Font)) changed = true;
            if (text.font.empty()) ImGuiDrawFunctions::SmallMetaText("%s", Get("editor.ui.text.default_font").c_str());
        }

        {
            ImGuiDrawFunctions::PrefabField prefabField("fontSize");
            ImGui::SetNextItemWidth(120.0f);
            if (ImGui::DragFloat(Get("editor.ui.text.font_size").c_str(), &text.fontSize, 0.25f, 0.0f, 1000.0f, "%.1f")) {
                text.fontSize = std::max(0.0f, text.fontSize);
                changed = true;
            }
            HoverTooltip(Get("editor.tooltip.ui.text.font_size").c_str());
        }

        {
            ImGuiDrawFunctions::PrefabField prefabField("color");
            ImGui::SetNextItemWidth(160.0f);
            if (ImGui::ColorEdit4(
                Get("editor.ui.text.color").c_str(),
                &text.color.x,
                ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_Float
            )) changed = true;
            HoverTooltip(Get("editor.tooltip.ui.text.color").c_str());
        }

        ImGuiDrawFunctions::EndSection();

        if (changed) uiHasUnsavedChanges = true;
    }

    // `transform` is the owner's, for Set Native Size; may be null.
    void DrawUISpriteInspector(ComponentUISprite& sprite, ComponentUITransform* transform) {
        ImGuiDrawFunctions::BeginSection("Preview");

        // ---- Preview, checkerboard backdrop so alpha is visible ----
        constexpr float previewSize = 96.0f;
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        ImDrawList* drawList = ImGui::GetWindowDrawList();

        constexpr float cell = 8.0f;
        drawList->PushClipRect(cursor, ImVec2(cursor.x + previewSize, cursor.y + previewSize), true);
        for (float y = 0.0f; y < previewSize; y += cell) {
            for (float x = 0.0f; x < previewSize; x += cell) {
                const bool dark = (static_cast<int>(x / cell) + static_cast<int>(y / cell)) % 2 == 0;
                drawList->AddRectFilled(
                    ImVec2(cursor.x + x, cursor.y + y),
                    ImVec2(cursor.x + x + cell, cursor.y + y + cell),
                    dark ? IM_COL32(58, 58, 64, 255) : IM_COL32(78, 78, 84, 255)
                );
            }
        }

        const EditorTextureCache::Texture* preview = sprite.texture.empty() ? nullptr : GetEditorTexture(sprite.texture);

        const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ImVec4(
            std::clamp(sprite.color.x, 0.0f, 1.0f), std::clamp(sprite.color.y, 0.0f, 1.0f),
            std::clamp(sprite.color.z, 0.0f, 1.0f), std::clamp(sprite.color.w, 0.0f, 1.0f)));

        float texW = 0.0f, texH = 0.0f;
        if (preview != nullptr) {
            texW = static_cast<float>(preview->width);
            texH = static_cast<float>(preview->height);
        }

        if (sprite.texture.empty()) {
            // No texture: the game draws a solid rectangle of the colour, or nothing.
            if (sprite.fillWhenEmpty)
                drawList->AddRectFilled(ImVec2(cursor.x + 8.0f, cursor.y + 8.0f),
                                        ImVec2(cursor.x + previewSize - 8.0f, cursor.y + previewSize - 8.0f), tint);
        }
        else if (preview != nullptr) {
            float drawW = previewSize, drawH = previewSize;
            if (texW > 0.0f && texH > 0.0f) {
                const float aspect = texW / texH;
                if (aspect >= 1.0f) drawH = previewSize / aspect;
                else drawW = previewSize * aspect;
            }

            const ImVec2 imageMin(cursor.x + (previewSize - drawW) * 0.5f, cursor.y + (previewSize - drawH) * 0.5f);
            drawList->AddImage(preview->imguiID, imageMin,
                               ImVec2(imageMin.x + drawW, imageMin.y + drawH), ImVec2(0, 0), ImVec2(1, 1), tint);
        } else if (!sprite.texture.empty()) {
            // Assigned but not resolvable -> missing-texture feedback.
            const auto warn = "!";
            const ImVec2 warnSize = ImGui::CalcTextSize(warn);
            drawList->AddText(ImVec2(cursor.x + (previewSize - warnSize.x) * 0.5f,
                                      cursor.y + (previewSize - warnSize.y) * 0.5f),
                               IM_COL32(255, 140, 90, 255), warn);
        }

        drawList->PopClipRect();
        drawList->AddRect(cursor, ImVec2(cursor.x + previewSize, cursor.y + previewSize), IM_COL32(120, 120, 128, 255));
        ImGui::SetCursorScreenPos(ImVec2(cursor.x, cursor.y + previewSize));

        ImGuiDrawFunctions::EndSection();

        ImGuiDrawFunctions::BeginSection("Texture");

        bool changed = false;
        {
            ImGuiDrawFunctions::PrefabField prefabField("texture");
            if (DrawAssetField(Get("editor.ui.sprite.texture").c_str(), sprite.texture, AssetKind::Texture, 32.0f))
                changed = true;
        }

        if (sprite.texture.empty())
            ImGuiDrawFunctions::SmallMetaText("%s", Get(sprite.fillWhenEmpty ? "editor.ui.sprite.no_texture" : "editor.ui.sprite.no_texture_no_fill").c_str());

        {
            ImGuiDrawFunctions::PrefabField prefabField("fillWhenEmpty");
            if (ImGui::Checkbox(Get("editor.ui.sprite.fill_when_empty").c_str(), &sprite.fillWhenEmpty)) changed = true;
            HoverTooltip(Get("editor.tooltip.ui.sprite.fill_when_empty").c_str());
        }

        {
            ImGuiDrawFunctions::PrefabField prefabField("color");
            ImGui::SetNextItemWidth(160.0f);
            if (ImGui::ColorEdit4(
                Get("editor.ui.sprite.color").c_str(),
                &sprite.color.x,
                ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_Float
            )) changed = true;
            HoverTooltip(Get("editor.tooltip.ui.sprite.color").c_str());
        }

        {
            ImGuiDrawFunctions::PrefabField prefabField("drawOrder");
            ImGui::SetNextItemWidth(160.0f);
            if (ImGui::InputInt(Get("editor.ui.sprite.draw_order").c_str(), &sprite.drawOrder)) changed = true;
            HoverTooltip(Get("editor.tooltip.ui.sprite.draw_order").c_str());
        }

        // Sizes the element to the texture's own pixel size.
        if (preview != nullptr && transform != nullptr && texW > 0.0f && texH > 0.0f) {
            const bool stretched = transform->anchorMin.x != transform->anchorMax.x || transform->anchorMin.y != transform->anchorMax.y;
            ImGui::BeginDisabled(stretched);
            if (ImGui::Button(Get("editor.ui.sprite.native_size").c_str())) {
                // Not while the prefab editor has its prefab swapped in as the
                // current level: the history belongs to the loaded level.
                const int levelIndex = LevelManager::currentLevelIndex;
                if (levelIndex >= 0 && &LevelManager::CurrentLevel() == &LevelManager::loadedLevels[levelIndex])
                    PushEntitiesUndo(CaptureEntitiesSnapshot(), "editor.history.ui_native_size");
                transform->scale = {texW, texH};
                changed = true;
            }
            ImGui::EndDisabled();
            HoverTooltip(Get(stretched ? "editor.tooltip.ui.sprite.native_size_stretched" : "editor.tooltip.ui.sprite.native_size").c_str());
            ImGui::SameLine();
            ImGuiDrawFunctions::SmallMetaText("%.0f x %.0f", texW, texH);
        }

        if (!sprite.texture.empty() && preview == nullptr) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.35f, 1.0f));
            ImGui::TextWrapped("%s", Get("editor.ui.sprite.missing_texture").c_str());
            ImGui::PopStyleColor();
        }

        ImGuiDrawFunctions::SmallMetaText("%s: %s", Get("editor.ui.sprite.path").c_str(),
                                           sprite.texture.empty() ? Get("editor.ui.none").c_str() : sprite.texture.c_str());

        ImGuiDrawFunctions::EndSection();

        if (changed) uiHasUnsavedChanges = true;
    }

    // One state's tint and texture.
    bool DrawUIButtonState(const char* labelKey, const char* tooltipKey, const char* colorField, Vector4& color,
                           const char* textureField, std::string& texture) {
        bool changed = false;

        ImGui::PushID(colorField);
        ImGui::SeparatorText(Get(labelKey).c_str());

        {
            ImGuiDrawFunctions::PrefabField prefabField(colorField);
            ImGui::SetNextItemWidth(160.0f);
            if (ImGui::ColorEdit4(
                Get("editor.ui.button.tint").c_str(),
                &color.x,
                ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_Float
            )) changed = true;
            HoverTooltip(Get(tooltipKey).c_str());
        }

        {
            ImGuiDrawFunctions::PrefabField prefabField(textureField);
            if (DrawAssetField(Get("editor.ui.button.texture").c_str(), texture, AssetKind::Texture, 32.0f)) changed = true;
            HoverTooltip(Get("editor.tooltip.ui.button.texture").c_str());
        }

        ImGui::PopID();
        return changed;
    }

    void DrawUIButtonInspector(Entity& entity, ComponentUIButton& button) {
        bool changed = false;

        Level& level = LevelManager::CurrentLevel();
        if (level.ui_buttons.Get(entity.id) != &button)
            ImGuiDrawFunctions::SmallMetaText("%s", Get("editor.ui.button.not_first").c_str());
        else if (!entity.HasComponent<ComponentUISprite>())
            ImGuiDrawFunctions::SmallMetaText("%s", Get("editor.ui.button.no_sprite").c_str());

        ImGuiDrawFunctions::BeginSection("Button");
        {
            ImGuiDrawFunctions::PrefabField prefabField("interactable");
            if (ImGui::Checkbox(Get("editor.ui.button.interactable").c_str(), &button.interactable)) changed = true;
            HoverTooltip(Get("editor.tooltip.ui.button.interactable").c_str());
        }
        ImGuiDrawFunctions::EndSection();

        ImGuiDrawFunctions::BeginSection("States");
        changed |= DrawUIButtonState("editor.ui.button.normal", "editor.tooltip.ui.button.normal",
                                     "normalColor", button.normalColor, "normalTexture", button.normalTexture);
        changed |= DrawUIButtonState("editor.ui.button.hover", "editor.tooltip.ui.button.hover",
                                     "hoverColor", button.hoverColor, "hoverTexture", button.hoverTexture);
        changed |= DrawUIButtonState("editor.ui.button.pressed", "editor.tooltip.ui.button.pressed",
                                     "pressedColor", button.pressedColor, "pressedTexture", button.pressedTexture);
        changed |= DrawUIButtonState("editor.ui.button.disabled", "editor.tooltip.ui.button.disabled",
                                     "disabledColor", button.disabledColor, "disabledTexture", button.disabledTexture);
        ImGuiDrawFunctions::EndSection();

        ImGuiDrawFunctions::BeginSection("Sounds");
        {
            ImGuiDrawFunctions::PrefabField prefabField("hoverSound");
            if (DrawAssetField(Get("editor.ui.button.hover_sound").c_str(), button.hoverSound, AssetKind::Sound)) changed = true;
            HoverTooltip(Get("editor.tooltip.ui.button.hover_sound").c_str());
        }
        {
            ImGuiDrawFunctions::PrefabField prefabField("clickSound");
            if (DrawAssetField(Get("editor.ui.button.click_sound").c_str(), button.clickSound, AssetKind::Sound)) changed = true;
            HoverTooltip(Get("editor.tooltip.ui.button.click_sound").c_str());
        }
        ImGuiDrawFunctions::EndSection();

        if (changed) uiHasUnsavedChanges = true;
    }

    // ---------------------------------------------------------------------
    // Component foldouts + Add Component - port of the component list in
    // the real DrawEntityEditor() and its "Add Component" block.
    // ---------------------------------------------------------------------

    // Headers of the same kind can be dragged onto each other to reorder
    // them (the first one is what entity.uiText etc. return in Lua).
    struct UIComponentDragPayload {
        int componentType;
        std::uint64_t instanceID;
    };

    void MoveUIComponent(const int componentType, const std::uint64_t instanceID, const size_t index) {
        Level& level = LevelManager::CurrentLevel();

        switch (componentType) {
            case CMP_UI_TEXT: level.ui_texts.MoveOnOwner(instanceID, index); break;
            case CMP_UI_SPRITE: level.ui_sprites.MoveOnOwner(instanceID, index); break;
            case CMP_UI_BUTTON: level.ui_buttons.MoveOnOwner(instanceID, index); break;
            case CMP_SCRIPT: level.scripts.MoveOnOwner(instanceID, index); break;
            case CMP_FLIPBOOK: level.flipbooks.MoveOnOwner(instanceID, index); break;
            default: break;
        }
    }

    void RemoveUIComponent(Entity& entity, const int componentType, const std::uint64_t instanceID) {
        switch (componentType) {
            case CMP_UI_TRANSFORM: entity.RemoveComponent<ComponentUITransform>(); break;
            case CMP_UI_TEXT: entity.RemoveComponentInstance<ComponentUIText>(instanceID); break;
            case CMP_UI_SPRITE: entity.RemoveComponentInstance<ComponentUISprite>(instanceID); break;
            case CMP_UI_BUTTON: entity.RemoveComponentInstance<ComponentUIButton>(instanceID); break;
            case CMP_SCRIPT: entity.RemoveScript(instanceID); break;
            case CMP_FLIPBOOK: entity.RemoveComponentInstance<ComponentFlipbook>(instanceID); break;
            default: break;
        }
    }

    // Removing and moving wait until every section is drawn: they shift
    // components around in their storages.
    void DrawUIComponentsSection(Entity& entity) {
        struct PendingChange {
            enum class Kind { None, Remove, Move };
            Kind kind = Kind::None;
            int componentType = -1;
            std::uint64_t instanceID = 0;
            size_t newIndex = 0;
        };
        PendingChange pendingChange;

        const auto drawFoldout = [&](const std::string& label, const int componentType, const std::uint64_t instanceID,
                                     const size_t indexInType, const size_t countInType) {
            ImGuiDrawFunctions::BeginPrefabFields(entity, componentType, instanceID);

            const bool movable = componentType != CMP_UI_TRANSFORM;

            ImGuiDrawFunctions::ComponentHeader header;
            header.label = ImGuiDrawFunctions::PrefabCardLabel(entity, componentType, instanceID, label);
            header.componentType = componentType;
            header.instanceID = instanceID;
            header.canMoveUp = movable && indexInType > 0;
            header.canMoveDown = movable && indexInType + 1 < countInType;

            bool enabled = true;
            const std::string enabledTooltip = Get("editor.tooltip.entity.component_enabled");
            header.enabledTooltip = enabledTooltip.c_str();

            if (componentType == CMP_UI_SPRITE) {
                if (const auto* sprite = entity.GetComponentInstance<ComponentUISprite>(instanceID)) {
                    enabled = sprite->isActive;
                    header.enabled = &enabled;
                }
            }
            else if (componentType == CMP_SCRIPT) {
                if (const auto* script = entity.GetScript(instanceID)) {
                    enabled = script->enabled;
                    header.enabled = &enabled;
                }
            }

            if (movable) {
                header.onHeaderItem = [&] {
                    if (ImGui::BeginDragDropSource()) {
                        const UIComponentDragPayload payload{componentType, instanceID};
                        ImGui::SetDragDropPayload("TILKY_UI_COMPONENT", &payload, sizeof(payload));
                        ImGui::TextUnformatted(label.c_str());
                        ImGui::EndDragDropSource();
                    }

                    if (ImGui::BeginDragDropTarget()) {
                        if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload("TILKY_UI_COMPONENT")) {
                            const auto* payload = static_cast<const UIComponentDragPayload*>(dropped->Data);
                            if (payload->componentType == componentType && payload->instanceID != instanceID)
                                pendingChange = {PendingChange::Kind::Move, componentType, payload->instanceID, indexInType};
                        }
                        ImGui::EndDragDropTarget();
                    }

                    ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.entity.component_drag").c_str());
                };
            }

            const ImGuiDrawFunctions::ComponentHeaderResult result = ImGuiDrawFunctions::DrawComponentHeader(entity, header);

            if (result.enabledChanged) {
                if (componentType == CMP_UI_SPRITE) {
                    if (auto* sprite = entity.GetComponentInstance<ComponentUISprite>(instanceID)) sprite->isActive = enabled;
                }
                else if (auto* script = entity.GetScript(instanceID)) script->enabled = enabled;

                uiHasUnsavedChanges = true;
            }

            if (result.removeRequested) pendingChange = {PendingChange::Kind::Remove, componentType, instanceID};
            if (result.moveUpRequested) pendingChange = {PendingChange::Kind::Move, componentType, instanceID, indexInType - 1};
            if (result.moveDownRequested) pendingChange = {PendingChange::Kind::Move, componentType, instanceID, indexInType + 1};

            if (!result.open) return;

            ImGui::PushID(componentType);
            ImGui::PushID(std::to_string(instanceID).c_str());

            switch (componentType) {
                case CMP_UI_TRANSFORM:
                    if (auto* transform = entity.GetComponent<ComponentUITransform>()) DrawUITransformInspector(*transform);
                    break;
                case CMP_UI_TEXT:
                    if (auto* text = entity.GetComponentInstance<ComponentUIText>(instanceID)) DrawUITextInspector(*text);
                    break;
                case CMP_UI_SPRITE:
                    if (auto* sprite = entity.GetComponentInstance<ComponentUISprite>(instanceID))
                        DrawUISpriteInspector(*sprite, entity.GetComponent<ComponentUITransform>());
                    break;
                case CMP_UI_BUTTON:
                    if (auto* button = entity.GetComponentInstance<ComponentUIButton>(instanceID))
                        DrawUIButtonInspector(entity, *button);
                    break;
                default:
                    ImGuiDrawFunctions::DrawComponentFields(entity, componentType, instanceID, true);
                    break;
            }

            ImGui::PopID();
            ImGui::PopID();
        };

        // "Text", or "Text 1", "Text 2"... when there are several.
        const auto drawFoldouts = [&](const UIComponentType type, const int componentType, const std::vector<std::uint64_t>& instances) {
            const std::string name = Get(UIComponentDisplayNameKey(type));
            for (size_t i = 0; i < instances.size(); ++i) {
                const std::string label = instances.size() > 1 ? name + " " + std::to_string(i + 1) : name;
                drawFoldout(label, componentType, instances[i], i, instances.size());
            }
        };

        if (const ComponentUITransform* transform = entity.GetComponent<ComponentUITransform>())
            drawFoldout(Get(UIComponentDisplayNameKey(UIComponentType::Transform)), CMP_UI_TRANSFORM, transform->instanceID, 0, 1);

        std::vector<std::uint64_t> texts, sprites, buttons;
        for (const ComponentUIText* text : entity.GetComponents<ComponentUIText>()) texts.push_back(text->instanceID);
        for (const ComponentUISprite* sprite : entity.GetComponents<ComponentUISprite>()) sprites.push_back(sprite->instanceID);
        for (const ComponentUIButton* button : entity.GetComponents<ComponentUIButton>()) buttons.push_back(button->instanceID);
        drawFoldouts(UIComponentType::Text, CMP_UI_TEXT, texts);
        drawFoldouts(UIComponentType::Sprite, CMP_UI_SPRITE, sprites);
        drawFoldouts(UIComponentType::Button, CMP_UI_BUTTON, buttons);

        // Scripts are labelled by their file, flipbooks by theirs too.
        std::vector<std::pair<std::uint64_t, std::string>> scripts, flipbooks;
        for (const ComponentScript* script : entity.GetScripts())
            scripts.emplace_back(script->instanceID, script->fileName.empty()
                ? std::string("Script (unassigned)")
                : std::filesystem::path(script->fileName).filename().string());

        const std::string flipbookName = Get(UIComponentDisplayNameKey(UIComponentType::Flipbook));
        for (const ComponentFlipbook* flipbook : entity.GetComponents<ComponentFlipbook>())
            flipbooks.emplace_back(flipbook->instanceID, flipbook->flipbookFileName.empty()
                ? flipbookName
                : flipbookName + ": " + std::filesystem::path(flipbook->flipbookFileName).filename().string());

        for (size_t i = 0; i < scripts.size(); ++i) drawFoldout(scripts[i].second, CMP_SCRIPT, scripts[i].first, i, scripts.size());
        for (size_t i = 0; i < flipbooks.size(); ++i) drawFoldout(flipbooks[i].second, CMP_FLIPBOOK, flipbooks[i].first, i, flipbooks.size());

        ImGuiDrawFunctions::BeginPrefabFields(entity, -1, 0);

        switch (pendingChange.kind) {
            case PendingChange::Kind::Remove:
                RemoveUIComponent(entity, pendingChange.componentType, pendingChange.instanceID);
                uiHasUnsavedChanges = true;
                break;
            case PendingChange::Kind::Move:
                MoveUIComponent(pendingChange.componentType, pendingChange.instanceID, pendingChange.newIndex);
                uiHasUnsavedChanges = true;
                break;
            case PendingChange::Kind::None: break;
        }
    }

    void DrawUIAddComponentSection(Entity& entity, UIEntityInspectorState& state) {
        ImGuiDrawFunctions::BeginSection("Add Component");

        if (ImGui::Button(state.addingComponent ? "Cancel" : Get("entity.add_component").c_str()))
            state.addingComponent = !state.addingComponent;

        if (state.addingComponent) {
            ImGui::PushID("ui_add_component_combo");

            // Transform is never offered here, matching how CMP_TRANSFORM
            // is skipped in the real Add Component combo. The rest can be
            // added any number of times.
            const std::vector<UIComponentType> addable = {
                UIComponentType::Text, UIComponentType::Sprite, UIComponentType::Button, UIComponentType::Script,
                UIComponentType::Flipbook
            };

            if (state.componentToAdd < 0 || state.componentToAdd >= static_cast<int>(addable.size()))
                state.componentToAdd = 0;

            std::vector<std::string> names;
            for (const UIComponentType type : addable) names.push_back(Get(UIComponentDisplayNameKey(type)));

            ImGuiDrawFunctions::FieldWidth(200.0f);
            if (ImGui::BeginCombo(Get("component.component").c_str(), names[state.componentToAdd].c_str())) {
                for (int i = 0; i < static_cast<int>(addable.size()); ++i) {
                    const bool isSelected = state.componentToAdd == i;
                    if (ImGui::Selectable(names[i].c_str(), isSelected)) state.componentToAdd = i;
                    if (isSelected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }

            if (ImGui::Button(Get("common.add").c_str())) {
                if (addable[state.componentToAdd] == UIComponentType::Text) {
                    if (ComponentUIText* text = entity.AddComponent<ComponentUIText>()) DefaultAssets::ApplyTo(*text);
                }
                else if (addable[state.componentToAdd] == UIComponentType::Sprite) entity.AddComponent<ComponentUISprite>();
                else if (addable[state.componentToAdd] == UIComponentType::Button) {
                    if (ComponentUIButton* button = entity.AddComponent<ComponentUIButton>()) DefaultAssets::ApplyTo(*button);
                }
                else if (addable[state.componentToAdd] == UIComponentType::Script) entity.AddScript().enabled = true;
                else if (addable[state.componentToAdd] == UIComponentType::Flipbook) entity.AddComponent<ComponentFlipbook>();
                state.addingComponent = false;
                state.componentToAdd = 0;
                uiHasUnsavedChanges = true;
            }

            ImGui::PopID();
        }

        ImGuiDrawFunctions::EndSection();
    }

    // ---------------------------------------------------------------------
    // Entity editor - port of ImGuiDrawFunctions::DrawEntityEditor(). Its
    // own window (Get("editor.ui.entity.title")), not inline in the main
    // panel - only DrawSelectedUIEntityInspector() (which just resolves the
    // live Entity* and calls this) is what's called inline, mirroring
    // exactly how DrawSelectedEntityInspector() calls DrawEntityEditor().
    // ---------------------------------------------------------------------

    bool DrawUIEntityEditor(Entity& entity, UIEntityInspectorState& state, bool* open) {
        bool deleteRequested = false;

        ImGui::SetNextWindowSize(ImVec2(340, 0), ImGuiCond_FirstUseEver);
        // ASSUMPTION: kInspectorFlags (used for both entity/component windows
        // in your real code) is file-local to ImGuiDrawFunctions.cpp and not
        // reachable here - using default flags (none) as the safe fallback.
        const std::string entityWindowTitle = state.windowTitle.empty() ? Get("editor.ui.entity.title") : state.windowTitle;
        if (!ImGui::Begin(entityWindowTitle.c_str(), open)) {
            ImGui::End();
            return false;
        }

        if (state.drawExtras) state.drawExtras();

        ImGuiDrawFunctions::DrawPrefabInstanceBar(entity);
        ImGuiDrawFunctions::BeginPrefabFields(entity, -1, 0);

        {
            char hdr[128];
            std::snprintf(hdr, sizeof(hdr), "%s (#%u)",
                          entity.name.empty() ? "unnamed" : entity.name.c_str(),
                          static_cast<unsigned>(entity.id));
            ImGuiDrawFunctions::DrawInspectorHeader("Entity", hdr);
        }

        ImGuiDrawFunctions::BeginSection("Identity");
        ImGuiDrawFunctions::SmallMetaText("ID: %u", static_cast<unsigned>(entity.id));
        ImGuiDrawFunctions::FieldWidth(220.0f);
        ImGui::InputText(Get("entity.name").c_str(), &entity.name);
        ImGuiDrawFunctions::DrawPersistenceFields(entity);
        ImGuiDrawFunctions::EndSection();

        DrawUIComponentsSection(entity);
        DrawUIAddComponentSection(entity, state);

        // Back to the entity's own fields for the Events/Dispatches prefab fields.
        ImGuiDrawFunctions::BeginPrefabFields(entity, -1, 0);
        ImGuiDrawFunctions::DrawEntityEventSections(entity, false);

        // Runs a Revert/Apply picked from the bar or a header.
        ImGuiDrawFunctions::EndPrefabFields();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::PushID("ui_entity_buttons");

        if (state.allowDelete) {
            if (ImGuiDrawFunctions::DangerButton(Get("common.delete").c_str())) {
                deleteRequested = true;
                if (open) *open = false;
            }
            ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.entity.common.delete").c_str());

            ImGui::SameLine();
        }
        if (ImGui::Button(Get("common.close").c_str()) && open) *open = false;

        ImGui::PopID();

        ImGui::End();
        return deleteRequested;
    }

    // ---------------------------------------------------------------------
    // Gate function - called inline from the main panel (mirrors
    // DrawSelectedEntityInspector()'s call site exactly: resolve the live
    // Entity* and hand off to the entity editor). Draws nothing itself.
    // ---------------------------------------------------------------------

    void DrawSelectedUIEntityInspector(Level& level) {
        if (selectedUIEntityID == INVALID_ID) return;

        Entity* entity = level.GetEntity(selectedUIEntityID);
        if (entity == nullptr) {
            selectedUIEntityID = INVALID_ID;
            ResetUIInspectorState();
            return;
        }

        BeginInspectorEdit(level, uiInspectorEdit, entity->id);

        bool windowOpen = true;
        const bool deleteRequested = DrawUIEntityEditor(*entity, uiEntityInspectorState, &windowOpen);

        if (deleteRequested) {
            const ID idToDelete = entity->id;
            PushEntitiesUndo(CaptureEntitiesSnapshot(), "editor.history.ui_delete");
            ToggleUIEntitySelection(idToDelete);
            ResetUIInspectorState();
            level.DestroyEntity(idToDelete);
            uiHasUnsavedChanges = true;
            return;
        }

        if (!windowOpen) {
            RecordInspectorEdit(level, uiInspectorEdit);
            selectedUIEntityID = INVALID_ID;
            ResetUIInspectorState();
            return;
        }

        RecordInspectorEdit(level, uiInspectorEdit);
    }

    // ---------------------------------------------------------------------
    // Canvas view controls - an inline toolbar section in the main panel
    // (same role as DrawMode()'s block in DrawEditorUI()), not a separate
    // window. Actual canvas content (checkerboard/grid/entities/gizmos)
    // is rendered full-screen by UIEditorDraw(), the same way
    // DrawGrid()/DrawWalls()/DrawEntities() render the Map Editor's view.
    // ---------------------------------------------------------------------

    void DrawUICanvasViewControls() {
        if (ImGui::Button("-##UICanvasZoomOut"))
            uiCanvasZoom = std::clamp(uiCanvasZoom / 1.15f, MIN_UI_CANVAS_ZOOM, MAX_UI_CANVAS_ZOOM);
        ImGui::SameLine();
        ImGui::Text("%d%%", static_cast<int>(uiCanvasZoom * 100.0f + 0.5f));
        ImGui::SameLine();
        if (ImGui::Button("+##UICanvasZoomIn"))
            uiCanvasZoom = std::clamp(uiCanvasZoom * 1.15f, MIN_UI_CANVAS_ZOOM, MAX_UI_CANVAS_ZOOM);

        ImGui::SameLine(0.0f, 12.0f);
        if (ImGui::Button(Get("editor.ui.canvas.center").c_str())) {
            uiCanvasPan = {static_cast<float>(screenWidth) * 0.5f, static_cast<float>(screenHeight) * 0.5f};
            uiCanvasZoom = 1.0f;
        }
        HoverTooltip(Get("editor.ui.canvas.tooltip_center").c_str());

        Spacing();

        ImGui::SameLine();
        if (ImGui::Button(Get("editor.ui.canvas.frame").c_str())) FrameUISelection();
        HoverTooltip(FormatKeyBinds(Get("editor.ui.canvas.tooltip_frame")).c_str());

        Spacing();

        ImGui::Checkbox(Get("editor.ui.canvas.grid").c_str(), &showUIGrid);
        ImGui::SameLine();
        ImGui::Checkbox(Get("editor.ui.canvas.center_lines").c_str(), &showUICenterLines);
        ImGui::SameLine();
        ImGui::Checkbox(Get("editor.ui.canvas.safe_area").c_str(), &showUISafeArea);

        ImGui::Checkbox(Get("editor.ui.canvas.snap").c_str(), &uiSnapEnabled);
        HoverTooltip(FormatKeyBinds(Get("editor.ui.canvas.tooltip_snap")).c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(!uiSnapEnabled);
        ImGui::Checkbox(Get("editor.ui.canvas.snap_elements").c_str(), &uiSnapToElements);
        ImGui::EndDisabled();
        HoverTooltip(Get("editor.ui.canvas.tooltip_snap_elements").c_str());

        // Not user-editable: UI_vs.glsl resolves uPosition/uSize straight
        // against uScreenSize (the actual current screen), with no separate
        // design/reference resolution - so the canvas always previews at
        // whatever the real screen size is, read-only here.
        ImGuiDrawFunctions::SmallMetaText("%s: %d x %d", Get("editor.ui.canvas.previewing_at").c_str(),
                                           screenWidth, screenHeight);

        if (ImGui::TreeNode(Get("editor.ui.canvas.controls").c_str())) {
            ImGui::PushTextWrapPos(0.0f);
            ImGuiDrawFunctions::SmallMetaText("%s", FormatKeyBinds(Get("editor.ui.canvas.controls_text")).c_str());
            ImGui::PopTextWrapPos();
            ImGui::TreePop();
        }
    }

    // Align/distribute buttons for the selection, and how many are selected.
    void DrawUIArrangeControls() {
        if (selectedUIEntities.empty()) return;

        SectionHeader(Get("editor.ui.arrange").c_str());
        Spacing();

        if (selectedUIEntities.size() > 1)
            ImGuiDrawFunctions::SmallMetaText(Get("editor.ui.arrange.selected_count").c_str(), static_cast<int>(selectedUIEntities.size()));
        else ImGuiDrawFunctions::SmallMetaText("%s", Get("editor.ui.arrange.to_screen").c_str());

        const auto alignButton = [](const char* labelKey, const UIAlignment alignment) {
            if (ImGui::Button(Get(labelKey).c_str())) AlignSelectedUIEntities(alignment);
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
        ImGui::SameLine();
        if (ImGui::Button(Get("editor.ui.arrange.distribute_y").c_str())) DistributeSelectedUIEntities(false);
        ImGui::EndDisabled();
        HoverTooltip(Get("editor.ui.arrange.tooltip_distribute").c_str());

        Spacing();
        ImGui::Separator();
        Spacing();
    }

    // ---------------------------------------------------------------------
    // Hierarchy panel - its own window, matching DrawHierarchyPanel()'s
    // treatment exactly (search filter included).
    // ---------------------------------------------------------------------

    void DrawUIHierarchyPanel(Level& level) {
        // A window of its own, not the Map's Hierarchy (same title): drawn
        // here while the map's dock space isn't, that one would be pulled
        // out of the map's layout. First shown inside the editor window: sized
        // to its contents it would be taller than the window, and stick out
        // into a window of its own.
        {
            const ImGuiViewport* viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 10.0f, viewport->WorkPos.y + 50.0f), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(280.0f, viewport->WorkSize.y * 0.5f), ImGuiCond_FirstUseEver);
        }
        ImGui::Begin((Get("editor.ui.hierarchy") + "###UIHierarchy").c_str());

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4.0f);
        ImGui::InputText("##UIHierarchySearch", uiHierarchySearchBuf, sizeof(uiHierarchySearchBuf));
        HoverTooltip(Get("editor.ui.hierarchy.tooltip_filter").c_str());

        ImGui::SameLine(0.0f, 4.0f);
        if (ClearSearchButton("ClearUIHierarchySearch")) uiHierarchySearchBuf[0] = '\0';
        HoverTooltip(Get("editor.ui.hierarchy.tooltip_clear_filter").c_str());

        const std::string searchLower = [&] {
            std::string s = uiHierarchySearchBuf;
            std::ranges::transform(s, s.begin(), [](const unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return s;
        }();
        const bool filtering = !searchLower.empty();

        auto matches = [&](const std::string& label) -> bool {
            if (!filtering) return true;
            std::string lower = label;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](const unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return lower.find(searchLower) != std::string::npos;
        };

        Spacing();
        ImGui::Separator();
        Spacing();

        ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, 12.0f);

        // ---- UI Entities ----
        {
            int uiEntityCount = 0;
            for (Entity& entity : level.entities) if (entity.HasComponent<ComponentUITransform>()) ++uiEntityCount;

            const bool open = ImGui::CollapsingHeader(Get("editor.hierarchy.ui_entities").c_str(),
                                                      ImGuiTreeNodeFlags_DefaultOpen);
            DrawCountBadge(uiEntityCount);

            if (open) {
                ImGui::Indent();

                if (uiEntityCount == 0) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
                    ImGui::TextWrapped("%s", Get("editor.ui.hierarchy.empty").c_str());
                    ImGui::PopStyleColor();
                }

                ID entityPendingDelete = INVALID_ID;

                for (Entity& entity : level.entities) {
                    if (!entity.HasComponent<ComponentUITransform>()) continue;

                    const std::string label = entity.name.empty()
                    ? (Get("editor.ui.hierarchy.unnamed") + " #" + std::to_string(entity.id)) : entity.name;
                    if (!matches(label)) continue;

                    ImGui::PushID(static_cast<int>(entity.id));

                    const auto* entityText = entity.GetComponent<ComponentUIText>();
                    const auto* entitySprite = entity.GetComponent<ComponentUISprite>();
                    const bool hasText = entityText != nullptr && !entityText->text.empty();
                    const bool hasSprite = entitySprite != nullptr && !entitySprite->texture.empty();

                    DrawHierarchyTypeIcon(
                        hasText && hasSprite ? ICON_FA_LAYER_GROUP : hasText ? ICON_FA_FONT : hasSprite ? ICON_FA_IMAGE : ICON_FA_SQUARE,
                        hasText && hasSprite ? "[T+S]" : hasText ? "[T]" : hasSprite ? "[S]" : "[.]",
                        ImVec4(0.70f, 0.85f, 1.00f, 1.00f)
                    );
                    ImGui::SameLine(0.0f, 6.0f);

                    const bool selected = IsUIEntitySelected(entity.id);
                    if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick)) {
                        if (GetKeyBind(KEYBIND_UI_ADD_TO_SELECTION)) ToggleUIEntitySelection(entity.id);
                        else SelectUIEntity(entity.id);

                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) FrameUISelection();
                    }
                    HoverTooltip(FormatKeyBinds(Get("editor.ui.hierarchy.tooltip_entity")).c_str());

                    HierarchyRowDragSource(ENTITY_REF_PAYLOAD, entity.id, label);

                    if (ImGui::BeginPopupContextItem()) {
                        if (ImGui::MenuItem(Get("editor.delete").c_str())) entityPendingDelete = entity.id;
                        ImGui::EndPopup();
                    }

                    ImGui::PopID();
                }

                ImGui::Unindent();

                if (entityPendingDelete != INVALID_ID) {
                    PushEntitiesUndo(CaptureEntitiesSnapshot(), "editor.history.ui_delete");
                    if (IsUIEntitySelected(entityPendingDelete)) ToggleUIEntitySelection(entityPendingDelete);
                    level.DestroyEntity(entityPendingDelete);
                    uiHasUnsavedChanges = true;
                }
            }
        }

        // ---- Level objects (sectors, walls, non-UI entities) ----
        // Listed so they can be dragged onto Entity/Wall/Sector fields from
        // here too. They're edited in the Map Editor, so clicking one
        // switches there and selects it - the same as a plain click on it in
        // the Map Editor's own hierarchy.
        {
            const bool open = ImGui::CollapsingHeader(Get("editor.hierarchy.sectors").c_str());
            DrawCountBadge(static_cast<int>(level.sectors.size()));

            if (open) {
                ImGui::Indent();

                for (const Sector& sector : level.sectors) {
                    const std::string label = SectorHierarchyLabel(sector);
                    if (!matches(label)) continue;

                    ImGui::PushID(static_cast<int>(sector.id));

                    DrawHierarchyTypeIcon(ICON_FA_DRAW_POLYGON, "[S]", ImVec4(0.70f, 0.85f, 1.00f, 1.00f));
                    ImGui::SameLine(0.0f, 6.0f);

                    const bool selected = std::ranges::find(selectedSectors, sector.id) != selectedSectors.end();
                    if (ImGui::Selectable(label.c_str(), selected)) {
                        currentState = STATE_MAP;
                        ClearSelectionsExcept(EventOwnerKind::SECTOR);
                        SelectSector(sector.id);
                        editingSector = selectedSectorID != INVALID_ID;
                    }

                    HierarchyRowDragSource(SECTOR_REF_PAYLOAD, sector.id, label);

                    ImGui::PopID();
                }

                ImGui::Unindent();
            }
        }

        {
            const bool open = ImGui::CollapsingHeader("Walls");
            DrawCountBadge(static_cast<int>(level.walls.size()));

            if (open) {
                ImGui::Indent();

                for (const Wall& wall : level.walls) {
                    const std::string label = WallHierarchyLabel(wall);
                    if (!matches(label)) continue;

                    ImGui::PushID(static_cast<int>(wall.id));

                    DrawHierarchyTypeIcon(ICON_FA_GRIP_LINES_VERTICAL, "[W]", ImVec4(1.00f, 0.65f, 0.65f, 1.00f));
                    ImGui::SameLine(0.0f, 6.0f);

                    const bool selected = std::ranges::find(selectedWalls, wall.id) != selectedWalls.end();
                    if (ImGui::Selectable(label.c_str(), selected)) {
                        currentState = STATE_MAP;
                        ClearSelectionsExcept(EventOwnerKind::LINE);
                        SelectWall(wall.id);
                    }

                    HierarchyRowDragSource(WALL_REF_PAYLOAD, wall.id, label);

                    ImGui::PopID();
                }

                ImGui::Unindent();
            }
        }

        {
            int entityCount = 0;
            for (Entity& entity : level.entities) if (!entity.HasComponent<ComponentUITransform>()) ++entityCount;

            const bool open = ImGui::CollapsingHeader(Get("editor.hierarchy.entities").c_str());
            DrawCountBadge(entityCount);

            if (open) {
                ImGui::Indent();

                for (Entity& entity : level.entities) {
                    if (entity.HasComponent<ComponentUITransform>()) continue;

                    const std::string label = entity.name + "  (#" + std::to_string(entity.id) + ")";
                    if (!matches(label)) continue;

                    ImGui::PushID(static_cast<int>(entity.id));

                    DrawHierarchyTypeIcon(ICON_FA_CUBE, "[E]", ImVec4(0.70f, 1.00f, 0.70f, 1.00f));
                    ImGui::SameLine(0.0f, 6.0f);

                    const bool selected = std::ranges::find(selectedEntities, entity.id) != selectedEntities.end();
                    if (ImGui::Selectable(label.c_str(), selected)) {
                        currentState = STATE_MAP;
                        ClearSelectionsExcept(EventOwnerKind::ENTITY);
                        SelectEntity(entity.id);
                        editingEntity = !selectedEntities.empty();
                    }

                    HierarchyRowDragSource(ENTITY_REF_PAYLOAD, entity.id, label);

                    ImGui::PopID();
                }

                ImGui::Unindent();
            }
        }

        ImGui::PopStyleVar();
        ImGui::End();
    }

    // ---------------------------------------------------------------------
    // Asset Browser panel - MapEditorUI.cpp's own DrawAssetBrowserPanel()
    // is anonymous-namespace-local there and only ever gets called from
    // DrawEditorUI(), so it never renders while in the UI Editor. This
    // mirrors that function's body closely enough to behave the same,
    // using the same window title and the SAME shared
    // `assetBrowser`/`assetBrowserInitialized` externs. Its window is the
    // UI editor's own (###UIAssetBrowser): drawn here while the map's dock
    // space isn't, the map's one would be pulled out of the map's layout.
    // ---------------------------------------------------------------------

    void DrawUIAssetBrowserPanel() {
        if (!assetBrowserInitialized) {
            assetBrowser.SetRootDirectory(ProjectManager::GetAssetsPath());
            assetBrowserInitialized = true;
        }

        // First shown inside the editor window, along its bottom left (sized
        // to its contents it would stick out, into a window of its own).
        {
            const ImGuiViewport* viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 10.0f, viewport->WorkPos.y + viewport->WorkSize.y * 0.58f), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x * 0.45f, viewport->WorkSize.y * 0.4f), ImGuiCond_FirstUseEver);
        }
        ImGui::Begin((Get("editor.asset_browser") + "###UIAssetBrowser").c_str());

        if (ImGui::Button(Get("editor.asset_browser.refresh").c_str()))
            assetBrowser.Refresh();
        HoverTooltip(Get("editor.tooltip.asset_browser_refresh").c_str());

        ImGui::SameLine();
        ImGui::TextDisabled("%s", Get("editor.asset_browser.hint").c_str());

        ImGui::SameLine();
        assetBrowser.DrawPinFolderButton();

        Spacing();

        assetBrowser.Draw([](const std::string& textureFileName) -> ImTextureID {
            const EditorTextureCache::Texture* texture = GetEditorTexture(textureFileName);
            return texture != nullptr ? texture->imguiID : ImTextureID{};
        });

        ImGui::End();

        assetBrowser.DrawTextEditorWindow(scriptEditorFont);
        assetBrowser.DrawFlipbookEditorWindows();
        assetBrowser.DrawPrefabEditorWindows();
    }

    // ---------------------------------------------------------------------
    // Dockspace
    // ---------------------------------------------------------------------
    // The `position` that puts the pivot of an element with `transform`'s
    // anchors on `canvasPoint`: position is measured from the anchor point
    // (see UISystem::UpdateTransform), and the pivot sits on anchor point + position.
    Vector2 PositionAtCanvasPoint(const ComponentUITransform& transform, const Vector2 canvasPoint) {
        const float width = static_cast<float>(screenWidth);
        const float height = static_cast<float>(screenHeight);
        const Vector2 anchorPoint = {
            (transform.anchorMin.x + transform.anchorMax.x) * 0.5f * width,
            (transform.anchorMin.y + transform.anchorMax.y) * 0.5f * height
        };
        return {canvasPoint.x - anchorPoint.x, canvasPoint.y - anchorPoint.y};
    }

    const Vector2 NEW_UI_ENTITY_SIZE = {100.0f, 100.0f};

    // A new empty UI entity centred on `canvasPoint`, selected.
    void CreateUIEntityAt(const Vector2 canvasPoint) {
        Level& level = LevelManager::CurrentLevel();

        EntitiesSnapshot before = CaptureEntitiesSnapshot();
        const ID id = level.CreateEntity(true);

        if (ComponentUITransform* transform = level.ui_transforms.Get(id)) {
            transform->scale = NEW_UI_ENTITY_SIZE;
            transform->position = PositionAtCanvasPoint(*transform, canvasPoint);
        }

        PushEntitiesUndo(std::move(before), "editor.history.ui_add");
        SelectUIEntity(id);
        uiHasUnsavedChanges = true;
    }

    // Right click on the canvas: create here, and for the element clicked
    // (now selected) duplicate/delete. Opened from HandleUIEditorInput().
    void DrawUICanvasContextMenu() {
        static Vector2 menuCanvasPoint{};
        static bool menuOnElement = false;

        if (ConsumeUICanvasContextMenuRequest(&menuCanvasPoint, &menuOnElement))
            ImGui::OpenPopup("##UICanvasContextMenu");

        if (!ImGui::BeginPopup("##UICanvasContextMenu")) return;

        if (ImGui::MenuItem(Get("editor.ui.context.create_entity").c_str())) CreateUIEntityAt(menuCanvasPoint);

        if (menuOnElement && !selectedUIEntities.empty()) {
            ImGui::Separator();
            if (ImGui::MenuItem(Get("editor.ui.context.duplicate").c_str(), ComboName(COMBO_UI_DUPLICATE).c_str()))
                DuplicateSelectedUIEntities();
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
            spdlog::warn("{} is a world prefab - drop it on the map instead", reference);
            return;
        }

        EntitiesSnapshot before = CaptureEntitiesSnapshot();
        const ID id = Prefab::Instantiate(level, reference);
        if (id == INVALID_ID) return;
        PushEntitiesUndo(std::move(before), "editor.history.ui_place_prefab");

        if (ComponentUITransform* transform = level.ui_transforms.Get(id))
            transform->position = PositionAtCanvasPoint(*transform, canvasPoint);

        SelectUIEntity(id);
        uiHasUnsavedChanges = true;
    }

    // ---------------------------------------------------------------------
    // UI layouts: what the editor edits, new layouts, Paste UI
    // ---------------------------------------------------------------------

    // New layouts go here, under Assets.
    constexpr const char* NEW_UI_LAYOUT_FOLDER = "UI Layouts";

    char newLayoutName[64] = "";
    std::string newLayoutError;

    // Paste UI waits for the next frame: the panel that asks for it is drawn
    // while the layout is the current level.
    std::uint64_t pendingLayoutPaste = 0;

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

        uiHasUnsavedChanges = true;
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
                    SetUIEditedLayout(id);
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

    // The top of the panel: the level's own UI or one of the project's UI
    // layouts, and what can be done with the layout.
    void DrawUILayoutControls() {
        Level& level = EditorLevel();

        SectionHeader(Get("editor.ui.layout.editing").c_str());
        Spacing();

        const std::uint64_t edited = uiEditedLayout;
        std::string preview = edited == 0 ? Get("editor.ui.layout.level_ui") : LayoutLabel(edited);
        if (edited != 0 && UILayouts::IsDirty(edited)) preview += "  *";

        const std::string newLabel = Get("editor.ui.layout.new");
        const float newWidth = ImGui::CalcTextSize(newLabel.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - newWidth - ImGui::GetStyle().ItemSpacing.x));

        if (ImGui::BeginCombo("##UIEditedLayout", preview.c_str())) {
            if (ImGui::Selectable(Get("editor.ui.layout.level_ui").c_str(), edited == 0)) SetUIEditedLayout(0);

            const std::vector<UILayouts::Info>& layouts = UILayouts::List();
            if (!layouts.empty()) ImGui::Separator();

            for (const UILayouts::Info& info : layouts) {
                ImGui::PushID(static_cast<int>(info.id & 0x7FFFFFFF));

                std::string label = info.name;
                if (LevelUsesLayout(level, info.id)) label += "  " + Get("editor.ui.layout.used_marker");
                if (ImGui::Selectable(label.c_str(), info.id == edited)) SetUIEditedLayout(info.id);

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }
        HoverTooltip(Get("editor.tooltip.ui.layout.editing").c_str());

        ImGui::SameLine();
        if (ImGui::Button(newLabel.c_str())) {
            newLayoutName[0] = '\0';
            newLayoutError.clear();
            ImGui::OpenPopup("##NewUILayout");
        }
        HoverTooltip(Get("editor.tooltip.ui.layout.new").c_str());
        DrawNewLayoutPopup();

        if (edited != 0) {
            bool used = LevelUsesLayout(level, edited);
            if (ImGui::Checkbox(Get("editor.ui.layout.use_in_level").c_str(), &used)) {
                std::vector<std::uint64_t>& list = level.worldSettings.uiLayouts;
                if (used) list.push_back(edited);
                else std::erase(list, edited);

                LevelManager::ScopedCurrentLevel levelScope(level);
                MarkUnsavedChanges();
            }
            HoverTooltip(Get("editor.tooltip.ui.layout.use_in_level").c_str());

            if (ImGui::Button(Get("editor.ui.layout.save").c_str())) {
                if (std::string error; UILayouts::Save(edited, &error))
                    ImGuiDrawFunctions::ShowNotification(Get("editor.ui.layout.saved").c_str());
                else ImGuiDrawFunctions::ShowNotification((Get("editor.ui.layout.save_failed") + " " + error).c_str(), true);
            }
            HoverTooltip(Get("editor.tooltip.ui.layout.save").c_str());

            ImGui::SameLine();
            if (ImGui::Button(Get("editor.ui.layout.paste").c_str())) pendingLayoutPaste = edited;
            HoverTooltip(Get("editor.tooltip.ui.layout.paste").c_str());

            ImGui::TextDisabled("%s", Get("editor.ui.layout.links_hint").c_str());
        }

        Spacing();
        ImGui::Separator();
        Spacing();
    }

    void DrawUIEditorDockSpace() {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();

        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);

        constexpr ImGuiWindowFlags flags =
                ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

        ImGui::Begin("##UIEditorDockspaceHost", nullptr, flags);
        ImGui::PopStyleVar(3);

        const ImGuiID dockspaceID = ImGui::GetID("UIEditorDockspace");
        ImGui::DockSpace(dockspaceID, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_PassthruCentralNode);

        // A UI prefab dropped on the canvas: a new instance with its pivot
        // under the cursor.
        std::string droppedPrefab;
        if (AcceptCanvasAssetDrop(dockspaceID, AssetKind::Prefab, droppedPrefab))
            PlaceUIPrefab(droppedPrefab, ScreenToUICanvas(MouseInEditorWindow()));

        ImGui::End();
    }
}

namespace MapEditorInternal {
    using namespace Localisation;

    void MarkUIUnsavedChanges() {
        uiHasUnsavedChanges = true;
    }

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
        lastKnownSelectedUIEntityID = INVALID_ID;
        ResetUIInspectorState();
        uiInspectorEdit = {};
    }

    void OpenUILayoutInEditor(const std::uint64_t layoutID) {
        SetUIEditedLayout(layoutID);
        currentState = STATE_UI;
    }

    UIEditedLevelScope::UIEditedLevelScope() {
        if (Level* layout = UIEditedLayout()) scope.emplace(*layout);
    }

    void HandleUIEditorShortcuts(const bool keyboardBlockedByImgui) {
        if (keyboardBlockedByImgui) return;

        if (GetComboDown(COMBO_SAVE)) SaveLevel();
        if (GetComboDown(COMBO_COMMAND_PALETTE)) CommandPalette::Open();

        // The same mode keys as the map editor.
        if (GetKeyBindDown(KEYBIND_TOGGLE_UI_EDITOR)) currentState = STATE_MAP;
        else if (GetKeyBindDown(KEYBIND_TOGGLE_RUNTIME_EDITOR)) OpenRuntimeEditor();
        else if (GetKeyBindDown(KEYBIND_SAVE_AND_PLAY)) SaveAndPlay();
    }

    void DrawUIEntityInspectorFor(Entity& entity, const std::string& windowTitle, const std::string& idSuffix, bool* open,
                                  const std::function<void()>& drawExtras) {
        static std::unordered_map<std::string, UIEntityInspectorState> statesBySuffix;

        UIEntityInspectorState& state = statesBySuffix[idSuffix];
        state.windowTitle = windowTitle;
        state.allowDelete = false;
        state.drawExtras = drawExtras;

        DrawUIEntityEditor(entity, state, open);

        if (open != nullptr && !*open) statesBySuffix.erase(idSuffix);
    }

    // uiCanvasPan is the canvas-space point at the centre of the screen,
    // exactly like cameraPos is for WorldToScreen/ScreenToWorld - the UI
    // canvas is a full-screen view, not a bounded child panel.
    Vector2 UICanvasToScreen(const Vector2& canvasPos) {
        return {
            (canvasPos.x - uiCanvasPan.x) * uiCanvasZoom + static_cast<float>(screenWidth) * 0.5f,
            (canvasPos.y - uiCanvasPan.y) * uiCanvasZoom + static_cast<float>(screenHeight) * 0.5f
        };
    }

    Vector2 ScreenToUICanvas(const Vector2& screenPos) {
        return {
            (screenPos.x - static_cast<float>(screenWidth) * 0.5f) / uiCanvasZoom + uiCanvasPan.x,
            (screenPos.y - static_cast<float>(screenHeight) * 0.5f) / uiCanvasZoom + uiCanvasPan.y
        };
    }

    void ClearUIUnsavedChanges() {
        uiHasUnsavedChanges = false;
    }

    void DrawUIEditorUI() {
        if (const std::uint64_t paste = std::exchange(pendingLayoutPaste, 0); paste != 0) PasteLayoutIntoLevelUI(paste);

        // Before the dock space, which fills the work area below it.
        DrawEditorMenuBar();

        // From here on the edited UI layout (if any) is the current level;
        // the toolbar, the command palette and the Asset Browser still act
        // on the level.
        UIEditedLevelScope editedScope;

        DrawUIEditorDockSpace();
        {
            LevelManager::ScopedCurrentLevel levelScope(EditorLevel());
            DrawEditorToolbar();
        }
        DrawUICanvasContextMenu();

        {
            LevelManager::ScopedCurrentLevel levelScope(EditorLevel());
            CommandPalette::Draw(KEYSCOPE_UI, [](const KeyBindScope scope) {
                currentState = STATE_MAP;
                if (scope == KEYSCOPE_RUNTIME) OpenRuntimeEditor();
            });
        }

        Level& level = LevelManager::CurrentLevel();

        if (!uiCanvasCentered && screenWidth > 0 && screenHeight > 0) {
            uiCanvasPan = {static_cast<float>(screenWidth) * 0.5f, static_cast<float>(screenHeight) * 0.5f};
            uiCanvasCentered = true;
        }

        // Reset component-editor state on any selection change, regardless
        // of which file caused it (hierarchy click here, canvas click in
        // UIEditorInput.cpp, creation, deletion).
        if (selectedUIEntityID != lastKnownSelectedUIEntityID) {
            ResetUIInspectorState();
            lastKnownSelectedUIEntityID = selectedUIEntityID;
        }

        std::string panelTitle = Get("editor.ui.title");
        if (uiEditedLayout != 0 ? UILayouts::IsDirty(uiEditedLayout) : uiHasUnsavedChanges) panelTitle += "  *";

        ImGui::Begin(panelTitle.c_str());

        DrawUILayoutControls();

        // ---- Canvas view (mirrors the "Mode" toolbar section) ----
        SectionHeader(Get("editor.ui.canvas_view").c_str());
        Spacing();
        DrawUICanvasViewControls();

        Spacing();
        ImGui::Separator();
        Spacing();

        DrawUIArrangeControls();

        // ---- Inspector (mirrors DrawEditorUI()'s own inline call exactly -
        // no header, just separator/spacing around it either side) ----
        DrawSelectedUIEntityInspector(level);

        ImGui::End();

        // ---- Other panels ----
        DrawUIHierarchyPanel(level);
        {
            LevelManager::ScopedCurrentLevel levelScope(EditorLevel());
            DrawUIAssetBrowserPanel();
        }

        // Saved / export messages.
        ImGuiDrawFunctions::DrawNotification(std::min(ImGui::GetIO().DeltaTime, 0.1f));
    }
}

// namespace Editor