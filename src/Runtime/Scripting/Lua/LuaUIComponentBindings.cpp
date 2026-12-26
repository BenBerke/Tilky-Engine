// Part of LuaScriptSystem::RegisterComponentBindings (LuaComponentBindings.cpp):
// the UI component usertypes, in their own file only so each part compiles
// faster.

#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include "Headers/Objects/LuaWrappers.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"
#include "Headers/Runtime/Gameplay/UIButtonSystem.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaRayHit.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

#include "Headers/Map/LevelManager.hpp"
#include "Headers/Objects/UILayouts.hpp"

namespace {
    // A property that reads and writes a component's own field.
    template<typename Script, auto Field>
    auto FieldProperty() {
        using Component = std::remove_pointer_t<decltype(std::declval<Script>().GetComponent())>;
        using Value = std::remove_cvref_t<decltype(std::declval<Component>().*Field)>;

        return luau::property(
            [](const Script& self) -> Value {
                const Component* component = self.GetComponent();
                return component != nullptr ? component->*Field : Component{}.*Field;
            },
            [](const Script& self, const Value value) {
                if (Component* component = self.GetComponent()) component->*Field = value;
            });
    }

    // The same for an enum, as the number Lua's enum table has. A number
    // that isn't one of 0..Last is the first one.
    template<typename Script, auto Field, auto Last>
    auto EnumProperty() {
        using Component = std::remove_pointer_t<decltype(std::declval<Script>().GetComponent())>;
        using Enum = decltype(Last);

        return luau::property(
            [](const Script& self) -> int {
                const Component* component = self.GetComponent();
                return static_cast<int>(component != nullptr ? component->*Field : Component{}.*Field);
            },
            [](const Script& self, const int value) {
                if (Component* component = self.GetComponent())
                    component->*Field = value >= 0 && value <= static_cast<int>(Last) ? static_cast<Enum>(value) : Enum{};
            });
    }

    // The UI layout `name` (its file name) that the current level shows.
    std::uint64_t LevelLayoutNamed(const Level& level, const std::string& name, const char* function) {
        const UILayouts::Info* info = UILayouts::FindByName(name);
        if (info == nullptr) throw luau::error(std::string(function) + ": there is no UI layout \"" + name + "\"");

        if (std::ranges::find(level.worldSettings.uiLayouts, info->id) == level.worldSettings.uiLayouts.end() &&
            std::ranges::none_of(level.entities, [&](const Entity& entity) { return entity.layoutID == info->id; }))
            throw luau::error(std::string(function) + ": this level doesn't use the UI layout \"" + name + "\" (World Settings > UI Layouts)");

        return info->id;
    }

    void RegisterUILayoutMetadata() {
        using namespace LuaBindingMetadata;

        RegisterType(GlobalTable("UI",
            "The level's UI layouts (World Settings > UI Layouts), named by their file name without .uilayout.",
            {},
            {
                Method("SetLayoutVisible", {Param("name", "string"), Param("visible", "boolean")}, {},
                       "Shows or hides every UI entity of the layout. A hidden layout isn't drawn and its buttons don't respond; "
                       "its scripts and events keep running. It stays hidden in the next level if that level uses it too."),
                Method("IsLayoutVisible", {Param("name", "string")}, "boolean",
                       "False while the layout is hidden with SetLayoutVisible."),
            }));
    }
}

