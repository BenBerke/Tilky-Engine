//
// How a UI design (EditorStyle.hpp) draws the frames of buttons, fields and
// section headers. ImGui's own style only knows a flat, rounded box.
//
// CMakeLists.txt compiles imgui_widgets.cpp with RenderFrame and a few
// others renamed to TilkyRenderFrame etc. (EditorFrames.cpp), so every ImGui widget goes through here
// and the imgui submodule stays unmodified.
//

#ifndef TILKY_ENGINE_EDITORFRAMES_HPP
#define TILKY_ENGINE_EDITORFRAMES_HPP

#include "imgui.h"

namespace EditorFrames {
    enum class Look {
        Flat,  // ImGui's own frames, untouched
        Bevel, // raised buttons, sunken fields
        Smooth, // flat and rounded like ImGui's, with the section headers below
        Keys    // buttons like keyboard keys, underlined section titles, cream tabs and rows
    };

    struct Shapes {
        Look look = Look::Flat;

        // Bevel: thickness of the edges, and their colours. Drawn over the
        // frame's own colour, so they are see-through white and black.
        float edge = 1.0f;
        ImVec4 light = ImVec4(1.0f, 1.0f, 1.0f, 0.12f);
        ImVec4 dark = ImVec4(0.0f, 0.0f, 0.0f, 0.40f);

        // Keys: height of the lip under a button.
        float lip = 2.0f;

        // Section headers: a neutral bar with a coloured strip on its left.
        // Keys: only the bar, without a strip.
        ImVec4 header;
        ImVec4 headerHovered;
        ImVec4 headerActive;
        ImVec4 strip;
        float stripWidth = 4.0f;

        // Tabs, section titles and numbers in `monoFont`.
        bool mono = false;

        // Keys: what is open or selected is a solid light block with dark
        // text (`ink`). The tabs' blocks are the style's tab colours.
        ImVec4 block;
        ImVec4 blockHovered;
        ImVec4 ink;

        // Keys: section titles, and the lines under section and component headers.
        ImVec4 title;
        ImVec4 rule;
        ImVec4 ruleQuiet;
    };

    // The shapes of the design applied last.
    inline Shapes shapes;

    // The next button is drawn pushed in (the selected one of a group).
    inline bool nextButtonPressed = false;

    // The font of designs with `mono`. Set by the editor, which
    // owns it; other ImGui contexts never use it.
    inline ImFont* monoFont = nullptr;

    // For titles drawn by hand: the design's title font (when it has one and
    // the font has every letter of `text`) and colour. Pop only if it pushed.
    bool PushTitleFont(const char* text);
    ImU32 TitleColor();

    // A button's frame, for widgets that draw their own box.
    void DrawButton(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, ImU32 fill, float rounding, bool pressed = false);
}

#endif //TILKY_ENGINE_EDITORFRAMES_HPP
