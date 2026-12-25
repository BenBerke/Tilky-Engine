// Part of the imgui library target, not of the editor: imgui_widgets.cpp calls it.
#include "../../../Headers/Editor/Widgets/EditorFrames.hpp"

#include "imgui_internal.h"

#include <cstring>

namespace {
    using namespace EditorFrames;

    void DrawEdges(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, const bool raised) {
        const float e = shapes.edge;
        if (max.x - min.x < e * 2.0f || max.y - min.y < e * 2.0f) return;

        // GetColorU32 applies the current alpha, so disabled widgets fade.
        const ImU32 topLeft = ImGui::GetColorU32(raised ? shapes.light : shapes.dark);
        const ImU32 bottomRight = ImGui::GetColorU32(raised ? shapes.dark : shapes.light);

        // One pixel at a time, so thick edges meet in a diagonal.
        for (float i = 0.0f; i < e; i += 1.0f) {
            const ImVec2 a(min.x + i, min.y + i);
            const ImVec2 b(max.x - i, max.y - i);
            drawList->AddRectFilled(a, ImVec2(b.x - 1.0f, a.y + 1.0f), topLeft);
            drawList->AddRectFilled(ImVec2(a.x, a.y + 1.0f), ImVec2(a.x + 1.0f, b.y - 1.0f), topLeft);
            drawList->AddRectFilled(ImVec2(a.x, b.y - 1.0f), b, bottomRight);
            drawList->AddRectFilled(ImVec2(b.x - 1.0f, a.y), ImVec2(b.x, b.y - 1.0f), bottomRight);
        }
    }

    // The colour, darkened (amount < 1) or lightened (amount > 1).
    ImU32 Scaled(const ImU32 color, const float amount) {
        ImVec4 c = ImGui::ColorConvertU32ToFloat4(color);
        c.x = ImMin(c.x * amount, 1.0f);
        c.y = ImMin(c.y * amount, 1.0f);
        c.z = ImMin(c.z * amount, 1.0f);
        return ImGui::ColorConvertFloat4ToU32(c);
    }

    void DrawKey(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, const ImU32 fill, const float rounding, const bool pressed) {
        if (pressed) {
            // Pushed down: no lip.
            drawList->AddRectFilled(min, max, fill, rounding);
            return;
        }

        drawList->AddRectFilled(min, max, Scaled(fill, 0.22f), rounding);
        drawList->AddRectFilled(min, ImVec2(max.x, max.y - shapes.lip), fill, rounding);
    }

    void DrawHeader(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, const ImU32 fill, const float rounding, const bool strip) {
        // The bevelled designs are square: rounding is 0 there.
        drawList->AddRectFilled(min, max, fill, rounding);
        if (shapes.look == Look::Bevel) DrawEdges(drawList, min, max, true);

        if (strip)
            drawList->AddRectFilled(min, ImVec2(min.x + shapes.stripWidth, max.y), ImGui::GetColorU32(shapes.strip),
                                    rounding, ImDrawFlags_RoundCornersLeft);
    }

    // Tabs and numbers, relative to the text around them: about as wide as
    // the normal font.
    constexpr float SMALL_MONO = 0.92f;

    // Inside Selectable() of a selected row.
    bool inSelectedRow = false;

    // Whether this text can be drawn in the mono font: the design wants it,
    // the font belongs to this context and has all the letters.
    bool CanUseMono(const char* text, const char* end = nullptr) {
        if (!shapes.mono || monoFont == nullptr || monoFont->OwnerAtlas != ImGui::GetIO().Fonts) return false;

        if (end == nullptr) end = ImGui::FindRenderedTextEnd(text);
        while (text < end) {
            if (static_cast<unsigned char>(*text) < 0x80) {
                ++text;
                continue;
            }
            unsigned int c = 0;
            text += ImTextCharFromUtf8(&c, text, end);
            if (!monoFont->IsGlyphInFont(static_cast<ImWchar>(c))) return false;
        }
        return true;
    }

