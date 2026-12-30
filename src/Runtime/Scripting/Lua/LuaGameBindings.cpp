
// Created by berke on 6/22/2026.
//

#include "Headers/Objects/Prefab.hpp"
#include "Headers/TagRegistry.hpp"
#include "Headers/Runtime/EventSystem.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaScriptRuntime.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Objects/LuaWrappers.hpp"
#include "Headers/Runtime/CollisionMesh.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"
#include "Headers/Runtime/PhysicsSystem.hpp"
#include "Headers/Runtime/Sound/SoundManager.hpp"
#include "Headers/Engine/GameTime.hpp"
#include "Headers/Engine/InputManager.hpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include "Headers/Engine/BuildVariant.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/LevelSerialization.hpp"
#include "Headers/Runtime/LevelSystem.hpp"
#include "Headers/Runtime/GameSaves.hpp"
#include "Headers/Project/MessageTemplates.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaRayHit.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <spdlog/spdlog.h>

namespace {
    using namespace LuaBindingMetadata;

    struct RayTypeInfo {
        const char* name;
        RayType type;
    };

    constexpr RayTypeInfo RAY_TYPES[] = {
        {"General", RayType::GENERAL},
        {"Interact", RayType::INTERACT},
        {"LineOfSight", RayType::LINE_OF_SIGHT},
        {"Bullet", RayType::BULLET},
        {"Custom", RayType::CUSTOM},
    };

    // ── Property tables (Game.MessageBox, Game.Sky) ─────────────────────────

    struct NamedValue {
        const char* name;
        int value;
    };

    // The Lua name of the table whose properties edit a `Settings`, for errors.
    template <typename Settings> constexpr const char* PROPERTY_TABLE = nullptr;
    template <> constexpr const char* PROPERTY_TABLE<MessageStyle> = "Game.MessageBox";
    template <> constexpr const char* PROPERTY_TABLE<SkySettings> = "Game.Sky";

    // One property of such a table: reads a field of the current level's
    // `Settings` into a Lua value, or checks and writes one.
    template <typename Settings>
    struct LuaProperty {
        const char* name;
        const char* luaType;
        const char* doc;
        std::function<luau::object(luau::state_view, const Settings&)> get;
        std::function<void(Settings&, const luau::object&)> set;
    };

    template <typename Settings>
    [[noreturn]] void ThrowPropertyType(const char* property, const std::string& expected) {
        throw luau::error(std::string(PROPERTY_TABLE<Settings>) + "." + property + " expects " + expected);
    }

    template <typename Settings, typename T>
    T PropertyValue(const luau::object& value, const char* property, const char* expected) {
        if (!value.is<T>()) ThrowPropertyType<Settings>(property, expected);
        return value.as<T>();
    }

    template <typename Settings>
    LuaProperty<Settings> NumberProperty(const char* name, const char* doc, float Settings::* field,
                                         const float minimum = -std::numeric_limits<float>::max()) {
        return {
            name, "number", doc,
            [field](luau::state_view lua, const Settings& settings) { return luau::make_object(lua, settings.*field); },
            [name, field, minimum](Settings& settings, const luau::object& value) {
                settings.*field = std::max(minimum, PropertyValue<Settings, float>(value, name, "a number"));
            },
        };
    }

    template <typename Settings, typename T>
    LuaProperty<Settings> ValueProperty(const char* name, const char* luaType, const char* expected, const char* doc,
                                        T Settings::* field) {
        return {
            name, luaType, doc,
            [field](luau::state_view lua, const Settings& settings) { return luau::make_object(lua, settings.*field); },
            [name, expected, field](Settings& settings, const luau::object& value) {
                settings.*field = PropertyValue<Settings, T>(value, name, expected);
            },
        };
    }

    template <typename Settings>
    LuaProperty<Settings> BoolProperty(const char* name, const char* doc, bool Settings::* field) {
        return ValueProperty(name, "boolean", "a boolean", doc, field);
    }

    template <typename Settings>
    LuaProperty<Settings> StringProperty(const char* name, const char* doc, std::string Settings::* field) {
        return ValueProperty(name, "string", "a string", doc, field);
    }

    template <typename Settings>
    LuaProperty<Settings> Vector2Property(const char* name, const char* doc, Vector2 Settings::* field) {
        return ValueProperty(name, "Vector2", "a Vector2", doc, field);
    }

    template <typename Settings>
    LuaProperty<Settings> Vector3Property(const char* name, const char* doc, Vector3 Settings::* field) {
        return ValueProperty(name, "Vector3", "a Vector3", doc, field);
    }

    // Stored 0..1, seen from Lua as 0..255 like Game.MessageBox.SetMessage's colour.
    template <typename Settings>
    LuaProperty<Settings> ColorProperty(const char* name, const char* doc, Vector4 Settings::* field) {
        return {
            name, "Vector4", doc,
            [field](luau::state_view lua, const Settings& settings) { return luau::make_object(lua, (settings.*field) * 255.0f); },
            [name, field](Settings& settings, const luau::object& value) {
                const Vector4 color = PropertyValue<Settings, Vector4>(value, name, "a Vector4 (0..255 per channel)");
                settings.*field = {
                    std::clamp(color.x / 255.0f, 0.0f, 1.0f), std::clamp(color.y / 255.0f, 0.0f, 1.0f),
                    std::clamp(color.z / 255.0f, 0.0f, 1.0f), std::clamp(color.w / 255.0f, 0.0f, 1.0f)
                };
            },
        };
    }

    // `values` is the Lua enum table `luaType`'s names and values.
    template <typename Settings, typename Enum>
    LuaProperty<Settings> EnumProperty(const char* name, const char* luaType, const char* doc, Enum Settings::* field,
                                       const std::span<const NamedValue> values) {
        return {
            name, luaType, doc,
            [field](luau::state_view lua, const Settings& settings) { return luau::make_object(lua, static_cast<int>(settings.*field)); },
            [name, luaType, field, values](Settings& settings, const luau::object& value) {
                const std::string expected = std::string("a ") + luaType + " value, e.g. " + luaType + "." + values[0].name;
                if (!value.is<int>()) ThrowPropertyType<Settings>(name, expected);

                const int number = value.as<int>();
                if (std::ranges::none_of(values, [&](const NamedValue& v) { return v.value == number; }))
                    ThrowPropertyType<Settings>(name, expected);
                settings.*field = static_cast<Enum>(number);
            },
        };
    }

    template <typename Settings>
    const LuaProperty<Settings>& FindProperty(const std::vector<LuaProperty<Settings>>& properties, const std::string& name) {
        for (const LuaProperty<Settings>& property : properties)
            if (name == property.name) return property;
        throw luau::error(std::string(PROPERTY_TABLE<Settings>) + " has no property or function \"" + name + "\"");
    }

    template <typename Settings>
    std::vector<PropertyDoc> PropertyDocs(const std::vector<LuaProperty<Settings>>& properties) {
        std::vector<PropertyDoc> docs;
        for (const LuaProperty<Settings>& property : properties)
            docs.push_back(Prop(property.name, property.luaType, false, property.doc));
        return docs;
    }

    // Reading or writing a name `table` doesn't have goes to `properties`,
    // on whatever `current()` returns then (the current level's settings).
    template <typename Settings>
    void InstallProperties(luau::state& lua, luau::table& table, const std::vector<LuaProperty<Settings>>& (*properties)(),
                           Settings& (*current)()) {
        luau::table meta = lua.create_table();
        meta[luau::meta_function::index] = [properties, current](const luau::this_state state, const luau::table&,
                                                                 const std::string& key) {
            return FindProperty(properties(), key).get(luau::state_view(state), current());
        };
        meta[luau::meta_function::new_index] = [properties, current](const luau::table&, const std::string& key,
                                                                     const luau::object& value) {
            FindProperty(properties(), key).set(current(), value);
        };
        table[luau::metatable_key] = meta;
    }

    // ── Game.MessageBox ─────────────────────────────────────────────────────

