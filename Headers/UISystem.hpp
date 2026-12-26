//
// Created by berke on 5/22/2026.
//

#ifndef TILKY_ENGINE_UISYSTEM_HPP
#define TILKY_ENGINE_UISYSTEM_HPP

#include <algorithm>
#include <cstddef>
#include <vector>

#include "Headers/Math/Vector/Vector2.hpp"
#include "Objects/Components.hpp"
#include "Objects/Level.hpp"

namespace UISystem {
    constexpr float DEFAULT_UI_SIZE = 5.0f;

    // What a UI Transform's anchors are fractions of: the screen, or its
    // parent's rectangle with the parent's rotation (degrees, around the
    // rectangle's centre) and opacity.
    struct ParentRect {
        Vector2 position = {0.0f, 0.0f}; // top-left, before the rotation
        Vector2 size = {0.0f, 0.0f};
        float rotation = 0.0f;
        float opacity = 1.0f;

        [[nodiscard]] Vector2 Center() const { return {position.x + size.x * 0.5f, position.y + size.y * 0.5f}; }
    };

    // `point` turned by `degrees` around `center`, the way the UI is drawn.
    [[nodiscard]] Vector2 RotateAround(const Vector2& point, const Vector2& center, float degrees);

    // The rectangle's centre. The rotation turns it around this point.
    [[nodiscard]] Vector2 CenterOf(const ComponentUITransform& transform);

    // What position and size are multiplied by on a screen this tall: its
    // height / the UI Reference Height, or 1 while the project doesn't have
    // Scale UI With Screen on.
    [[nodiscard]] float PositionScale(float screenHeight);

    // Font sizes and what goes with them always scale with the screen.
    [[nodiscard]] float TextScale(float screenHeight);

    // Works out one transform's place inside `parent`.
    void ResolveTransform(ComponentUITransform& transform, const ParentRect& parent, float positionScale);

    // Works out every transform's place on a screen of this size, parents
    // before their children.
    void UpdateAllTransforms(Level& level, float screenWidth, float screenHeight);

    // The parent rectangle of the entity, as last resolved: the screen's
    // without a parent.
    [[nodiscard]] ParentRect ParentRectOf(const Level& level, ID entityID);

    // Changes the transform's position so its rectangle's centre is at
    // `center` on screen, inside `parent`.
    void PlaceCenterAt(ComponentUITransform& transform, const ParentRect& parent, const Vector2& center, float positionScale);

    // Gives the entity another parent (INVALID_ID: none) without moving or
    // turning it on screen. An axis stretched between its anchors takes the
    // new parent's size.
    void ReparentInPlace(Level& level, ID childID, ID parentID);

    // Calls sprite(ui sprite) and text(ui text) in the order the UI draws:
    // lowest Draw Order first, across all UI. With equal Draw Orders the
    // Texts come after the Sprites, and otherwise it's storage order, which is
    // layer order (UI_LEVEL_DRAW_LAYER: the UI layouts, then the level's own
    // UI): UILayouts::SortUIDrawOrder keeps the storages sorted by layer, and
    // components added since go at the end, in the level's own top layer.
    template<typename LevelType, typename SpriteFn, typename TextFn>
    void ForEachInDrawOrder(LevelType& level, SpriteFn&& sprite, TextFn&& text) {
        auto& sprites = level.ui_sprites.components;
        auto& texts = level.ui_texts.components;

        const auto lower = [](const auto* a, const auto* b) { return a->drawOrder < b->drawOrder; };

        const auto inOrder = [&lower](auto& components) {
            std::vector<decltype(&components[0])> ordered;
            ordered.reserve(components.size());
            for (auto& each : components) ordered.push_back(&each);
            if (!std::is_sorted(ordered.begin(), ordered.end(), lower)) std::stable_sort(ordered.begin(), ordered.end(), lower);
            return ordered;
        };

        const auto orderedSprites = inOrder(sprites);
        const auto orderedTexts = inOrder(texts);

        std::size_t nextText = 0;
        for (auto* each : orderedSprites) {
            for (; nextText < orderedTexts.size() && orderedTexts[nextText]->drawOrder < each->drawOrder; ++nextText)
                text(*orderedTexts[nextText]);
            sprite(*each);
        }
        for (; nextText < orderedTexts.size(); ++nextText) text(*orderedTexts[nextText]);
    }

    // ---- Images -------------------------------------------------------------

    // How a UI Sprite's image is put on its rectangle, with its keepAspect,
    // tiling, flips, scrolling and fill worked out. The UI shader and the UI
    // panel's canvas draw from this.
    struct ImageDraw {
        Vector2 position = {0.0f, 0.0f}; // top-left, before the rotation
        Vector2 size = {0.0f, 0.0f};

        // Texture coordinate = (0..1 across the rectangle) * uvScale + uvOffset.
        Vector2 uvScale = {1.0f, 1.0f};
        Vector2 uvOffset = {0.0f, 0.0f};
        bool repeat = false; // coordinates outside 0..1 wrap around

        UIFillMode fillMode = UIFillMode::NONE;
        UIFillOrigin fillOrigin = UIFillOrigin::LEFT;
        bool fillClockwise = true;
        float fillAmount = 1.0f;

        // A fill at 0: nothing to draw.
        [[nodiscard]] bool FillEmpty() const { return fillMode != UIFillMode::NONE && fillAmount <= 0.0f; }
    };

    // `textureSize`: the shown texture's pixels, zero for a solid rectangle.
    // `seconds`: how long it has been scrolling.
    [[nodiscard]] ImageDraw LayoutImage(const Level& level, const ComponentUISprite& sprite, const ComponentUITransform& transform,
                                        const Vector2& textureSize, double seconds);

    // The filled part as triangles, in 0..1 across the rectangle (three
    // points each). Two triangles without a fill.
    [[nodiscard]] std::vector<Vector2> FillTriangles(const ImageDraw& draw);
}

#endif //TILKY_ENGINE_UISYSTEM_HPP
