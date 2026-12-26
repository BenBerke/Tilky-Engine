#include "Headers/UITextLayout.hpp"

#include <algorithm>
#include <cmath>

#include "Headers/Objects/Components.hpp"
#include "Headers/Runtime/Renderer/IRenderer.hpp"

namespace {
    // Between the rectangle's edges and the text, in pixels at the UI Reference Height.
    constexpr float PADDING = 8.0f;

    // A paragraph's words and how wide each is. Characters aren't kerned, so
    // a line is as wide as its words and the spaces between them.
    struct Words {
        std::vector<std::string> words;
        std::vector<float> widths;
    };

    struct Measured {
        std::vector<Words> paragraphs; // split at each new line
        float spaceWidth = 0.0f;
    };

    Measured Measure(IRenderer& renderer, const std::string& text, const std::string& font, const float pixelSize) {
        Measured measured;
        measured.spaceWidth = renderer.MeasureTextLine(font, pixelSize, " ");

        size_t start = 0;
        while (true) {
            const size_t end = std::min(text.find('\n', start), text.size());

            Words paragraph;
            size_t wordStart = start;
            while (wordStart <= end) {
                const size_t wordEnd = std::min(text.find(' ', wordStart), end);
                paragraph.words.push_back(text.substr(wordStart, wordEnd - wordStart));
                paragraph.widths.push_back(renderer.MeasureTextLine(font, pixelSize, paragraph.words.back()));
                wordStart = wordEnd + 1;
            }
            measured.paragraphs.push_back(std::move(paragraph));

            if (end == text.size()) break;
            start = end + 1;
        }

        return measured;
    }

    struct Wrapped {
        std::vector<std::string> lines;
        float width = 0.0f; // the widest line
    };

    // With every width times `scale`: what it would be at another size.
    Wrapped Wrap(const Measured& measured, const float wrapWidth, const float scale = 1.0f) {
        Wrapped wrapped;

        for (const Words& paragraph : measured.paragraphs) {
            std::string line;
            float width = 0.0f;

            for (size_t i = 0; i < paragraph.words.size(); ++i) {
                const std::string& word = paragraph.words[i];

                if (i == 0) {
                    line = word;
                    width = paragraph.widths[i] * scale;
                    continue;
                }

                const float longer = width + (measured.spaceWidth + paragraph.widths[i]) * scale;
                if (wrapWidth > 0.0f && !line.empty() && longer > wrapWidth) {
                    wrapped.width = std::max(wrapped.width, width);
                    wrapped.lines.push_back(std::move(line));
                    line = word;
                    width = paragraph.widths[i] * scale;
                }
                else {
                    line += " " + word;
                    width = longer;
                }
            }

            wrapped.width = std::max(wrapped.width, width);
            wrapped.lines.push_back(std::move(line));
        }

        return wrapped;
    }
}

namespace UITextLayout {
    std::vector<std::string> WrapLines(IRenderer& renderer, const std::string& text, const std::string& font,
                                       const float pixelSize, const float wrapWidth) {
        return Wrap(Measure(renderer, text, font, pixelSize), wrapWidth).lines;
    }