    constexpr NamedValue MESSAGE_ANCHORS[] = {
        {"TopLeft", static_cast<int>(MessageAnchor::TOP_LEFT)},
        {"TopCenter", static_cast<int>(MessageAnchor::TOP_CENTER)},
        {"TopRight", static_cast<int>(MessageAnchor::TOP_RIGHT)},
        {"MiddleLeft", static_cast<int>(MessageAnchor::MIDDLE_LEFT)},
        {"Center", static_cast<int>(MessageAnchor::CENTER)},
        {"MiddleRight", static_cast<int>(MessageAnchor::MIDDLE_RIGHT)},
        {"BottomLeft", static_cast<int>(MessageAnchor::BOTTOM_LEFT)},
        {"BottomCenter", static_cast<int>(MessageAnchor::BOTTOM_CENTER)},
        {"BottomRight", static_cast<int>(MessageAnchor::BOTTOM_RIGHT)},
    };

    constexpr NamedValue TEXT_ALIGNS[] = {
        {"Left", static_cast<int>(MessageTextAlign::LEFT)},
        {"Center", static_cast<int>(MessageTextAlign::CENTER)},
        {"Right", static_cast<int>(MessageTextAlign::RIGHT)},
    };

    // INVALID_ID for one that is gone, from an earlier level or a prefab's:
    // its ID can be another entity's in `level`.
    ID IDInLevel(const ScriptEntity& entity, const Level& level) {
        return entity.level == &level && entity.IsValid() ? entity.ownerID : INVALID_ID;
    }

    MessageStyle& CurrentMessageStyle() {
        return EventSystem::ChangeMessageStyle(LevelManager::CurrentLevel());
    }

    // The template a script names; the error lists the ones there are.
    MessageTemplateID MessageTemplateNamed(const std::string& name) {
        if (const MessageTemplate* found = MessageTemplates::FindByName(name)) return found->id;

        std::string names;
        for (const MessageTemplate& entry : MessageTemplates::All()) names += (names.empty() ? "\"" : ", \"") + entry.name + "\"";
        throw luau::error("Game.MessageBox.Show: there is no message template \"" + name + "\". The project has: " + names);
    }

    const std::vector<LuaProperty<MessageStyle>>& MessageBoxProperties() {
        static const std::vector<LuaProperty<MessageStyle>> properties = {
            StringProperty("font", "Font file relative to Assets (.ttf/.otf). \"\" = the engine's font.", &MessageStyle::font),
            NumberProperty("fontSize", "Pixels at the UI Reference Height. At least 1.", &MessageStyle::fontSize, 1.0f),
            EnumProperty("anchor", "MessageAnchor", "Where on screen the messages sit, e.g. MessageAnchor.BottomLeft.",
                         &MessageStyle::anchor, MESSAGE_ANCHORS),
            Vector2Property("offset", "Moves the messages from the anchor. +x right, +y down.", &MessageStyle::offset),
            EnumProperty("align", "TextAlign", "How lines of different widths line up, e.g. TextAlign.Left.",
                         &MessageStyle::align, TEXT_ALIGNS),
            NumberProperty("wrapWidth", "Lines longer than this wrap between words. 0 = no wrapping.", &MessageStyle::wrapWidth, 0.0f),
            BoolProperty("background", "Draws a box behind each message.", &MessageStyle::background),
            ColorProperty("backgroundColor", "The box colour, 0..255 per channel, alpha included. Tints the texture.",
                          &MessageStyle::backgroundColor),
            StringProperty("backgroundTexture", "Image stretched over the box, relative to Assets. \"\" = a solid box.",
                           &MessageStyle::backgroundTexture),
            Vector2Property("padding", "Space between the text and the box's edges (x left/right, y top/bottom).",
                            &MessageStyle::padding),
            BoolProperty("shadow", "Draws a copy of the text behind it, moved by shadowOffset.", &MessageStyle::shadow),
            ColorProperty("shadowColor", "0..255 per channel, alpha included.", &MessageStyle::shadowColor),
            Vector2Property("shadowOffset", "+x right, +y down.", &MessageStyle::shadowOffset),
            BoolProperty("outline", "Draws a border around the letters.", &MessageStyle::outline),
            ColorProperty("outlineColor", "0..255 per channel, alpha included.", &MessageStyle::outlineColor),
            NumberProperty("outlineThickness", "At least 0.", &MessageStyle::outlineThickness, 0.0f),
            NumberProperty("fadeIn", "Seconds to fade in, inside each message's duration.", &MessageStyle::fadeIn, 0.0f),
            NumberProperty("fadeOut", "Seconds to fade out, inside each message's duration.", &MessageStyle::fadeOut, 0.0f),
            BoolProperty("stack", "Off: a new message replaces the shown one. On: they stack, newest at the top.",
                         &MessageStyle::stack),
            {
                "maxMessages", "integer", "With stacking, the oldest goes once there are more than this. At least 1.",
                [](luau::state_view lua, const MessageStyle& style) { return luau::make_object(lua, style.maxMessages); },
                [](MessageStyle& style, const luau::object& value) {
                    style.maxMessages = std::max(1, PropertyValue<MessageStyle, int>(value, "maxMessages", "an integer"));
                },
            },
            NumberProperty("spacing", "Space between stacked messages.", &MessageStyle::spacing),
            BoolProperty("typewriter", "The text appears letter by letter. A message's duration starts once all of it is there.",
                         &MessageStyle::typewriter),
            NumberProperty("letterDelay", "Typewriter: seconds after each letter.", &MessageStyle::letterDelay, 0.0f),
            NumberProperty("spaceDelay", "Typewriter: seconds after each space.", &MessageStyle::spaceDelay, 0.0f),
            NumberProperty("sentencePause", "Typewriter: extra seconds after a word that ends in . ! or ?", &MessageStyle::sentencePause, 0.0f),
            NumberProperty("commaPause", "Typewriter: extra seconds after a word that ends in , ; or :", &MessageStyle::commaPause, 0.0f),
            StringProperty("typingSound", "Typewriter: sound played as letters appear, relative to Assets. \"\" = silent.",
                           &MessageStyle::typingSound),
            NumberProperty("typingSoundVolume", "Typewriter: 1 is the sound's own volume.", &MessageStyle::typingSoundVolume, 0.0f),
            {
                "typingSoundInterval", "integer", "Typewriter: the sound plays every this many letters. At least 1.",
                [](luau::state_view lua, const MessageStyle& style) { return luau::make_object(lua, style.typingSoundInterval); },
                [](MessageStyle& style, const luau::object& value) {
                    style.typingSoundInterval = std::max(1, PropertyValue<MessageStyle, int>(value, "typingSoundInterval", "an integer"));
                },
            },
            {
                "typingSoundPitchVariation", "number", "Typewriter: how much each sound's pitch differs at random, 0..0.9. 0 = always the same.",
                [](luau::state_view lua, const MessageStyle& style) { return luau::make_object(lua, style.typingSoundPitchVariation); },
                [](MessageStyle& style, const luau::object& value) {
                    style.typingSoundPitchVariation =
                        std::clamp(PropertyValue<MessageStyle, float>(value, "typingSoundPitchVariation", "a number"), 0.0f, 0.9f);
                },
            },
        };
        return properties;
    }

    void RegisterMessageBoxMetadata() {
        RegisterType(GlobalTable("Game.MessageBox",
            "Shows messages on screen, in the looks made in Project Settings > Message Templates. The properties change "
            "the level's own template (World Settings > Messages) until the level loads again.",
            PropertyDocs(MessageBoxProperties()), {
                Method("Show", {Param("text", "string"), Param("template", "string?"), Param("color", "Vector3?"), Param("duration", "number?")}, {},
                       "Shows `text` in the message template called `template`, the level's own by default. `color` (0..255 per "
                       "channel) and `duration` (seconds) are the template's when left out. Each template's messages stack on their own."),
                Method("SetMessage", {Param("text", "string"), Param("color", "Vector3?"), Param("duration", "number?")}, {},
                       "Shows `text` in the level's own message template. `color` is 0..255 per channel, white by default; "
                       "`duration` is in seconds, 3 by default."),
                Method("Clear", {}, {}, "Removes every message on screen now."),
                Method("Reset", {}, {}, "Puts the style back to the template's."),
                Method("GetMessages", {}, "string[]", "The texts on screen, top to bottom (newest first when stacking). Whole texts, "
                       "even while the typewriter effect is typing them."),
                Method("IsTyping", {}, "boolean", "Whether the typewriter effect is still typing a message."),
                Method("FinishTyping", {}, {}, "Shows all of every message still being typed. Their durations start now."),
            }));

        std::vector<EnumValueDoc> anchors;
        for (const NamedValue& anchor : MESSAGE_ANCHORS) anchors.push_back({anchor.name, anchor.value, {}});
        RegisterType(Enum("MessageAnchor", "Where Game.MessageBox messages sit on screen.", std::move(anchors)));

        std::vector<EnumValueDoc> aligns;
        for (const NamedValue& align : TEXT_ALIGNS) aligns.push_back({align.name, align.value, {}});
        RegisterType(Enum("TextAlign", "How the lines of a Game.MessageBox message line up.", std::move(aligns)));
    }

