//
// Created by berke on 10/31/2026.
//

#include "Headers/Runtime/Gameplay/UIButtonSystem.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>
#include <vector>

#include <SDL3/SDL.h>

#include "Headers/Engine/InputManager.hpp"
#include "Headers/Math/Constants.hpp"
#include "Headers/UISystem.hpp"

namespace {
    using UIButtonEvent = EventSystem::UIButtonEvent;

    // Whether the last Update had a free cursor, so losing it clears the
    // buttons once instead of every frame.
    bool wasActive = false;

    // The one thing on an entity the mouse can click: its first UI Toggle, or
    // its first UI Button without one. Points into the storages, so it's only
    // good until a callback runs: look it up again by entity.
    struct Clickable {
        ComponentUIToggle* toggle = nullptr;
        ComponentUIButton* button = nullptr;

        explicit operator bool() const { return toggle != nullptr || button != nullptr; }

        [[nodiscard]] bool OwnerEnabled() const { return toggle ? toggle->ownerEnabled : button->ownerEnabled; }
        [[nodiscard]] bool Interactable() const { return toggle ? toggle->interactable : button->interactable; }
        [[nodiscard]] bool& Hovered() const { return toggle ? toggle->hovered : button->hovered; }
        [[nodiscard]] bool& Pressed() const { return toggle ? toggle->pressed : button->pressed; }
        [[nodiscard]] const std::string& HoverSound() const { return toggle ? toggle->hoverSound : button->hoverSound; }
        [[nodiscard]] const std::string& ClickSound() const { return toggle ? toggle->clickSound : button->clickSound; }
    };

    Clickable ClickableOn(Level& level, const ID entityID) {
        if (ComponentUIToggle* toggle = level.ui_toggles.Get(entityID)) return {toggle, nullptr};
        return {nullptr, level.ui_buttons.Get(entityID)};
    }

    // Every entity with a button or a toggle, each once.
    std::vector<ID> ClickableEntities(const Level& level) {
        std::vector<ID> entities;
        for (const ComponentUIButton& button : level.ui_buttons.components)
            if (level.ui_buttons.Get(button.ownerID) == &button) entities.push_back(button.ownerID);
        for (const ComponentUIToggle& toggle : level.ui_toggles.components)
            if (level.ui_toggles.Get(toggle.ownerID) == &toggle && !level.ui_buttons.Has(toggle.ownerID)) entities.push_back(toggle.ownerID);
        return entities;
    }

    // The mouse in the window's pixels (what UI Transforms are resolved in)
    // and the window's pixel size. nullopt when the mouse isn't over a window.
    struct MouseInPixels {
        Vector2 position;
        Vector2 screenSize;
    };

    std::optional<MouseInPixels> GetMouseInPixels() {
        SDL_Window* window = SDL_GetMouseFocus();
        if (window == nullptr) return std::nullopt;

        int width = 0, height = 0, pixelWidth = 0, pixelHeight = 0;
        if (!SDL_GetWindowSize(window, &width, &height) || !SDL_GetWindowSizeInPixels(window, &pixelWidth, &pixelHeight))
            return std::nullopt;
        if (width <= 0 || height <= 0) return std::nullopt;

        const Vector2 mouse = InputManager::GetMousePosition();
        return MouseInPixels{
            {mouse.x * static_cast<float>(pixelWidth) / static_cast<float>(width),
             mouse.y * static_cast<float>(pixelHeight) / static_cast<float>(height)},
            {static_cast<float>(pixelWidth), static_cast<float>(pixelHeight)}
        };
    }

    // Inside the rectangle the renderer draws: turned by `rotation` degrees
    // around its centre.
    bool PointInside(const Vector2& point, const ComponentUITransform& transform) {
        const Vector2 size = transform.resolvedSize;
        const Vector2 center = {
            transform.resolvedPosition.x + size.x * 0.5f,
            transform.resolvedPosition.y + size.y * 0.5f
        };

        const float radians = -transform.resolvedRotation * Constants::DegToRad;
        const float cosA = std::cos(radians);
        const float sinA = std::sin(radians);
        const Vector2 offset = {point.x - center.x, point.y - center.y};
        const Vector2 local = {offset.x * cosA - offset.y * sinA, offset.x * sinA + offset.y * cosA};

        const float halfX = std::fabs(size.x) * 0.5f;
        const float halfY = std::fabs(size.y) * 0.5f;
        return local.x >= -halfX && local.x <= halfX && local.y >= -halfY && local.y <= halfY;
    }

    // How high each UI entity is drawn: its last Sprite or Text in
    // the UI's order (UISystem::ForEachInDrawOrder). 0 = draws nothing.
    std::unordered_map<ID, size_t> DrawRanks(const Level& level) {
        std::unordered_map<ID, size_t> ranks;
        size_t next = 1;

        UISystem::ForEachInDrawOrder(level,
            [&](const ComponentUISprite& sprite) { ranks[sprite.ownerID] = next++; },
            [&](const ComponentUIText& text) { ranks[text.ownerID] = next++; });

        return ranks;
    }