    Layout LayOut(IRenderer& renderer, const ComponentUIText& text, const std::string& shown, const Vector2& size, const float scale) {
        Layout layout;
        layout.scale = scale;
        layout.pixelSize = text.fontSize * scale;
        layout.alignX = text.alignX == UITextAlignX::LEFT ? 0.0f : text.alignX == UITextAlignX::CENTER ? 0.5f : 1.0f;
        if (shown.empty() || !(layout.pixelSize > 0.0f)) return layout;

        const float padding = PADDING * scale;
        const Vector2 room = {size.x - padding * 2.0f, size.y - padding * 2.0f};
        const float wrapWidth = text.wordWrap ? std::max(room.x, 1.0f) : 0.0f;

        if (text.shrinkToFit && room.x > 0.0f && room.y > 0.0f) {
            // Whole sizes only, as they're drawn. Picked from the widths at
            // the full size, so trying sizes makes no glyphs, then checked
            // at the real one: widths don't shrink perfectly evenly.
            const float full = std::max(1.0f, std::round(layout.pixelSize));
            const Measured measured = Measure(renderer, shown, text.font, full);
            const float fullLineHeight = renderer.GetFontMetrics(text.font, full).lineHeight;

            const auto seemsToFit = [&](const float pixels) {
                const Wrapped wrapped = Wrap(measured, wrapWidth, pixels / full);
                return wrapped.width <= room.x && static_cast<float>(wrapped.lines.size()) * fullLineHeight * pixels / full <= room.y;
            };

            float low = 1.0f, high = full;
            if (seemsToFit(full)) low = full;
            else while (high - low > 1.0f) {
                const float middle = std::floor((low + high) * 0.5f);
                if (seemsToFit(middle)) low = middle;
                else high = middle;
            }

            for (int attempt = 0; attempt < 8 && low > 1.0f; ++attempt) {
                const Wrapped wrapped = Wrap(Measure(renderer, shown, text.font, low), wrapWidth);
                const float height = static_cast<float>(wrapped.lines.size()) * renderer.GetFontMetrics(text.font, low).lineHeight;
                if (wrapped.width <= room.x && height <= room.y) break;
                low -= 1.0f;
            }

            layout.pixelSize = std::min(low, full);
        }

        const IRenderer::FontMetrics metrics = renderer.GetFontMetrics(text.font, layout.pixelSize);
        std::vector<std::string> lines = WrapLines(renderer, shown, text.font, layout.pixelSize, wrapWidth);

        const float height = static_cast<float>(lines.size()) * metrics.lineHeight;
        // Whole pixels: text between two is blurred.
        const float x = text.alignX == UITextAlignX::LEFT ? padding : std::round(text.alignX == UITextAlignX::CENTER ? size.x * 0.5f : size.x - padding);
        const float top = text.alignY == UITextAlignY::TOP ? padding
                        : std::round(text.alignY == UITextAlignY::MIDDLE ? (size.y - height) * 0.5f : size.y - padding - height);

        layout.lines.reserve(lines.size());
        for (size_t i = 0; i < lines.size(); ++i)
            layout.lines.push_back({std::move(lines[i]), {x, top + metrics.ascender + metrics.lineHeight * static_cast<float>(i)}});

        return layout;
    }

    std::vector<Vector2> OutlineOffsets(const float thickness) {
        std::vector<Vector2> offsets;
        if (!(thickness > 0.0f)) return offsets;

        const int copies = std::clamp(static_cast<int>(std::ceil(thickness * 3.0f)), 8, 32);
        for (int k = 0; k < copies; ++k) {
            const float angle = 6.2831853f * static_cast<float>(k) / static_cast<float>(copies);
            offsets.push_back({std::cos(angle) * thickness, std::sin(angle) * thickness});
        }
        return offsets;
    }

    void ForEachCopy(const Layout& layout, const ComponentUIText& text, const float opacity,
                     const std::function<void(const Line& line, const Vector2& offset, const Vector4& color)>& draw) {
        const float alpha = text.color.w * opacity;
        if (!(alpha > 0.0f)) return;

        const auto faded = [alpha](const Vector4& color) { return Vector4{color.x, color.y, color.z, color.w * alpha}; };

        if (text.shadow)
            for (const Line& line : layout.lines)
                draw(line, {text.shadowOffset.x * layout.scale, text.shadowOffset.y * layout.scale}, faded(text.shadowColor));

        if (text.outline) {
            const std::vector<Vector2> offsets = OutlineOffsets(text.outlineThickness * layout.scale);
            for (const Line& line : layout.lines)
                for (const Vector2& offset : offsets) draw(line, offset, faded(text.outlineColor));
        }

        for (const Line& line : layout.lines) draw(line, {0.0f, 0.0f}, {text.color.x, text.color.y, text.color.z, alpha});
    }
}