    // ── Game.Sky ────────────────────────────────────────────────────────────

    constexpr auto SKY_MODE_VALUES = [] {
        std::array<NamedValue, SKY_MODES.size()> values{};
        for (size_t i = 0; i < SKY_MODES.size(); ++i) values[i] = {SKY_MODES[i].name, static_cast<int>(SKY_MODES[i].mode)};
        return values;
    }();

    // A Cubemap face's quarter turns clockwise; any whole number, kept 0..3.
    LuaProperty<SkySettings> FaceTurnsProperty(const char* name, const char* doc, int SkySettings::* field) {
        return {
            name, "integer", doc,
            [field](luau::state_view lua, const SkySettings& sky) { return luau::make_object(lua, sky.*field); },
            [name, field](SkySettings& sky, const luau::object& value) {
                if (!value.is<int>()) ThrowPropertyType<SkySettings>(name, "a whole number of quarter turns");
                sky.*field = value.as<int>() & 3;
            },
        };
    }

    SkySettings& CurrentSky() {
        return LevelManager::CurrentLevel().sky;
    }

    const std::vector<LuaProperty<SkySettings>>& SkyProperties() {
        static const std::vector<LuaProperty<SkySettings>> properties = {
            EnumProperty("mode", "SkyMode", "How the sky image wraps around the camera, e.g. SkyMode.Cylinder.",
                         &SkySettings::mode, SKY_MODE_VALUES),
            StringProperty("texture", "The image for Equirectangular and Cylinder, relative to Assets. \"\" clears it.",
                           &SkySettings::texture),
            FaceTurnsProperty("upFaceTurns", "Cubemap: quarter turns clockwise for the Up image, 0..3.",
                              &SkySettings::upFaceTurns),
            FaceTurnsProperty("downFaceTurns", "Cubemap: quarter turns clockwise for the Down image, 0..3.",
                              &SkySettings::downFaceTurns),
            NumberProperty("rotation", "Degrees, in the same direction as camera yaw.", &SkySettings::rotation),
            NumberProperty("rotationSpeed", "Degrees per second the sky keeps turning while the game runs.",
                           &SkySettings::rotationSpeed),
            Vector3Property("tint", "Multiplies the sky image. 0..255 per channel.", &SkySettings::tint),
            NumberProperty("horizonOffset", "Degrees; positive raises the horizon.", &SkySettings::horizonOffset),
            Vector3Property("fallbackColor", "Shown when the sky has no usable image. 0..255 per channel.",
                            &SkySettings::fallbackColor),
        };
        return properties;
    }

    void RegisterSkyMetadata() {
        RegisterType(GlobalTable("Game.Sky",
            "The level's sky (World Settings > Rendering > Sky). Changes last until the level loads again.",
            PropertyDocs(SkyProperties()), {
                Method("SetCubemapFace", {Param("face", "SkyFace"), Param("path", "string")}, {},
                       "One Cubemap face image, relative to Assets, e.g. SkyFace.Up. \"\" clears it."),
                Method("GetCubemapFace", {Param("face", "SkyFace")}, "string"),
                Method("Reset", {}, {}, "Puts the sky back to how the level was saved. Keeps how far rotationSpeed has turned it."),
            }));

        std::vector<EnumValueDoc> modes;
        for (const SkyModeInfo& mode : SKY_MODES) modes.push_back({mode.name, static_cast<int>(mode.mode), {}});
        RegisterType(Enum("SkyMode", "Sky projection modes for Game.Sky.mode.", std::move(modes)));

        std::vector<EnumValueDoc> faces;
        for (const SkyFaceInfo& face : SKY_FACES) faces.push_back({face.name, static_cast<int>(face.face), {}});
        RegisterType(Enum("SkyFace", "Cubemap faces for Game.Sky.SetCubemapFace. Front is +Z, Right is -X, Up is +Y.",
                          std::move(faces)));
    }

    SkyFace ToSkyFace(const int value, const char *function) {
        if (!IsValidSkyFace(value)) throw luau::error(std::string(function) + " expects a SkyFace value, e.g. SkyFace.Up");
        return static_cast<SkyFace>(value);
    }