    void PushMono(const float scale) { ImGui::PushFont(monoFont, GImGui->FontSizeBase * scale); }

    // The tab with this label in the tab bar being drawn, or null.
    const ImGuiTabItem* FindTab(const char* label) {
        ImGuiTabBar* tabBar = GImGui->CurrentTabBar;
        if (!shapes.mono || tabBar == nullptr) return nullptr;

        for (const ImGuiTabItem& tab : tabBar->Tabs) {
            if (tab.Window == nullptr && tab.NameOffset < 0) continue;
            const char* name = ImGui::TabBarGetTabName(tabBar, const_cast<ImGuiTabItem*>(&tab));
            if (name == label || std::strcmp(name, label) == 0) return &tab;
        }
        return nullptr;
    }

    bool IsAnyOf(const ImU32 color, const ImGuiCol a, const ImGuiCol b, const ImGuiCol c) {
        return color == ImGui::GetColorU32(a) || color == ImGui::GetColorU32(b) || color == ImGui::GetColorU32(c);
    }
}

namespace EditorFrames {
    bool PushTitleFont(const char* text) {
        if (!CanUseMono(text)) return false;
        PushMono(1.0f);
        return true;
    }

    ImU32 TitleColor() {
        return shapes.look == Look::Keys ? ImGui::GetColorU32(shapes.title) : ImGui::GetColorU32(ImGuiCol_Text);
    }

    void DrawButton(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, const ImU32 fill, const float rounding, const bool pressed) {
        // Frameless icon buttons stay frameless.
        if ((fill & IM_COL32_A_MASK) == 0) return;

        switch (shapes.look) {
            case Look::Flat:
            case Look::Smooth:
                drawList->AddRectFilled(min, max, fill, rounding);
                break;
            case Look::Bevel:
                drawList->AddRectFilled(min, max, fill);
                DrawEdges(drawList, min, max, !pressed);
                break;
            case Look::Keys:
                DrawKey(drawList, min, max, fill, rounding, pressed);
                break;
        }
    }
}

namespace ImGui {
    void TilkyRenderFrame(ImVec2 min, ImVec2 max, ImU32 fill, bool borders, float rounding);
    void TilkyRenderFrameBorder(ImVec2 min, ImVec2 max, float rounding);

    // ImGui passes only a colour, so what is being drawn is told by which of
    // the current style colours it is. Pushed colours are still pushed here,
    // so red or accent buttons are recognised too.
    void TilkyRenderFrame(const ImVec2 min, const ImVec2 max, const ImU32 fill, const bool borders, const float rounding) {
        if (inSelectedRow) {
            GetWindowDrawList()->AddRectFilled(min, max, GetColorU32(fill == GetColorU32(ImGuiCol_Header) ? shapes.block : shapes.blockHovered), 3.0f);
            return;
        }

        // Without borders: list rows, and sliders (TilkyRenderFrameBorder follows).
        if (shapes.look == Look::Flat || !borders) {
            RenderFrame(min, max, fill, borders, rounding);
            return;
        }

        ImDrawList* drawList = GetWindowDrawList();

        if (IsAnyOf(fill, ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive)) {
            // Component headers use the field colours (PushQuietHeaderStyle):
            // no strip, so sections stand out from them.
            const bool quiet = GetColorU32(ImGuiCol_Header) == GetColorU32(ImGuiCol_FrameBg);
            const ImVec4& color = fill == GetColorU32(ImGuiCol_HeaderActive) ? shapes.headerActive
                                : fill == GetColorU32(ImGuiCol_HeaderHovered) ? shapes.headerHovered : shapes.header;

            if (shapes.look == Look::Keys) {
                // A bar with a line under it; component headers are darker.
                const ImU32 bar = quiet ? Scaled(GetColorU32(color), 0.76f) : GetColorU32(color);
                drawList->AddRectFilled(min, max, bar, rounding, ImDrawFlags_RoundCornersTop);
                drawList->AddRectFilled(ImVec2(min.x, max.y - 1.0f), max, GetColorU32(quiet ? shapes.ruleQuiet : shapes.rule));
                return;
            }

            DrawHeader(drawList, min, max, quiet ? fill : GetColorU32(color), rounding, !quiet);
            return;
        }

        if (IsAnyOf(fill, ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive)) {
            const bool pressed = nextButtonPressed || fill == GetColorU32(ImGuiCol_ButtonActive);
            nextButtonPressed = false;
            DrawButton(drawList, min, max, fill, rounding, pressed);
            return;
        }

        drawList->AddRectFilled(min, max, fill, rounding);
        TilkyRenderFrameBorder(min, max, rounding);
    }

