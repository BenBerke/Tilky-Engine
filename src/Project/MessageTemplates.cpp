#include "Headers/Project/MessageTemplates.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <random>
#include <unordered_set>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Objects/Level.hpp"

namespace MessageTemplates {
namespace {
    using json = nlohmann::json;

    MessageTemplate DefaultTemplate() {
        MessageTemplate made;
        made.name = DEFAULT_NAME;
        return made;
    }

    std::vector<MessageTemplate> templates = {DefaultTemplate()};

    // Level styles already turned into templates, as the files have them, and
    // the template each became (gone, if the user deleted it since).
    struct Conversion {
        MessageStyle style;
        MessageTemplateID id;
    };
    std::vector<Conversion> conversions;
    bool converted = false;

    std::unordered_set<MessageTemplateID> warnedMissing;

    bool IDInUse(const MessageTemplateID id) {
        return id <= DEFAULT_MESSAGE_TEMPLATE_ID || Find(id) != nullptr ||
               std::ranges::any_of(conversions, [&](const Conversion& conversion) { return conversion.id == id; });
    }

    // Random, so a level copied from another project never names one of this
    // project's templates by accident.
    MessageTemplateID NewID() {
        static std::mt19937 generator{std::random_device{}()};
        MessageTemplateID id;
        do id = static_cast<MessageTemplateID>(generator()); while (IDInUse(id));
        return id;
    }

    // The same style always gets the same ID: an exported game converts its
    // levels again on every run, and its saved games hold the ID.
    MessageTemplateID IDForStyle(const MessageStyle& style) {
        std::uint32_t hash = 2166136261u;
        for (const char c : StyleToJson(style).dump()) hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
        while (IDInUse(hash)) ++hash;
        return hash;
    }

    std::string FreeName(const std::string& baseName) {
        std::string name = baseName;
        for (int number = 2; FindByName(name) != nullptr; ++number) name = baseName + " " + std::to_string(number);
        return name;
    }

    // Applies `replace` to every style kept here. True if one changed.
    bool RenameIn(std::string MessageStyle::* field, const std::string& oldReference, const std::string& newReference) {
        if (oldReference.empty()) return false;
        bool changed = false;
        const auto replace = [&](MessageStyle& style) {
            if (style.*field != oldReference) return;
            style.*field = newReference;
            changed = true;
        };
        for (MessageTemplate& entry : templates) replace(entry.style);
        // Level files are renamed in too, and must still match.
        for (Conversion& conversion : conversions) replace(conversion.style);
        return changed;
    }

    // MessageStyle enums by name, in enum order, so files never depend on enum values.
    constexpr const char* kMessageAnchorNames[] = {
        "top_left", "top_center", "top_right",
        "middle_left", "center", "middle_right",
        "bottom_left", "bottom_center", "bottom_right"
    };
    constexpr const char* kMessageTextAlignNames[] = {"left", "center", "right"};

