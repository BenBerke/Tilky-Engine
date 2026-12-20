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
#include "Headers/Editor/SearchCombo.hpp"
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
        bool closeButton = true; // off in the editor's one Inspector, which always stays open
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
    // hints - not this file's own HoverTooltip, which is for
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

        if (changed) MarkUnsavedChanges();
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

        if (changed) MarkUnsavedChanges();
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
            if (ImGui::DragInt(Get("editor.ui.sprite.draw_order").c_str(), &sprite.drawOrder)) changed = true;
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

        if (changed) MarkUnsavedChanges();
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

        if (changed) MarkUnsavedChanges();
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

                MarkUnsavedChanges();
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
                MarkUnsavedChanges();
                break;
            case PendingChange::Kind::Move:
                MoveUIComponent(pendingChange.componentType, pendingChange.instanceID, pendingChange.newIndex);
                MarkUnsavedChanges();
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
            if (SearchCombo::Begin(Get("component.component").c_str(), names[state.componentToAdd].c_str())) {
                for (int i = 0; i < static_cast<int>(addable.size()); ++i) {
                    const bool isSelected = state.componentToAdd == i;
                    if (SearchCombo::Item(names[i].c_str(), isSelected)) state.componentToAdd = i;
                }
                SearchCombo::End();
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
                MarkUnsavedChanges();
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
        const std::string entityWindowTitle = state.windowTitle.empty() ? Get("editor.ui.entity.title") : state.windowTitle;
        // The flags every inspector has (kInspectorFlags in ImGuiDrawFunctions.cpp).
        if (!ImGui::Begin(entityWindowTitle.c_str(), state.closeButton ? open : nullptr, ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoCollapse)) {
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

        {
            ImGuiDrawFunctions::PrefabField prefabField("enabled");
            bool enabled = entity.HasFlag(Entity::EntityFlag::ENABLED);
            if (ImGui::Checkbox(Get("editor.ui.entity.enabled").c_str(), &enabled)) entity.SetFlag(Entity::EntityFlag::ENABLED, enabled);
            ImGuiDrawFunctions::Tooltip(Get("editor.tooltip.entity.enabled").c_str());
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
        ImGuiDrawFunctions::DrawEntityEventSections(entity, true);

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

        ImGui::EndPopup();
    }

    // ---------------------------------------------------------------------
    // Creating UI entities
    // ---------------------------------------------------------------------

    // The `position` that puts the pivot of an element with `transform`'s
    // anchors on `canvasPoint`: position is measured from the anchor point
    // (see UISystem::UpdateTransform), and the pivot sits on anchor point + position.
    Vector2 PositionAtCanvasPoint(const ComponentUITransform& transform, const Vector2 canvasPoint) {
        const float width = uiPreviewSize.x;
        const float height = uiPreviewSize.y;
        const Vector2 anchorPoint = {
            (transform.anchorMin.x + transform.anchorMax.x) * 0.5f * width,
            (transform.anchorMin.y + transform.anchorMax.y) * 0.5f * height
        };
        return {canvasPoint.x - anchorPoint.x, canvasPoint.y - anchorPoint.y};
    }

    enum class NewUIElement { Image, Text, Button, Empty };

    // A new UI entity centred on `canvasPoint`, with what its kind needs to
    // show up at once, selected. One undo step. `texture` and `size` are for
    // an Image made from a dropped texture.
    void CreateUIEntityAt(const NewUIElement kind, const Vector2 canvasPoint, const std::string& texture = {},
                          const std::optional<Vector2> size = std::nullopt) {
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
                    // Text has no alignment, it starts at the top-left corner:
                    // the size that puts this label in the middle.
                    newSize = {170.0f, 85.0f};
                    // Dark enough for the white label to be read on. The
                    // button's state colours multiply it.
                    if (ComponentUISprite* sprite = entity->AddComponent<ComponentUISprite>()) sprite->color = {0.20f, 0.38f, 0.62f, 1.0f};
                    if (ComponentUIButton* button = entity->AddComponent<ComponentUIButton>()) DefaultAssets::ApplyTo(*button);
                    addText("Button");
                    break;
                case NewUIElement::Empty:
                    entity->name = "UI Entity";
                    break;
            }
        }

        if (ComponentUITransform* transform = level.ui_transforms.Get(id)) {
            transform->scale = size.value_or(newSize);
            transform->position = PositionAtCanvasPoint(*transform, canvasPoint);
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
            const float fit = std::min({1.0f, uiPreviewSize.x / width, uiPreviewSize.y / height});
            size = Vector2{width * fit, height * fit};
        }

        CreateUIEntityAt(NewUIElement::Image, canvasPoint, texture, size);
    }

    // The kinds, in the + Add menu and the canvas's right-click menu.
    void DrawCreateMenuItems(const Vector2 canvasPoint) {
        struct Kind {
            const char* labelKey;
            const char* tooltipKey;
            NewUIElement element;
        };
        constexpr Kind kinds[] = {
            {"editor.ui.create.image", "editor.ui.create.tooltip.image", NewUIElement::Image},
            {"editor.ui.create.text", "editor.ui.create.tooltip.text", NewUIElement::Text},
            {"editor.ui.create.button", "editor.ui.create.tooltip.button", NewUIElement::Button},
            {"editor.ui.create.empty", "editor.ui.create.tooltip.empty", NewUIElement::Empty},
        };

        for (const Kind& kind : kinds) {
            if (ImGui::MenuItem(Get(kind.labelKey).c_str())) CreateUIEntityAt(kind.element, canvasPoint);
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
        lastKnownSelectedUIEntityID = INVALID_ID;
        ResetUIInspectorState();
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
        ResetUIInspectorState();
        uiInspectorEdit = {};
    }

    void DrawUISelectionInspector(const std::string& windowTitle) {
        UIEditedLevelScope editedScope;
        Level& level = LevelManager::CurrentLevel();

        Entity* entity = level.GetEntity(selectedUIEntityID);
        if (entity == nullptr) {
            SelectUIEntity(INVALID_ID);
            ResetUIInspectorState();
            return;
        }

        // Whatever changed the selection: a click in the hierarchy or on the
        // canvas, a new entity, undo.
        if (selectedUIEntityID != lastKnownSelectedUIEntityID) {
            ResetUIInspectorState();
            lastKnownSelectedUIEntityID = selectedUIEntityID;
        }

        uiEntityInspectorState.windowTitle = windowTitle;
        uiEntityInspectorState.closeButton = false;

        BeginInspectorEdit(level, uiInspectorEdit, entity->id);

        bool windowOpen = true;
        if (DrawUIEntityEditor(*entity, uiEntityInspectorState, &windowOpen)) {
            const ID idToDelete = entity->id;
            PushEntitiesUndo(CaptureEntitiesSnapshot(), "editor.history.ui_delete");
            ToggleUIEntitySelection(idToDelete);
            ResetUIInspectorState();
            level.DestroyEntity(idToDelete);
            return;
        }

        RecordInspectorEdit(level, uiInspectorEdit);

        if (!windowOpen) {
            SelectUIEntity(INVALID_ID);
            ResetUIInspectorState();
        }
    }

    void DrawUIHierarchySection(const std::function<bool(const std::string&)>& matches) {
        UIEditedLevelScope editedScope;
        Level& level = LevelManager::CurrentLevel();

        int count = 0;
        for (Entity& entity : level.entities) if (entity.HasComponent<ComponentUITransform>()) ++count;

        // Which UI the rows are from: the one open in the UI panel.
        const std::string title = Get("editor.hierarchy.ui_entities") + ": " +
                                  (uiEditedLayout == 0 ? Get("editor.ui.layout.level_ui") : LayoutLabel(uiEditedLayout));

        const bool open = ImGui::CollapsingHeader((title + "###HierarchyUIEntities").c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        DrawCountBadge(count);
        if (!open) return;

        ImGui::Indent();

        if (count == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            ImGui::TextWrapped("%s", Get("editor.ui.hierarchy.empty").c_str());
            ImGui::PopStyleColor();
        }

        ID entityPendingDelete = INVALID_ID;

        for (Entity& entity : level.entities) {
            if (!entity.HasComponent<ComponentUITransform>()) continue;

            const std::string label = (entity.name.empty() ? Get("editor.ui.hierarchy.unnamed") : entity.name) +
                                      "  (#" + std::to_string(entity.id) + ")";
            if (!matches(label)) continue;

            ImGui::PushID(static_cast<int>(entity.id));

            const bool hasText = entity.HasComponent<ComponentUIText>();
            const bool hasSprite = entity.HasComponent<ComponentUISprite>();

            DrawHierarchyTypeIcon(
                hasText && hasSprite ? ICON_FA_LAYER_GROUP : hasText ? ICON_FA_FONT : hasSprite ? ICON_FA_IMAGE : ICON_FA_SQUARE,
                hasText && hasSprite ? "[T+S]" : hasText ? "[T]" : hasSprite ? "[S]" : "[UI]",
                ImVec4(0.95f, 0.80f, 1.00f, 1.00f)
            );
            ImGui::SameLine(0.0f, 6.0f);

            if (ImGui::Selectable(label.c_str(), IsUIEntitySelected(entity.id), ImGuiSelectableFlags_AllowDoubleClick)) {
                if (GetKeyBind(KEYBIND_UI_ADD_TO_SELECTION)) ToggleUIEntitySelection(entity.id);
                else SelectUIEntity(entity.id);

                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    ShowUIPanel();
                    FrameUISelection();
                }
            }
            HoverTooltip(FormatKeyBinds(Get("editor.ui.hierarchy.tooltip_entity")).c_str());

            // Dropped on the Asset Browser it becomes a prefab, which looks
            // the entity up in the open level.
            if (uiEditedLayout == 0) HierarchyRowDragSource(ENTITY_REF_PAYLOAD, entity.id, label);

            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem(Get("editor.delete").c_str())) entityPendingDelete = entity.id;

                ImGui::Separator();

                if (ImGui::MenuItem(Get("common.copy_id").c_str())) {
                    ImGui::SetClipboardText(std::to_string(entity.id).c_str());
                    ImGuiDrawFunctions::ShowNotification(Get("editor.notification.entity_id_copied").c_str());
                }

                ImGui::EndPopup();
            }

            ImGui::PopID();
        }

        ImGui::Unindent();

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
