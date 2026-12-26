#ifndef TILKY_ENGINE_UITEXTLAYOUT_HPP
#define TILKY_ENGINE_UITEXTLAYOUT_HPP

#include <functional>
#include <string>
#include <vector>

#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector4.hpp"

class IRenderer;
struct ComponentUIText;

/// Where a UI Text's lines go in its rectangle: alignment, word wrap and
/// shrink to fit. The game and the UI panel's canvas both draw from it.
namespace UITextLayout {
    struct Line {
        std::string text;
        // The baseline's point at the line's left end, middle or right end
        // (by `alignX`: 0, 0.5, 1), from the rectangle's top left.
        Vector2 anchor;
    };

    struct Layout {
        std::vector<Line> lines;
        float pixelSize = 0.0f; // the font size it's drawn at
        float alignX = 0.0f;
        float scale = 1.0f; // of the shadow's offset and the outline's thickness
    };

    // `shown`: what the label says (Level::ShownUIText). `size`: its
    // rectangle in pixels. `scale`: UISystem::TextScale.
    [[nodiscard]] Layout LayOut(IRenderer& renderer, const ComponentUIText& text, const std::string& shown,
                                const Vector2& size, float scale);

    // `text` split into the lines it's drawn as: at its '\n's, and between
    // words wherever a line would get wider than `wrapWidth` (0 = never). A
    // single word wider than that keeps a line to itself.
    [[nodiscard]] std::vector<std::string> WrapLines(IRenderer& renderer, const std::string& text, const std::string& font,
                                                     float pixelSize, float wrapWidth);

    // Where the copies that make an outline this thick go around the text:
    // enough of them that thick outlines stay round.
    [[nodiscard]] std::vector<Vector2> OutlineOffsets(float thickness);

    // Calls draw(line, offset, color) for every copy of every line, bottom
    // first: the shadow, the outline, then the text itself. `offset` is in
    // pixels. `opacity` multiplies every colour's alpha.
    void ForEachCopy(const Layout& layout, const ComponentUIText& text, float opacity,
                     const std::function<void(const Line& line, const Vector2& offset, const Vector4& color)>& draw);
}

#endif