void LuaScriptSystem::RegisterUIComponentBindings(luau::state& lua) {
    lua.new_enum("UIFillMode",
                 "None", static_cast<int>(UIFillMode::NONE),
                 "Horizontal", static_cast<int>(UIFillMode::HORIZONTAL),
                 "Vertical", static_cast<int>(UIFillMode::VERTICAL),
                 "Radial", static_cast<int>(UIFillMode::RADIAL));
    lua.new_enum("UIFillOrigin",
                 "Left", static_cast<int>(UIFillOrigin::LEFT),
                 "Right", static_cast<int>(UIFillOrigin::RIGHT),
                 "Bottom", static_cast<int>(UIFillOrigin::BOTTOM),
                 "Top", static_cast<int>(UIFillOrigin::TOP));
    lua.new_enum("UITextAlignX",
                 "Left", static_cast<int>(UITextAlignX::LEFT),
                 "Center", static_cast<int>(UITextAlignX::CENTER),
                 "Right", static_cast<int>(UITextAlignX::RIGHT));
    lua.new_enum("UITextAlignY",
                 "Top", static_cast<int>(UITextAlignY::TOP),
                 "Middle", static_cast<int>(UITextAlignY::MIDDLE),
                 "Bottom", static_cast<int>(UITextAlignY::BOTTOM));

    lua.new_usertype<ScriptUITransform>(
        "UITransform",

        "isValid", luau::property(&ScriptUITransform::IsValid),

        "anchorMin", luau::property(
            &ScriptUITransform::GetAnchorMin,
            &ScriptUITransform::SetAnchorMin
        ),

        "anchorMax", luau::property(
            &ScriptUITransform::GetAnchorMax,
            &ScriptUITransform::SetAnchorMax
        ),

        "pivot", luau::property(
            &ScriptUITransform::GetPivot,
            &ScriptUITransform::SetPivot
        ),

        "position", luau::property(
            &ScriptUITransform::GetPosition,
            &ScriptUITransform::SetPosition
        ),

        "scale", luau::property(
            &ScriptUITransform::GetScale,
            &ScriptUITransform::SetScale
        ),

        "rotation", luau::property(
            &ScriptUITransform::GetRotation,
            &ScriptUITransform::SetRotation
        ),

        "opacity", luau::property(
            &ScriptUITransform::GetOpacity,
            &ScriptUITransform::SetOpacity
        ),

        "resolvedPosition", luau::property(&ScriptUITransform::GetResolvedPosition),
        "resolvedSize", luau::property(&ScriptUITransform::GetResolvedSize),
        "resolvedRotation", luau::property(&ScriptUITransform::GetResolvedRotation),
        "resolvedOpacity", luau::property(&ScriptUITransform::GetResolvedOpacity)
    );

    lua.new_usertype<ScriptUISprite>(
        "UISprite",

        "isValid", luau::property(&ScriptUISprite::IsValid),

        "isActive", luau::property(
            &ScriptUISprite::GetIsActive,
            &ScriptUISprite::SetIsActive
        ),

        "textureIndex", luau::property(
            &ScriptUISprite::GetTextureIndex,
            &ScriptUISprite::SetTextureIndex
        ),

        "color", luau::property(
            &ScriptUISprite::GetColor,
            &ScriptUISprite::SetColor
        ),

        "drawOrder", luau::property(
            &ScriptUISprite::GetDrawOrder,
            &ScriptUISprite::SetDrawOrder
        ),

        "fillWhenEmpty", luau::property(
            &ScriptUISprite::GetFillWhenEmpty,
            &ScriptUISprite::SetFillWhenEmpty
        ),

        "fillMode", EnumProperty<ScriptUISprite, &ComponentUISprite::fillMode, UIFillMode::RADIAL>(),
        "fillOrigin", EnumProperty<ScriptUISprite, &ComponentUISprite::fillOrigin, UIFillOrigin::TOP>(),
        "fillClockwise", FieldProperty<ScriptUISprite, &ComponentUISprite::fillClockwise>(),
        "fillAmount", FieldProperty<ScriptUISprite, &ComponentUISprite::fillAmount>(),
        "fillMax", FieldProperty<ScriptUISprite, &ComponentUISprite::fillMax>(),
        "keepAspect", FieldProperty<ScriptUISprite, &ComponentUISprite::keepAspect>(),
        "tiled", FieldProperty<ScriptUISprite, &ComponentUISprite::tiled>(),
        "tileScale", FieldProperty<ScriptUISprite, &ComponentUISprite::tileScale>(),
        "flipX", FieldProperty<ScriptUISprite, &ComponentUISprite::flipX>(),
        "flipY", FieldProperty<ScriptUISprite, &ComponentUISprite::flipY>(),
        "scrollSpeed", FieldProperty<ScriptUISprite, &ComponentUISprite::scrollSpeed>()
    );

    {
        // A changed setting shows on the sprite straight away.
        const auto boolField = [](bool ComponentUIButton::* field, const bool fallback) {
            return luau::property(
                [field, fallback](const ScriptUIButton& self) {
                    const ComponentUIButton* button = self.GetComponent();
                    return button != nullptr ? button->*field : fallback;
                },
                [field](const ScriptUIButton& self, const bool value) {
                    ComponentUIButton* button = self.GetComponent();
                    if (button == nullptr) return;
                    button->*field = value;
                    UIButtonSystem::ApplyLook(*self.level, self.ownerID);
                });
        };

        const auto colorField = [](Vector4 ComponentUIButton::* field) {
            return luau::property(
                [field](const ScriptUIButton& self) {
                    const ComponentUIButton* button = self.GetComponent();
                    return button != nullptr ? button->*field : Vector4{1.0f, 1.0f, 1.0f, 1.0f};
                },
                [field](const ScriptUIButton& self, const Vector4& value) {
                    ComponentUIButton* button = self.GetComponent();
                    if (button == nullptr) return;
                    button->*field = value;
                    UIButtonSystem::ApplyLook(*self.level, self.ownerID);
                });
        };

        const auto textureField = [](std::string ComponentUIButton::* field) {
            return luau::property(
                [field](const ScriptUIButton& self) {
                    const ComponentUIButton* button = self.GetComponent();
                    return button != nullptr ? button->*field : std::string();
                },
                [field](const ScriptUIButton& self, const std::string& value) {
                    ComponentUIButton* button = self.GetComponent();
                    if (button == nullptr) return;
                    button->*field = value;
                    UIButtonSystem::ApplyLook(*self.level, self.ownerID);
                });
        };

        const auto readOnly = [](bool ComponentUIButton::* field) {
            return luau::readonly_property([field](const ScriptUIButton& self) {
                const ComponentUIButton* button = self.GetComponent();
                return button != nullptr && button->*field;
            });
        };

        lua.new_usertype<ScriptUIButton>(
            "UIButton",

            "isValid", luau::property(&ScriptUIButton::IsValid),
            "interactable", boolField(&ComponentUIButton::interactable, false),
            "isHovered", readOnly(&ComponentUIButton::hovered),
            "isPressed", readOnly(&ComponentUIButton::pressed),

            "normalColor", colorField(&ComponentUIButton::normalColor),
            "hoverColor", colorField(&ComponentUIButton::hoverColor),
            "pressedColor", colorField(&ComponentUIButton::pressedColor),
            "disabledColor", colorField(&ComponentUIButton::disabledColor),

            "normalTexture", textureField(&ComponentUIButton::normalTexture),
            "hoverTexture", textureField(&ComponentUIButton::hoverTexture),
            "pressedTexture", textureField(&ComponentUIButton::pressedTexture),
            "disabledTexture", textureField(&ComponentUIButton::disabledTexture),

            "hoverSound", textureField(&ComponentUIButton::hoverSound),
            "clickSound", textureField(&ComponentUIButton::clickSound)
        );
    }

    {
        // Reads and writes what `at` finds in the toggle; a change shows on
        // the sprite straight away.
        const auto property = [](const auto at) {
            using Value = std::remove_cvref_t<decltype(at(std::declval<ComponentUIToggle&>()))>;
            return luau::property(
                [at](const ScriptUIToggle& self) -> Value {
                    ComponentUIToggle* toggle = self.GetComponent();
                    if (toggle != nullptr) return at(*toggle);
                    ComponentUIToggle defaults;
                    return at(defaults);
                },
                [at](const ScriptUIToggle& self, const Value& value) {
                    ComponentUIToggle* toggle = self.GetComponent();
                    if (toggle == nullptr) return;
                    at(*toggle) = value;
                    UIButtonSystem::ApplyLook(*self.level, self.ownerID);
                });
        };
        const auto field = [&property](auto ComponentUIToggle::* member) {
            return property([member](ComponentUIToggle& toggle) -> auto& { return toggle.*member; });
        };
        const auto look = [&property](UIToggleLooks ComponentUIToggle::* looks, auto UIToggleLooks::* member) {
            return property([looks, member](ComponentUIToggle& toggle) -> auto& { return toggle.*looks.*member; });
        };
        const auto readOnly = [](bool ComponentUIToggle::* member) {
            return luau::readonly_property([member](const ScriptUIToggle& self) {
                const ComponentUIToggle* toggle = self.GetComponent();
                return toggle != nullptr && toggle->*member;
            });
        };

        constexpr auto off = &ComponentUIToggle::off;
        constexpr auto on = &ComponentUIToggle::on;

        lua.new_usertype<ScriptUIToggle>(
            "UIToggle",

            "isValid", luau::property(&ScriptUIToggle::IsValid),

            // Writes the variable too.
            "state", luau::property(
                [](const ScriptUIToggle& self) {
                    const ComponentUIToggle* toggle = self.GetComponent();
                    return toggle != nullptr && toggle->state;
                },
                [](const ScriptUIToggle& self, const bool state) {
                    if (ComponentUIToggle* toggle = self.GetComponent()) UIButtonSystem::SetToggleState(*self.level, *toggle, state);
                }),

            "interactable", field(&ComponentUIToggle::interactable),
            "isHovered", readOnly(&ComponentUIToggle::hovered),
            "isPressed", readOnly(&ComponentUIToggle::pressed),

            "offNormalColor", look(off, &UIToggleLooks::normalColor),
            "offHoverColor", look(off, &UIToggleLooks::hoverColor),
            "offPressedColor", look(off, &UIToggleLooks::pressedColor),
            "offDisabledColor", look(off, &UIToggleLooks::disabledColor),
            "offNormalTexture", look(off, &UIToggleLooks::normalTexture),
            "offHoverTexture", look(off, &UIToggleLooks::hoverTexture),
            "offPressedTexture", look(off, &UIToggleLooks::pressedTexture),
            "offDisabledTexture", look(off, &UIToggleLooks::disabledTexture),

            "onNormalColor", look(on, &UIToggleLooks::normalColor),
            "onHoverColor", look(on, &UIToggleLooks::hoverColor),
            "onPressedColor", look(on, &UIToggleLooks::pressedColor),
            "onDisabledColor", look(on, &UIToggleLooks::disabledColor),
            "onNormalTexture", look(on, &UIToggleLooks::normalTexture),
            "onHoverTexture", look(on, &UIToggleLooks::hoverTexture),
            "onPressedTexture", look(on, &UIToggleLooks::pressedTexture),
            "onDisabledTexture", look(on, &UIToggleLooks::disabledTexture),

            "hoverSound", field(&ComponentUIToggle::hoverSound),
            "clickSound", field(&ComponentUIToggle::clickSound)
        );
    }

    lua.new_usertype<ScriptUIText>(
        "UIText",

        "isValid", luau::property(&ScriptUIText::IsValid),

        "text", luau::property(
            &ScriptUIText::GetText,
            &ScriptUIText::SetText
        ),

        "prefix", luau::property(
            &ScriptUIText::GetPrefix,
            &ScriptUIText::SetPrefix
        ),

        "suffix", luau::property(
            &ScriptUIText::GetSuffix,
            &ScriptUIText::SetSuffix
        ),

        "font", luau::property(
            &ScriptUIText::GetFont,
            &ScriptUIText::SetFont
        ),

        "fontSize", luau::property(
            &ScriptUIText::GetFontSize,
            &ScriptUIText::SetFontSize
        ),

        "color", luau::property(
            &ScriptUIText::GetColor,
            &ScriptUIText::SetColor
        ),

        "drawOrder", FieldProperty<ScriptUIText, &ComponentUIText::drawOrder>(),
        "alignX", EnumProperty<ScriptUIText, &ComponentUIText::alignX, UITextAlignX::RIGHT>(),
        "alignY", EnumProperty<ScriptUIText, &ComponentUIText::alignY, UITextAlignY::BOTTOM>(),
        "wordWrap", FieldProperty<ScriptUIText, &ComponentUIText::wordWrap>(),
        "shrinkToFit", FieldProperty<ScriptUIText, &ComponentUIText::shrinkToFit>(),
        "shadow", FieldProperty<ScriptUIText, &ComponentUIText::shadow>(),
        "shadowColor", FieldProperty<ScriptUIText, &ComponentUIText::shadowColor>(),
        "shadowOffset", FieldProperty<ScriptUIText, &ComponentUIText::shadowOffset>(),
        "outline", FieldProperty<ScriptUIText, &ComponentUIText::outline>(),
        "outlineColor", FieldProperty<ScriptUIText, &ComponentUIText::outlineColor>(),
        "outlineThickness", FieldProperty<ScriptUIText, &ComponentUIText::outlineThickness>()
    );

    RegisterUILayoutMetadata();

    luau::table ui = lua.create_named_table("UI");

    ui.set_function("SetLayoutVisible", [](const std::string& name, const bool visible) {
        Level& level = LevelManager::CurrentLevel();
        const std::uint64_t id = LevelLayoutNamed(level, name, "UI.SetLayoutVisible");

        std::erase(level.hiddenUILayouts, id);
        if (!visible) level.hiddenUILayouts.push_back(id);
    });

    ui.set_function("IsLayoutVisible", [](const std::string& name) {
        const Level& level = LevelManager::CurrentLevel();
        const std::uint64_t id = LevelLayoutNamed(level, name, "UI.IsLayoutVisible");
        return std::ranges::find(level.hiddenUILayouts, id) == level.hiddenUILayouts.end();
    });
}
