#ifndef TILKY_PROJECT_MESSAGETEMPLATES_HPP
#define TILKY_PROJECT_MESSAGETEMPLATES_HPP

// Project Settings > Message Templates: the looks messages on screen can have
// (ProjectSettings.json, "messageTemplates"). Show Message dispatches, locked
// doors and lifts and Game.MessageBox.Show pick one; those that don't use the
// level's pick (WorldSettings::messageTemplate). Each template's messages
// stack on their own.

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Objects/MessageStyle.hpp"

struct Level;

struct MessageTemplate {
    MessageTemplateID id = DEFAULT_MESSAGE_TEMPLATE_ID;
    std::string name; // unique: scripts name templates by it
    Vector3 color = {1.0f, 1.0f, 1.0f}; // the text's, 0-1
    float duration = 3.0f;              // seconds
    MessageStyle style;

    bool operator==(const MessageTemplate&) const = default;
};

namespace MessageTemplates {
    // ProjectSettings.json key, never change.
    inline constexpr const char* SETTINGS_KEY = "messageTemplates";
    // The first template's name. It can't be renamed or deleted.
    inline constexpr const char* DEFAULT_NAME = "Default";

    // Default first, then in the order they were made.
    const std::vector<MessageTemplate>& All();

    // Null: no such template.
    MessageTemplate* Find(MessageTemplateID id);
    const MessageTemplate* FindByName(const std::string& name);

    // Find, or Default for an ID that is gone (warned about once).
    const MessageTemplate& GetOrDefault(MessageTemplateID id);

    // What `id` means in `level`: LEVEL_MESSAGE_TEMPLATE is the level's pick.
    const MessageTemplate& Resolve(const Level& level, MessageTemplateID id);
    // Its look there, a script's changes to the level's template included.
    const MessageStyle& StyleIn(const Level& level, MessageTemplateID id);

    // A copy of `source` (Default if it's gone) named `baseName`, or
    // "baseName 2" and so on when that is taken.
    MessageTemplateID Create(const std::string& baseName, MessageTemplateID source = DEFAULT_MESSAGE_TEMPLATE_ID);
    // False: empty, taken, or Default's.
    bool Rename(MessageTemplateID id, const std::string& name);
    bool Delete(MessageTemplateID id); // false for Default

    bool LoadFromProjectSettings(const std::filesystem::path& settingsPath);
    void WriteToProjectSettings(nlohmann::json& settings);

    // BACKWARD COMPATIBILITY: levels saved before templates each had their
    // own style. Points the level at the template made from that style,
    // making "<level> Messages" the first time a style is seen. The untouched
    // style is Default. Styles are remembered, so a level file that is never
    // saved again keeps finding its template however that is edited since.
    void ConvertLevelStyle(Level& level);
    // True once after ConvertLevelStyle made templates: the editor saves the
    // project settings then.
    bool TakeConverted();

    // An asset was renamed or moved. True if a template named it.
    bool RenameFontReference(const std::string& oldReference, const std::string& newReference);
    bool RenameTextureReference(const std::string& oldReference, const std::string& newReference);
    bool RenameSoundReference(const std::string& oldReference, const std::string& newReference);

    nlohmann::json StyleToJson(const MessageStyle& style);
    // Missing fields keep their defaults; a bad one is skipped with a warning.
    MessageStyle StyleFromJson(const nlohmann::json& j);
}

#endif