    // The entity whose button or toggle is the topmost enabled one under the
    // mouse, interactable or not.
    ID TopmostAt(Level& level, const std::vector<ID>& entities, const MouseInPixels& mouse) {
        // Resolved here too: the renderer only does it after this frame's update.
        UISystem::UpdateAllTransforms(level, mouse.screenSize.x, mouse.screenSize.y);

        const std::unordered_map<ID, size_t> ranks = DrawRanks(level);

        ID top = INVALID_ID;
        size_t topRank = 0;

        for (const ID entityID : entities) {
            if (!ClickableOn(level, entityID).OwnerEnabled()) continue;
            // Its UI layout is hidden (UI.SetLayoutVisible).
            if (level.IsUIHidden(entityID)) continue;

            const ComponentUITransform* transform = level.ui_transforms.Get(entityID);
            if (transform == nullptr || !PointInside(mouse.position, *transform)) continue;

            const auto found = ranks.find(entityID);
            const size_t rank = found != ranks.end() ? found->second : 0;

            // A tie goes to the later one, like a later sprite drawing on top.
            if (top == INVALID_ID || rank >= topRank) {
                top = entityID;
                topRank = rank;
            }
        }

        return top;
    }

    void ApplyAllLooks(Level& level, const std::vector<ID>& entities) {
        for (const ID entityID : entities) UIButtonSystem::ApplyLook(level, entityID);
    }

    // Drops every hover and press without events (cursor locked or hidden).
    void ClearAll(Level& level, const std::vector<ID>& entities) {
        for (ComponentUIButton& button : level.ui_buttons.components) button.hovered = button.pressed = false;
        for (ComponentUIToggle& toggle : level.ui_toggles.components) toggle.hovered = toggle.pressed = false;
        ApplyAllLooks(level, entities);
    }

    // ---- Toggles ----

    void WriteVariable(Level& level, const ComponentUIToggle& toggle) {
        if (toggle.variable == 0) return;
        if (float* value = level.GetEventVariableValue(toggle.variable)) *value = toggle.state ? 1.0f : 0.0f;
    }

    // Takes the variable's value where something else changed it. A toggle
    // seen for the first time, or disabled, does so without events.
    void FollowVariables(Level& level) {
        for (ComponentUIToggle& toggle : level.ui_toggles.components) {
            if (toggle.variable != 0)
                if (const float* value = level.GetEventVariableValue(toggle.variable)) toggle.state = *value != 0.0f;

            if (!toggle.started || !toggle.ownerEnabled) {
                toggle.started = true;
                toggle.announcedState = toggle.state;
            }
        }
    }

    // Fires Toggle Set True / False on every toggle whose state changed since
    // it last did.
    void AnnounceChanges(Level& level) {
        std::vector<std::pair<ID, bool>> changed;
        for (ComponentUIToggle& toggle : level.ui_toggles.components) {
            if (!toggle.started || toggle.announcedState == toggle.state) continue;
            toggle.announcedState = toggle.state;
            if (level.ui_toggles.Get(toggle.ownerID) == &toggle) changed.emplace_back(toggle.ownerID, toggle.state);
        }

        // Their dispatches can change variables: other toggles follow and
        // announce that in the next Update.
        for (const auto& [entityID, state] : changed) EventSystem::FireUIToggleEvent(level, entityID, state);
    }

    // ---- Looks ----

    // Which of the four looks shows.
    enum class Look { NORMAL, HOVER, PRESSED, DISABLED };

    template<typename T>
    Look LookOf(const T& component) {
        if (!component.interactable) return Look::DISABLED;
        if (component.pressed && component.hovered) return Look::PRESSED;
        if (component.hovered) return Look::HOVER;
        return Look::NORMAL;
    }

    // `looks`: a UI Button or one of a UI Toggle's sets.
    template<typename T>
    const Vector4& ColorOf(const T& looks, const Look look) {
        switch (look) {
            case Look::HOVER: return looks.hoverColor;
            case Look::PRESSED: return looks.pressedColor;
            case Look::DISABLED: return looks.disabledColor;
            case Look::NORMAL: break;
        }
        return looks.normalColor;
    }

    template<typename T>
    const std::string& TextureOf(const T& looks, const Look look) {
        switch (look) {
            case Look::HOVER: return looks.hoverTexture;
            case Look::PRESSED: return looks.pressedTexture;
            case Look::DISABLED: return looks.disabledTexture;
            case Look::NORMAL: break;
        }
        return looks.normalTexture;
    }
}

namespace UIButtonSystem {
    const Vector4& StateColor(const ComponentUIButton& button) { return ColorOf(button, LookOf(button)); }
    const std::string& StateTexture(const ComponentUIButton& button) { return TextureOf(button, LookOf(button)); }

    const Vector4& StateColor(const ComponentUIToggle& toggle) { return ColorOf(toggle.state ? toggle.on : toggle.off, LookOf(toggle)); }