    void RegisterGameMetadata() {
        RegisterType(GlobalTable("Game", "Global game/level table.", {
            Prop("levelName", "string", true, "The current level's name, as passed to LoadLevel."),
            Prop("nextLevelName", "string", true,
                 "The level LoadNextLevel would switch to: the next one in Project Settings > Levels, the first after the last."),
            Prop("levelIndex", "integer?", true,
                 "The current level's place in Project Settings > Levels, counting from 1, or nil when the level isn't in the list."),
            Prop("isEditor", "boolean", true,
                 "True while the game runs inside the editor (Play, or the Scene view), false in an exported game. Always the opposite of isExported."),
            Prop("isExported", "boolean", true,
                 "True in an exported game, false while it runs inside the editor. Always the opposite of isEditor."),
            Prop("MessageBox", "Game.MessageBox", true, "Shows messages on screen, in the project's message templates."),
            Prop("Sky", "Game.Sky", true, "The level's sky: its image, rotation and colours."),
        }, {
            Method("LoadLevel", {Param("levelName", "string")}, {},
                   "Switches to the level `levelName` at the end of this frame. The level file can be in any "
                   "folder under Assets; levelName is its file name without .bson. "
                   "Raises an error if there is no such level, or more than one."),
            Method("LoadNextLevel", {}, {},
                   "Switches to the next level in Project Settings > Levels at the end of this frame. "
                   "After the last level it goes back to the first."),
            Method("Levels", {}, "LevelInfo[]",
                   "The levels in Project Settings > Levels, in that order: a new list each call. "
                   "#Game.Levels() is how many there are. Levels left out of the list aren't in it."),
            Method("SaveGame", {Param("slot", "string"), Param("title", "string?")}, {},
                   "Saves the whole game at the end of this frame into `slot` (a plain name like \"slot1\" or \"autosave\"), "
                   "replacing what was there: every entity, the level's doors and lifts, variables, and every script's fields, "
                   "top-level locals, Global and Invokes. `title` is shown by GetSaveGames; left out it is the level's name. "
                   "Raises an error for a slot name that can't be a file name."),
            Method("LoadGame", {Param("slot", "string")}, "boolean",
                   "Loads the game saved in `slot` at the end of this frame and carries on from there. Scripts don't Start "
                   "again; their OnLoadGame runs instead. False (and nothing happens) when there is no save in the slot."),
            Method("HasSaveGame", {Param("slot", "string")}, "boolean", "True when there is a saved game in `slot`."),
            Method("DeleteSaveGame", {Param("slot", "string")}, "boolean", "Deletes the saved game in `slot`. False if there was none."),
            Method("GetSaveGames", {}, "SaveGameInfo[]", "Every saved game, newest first: a new list each call."),
            Method("GetSaveGame", {Param("slot", "string")}, "SaveGameInfo?", "What the save in `slot` says about itself, or nil when there is none."),
            Method("RestartLevel", {}, {},
                   "Loads the current level again from its saved file at the end of this frame, the same as Game.LoadLevel(Game.levelName)."),
            Method("Pause", {}, {},
                   "Pauses the game for a menu: GameTime.timeScale becomes 0 and the cursor is unlocked and shown. "
                   "To resume, set GameTime.timeScale and Cursor back yourself."),
            Method("Quit", {}, {},
                   "Ends the game at the end of this frame: the exported game closes, and in the editor Play stops."),
            Method(
                "Raycast",
                {
                    Param("origin", "Vector3"), Param("direction", "Vector3"), Param("length", "number"),
                    Param("ignoredEntityID", "integer"), Param("requireCollider", "boolean"), Param("rayType", "RayType?"),
                    Param("requiredTags", "string[]?"), Param("ignoredTags", "string[]?"),
                },
                "table",
                "Returns nil on miss, else a table with type/typeID/position/distance/"
                "entityID/wallID/sectorID and (whichever applies) entity/wall/sector. "
                "A rayType other than RayType.General (the default) fires the Receive Ray events of what it hits and of "
                "every linedef it passes, with the ignored entity as the instigator. "
                "requiredTags and ignoredTags are lists of tag names: the ray only hits entities with every required tag and "
                "none of the ignored ones, and passes through the others."
            ),
            Method(
                "Raycast2D",
                {
                    Param("origin", "Vector3"), Param("direction", "Vector3"), Param("length", "number"),
                    Param("ignoredEntityID", "integer"), Param("requireCollider", "boolean"), Param("rayType", "RayType?"),
                    Param("requiredTags", "string[]?"), Param("ignoredTags", "string[]?"),
                },
                "table",
                "Doom-style autoaim: a ray over the top-down map that finds the first entity visible at any up/down angle "
                "through the openings, floors and ceilings it passes (origin.y is the eye height, direction.y is ignored). "
                "Same table as Game.Raycast; for an entity, position is the middle of the part that shows, so aim the real shot there. "
                "length and distance are top-down. requiredTags and ignoredTags work as in Game.Raycast."
            ),
            Method("EmitParticles", {Param("prefab", "Entity|string"), Param("position", "Vector3"), Param("direction", "Vector3?"), Param("scale", "number?")}, "integer",
                   "Fires every Particle Emitter on a prefab at a point, without spawning anything. prefab is an Entity field holding a prefab "
                   "or a path like \"Prefabs/Effects/Blood.prefab\". direction left out uses each emitter's own. scale multiplies its burst numbers. Returns how many it made."),
            Method("StainSurface", {Param("origin", "Vector3"), Param("direction", "Vector3"), Param("length", "number"), Param("texture", "string"), Param("size", "number"),
                                    Param("color", "Vector4?"), Param("lifetime", "number?"), Param("noStainTag", "string?")}, "boolean",
                   "Leaves a stain where a line first meets a wall, floor or ceiling; entities don't stop it. It rides doors and lifts, and the oldest go first over World Settings' cap. "
                   "lifetime 0 or left out lasts until the cap removes it. False if it found no surface with room."),
            Method("ClearStains", {}, {}, "Removes every stain."),
            Method("Signal", {Param("name", "string"), Param("instigator", "Entity?")}, {},
                   "Fires every Lua Signal event named `name`, on any wall, sector, entity, linedef or the level. "
                   "`instigator` is what their tag filters check and what their dispatches get."),
            Method("NoiseAlert", {Param("target", "Entity"), Param("emitter", "Entity?")}, {},
                   "Doom's noise: spreads from the sector the emitter is in (the target's when left out) through open portals, "
                   "past at most one Blocks Sound wall. Sleeping Monster AIs in those sectors wake on the target."),
            Method("LineOfSight", {Param("from", "Vector3"), Param("to", "Vector3")}, "boolean",
                   "true when nothing solid is between `from` and `to`. Walls, floors and ceilings block it; "
                   "entities don't, except solid Mesh colliders. Much cheaper than Raycast for sight checks."),
            Method("CreateEntity", {Param("isUIEntityOrEntity", "boolean|Entity?"), Param("position", "Vector3?"), Param("rotation", "Vector4?")}, "Entity?",
                   "Adds a new Entity to the level and returns it. With nothing or a boolean it is empty, named \"Entity\", "
                   "with a Transform at the origin (a UITransform when true). Given an Entity it is a copy of it, scripts "
                   "and all - pass an Entity field holding a prefab to spawn that prefab. position and rotation (a quaternion, "
                   "e.g. mathT.QuaternionFromEuler(0, 90, 0)) place a world entity; each can be nil to keep the default."),
            Method("FindEntity", {Param("name", "string")}, "Entity?", "First Entity with this exact name, or nil."),
            Method("FindEntities", {Param("name", "string")}, "Entity[]", "Every Entity with this exact name."),
            Method("FindEntitiesWithTag", {Param("tag", "string")}, "Entity[]", "Every Entity that has this tag."),
            Method("FindNearestWithTag", {Param("tag", "string"), Param("from", "Vector3|Entity"), Param("maxDistance", "number?")}, "Entity?",
                   "The enabled Entity with this tag whose position is closest to `from`, or nil if none is within maxDistance "
                   "(no limit when left out). Given an Entity, measures from its position and never returns it."),
            Method("OverlapSphere", {Param("center", "Vector3"), Param("radius", "number"), Param("tag", "string?")}, "Entity[]",
                   "Every Entity with an active collider (triggers too) touching the sphere, nearest first, each once. "
                   "Only ones with `tag` when given. Walls don't block it - check Game.LineOfSight for that."),
            Method("GetEntity", {Param("id", "integer")}, "Entity?", "The Entity with this ID (e.g. a Raycast hit's entityID), or nil."),
            Method("GetEntities", {}, "Entity[]", "Every Entity in the level."),
            Method("GetSectorAt", {Param("position", "Vector2|Vector3")}, "Sector?",
                   "The innermost sector containing `position` (x, z; height ignored), or nil if it is outside the map."),
            Method("GetVariable", {Param("name", "string")}, "number",
                   "The value of an event variable: one of this level's (World Settings) or a global one (Project Settings). "
                   "Raises an error if there is no variable with that name."),
            Method("SetVariable", {Param("name", "string"), Param("value", "number")}, {},
                   "Sets an event variable, as a Set Variable dispatch would. Level variables reset when a level loads; "
                   "global ones keep their value until play stops. Raises an error if there is no variable with that name."),
        }));

        RegisterType(Type("LevelInfo", "One level in Project Settings > Levels, from Game.Levels().", {
            Prop("name", "string", true, "The level's file name without .bson, as Game.LoadLevel takes it."),
            Prop("index", "integer", true, "Its place in the list, counting from 1."),
            Prop("path", "string", true, "The level file's path inside Assets, without .bson, e.g. \"Levels/Episode 1/E1M1\"."),
            Prop("isCurrent", "boolean", true, "True for the level that is playing now."),
        }, {
            Method("Load", {}, {}, "Switches to this level at the end of this frame, the same as Game.LoadLevel(level.name)."),
        }));

        RegisterType(Type("SaveGameInfo", "A saved game, from Game.GetSaveGames() or Game.GetSaveGame().", {
            Prop("slot", "string", true, "The slot it is in, as Game.LoadGame takes it."),
            Prop("title", "string", true, "The title Game.SaveGame was given, or the level's name."),
            Prop("level", "string", true, "The name of the level it was saved in."),
            Prop("time", "integer", true, "When it was saved, in seconds since 1970 (UTC)."),
            Prop("date", "string", true, "That time on this computer's clock, like \"2026-12-10 14:05\"."),
        }, {}));

        std::vector<EnumValueDoc> rayTypes;
        for (const RayTypeInfo& rayType : RAY_TYPES) rayTypes.push_back({rayType.name, static_cast<int>(rayType.type), {}});
        RegisterType(Enum("RayType",
                          "What a ray is for, for Game.Raycast and Camera:Raycast. Any but General fires Receive Ray events.",
                          std::move(rayTypes)));

        RegisterMessageBoxMetadata();
        RegisterSkyMetadata();

        RegisterType(GlobalTable("Audio", "Sounds that play once, without an Audio Source component.", {}, {
            Method("PlayAt", {Param("sound", "string"), Param("position", "Vector3"), Param("gain", "number?"), Param("pitch", "number?")}, {},
                   "Plays a sound once at a point in the world, fading with distance like an Audio Source (Unity's AudioSource.PlayClipAtPoint). "
                   "sound is a path inside Assets with its extension (.wav, .mp3, .ogg, .flac, .mid or .midi). gain and pitch default to 1. Several can play at once."),
            Method("Play2D", {Param("sound", "string"), Param("gain", "number?"), Param("pitch", "number?")}, {},
                   "Plays a sound once, the same everywhere: no position, distance or direction. For UI clicks, pickups, announcer lines."),
        }));
    }

