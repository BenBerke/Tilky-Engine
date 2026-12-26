//
// Created by berke on 5/22/2026.
//

#include "Headers/UISystem.hpp"

#include <cmath>
#include <unordered_set>

#include "Headers/Math/Constants.hpp"
#include "Headers/Project/ProjectManager.hpp"

namespace {
    using UISystem::ParentRect;

    // A chain longer than this is a cycle in a hand-edited file.
    constexpr int MAX_PARENT_DEPTH = 256;

    // Before anything was resolved: a 16:9 screen as tall as the UI Reference Height.
    Vector2 ScreenSizeOf(const Level& level) {
        if (level.uiScreenSize.x > 0.0f && level.uiScreenSize.y > 0.0f) return level.uiScreenSize;
        const float height = ProjectManager::GetUIReferenceHeight();
        return {height * 16.0f / 9.0f, height};
    }

    ParentRect RectOf(const ComponentUITransform& transform) {
        return {transform.resolvedPosition, transform.resolvedSize, transform.resolvedRotation, transform.resolvedOpacity};
    }

    // Where the anchors put it inside the unrotated parent, without its position.
    struct Anchored {
        Vector2 point; // on a stretched axis, the pivot's fraction of the span
        Vector2 size;
    };

    Anchored Anchor(const ComponentUITransform& transform, const ParentRect& parent, const float positionScale) {
        const Vector2 anchorMinPx = {
            parent.size.x * transform.anchorMin.x,
            parent.size.y * transform.anchorMin.y
        };

        const Vector2 anchorMaxPx = {
            parent.size.x * transform.anchorMax.x,
            parent.size.y * transform.anchorMax.y
        };

        const bool stretchX = transform.anchorMin.x != transform.anchorMax.x;
        const bool stretchY = transform.anchorMin.y != transform.anchorMax.y;

        const Vector2 anchorSize = {
            anchorMaxPx.x - anchorMinPx.x,
            anchorMaxPx.y - anchorMinPx.y
        };

        // On a stretched axis the anchor point sits at the pivot's fraction
        // of the span, so subtracting size * pivot lands exactly on the
        // span's start: the element covers the span whatever the pivot.
        const Vector2 point = {
            stretchX ? anchorMinPx.x + anchorSize.x * transform.pivot.x : anchorMinPx.x,
            stretchY ? anchorMinPx.y + anchorSize.y * transform.pivot.y : anchorMinPx.y
        };

        return {
            {parent.position.x + point.x, parent.position.y + point.y},
            {stretchX ? anchorSize.x : transform.scale.x * positionScale, stretchY ? anchorSize.y : transform.scale.y * positionScale}
        };
    }
}

namespace UISystem {
    Vector2 RotateAround(const Vector2& point, const Vector2& center, const float degrees) {
        if (degrees == 0.0f) return point;

        const float radians = degrees * Constants::DegToRad;
        const float cosA = std::cos(radians);
        const float sinA = std::sin(radians);
        const Vector2 offset = {point.x - center.x, point.y - center.y};
        return {center.x + offset.x * cosA - offset.y * sinA, center.y + offset.x * sinA + offset.y * cosA};
    }

    Vector2 CenterOf(const ComponentUITransform& transform) {
        return RectOf(transform).Center();
    }

    float TextScale(const float screenHeight) {
        return screenHeight / std::max(1.0f, ProjectManager::GetUIReferenceHeight());
    }

    float PositionScale(const float screenHeight) {
        return ProjectManager::GetUIScaleWithScreen() && screenHeight > 0.0f ? TextScale(screenHeight) : 1.0f;
    }

    void ResolveTransform(ComponentUITransform& transform, const ParentRect& parent, const float positionScale) {
        const Anchored anchored = Anchor(transform, parent, positionScale);

        transform.resolvedPosition = {
            anchored.point.x + transform.position.x * positionScale - anchored.size.x * transform.pivot.x,
            anchored.point.y + transform.position.y * positionScale - anchored.size.y * transform.pivot.y
        };
        transform.resolvedSize = anchored.size;
        transform.resolvedRotation = parent.rotation + transform.rotation;
        transform.resolvedOpacity = parent.opacity * std::clamp(transform.opacity, 0.0f, 1.0f);

        // Carried around by the parent's rotation.
        if (parent.rotation != 0.0f) {
            const Vector2 center = CenterOf(transform);
            const Vector2 turned = RotateAround(center, parent.Center(), parent.rotation);
            transform.resolvedPosition = {transform.resolvedPosition.x + turned.x - center.x, transform.resolvedPosition.y + turned.y - center.y};
        }
    }