    void TilkyRenderFrameBorder(const ImVec2 min, const ImVec2 max, const float rounding) {
        switch (shapes.look) {
            case Look::Flat:
            case Look::Smooth:
                RenderFrameBorder(min, max, rounding);
                break;
            case Look::Bevel:
                // A dropdown given the button colours is drawn as a button.
                DrawEdges(GetWindowDrawList(), min, max, GetColorU32(ImGuiCol_FrameBg) == GetColorU32(ImGuiCol_Button));
                break;
            case Look::Keys: {
                ImDrawList* drawList = GetWindowDrawList();
                if (GetColorU32(ImGuiCol_FrameBg) == GetColorU32(ImGuiCol_Button))
                    drawList->AddRectFilled(ImVec2(min.x, max.y - shapes.lip), max, GetColorU32(shapes.dark), rounding, ImDrawFlags_RoundCornersBottom);
                else // a shadow along the top, between the round corners
                    drawList->AddRectFilled(ImVec2(min.x + rounding, min.y), ImVec2(max.x - rounding, min.y + 1.0f), GetColorU32(shapes.dark));
                break;
            }
        }
    }

    // ---- Text ---------------------------------------------------------------
    // The functions below stand in for ImGui's own of the same name. The
    // Tilky* ones without a body here are ImGui's, renamed by CMakeLists.txt.

    bool TilkySelectable(const char* label, bool selected, ImGuiSelectableFlags flags, const ImVec2& size);
    bool TilkyCollapsingHeader(const char* label, ImGuiTreeNodeFlags flags);
    bool TilkyCollapsingHeader(const char* label, bool* visible, ImGuiTreeNodeFlags flags);
    void TilkySeparatorText(const char* label);

    void TilkyRenderTextClipped(const ImVec2& min, const ImVec2& max, const char* text, const char* end, const ImVec2* size, const ImVec2& align, const ImRect* clip);
    void TilkyRenderTextEllipsis(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, float ellipsisMax, const char* text, const char* end, const ImVec2* size);
    ImVec2 TilkyCalcTextSize(const char* text, const char* end, bool hideAfterHash, float wrapWidth);

    void TilkyRenderTextClipped(const ImVec2& min, const ImVec2& max, const char* text, const char* end, const ImVec2* size, const ImVec2& align, const ImRect* clip) {
        if (inSelectedRow) {
            PushStyleColor(ImGuiCol_Text, shapes.ink);
            RenderTextClipped(min, max, text, end, size, align, clip);
            PopStyleColor();
            return;
        }

        // Only the values of drag fields and sliders are centred like this.
        const bool number = size == nullptr && clip == nullptr && align.x == 0.5f && align.y == 0.5f;
        const bool mono = number && CanUseMono(text, end);
        if (mono) PushMono(SMALL_MONO);
        RenderTextClipped(min, max, text, end, size, align, clip);
        if (mono) PopFont();
    }