    // Audio.PlayAt / Audio.Play2D's sound, gain and pitch.
    std::string OneShotSound(const luau::object& sound, const char* function) {
        if (sound.get_type() != luau::type::string)
            throw luau::error(std::string(function) + ": sound must be a string, e.g. \"Sounds/explosion\"");

        const std::string name = sound.as<std::string>();
        if (!SoundManager::HasSound(name))
            throw luau::error(std::string(function) + ": there is no sound \"" + name + "\" (a .wav, .mp3, .ogg, .flac, .mid or .midi inside Assets, with its extension)");

        return name;
    }

    float OneShotNumber(const luau::object& value, const char* function, const char* name, const float minimum) {
        if (value.get_type() == luau::type::lua_nil) return 1.0f;
        if (value.get_type() != luau::type::number) throw luau::error(std::string(function) + ": " + name + " must be a number");
        return std::max(value.as<float>(), minimum);
    }

}

static const char *RayHitTypeToString(const RayHitType type) {
    switch (type) {
        case RayHitType::Entity: return "Entity";
        case RayHitType::Wall: return "Wall";
        case RayHitType::SectorFloor: return "SectorFloor";
        case RayHitType::SectorCeiling: return "SectorCeiling";
        case RayHitType::Linedef: return "Linedef";
        default: return "None";
    }
}