    template <typename Enum, size_t N>
    void ReadEnumByName(const json& j, const char* key, const char* const (&names)[N], Enum& out) {
        if (!j.contains(key)) return;
        const std::string name = j.at(key).get<std::string>();
        for (size_t i = 0; i < N; ++i)
            if (name == names[i]) {
                out = static_cast<Enum>(i);
                return;
            }
        spdlog::warn("Message style: unknown {} \"{}\", ignored", key, name);
    }
}

const std::vector<MessageTemplate>& All() { return templates; }

MessageTemplate* Find(const MessageTemplateID id) {
    const auto it = std::ranges::find(templates, id, &MessageTemplate::id);
    return it != templates.end() ? &*it : nullptr;
}

const MessageTemplate* FindByName(const std::string& name) {
    const auto it = std::ranges::find(templates, name, &MessageTemplate::name);
    return it != templates.end() ? &*it : nullptr;
}

const MessageTemplate& GetOrDefault(const MessageTemplateID id) {
    if (const MessageTemplate* found = Find(id)) return *found;
    if (warnedMissing.insert(id).second)
        spdlog::warn("Message template #{} no longer exists; its messages use \"{}\"", id, DEFAULT_NAME);
    return templates.front();
}

const MessageTemplate& Resolve(const Level& level, const MessageTemplateID id) {
    return GetOrDefault(id == LEVEL_MESSAGE_TEMPLATE ? level.worldSettings.messageTemplate : id);
}

const MessageStyle& StyleIn(const Level& level, const MessageTemplateID id) {
    const MessageTemplate& resolved = Resolve(level, id);
    const std::optional<MessageStyle>& changed = level.worldSettings.messageStyleOverride;
    return changed && resolved.id == Resolve(level, LEVEL_MESSAGE_TEMPLATE).id ? *changed : resolved.style;
}

MessageTemplateID Create(const std::string& baseName, const MessageTemplateID source) {
    const MessageTemplate* original = Find(source);
    MessageTemplate made = original != nullptr ? *original : templates.front();
    made.id = NewID();
    made.name = FreeName(baseName);
    templates.push_back(std::move(made));
    return templates.back().id;
}

bool Rename(const MessageTemplateID id, const std::string& name) {
    MessageTemplate* found = Find(id);
    if (found == nullptr || id == DEFAULT_MESSAGE_TEMPLATE_ID || name.empty()) return false;
    if (found->name == name) return true;
    if (FindByName(name) != nullptr) return false;
    found->name = name;
    return true;
}

bool Delete(const MessageTemplateID id) {
    if (id == DEFAULT_MESSAGE_TEMPLATE_ID) return false;
    return std::erase_if(templates, [&](const MessageTemplate& entry) { return entry.id == id; }) > 0;
}

bool LoadFromProjectSettings(const std::filesystem::path& settingsPath) {
    templates = {DefaultTemplate()};
    conversions.clear();
    warnedMissing.clear();
    converted = false;

    try {
        if (!AssetFS::Exists(settingsPath)) return true;

        std::string text;
        if (!AssetFS::ReadFile(settingsPath, text)) {
            spdlog::error("Failed to open project settings: {}", settingsPath.string());
            return false;
        }

        const json root = json::parse(text);
        const auto data = root.find(SETTINGS_KEY);
        if (data == root.end() || !data->is_object()) return true; // older project

        if (const auto list = data->find("templates"); list != data->end() && list->is_array()) {
            for (const json& entry : *list) {
                try {
                    MessageTemplate loaded;
                    loaded.id = entry.at("id").get<MessageTemplateID>();
                    loaded.name = entry.at("name").get<std::string>();
                    if (const auto color = entry.find("color"); color != entry.end())
                        loaded.color = {color->at(0).get<float>(), color->at(1).get<float>(), color->at(2).get<float>()};
                    loaded.duration = std::max(0.0f, entry.value("duration", loaded.duration));
                    if (const auto style = entry.find("style"); style != entry.end() && style->is_object())
                        loaded.style = StyleFromJson(*style);

                    if (loaded.id == DEFAULT_MESSAGE_TEMPLATE_ID) {
                        loaded.name = DEFAULT_NAME;
                        templates.front() = std::move(loaded);
                    }
                    else if (loaded.id == LEVEL_MESSAGE_TEMPLATE || loaded.name.empty() || Find(loaded.id) || FindByName(loaded.name))
                        spdlog::warn("Project settings: message template \"{}\" (#{}) is a duplicate or has no name, skipped", loaded.name, loaded.id);
                    else templates.push_back(std::move(loaded));
                }
                catch (const std::exception& error) {
                    spdlog::warn("Project settings: a message template was skipped: {}", error.what());
                }
            }
        }

        if (const auto list = data->find("convertedLevelStyles"); list != data->end() && list->is_array())
            for (const json& entry : *list)
                if (entry.is_object() && entry.contains("style") && entry.at("style").is_object())
                    conversions.push_back({StyleFromJson(entry.at("style")), entry.value("template", DEFAULT_MESSAGE_TEMPLATE_ID)});
        return true;
    }
    catch (const std::exception& error) {
        spdlog::error("Project settings: couldn't read \"{}\": {}", SETTINGS_KEY, error.what());
        return false;
    }
}

void WriteToProjectSettings(json& out) {
    json list = json::array();
    for (const MessageTemplate& entry : templates)
        list.push_back({
            {"id", entry.id},
            {"name", entry.name},
            {"color", {entry.color.x, entry.color.y, entry.color.z}},
            {"duration", entry.duration},
            {"style", StyleToJson(entry.style)}
        });

    json known = json::array();
    for (const Conversion& conversion : conversions)
        known.push_back({{"style", StyleToJson(conversion.style)}, {"template", conversion.id}});

    out[SETTINGS_KEY] = {{"templates", std::move(list)}, {"convertedLevelStyles", std::move(known)}};
}

void ConvertLevelStyle(Level& level) {
    std::optional<MessageStyle>& style = level.worldSettings.messageStyleOverride;
    if (!style) return;

    const auto known = std::ranges::find(conversions, *style, &Conversion::style);
    if (known != conversions.end()) level.worldSettings.messageTemplate = known->id;
    else if (*style == MessageStyle{}) level.worldSettings.messageTemplate = DEFAULT_MESSAGE_TEMPLATE_ID;
    else {
        MessageTemplate made;
        made.id = IDForStyle(*style);
        made.name = FreeName(level.name + " Messages");
        made.style = *style;
        conversions.push_back({*style, made.id});
        level.worldSettings.messageTemplate = made.id;
        spdlog::info("Level \"{}\"'s message box style is now the message template \"{}\"", level.name, made.name);
        templates.push_back(std::move(made));
        converted = true;
    }
    style.reset();
}

bool TakeConverted() { return std::exchange(converted, false); }

bool RenameFontReference(const std::string& oldReference, const std::string& newReference) {
    return RenameIn(&MessageStyle::font, oldReference, newReference);
}

bool RenameTextureReference(const std::string& oldReference, const std::string& newReference) {
    return RenameIn(&MessageStyle::backgroundTexture, oldReference, newReference);
}

bool RenameSoundReference(const std::string& oldReference, const std::string& newReference) {
    return RenameIn(&MessageStyle::typingSound, oldReference, newReference);
}

json StyleToJson(const MessageStyle& style) {
    const auto vec2 = [](const Vector2& v) { return json::array({v.x, v.y}); };
    const auto vec4 = [](const Vector4& v) { return json::array({v.x, v.y, v.z, v.w}); };

    json j = {
        {"font", style.font},
        {"fontSize", style.fontSize},
        {"anchor", kMessageAnchorNames[static_cast<size_t>(style.anchor)]},
        {"offset", vec2(style.offset)},
        {"align", kMessageTextAlignNames[static_cast<size_t>(style.align)]},
        {"wrapWidth", style.wrapWidth},
        {"background", style.background},
        {"backgroundColor", vec4(style.backgroundColor)},
        {"backgroundTexture", style.backgroundTexture},
        {"padding", vec2(style.padding)},
        {"shadow", style.shadow},
        {"shadowColor", vec4(style.shadowColor)},
        {"shadowOffset", vec2(style.shadowOffset)},
        {"outline", style.outline},
        {"outlineColor", vec4(style.outlineColor)},
        {"outlineThickness", style.outlineThickness},
        {"fadeIn", style.fadeIn},
        {"fadeOut", style.fadeOut},
        {"stack", style.stack},
        {"maxMessages", style.maxMessages},
        {"spacing", style.spacing}
    };

    // Newer fields are only written once changed: IDForStyle hashes this, so
    // an older style must keep giving the same text.
    const MessageStyle untouched;
    const auto writeChanged = [&](const char* key, const auto MessageStyle::* field) {
        if (style.*field != untouched.*field) j[key] = style.*field;
    };
    writeChanged("typewriter", &MessageStyle::typewriter);
    writeChanged("letterDelay", &MessageStyle::letterDelay);
    writeChanged("spaceDelay", &MessageStyle::spaceDelay);
    writeChanged("sentencePause", &MessageStyle::sentencePause);
    writeChanged("commaPause", &MessageStyle::commaPause);
    writeChanged("typingSound", &MessageStyle::typingSound);
    writeChanged("typingSoundVolume", &MessageStyle::typingSoundVolume);
    writeChanged("typingSoundInterval", &MessageStyle::typingSoundInterval);
    writeChanged("typingSoundPitchVariation", &MessageStyle::typingSoundPitchVariation);
    return j;
}

MessageStyle StyleFromJson(const json& j) {
    MessageStyle style;

    const auto read = [&](const char* key, auto&& apply) {
        if (!j.contains(key)) return;
        try { apply(j.at(key)); }
        catch (const std::exception& exception) {
            spdlog::warn("Message style: \"{}\" skipped: {}", key, exception.what());
        }
    };
    const auto vec2 = [](const json& v) { return Vector2{v.at(0).get<float>(), v.at(1).get<float>()}; };
    const auto vec4 = [](const json& v) {
        return Vector4{v.at(0).get<float>(), v.at(1).get<float>(), v.at(2).get<float>(), v.at(3).get<float>()};
    };

    read("font", [&](const json& v) { style.font = v.get<std::string>(); });
    read("fontSize", [&](const json& v) { style.fontSize = std::max(1.0f, v.get<float>()); });
    read("anchor", [&](const json&) { ReadEnumByName(j, "anchor", kMessageAnchorNames, style.anchor); });
    read("offset", [&](const json& v) { style.offset = vec2(v); });
    read("align", [&](const json&) { ReadEnumByName(j, "align", kMessageTextAlignNames, style.align); });
    read("wrapWidth", [&](const json& v) { style.wrapWidth = std::max(0.0f, v.get<float>()); });
    read("background", [&](const json& v) { style.background = v.get<bool>(); });
    read("backgroundColor", [&](const json& v) { style.backgroundColor = vec4(v); });
    read("backgroundTexture", [&](const json& v) { style.backgroundTexture = v.get<std::string>(); });
    read("padding", [&](const json& v) { style.padding = vec2(v); });
    read("shadow", [&](const json& v) { style.shadow = v.get<bool>(); });
    read("shadowColor", [&](const json& v) { style.shadowColor = vec4(v); });
    read("shadowOffset", [&](const json& v) { style.shadowOffset = vec2(v); });
    read("outline", [&](const json& v) { style.outline = v.get<bool>(); });
    read("outlineColor", [&](const json& v) { style.outlineColor = vec4(v); });
    read("outlineThickness", [&](const json& v) { style.outlineThickness = std::max(0.0f, v.get<float>()); });
    read("fadeIn", [&](const json& v) { style.fadeIn = std::max(0.0f, v.get<float>()); });
    read("fadeOut", [&](const json& v) { style.fadeOut = std::max(0.0f, v.get<float>()); });
    read("stack", [&](const json& v) { style.stack = v.get<bool>(); });
    read("maxMessages", [&](const json& v) { style.maxMessages = std::max(1, v.get<int>()); });
    read("spacing", [&](const json& v) { style.spacing = v.get<float>(); });
    read("typewriter", [&](const json& v) { style.typewriter = v.get<bool>(); });
    read("letterDelay", [&](const json& v) { style.letterDelay = std::max(0.0f, v.get<float>()); });
    read("spaceDelay", [&](const json& v) { style.spaceDelay = std::max(0.0f, v.get<float>()); });
    read("sentencePause", [&](const json& v) { style.sentencePause = std::max(0.0f, v.get<float>()); });
    read("commaPause", [&](const json& v) { style.commaPause = std::max(0.0f, v.get<float>()); });
    read("typingSound", [&](const json& v) { style.typingSound = v.get<std::string>(); });
    read("typingSoundVolume", [&](const json& v) { style.typingSoundVolume = std::max(0.0f, v.get<float>()); });
    read("typingSoundInterval", [&](const json& v) { style.typingSoundInterval = std::max(1, v.get<int>()); });
    read("typingSoundPitchVariation", [&](const json& v) { style.typingSoundPitchVariation = std::clamp(v.get<float>(), 0.0f, 0.9f); });

    return style;
}
}