    // Called for the labels of tabs (and of SeparatorText).
    void TilkyRenderTextEllipsis(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, const float ellipsisMax, const char* text, const char* end, const ImVec2* size) {
        const ImGuiContext& g = *GImGui;
        const ImGuiTabItem* tab = FindTab(text);
        if (tab == nullptr || !g.CurrentTabBar->BarRect.Contains(min)) {
            RenderTextEllipsis(drawList, min, max, ellipsisMax, text, end, size);
            return;
        }

        // The tabs ImGui gives one of the light tab colours.
        const bool light = shapes.look == Look::Keys && (tab->ID == g.CurrentTabBar->VisibleTabId || g.HoveredId == tab->ID || g.ActiveId == tab->ID);

        if (light) {
            // ImGui has already drawn the X, in the light text colour.
            const float labelEnd = min.x + tab->Width - g.CurrentTabBar->FramePadding.x * 2.0f;
            const ImRect button(ImVec2(labelEnd - g.FontSize, min.y), ImVec2(labelEnd, min.y + g.FontSize));
            const bool unsavedDot = (tab->Flags & ImGuiTabItemFlags_UnsavedDocument) && g.HoveredId != tab->ID;
            if (labelEnd - max.x > 1.0f && !unsavedDot && !button.Contains(g.IO.MousePos)) {
                const float x = button.GetCenter().x - 0.5f;
                const float y = button.GetCenter().y - 0.5f;
                const float extent = g.FontSize * 0.5f * 0.7071f - 1.0f;
                const ImU32 color = GetColorU32(shapes.ink);
                drawList->AddLine(ImVec2(x + extent, y + extent), ImVec2(x - extent, y - extent), color, 1.5f);
                drawList->AddLine(ImVec2(x + extent, y - extent), ImVec2(x - extent, y + extent), color, 1.5f);
            }
            PushStyleColor(ImGuiCol_Text, shapes.ink);
        }

        if (CanUseMono(text, end)) {
            const float drop = ImFloor(g.FontSize * (1.0f - SMALL_MONO) * 0.5f);
            PushMono(SMALL_MONO);
            const ImVec2 monoSize = CalcTextSize(text, end, false);
            RenderTextEllipsis(drawList, ImVec2(min.x, min.y + drop), max, ellipsisMax, text, end, &monoSize);
            PopFont();
        }
        else RenderTextEllipsis(drawList, min, max, ellipsisMax, text, end, size);

        if (light) PopStyleColor();
    }

    ImVec2 TilkyCalcTextSize(const char* text, const char* end, const bool hideAfterHash, const float wrapWidth) {
        // How wide a tab gets. The height stays, so tab bars don't shrink.
        if (hideAfterHash && end == nullptr && FindTab(text) != nullptr && CanUseMono(text)) {
            const float height = CalcTextSize(text, end, hideAfterHash, wrapWidth).y;
            PushMono(SMALL_MONO);
            const float width = CalcTextSize(text, end, hideAfterHash, wrapWidth).x;
            PopFont();
            return ImVec2(width, height);
        }
        return CalcTextSize(text, end, hideAfterHash, wrapWidth);
    }

    bool Selectable(const char* label, const bool selected, const ImGuiSelectableFlags flags, const ImVec2& size) {
        // Rows without a label have their text drawn over them by the caller,
        // in light colours: those keep the normal selection colour.
        const bool hidden = label[0] == '#' && label[1] == '#';
        inSelectedRow = shapes.look == Look::Keys && selected && !hidden;
        const bool pressed = TilkySelectable(label, selected, flags, size);
        inSelectedRow = false;
        return pressed;
    }

    bool Selectable(const char* label, bool* selected, const ImGuiSelectableFlags flags, const ImVec2& size) {
        if (!Selectable(label, *selected, flags, size)) return false;
        *selected = !*selected;
        return true;
    }

    bool CollapsingHeader(const char* label, const ImGuiTreeNodeFlags flags) { return CollapsingHeader(label, nullptr, flags); }

    bool CollapsingHeader(const char* label, bool* visible, const ImGuiTreeNodeFlags flags) {
        const bool mono = PushTitleFont(label);
        PushStyleColor(ImGuiCol_Text, TitleColor());
        const bool open = TilkyCollapsingHeader(label, visible, flags);
        PopStyleColor();
        if (mono) PopFont();
        return open;
    }

    void SeparatorText(const char* label) {
        const bool mono = CanUseMono(label);
        if (mono) PushMono(SMALL_MONO);
        TilkySeparatorText(label);
        if (mono) PopFont();
    }
}