void LuaScriptSystem::RegisterGameBindings(luau::state &lua) {
    RegisterGameMetadata();

    const luau::object existing = lua["Game"];
    luau::table game;

    if (existing.get_type() == luau::type::table) game = existing.as<luau::table>();
    else {
        if (existing.get_type() != luau::type::lua_nil)
            spdlog::warn("Replacing Lua global 'Game' because it is not a table");

        game = lua.create_named_table("Game");
    }

    // Only queues the switch; RuntimeSession does it once this frame is over.
    // The file is checked here so a wrong name is an error at the call.
    game.set_function("LoadLevel", [](const luau::object& value) {
        if (value.get_type() != luau::type::string)
            throw luau::error("Game.LoadLevel expects a level name (string)");

        const std::string levelName = LevelSerialization::CleanLevelName(value.as<std::string>());

        if (levelName.empty()) throw luau::error("Game.LoadLevel expects a level name, got an empty string");

        std::string errorMessage;
        if (LevelSerialization::FindLevelPath(levelName, &errorMessage).empty())
            throw luau::error("Game.LoadLevel: " + errorMessage);

        LevelSystem::RequestLevelLoad(levelName);
    });

    game.set_function("LoadNextLevel", []() {
        const std::string levelName = LevelManager::NextLevelName();

        std::string errorMessage;
        if (LevelSerialization::FindLevelPath(levelName, &errorMessage).empty())
            throw luau::error("Game.LoadNextLevel: " + errorMessage);

        LevelSystem::RequestLevelLoad(levelName);
    });

    // Project Settings > Levels as a fresh list of plain tables, from 1.
    game.set_function("Levels", [](const luau::this_state state) {
        luau::state_view lua(state);
        const std::filesystem::path assetsPath = ProjectManager::GetAssetsPath();
        const std::string currentName = LevelManager::HasCurrentLevel() ? LevelManager::CurrentLevel().name : std::string();

        luau::table list = lua.create_table();
        int index = 0;

        for (const LevelManager::OrderedLevel& level : LevelManager::OrderedLevels()) {
            std::filesystem::path relative = level.file.lexically_relative(assetsPath);
            if (relative.empty() || relative.native().starts_with(std::filesystem::path("..").native())) relative = level.file.filename();
            relative.replace_extension();

            luau::table entry = lua.create_table();
            entry["name"] = level.name;
            entry["index"] = ++index;
            entry["path"] = relative.generic_string();
            entry["isCurrent"] = level.name == currentName;

            // Works as level:Load() and level.Load().
            entry.set_function("Load", [name = level.name](luau::variadic_args) {
                std::string errorMessage;
                if (LevelSerialization::FindLevelPath(name, &errorMessage).empty())
                    throw luau::error("LevelInfo:Load: " + errorMessage);

                LevelSystem::RequestLevelLoad(name);
            });

            list[index] = entry;
        }

        return list;
    });

    // Saved games: queued like LoadLevel, done by RuntimeSession after the frame.
    const auto slotArgument = [](const luau::object& value, const char* function) {
        if (value.get_type() != luau::type::string) throw luau::error(std::string(function) + " expects a slot name (string)");
        std::string slot = value.as<std::string>();
        if (const std::string problem = GameSaves::SlotProblem(slot); !problem.empty())
            throw luau::error(std::string(function) + ": " + problem);
        return slot;
    };

    const auto infoTable = [](luau::state_view lua, const GameSaves::Info& info) {
        luau::table entry = lua.create_table();
        entry["slot"] = info.slot;
        entry["title"] = info.title;
        entry["level"] = info.level;
        entry["time"] = info.time;
        entry["date"] = info.date;
        return entry;
    };

    game.set_function("SaveGame", [slotArgument](const luau::object& slot, const luau::optional<std::string>& title) {
        GameSaves::RequestSave(slotArgument(slot, "Game.SaveGame"), title.value_or(std::string()));
    });

    game.set_function("LoadGame", [slotArgument](const luau::object& slot) {
        return GameSaves::RequestLoad(slotArgument(slot, "Game.LoadGame"));
    });

    game.set_function("HasSaveGame", [slotArgument](const luau::object& slot) {
        return GameSaves::Exists(slotArgument(slot, "Game.HasSaveGame"));
    });

    game.set_function("DeleteSaveGame", [slotArgument](const luau::object& slot) {
        return GameSaves::Delete(slotArgument(slot, "Game.DeleteSaveGame"));
    });

    game.set_function("GetSaveGames", [infoTable](const luau::this_state state) {
        luau::state_view lua(state);
        luau::table list = lua.create_table();
        int index = 0;
        for (const GameSaves::Info& info : GameSaves::List()) list[++index] = infoTable(lua, info);
        return list;
    });

    game.set_function("GetSaveGame", [slotArgument, infoTable](const luau::object& slot, const luau::this_state state) -> luau::object {
        luau::state_view lua(state);
        const std::optional<GameSaves::Info> info = GameSaves::GetInfo(slotArgument(slot, "Game.GetSaveGame"));
        if (!info) return luau::lua_nil;
        return infoTable(lua, *info);
    });

    // Game.LoadLevel(Game.levelName), from its saved file.
    game.set_function("RestartLevel", []() {
        const std::string levelName = LevelManager::CurrentLevel().name;

        std::string errorMessage;
        if (LevelSerialization::FindLevelPath(levelName, &errorMessage).empty())
            throw luau::error("Game.RestartLevel: " + errorMessage);

        LevelSystem::RequestLevelLoad(levelName);
    });

    // Freezes game time and frees the cursor for a pause menu. Nothing undoes
    // it on its own: set GameTime.timeScale and Cursor back to resume.
    game.set_function("Pause", []() {
        LevelSystem::PauseGame();
    });

    // Like Unity's Application.Quit: at the end of this frame the exported
    // game closes; in the editor, Play stops.
    game.set_function("Quit", []() {
        LevelSystem::RequestQuit();
    });

    // Game is a plain table, so levelName is served from its metatable: it
    // always reads the current level, and assigning to it is an error.
    luau::table gameMeta = lua.create_table();

    gameMeta[luau::meta_function::index] = [](const luau::table&, const luau::object& key, const luau::this_state state) -> luau::object {
        if (key.is<std::string>() && key.as<std::string>() == "levelName")
            return luau::make_object(state, LevelManager::CurrentLevel().name);

        if (key.is<std::string>() && key.as<std::string>() == "nextLevelName")
            return luau::make_object(state, LevelManager::NextLevelName());

        if (key.is<std::string>() && key.as<std::string>() == "levelIndex") {
            if (!LevelManager::HasCurrentLevel()) return luau::make_object(state, luau::lua_nil);

            const std::vector<std::string> levels = LevelManager::OrderedLevelNames();
            const auto found = std::ranges::find(levels, LevelManager::CurrentLevel().name);
            if (found == levels.end()) return luau::make_object(state, luau::lua_nil);

            return luau::make_object(state, static_cast<int>(found - levels.begin()) + 1);
        }

        if (key.is<std::string>() && key.as<std::string>() == "isEditor")
            return luau::make_object(state, !BuildVariant::IsStandalone());

        if (key.is<std::string>() && key.as<std::string>() == "isExported")
            return luau::make_object(state, BuildVariant::IsStandalone());

        return luau::make_object(state, luau::lua_nil);
    };

    gameMeta[luau::meta_function::new_index] = [](luau::table self, const luau::object& key, const luau::object& value) {
        if (key.is<std::string>() && key.as<std::string>() == "levelName")
            throw luau::error("Game.levelName is read-only");

        if (key.is<std::string>() && key.as<std::string>() == "nextLevelName")
            throw luau::error("Game.nextLevelName is read-only");

        if (key.is<std::string>() && key.as<std::string>() == "levelIndex")
            throw luau::error("Game.levelIndex is read-only");

        if (key.is<std::string>() && key.as<std::string>() == "isEditor")
            throw luau::error("Game.isEditor is read-only");

        if (key.is<std::string>() && key.as<std::string>() == "isExported")
            throw luau::error("Game.isExported is read-only");

        self.raw_set(key, value);
    };

    game[luau::metatable_key] = gameMeta;

    // Game.CreateEntity(), Game.CreateEntity(isUIEntity), or
    // Game.CreateEntity(entity): a copy of an entity - a prefab instance
    // when `entity` came from an Entity field holding a prefab. A world
    // entity can also be given a position and a rotation (quaternion), like
    // Unity's Instantiate(original, position, rotation), each optional.
    game.set_function("CreateEntity", [](luau::this_state state, const luau::object argument,
                                         const luau::object position, const luau::object rotation) -> luau::object {
        Level& level = LevelManager::CurrentLevel();

        if (position.get_type() != luau::type::lua_nil && !position.is<Vector3>())
            throw luau::error("Game.CreateEntity: position must be a Vector3");
        if (rotation.get_type() != luau::type::lua_nil && !rotation.is<Vector4>())
            throw luau::error("Game.CreateEntity: rotation must be a Vector4 quaternion, e.g. mathT.QuaternionFromEuler(0, 90, 0)");

        const bool placed = position.get_type() != luau::type::lua_nil || rotation.get_type() != luau::type::lua_nil;
        const auto place = [&](const ID id) {
            if (!placed) return;

            const ScriptTransform transform{&level, id};
            if (position.get_type() != luau::type::lua_nil) transform.SetPosition(position.as<Vector3>());
            if (rotation.get_type() != luau::type::lua_nil) transform.SetRotation(rotation.as<Vector4>());
        };
        const auto throwIfUI = [&](const bool isUIEntity) {
            if (placed && isUIEntity)
                throw luau::error("Game.CreateEntity: a UI entity has no Transform to place - set its uiTransform.position instead");
        };

        if (argument.is<ScriptEntity>()) {
            const ScriptEntity source = argument.as<ScriptEntity>();
            Entity* original = source.GetEntity();
            if (original == nullptr) return luau::make_object(state, luau::lua_nil);

            throwIfUI(source.level->transforms.Get(original->id) == nullptr);

            ID newID = INVALID_ID;
            std::vector<ID> children; // copied with it, following it
            if (const std::string prefab = Prefab::ScriptCopyReference(source.level); !prefab.empty()) {
                newID = Prefab::Instantiate(level, *source.level, prefab);
                children = level.GetEntityDescendants(newID);
            }
            else if (source.level == &level) {
                std::vector<ID> copies = level.CopyEntityWithChildren(original->id);
                if (!copies.empty()) {
                    newID = copies.front();
                    children.assign(copies.begin() + 1, copies.end());
                }
            }

            if (newID == INVALID_ID) return luau::make_object(state, luau::lua_nil);

            place(newID);
            if (!children.empty()) level.PlaceEntityDescendants(newID);
            LuaScriptRuntime::QueueEntityScriptsStart(newID);
            for (const ID childID : children) LuaScriptRuntime::QueueEntityScriptsStart(childID);

            // So its own dispatches can be reached, as with a Spawn Prefab dispatch.
            EventSystem::CreateRegistry(level);

            return luau::make_object(state, ScriptEntity{&level, newID});
        }

        const bool isUIEntity = argument.is<bool>() && argument.as<bool>();
        throwIfUI(isUIEntity);

        const ID newID = level.CreateEntity(isUIEntity);
        place(newID);
        return luau::make_object(state, ScriptEntity{&level, newID});
    });

    game.set_function("FindEntity", [](luau::this_state state, const std::string& name) -> luau::object {
        Level& level = LevelManager::CurrentLevel();

        for (const Entity& candidate : level.entities)
            if (candidate.name == name) return luau::make_object(state, ScriptEntity{&level, candidate.id});

        return luau::make_object(state, luau::lua_nil);
    });

    game.set_function("FindEntities", [](const std::string& name) -> luau::as_table_t<std::vector<ScriptEntity>> {
        Level& level = LevelManager::CurrentLevel();
        std::vector<ScriptEntity> result;

        for (const Entity& candidate : level.entities)
            if (candidate.name == name) result.push_back({&level, candidate.id});

        return luau::as_table(std::move(result));
    });

    game.set_function("FindEntitiesWithTag", [](const std::string& tag) -> luau::as_table_t<std::vector<ScriptEntity>> {
        Level& level = LevelManager::CurrentLevel();
        std::vector<ScriptEntity> result;

        for (const Entity& candidate : level.entities) {
            const ScriptEntity entity{&level, candidate.id};
            if (entity.HasTag(tag)) result.push_back(entity);
        }

        return luau::as_table(std::move(result));
    });

    // Game.FindNearestWithTag(tag, from, [maxDistance]). `from` is a point,
    // or an Entity: measured from its position and never the answer itself.
    // Like Unity's tag lookups, disabled entities are skipped.
    game.set_function("FindNearestWithTag", [](luau::this_state state, const std::string& tag, const luau::object from,
                                               const luau::object maxDistance) -> luau::object {
        Level& level = LevelManager::CurrentLevel();

        Vector3 origin;
        ID self = INVALID_ENTITY_ID;

        if (from.is<ScriptEntity>()) {
            self = IDInLevel(from.as<ScriptEntity>(), level);
            const ComponentTransform* transform = level.transforms.Get(self);
            if (transform == nullptr) return luau::make_object(state, luau::lua_nil); // gone, or a UI entity
            origin = transform->position;
        }
        else if (from.is<Vector3>()) origin = from.as<Vector3>();
        else throw luau::error("Game.FindNearestWithTag: from must be a Vector3 or an Entity");

        float limit = std::numeric_limits<float>::infinity();
        if (maxDistance.get_type() != luau::type::lua_nil) {
            if (maxDistance.get_type() != luau::type::number) throw luau::error("Game.FindNearestWithTag: maxDistance must be a number");
            limit = maxDistance.as<float>();
            if (limit < 0.0f) return luau::make_object(state, luau::lua_nil);
        }

        const std::optional<TagId> tagId = TagRegistry::Find(tag);
        if (!tagId.has_value()) return luau::make_object(state, luau::lua_nil);

        ID nearest = INVALID_ENTITY_ID;
        float nearestSq = limit * limit;

        for (const Entity& candidate : level.entities) {
            if (candidate.id == self || !level.IsEntityActive(candidate)) continue;
            if (std::ranges::find(candidate.tagIds, *tagId) == candidate.tagIds.end()) continue;

            const ComponentTransform* transform = level.transforms.Get(candidate.id);
            if (transform == nullptr) continue;

            // <= so a maxDistance of exactly the distance still counts.
            const float distanceSq = Vector3Math::LengthSquared(transform->position - origin);
            if (distanceSq <= nearestSq && (nearest == INVALID_ENTITY_ID || distanceSq < nearestSq)) {
                nearest = candidate.id;
                nearestSq = distanceSq;
            }
        }

        if (nearest == INVALID_ENTITY_ID) return luau::make_object(state, luau::lua_nil);
        return luau::make_object(state, ScriptEntity{&level, nearest});
    });

    // Game.OverlapSphere(center, radius, [tag]): like Unity's
    // Physics.OverlapSphere, every entity with an active collider (triggers
    // included) touching the sphere - once each, nearest first. Walls don't
    // block it.
    game.set_function("OverlapSphere", [](const luau::object center, const luau::object radius, const luau::object tag)
                                          -> luau::as_table_t<std::vector<ScriptEntity>> {
        if (!center.is<Vector3>()) throw luau::error("Game.OverlapSphere: center must be a Vector3");
        if (radius.get_type() != luau::type::number) throw luau::error("Game.OverlapSphere: radius must be a number");
        if (tag.get_type() != luau::type::lua_nil && tag.get_type() != luau::type::string)
            throw luau::error("Game.OverlapSphere: tag must be a string");

        Level& level = LevelManager::CurrentLevel();
        const Vector3 point = center.as<Vector3>();
        const float reach = std::max(radius.as<float>(), 0.0f);

        std::optional<TagId> tagId;
        if (tag.get_type() == luau::type::string) {
            tagId = TagRegistry::Find(tag.as<std::string>());
            if (!tagId.has_value()) return luau::as_table(std::vector<ScriptEntity>{});
        }

        // Entity -> its distance from the centre, for sorting.
        std::vector<std::pair<float, ID>> found;

        // Only enabled entities' active colliders are in this range.
        for (const ComponentCollider& collider : level.colliders.ActiveColliders()) {
            if (std::ranges::find(found, collider.ownerID, &std::pair<float, ID>::second) != found.end()) continue;

            const ComponentTransform* transform = level.transforms.Get(collider.ownerID);
            if (!PhysicsSystem::ColliderOverlapsSphere(*transform, collider, point, reach)) continue;

            if (tagId.has_value()) {
                const Entity* owner = level.GetEntity(collider.ownerID);
                if (owner == nullptr || std::ranges::find(owner->tagIds, *tagId) == owner->tagIds.end()) continue;
            }

            found.emplace_back(Vector3Math::LengthSquared(transform->position - point), collider.ownerID);
        }

        std::ranges::sort(found);

        std::vector<ScriptEntity> result;
        result.reserve(found.size());
        for (const auto& [distanceSq, id] : found) result.push_back(ScriptEntity{&level, id});

        return luau::as_table(std::move(result));
    });

    // Event variables, level or global, found by name. Never creates one.
    const auto variableValue = [](const std::string& name, const char* function) -> float& {
        Level& level = LevelManager::CurrentLevel();
        const std::optional<EventVariableID> id = level.FindEventVariable(name);
        float* value = id ? level.GetEventVariableValue(*id) : nullptr;

        if (!value) throw luau::error(std::string(function) + ": no event variable named \"" + name + "\"");
        return *value;
    };

    game.set_function("GetVariable", [variableValue](const std::string& name) {
        return variableValue(name, "Game.GetVariable");
    });

    game.set_function("SetVariable", [variableValue](const std::string& name, const float value) {
        variableValue(name, "Game.SetVariable") = value;
    });

    game.set_function("GetEntity", [](luau::this_state state, const ID id) -> luau::object {
        Level& level = LevelManager::CurrentLevel();

        if (level.GetEntity(id) == nullptr) return luau::make_object(state, luau::lua_nil);

        return luau::make_object(state, ScriptEntity{&level, id});
    });

    game.set_function("GetEntities", []() -> luau::as_table_t<std::vector<ScriptEntity>> {
        Level& level = LevelManager::CurrentLevel();
        std::vector<ScriptEntity> result;
        result.reserve(level.entities.size());

        for (const Entity& candidate : level.entities) result.push_back({&level, candidate.id});

        return luau::as_table(std::move(result));
    });

    // Same lookup that decides which sector an entity is in.
    const auto sectorAt = [](const luau::this_state state, const Vector2 point) -> luau::object {
        Level& level = LevelManager::CurrentLevel();

        const int index = MapQueries::FindSectorContainingPoint(level.sectors, point);
        if (index < 0) return luau::make_object(state, luau::lua_nil);

        return luau::make_object(state, ScriptSector{&level, level.sectors[index].id});
    };

    game.set_function("GetSectorAt", luau::overload(
        [sectorAt](const luau::this_state state, const Vector2& position) { return sectorAt(state, position); },
        [sectorAt](const luau::this_state state, const Vector3& position) {
            return sectorAt(state, {position.x, position.z});
        }
    ));

    // ---- Sky (Level::sky) ----
    luau::table skyMode = lua.create_named_table("SkyMode");
    for (const SkyModeInfo& mode : SKY_MODES) skyMode[mode.name] = static_cast<int>(mode.mode);

    luau::table skyFace = lua.create_named_table("SkyFace");
    for (const SkyFaceInfo& face : SKY_FACES) skyFace[face.name] = static_cast<int>(face.face);

    // Functions are plain fields (called with `.`); the settings go through
    // the metatable to the current level's SkySettings.
    luau::table sky = lua.create_table();

    // One-shot sounds, on the event system's temporary sources (the same as
    // a Play Sound dispatch), so they are cleaned up the same way.
    luau::table audio = lua.create_named_table("Audio");

    audio.set_function("PlayAt", [](const luau::object sound, const luau::object position, const luau::object gain,
                                    const luau::object pitch) {
        const std::string name = OneShotSound(sound, "Audio.PlayAt");
        if (!position.is<Vector3>()) throw luau::error("Audio.PlayAt: position must be a Vector3");

        // OpenAL takes no pitch of 0 or less.
        EventSystem::PlayOneShot(name, OneShotNumber(gain, "Audio.PlayAt", "gain", 0.0f),
                                 OneShotNumber(pitch, "Audio.PlayAt", "pitch", 0.01f), position.as<Vector3>());
    });

    audio.set_function("Play2D", [](const luau::object sound, const luau::object gain, const luau::object pitch) {
        const std::string name = OneShotSound(sound, "Audio.Play2D");
        EventSystem::PlayOneShot(name, OneShotNumber(gain, "Audio.Play2D", "gain", 0.0f),
                                 OneShotNumber(pitch, "Audio.Play2D", "pitch", 0.01f), std::nullopt);
    });

    sky.set_function("SetCubemapFace", [](const int face, const std::string& path) {
        CurrentSky().Face(ToSkyFace(face, "Game.Sky.SetCubemapFace")) = path;
    });
    sky.set_function("GetCubemapFace", [](const int face) {
        return CurrentSky().Face(ToSkyFace(face, "Game.Sky.GetCubemapFace"));
    });
    sky.set_function("Reset", [] {
        SkySettings& current = CurrentSky();
        const float spin = current.spin;
        current = LevelSystem::StartingSky();
        current.spin = spin;
    });

    InstallProperties(lua, sky, &SkyProperties, &CurrentSky);
    game["Sky"] = sky;

    luau::table rayType = lua.create_named_table("RayType");
    for (const RayTypeInfo& info : RAY_TYPES) rayType[info.name] = static_cast<int>(info.type);

    game.set_function("Raycast",
                      [](luau::this_state state,
                         const Vector3 &pos,
                         const Vector3 &dir,
                         const float length,
                         const ID ignoredID,
                         const bool requireCollider,
                         const luau::optional<int> type,
                         const LuaRayHit::TagNames& requiredTags,
                         const LuaRayHit::TagNames& ignoredTags) -> luau::object {
                          Level &level = LevelManager::CurrentLevel();

                          return LuaRayHit::ToLua(state, level, GameFunctions::Raycast(
                              level,
                              pos,
                              dir,
                              length,
                              ignoredID,
                              requireCollider,
                              LuaRayHit::ToRayType(type, "Game.Raycast"),
                              LuaRayHit::ToTagFilter(requiredTags, ignoredTags)
                          ));
                      }
    );

    game.set_function("Raycast2D",
                      [](luau::this_state state,
                         const Vector3 &pos,
                         const Vector3 &dir,
                         const float length,
                         const ID ignoredID,
                         const bool requireCollider,
                         const luau::optional<int> type,
                         const LuaRayHit::TagNames& requiredTags,
                         const LuaRayHit::TagNames& ignoredTags) -> luau::object {
                          Level &level = LevelManager::CurrentLevel();

                          return LuaRayHit::ToLua(state, level, GameFunctions::Raycast2D(
                              level,
                              pos,
                              dir,
                              length,
                              ignoredID,
                              requireCollider,
                              LuaRayHit::ToRayType(type, "Game.Raycast2D"),
                              LuaRayHit::ToTagFilter(requiredTags, ignoredTags)
                          ));
                      }
    );

    game.set_function("EmitParticles", [](const luau::object prefab, const Vector3& position, const luau::optional<Vector3> direction, const luau::optional<float> scale) -> int {
        Level& level = LevelManager::CurrentLevel();

        const Level* source = nullptr;
        ID owner = INVALID_ID;
        if (prefab.is<ScriptEntity>()) {
            const ScriptEntity entity = prefab.as<ScriptEntity>();
            if (entity.IsValid()) source = entity.level;
            owner = entity.ownerID;
        }
        else if (prefab.get_type() == luau::type::string) {
            source = Prefab::Get(prefab.as<std::string>());
            if (source != nullptr) owner = Prefab::RootOf(*source).id;
        }
        else throw luau::error("Game.EmitParticles: prefab must be an Entity field holding a prefab, or a path");

        if (source == nullptr) return 0;

        int made = 0;
        for (const ComponentParticleEmitter& emitter : source->particleEmitters.components) {
            if (emitter.ownerID != owner || !emitter.isActive) continue;
            made += ParticleSystem::Emit(level, emitter, position + emitter.offset, direction.value_or(emitter.direction), -1, scale.value_or(1.0f));
        }
        return made;
    });

    game.set_function("StainSurface", [](const Vector3& origin, const Vector3& direction, const float length, const std::string& texture, const float size,
                                         const luau::optional<Vector4> color, const luau::optional<float> lifetime, const luau::optional<std::string> noStainTag) {
        return ParticleSystem::StainSurface(LevelManager::CurrentLevel(), origin, direction, length, texture, size,
                                            color.value_or(Vector4{1.0f, 1.0f, 1.0f, 1.0f}), lifetime.value_or(0.0f),
                                            noStainTag.has_value() ? TagRegistry::Find(*noStainTag).value_or(NO_TAG) : NO_TAG);
    });

    game.set_function("ClearStains", [] { ParticleSystem::ClearStains(); });

    game.set_function("Signal", [](const std::string& name, const luau::optional<ScriptEntity> instigator) {
        Level& level = LevelManager::CurrentLevel();
        EventSystem::Signal(level, name, instigator ? IDInLevel(*instigator, level) : INVALID_ID);
    });

    luau::table messageAnchor = lua.create_named_table("MessageAnchor");
    for (const NamedValue& anchor : MESSAGE_ANCHORS) messageAnchor[anchor.name] = anchor.value;

    luau::table textAlign = lua.create_named_table("TextAlign");
    for (const NamedValue& align : TEXT_ALIGNS) textAlign[align.name] = align.value;

    // Functions are plain fields (called with `.`); the style properties go
    // through the metatable to the current level's message template.
    luau::table messageBox = lua.create_table();

    messageBox.set_function("SetMessage", [](const std::string& text, const luau::optional<Vector3> color,
                                             const luau::optional<float> duration) {
        const float seconds = duration.value_or(3.0f);
        if (!(seconds > 0.0f))
            throw luau::error("Game.MessageBox.SetMessage expects a duration above 0, got " + std::to_string(seconds));

        EventSystem::ShowMessage(LevelManager::CurrentLevel(), LEVEL_MESSAGE_TEMPLATE, text,
                                 color.value_or(Vector3{255.0f, 255.0f, 255.0f}), seconds);
    });

    messageBox.set_function("Show", [](const std::string& text, const luau::optional<std::string> templateName,
                                       const luau::optional<Vector3> color, const luau::optional<float> duration) {
        if (duration && !(*duration > 0.0f))
            throw luau::error("Game.MessageBox.Show expects a duration above 0, got " + std::to_string(*duration));

        EventSystem::ShowMessage(LevelManager::CurrentLevel(),
                                 templateName ? MessageTemplateNamed(*templateName) : LEVEL_MESSAGE_TEMPLATE, text,
                                 color ? std::optional<Vector3>(*color) : std::nullopt,
                                 duration ? std::optional<float>(*duration) : std::nullopt);
    });

    messageBox.set_function("Clear", [] { EventSystem::ClearMessages(); });
    messageBox.set_function("IsTyping", [] { return EventSystem::IsTypingMessage(); });
    messageBox.set_function("FinishTyping", [] { EventSystem::FinishTypingMessages(); });
    messageBox.set_function("Reset", [] { EventSystem::ResetMessageStyle(LevelManager::CurrentLevel()); });

    messageBox.set_function("GetMessages", [](const luau::this_state state) {
        luau::state_view view(state);
        luau::table texts = view.create_table();

        // Top to bottom: CurrentMessages is oldest first and the newest is drawn at the top.
        const std::vector<EventSystem::Message> messages = EventSystem::CurrentMessages();
        int index = 1;
        for (auto it = messages.rbegin(); it != messages.rend(); ++it) texts[index++] = it->text;
        return texts;
    });

    InstallProperties(lua, messageBox, &MessageBoxProperties, &CurrentMessageStyle);

    game["MessageBox"] = messageBox;

    game.set_function("NoiseAlert", [](const ScriptEntity& target, const luau::optional<ScriptEntity> emitter) {
        Level& level = LevelManager::CurrentLevel();
        const ID targetID = IDInLevel(target, level);
        const ComponentTransform* source = level.transforms.Get(emitter ? IDInLevel(*emitter, level) : targetID);
        if (source == nullptr || targetID == INVALID_ID) return;

        MonsterAISystem::NoiseAlert(level, targetID, MapQueries::FindSectorContainingPoint(level.sectors, {source->position.x, source->position.z}));
    });

    game.set_function("LineOfSight", [](const Vector3& from, const Vector3& to) {
        Level& level = LevelManager::CurrentLevel();
        return GameFunctions::LineOfSight(level, from, to) && !CollisionMeshes::BlocksLine(level, from, to, INVALID_ENTITY_ID, INVALID_ENTITY_ID);
    });
}