    void UpdateAllTransforms(Level& level, const float screenWidth, const float screenHeight) {
        level.uiScreenSize = {screenWidth, screenHeight};

        const ParentRect screen{{0.0f, 0.0f}, level.uiScreenSize};
        const float positionScale = PositionScale(screenHeight);

        // Those with a parent wait until the parent is done.
        std::vector<ComponentUITransform*> children;

        for (ComponentUITransform& transform : level.ui_transforms.components) {
            const Entity* entity = level.GetEntity(transform.ownerID);
            if (entity != nullptr && entity->parentID != INVALID_ID && level.ui_transforms.Has(entity->parentID)) children.push_back(&transform);
            else ResolveTransform(transform, screen, positionScale);
        }

        if (children.empty()) return;

        std::unordered_set<ID> pending;
        for (const ComponentUITransform* transform : children) pending.insert(transform->ownerID);

        const auto resolve = [&](auto& self, ComponentUITransform& transform, const int depth) -> void {
            if (pending.erase(transform.ownerID) == 0) return;

            const ID parentID = level.GetEntity(transform.ownerID)->parentID;
            ComponentUITransform& parent = *level.ui_transforms.Get(parentID);
            if (depth < MAX_PARENT_DEPTH) self(self, parent, depth + 1);

            ResolveTransform(transform, RectOf(parent), positionScale);
        };

        for (ComponentUITransform* transform : children) resolve(resolve, *transform, 0);
    }

    ParentRect ParentRectOf(const Level& level, const ID entityID) {
        const Entity* entity = level.GetEntity(entityID);
        if (entity != nullptr && entity->parentID != INVALID_ID)
            if (const ComponentUITransform* parent = level.ui_transforms.Get(entity->parentID)) return RectOf(*parent);

        return {{0.0f, 0.0f}, ScreenSizeOf(level)};
    }

    void PlaceCenterAt(ComponentUITransform& transform, const ParentRect& parent, const Vector2& center, const float positionScale) {
        // Where the centre was before the parent's rotation carried it.
        const Vector2 unturned = RotateAround(center, parent.Center(), -parent.rotation);
        const Anchored anchored = Anchor(transform, parent, positionScale);

        const float scale = positionScale != 0.0f ? positionScale : 1.0f;
        transform.position = {
            (unturned.x - anchored.size.x * 0.5f + anchored.size.x * transform.pivot.x - anchored.point.x) / scale,
            (unturned.y - anchored.size.y * 0.5f + anchored.size.y * transform.pivot.y - anchored.point.y) / scale
        };
    }

    void ReparentInPlace(Level& level, const ID childID, const ID parentID) {
        Entity* entity = level.GetEntity(childID);
        ComponentUITransform* transform = level.ui_transforms.Get(childID);
        if (entity == nullptr || transform == nullptr) return;

        // Everything where it is now: scripts may have moved them since the
        // last frame was drawn.
        const Vector2 screen = ScreenSizeOf(level);
        UpdateAllTransforms(level, screen.x, screen.y);

        const Vector2 center = CenterOf(*transform);
        const float rotation = transform->resolvedRotation;

        entity->parentID = parentID;

        const ParentRect parent = ParentRectOf(level, childID);
        const float positionScale = PositionScale(screen.y);
        transform->rotation = rotation - parent.rotation;
        PlaceCenterAt(*transform, parent, center, positionScale);

        UpdateAllTransforms(level, screen.x, screen.y);
    }