    const std::string& StateTexture(const ComponentUIToggle& toggle) {
        const Look look = LookOf(toggle);

        if (toggle.state) {
            if (const std::string& texture = TextureOf(toggle.on, look); !texture.empty()) return texture;
            if (!toggle.on.normalTexture.empty()) return toggle.on.normalTexture;
        }

        const std::string& texture = TextureOf(toggle.off, look);
        return !texture.empty() ? texture : toggle.off.normalTexture;
    }

    void ApplyLook(Level& level, const ID entityID) {
        ComponentUISprite* sprite = level.ui_sprites.Get(entityID);
        if (sprite == nullptr) return;

        const Clickable clickable = ClickableOn(level, entityID);
        if (!clickable) return;

        sprite->buttonTint = clickable.toggle ? StateColor(*clickable.toggle) : StateColor(*clickable.button);
        sprite->buttonTexture = clickable.toggle ? StateTexture(*clickable.toggle) : StateTexture(*clickable.button);
    }

    void SetToggleState(Level& level, ComponentUIToggle& toggle, const bool state) {
        toggle.state = state;
        WriteVariable(level, toggle);
        ApplyLook(level, toggle.ownerID);
    }

    void Start(Level& level) {
        wasActive = false;
        for (ComponentUIToggle& toggle : level.ui_toggles.components) toggle.started = false;
        FollowVariables(level);
        ClearAll(level, ClickableEntities(level));
    }

    void Update(Level& level, const CallbackDispatcher& dispatch) {
        const std::vector<ID> entities = ClickableEntities(level);
        if (entities.empty()) return;

        FollowVariables(level);

        const bool cursorFree = InputManager::GetCursorLockMode() != InputManager::CursorLockMode::Locked &&
                                InputManager::IsCursorVisible();

        // Buttons only work with a cursor to point with.
        if (!cursorFree) {
            if (wasActive) ClearAll(level, entities);
            else ApplyAllLooks(level, entities);
            wasActive = false;
            AnnounceChanges(level);
            return;
        }
        wasActive = true;

        const std::optional<MouseInPixels> mouse = GetMouseInPixels();

        // One that isn't interactable still blocks the ones under it.
        ID hoveredID = mouse ? TopmostAt(level, entities, *mouse) : INVALID_ID;
        if (hoveredID != INVALID_ID && !ClickableOn(level, hoveredID).Interactable()) hoveredID = INVALID_ID;

        // Set every flag first, then fire: the callbacks see the new state.
        std::vector<std::pair<ID, UIButtonEvent>> toFire;

        for (const ID entityID : entities) {
            const Clickable clickable = ClickableOn(level, entityID);

            // Disabled or not interactable: drop hover and press without events.
            if (!clickable.OwnerEnabled() || !clickable.Interactable()) {
                clickable.Hovered() = false;
                clickable.Pressed() = false;
                continue;
            }

            const bool hovered = hoveredID == entityID;
            if (hovered == clickable.Hovered()) continue;

            clickable.Hovered() = hovered;
            toFire.emplace_back(entityID, hovered ? UIButtonEvent::HOVER_ENTER : UIButtonEvent::HOVER_EXIT);
        }

        // Exits before enters, so moving from one button to the next reads in order.
        std::ranges::stable_partition(toFire, [](const auto& entry) { return entry.second == UIButtonEvent::HOVER_EXIT; });

        if (hoveredID != INVALID_ID && InputManager::GetMouseButtonDown(InputManager::MouseButton::LEFT)) {
            const Clickable clickable = ClickableOn(level, hoveredID);
            clickable.Pressed() = true;
            toFire.emplace_back(hoveredID, UIButtonEvent::CLICK);

            if (clickable.toggle) {
                clickable.toggle->state = !clickable.toggle->state;
                WriteVariable(level, *clickable.toggle);
            }
        }

        // The release goes to the one that was clicked, wherever the cursor is.
        if (InputManager::GetMouseButtonUp(InputManager::MouseButton::LEFT)) {
            for (const ID entityID : entities) {
                const Clickable clickable = ClickableOn(level, entityID);
                if (!clickable.Pressed()) continue;

                clickable.Pressed() = false;
                toFire.emplace_back(entityID, UIButtonEvent::RELEASE);
            }
        }

        ApplyAllLooks(level, entities);

        for (const auto& [entityID, kind] : toFire) {
            const Clickable clickable = ClickableOn(level, entityID);
            if (!clickable) continue; // removed by an earlier callback

            const std::string sound = kind == UIButtonEvent::HOVER_ENTER ? clickable.HoverSound()
                                    : kind == UIButtonEvent::CLICK ? clickable.ClickSound() : std::string();
            if (!sound.empty()) EventSystem::PlayOneShot(sound, 1.0f, 1.0f, std::nullopt);

            if (dispatch) dispatch(entityID, kind);
            EventSystem::FireUIButtonEvent(level, entityID, kind);
        }

        AnnounceChanges(level);

        // The callbacks may have changed interactable, a colour, or added a sprite.
        ApplyAllLooks(level, ClickableEntities(level));
    }
}