RayType LuaRayHit::ToRayType(const luau::optional<int>& value, const char* function) {
    if (!value) return RayType::GENERAL;

    if (*value < 0 || *value >= static_cast<int>(RayType::COUNT))
        throw luau::error(std::string(function) + " expects a RayType value, e.g. RayType.Interact");

    return static_cast<RayType>(*value);
}

RayTagFilter LuaRayHit::ToTagFilter(const TagNames& required, const TagNames& ignored) {
    const auto find = [](const TagNames& names, std::vector<TagId>& tags) {
        if (!names) return;
        for (const std::string& name : *names) tags.push_back(TagRegistry::Find(name).value_or(NO_TAG));
    };

    RayTagFilter filter;
    find(required, filter.required);
    find(ignored, filter.ignored);
    return filter;
}

luau::object LuaRayHit::ToLua(luau::state_view lua, Level &level, const std::optional<RayHit> &hit) {
    if (!hit.has_value()) return luau::make_object(lua, luau::lua_nil);

    luau::table result = lua.create_table();

    result["type"] = RayHitTypeToString(hit->type);
    result["typeID"] = static_cast<int>(hit->type);
    result["position"] = hit->position;
    result["distance"] = hit->distance;
    result["normal"] = hit->normal;

    result["entityID"] = hit->entity != nullptr
                             ? hit->entity->id
                             : INVALID_ENTITY_ID;

    result["wallID"] = hit->wall != nullptr
                           ? hit->wall->id
                           : INVALID_ID;

    result["sectorID"] = hit->sector != nullptr
                             ? hit->sector->id
                             : INVALID_ID;

    // Linedefs have no Lua object, only their ID.
    result["linedefID"] = hit->linedef != nullptr
                              ? hit->linedef->id
                              : INVALID_ID;

    if (hit->entity != nullptr) {
        result["entity"] = ScriptEntity{
            .level = &level,
            .ownerID = hit->entity->id
        };
    }
    else result["entity"] = luau::lua_nil;

    if (hit->wall != nullptr) {
        result["wall"] = ScriptWall{
            .level = &level,
            .wallID = hit->wall->id
        };
    }
    else result["wall"] = luau::lua_nil;

    if (hit->sector != nullptr) {
        result["sector"] = ScriptSector {
            .level = &level,
            .sectorID = hit->sector->id
        };
    }
    else result["sector"] = luau::lua_nil;

    // Which of the sector's floors (1-based) a floor or ceiling hit is on.
    if (hit->sector != nullptr && hit->sectorFloorIndex >= 0) result["floorIndex"] = hit->sectorFloorIndex + 1;
    else result["floorIndex"] = luau::lua_nil;

    return luau::make_object(lua, result);
}