    ImageDraw LayoutImage(const Level& level, const ComponentUISprite& sprite, const ComponentUITransform& transform,
                          const Vector2& textureSize, const double seconds) {
        ImageDraw draw;
        draw.position = transform.resolvedPosition;
        draw.size = transform.resolvedSize;

        draw.fillMode = sprite.fillMode;
        draw.fillOrigin = sprite.fillOrigin;
        draw.fillClockwise = sprite.fillClockwise;
        if (sprite.fillMode != UIFillMode::NONE) {
            draw.fillAmount = level.ShownFillAmount(sprite);
            if (draw.fillAmount >= 1.0f) draw.fillMode = UIFillMode::NONE; // the whole image
        }

        if (textureSize.x <= 0.0f || textureSize.y <= 0.0f || draw.size.x == 0.0f || draw.size.y == 0.0f) return draw;

        if (sprite.tiled) {
            const float scale = PositionScale(level.uiScreenSize.y) * sprite.tileScale;
            if (scale > 0.0f) {
                draw.uvScale = {std::fabs(draw.size.x) / (textureSize.x * scale), std::fabs(draw.size.y) / (textureSize.y * scale)};
                draw.repeat = true;
            }
        }
        else if (sprite.keepAspect) {
            const float fit = std::min(std::fabs(draw.size.x) / textureSize.x, std::fabs(draw.size.y) / textureSize.y);
            const Vector2 fitted = {std::copysign(textureSize.x * fit, draw.size.x), std::copysign(textureSize.y * fit, draw.size.y)};
            draw.position = {draw.position.x + (draw.size.x - fitted.x) * 0.5f, draw.position.y + (draw.size.y - fitted.y) * 0.5f};
            draw.size = fitted;
        }

        // The picture moves right and down, so the coordinates go the other
        // way. Only the fraction matters, and it stays exact for hours.
        if (sprite.scrollSpeed.x != 0.0f || sprite.scrollSpeed.y != 0.0f) {
            const auto offset = [seconds](const float speed) { return static_cast<float>(-std::fmod(seconds * speed, 1.0)); };
            draw.uvOffset = {offset(sprite.scrollSpeed.x), offset(sprite.scrollSpeed.y)};
            draw.repeat = true;
        }

        // Mirrored within the rectangle, tiles and scrolling included.
        if (sprite.flipX) draw.uvOffset.x += draw.uvScale.x, draw.uvScale.x = -draw.uvScale.x;
        if (sprite.flipY) draw.uvOffset.y += draw.uvScale.y, draw.uvScale.y = -draw.uvScale.y;

        return draw;
    }

    std::vector<Vector2> FillTriangles(const ImageDraw& draw) {
        const auto quad = [](const float left, const float top, const float right, const float bottom) -> std::vector<Vector2> {
            return {{left, top}, {right, top}, {right, bottom}, {left, top}, {right, bottom}, {left, bottom}};
        };

        const float amount = std::clamp(draw.fillAmount, 0.0f, 1.0f);

        switch (draw.fillMode) {
            case UIFillMode::NONE: return quad(0.0f, 0.0f, 1.0f, 1.0f);
            case UIFillMode::HORIZONTAL:
                return draw.fillOrigin == UIFillOrigin::RIGHT ? quad(1.0f - amount, 0.0f, 1.0f, 1.0f) : quad(0.0f, 0.0f, amount, 1.0f);
            case UIFillMode::VERTICAL:
                return draw.fillOrigin == UIFillOrigin::TOP ? quad(0.0f, 0.0f, 1.0f, amount) : quad(0.0f, 1.0f - amount, 1.0f, 1.0f);
            case UIFillMode::RADIAL: break;
        }

        // Turns, clockwise from the top, as UI.fs.glsl's.
        const float start = draw.fillOrigin == UIFillOrigin::TOP ? 0.0f : draw.fillOrigin == UIFillOrigin::RIGHT ? 0.25f
                          : draw.fillOrigin == UIFillOrigin::BOTTOM ? 0.5f : 0.75f;
        const float direction = draw.fillClockwise ? 1.0f : -1.0f;

        // Where the ray at that turn leaves the square.
        const auto edge = [](const float turns) -> Vector2 {
            const float angle = turns * 2.0f * Constants::Pi;
            const Vector2 ray = {std::sin(angle), -std::cos(angle)};
            const float reach = 0.5f / std::max(std::fabs(ray.x), std::fabs(ray.y));
            return {0.5f + ray.x * reach, 0.5f + ray.y * reach};
        };

        // A fan around the centre with a point at every corner passed. The
        // origins are mid-side, so the corners are 1/8, 3/8, 5/8 and 7/8 away.
        std::vector<Vector2> triangles;
        float from = 0.0f;
        for (const float corner : {0.125f, 0.375f, 0.625f, 0.875f, 1.0f}) {
            const float to = std::min(corner, amount);
            if (to <= from) break;
            triangles.insert(triangles.end(), {{0.5f, 0.5f}, edge(start + direction * from), edge(start + direction * to)});
            from = to;
        }
        return triangles;
    }
}
