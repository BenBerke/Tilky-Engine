//
// Created by berke on 10/31/2026.
//

#ifndef TILKY_ENGINE_UIBUTTONSYSTEM_HPP
#define TILKY_ENGINE_UIBUTTONSYSTEM_HPP

#include <functional>

#include "Headers/Objects/Level.hpp"
#include "Headers/Runtime/EventSystem.hpp"

/// Runs every ComponentUIButton and ComponentUIToggle during Play and
/// Standalone (LevelSystem): finds the topmost one under the cursor, fires the
/// UI Button events and the scripts' callbacks, and puts each one's state look
/// on its entity's first UI Sprite (ComponentUISprite::buttonTint /
/// buttonTexture). Only an entity's first UI Toggle counts, or its first UI
/// Button without one. While the cursor is locked or hidden they lose their
/// hover and press without events, but toggles still follow their variables.
namespace UIButtonSystem {
    // Calls the OnClick / OnRelease / OnHoverEnter / OnHoverExit callback of
    // `entityID`'s scripts.
    using CallbackDispatcher = std::function<void(ID entityID, EventSystem::UIButtonEvent kind)>;

    // Clears every button's hover and press and shows its normal (or
    // disabled) look. Toggles take their variables' values, without events.
    // Call once the level's scripts have started.
    void Start(Level& level);

    // Before the scripts' Update, so they see this frame's hover and press.
    // Uses this frame's mouse input; works while the game is paused.
    void Update(Level& level, const CallbackDispatcher& dispatch);

    // Turns a toggle on or off from outside Update (Lua, a Change Component Field
    // dispatch): writes its variable and shows its new look now; its Toggle
    // Set True / False events fire in the next Update.
    void SetToggleState(Level& level, ComponentUIToggle& toggle, bool state);

    // Puts the entity's button or toggle look on its first UI Sprite. For
    // changes made outside Update (Lua setting interactable or a colour).
    void ApplyLook(Level& level, ID entityID);

    // The colour and texture shown in the current state. A toggle's empty
    // texture falls back to its Normal one, and then, while on, to the off
    // set's (that state's, then Normal). Empty = the sprite's own texture.
    [[nodiscard]] const Vector4& StateColor(const ComponentUIButton& button);
    [[nodiscard]] const std::string& StateTexture(const ComponentUIButton& button);
    [[nodiscard]] const Vector4& StateColor(const ComponentUIToggle& toggle);
    [[nodiscard]] const std::string& StateTexture(const ComponentUIToggle& toggle);
}

#endif //TILKY_ENGINE_UIBUTTONSYSTEM_HPP
